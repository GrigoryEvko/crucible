"""The test of the nightly entry and of the release entry (assay.loop.entry).

`guard selftest tests.loop.test_entry` runs the test.  Each case writes one line.  Exit 0 when each case holds, else
1.

The cases hold the scope of each tier, and the jobs of a planted plan in their sequence.  They hold the budget of a
runner of evidence, the stop of a run at its deadline, and a step that cannot run.  They hold a job of tests in its
heavy step, which must not wait for its own lock.  They also hold the text of the report and the usage of the command.
A run removes each report other than the last ones of its tier.  A step of cmake builds the build of its preset with
no test, so the nightly entry compiles the aarch64 build and only the release entry runs its tests.  A job of tests
builds the layer units that the target all of its build leaves out.  --only keeps the jobs of its names.  The cases of
the usage hold also when the caller runs in a heavy step.
"""

import tempfile
import threading
import time
from pathlib import Path
from unittest import mock

from assay.core import git, jobserver, paths, testing
from assay.core.exit import ExitCode
from assay.loop import entry, fuzz, heavy, plan, tiers
from assay.loop.evidence import status as evidence_status
from assay.loop.evidence import store as evidence_store
from assay.loop.evidence import targets as evidence_targets
from assay.readers import ninja as ninja_reader
from assay.setup import pins as cmake_pin

GATE = tiers.Tier.GATE
NIGHTLY = tiers.Tier.NIGHTLY
RELEASE = tiers.Tier.RELEASE
CONFIGURE = tiers.PresetKind.CONFIGURE
TEST = tiers.PresetKind.TEST
# The budget of the job of tests_lock_cases(), in seconds.  A job that waits for its own lock uses all of it.
LOCK_BUDGET_S = 60.0
# The budget of the planted step of cmake of build_step_cases(), in seconds.  Its planted cmake ends at once.
BUILD_BUDGET_S = 60.0
# The most time that the case of the lease of a step of cmake waits for the end of the step while it holds a different
# lease.  It is only the guard against a hang: the verdict reads the outcome of the step, and not a time.
LEASE_LIMIT_S = 60.0


def planted_presets() -> tiers.Tiers:
    """Return planted presets: a parse preset, presets of each tier, a filtered test preset and a preset with a profile."""
    configure = (
        tiers.PresetTier(CONFIGURE, "base", GATE, configuration="x86_64-debug-asan", build=Path("build")),
        tiers.PresetTier(CONFIGURE, "parse", GATE, configuration="x", build=Path("build-parse"), is_parse=True),
        tiers.PresetTier(CONFIGURE, "profiled", RELEASE, build=Path("build-profiled"), uses_profile=True),
        tiers.PresetTier(CONFIGURE, "night", NIGHTLY, build=Path("build-night")),
        tiers.PresetTier(CONFIGURE, "narrow", NIGHTLY, build=Path("build-narrow")),
        tiers.PresetTier(CONFIGURE, "hand", tiers.Tier.MANUAL, "a person runs it", build=Path("build-hand")),
    )
    tests = (
        tiers.PresetTier(TEST, "base", GATE, configure="base", is_inherited=True),
        tiers.PresetTier(TEST, "again", NIGHTLY, configure="base", is_repeated=True),
        tiers.PresetTier(TEST, "narrow-some", NIGHTLY, configure="narrow"),
        tiers.PresetTier(TEST, "profiled", RELEASE, configure="profiled", is_inherited=True),
    )
    return tiers.Tiers(configure, tests, ())


def planted_plan(presets: tiers.Tiers) -> plan.Plan:
    """Return a planted plan of the presets, the steps of STEPS and two harnesses."""
    harnesses = plan.each_items(plan.Kind.HARNESS, ("trace", "region"), plan.harness_file)
    return plan.Plan((*plan.preset_items(presets), *plan.step_items(), *harnesses))


def scope_cases(expect: testing.Expect) -> None:
    """Hold the scope of each entry: each tier of ORDER up to its own tier (the scope)."""
    expect(
        "the nightly entry runs the items of the gate and of the nightly tier",
        entry.scope_of(NIGHTLY) == (GATE, NIGHTLY),
    )
    expect("the release entry runs the items of each tier of ORDER", entry.scope_of(RELEASE) == tiers.ORDER)


def jobs_cases(expect: testing.Expect) -> None:
    """Hold the jobs of a planted plan in their sequence (the work)."""
    presets = planted_presets()
    nightly = entry.jobs_of(planted_plan(presets), presets, NIGHTLY)
    release = entry.jobs_of(planted_plan(presets), presets, RELEASE)
    titles = [job.title for job in nightly]
    expect(
        f"the parse preset comes first, then the gate preset, then the nightly presets: {titles[:4]}",
        titles[:4] == ["parse parse", "tests base", "tests night", "preset-tests narrow"],
    )
    narrow = next(job for job in nightly if job.name == "narrow")
    expect("a preset with only a filtered test preset runs that test preset", narrow.test_presets == ("narrow-some",))
    expect(
        "a manual preset and a repeated test preset give no job",
        not any(job.name in ("hand", "again") for job in nightly),
    )
    expect("a release preset gives no job of the nightly entry", "tests profiled" not in titles)
    evidence = [job.name for job in nightly if job.kind is entry.JobKind.EVIDENCE]
    expect(
        f"the step evidence gives a runner of each class, in the sequence of TARGETS: {evidence}",
        evidence == [str(target.kind) for target in evidence_targets.TARGETS]
        and titles[-len(evidence) :] == [f"evidence {name}" for name in evidence],
    )
    expect(
        "a step of `loop evidence run` gives no step job",
        not any(job.step is not None and job.step.command[:3] == entry.EVIDENCE_WORDS for job in nightly),
    )
    campaigns = [job.item for job in nightly if job.step is not None and job.step.command[:2] == entry.FUZZ_WORDS]
    expect(f"a step with `each` gives one job of each item: {campaigns}", campaigns == ["region", "trace"])
    privileged = [job.name for job in nightly if job.step is not None and job.step.command[0] == entry.CTEST_WORD]
    expect(f"the nightly entry gives a job of the step bpf of ctest: {privileged}", privileged == ["bpf"])
    built = [job.name for job in nightly if job.step is not None and job.step.command[0] == entry.BUILD_WORD]
    expect(f"the nightly entry gives a job of the step aarch64-compile of cmake: {built}", built == ["aarch64-compile"])
    tree_jobs_cases(expect)
    release_titles = [job.title for job in release]
    profiled = release_titles.index("tests profiled")
    steps = [index for index, job in enumerate(release) if job.kind is entry.JobKind.STEP]
    first_runner = next(index for index, job in enumerate(release) if job.kind is entry.JobKind.EVIDENCE)
    expect(
        "the release entry runs the preset with a profile after each step and before the runners",
        all(index < profiled for index in steps) and profiled < first_runner,
    )
    expect(
        "the release entry also runs the steps of the release tier",
        any(job.step is not None and job.step.tier is RELEASE for job in release),
    )


def tree_jobs_cases(expect: testing.Expect) -> None:
    """Hold the jobs of the aarch64 build in the plan of this tree: a compile at night, and its tests at a release."""
    found, presets = entry.read_plan(paths.REPO_ROOT)
    names = ("aarch64", "aarch64-compile")
    nightly = [job.title for job in entry.jobs_of(found, presets, NIGHTLY) if job.name in names]
    release = [job.title for job in entry.jobs_of(found, presets, RELEASE) if job.name in names]
    expect(
        f"the nightly entry compiles the aarch64 build and runs none of its tests, and the release entry also runs "
        f"its tests: {nightly}, {release}",
        nightly == ["step aarch64-compile"] and release == ["preset-tests aarch64", "step aarch64-compile"],
    )
    aarch64 = next(item for item in found.items if item.kind is plan.Kind.PRESET and item.name == "aarch64")
    expect("the aarch64 preset and so the tests of its build keep the tier release", aarch64.tier is RELEASE)


def build_step_cases(expect: testing.Expect, directory: Path) -> None:
    """Hold a step of cmake: blocked with no build, else `cmake --build BUILD` in a lease, with no test (the build steps).

    The build has a graph of Ninja, and its cmake is a planted program that writes its words, MAKEFLAGS and
    CMAKE_BUILD_PARALLEL_LEVEL into a file.  The run of the step must not wait for the lease of a different job, as an
    exclusive heavy step does: the case holds such a lease of a private pool, and the run must end while it holds it.
    """
    step = next(item for item in plan.STEPS if item.command[0] == entry.BUILD_WORD)
    job = entry.Job(entry.JobKind.STEP, step.name, step=step)
    bare = entry.Runner(directory, NIGHTLY, 1, directory, tiers.Tiers((), (), ()))
    blocked = bare.build_step(job, directory / "bare", 1e18, {})
    expect(
        f"a step of cmake with no build directory of its preset is blocked: {blocked.summary}",
        blocked.state is entry.State.BLOCKED,
    )
    build = directory / "build-cross"
    build.mkdir()
    ninja_reader.graph_file(build).write_text("", encoding="utf-8")
    said = directory / "said.txt"
    cmake = directory / "cmake"
    cmake.write_text(
        f'#!/bin/sh\necho "$@" > "{said}"\necho "${{MAKEFLAGS:--}} ${{{heavy.BUILD_PARALLEL_VARIABLE}:--}}" >> "{said}"\n',
        encoding="utf-8",
    )
    cmake.chmod(0o755)
    preset = tiers.PresetTier(CONFIGURE, step.preset, RELEASE, build=build)
    runner = entry.Runner(directory, NIGHTLY, 1, directory, tiers.Tiers((preset,), (), ()))
    served = {jobserver.VARIABLE: "-j3 --jobserver-auth=fifo:/planted"}
    with (
        mock.patch.object(cmake_pin, "configured_program", return_value=str(cmake)),
        testing.environment_variable(heavy.BUILD_PARALLEL_VARIABLE, "7"),
    ):
        outcome = runner.build_step(job, directory / "built", time.monotonic() + BUILD_BUDGET_S, served)
    lines = said.read_text(encoding="utf-8").splitlines() if said.is_file() else []
    expect(
        f"a step of cmake runs the cmake of its build with --build and the build, MAKEFLAGS of the lease, no -j and "
        f"no {heavy.BUILD_PARALLEL_VARIABLE}: {lines}, {outcome.summary}",
        outcome.state is entry.State.PASSED and lines == [f"--build {build}", f"{served[jobserver.VARIABLE]} -"],
    )
    said.unlink()
    outcomes: list[entry.Outcome] = []
    with heavy.private_pool(), mock.patch.object(cmake_pin, "configured_program", return_value=str(cmake)):
        pool = heavy.host_pool()
        with heavy.leased(directory, 1, pool, lambda: 1e6) as other:
            worker = threading.Thread(
                target=lambda: outcomes.append(runner.run(0, job, time.monotonic() + BUILD_BUDGET_S)), daemon=True
            )
            worker.start()
            is_done = testing.wait_until(lambda: bool(outcomes), limit_s=LEASE_LIMIT_S)
            is_held = other is not None
        worker.join(LEASE_LIMIT_S)
    expect(
        f"the run of a step of cmake ends while a different job holds a lease, because the step holds a lease and no "
        f"exclusive heavy step: {[item.summary for item in outcomes]}",
        is_held and is_done and outcomes[0].state is entry.State.PASSED,
    )


def layer_unit_cases(expect: testing.Expect, directory: Path) -> None:
    """Hold the build of the layer units after the tests of a build (the layer units).

    The cmake of the build is a planted program that writes its words into a file and exits with the text of a second
    file.
    """
    build = directory / "build-layer"
    said = directory / "layer-said.txt"
    exits = directory / "layer-exits.txt"
    cmake = directory / "layer-cmake"
    cmake.write_text(f'#!/bin/sh\necho "$@" >> "{said}"\nexit "$(cat "{exits}")"\n', encoding="utf-8")
    cmake.chmod(0o755)
    runner = entry.Runner(directory, NIGHTLY, 1, directory, tiers.Tiers((), (), ()))
    job = entry.Job(entry.JobKind.TESTS, "base", build)
    command = f"--build {build} --target {entry.LAYER_REST_TARGET} -j 4"

    def after(tested: entry.Outcome, exit_code: int) -> tuple[entry.Outcome, list[str]]:
        """Return the outcome after the build of the layer units with the exit EXIT_CODE, and the calls of cmake."""
        said.unlink(missing_ok=True)
        exits.write_text(str(exit_code), encoding="utf-8")
        with mock.patch.object(cmake_pin, "configured_program", return_value=str(cmake)):
            deadline = time.monotonic() + BUILD_BUDGET_S
            outcome = runner.with_layer_units(tested, build, directory / "layer", deadline, 4)
        return outcome, said.read_text(encoding="utf-8").splitlines() if said.is_file() else []

    passed = entry.Outcome(job, entry.State.PASSED, "9 tests ran", ran=9)
    failed = entry.Outcome(job, entry.State.FAILED, "1 tests failed", ran=9, reruns=("ctest -R one",))
    stopped = entry.Outcome(job, entry.State.STOPPED, "the budget ended")
    expect(
        "a job whose tests pass builds the layer units and keeps its outcome", after(passed, 0) == (passed, [command])
    )
    outcome, calls = after(passed, 1)
    expect(
        f"a layer unit that does not compile makes the job fail with the command of its build: {outcome.summary}",
        outcome.state is entry.State.FAILED
        and outcome.ran == 9
        and outcome.reruns == (f"{cmake} {command}",)
        and calls == [command],
    )
    outcome, calls = after(failed, 1)
    expect(
        "a job whose tests fail builds the layer units too, and it gives the commands of the two failures",
        outcome.state is entry.State.FAILED
        and outcome.reruns == ("ctest -R one", f"{cmake} {command}")
        and calls == [command],
    )
    expect("a job that the budget stopped builds nothing more", after(stopped, 0) == (stopped, []))
    unreadable = runner.with_layer_units(passed, build, directory / "layer", 1e18, 4)
    expect(
        f"a build that names no cmake makes the job fail with the reason: {unreadable.summary}",
        unreadable.state is entry.State.FAILED and "names no cmake" in unreadable.summary,
    )


def row(item: str, value: float, unit_wall_s: float | None, key: str = "key") -> evidence_status.Row:
    """Return a planted row of `stress-passes` with a value, the wall time of one unit and a key."""
    return evidence_status.Row(
        evidence_targets.STRESS.rule, "repetition", "passes", item, "build", key, "", value, 10.0, 50.0, unit_wall_s
    )


def budget_cases(expect: testing.Expect) -> None:
    """Hold the time of a runner of evidence (the budget)."""
    known = [row("one", 4.0, 2.0), row("two", 10.0, 2.0)]
    expect(
        "a runner gets the time of the remaining units with the margin, when it is less than its part",
        entry.evidence_budget(known, False, 3600.0, 2) == max(entry.MINIMUM_RUNNER_S, 6 * 2.0 * entry.NEED_MARGIN),
    )
    expect(
        "the release target gives more remaining units",
        entry.evidence_budget(known, True, 36000.0, 1) == (46 + 40) * 2.0 * entry.NEED_MARGIN,
    )
    expect(
        "a runner never gets more than an equal part of the time that remains",
        entry.evidence_budget(known, True, 100.0, 4) == 25.0,
    )
    unknown = [row("one", 0.0, None)]
    expect("an item with no wall time gives the equal part", entry.evidence_budget(unknown, False, 900.0, 3) == 300.0)
    failed = evidence_status.Row(
        evidence_targets.STRESS.rule,
        "repetition",
        "passes",
        "bad",
        "build",
        "key",
        "",
        0.0,
        10.0,
        50.0,
        None,
        evidence_store.Failure("2026-10-17T00:00:00Z", "a race", ("ctest",), ()),
    )
    expect(
        "an item with a kept failure or no key is not open",
        not entry.is_open(failed, False) and not entry.is_open(row("bare", 0.0, None, key=""), False),
    )


def run_cases(expect: testing.Expect) -> None:
    """Hold the stop of a run at its deadline, and a step that cannot run (the budget, the work)."""
    now = [0.0]

    def planted_run(_index: int, job: entry.Job, _deadline: float) -> entry.Outcome:
        now[0] += 60.0
        return entry.Outcome(job, entry.State.PASSED, "planted", 60.0)

    jobs = [entry.Job(entry.JobKind.STEP, name) for name in ("one", "two", "three")]
    found = entry.run_jobs(jobs, planted_run, 100.0, lambda: now[0])
    expect(
        "a job that cannot start before the deadline does not run",
        [outcome.state for outcome in found] == [entry.State.PASSED, entry.State.PASSED, entry.State.NOT_RUN],
    )
    with tempfile.TemporaryDirectory(prefix="entry-") as directory:
        runner = entry.Runner(Path(directory), NIGHTLY, 1, Path(directory), tiers.Tiers((), (), ()))
        step = plan.Step("probe", NIGHTLY, ("guard", "check", "--rule", "x", plan.BUILD_OPTION), "a probe", "absent")
        blocked = runner.step(entry.Job(entry.JobKind.STEP, "probe", step=step), Path(directory) / "probe", 1e18)
        expect("a step whose build is not configured is blocked", blocked.state is entry.State.BLOCKED)
        runner.afl_tools = lambda: Path(directory)
        fuzz_step = next(item for item in plan.STEPS if item.command[:2] == entry.FUZZ_WORDS)
        job = entry.Job(entry.JobKind.STEP, fuzz_step.name, step=fuzz_step, item="region")
        campaign = runner.campaign(job, Path(directory) / "fuzz", 1e18)
        expect(
            f"a campaign with no afl-fuzz is blocked with the reason: {campaign.summary}",
            campaign.state is entry.State.BLOCKED and campaign.summary.startswith(f"the host has no {directory}"),
        )
        # afl-fuzz ends with 0 after it saves a crash.  The campaign of a fake afl-fuzz that saved one crash and
        # exited 0 fails, and its rerun replays the input.
        crash = Path(directory) / "out" / "afl" / "main" / "crashes" / "id:000000,sig:06"
        crash.parent.mkdir(parents=True)
        crash.write_bytes(b"crash")
        binary = Path(directory) / "test" / "fuzz" / "fuzz_region"
        crashed = entry.findings_outcome(
            job, fuzz.campaign_findings(Path(directory) / "out"), binary, Path(directory) / "fuzz.log"
        )
        expect(
            "a campaign that saved a crash fails, and its rerun is the command that replays the input",
            crashed is not None and crashed.state is entry.State.FAILED and crashed.reruns == (f"{binary} {crash}",),
        )
        expect(
            "a campaign that saved no input gives no outcome of its findings",
            entry.findings_outcome(
                job, fuzz.campaign_findings(Path(directory) / "none"), binary, Path(directory) / "fuzz.log"
            )
            is None,
        )
        expect(
            "the harnesses of the nightly campaigns hold no helper header such as tensor_meta_claims",
            "tensor_meta_claims" not in plan.harness_names(paths.REPO_ROOT)
            and "region" in plan.harness_names(paths.REPO_ROOT),
        )
        bpf_step = next(item for item in plan.STEPS if item.command[0] == entry.CTEST_WORD)
        runner.launcher = Path(directory) / "crucible-caps"
        unready = runner.privileged(entry.Job(entry.JobKind.STEP, bpf_step.name, step=bpf_step), Path(directory), 1e18)
        expect(
            f"a step of ctest with no launcher is blocked with one line of the reason and the fix: {unready.summary}",
            unready.state is entry.State.BLOCKED
            and unready.summary.startswith(f"the launcher {runner.launcher} does not exist.  ")
            and "\n" not in unready.summary,
        )
        report = Path(directory) / "junit.xml"
        report.write_text(
            '<testsuite><testcase name="good"/><testcase name="bad"><failure/></testcase></testsuite>', encoding="utf-8"
        )
        expect("the failed tests of a JUnit report are the failures", entry.failed_names(report) == ["bad"])
        expect("a report that does not read gives no failure", entry.failed_names(Path(directory) / "none") == [])
        build_step_cases(expect, Path(directory))
        layer_unit_cases(expect, Path(directory))
    expect(
        "a campaign takes the available CPUs that are not reserved, at most CAMPAIGN_CORES",
        entry.campaign_cpus(range(40), (0, 1, 2)) == tuple(range(3, 3 + entry.CAMPAIGN_CORES)),
    )


def tests_lock_cases(expect: testing.Expect) -> None:
    """Hold a job of tests in its heavy step: its `loop test` does not wait for the lock of the job (the work, 2).

    The job holds the lock of the heavy steps in the exclusive mode.  A lease of the slot pool asks for the same lock in
    the shared mode, so a `loop test` with a lease waits until the budget ends.  The case runs the real `loop test`
    through a planted master in a planted repository, with a private pool and with no MAKEFLAGS.  The build of the job
    has no CMake cache, so `loop test` stops with exit 2 after its decision about the lease.
    """
    with (
        tempfile.TemporaryDirectory(prefix="entry-lock-") as work_text,
        heavy.private_pool(),
        testing.environment_variable(jobserver.VARIABLE, None),
    ):
        work = Path(work_text)
        root = work / "main"
        root.mkdir()
        git.init(root)
        (root / "file.txt").write_text("one\n", encoding="utf-8")
        git.commit_all(root, "one")
        masters = root / "utils" / "bin"
        masters.mkdir(parents=True)
        (masters / "loop").symlink_to(paths.LOOP)
        build = root / "build"
        build.mkdir()
        ninja_reader.graph_file(build).write_text("", encoding="utf-8")
        logs = work / "logs"
        logs.mkdir()
        preset = tiers.PresetTier(CONFIGURE, "base", GATE, build=build)
        runner = entry.Runner(root, NIGHTLY, 2, logs, tiers.Tiers((preset,), (), ()))
        job = entry.Job(entry.JobKind.TESTS, "base", build)
        started = time.monotonic()
        outcome, _ = testing.captured(lambda: runner.run(0, job, started + LOCK_BUDGET_S))
        wall_s = time.monotonic() - started
        log = (logs / "00-tests-base.log").read_text(encoding="utf-8", errors="replace")
    expect(
        f"a job of tests runs `loop test` in its heavy step, and `loop test` does not wait for the lock of the job: "
        f"{outcome.state} after {wall_s:.1f} s of {LOCK_BUDGET_S:.0f} s, {outcome.summary}",
        outcome.state is entry.State.FAILED and wall_s < LOCK_BUDGET_S and "loop test: " in log,
    )


def report_cases(expect: testing.Expect) -> None:
    """Hold the text of the report of a run, and the removal of each report other than the last ones (the report)."""
    failing = evidence_status.Row(
        evidence_targets.MEASUREMENT.rule,
        "measurement",
        "runs",
        "bench_noisy",
        "build-bench",
        "key",
        "",
        0.0,
        3.0,
        10.0,
        None,
        evidence_store.Failure("2026-10-17T00:00:00Z", "a report over the limit", ("loop", "bench"), ()),
    )
    rows = [row(f"test_{index}", 1.0, 1.0) for index in range(3)] + [row("keyless", 0.0, None, key=""), failing]
    job = entry.Job(entry.JobKind.TESTS, "base", Path("build"))
    outcomes = [
        entry.Outcome(job, entry.State.FAILED, "1 tests failed", 12.0, 10, 90, ("ctest -R '^bad$'",)),
        entry.Outcome(entry.Job(entry.JobKind.STEP, "gauge"), entry.State.NOT_RUN, "the budget ended before the job"),
    ]
    facts = entry.RunFacts(NIGHTLY, "abc", 0, "host", "t0", "t1", 30.0, 60.0, Path("/r"))
    text = entry.report_text(facts, outcomes, rows, ("the build build-x gives no items",))
    expect("the report gives each job with its state", "failed   tests base" in text and "not run  step gauge" in text)
    expect("the report gives the command of a failure", "again: ctest -R '^bad$'" in text)
    expect(
        "the report gives each open item: short, a kept failure with its command, and no key",
        "short    stress-passes test_0: 1 of 10 passes" in text
        and "failure  bench-runs bench_noisy" in text
        and "again: loop bench" in text
        and "no key   stress-passes keyless" in text,
    )
    expect(
        "the totals give the jobs, the tests and the open items",
        "2 jobs: 0 passed, 1 failed" in text
        and "10 tests ran, 90 with a current pass" in text
        and "5 open items" in text,
    )
    expect("the report gives the problems of the builds", "problem: the build build-x gives no items" in text)
    shown = entry.report_text(facts, outcomes, rows, (), 1)
    expect("the printed report gives at most the shown lines of a class", "more lines of stress-passes" in shown)
    with tempfile.TemporaryDirectory(prefix="entry-reports-") as directory:
        base = Path(directory)
        for index in range(entry.KEPT_RUNS + 2):
            (base / f"nightly-2026101{index:02d}").mkdir()
        (base / "release-20261001").mkdir()
        entry.remove_old(base, NIGHTLY)
        kept = sorted(path.name for path in base.iterdir())
    expect(
        "a run keeps the last reports of its tier and no report of a different tier is removed",
        len(kept) == entry.KEPT_RUNS + 1 and "release-20261001" in kept and "nightly-202610100" not in kept,
    )


def host_step_cases(expect: testing.Expect) -> None:
    """Hold that the command of a step knows that the entry holds the whole host for it."""
    script = (
        "import sys\n"
        "from pathlib import Path\n"
        f"sys.path.insert(0, {str(paths.REPO_ROOT / 'utils')!r})\n"
        "from assay.loop import heavy\n"
        "sys.exit(0 if heavy.is_host_step(Path(__file__).resolve().parents[2]) else 3)\n"
    )
    files = {"utils/bin/loop": script.encode()}
    with git.scratch_repository(files) as root, tempfile.TemporaryDirectory(prefix="entry-") as logs:
        git.commit_all(root, "The first commit")
        runner = entry.Runner(root, NIGHTLY, 1, Path(logs), tiers.Tiers((), (), ()))
        step = plan.Step("probe", NIGHTLY, ("loop", "probe"), "a probe")
        outcome = runner.run(0, entry.Job(entry.JobKind.STEP, "probe", step=step), time.monotonic() + 60.0)
    expect(f"the command of a step has the whole host: {outcome.summary}", outcome.state is entry.State.PASSED)


def usage_cases(expect: testing.Expect) -> None:
    """Hold the usage errors of the command, and --plan on this tree (Usage).

    The group owns STEP_VARIABLE of assay.loop.heavy.  It removes the variable for its block, and it sets the variable
    only for the case of the refusal.
    """
    with testing.environment_variable(heavy.STEP_VARIABLE, None):
        expect("a budget of 0 is a usage error", entry.main(NIGHTLY, ["--budget-s", "0"]) == ExitCode.USAGE)
        with testing.environment_variable(heavy.STEP_VARIABLE, heavy.STEP_VALUE):
            refused = entry.main(NIGHTLY, ["--plan"])
        planned = entry.main(RELEASE, ["--plan"])
        only, printed = testing.captured(lambda: entry.main(NIGHTLY, ["--plan", "--only", "aarch64-compile"]))
        unknown, _ = testing.captured(lambda: entry.main(NIGHTLY, ["--plan", "--only", "no-such-job"]))
    expect("the entry refuses to run in a heavy step", refused == ExitCode.USAGE)
    expect("--plan prints the jobs of this tree and runs nothing", planned == ExitCode.OK)
    expect(
        f"--only keeps only the jobs of its names, and a name of no job is a usage error: {printed!r}",
        only == ExitCode.OK and printed.split("\n")[0] == "step aarch64-compile" and unknown == ExitCode.USAGE,
    )


def heavy_step_cases(expect: testing.Expect) -> None:
    """Hold the cases of usage_cases() when the caller runs in a heavy step, as a run of the suite in `loop heavy` does.

    `loop heavy` gives its command STEP_VARIABLE of assay.loop.heavy, and the launcher of a test passes each variable
    whose name starts with CRUCIBLE_ to the test (assay.loop.teststep).
    """

    def in_step(case: str, holds: bool) -> None:
        """Write the line of one case of usage_cases() with the condition of this group."""
        expect(f"in a heavy step, {case}", holds)

    with testing.environment_variable(heavy.STEP_VARIABLE, heavy.STEP_VALUE):
        usage_cases(in_step)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            scope_cases,
            jobs_cases,
            budget_cases,
            run_cases,
            tests_lock_cases,
            report_cases,
            host_step_cases,
            usage_cases,
            heavy_step_cases,
        ),
        is_lock_test=True,
    )
