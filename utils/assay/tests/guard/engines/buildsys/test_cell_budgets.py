"""The test of the rules alloc-memory and alloc-work (assay.guard.engines.buildsys.cell_budgets).

`guard selftest tests.guard.engines.buildsys.test_cell_budgets` runs the test.
Each case plants a build with a program, a record of its cells and a ledger.
The witness of each rule holds one plant for the ways to pass in silence.
This test holds the edges:
  * the largest value that a row lets pass, and the first one that it refuses
  * each record that proves nothing, and each state of a cell with a row
  * the text of a finding, which gives a person the next command
  * the rows that a write adds, lowers and keeps, and each write that is
    refused
Exit 0 when each case holds, else 1.
"""

import contextlib
import tempfile
from collections.abc import Iterator, Mapping
from dataclasses import dataclass, field, replace
from pathlib import Path

from assay.core import cells as cell_record
from assay.core import configuration as build_config
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import testing
from assay.guard import write as guard_write
from assay.guard.engines.buildsys import cell_budgets, planted
from assay.guard.engines.buildsys.runner import BuildContext
from assay.guard.engines.meta import runner as meta_runner
from assay.loop import cells as cell_command

CELL = "pair/64B/64B/1t"
MEASURED = cell_budgets.MEASURED_REASON
OWNER = "the owner, 2026-12-24: the new table is worth one page"
MEMORY, WORK = cell_budgets.MEMORY_RULE, cell_budgets.WORK_RULE
KINDS: cell_record.Kinds = {
    "memory.peak": (8192, 8192, 8192),
    "memory.mapped-peak": (0, 0, 0),
    "memory.live-peak": (64, 64, 64),
    "memory.held-0s": (4096, 4096, 4096),
    "work.mappings": (2, 2, 2),
    "work.faults": (10, 11, 90),
    "work.system-calls": (3, 3, 3),
    "work.take-instructions": (1000, 1001, 1002),
    "work.give-instructions": (100, 100, 100),
    "work.round-instructions": (1200.25, 1200.5, 1201.75),
}


@dataclass(frozen=True, slots=True)
class Plant:
    """One planted build: the cells of its record, the value of each row by its kind and cell, and what is wrong."""

    values: Mapping[str, cell_record.Kinds] = field(default_factory=lambda: {CELL: KINDS})
    rows: Mapping[tuple[str, str], str] = field(default_factory=dict)
    skipped: Mapping[str, str] = field(default_factory=dict)
    failed: Mapping[str, str] = field(default_factory=dict)
    notes: Mapping[str, tuple[str, ...]] = field(default_factory=dict)
    runs: int = 3
    reason: str = MEASURED
    has_program: bool = True
    has_record: bool = True
    is_other_program: bool = False
    configuration: str = cell_budgets.CONFIGURATION


def with_kind(kind: str, *runs: float) -> dict[str, cell_record.Kinds]:
    """Return the values of CELL with other runs of one kind, or with no run of it."""
    kinds = {name: held for name, held in KINDS.items() if name != kind}
    return {CELL: {**kinds, kind: runs} if runs else kinds}


@contextlib.contextmanager
def built(plant: Plant, rule_id: str) -> Iterator[BuildContext]:
    """Write the build and the ledger of a plant in a throwaway tree, and give the context of a rule for the block."""
    with tempfile.TemporaryDirectory(prefix="test-cell-budgets-") as scratch:
        root = Path(scratch)
        build = root / "build-release-v3"
        planted.write_build(planted.Planted(kinds=[plant.configuration]), root, build)
        program = build / cell_command.PROGRAM
        program.parent.mkdir(parents=True)
        program.write_text("the program of the build", encoding="utf-8")
        digest = "0" * 64 if plant.is_other_program else cell_record.digest_of(program)
        if not plant.has_program:
            program.unlink()
        if plant.has_record:
            record = cell_record.Cells(digest, plant.runs, plant.values, plant.notes, plant.skipped, plant.failed)
            cell_record.write_record(build, record)
        ledger = rule_ledger.ledger_path(rule_id, root)
        ledger.parent.mkdir(parents=True)
        if plant.rows:
            rows = [f"- | {kind} | {value} | {cell} | {plant.reason}" for (kind, cell), value in plant.rows.items()]
            ledger.write_text("\n".join(["format 1", f"rule {rule_id}", *rows, ""]), encoding="utf-8")
        context = BuildContext(root, build, configuration=build_config.BuildConfiguration(plant.configuration))
        context.rule = rule_registry.load().rules[rule_id]
        yield context


def findings_of(plant: Plant, rule_id: str) -> tuple[list[check_report.Finding], str]:
    """Return the findings of a rule on a plant and its output, or the output "does not apply" when it does not."""
    with built(plant, rule_id) as context:
        try:
            return testing.captured(lambda: context.findings_of(rule_registry.load().rules[rule_id]))
        except meta_runner.NotApplicable:
            return [], "does not apply"


def kinds_of(plant: Plant, rule_id: str) -> list[str]:
    """Return the kind of each finding of a rule on a plant."""
    return [finding.kind for finding in findings_of(plant, rule_id)[0]]


def written(plant: Plant, rule_id: str, *words: str) -> tuple[int, dict[tuple[str, str], tuple[str, str]], str]:
    """Run `guard write` on a plant, and return its status, the value and the reason of each row, and its output."""
    with built(plant, rule_id) as context:
        build = str(context.require_build())
        call = ["--rule", rule_id, "--root", str(context.root), "--build-dir", build, *words]
        status, text = testing.captured(lambda: guard_write.main(call))
        ledger = rule_ledger.read(rule_registry.load().rules[rule_id], context.root)
        rows = {
            (key.kind, key.entity): (rule_ledger.value_text(entry.value), entry.reason)
            for key, entry in ledger.base.items()
        }
        return status, rows, text


def limit_cases(expect: testing.Expect) -> None:
    """Check the largest value of each kind that a row lets pass, and the first one above it (a value)."""
    exact = {
        "memory.peak": MEMORY,
        "memory.mapped-peak": MEMORY,
        "memory.held-0s": MEMORY,
        "work.mappings": MEMORY,
        "work.system-calls": WORK,
    }
    for kind, rule_id in exact.items():
        plant = Plant(rows={(kind, CELL): "7"})
        same, above, below = (replace(plant, values=with_kind(kind, 7, 7, last)) for last in (7, 8, 6))
        expect(f"{kind} passes at its row", not kinds_of(same, rule_id))
        expect(f"{kind} passes with one run below its row", not kinds_of(below, rule_id))
        expect(f"one run of {kind} above its row is worse", kinds_of(above, rule_id) == ["worse"])
    plant = Plant(rows={("work.faults", CELL): "100"})
    passes = replace(plant, values=with_kind("work.faults", 190, 104, 191))
    fails = replace(plant, values=with_kind("work.faults", 105, 190, 191))
    expect("the smallest run of the page faults can be 4 above the row", not kinds_of(passes, WORK))
    expect("five page faults more in each run are worse", kinds_of(fails, WORK) == ["worse"])
    for kind in ("work.take-instructions", "work.give-instructions", "work.round-instructions"):
        plant = Plant(rows={(kind, CELL): "1000"})
        passes, fails = (replace(plant, values=with_kind(kind, 2000, best, 2000)) for best in (1003, 1003.25))
        expect(f"{kind} can be 0.2 % and one instruction above the row", not kinds_of(passes, WORK))
        expect(f"{kind} above that is worse", kinds_of(fails, WORK) == ["worse"])


def state_cases(expect: testing.Expect) -> None:
    """Check each state of a cell and of a kind that has a row (the findings)."""
    rows = {("memory.peak", CELL): "8192"}
    other: dict[str, cell_record.Kinds] = {"fresh/64B/64MiB/1t": KINDS}
    skipped = Plant(values=other, rows=rows, skipped={CELL: "the host gives no large page"})
    command = f"python3 utils/bin/loop cells build-release-v3 --cell {CELL}"
    # The plant of each finding, and the words of its message beside the name of the cell.
    states = {
        "gone": (Plant(values=other, rows=rows), ("memory.peak is 8,192 bytes",)),
        "skipped": (skipped, ("memory.peak is 8,192 bytes", "the host gives no large page", command)),
        "failed": (
            Plant(values=other, rows=rows, failed={CELL: "the program ends with 6"}),
            ("the program ends with 6", command),
        ),
        "absent": (
            Plant(values=with_kind("memory.peak"), rows=rows, notes={CELL: ("the host took it away",)}),
            ("memory.peak, whose row is 8,192 bytes", "the host took it away", command),
        ),
        "worse": (
            Plant(rows={("memory.peak", CELL): "7168"}),
            ("memory.peak is 8,192 bytes, 1,024 more than its row of 7,168", command),
        ),
    }
    for kind, (plant, words) in states.items():
        found, _ = findings_of(plant, MEMORY)
        expect(f"a row whose cell or value is {kind} is a finding", [item.kind for item in found] == [kind])
        expect(
            f"the finding {kind} names the cell, its values and the next command",
            all(word in item.message for item in found for word in (CELL, *words)),
        )
    good = {
        "a skipped cell with no row": replace(skipped, rows={}),
        "a kind that one of three runs gives": Plant(values=with_kind("memory.peak", 8192), rows=rows),
        "a value with no row": Plant(),
    }
    for name, plant in good.items():
        expect(f"{name} is no finding", not kinds_of(plant, MEMORY))
    expect("a line counts the values with no row", "4 values have no row" in findings_of(Plant(), MEMORY)[1])
    expect("a failed cell with no row is a finding", kinds_of(Plant(failed={"a": "b"}), WORK) == ["failed"])


def record_cases(expect: testing.Expect) -> None:
    """Check that each record that proves nothing about the program of the build is a finding (the findings)."""
    for rule_id, kind, value in ((MEMORY, "memory.peak", "8192"), (WORK, "work.faults", "10")):
        good = Plant(rows={(kind, CELL): value})
        two_runs = {CELL: {name: held[:2] for name, held in KINDS.items()}}
        gone = replace(good, has_program=False)
        expect(f"{rule_id} passes the record of the present program", not kinds_of(good, rule_id))
        for finding, name, plant in (
            ("other-program", "the record of a different program", replace(good, is_other_program=True)),
            ("no-record", "a program with no record and no row", replace(good, has_record=False, rows={})),
            ("few-runs", "a record with two runs", replace(good, runs=2, values=two_runs)),
            ("no-cell", "a record with only a skip", replace(good, values={}, rows={}, skipped={CELL: "no page"})),
            ("input", "a record with an unknown kind", replace(good, values=with_kind("work.waits", 1))),
            ("no-program", "a record beside no program", replace(gone, rows={})),
            ("no-program", "a row beside no program", replace(gone, has_record=False)),
        ):
            expect(f"{rule_id} refuses {name}", kinds_of(plant, rule_id) == [finding])
        for name, plant in {
            "with no program, no record and no row": replace(gone, has_record=False, rows={}),
            "of a different configuration": replace(good, configuration="x86_64-release", has_record=False),
        }.items():
            expect(f"{rule_id} does not apply to a build {name}", findings_of(plant, rule_id)[1] == "does not apply")


def row_cases(expect: testing.Expect) -> None:
    """Check that a row with a wrong form is a finding (the rows)."""
    good = Plant(rows={("memory.peak", CELL): "8192"})
    expect("a row with the words of the owner is good", not kinds_of(replace(good, reason=OWNER), MEMORY))
    wrong = {
        "a kind of the other rule": replace(good, rows={("work.faults", CELL): "10"}),
        "two numbers": replace(good, rows={("memory.peak", CELL): "8192/3"}),
        "no number": replace(good, rows={("memory.peak", CELL): "much"}),
        "a reason of a different person": replace(good, reason="the change needs it"),
        "a month that is no month": replace(good, reason="the owner, 2026-13-24: more"),
        "a reason with no words": replace(good, reason="the owner, 2026-12-24:"),
    }
    for name, plant in wrong.items():
        expect(f"a row with {name} is a finding", kinds_of(plant, MEMORY) == ["input"])


def write_cases(expect: testing.Expect) -> None:
    """Check the rows that a write adds, lowers and keeps (the write)."""
    status, rows, _ = written(Plant(), MEMORY)
    memory = {"memory.peak": "8192", "memory.mapped-peak": "0", "memory.held-0s": "4096", "work.mappings": "2"}
    expect(
        "a write gives each new value of the rule a row, also a value of 0, and no row to a fact",
        status == 0 and rows == {(kind, CELL): (value, MEASURED) for kind, value in memory.items()},
    )
    _, rows, _ = written(Plant(), WORK)
    expect(
        "a row holds the smallest run of a kind with noise",
        {kind: value for (kind, _), (value, _) in rows.items()}
        == {
            "work.faults": "10",
            "work.system-calls": "3",
            "work.take-instructions": "1000",
            "work.give-instructions": "100",
            "work.round-instructions": "1200.25",
        },
    )
    peak = ("memory.peak", CELL)
    _, rows, _ = written(Plant(rows={peak: "9000"}, reason=OWNER), MEMORY)
    expect("a write lowers the row of a better value", rows[peak] == ("8192", MEASURED))
    for kept, best, name in (
        ("15", "10", "lowers a row of 15 page faults to a best run of 10"),
        ("14", "14", "keeps a row of 14, because a best run of 10 is in its noise"),
        ("7", "7", "never raises a row, also when the best run is in the noise above it"),
    ):
        status, rows, _ = written(Plant(rows={("work.faults", CELL): kept}), WORK)
        expect(f"a write {name}", status == 0 and rows["work.faults", CELL] == (best, MEASURED))


def is_refused(plant: Plant, *words: str) -> bool:
    """Tell if a write of alloc-memory exits with 1 and the ledger keeps each row."""
    status, rows, _ = written(plant, MEMORY, *words)
    return status == 1 and rows == {key: (value, plant.reason) for key, value in plant.rows.items()}


def refused_write_cases(expect: testing.Expect) -> None:
    """Check each record and each call that lets a write change nothing (the write)."""
    high = Plant(rows={("memory.peak", CELL): "9000"})
    for name, plant in {
        "a worse value": Plant(rows={("memory.peak", CELL): "4096"}),
        "a cell that is gone": Plant(rows={("memory.peak", "gone/64B/64B/1t"): "1"}),
        "the record of a different program": replace(high, is_other_program=True),
        "two runs": replace(high, runs=2, values={CELL: {"memory.peak": (1, 1)}}),
        "a failed cell": replace(high, failed={"a": "b"}),
        "no record": replace(high, has_record=False),
    }.items():
        expect(f"a write with {name} is refused, and the ledger stays", is_refused(plant))
    expect("a write of the whole ledger takes no words of the owner", is_refused(high, "--reason", OWNER))


def raise_cases(expect: testing.Expect) -> None:
    """Check that the owner changes only the rows that the call names (the raise of a named row)."""
    peak, held, gone = ("memory.peak", CELL), ("memory.held-0s", CELL), ("memory.peak", "gone/64B/64B/1t")
    names = {key: f"{key[0]} | {key[1]}" for key in (peak, held, gone)}
    words = ("--reason", OWNER)
    worse = Plant(rows={peak: "4096", gone: "1", held: "4096"})
    both = ("--row", names[peak], "--row", names[gone])
    status, rows, text = written(worse, MEMORY, *both, *words)
    expect(
        "the owner raises one named row and removes another one, and no other row changes or comes",
        status == 0 and rows == {peak: ("8192", OWNER), held: ("4096", MEASURED)},
    )
    expect(
        "the output gives the old and the new value of each such row",
        f"raises the row '{names[peak]}' from 4,096 to 8,192" in text
        and f"removes the row '{names[gone]}', which was 1" in text,
    )
    one, good = Plant(rows={peak: "4096"}), Plant(rows={peak: "4096", held: "4096"})
    skipped = Plant(values={"a": KINDS}, rows={peak: "9000"}, skipped={CELL: "no large page"})
    for name, plant, call in (
        ("a broken row that the call does not name", worse, ("--row", names[peak], *words)),
        ("a cell with no kind", one, ("--row", CELL, *words)),
        ("a second named row with no finding", good, ("--row", names[peak], "--row", names[held], *words)),
        ("a row that is not in the ledger", one, ("--row", names[peak], "--row", names[gone], *words)),
        ("a reason of a different form", one, ("--row", names[peak], "--reason", "the change needs it")),
        ("the record of a different program", replace(one, is_other_program=True), ("--row", names[peak], *words)),
        ("a failed cell", replace(one, failed={"a": "b"}), ("--row", names[peak], *words)),
        ("a skipped cell", skipped, ("--row", names[peak], *words)),
    ):
        expect(f"a raise with {name} is refused, and the ledger stays", is_refused(plant, *call))


def main(argv: list[str]) -> int:
    """Run the cases (assay.core.testing)."""
    groups = [limit_cases, state_cases, record_cases, row_cases, write_cases, refused_write_cases, raise_cases]
    return testing.run("tests.guard.engines.buildsys.test_cell_budgets", argv, groups)
