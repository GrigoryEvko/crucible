"""The test of the kept measurements of the calls of `loop test` (assay.loop.runs, `loop history --kept`).

`guard selftest tests.loop.test_runs` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import contextlib
import io
import json
import os
import tempfile
import time
from collections.abc import Iterator
from pathlib import Path

from assay.core import record, testing
from assay.loop import history, runs

COST = record.Cost(1.5, 1.0, 0.5, 2.0, 2048, 3.0, 1000.0, ((record.TEST_COUNT_KEY, 77),))
LINE = {"format": history.LINE_FORMAT, "time": "2026-12-28T13:57:02Z", "host": "host-a", "commit": "1" * 40, "jobs": 64}


@contextlib.contextmanager
def planted() -> Iterator[tuple[Path, Path]]:
    """Give a tree and a build directory with records, and a work root that no user has."""
    with tempfile.TemporaryDirectory(prefix="runs-") as folder:
        work = Path(folder).resolve()
        build = work / "tree" / "build"
        old = record.TestRecord("test_old", "passed", "test_old", 0, COST)
        record.write(record.test_record_file(build, "test_old"), old)
        os.utime(record.test_record_file(build, "test_old"), (1, 1))
        with testing.environment_variable("XDG_CACHE_HOME", str(work / "cache")):
            yield work / "tree", build


def row_cases(expect: testing.Expect) -> None:
    """Hold the row of each kind of record, and the records that a call did not write."""
    with planted() as (_tree, build):
        started_ns = time.time_ns() - 1_000_000_000
        test = record.TestRecord("test_a", "failed", "test_a", 1, COST)
        record.write(record.test_record_file(build, "test_a"), test)
        built = record.Cost(4.0, 3.0, 1.0, 5.0, 1024, 0.0, 9.0, ((record.COMPILER_COUNT_KEY, 11),))
        steps: tuple[tuple[str, record.CostRecord], ...] = (
            ("a.o", record.CostRecord("compile", "built", "a.cpp", "a.o", 1, 0, built)),
            ("b.o", record.CostRecord("compile", "hit", "b.cpp", "b.o", 1, 0, None)),
            ("app", record.CostRecord("link", "built", None, "app", 1, 0, built)),
        )
        for name, held in steps:
            record.write(record.record_file(build / "lib" / name), held)
        fixture = record.FixtureRecord("neg_a", "compiled", 1.0, 0.25, 5, ("/a.h", "/b.h"), peak_rss_kb=9)
        record.write(record.fixture_record_file(build, "neg_a"), fixture)
        (build / "lib" / "broken.o.cost").write_text("no record\n", encoding="utf-8")
        found = {row.name: row for row in runs.rows_since(build, started_ns)}
        expect("a record that does not read gives no row", "lib/broken.o" not in found)
        expect("a record of an earlier call gives no row", "test_old" not in found and len(found) == 5)
        expect(
            "a test has its cost and its count",
            found["test_a"] == ("test", "test_a", "failed", 2.0, 1.5, 2048, 77, 1000.0),
        )
        expect("a compile has the path of its output", found["lib/a.o"][:4] == ("compile", "lib/a.o", "built", 5.0))
        expect("an answer of ccache has no cost", found["lib/b.o"] == ("compile", "lib/b.o", "hit", *[None] * 5))
        expect("a link is there", found["lib/app"].kind == "link" and found["lib/app"].instructions == 11)
        expect(
            "a fixture has the CPU time and the peak of its compile",
            found["neg_a"][:6] == ("fixture", "neg_a", "compiled", None, 1.25, 9),
        )
        name = os.uname().nodename
        texts = [
            path.read_text(encoding="utf-8")
            for path in build.rglob("*")
            if path.is_file() and path.name != "broken.o.cost"
        ]
        expect("each record names its host", len(texts) == 6 and all(f'"host": "{name}"' in text for text in texts))


def file_cases(expect: testing.Expect) -> None:
    """Hold the file of a call: its place, its text, and its life after the build directory."""
    with planted() as (tree, build):
        rows = [runs.Row("test", f"test_{number}", "passed", 1.0, 1.0, 1, 1, 1.0) for number in (2, 1)]
        expect("a call with no step keeps no file", runs.write_run(tree, build, 0, LINE, []) is None)
        expect("no kept call gives an error of the command", shown("--kept")[0] == 2)
        first = runs.write_run(tree, build, 1, LINE, rows)
        later = {**LINE, "time": "2027-01-01T00:00:00Z", "host": "a-host"}
        second = runs.write_run(tree, tree / "build-tsan", 0, later, rows[:1])
        assert first is not None and second is not None
        place = str(first.parent).removeprefix(str(Path(os.environ["XDG_CACHE_HOME"])))
        expect(f"the folder is that of the day: {place}", place == "/crucible-work/runs/2026-12/28")
        expect(f"the name tells the call: {first.name}", first.name.startswith("20261228T135702Z-host-a-tree-build-"))
        for path in sorted(build.rglob("*"), reverse=True):
            path.rmdir() if path.is_dir() else path.unlink()
        build.rmdir()
        facts, found = runs.read_run(first)
        expect("the file stays after the build directory", facts["exit"] == 1 and facts["history"] == LINE)
        expect("the rows stand in the sequence of their names", found == rows[::-1])
        expect("the files come in the sequence of their calls", runs.kept_runs() == [first, second])
        expect("the last ones alone are there too", runs.kept_runs(1) == [second])
        status, text = shown("--kept")
        lines = text.splitlines()
        is_shown = "tree/build, exit 1" in lines[1] and "host-a" in lines[1] and "tree/build-tsan, exit 0" in lines[2]
        expect("the command prints one line for each call with its host", status == 0 and len(lines) == 3 and is_shown)
        status, text = shown("--kept", "--rows", "-n", "1")
        objects = [json.loads(line) for line in text.splitlines()]
        wanted = {"time": later["time"], "host": "a-host", "tree": str(tree), "build": str(tree / "build-tsan")}
        expect("with --rows, it prints each measurement with its call", objects == [{**wanted, **rows[0]._asdict()}])
        first.write_bytes(b"no zstd")
        expect("a damaged file is an error", shown("--kept")[0] == 2)


def shown(*words: str) -> tuple[int, str]:
    """Run `loop history` with some words, and return its status and its output."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
        status = history.main(list(words))
    return status, out.getvalue()


def usage_cases(expect: testing.Expect) -> None:
    """Hold the words that `loop history` refuses."""
    with planted() as (_tree, build):
        expect("no word is a usage error", shown()[0] == 2)
        expect("a build directory with --kept is one", shown(str(build), "--kept")[0] == 2)
        expect("--rows with no --kept is one", shown(str(build), "--rows")[0] == 2)
        history.append_line(build, dict(LINE))
        status, text = shown(str(build))
        expect("a build directory alone prints its lines with the host", status == 0 and "host-a" in text)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (row_cases, file_cases, usage_cases))
