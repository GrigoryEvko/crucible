"""The test of the records of a run on a second host (assay.loop.away_records).

`guard selftest tests.loop.test_away_records` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.
"""

import json
import tempfile
from pathlib import Path

from assay.core import record, testing
from assay.loop import away_far, away_records, plan_memo, runs

COST = record.Cost(1.0, 0.5, 0.5, 2.0, 100, 1.0, 3.0)


def record_cases(expect: testing.Expect) -> None:
    """Hold the place of each kind of record in the near build directory."""
    with tempfile.TemporaryDirectory(prefix="away-records-") as folder:
        tree = Path(folder)
        far, near = tree / "far", tree / "build"
        for name in ("same.o", "other.o", "absent.o"):
            built = record.CostRecord("compile", "built", "a.cpp", name, 10, 0, COST)
            record.write(record.record_file(far / "lib" / name), built)
        record.write(record.test_record_file(far, "test_a"), record.TestRecord("test_a", "passed", "test_a", 0, COST))
        fixture = record.FixtureRecord("neg_a", "compiled", 1.0, 1.0, 5, ("/a.h",))
        record.write(record.fixture_record_file(far, "neg_a"), fixture)
        (near / "lib").mkdir(parents=True)
        (near / "lib" / "same.o").write_text("0123456789", encoding="utf-8")
        (near / "lib" / "other.o").write_text("a different length\n", encoding="utf-8")
        records = away_records.Records(tree)
        for path in sorted(far.rglob("*")):
            if path.is_file():
                records.take(f"build/{path.relative_to(far)}", path.read_bytes())
        read = record.read_test(Path(record.test_record_file(near, "test_a")))
        expect("the record of a test is here", read.result == "passed" and read.cost.wall_s == 2.0)
        held = record.read_fixture(Path(record.fixture_record_file(near, "neg_a")))
        expect("the record of a fixture is here with its inputs", held.inputs == ("/a.h",))
        found = {name: record.record_file(near / "lib" / name).is_file() for name in ("same.o", "other.o", "absent.o")}
        wanted = {"same.o": True, "other.o": False, "absent.o": True}
        expect(f"the record of a compile goes only beside an output of its size: {found}", found == wanted)
        rows = [(row.kind, row.name) for row in records.rows["build"]]
        steps = [("compile", f"lib/{name}.o") for name in ("absent", "other", "same")]
        expect(f"each record gives a row: {rows}", sorted(rows) == [*steps, ("fixture", "neg_a"), ("test", "test_a")])
        counts = (records.count(record.TEST), records.count(*record.BUILD_STEPS))
        expect(f"the counts are those of the rows: {counts}", counts == (1, 3))
        expect("the rows are those of the kept file", all(isinstance(row, runs.Row) for row in records.rows["build"]))


def merge_cases(expect: testing.Expect) -> None:
    """Hold the cost data of ctest and the state of `loop test`, which the two hosts write."""
    with tempfile.TemporaryDirectory(prefix="away-merge-") as folder:
        tree = Path(folder)
        name = "build/Testing/Temporary/CTestCostData.txt"
        records = away_records.Records(tree)
        records.take(name, b"test_a 1 1.0\ntest_b 1 4.0\ntest_c 1 5.0\n---\n")
        records.take(name, b"test_a 2 7.5\ntest_b 0 0\n---\ntest_a\n")
        text = (tree / name).read_text(encoding="utf-8")
        merged = "test_a 2 7.5\ntest_b 1 4.0\ntest_c 1 5.0\n---\ntest_a\n"
        expect("the cost data of ctest holds the newest time of each test", text == merged)

        same = {"version": 3, "source": "s", "build": "b"}
        near = {**same, "passed": {"test_b": "old", "test_c": "old"}, "failed": {"test_a": "old"}}
        near |= {"holes": {"test_a": "old"}, "scans": {"near": 1}}
        far = {**same, "passed": {"test_a": "new"}, "failed": {"test_b": "new"}, "holes": {}, "scans": {"far": 1}}
        path = tree / "build" / "affected-tests" / "state.json"
        records.take("build/affected-tests/state.json", json.dumps(far).encode())
        found = json.loads(path.read_text(encoding="utf-8"))
        expect("with no state here, the far one counts", found == far)
        path.write_text(json.dumps(near), encoding="utf-8")
        records.take("build/affected-tests/state.json", json.dumps(far).encode())
        found = json.loads(path.read_text(encoding="utf-8"))
        results = (found["passed"], found["failed"], found["holes"])
        is_newest = results == ({"test_a": "new", "test_c": "old"}, {"test_b": "new"}, {})
        expect(f"each test has its newest result in the state here: {results}", is_newest)
        expect("the scans of the two hosts stand together", found["scans"] == {"near": 1, "far": 1})
        for key in same:
            other = away_records.merged_state({**near, key: "different"}, far)
            expect(f"a state with a different {key} gives way", other == far)
        own = {plan_memo.MEMO_FILE, plan_memo.TESTS_FILE}
        expect("the memo of a plan and its list of the tests stay on their host", not own & away_far.RECORD_NAMES)
        path.write_text("no state", encoding="utf-8")
        records.take("build/affected-tests/state.json", json.dumps(far).encode())
        found = json.loads(path.read_text(encoding="utf-8"))
        expect("a damaged state gives way too", found["passed"] == {"test_a": "new"})


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (record_cases, merge_cases))
