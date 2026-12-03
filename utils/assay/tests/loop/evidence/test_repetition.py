"""The test of the runner of the kind repetition (assay.loop.evidence.repetition).

`guard selftest tests.loop.evidence.test_repetition` runs the test.  Each case writes one line.  Exit 0 when each case
holds, else 1.

The cases run the rounds on the fake build tree of `loop test`.  A test with a pass in each round gets its target.  A
test with a failure keeps its failure and goes out of the selection.  A named test runs with a kept failure.  The
budget stops a round that has no room.  ASSAY_TEST_CTEST names the ctest of the fake build tree, else the pinned ctest
of PATH.
"""

import os
import tempfile
from pathlib import Path
from unittest import mock

from assay.core import cache, testing
from assay.loop import affected
from assay.loop import teststep as test_launcher
from assay.loop.evidence import items as evidence_items
from assay.loop.evidence import repetition, targets
from assay.loop.evidence import store as evidence_store
from assay.readers import ctest as ctest_reader
from assay.tests.loop.evidence.test_items import ctest_program

RULE = targets.STRESS.rule
NAMES = ("exe_ok", "exe_bad")


def round_cases(expect: testing.Expect) -> None:
    """Hold the rounds on the fake build tree (the selection, the rounds, the budget)."""
    ctest = ctest_program()
    expect("ASSAY_TEST_CTEST or the pinned ctest of PATH gives the ctest of the fake build tree", bool(ctest))
    if not ctest:
        return
    with tempfile.TemporaryDirectory(prefix="evidence-repetition-") as directory, cache.scratch_root():
        root = Path(directory)
        fake = affected.SelfTest(root, ctest)
        keys = evidence_items.TestKeys(fake.build_dir)
        store = evidence_store.EvidenceStore(root / "store")
        chosen = repetition.selection(keys, store, 2.0, NAMES)
        expect("the names select only the named tests", sorted(item.test.name for item in chosen) == sorted(NAMES))
        pads: list[str | None] = []
        real_run = affected.run_tests

        def recorded_run(
            build_dir: Path,
            layers: list[list[str]],
            state_dir: Path,
            jobs: int,
            ctest_arguments: list[str],
            tests: tuple[ctest_reader.TestEntry, ...] = (),
        ) -> tuple[int, dict[str, ctest_reader.TestStatus]]:
            pads.append(os.environ.get(test_launcher.HEAP_PAD_ENV))
            return real_run(build_dir, layers, state_dir, jobs, ctest_arguments, tests)

        before = os.environ.get(test_launcher.HEAP_PAD_ENV)
        with mock.patch.object(affected, "run_tests", side_effect=recorded_run):
            outcome = repetition.run_rounds(keys, store, chosen, 600.0, 4)
        expect(
            f"the ctest run of each round gets the heap pad of its round, and the pad goes after the rounds: {pads}",
            pads == [str(repetition.pad_of_round(1)), str(repetition.pad_of_round(2))]
            and pads[0] != pads[1]
            and os.environ.get(test_launcher.HEAP_PAD_ENV) == before,
        )
        by_name = {item.name: item for item in evidence_items.class_items(keys, targets.STRESS)}
        passed = store.read(RULE, by_name["exe_ok"].key)
        failed = store.read(RULE, by_name["exe_bad"].key)
        expect(
            f"a passing test reaches its target in two rounds: {outcome}",
            outcome.rounds == len(outcome.round_s) == 2
            and passed is not None
            and passed.value == 2.0
            and passed.failure is None,
        )
        expect(
            "a failing test keeps its failure with the repetition and the command that runs it again, and leaves",
            failed is not None
            and failed.failure is not None
            and ("repetition", "1") in failed.failure.facts
            and "^exe_bad$" in failed.failure.rerun
            and outcome.failures == ("exe_bad",),
        )
        again = repetition.selection(keys, store, 3.0, ())
        expect(
            "a test with a kept failure is not selected, and a test under the target is",
            "exe_bad" not in {item.test.name for item in again} and "exe_ok" in {item.test.name for item in again},
        )
        named = repetition.selection(keys, store, 3.0, ("exe_bad",))
        expect("a named test is selected also with a kept failure", [item.test.name for item in named] == ["exe_bad"])
        for item in again:
            item.unit_wall_s = 1000.0
        stopped = repetition.run_rounds(keys, store, again, 1.0, 4)
        expect(
            "a round with no room in the budget does not start", stopped.rounds == 0 and "has no room" in stopped.reason
        )


def digest_cases(expect: testing.Expect) -> None:
    """Hold the digests of a run and the two legs that compare them (the digests)."""
    first = repetition.digests_of("start\ncrucible-digest 17 sum_by_tree of float\ncrucible-digest 4 order\nend\n")
    reordered = repetition.digests_of("crucible-digest 4 order\ncrucible-digest 17 sum_by_tree of float\n")
    changed = repetition.digests_of("crucible-digest 17 sum_by_tree of float\ncrucible-digest 5 order\n")
    expect("a run with no digest line gives no fact", repetition.digests_of("passed\n") == repetition.Digests())
    expect(
        "the fact reads the lines alone, in no order of the output",
        first.fact is not None and first.fact == reordered.fact and first.split == (),
    )
    expect("a changed value changes the fact", changed.fact is not None and changed.fact != first.fact)
    expect(
        "a line that is not a digest line counts nothing",
        repetition.digests_of("crucible-digest x order\ncrucible-digest 4\n") == repetition.Digests(),
    )
    split = repetition.digests_of("crucible-digest 3 scan\ncrucible-digest 3 scan\ncrucible-digest 9 scan\n")
    expect("one name with two values in one run is the thread leg", split.split == ("scan",))
    expect(
        "the thread leg fails with no earlier run",
        (repetition.digest_problem(split, None) or "").startswith("the test gave two values"),
    )

    def record(*facts: str | None) -> evidence_store.Record:
        samples = tuple(
            evidence_store.Sample("at", 1.0, 0.1, (("round", "1"),) + (() if fact is None else (("digest", fact),)))
            for fact in facts
        )
        return evidence_store.Record(RULE, "planted", "key", float(len(samples)), samples)

    expect(
        "the oldest kept sample with a digest gives the first digest",
        repetition.first_digest(record(None, "aa", "bb")) == "aa" and repetition.first_digest(record(None)) is None,
    )
    expect("the same digest at the key passes", repetition.digest_problem(first, first.fact) is None)
    expect("a first run passes", repetition.digest_problem(first, None) is None)
    expect(
        "a digest that changed at the key is the address leg",
        "changed between two runs" in (repetition.digest_problem(changed, first.fact) or ""),
    )
    expect("a run with no digest line passes", repetition.digest_problem(repetition.Digests(), first.fact) is None)
    pads = [repetition.pad_of_round(number) for number in range(1, repetition.PAD_STEPS)]
    expect(
        "the rounds 1 to 255 give 255 pads, each a multiple of 16 above zero and below one page",
        len(set(pads)) == repetition.PAD_STEPS - 1 and all(0 < pad < 4096 and pad % 16 == 0 for pad in pads),
    )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (round_cases, digest_cases))
