"""repetition — run each test of a build again in a time budget, and add each pass to the evidence of its key.

Selection
    run() reads the items of the class `stress-passes` of one build.  It
    selects the pending items (assay.loop.evidence.items, the pending items)
    of the nightly target, or with is_release of the release target.

Rounds
    A round runs each selected test one time with the ctest of the build, as
    `loop test` runs a test (assay.loop.affected, run_tests()).  After the
    round, the runner gives the planner of that module the tests again, as
    `loop test` does after a run (the read set of that module).  A traced run
    can give a test a new read set, and its pass then belongs to the key of
    that read set.  A test with inputs that changed during its run gets no
    pass.
      * A pass adds one sample with the quantity 1 and the wall time of the
        run, from the record of the test (assay.core.record).
      * A failure keeps the failure of its key: the repetition at that key,
        and the command that runs the test again until a failure occurs.
      * A test that ctest did not run gets nothing.
    The runner removes from the selection each test that gets its target or
    gives a failure.

Budget
    A round starts only when the time that the call used, with the wall time
    of the last round, stays in the budget.  Before the first round, the
    estimate is the largest wall time of one unit in the records of the
    selected items.  An item with no record gives no estimate.  A first round
    can then use more time than the budget, by its own time.

Digests
    A test prints the digest of each output that it computes through
    output_digest of fixy/check/Check.h: one line "crucible-digest VALUE
    NAME" (DIGEST_LINE).  ctest gets OUTPUT_LIMIT_BYTES as the limit of the
    output of a passed test, so the JUnit report of a round keeps each line.
    The runner reads the lines of each pass, and its sample holds the SHA-256
    of the sorted lines as the fact DIGEST_FACT.  Two legs compare them:
      * The address leg.  Each round is a new process, and the kernel gives
        it new bases of its stack, its heap and its maps.  A pass whose digest
        differs from the digest of the oldest kept sample at its key keeps a
        failure with the two digests.  The bases move by whole pages, so the
        runner also gives each round its own heap pad (pad_of_round()): the
        variable HEAP_PAD_ENV of assay.loop.teststep in the environment of
        the ctest run of the round, which the launcher gives each test of the
        build as the reserved argument --crucible-heap-pad.  A test with a
        digest line takes a block of that size from the heap at its start
        (src/fixy/check/Digest.cpp),
        so the later blocks of the heap get other bits below 12 too.  The
        launcher keeps the pad out of the key of the test.  The pad does not
        move a block that the allocator maps alone, and under
        AddressSanitizer it moves only the blocks of its own size class.
        AddressSanitizer moves the base of its heap in fewer rounds than the
        allocator of the C library, so the leg runs in default and in
        release-v3.
      * The thread leg.  A test that runs one form at some thread counts
        prints one NAME for each count.  Two values of one NAME in one run
        keep a failure at once.
    A test with no digest line gives its passes alone, as before.

Complexity: one run of ctest for each round, and the planner of assay.loop.affected for each selected test after
each round.  The read of the digest lines is linear in the bytes of the output of each test.

`guard selftest tests.loop.evidence.test_repetition` does a test of the module.
"""

import contextlib
import hashlib
import os
import re
import time
from collections.abc import Iterator, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import record as cost_record
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import affected
from assay.loop import teststep as test_launcher
from assay.loop.evidence import items as evidence_items
from assay.loop.evidence import store as evidence_store
from assay.loop.evidence import targets
from assay.readers import ctest as ctest_reader

# The directory of the selection file and of the JUnit report of a round, in the build directory.
STATE_DIRECTORY = "evidence"
# The line of one output digest that a test prints through output_digest of fixy/check/Check.h: the value of the
# digest, and the name of the output in the rest of the line (the digests).
DIGEST_LINE = re.compile(r"^crucible-digest ([0-9]+) (\S.*)$", re.MULTILINE)
# The fact of a pass sample that holds the digest of the digest lines of the run (the digests).
DIGEST_FACT = "digest"
# The bytes of the output of a passed test that ctest keeps in the JUnit report.  ctest keeps 1024 bytes by
# default and removes the rest, so a digest line after them would be lost (the digests).
OUTPUT_LIMIT_BYTES = 1 << 20
# The ctest arguments of a round.
ROUND_ARGUMENTS = ("--test-output-size-passed", str(OUTPUT_LIMIT_BYTES))
# The step of a heap pad and the count of its steps below one page: the pad of a round is a multiple of PAD_STEP_BYTES
# below PAD_STEPS * PAD_STEP_BYTES, as check_test_heap_pad of include/fixy/os/Args.h takes it (the digests).
PAD_STEP_BYTES = 16
PAD_STEPS = 256
# The odd factor of the steps of the pads of the rounds.  It is coprime to PAD_STEPS, so the rounds 1 to 255 give 255
# pads, each above zero.  The pad grows by 656 bytes from round to round, modulo one page: 10.25 lines of 64 bytes.
# So the rounds 1 to 10 move a later block by ten different counts of whole lines modulo 16 lines, the cycle of the
# bits 6 to 9 of an address.  A stride near 1024 bytes, such as 61, gives two near rounds the same bits.
PAD_STRIDE = 41


def pad_of_round(number: int) -> int:
    """Return the bytes of the heap pad of the round `number`, from 1 (the digests).

    A round that is a multiple of PAD_STEPS gives 0, and the test then takes no pad.
    """
    return PAD_STEP_BYTES * ((PAD_STRIDE * number) % PAD_STEPS)


@contextlib.contextmanager
def heap_pad(number: int) -> Iterator[None]:
    """Set the heap pad of the round `number` in the environment of this process, and restore the old value after it.

    The ctest run of the round takes the environment of this process (assay.loop.affected, run_tests()).
    """
    old = os.environ.get(test_launcher.HEAP_PAD_ENV)
    os.environ[test_launcher.HEAP_PAD_ENV] = str(pad_of_round(number))
    try:
        yield
    finally:
        if old is None:
            os.environ.pop(test_launcher.HEAP_PAD_ENV, None)
        else:
            os.environ[test_launcher.HEAP_PAD_ENV] = old


@dataclass(frozen=True, slots=True)
class Digests:
    """The output digests of one run of a test (the digests).

    `fact` is the SHA-256 of the sorted lines "NAME VALUE" of the run, or None when the run printed no digest line.
    `split` gives each name with two values or more in the run.
    """

    fact: str | None = None
    split: tuple[str, ...] = ()


def digests_of(output: str) -> Digests:
    """Return the output digests of the output of one run (the digests).

    Complexity: linear in the bytes of the output.
    """
    values: dict[str, set[str]] = {}
    for value, name in DIGEST_LINE.findall(output):
        values.setdefault(name, set()).add(value)
    if not values:
        return Digests()
    split = tuple(sorted(name for name, found in values.items() if len(found) > 1))
    lines = sorted(f"{name} {value}" for name, found in values.items() for value in found)
    return Digests(hashlib.sha256("\n".join(lines).encode()).hexdigest(), split)


def first_digest(record: evidence_store.Record) -> str | None:
    """Return the digest fact of the oldest kept sample of a record that holds one, or None."""
    for sample in record.samples:
        for fact, value in sample.facts:
            if fact == DIGEST_FACT:
                return value
    return None


def digest_problem(digests: Digests, first: str | None) -> str | None:
    """Return the summary of a failure of the digests of one run against the first digest of its key, or None."""
    if digests.split:
        return f"the test gave two values of the output digest {', '.join(digests.split)} in one run"
    if digests.fact is not None and first is not None and digests.fact != first:
        return f"the output digests of the test changed between two runs at its key: {first}, then {digests.fact}"
    return None


class Selected:
    """One selected test: its entry, its key, its evidence, its target, its kept failure and the wall time of one pass.

    The runner changes the key, the evidence and the failure after each round (the rounds).  The class is then a
    state and not a record.
    """

    __slots__ = ("has_failed_now", "has_failure", "key", "target", "test", "unit_wall_s", "value")

    def __init__(
        self,
        test: ctest_reader.TestEntry,
        key: str,
        value: float,
        target: float,
        has_failure: bool = False,
        unit_wall_s: float | None = None,
    ) -> None:
        """Hold the state of one selected test before the first round."""
        self.test = test
        self.key = key
        self.value = value
        self.target = target
        self.has_failure = has_failure
        self.has_failed_now = False
        self.unit_wall_s = unit_wall_s


@dataclass(frozen=True, slots=True)
class Outcome:
    """The result of the rounds: the rounds, the passes and the failures that they added, and the reason of the end.

    `round_s` gives the wall time of each round, in its sequence.
    """

    rounds: int = 0
    passes: int = 0
    failures: tuple[str, ...] = ()
    reason: str = ""
    selected: tuple[str, ...] = ()
    round_s: tuple[float, ...] = ()


def record_wall_s(build_dir: Path, name: str) -> float:
    """Return the wall time of the last run of a test from its record, or 0 when the test has no record."""
    try:
        return cost_record.read_test(Path(cost_record.test_record_file(build_dir, name))).cost.wall_s
    except cost_record.RecordError:
        return 0.0


def selection(
    keys: evidence_items.TestKeys, store: evidence_store.EvidenceStore, target: float, names: Sequence[str]
) -> list[Selected]:
    """Return each test that the rounds run (the selection).

    Complexity: the planner of assay.loop.affected for each test, and one read of the store for each item with a key.
    """
    by_name = {test.name: test for test in keys.tests}
    found = evidence_items.class_items(keys, targets.STRESS)
    return [
        Selected(
            by_name[candidate.item.name],
            candidate.item.key,
            candidate.value,
            target,
            candidate.has_failure,
            None if candidate.record is None else candidate.record.unit_wall_s,
        )
        for candidate in evidence_items.pending(found, store, target, names)
    ]


def rerun_words(build_dir: Path, name: str, repetitions: int) -> tuple[str, ...]:
    """Return the command that runs a test again until a failure occurs, at most as many times as its repetition."""
    return ("ctest", "--test-dir", str(build_dir), "-R", f"^{name}$", "--repeat", f"until-fail:{repetitions}")


def record_round(
    keys: evidence_items.TestKeys,
    store: evidence_store.EvidenceStore,
    chosen: Sequence[Selected],
    statuses: dict[str, ctest_reader.TestStatus],
    number: int,
    outputs: Mapping[str, str] | None = None,
) -> tuple[int, list[str]]:
    """Add the pass or keep the failure of each test of one round (the rounds), and return the passes and the failures.

    A pass holds the digest of its digest lines (the digests).  A pass whose digests fail keeps a failure too.

    Complexity: the planner of assay.loop.affected for each test of the round.
    """
    keys.forget()
    rule = targets.STRESS.rule
    passes, failures = 0, []
    for selected in chosen:
        name = selected.test.name
        status = statuses.get(name)
        if status not in (ctest_reader.TestStatus.RUN, ctest_reader.TestStatus.FAIL):
            continue
        after, is_current = keys.key_after_run(selected.test)
        if status == ctest_reader.TestStatus.RUN and is_current:
            selected.key = after
            digests = digests_of((outputs or {}).get(name, ""))
            facts: tuple[tuple[str, str], ...] = (("round", str(number)),)
            if digests.fact is not None:
                facts += ((DIGEST_FACT, digests.fact),)
            sample = evidence_store.Sample(evidence_store.now(), 1.0, record_wall_s(keys.build_dir, name), facts)
            record = store.add(rule, name, selected.key, sample)
            selected.value = record.value
            passes += 1
            problem = digest_problem(digests, first_digest(record))
            if problem is not None:
                failure = evidence_store.Failure(
                    evidence_store.now(),
                    problem,
                    rerun_words(keys.build_dir, name, int(selected.value) + 1),
                    (("round", str(number)),),
                )
                store.keep_failure(rule, name, selected.key, failure)
                selected.has_failure = True
                selected.has_failed_now = True
                failures.append(name)
        elif status == ctest_reader.TestStatus.FAIL:
            key = after or selected.key
            repetition = int(selected.value) + 1
            failure = evidence_store.Failure(
                evidence_store.now(),
                f"the test gave a failure in the repetition {repetition} at its key",
                rerun_words(keys.build_dir, name, repetition),
                (("repetition", str(repetition)), ("round", str(number))),
            )
            store.keep_failure(rule, name, key, failure)
            selected.has_failure = True
            selected.has_failed_now = True
            failures.append(name)
    return passes, failures


def run_rounds(
    keys: evidence_items.TestKeys,
    store: evidence_store.EvidenceStore,
    chosen: list[Selected],
    budget_s: float,
    jobs: int,
) -> Outcome:
    """Run rounds of the selected tests until each one gets its target or a failure, or the budget ends (the budget).

    Complexity: one run of ctest for each round.
    """
    started = time.monotonic()
    estimate = max((item.unit_wall_s or 0.0 for item in chosen), default=0.0)
    state_dir = keys.build_dir / STATE_DIRECTORY
    state_dir.mkdir(exist_ok=True)
    passes, failures = 0, []
    round_s: list[float] = []
    pending = list(chosen)
    reason = "each selected test has its target or a failure"
    while pending:
        used = time.monotonic() - started
        if used + estimate > budget_s:
            reason = f"the budget of {budget_s:g} s has no room for a round of {estimate:.1f} s after {used:.1f} s"
            break
        round_start = time.monotonic()
        entries = tuple(item.test for item in pending)
        layers = affected.serial_last(entries, affected.test_layers(entries, [entry.name for entry in entries], jobs))
        with heap_pad(len(round_s) + 1):
            status, statuses = affected.run_tests(
                keys.build_dir, layers, state_dir, jobs, list(ROUND_ARGUMENTS), entries
            )
        round_s.append(time.monotonic() - round_start)
        if not statuses:
            reason = f"ctest gave no JUnit report (exit code {status})"
            break
        try:
            outputs = ctest_reader.outputs(state_dir / "junit.xml")
        except ctest_reader.CtestError:
            outputs = {}
        added, failed = record_round(keys, store, pending, statuses, len(round_s), outputs)
        passes += added
        failures += failed
        estimate = time.monotonic() - round_start
        pending = [item for item in pending if item.value < item.target and not item.has_failed_now]
    selected = tuple(item.test.name for item in chosen)
    return Outcome(len(round_s), passes, tuple(failures), reason, selected, tuple(round_s))


def run(build_dir: Path, budget_s: float, is_release: bool, names: Sequence[str], jobs: int, target: float) -> ExitCode:
    """Select the tests of a build, run the rounds, and report (the selection, the rounds).

    Returns:
        OK when no round found a failure, FINDINGS when one did, MISSING_INPUT when the build cannot be read
    """
    try:
        keys = evidence_items.TestKeys(build_dir)
    except affected.RunnerError as problem:
        check_report.write_line(f"loop evidence run repetition: {problem}", is_error=True)
        return ExitCode.MISSING_INPUT
    store = evidence_store.EvidenceStore()
    chosen = selection(keys, store, target, names)
    entry = "release" if is_release else "nightly"
    check_report.write_line(
        f"loop evidence run repetition: {len(chosen)} tests of {build_dir} have less evidence than the {entry} target "
        f"{target:g}.  The budget is {budget_s:g} s"
    )
    outcome = run_rounds(keys, store, chosen, budget_s, jobs)
    check_report.write_line(
        f"loop evidence run repetition: {outcome.rounds} rounds added {outcome.passes} passes and "
        f"{len(outcome.failures)} failures.  The rounds stopped because {outcome.reason}"
    )
    for number, wall_s in enumerate(outcome.round_s, start=1):
        check_report.write_line(f"loop evidence run repetition: the round {number} took {wall_s:.1f} s")
    for name in outcome.failures:
        check_report.write_line(f"loop evidence run repetition: the test {name} gave a failure, and its key keeps it")
    return ExitCode.FINDINGS if outcome.failures else ExitCode.OK
