"""The test of the rules alloc-memory, alloc-work and door-work (assay.guard.engines.buildsys.cell_budgets).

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

CELL = "pair/64B/64B/1t"
MEASURED = cell_budgets.MEASURED_REASON
OWNER = "the owner, 2026-12-24: the new table is worth one page"
MEMORY, WORK, DOOR = cell_budgets.MEMORY_RULE, cell_budgets.WORK_RULE, cell_budgets.DOOR_RULE
KINDS: cell_record.Kinds = {
    "memory.peak": (8192, 8192, 8192),
    "memory.mapped-peak": (0, 0, 0),
    "memory.live-peak": (64, 64, 64),
    "memory.held-0s": (4096, 4096, 4096),
    "work.mappings": (2, 2, 2),
    "work.faults": (11, 90, 10, 10, 10),
    cell_record.COMPACTED: (32, 64, 0, 0, 0),
    "work.system-calls": (3, 3, 3),
    "work.take-instructions": (1000, 1001, 1002),
    "work.give-instructions": (100, 100, 100),
    "work.round-instructions": (1200.25, 1200.5, 1201.75),
}
DOOR_KINDS: cell_record.Kinds = {
    "work.shard-instructions": (149.5, 149.5, 150),
    "work.call-instructions": (9, 9, 9),
    "code.instructions": (300, 300, 300),
    cell_record.COMPACTED: (0, 32, 0),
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
    """Return the values of CELL with other runs of one kind, or with no run of it.

    The other kinds are the ones of the suite of the kind.
    """
    suite_kinds = DOOR_KINDS if kind in DOOR_KINDS else KINDS
    kinds = {name: held for name, held in suite_kinds.items() if name != kind}
    return {CELL: {**kinds, kind: runs} if runs else kinds}


@contextlib.contextmanager
def built(plant: Plant, rule_id: str) -> Iterator[BuildContext]:
    """Write the build and the ledger of a plant in a throwaway tree, and give the context of a rule for the block."""
    with tempfile.TemporaryDirectory(prefix="test-cell-budgets-") as scratch:
        root = Path(scratch)
        build = root / "build-release-v3"
        planted.write_build(planted.Planted(kinds=[plant.configuration]), root, build)
        suite = cell_budgets.SUITES[rule_id]
        program = build / suite.program
        program.parent.mkdir(parents=True)
        program.write_text("the program of the build", encoding="utf-8")
        digest = "0" * 64 if plant.is_other_program else cell_record.digest_of(program)
        if not plant.has_program:
            program.unlink()
        if plant.has_record:
            record = cell_record.Cells(digest, plant.runs, plant.values, plant.notes, plant.skipped, plant.failed)
            cell_record.write_record(build, record, suite)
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
        "memory.held-1s": MEMORY,
        "memory.held-5s": MEMORY,
        "memory.held-10s": MEMORY,
        "memory.step-bytes": MEMORY,
        "work.mappings": MEMORY,
        "work.system-calls": WORK,
        "work.step-calls": WORK,
        "work.claimed-chunks": WORK,
        "code.instructions": DOOR,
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
    # The rule of each kind with noise, and the largest value that its row of 1,000 lets pass.
    noisy = {
        "work.take-instructions": (WORK, 1003),
        "work.give-instructions": (WORK, 1003),
        "work.round-instructions": (WORK, 1003),
        "work.shard-instructions": (DOOR, 1000.75),
        "work.call-instructions": (DOOR, 1000.75),
    }
    for kind, (rule_id, limit) in noisy.items():
        plant = Plant(rows={(kind, CELL): "1000"})
        passes, fails = (replace(plant, values=with_kind(kind, 2000, best, 2000)) for best in (limit, limit + 0.25))
        expect(f"{kind} can be {limit:,} with a row of 1,000", not kinds_of(passes, rule_id))
        expect(f"{kind} above that is worse", kinds_of(fails, rule_id) == ["worse"])
    # The share of 0.2 % is larger than one instruction from a row of 500 on.
    for kind in ("work.shard-instructions", "work.call-instructions"):
        for limit in (9, 499, 500, 1000):
            plant = Plant(values=with_kind(kind, limit + 1, limit + 1, limit + 2), rows={(kind, CELL): str(limit)})
            found, _ = findings_of(plant, DOOR)
            expect(
                f"one instruction more than a row of {limit} of {kind} is worse",
                [item.kind for item in found] == ["worse"] and f"1 more than its row of {limit:,}" in found[0].message,
            )
    judged = {kind for kinds in cell_budgets.KINDS.values() for kind in kinds}
    expect("a case holds the limit of each kind", judged == {*exact, *noisy, cell_record.FAULTS})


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
    worse, _ = findings_of(Plant(values={CELL: DOOR_KINDS}, rows={("code.instructions", CELL): "299"}), DOOR)
    expect(
        "a finding of door-work names the command of its suite",
        [item.kind for item in worse] == ["worse"]
        and f"loop cells build-release-v3 --suite door --cell {CELL}" in worse[0].message,
    )
    pop = ("work.call-instructions", "channel-pop")
    silent = Plant(values={"channel-pop": {cell_record.COMPACTED: (0, 0, 0)}}, rows={pop: "9"})
    status, kept, _ = written(silent, DOOR, "--row", " | ".join(pop), "--reason", OWNER)
    expect(
        "the row of a cell with no value in any run is absent, and the owner can remove it",
        kinds_of(silent, DOOR) == ["absent"] and status == 0 and kept == {pop: ("9", f"removed by {OWNER}")},
    )
    good = {
        "a kind that one of three runs gives": Plant(values=with_kind("memory.peak", 8192), rows=rows),
        "a value with no row": Plant(),
    }
    for name, plant in good.items():
        expect(f"{name} is no finding", not kinds_of(plant, MEMORY))
    expect("a line counts the values with no row", "4 values have no row" in findings_of(Plant(), MEMORY)[1])
    expect("a failed cell with no row is a finding", kinds_of(Plant(failed={"a": "b"}), WORK) == ["failed"])
    fresh = replace(skipped, rows={})
    found, _ = findings_of(fresh, MEMORY)
    expect(
        "a skipped cell with no row is one finding, which gives the reason of the skip",
        [item.kind for item in found] == ["skipped"]
        and all(word in found[0].message for word in (CELL, "has no row", "the host gives no large page", command)),
    )
    expect("a skipped cell with no row stops the write", written(fresh, MEMORY)[0] == 1)


def many_cases(expect: testing.Expect) -> None:
    """Check that one instruction more in many cells is a finding, and that the owner names each row (many losses)."""
    kind = "work.take-instructions"

    def crowd(count: int, others: int = 5) -> Plant:
        """Return a plant with `count` cells one instruction above their row, and some at their row."""
        values = {f"a{number}/1t": {kind: (29.0 if number < count else 28.0,) * 3} for number in range(count + others)}
        return Plant(values=values, rows={(kind, cell): "28" for cell in values})

    many = cell_record.COSTS[kind].many
    expect("one instruction more in 19 cells is noise", many == 20 and not kinds_of(crowd(many - 1), WORK))
    found, _ = findings_of(crowd(many), WORK)
    expect(
        "one instruction more in 20 cells is a finding for each of them, and none for the others",
        [item.kind for item in found] == ["many"] * many
        and "20 cells have a value of work.take-instructions that is one or more above their rows" in found[0].message
        and "gives 29 instructions, and its row is 28" in found[0].message,
    )
    mixed = crowd(many - 1)
    worse = {**mixed.values, "a0/1t": {kind: (40.0,) * 3}, "b/1t": {kind: (29.0,) * 3}}
    plant = replace(mixed, values=worse, rows={**mixed.rows, (kind, "b/1t"): "28"})
    expect("a cell that is worse counts too", sorted(kinds_of(plant, WORK)) == ["many"] * 19 + ["worse"])
    names = [word for number in range(many) for word in ("--row", f"{kind} | a{number}/1t")]
    status, rows, _ = written(crowd(many), WORK, *names, "--reason", OWNER)
    raised = [cell for (_, cell), (value, reason) in rows.items() if (value, reason) == ("29", OWNER)]
    expect("the owner raises the 20 rows by their names", status == 0 and len(raised) == many)
    status, rows, _ = written(crowd(many), WORK, *names[2:], "--reason", OWNER)
    expect(
        "a raise that leaves out one of them is refused",
        status == 1 and {value for value, _ in rows.values()} == {"28"},
    )


def confirmed_cases(expect: testing.Expect) -> None:
    """Check that an instruction count changes a row only when a second run agrees with it (the write)."""
    take = ("work.take-instructions", CELL)
    odd = Plant(values=with_kind(take[0], 700, 1000, 1001))
    status, rows, _ = written(odd, WORK)
    expect("one run that is far below the others gives no row", status == 0 and take not in rows and len(rows) == 4)
    _, rows, _ = written(replace(odd, rows={take: "900"}), WORK)
    expect("such a run lowers no row", rows[take] == ("900", MEASURED))
    _, rows, _ = written(replace(odd, values=with_kind(take[0], 700, 1000, 701), rows={take: "900"}), WORK)
    expect("two runs that agree lower the row", rows[take] == ("700", MEASURED))


def record_cases(expect: testing.Expect) -> None:
    """Check that each record that proves nothing about the program of the build is a finding (the findings)."""
    for rule_id, kind, value, kinds in (
        (MEMORY, "memory.peak", "8192", KINDS),
        (WORK, "work.faults", "10", KINDS),
        (DOOR, "code.instructions", "300", DOOR_KINDS),
    ):
        good = Plant(values={CELL: kinds}, rows={(kind, CELL): value})
        two_runs = {CELL: {name: held[:2] for name, held in kinds.items()}}
        unknown = {CELL: {**kinds, "work.waits": (1.0,)}}
        other_kinds = {CELL: KINDS if kinds is DOOR_KINDS else DOOR_KINDS}
        gone = replace(good, has_program=False)
        expect(f"{rule_id} passes the record of the present program", not kinds_of(good, rule_id))
        for finding, name, plant in (
            ("other-program", "the record of a different program", replace(good, is_other_program=True)),
            ("no-record", "a program with no record and no row", replace(good, has_record=False, rows={})),
            ("few-runs", "a record with two runs", replace(good, runs=2, values=two_runs)),
            ("no-cell", "a record with only a skip", replace(good, values={}, rows={}, skipped={CELL: "no page"})),
            ("input", "a record with an unknown kind", replace(good, values=unknown)),
            ("input", "a record with the kinds of a different suite", replace(good, values=other_kinds)),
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
        "a no-break space in the words": replace(good, reason=f"{OWNER}\N{NO-BREAK SPACE}now"),
        "a hidden character in the words": replace(good, reason=f"{OWNER}\N{ZERO WIDTH SPACE}"),
        "a tab in the words": replace(good, reason=f"{OWNER}\tnow"),
        "a double blank in the words": replace(good, reason=OWNER.replace(" new ", "  new ")),
    }
    russian = replace(good, reason="the owner, 2026-12-24: одна страница для новой таблицы")
    expect("the words of the owner can be Russian", not kinds_of(russian, MEMORY))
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
    _, rows, _ = written(Plant(values={CELL: DOOR_KINDS}), DOOR)
    door = {"work.shard-instructions": "149.5", "work.call-instructions": "9", "code.instructions": "300"}
    expect(
        "a write of door-work gives each value of its own record a row",
        rows == {(kind, CELL): (value, MEASURED) for kind, value in door.items()},
    )
    heads = {rule_id: cell_budgets.ledger_comment(rule_id).splitlines()[0] for rule_id in (MEMORY, DOOR)}
    expect(
        "the head of a ledger names the cells of its suite",
        "each cell of the allocator," in heads[MEMORY] and "of the loops and the channels," in heads[DOOR],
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


def unsettled_cases(expect: testing.Expect) -> None:
    """Check a count of page faults that does not stand: it is judged, and it changes no row (a value).

    Each run of the plant gives the same count, but the kernel compacted the memory beside one of them.
    """
    faults = ("work.faults", CELL)
    three = {CELL: {**with_kind("work.faults", 10, 10, 10)[CELL], cell_record.COMPACTED: (0, 32, 0)}}
    moved = Plant(values=three)
    status, rows, _ = written(moved, WORK)
    expect(
        "a write gives no row to page faults that do not stand, and a row to each other value",
        status == 0 and faults not in rows and len(rows) == 4,
    )
    status, rows, _ = written(replace(moved, rows={faults: "15"}), WORK)
    expect("a write does not lower a row to such a count", status == 0 and rows[faults] == ("15", MEASURED))
    removed = f"removed by {OWNER}"
    status, rows, _ = written(replace(moved, rows={faults: "15"}, reason=removed), WORK)
    expect("a write keeps a removed row with such a count", status == 0 and rows[faults] == ("15", removed))
    comes_back = written(replace(moved, rows={faults: "10"}, reason=OWNER), WORK)
    expect("a count that is equal to its row stands, and it changes no row", comes_back[1][faults] == ("10", OWNER))
    found, _ = findings_of(replace(moved, rows={faults: "5"}), WORK)
    expect(
        "such a count above its row is worse, and the finding gives the counts",
        [item.kind for item in found] == ["worse"]
        and found[0].message.endswith(
            "does not stand, because 2 of its 2 runs with no compaction beside them give the smallest count of 10, 10, 10"
        ),
    )
    found, _ = findings_of(Plant(rows={faults: "5"}), WORK)
    expect("the finding of a count that stands says no such thing", len(found) == 1 and "stand" not in found[0].message)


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
        "the owner raises one named row, a removed row keeps its value with the words, and no other row changes",
        status == 0 and rows == {peak: ("8192", OWNER), held: ("4096", MEASURED), gone: ("1", f"removed by {OWNER}")},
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


def removed_cases(expect: testing.Expect) -> None:
    """Check a removed row: it lets its value be absent, and it judges a value that comes back (the rows)."""
    peak, reason = ("memory.peak", CELL), f"removed by {OWNER}"
    other: dict[str, cell_record.Kinds] = {"fresh/64B/64MiB/1t": KINDS}
    removed = Plant(rows={peak: "8192"}, reason=reason)
    for name, plant in {
        "its cell": replace(removed, values=other),
        "its kind": replace(removed, values=with_kind("memory.peak")),
    }.items():
        expect(f"a removed row lets {name} be absent", not kinds_of(plant, MEMORY))
        _, rows, _ = written(plant, MEMORY)
        expect(f"a write keeps the row and the words when {name} is absent", rows[peak] == ("8192", reason))
    worse = replace(removed, rows={peak: "4096"})
    expect("a removed row judges a value that comes back", kinds_of(worse, MEMORY) == ["worse"])
    _, rows, _ = written(removed, MEMORY)
    expect("a value that comes back gives its row the reason of the gate", rows[peak] == ("8192", MEASURED))
    for name, wrong in {
        "of a different person": "removed by the change",
        "with no words": "removed by the owner, 2026-12-24:",
        "with two starts": f"removed by {reason}",
    }.items():
        expect(f"a removal {name} is a finding", kinds_of(replace(removed, reason=wrong), MEMORY) == ["input"])


def compared(before: tuple[str, str], after: tuple[str, str] | None) -> tuple[str, str, str]:
    """Compare two ledgers of one row, each a value and a reason, and return the line, the words and the refusal.

    An `after` of None is a ledger with no row.  The second ledger also holds a row of a new cell.
    """
    ledgers: list[rule_ledger.Ledger] = []
    for rows in ([(CELL, before)], [("new/64B/64B/1t", ("9", MEASURED)), *([(CELL, after)] if after else [])]):
        text = "".join(f"- | memory.peak | {value} | {cell} | {reason}\n" for cell, (value, reason) in rows)
        head = f"format 1\nrule {MEMORY}\n"
        ledgers.append(rule_ledger.parse(head + text, "a ledger", MEMORY, rule_registry.Policy.BASELINE))
    try:
        found = cell_budgets.owner_rows(MEMORY, *ledgers)
    except rule_ledger.LedgerError as problem:
        return "", "", str(problem)
    return "".join(row.line for row in found), "".join(row.words for row in found), ""


def comparison_cases(expect: testing.Expect) -> None:
    """Check that a ledger lets more pass than the one of its base only with words (the words of the owner)."""
    later, removal = "the owner, 2026-12-25: one more", f"removed by {OWNER}"
    start = f"RAISED BY THE OWNER {MEMORY}: memory.peak of {CELL} from 8,192 to"
    lines = {
        "a raise": (("8192", MEASURED), ("12288", OWNER), f"{start} 12,288: {OWNER}", OWNER),
        "a second raise": (("8192", OWNER), ("12288", later), f"{start} 12,288: {later}", later),
        "a removal": (("8192", MEASURED), ("8192", removal), f"{start} no limit: {removal}", OWNER),
        "a removal of a raised row": (("8192", later), ("8192", removal), f"{start} no limit: {removal}", OWNER),
        "a raise of a removed row": (("8192", removal), ("12288", later), f"{start} 12,288: {later}", later),
        "an equal row": (("8192", MEASURED), ("8192", MEASURED), "", ""),
        "a lower row": (("8192", OWNER), ("4096", MEASURED), "", ""),
        "a removed row that stays": (("8192", removal), ("8192", removal), "", ""),
        "a removed row that came back": (("8192", removal), ("8192", MEASURED), "", ""),
    }
    for name, (before, after, line, words) in lines.items():
        expect(f"{name} gives the right line and the bare words", compared(before, after) == (line, words, ""))
    refused = {
        "a raise with the reason of the gate": (("8192", MEASURED), ("8193", MEASURED), "from 8,192 to 8,193"),
        "a raise by half an instruction": (("28", MEASURED), ("28.5", MEASURED), "from 28 to 28.5"),
        "a raise with the words of a different person": (("8192", MEASURED), ("9000", "the change"), "'the change'"),
        "a row that is gone": (("8192", MEASURED), None, "is gone"),
        "a removed row that is gone": (("8192", removal), None, "is gone"),
        "a removal with a higher value": (("8192", MEASURED), ("9000", removal), "must keep its value"),
        "a removal with a lower value": (("8192", MEASURED), ("4096", removal), "must keep its value"),
        "a removed row with a higher value": (("8192", removal), ("9000", removal), "must keep its value"),
    }
    for name, (before, gone, text) in refused.items():
        line, _, refusal = compared(before, gone)
        expect(f"{name} is refused, and the refusal names the row", not line and text in refusal and CELL in refusal)


def ledger_of(*rows: tuple[str, str, str]) -> rule_ledger.Ledger:
    """Return a ledger of alloc-memory with a row of the kind memory.peak for each cell, value and reason."""
    text = "".join(f"- | memory.peak | {value} | {cell} | {reason}\n" for cell, value, reason in rows)
    return cell_budgets.parsed_ledger(MEMORY, f"format 1\nrule {MEMORY}\n{text}")


def fold_cases(expect: testing.Expect) -> None:
    """Check the ledger that the gate gives, and the form of each row (the words of the owner)."""
    before = ledger_of(("a/1t", "100", MEASURED), ("b/1t", "50", OWNER))
    folds = {
        "adds a row and lowers a row": (("a/1t", "90", MEASURED), ("b/1t", "50", OWNER), ("c/1t", "7", MEASURED)),
        "gives a raised row the reason of the gate": (("a/1t", "100", MEASURED), ("b/1t", "40", MEASURED)),
    }
    for name, rows in folds.items():
        expect(f"a fold that {name} is good", not cell_budgets.fold_refusal(MEMORY, before, ledger_of(*rows)))
    later = "the owner, 2026-12-25: more"
    worse = {
        "raises a row": (("a/1t", "101", MEASURED), ("b/1t", "50", OWNER)),
        "raises a row with words": (("a/1t", "101", later), ("b/1t", "50", OWNER)),
        "removes a row with words": (("a/1t", "100", f"removed by {later}"), ("b/1t", "50", OWNER)),
        "deletes a row": (("a/1t", "100", MEASURED),),
        "adds a row with words": (("a/1t", "100", MEASURED), ("b/1t", "50", OWNER), ("c/1t", "7", later)),
    }
    for name, rows in worse.items():
        refusal = cell_budgets.fold_refusal(MEMORY, before, ledger_of(*rows))
        expect(f"a fold that {name} is refused", "the write of the gate lets more pass in 1 rows" in refusal)
    for name, row in {
        "two numbers": ("a/1t", "8192/3", MEASURED),
        "no number": ("a/1t", "nan", MEASURED),
        "a wrong reason": ("a/1t", "8192", "the change needs it"),
    }.items():
        try:
            ledger_of(row)
            is_refused = False
        except ValueError:
            is_refused = True
        expect(f"parsed_ledger() refuses a row with {name}", is_refused)


def main(argv: list[str]) -> int:
    """Run the cases (assay.core.testing)."""
    groups = [
        limit_cases,
        state_cases,
        record_cases,
        row_cases,
        write_cases,
        unsettled_cases,
        many_cases,
        confirmed_cases,
        refused_write_cases,
        raise_cases,
        removed_cases,
        comparison_cases,
        fold_cases,
    ]
    return testing.run("tests.guard.engines.buildsys.test_cell_budgets", argv, groups)
