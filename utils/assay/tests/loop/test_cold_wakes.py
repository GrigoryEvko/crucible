"""The test of the command that times the first takes after a long rest (assay.loop.cold_wakes).

`guard selftest tests.loop.test_cold_wakes` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

A planted program stands in the place of bench_cold_wakes, and no case takes a claim of cores.
"""

from __future__ import annotations

import json
import tempfile
from pathlib import Path

from assay.core import testing
from assay.loop import cold_wakes

# A program that prints one planted line for each run, and the line of its last run again after that.
PROGRAM = """#!/bin/sh
folder="${0%/*}"
count=$(($(cat "$folder/count") + 1))
echo "$count" > "$folder/count"
if [ -f "$folder/line-$count" ]; then exec cat "$folder/line-$count"; fi
echo "no more lines" >&2
exit 3
"""


def line_of(percent: int, p50_ns: int, suite: str = cold_wakes.SUITE) -> str:
    """Give the output of a run whose two rows follow from one time."""
    rows = [
        {"name": f"first-{takes}-takes", "samples": 1024, "p50_ns": p50_ns * scale, "p99_ns": p50_ns * scale * 2}
        for takes, scale in ((40, 1), (400, 2))
    ]
    return json.dumps({"suite": suite, "threads": 512, "huge_frames_percent": percent, "rows": rows})


def plant(folder: Path, lines: list[str]) -> Path:
    """Write the planted program with its lines into a build, and give the build."""
    program = folder / cold_wakes.PROGRAM
    program.parent.mkdir(parents=True)
    program.write_text(PROGRAM, encoding="utf-8")
    program.chmod(0o755)
    program.parent.joinpath("count").write_text("0\n", encoding="utf-8")
    for number, line in enumerate(lines, 1):
        program.parent.joinpath(f"line-{number}").write_text(line + "\n", encoding="utf-8")
    return folder


def is_refused(text: str) -> bool:
    """Tell if the command takes an output for no run of this suite."""
    try:
        cold_wakes.parse_run(text)
    except cold_wakes.WakeError:
        return True
    return False


def parse_cases(expect: testing.Expect) -> None:
    """Read outputs that are right and wrong."""
    run = cold_wakes.parse_run(line_of(93, 14000))
    expect(
        "a run gives its share of huge frames and a row for each count of takes",
        run.huge_percent == 93 and run.takes["first-400-takes"] == cold_wakes.Takes(1024, 28000, 56000),
    )
    expect("an output of another suite is refused", is_refused(line_of(93, 14000, suite="alloc")))
    expect("an output with no JSON is refused", is_refused("no line"))
    expect("an output with a missing value is refused", is_refused(json.dumps({"suite": cold_wakes.SUITE})))
    empty = {"suite": cold_wakes.SUITE, "huge_frames_percent": 99, "rows": []}
    expect("an output with no row is refused", is_refused(json.dumps(empty)))


def turn_cases(expect: testing.Expect) -> None:
    """Look at the order of the runs, and at the runs that do not count."""
    expect(
        "two builds take turns, and each one has as many first places as the other one",
        cold_wakes.order_of_turns(2, 4) == [0, 1, 1, 0, 0, 1, 1, 0],
    )
    expect("one build runs alone", cold_wakes.order_of_turns(1, 3) == [0, 0, 0])
    started: list[str] = []
    shares = {"a": [99, 30, 99, 99], "b": [99, 99, 99]}

    def start(program: Path) -> cold_wakes.Run:
        """Give the next planted run of the program."""
        started.append(program.name)
        return cold_wakes.parse_run(line_of(shares[program.name].pop(0), 14000))

    counted = cold_wakes.measure([Path("a"), Path("b")], 3, start, lambda _: None)
    expect(
        "a run with a low share does not count, and its build gets one more run at the end",
        [len(runs) for runs in counted] == [3, 3] and started == ["a", "b", "b", "a", "a", "b", "a"],
    )
    counted = cold_wakes.measure([Path("a")], 2, lambda _: cold_wakes.parse_run(line_of(10, 14000)), lambda _: None)
    expect("a host with no whole blocks of frames ends the turns", counted == [[]])


def summary_cases(expect: testing.Expect) -> None:
    """Look at the rows of some runs."""
    rows = cold_wakes.summary(
        [cold_wakes.parse_run(line_of(percent, time)) for percent, time in ((99, 14000), (67, 32000), (100, 15000))]
    )
    found = {(row.name, row.kind): row for row in rows}
    expect(
        "a time is the median over the runs in microseconds, with the least and the most beside it",
        found["first-40-takes", "p50"] == cold_wakes.Row("first-40-takes", "p50", "us", 15.0, 14.0, 32.0, 3),
    )
    expect(
        "the samples and the share of huge frames are rows of their own",
        found["first-400-takes", "samples"].median == 1024.0 and found["first-400-takes", "huge-frames"].least == 67.0,
    )
    expect("each count of takes has four rows", len(rows) == 8)


def command_cases(expect: testing.Expect) -> None:
    """Run the command on planted builds, inside of its claim."""
    with tempfile.TemporaryDirectory(prefix="wakes-") as work:
        good = plant(Path(work) / "good", [line_of(99, 14000), line_of(98, 15000)])
        status, text = testing.captured(lambda: cold_wakes.main([str(good), "--runs", "2", cold_wakes.INSIDE]))
        expect("the command prints the table of a build", status == 0 and "14.5 us" in text and "2 runs" in text)
        status, text = testing.captured(lambda: cold_wakes.main([str(good), "--runs", "1", cold_wakes.INSIDE]))
        expect("a program that fails gives its reason", status == 1 and "no more lines" in text)
        status, text = testing.captured(lambda: cold_wakes.main([str(Path(work) / "absent")]))
        expect("a build with no program takes no claim", status == 2 and "does not exist" in text)
        poor = plant(Path(work) / "poor", [line_of(9, 14000)] * 9)
        status, text = testing.captured(lambda: cold_wakes.main([str(poor), "--runs", "1", cold_wakes.INSIDE]))
        expect("a build with too few runs that count gives the status 1", status == 1 and "too few runs" in text)


def main(argv: list[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (parse_cases, turn_cases, summary_cases, command_cases))
