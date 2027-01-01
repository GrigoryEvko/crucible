"""The test of the command that times the first takes after a long rest (assay.loop.cold_wakes).

`guard selftest tests.loop.test_cold_wakes` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

A planted program stands in the place of bench_cold_wakes, in a throwaway repository.  No case takes a claim of cores,
reads the database of the host, or sees a landing of the host.
"""

from __future__ import annotations

import json
import tempfile
import threading
from pathlib import Path

from assay.core import git, proc, testing
from assay.core.exit import ExitCode
from assay.loop import bench, bench_program, bench_rows, cold_wakes, database

# A program that prints one planted line for each run, and fails after the last line.  With the file `moving` beside it,
# a run changes the program.
PROGRAM = """#!/bin/sh
folder="${0%/*}"
count=$(($(cat "$folder/count") + 1))
echo "$count" > "$folder/count"
if [ -f "$folder/moving" ]; then echo "# a change" >> "$0"; fi
if [ -f "$folder/line-$count" ]; then exec cat "$folder/line-$count"; fi
echo "no more lines" >&2
exit 3
"""
# The planted `loop heavy` of the tree, which builds nothing.  With the file `moving-tree` beside the build, the tree
# changes during the build, and with the file `broken` the build fails.
LOOP = """import pathlib
import sys

root = pathlib.Path(__file__).resolve().parents[2]
if (root / "build-bench" / "moving-tree").exists():
    (root / "src.cpp").write_text("int moved;\\n", encoding="utf-8")
sys.exit(7 if (root / "build-bench" / "broken").exists() else 0)
"""


def line_of(misses: int, p90_ns: int, suite: str = cold_wakes.NAME, samples: int = 256) -> str:
    """Give the output of a run with so many misses for 1,000 pages, whose two rows follow from one time."""
    rows = [
        {
            "name": f"first-{takes}-takes",
            "samples": 256,
            "p50_ns": p90_ns * scale // 2,
            "p90_ns": p90_ns * scale,
            "p99_ns": p90_ns * scale * 2,
        }
        for takes, scale in ((40, 1), (400, 2))
    ]
    counted = {"samples": samples, "p50": misses}
    head = {"suite": suite, "threads": 128, "huge_frames_percent": 93, "pages": 1000, "data_tlb_misses": counted}
    return json.dumps({**head, "rows": rows})


def plant(build: Path, lines: list[str]) -> Path:
    """Write the planted program with its lines into a build, and give the program."""
    program = build / "bench" / cold_wakes.TARGET
    program.parent.mkdir(parents=True, exist_ok=True)
    program.write_text(PROGRAM, encoding="utf-8")
    program.chmod(0o755)
    program.parent.joinpath("count").write_text("0\n", encoding="utf-8")
    for number, line in enumerate(lines, 1):
        program.parent.joinpath(f"line-{number}").write_text(line + "\n", encoding="utf-8")
    return program


def plant_tree(root: Path) -> str:
    """Write a repository with the sources of the program and a planted loop, and give its commit."""
    files = {"utils/bin/loop": LOOP, "src.cpp": "int a;\n", ".gitignore": "build-*/\n"}
    files |= {name: f"// {name}\n" for name in cold_wakes.PROGRAM_SOURCES}
    for name, text in files.items():
        (root / name).parent.mkdir(parents=True, exist_ok=True)
        (root / name).write_text(text, encoding="utf-8")
    git.init(root)
    return git.commit_all(root, "The first commit")


def refusal_of(text: str) -> str:
    """Give the reason to refuse the output of a run, or "" for an output that the command takes."""
    try:
        cold_wakes.parse_run(text)
    except cold_wakes.WakeError as problem:
        return str(problem)
    return ""


def parse_cases(expect: testing.Expect) -> None:
    """Read outputs that are right and wrong."""
    run = cold_wakes.parse_run(line_of(1090, 14000))
    expect(
        "a run gives its threads, its share of huge frames, its misses and a row for each count of takes",
        (run.threads, run.huge_percent, run.misses_of_page) == (128, 93, 1.09)
        and run.takes["first-400-takes"] == cold_wakes.Takes(14000, 28000, 56000),
    )
    expect("an output of another suite is refused", "suite alloc" in refusal_of(line_of(1090, 14000, suite="alloc")))
    expect("an output with no JSON is refused", "does not read" in refusal_of("no line"))
    lacking = json.dumps({"suite": cold_wakes.NAME})
    expect("an output with a missing value is refused", "does not read" in refusal_of(lacking))
    whole = json.loads(line_of(1090, 14000))
    expect("an output with no row is refused", "has no row" in refusal_of(json.dumps({**whole, "rows": []})))
    expect("an output with no page is refused", "no page" in refusal_of(json.dumps({**whole, "pages": 0})))
    expect("a host with no counter is refused", "no counter of the misses" in refusal_of(line_of(0, 14000, samples=0)))
    bounds = [cold_wakes.parse_run(line_of(misses, 14000)).counts for misses in (1000, 1500, 1501, 2143)]
    expect("a run counts with up to 1.5 misses for each page", bounds == [True, True, False, False])


def turn_cases(expect: testing.Expect) -> None:
    """Look at the order of the runs, at the runs that do not count, and at a landing."""
    expect(
        "two builds take turns, and each one has as many first places as the other one",
        cold_wakes.order_of_turns(2, 4) == [0, 1, 1, 0, 0, 1, 1, 0],
    )
    expect("one build runs alone", cold_wakes.order_of_turns(1, 3) == [0, 0, 0])
    started: list[str] = []
    misses = {"a": [1080, 2140, 1080, 1080], "b": [1080, 1080, 1080]}
    quiet = threading.Event()

    def start(program: Path) -> cold_wakes.Run:
        """Give the next planted run of the program."""
        started.append(program.name)
        return cold_wakes.parse_run(line_of(misses[program.name].pop(0), 14000))

    counted = cold_wakes.measure([Path("a"), Path("b")], 3, quiet, start, lambda _: None)
    expect(
        "a run with two misses for a page does not count, and its build gets one more run at the end",
        [len(runs) for runs in counted] == [3, 3] and started == ["a", "b", "b", "a", "a", "b", "a"],
    )
    poor = cold_wakes.parse_run(line_of(2140, 14000))
    counted = cold_wakes.measure([Path("a")], 2, quiet, lambda _: poor, lambda _: None)
    expect("a host with no good layout of frames ends the turns", counted == [[]])
    landing, count = threading.Event(), [0]

    def start_beside_landing(_: Path) -> cold_wakes.Run:
        """Give a planted run.  A landing starts during the second one."""
        count[0] += 1
        if count[0] == 2:
            landing.set()
        return cold_wakes.parse_run(line_of(1080, 14000))

    try:
        cold_wakes.measure([Path("a")], 8, landing, start_beside_landing, lambda _: None)
        said = ""
    except cold_wakes.WakeError as problem:
        said = str(problem)
    expect(f"a landing ends the turns after the present run: {said}", "a landing started" in said and count[0] == 2)


def summary_cases(expect: testing.Expect) -> None:
    """Look at the rows of some runs."""
    rows = cold_wakes.summary(
        [cold_wakes.parse_run(line_of(misses, time)) for misses, time in ((1080, 14000), (1200, 32000), (1070, 15000))]
    )
    found = {(row.name, row.kind): row for row in rows}
    expect(
        "a time is the median over the runs in microseconds, with the least and the most beside it",
        found["first-40-takes", "p90"] == database.BenchRow("first-40-takes", "p90", "us", 15.0, 14.0, 32.0, 3),
    )
    expect("no row keeps the p50, which follows the host", all(kind != "p50" for _, kind in found))
    expect("the share of huge frames is a row of its own", found["fresh-frames", "huge"].least == 93.0)
    expect("the misses for 100 pages are a row of their own", found["data-tlb", "misses"].median == 108.0)
    expect("each count of takes has two rows", len(rows) == 6)


def word_cases(expect: testing.Expect) -> None:
    """Hold that a claim can take the words of the command, and that the command reads the same facts from them."""
    tree, builds = Path("/tree"), [Path("/first"), Path("/second")]
    for title, used, origin in (
        ("a build whose rows it keeps", builds[:1], cold_wakes.Origin("a" * 40, "digest")),
        ("two builds with no kept row", builds, cold_wakes.Origin()),
        ("one build with no kept row", builds[:1], cold_wakes.Origin()),
    ):
        words = cold_wakes.words_in_claim(tree, used, 3, origin)
        try:
            taken = proc.Command(words, timeout_s=1.0).argv
        except ValueError as problem:
            taken = (str(problem),)
        found = cold_wakes.parse(words[3:])
        read = [build for build in (found.build, found.beside) if build is not None]
        expect(
            f"a claim takes the words for {title}, and the command reads them again",
            list(taken) == words
            and (found.tree, read, found.runs, found.is_inside) == (tree, used, 3, True)
            and cold_wakes.Origin(*found.origin) == origin,
        )


def command_cases(expect: testing.Expect) -> None:
    """Run the command on planted builds, inside of its claim, and keep the rows of a commit."""
    with tempfile.TemporaryDirectory(prefix="wakes-") as folder:
        root, work = Path(folder) / "tree", Path(folder) / "work"
        work.mkdir()
        commit = plant_tree(root)
        origin = cold_wakes.Origin(commit, "planted digest")

        def inside(program: Path, runs: int, kept: cold_wakes.Origin) -> tuple[int, str]:
            """Run the command on the build of a program as if the claim had its cores."""
            words = cold_wakes.words_in_claim(root, [program.parents[1]], runs, kept)[3:]
            return testing.captured(lambda: cold_wakes.main(words))

        good = plant(Path(folder) / "good", [line_of(1080, 14000), line_of(1090, 15000)])
        status, text = inside(good, 2, cold_wakes.Origin())
        expect("the command prints the table of a build", status == 0 and "14.5 us" in text and "2 runs" in text)
        expect("it keeps no row of a build whose commit nobody named", "are kept" not in text)
        status, text = inside(good, 1, cold_wakes.Origin())
        expect("a program that fails gives its reason", status == ExitCode.TOOL_FAILED and "no more lines" in text)
        poor = plant(Path(folder) / "poor", [line_of(2140, 14000)] * 9)
        status, text = inside(poor, 1, cold_wakes.Origin())
        expect("too few runs that count give the status 1", status == ExitCode.FINDINGS and "too few runs" in text)
        moving = plant(Path(folder) / "moving", [line_of(1080, 14000)])
        (moving.parent / "moving").touch()
        status, text = inside(moving, 1, origin)
        expect("a program that changes is refused", status == ExitCode.TOOL_FAILED and "changed during" in text)
        status, text = testing.captured(lambda: cold_wakes.main([str(Path(folder) / "absent")]))
        expect("a build with no program takes no claim", status == ExitCode.USAGE and "does not exist" in text)

        whole = plant(Path(folder) / "whole", [line_of(1080, 14000), line_of(1090, 15000)])
        status, text = testing.captured(lambda: cold_wakes.run_in_claim(root, [whole], 2, origin, work))
        found = bench_rows.measurements_of(root, "HEAD", cold_wakes.NAME, work)
        expect(f"the rows of a named commit are kept: {text.splitlines()[-1]}", status == 0 and len(found) == 1)
        run = found[0].run
        expect(
            "the measurement names the commit and the program",
            cold_wakes.Origin(run.commit_id, run.program) == origin,
        )
        is_plain = "128 threads" in run.condition and "/" not in run.condition
        expect(f"its condition names no path: {run.condition}", is_plain)
        expect("it holds the median of the runs", found[0].rows["first-40-takes", "p90"].median == 14.5)


def tree_cases(expect: testing.Expect) -> None:
    """Build the program of a planted tree, and look at the commit that its rows would name."""

    def refused(root: Path) -> str:
        """Give the reason to refuse the tree, or "" for a tree that the command takes."""
        try:
            cold_wakes.origin_of_tree(root, should_build=True)
        except bench_program.ProgramError as problem:
            return str(problem)
        return ""

    with tempfile.TemporaryDirectory(prefix="wakes-") as folder:
        root = Path(folder)
        commit, build = plant_tree(root), root / bench.DEFAULT_BUILD
        expect("a tree with no program is refused", "is not there" in refused(root))
        plant(build, [])
        origin, _ = testing.captured(lambda: cold_wakes.origin_of_tree(root, should_build=True))
        sources = bench_program.digest_of_sources(root, cold_wakes.PROGRAM_SOURCES)
        expect("a clean tree names its commit and its program", origin == cold_wakes.Origin(commit, sources))
        (build / "broken").touch()
        expect("a build that fails is refused", "ends with 7" in refused(root))
        (build / "broken").unlink()
        (build / "moving-tree").touch()
        expect("a tree that changes during the build is refused", "changed during the build" in refused(root))
        (build / "moving-tree").unlink()
        origin, _ = testing.captured(lambda: cold_wakes.origin_of_tree(root, should_build=True))
        expect("a tree with a changed file names no commit", origin.commit == "")


def main(argv: list[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    cases = (parse_cases, turn_cases, summary_cases, word_cases, command_cases, tree_cases)
    return testing.run(__name__.removeprefix("assay."), argv, cases)
