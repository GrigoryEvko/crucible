"""preflight — run in a work tree the builds, tests and checks that the gate would run for its change.

Purpose
    The gate of `loop land` (assay.loop.gate) builds each configuration that
    a change can change, and a refusal costs a round of the gate of 20 to 40
    minutes.  `loop preflight` runs the same plan in the work tree of an
    agent, with the build directories of that tree, before the agent sends a
    tip.  Its refusals have the words of the refusals of the gate.

Usage
    loop preflight [-j N] [--parallel K] [--keep-going] [--all-configurations] [--v4]
                   [--budget-reason TEXT | ITEM=TEXT]... [--base REF]
    loop preflight --prune [--older-than DAYS]

      -j N                    The most jobs of the lease of one configuration, 32 by default (the slot pool)
      --parallel K            The most configurations that hold a lease at the same time, 2 by default
      --keep-going            Run each configuration after the first problem, in place of the stop of the gate
      --all-configurations    Select as `loop land --all-configurations` does
      --v4                    Select as `loop land --v4` does
      --budget-reason         The reason of a raise of a budget, as `loop land` takes it (the budgets)
      --base REF              The commit that the change starts from, in place of the merge base of HEAD and main
      --prune                 Remove the build directories of this tree that preflight made and that no run of it
                              used in the last DAYS days, 7 by default (the disk)

The change
    The change is the work tree against the base: each path that
    `git diff --name-only BASE` gives, and each untracked file that git does
    not ignore.  So a change that no commit holds yet counts too, as the
    build of the tree reads it.  The base is the merge base of HEAD and main,
    or --base.

The code of main
    The gate runs the code of the gate of main, not the code of the change
    (the driver of assay.loop.land).  So a copy of this module that is not the
    copy of the main work tree runs that copy, with the same words and
    --tree of this tree.  The selection is then the selection that the gate
    will make, through Gate.plan_of() of that copy.  Each step runs the
    masters of the work tree, as each step of the gate runs the masters of
    its warm tree.  --here runs this copy, for the test of the module.

The run
    The plan of Gate.plan_of() runs through the Step of the gate in the
    work tree (Gate.own_tree), with these differences:
      * No move of the tree, no removal of an untracked file, no reduce, no
        fold, no ratchet write, no raise and no lower.  The run writes no
        commit and no ledger.
      * The gate writes each built file that the change can change before
        its tests, and folds it into the commit.  The run writes it in the
        work tree in the same way, with no commit, and writes a line for
        each file that changed (PreflightStep).  So a test that reads a
        built file reads what it reads in the gate.
      * Each lease of the slot pool has the priority of a plain heavy step,
        not that of the gate (Gate.is_gate_lease).  --parallel bounds the
        leases of the run that hold slots at the same time (Gate.parallel).
        The lease of the default configuration takes no place of the bound,
        because each other run waits for its built files inside its lease
        (Step.leased()).
      * --keep-going runs each configuration after a problem
        (Gate.is_stop_on_problem).
    A build directory with no graph gets the configure of its preset, as in
    the gate.  The logs go to a run of the work directory of the tree in the
    cache (the logs of assay.loop.gate).

The verdict
    Each problem gives the line `loop preflight: REJECTED, PROBLEM` with the
    words of the problem of the gate, and each failing item gives a line.
    With a budget reason and only crossed rows of a budget, the line tells
    that the gate raises them (the raise of a budget of assay.loop.gate).
    The next line tells if the gate would accept the change.  When the run
    wrote a built file in the work tree, the last line names each such file:
    it is a tracked change that no commit holds, and the gate writes it, so
    the agent does not commit it.

The stop
    SIGTERM and SIGHUP stop a run as SIGINT does, in each of the two copies
    (the code of main).  The copy of the work tree sends SIGINT to the group
    of the copy of main and waits for its end.  The copy of main sets the
    stop event of its step, and the step stops each build and each test run,
    with its children (the stop of assay.loop.gate).  So a stopped run leaves
    no process that writes a build directory of the tree or that holds slots.
    A stopped run gives no verdict.  A configuration whose `loop test` ended
    before the stop keeps the records of its tests.  The next run builds a
    stopped configuration on from the objects that exist, and it runs each
    test of that configuration that has no record from an earlier run.

The cost
    Before the runs, the run writes a line for each configuration of
    objects of its plan, such as `default: 37 of 2176 units to build`.  The
    dry run of ninja gives the count (units_line()).  A build that is stale
    against HEAD, such as a build from before a rebase, compiles what the
    rebase changed too.

The disk
    A run that makes each build directory of its plan from nothing needs a
    lot of disk.  On 2026-12-12, a run of a change of the plugin built all 9
    configurations in fresh build directories of one tree, and the tree then
    held 40 GB.  The bench and fuzz build alone held 8.6 GiB, and the vessel
    build 2.0 GiB.  Check the free space of the disk before the first run in
    a tree, and run --prune when the work is done.
    The run writes a line with the size of each build directory of its
    plan, and it marks each one that it configured.  The state file of the
    work directory keeps each build directory that a run made and the time
    of its last use.  --prune removes such a directory when no run used it
    in the last DAYS days, and it never removes a directory that preflight
    did not make.

Exit 0 when the gate would accept the change, 1 when it would refuse it, 2 on a usage error, 4 when a step of the run
cannot start, and 130 when a signal stopped the run (the stop).

`guard selftest tests.loop.test_preflight` does a test of the module.
"""

import contextlib
import json
import os
import shutil
import signal
import sys
import tempfile
import threading
import time
from collections.abc import Callable, Iterator, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import cache, git, proc
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.loop import gate, heavy
from assay.readers import ninja as ninja_reader

# The copy of this module in a tree and the master that runs it (the code of main), and the limit of a run of the copy
# of the main work tree, in seconds.
MODULE_PATH = Path("utils/assay/loop/preflight.py")
MASTER_PATH = Path("utils/bin/loop")
DRIVER_S = 8 * proc.BUILD_S
# The directory of the work of preflight in the work root of the cache, and the state file of the build directories
# that the runs of a tree made (the disk).
WORK_NAME = "preflight"
STATE_FILE = "builds.json"
# The defaults of the options (usage).
DEFAULT_JOBS = 32
DEFAULT_PARALLEL = 2
DEFAULT_PRUNE_DAYS = 7.0
DAY_S = 24 * 3600.0
# The branch that gives the base of the change (the change).
MAIN_BRANCH = "main"
# The prefix of each line of the verdict.
VOICE = "loop preflight"


class PreflightError(Exception):
    """A step of preflight cannot start, such as a tree with no merge base with main."""


@dataclass(frozen=True, slots=True)
class Options:
    """The options of one call (usage)."""

    jobs: int = DEFAULT_JOBS
    parallel: int = DEFAULT_PARALLEL
    is_keep_going: bool = False
    is_every: bool = False
    is_v4: bool = False
    budget_reason: str = ""
    budget_rows: tuple[tuple[str, str], ...] = ()
    base: str = ""
    tree: Path | None = None
    is_here: bool = False
    is_prune: bool = False
    older_than_days: float = DEFAULT_PRUNE_DAYS


def parse(argv: Sequence[str]) -> Options:
    """Return the options of the words of a call (usage).

    Raises:
        SystemExit: If the words do not parse, with the usage error of argparse
    """
    from assay.core import cli

    parser = cli.parser("loop preflight", "run the plan of the gate in this work tree, with no commit")
    parser.add_argument("-j", "--jobs", type=int, default=DEFAULT_JOBS)
    parser.add_argument("--parallel", type=int, default=DEFAULT_PARALLEL)
    parser.add_argument("--keep-going", action="store_true")
    parser.add_argument("--all-configurations", action="store_true")
    parser.add_argument("--v4", action="store_true")
    parser.add_argument("--budget-reason", dest="reasons", action="append", default=[], metavar="TEXT")
    parser.add_argument("--base", default="")
    parser.add_argument("--tree", type=Path, default=None)
    parser.add_argument("--here", action="store_true")
    parser.add_argument("--prune", action="store_true")
    parser.add_argument("--older-than", type=float, default=DEFAULT_PRUNE_DAYS, metavar="DAYS")
    words = parser.parse_args(list(argv))
    plain = [item for item in words.reasons if "=" not in item]
    rows = tuple((item.split("=", 1)[0], item.split("=", 1)[1]) for item in words.reasons if "=" in item)
    return Options(
        max(1, words.jobs),
        max(1, words.parallel),
        words.keep_going,
        words.all_configurations,
        words.v4,
        plain[0] if plain else "",
        rows,
        words.base,
        words.tree.resolve() if words.tree is not None else None,
        words.here,
        words.prune,
        max(0.0, words.older_than),
    )


# ── The change ─────────────────────────────────────────────────────


def base_of(tree: Path, explicit: str) -> str:
    """Return the commit that the change of the tree starts from: --base, or the merge base of HEAD and main.

    Raises:
        PreflightError: If git gives no such commit
    """
    try:
        if explicit:
            return git.run(tree, "rev-parse", "--verify", f"{explicit}^{{commit}}").decode().strip()
        return git.run(tree, "merge-base", "HEAD", MAIN_BRANCH).decode().strip()
    except git.GitError as problem:
        raise PreflightError(f"the tree {tree} has no base of its change: {problem}.  Give --base REF") from None


def changed_paths(tree: Path, base: str) -> tuple[str, ...]:
    """Return each path of the change of the tree against the base, sorted: the diff and the untracked files.

    Complexity: one git diff and one git ls-files.

    Raises:
        git.GitError: If a git command fails
    """
    diff = git.run(tree, "diff", "--name-only", "--no-renames", base, "--").decode().split("\n")
    untracked = git.run(tree, "ls-files", "--others", "--exclude-standard").decode().split("\n")
    return tuple(sorted({path for path in (*diff, *untracked) if path}))


def candidate_of(tree: Path, options: Options) -> gate.Candidate:
    """Return the candidate of the change of the tree: its base, HEAD, the paths and the options of the selection.

    Raises:
        PreflightError: If the tree has no base of its change
        git.GitError: If a git command fails
    """
    base = base_of(tree, options.base)
    return gate.Candidate(
        base,
        git.head(tree),
        changed_paths(tree, base),
        is_every=options.is_every,
        title=f"the change of {tree.name}",
        budget_reason=options.budget_reason,
        budget_rows=options.budget_rows,
    )


# ── The disk ───────────────────────────────────────────────────────


def work_of(tree: Path) -> Path:
    """Return the work directory of the runs of a tree in the cache: its name and a short key of its path."""
    import hashlib

    key = hashlib.sha256(str(tree).encode()).hexdigest()[:12]
    return cache.work_root() / WORK_NAME / f"{tree.name}-{key}"


def read_state(work: Path) -> dict[str, dict[str, float]]:
    """Return the build directories that the runs of a tree made, each with the times of its make and its last use.

    A state file that does not read gives no directory, so --prune then removes nothing.
    """
    try:
        loaded = json.loads((work / STATE_FILE).read_text(encoding="utf-8"))
    except OSError, ValueError:
        return {}
    if not isinstance(loaded, dict):
        return {}
    return {
        str(name): {"made": float(times.get("made", 0.0)), "used": float(times.get("used", 0.0))}
        for name, times in loaded.items()
        if isinstance(times, dict)
    }


def write_state(work: Path, state: dict[str, dict[str, float]]) -> None:
    """Write the state file of the build directories of a tree, through a temporary file and a rename."""
    work.mkdir(parents=True, exist_ok=True)
    temporary = work / f"{STATE_FILE}.{os.getpid()}"
    temporary.write_text(json.dumps(state, indent=1, sort_keys=True), encoding="utf-8")
    temporary.replace(work / STATE_FILE)


def size_of(directory: Path) -> int:
    """Return the bytes of the disk that the files of a directory hold.  A file that goes during the walk counts 0.

    Complexity: one lstat of each file.
    """
    total = 0
    for parent, _, files in os.walk(directory):
        for name in files:
            with contextlib.suppress(OSError):
                total += os.lstat(os.path.join(parent, name)).st_blocks * 512
    return total


def gib(count: int) -> str:
    """Return a count of bytes as GiB with one decimal."""
    return f"{count / (1 << 30):.1f} GiB"


def pruned(tree: Path, work: Path, older_than_days: float, now: float) -> list[tuple[str, int]]:
    """Remove each build directory of the tree that preflight made and that no run used in the last days.

    Returns:
        The name and the freed bytes of each removed directory
    """
    state = read_state(work)
    removed: list[tuple[str, int]] = []
    for name, times in sorted(state.items()):
        directory = tree / name
        if now - times["used"] < older_than_days * DAY_S:
            continue
        freed = size_of(directory) if directory.is_dir() else 0
        shutil.rmtree(directory, ignore_errors=True)
        removed.append((name, freed))
        del state[name]
    write_state(work, state)
    return removed


# ── The run ────────────────────────────────────────────────────────


def default_compiles(graph: ninja_reader.Graph) -> set[int]:
    """Return the index of each compile edge that the default targets of a graph reach.

    Complexity: linear in the edges and their inputs.
    """
    reached: set[int] = set()
    pending = [graph.producer[path] for path in graph.defaults if path in graph.producer]
    while pending:
        index = pending.pop()
        if index in reached:
            continue
        reached.add(index)
        edge = graph.edges[index]
        pending.extend(graph.producer[path] for path in (*edge.inputs, *edge.order_only) if path in graph.producer)
    return {index for index in reached if ninja_reader.edge_kind(graph.edges[index].rule) == "compile"}


def units_line(name: str, build: Path) -> str:
    """Return the line of the units that the build of a configuration compiles before its tests (the cost).

    The count reads a dry run of the ninja of the build (`ninja -n`), which writes no log.  The dry run reads a copy
    of build.ninja in a temporary directory, with the build directory as its directory.  No edge writes that copy, so
    the dry run plans the units and not only the check of the globs of CMake, which is always dirty.  The total is
    each compile edge that the default targets reach.  The dry run plans with the graph that the build holds, before
    the configure of the run.  A build directory with no graph compiles each unit.  Complexity: one parse of
    build.ninja, one copy of it, and one stat of each file of the graph by ninja.
    """
    if not (build / gate.GRAPH_FILE).is_file():
        return f"{VOICE}: {name}: a new build directory, so each unit compiles"
    program = gate.ninja_of(build)
    if not program:
        return f"{VOICE}: {name}: the cache names no ninja, so the count of the units is not known"
    try:
        graph = ninja_reader.graph(build)
        with tempfile.TemporaryDirectory(prefix="preflight-graph-") as copy_dir:
            copy = Path(copy_dir) / gate.GRAPH_FILE
            shutil.copyfile(build / gate.GRAPH_FILE, copy)
            command = [program, "-n", "-C", str(build), "-f", str(copy)]
            completed = proc.run(proc.Command(command, timeout_s=proc.TOOL_S))
    except (ninja_reader.NinjaError, proc.ToolFailed, OSError) as problem:
        return f"{VOICE}: {name}: the count of the units is not known: {problem}"
    if completed.exit != 0:
        return f"{VOICE}: {name}: the dry run of ninja exits {completed.exit}, so the count of the units is not known"
    compiled = default_compiles(graph)
    planned = {
        graph.producer.get(words[-1], -1)
        for line in proc.decoded(completed.stdout, "surrogateescape").splitlines()
        if line.startswith("[") and (words := line.split())
    }
    return f"{VOICE}: {name}: {len(planned & compiled)} of {len(compiled)} units to build"


def plan_builds(plan: gate.Plan) -> list[str]:
    """Return the build directory of each configuration of the plan and of the other configurations, in sequence."""
    names = [run.configuration.build for run in plan.runs] + [item.build for item in plan.others]
    return list(dict.fromkeys(names))


@contextlib.contextmanager
def held_run(work: Path) -> Iterator[str]:
    """Hold the directory of the logs of a new run in the work directory of the tree (the logs of assay.loop.gate)."""
    (work / gate.LOGS).mkdir(parents=True, exist_ok=True)
    with gate.hold_run(work) as run:
        yield run


def verdict_lines(
    candidate: gate.Candidate, outcomes: Sequence[gate.Outcome], logs: Path, written: Sequence[str] = ()
) -> tuple[int, list[str]]:
    """Return the exit and the lines of the verdict of the outcomes of a run (the verdict).

    `written` names each built file that the run wrote in the work tree.  Such a file is a tracked change that no
    commit holds, so the last line names each one and tells that the gate writes it.
    """
    status, lines = judged_lines(candidate, outcomes, logs)
    if written:
        lines.append(f"{VOICE}: the run wrote {' '.join(written)}: the gate writes these files, so do not commit them")
    return status, lines


def judged_lines(candidate: gate.Candidate, outcomes: Sequence[gate.Outcome], logs: Path) -> tuple[int, list[str]]:
    """Return the exit and the lines of the verdict of the outcomes of a run, with no line of the built files."""
    problems = [problem for item in outcomes for problem in item.problems]
    if not problems:
        return ExitCode.OK, [f"{VOICE}: the gate would accept the change, logs in {logs}"]
    if candidate.has_budget_reason and gate.is_budget_round(list(outcomes)):
        lines = [f"{VOICE}: the gate raises the crossed row of a budget with the reason: {item}" for item in problems]
        return ExitCode.OK, [*lines, f"{VOICE}: the gate would accept the change with that raise, logs in {logs}"]
    items = dict.fromkeys(found for item in outcomes for found in item.items or item.problems)
    lines = [f"{VOICE}: REJECTED, {problem}" for problem in problems]
    lines += [f"{VOICE}: the failing item {item}" for item in items if item not in problems]
    lines.append(f"{VOICE}: the gate would refuse the change, logs in {logs}")
    return ExitCode.FINDINGS, lines


class PreflightStep(gate.Step):
    """The Step of the gate with a write of the built files into the work tree and no fold into a commit (the run)."""

    __slots__ = ()

    def fold_built(self, built_s: float, write_s: float) -> tuple[str, ...]:
        """Write a line for each built file that the write changed in the work tree, and give these files.

        The gate folds the same bytes into the commit that it lands, so the work tree then holds what the gate lands.
        `built_s` and `write_s` are the times of the build and of the writes.

        Raises:
            git.GitError: If a git command fails
        """
        tree = self.gate.tree
        written = tuple(sorted(git.work_changes(tree, "HEAD", list(self.candidate.built))))
        if not written:
            self.say(f"{VOICE}: the build gives the bytes of HEAD for {' '.join(self.candidate.built)}")
            return ()
        self.say(
            f"{VOICE}: wrote {' '.join(written)} in the work tree from the build of {gate.ALWAYS}, as the gate does "
            f"before it folds them into the commit: the build took {built_s:.0f} s, and the write took {write_s:.0f} s"
        )
        return written


def preflight(
    tree: Path, options: Options, work: Path | None = None, adjust: Callable[[gate.Gate], gate.Gate] | None = None
) -> int:
    """Run the plan of the gate for the change of the tree in the tree, write the verdict, and return the exit.

    `work` is the work directory of the runs, work_of() of the tree by default.  The root of the Gate is the main work
    tree, which holds the locks of the slot pool (assay.loop.heavy), as in the gate.  `adjust` gives the Gate of the
    run from the Gate of preflight, such as the Gate of a test with a planted root, slot pool and vessel.

    Raises:
        PreflightError: If the tree has no base of its change
        gate.GateError: If a step of the gate cannot start
        git.GitError: If a git command fails
    """
    work = work if work is not None else work_of(tree)
    candidate = candidate_of(tree, options)
    state = read_state(work)
    with held_run(work) as run:
        made_gate = gate.Gate(
            heavy.main_work_tree(tree),
            work,
            options.jobs,
            options.is_every,
            run=run,
            is_v4=options.is_v4,
            own_tree=tree,
            is_gate_lease=False,
            parallel=threading.BoundedSemaphore(options.parallel),
            is_stop_on_problem=not options.is_keep_going,
        )
        checker = adjust(made_gate) if adjust is not None else made_gate
        builds = (*gate.CONFIGURATIONS, *(() if checker.vessel is None else (checker.vessel,)))
        gate.repair_builds(tree, builds)
        based = proc.environment({git.CHANGE_BASE_VARIABLE: candidate.head})
        environment = {name: value for name, value in based.items() if name != git.CHANGE_BASE_VARIABLE}
        plan = checker.plan_of(candidate, based)
        planned = plan.candidate
        names = plan_builds(plan)
        made = [name for name in names if not (tree / name / gate.GRAPH_FILE).is_file()]
        objects = [*(run.configuration for run in plan.runs if run.mode is not gate.Mode.PARSE), *plan.others]
        for configuration in {item.name: item for item in objects}.values():
            check_report.write_line(units_line(configuration.name, tree / configuration.build))
        step = PreflightStep(checker, planned, environment)
        step.heal_parse_builds(plan.runs)
        if plan.is_each:
            step.always_ready.set()

        def others() -> tuple[gate.Run, ...]:
            """Return the runs of the other configurations of objects, after the build of ALWAYS."""
            return checker.other_plan(planned, plan.others, (), plan.is_each)

        has_always = any(run.configuration.name == gate.ALWAYS for run in plan.runs)
        outcomes = step.write_built() if planned.built and not has_always else []
        if not outcomes:
            outcomes = step.run_all(plan.runs, others if plan.others else None, False, False)
            step.require_problem(outcomes)
        now = time.time()
        for name in names:
            if name in made or name in state:
                entry = state.setdefault(name, {"made": now, "used": now})
                entry["used"] = now
            directory = tree / name
            if directory.is_dir():
                mark = ", made by this run" if name in made else ""
                check_report.write_line(f"{VOICE}: the build directory {name} holds {gib(size_of(directory))}{mark}")
        write_state(work, state)
        status, lines = verdict_lines(planned, outcomes, checker.logs, step.built)
    for line in lines:
        check_report.write_line(line)
    return status


# ── The code of main ───────────────────────────────────────────────


def driver_tree(root: Path) -> Path | None:
    """Return the main work tree when this module is not its copy there, else None (the code of main)."""
    main_tree = heavy.main_work_tree(root)
    if Path(__file__).resolve() == (main_tree / MODULE_PATH).resolve():
        return None
    return main_tree


def run_driver(main_tree: Path, tree: Path, argv: Sequence[str]) -> int:
    """Run the same words with the copy of the main work tree and --tree of this tree, and return its exit."""
    command = [sys.executable, str(main_tree / MASTER_PATH), "preflight", *argv, "--tree", str(tree)]
    check_report.write_line(f"{VOICE}: the run takes the code of the gate of {main_tree}, as the gate does")
    completed = proc.run(
        proc.Command(command, timeout_s=DRIVER_S, stdout=proc.Output.INHERIT, stderr=proc.Output.INHERIT)
    )
    return heavy.exit_of(completed)


def run_or_prune(options: Options, argv: Sequence[str]) -> int:
    """Prune the build directories of the tree of a call, or run its plan in this copy or in the copy of main.

    Raises:
        PreflightError: If the tree has no base of its change
        gate.GateError: If a step of the gate cannot start
        git.GitError: If a git command fails
        proc.ToolFailed: If the copy of main cannot start, or it runs past its limit
    """
    tree = options.tree if options.tree is not None else git.toplevel(Path.cwd())
    if options.is_prune:
        for name, freed in pruned(tree, work_of(tree), options.older_than_days, time.time()):
            check_report.write_line(f"{VOICE}: removed the build directory {name}, {gib(freed)}")
        return ExitCode.OK
    main_tree = driver_tree(tree)
    if main_tree is not None and not options.is_here and options.tree is None:
        return run_driver(main_tree, tree, argv)
    return preflight(tree, options)


def main(argv: list[str]) -> int:
    """Run preflight in the work tree of the current directory, or prune its build directories.

    Args:
        argv: The words after `loop preflight`

    Returns:
        The exit status (usage)
    """
    options = parse(argv)
    try:
        with heavy.stop_signals_handled(signal.default_int_handler):
            return run_or_prune(options, argv)
    except KeyboardInterrupt:
        check_report.write_line(f"{VOICE}: a signal stopped the run, so it gives no verdict", is_error=True)
        return heavy.SIGNAL_EXIT_BASE + signal.SIGINT
    except PreflightError as problem:
        check_report.write_line(f"{VOICE}: {problem}", is_error=True)
        return ExitCode.USAGE
    except (gate.GateError, git.GitError, proc.ToolFailed, OSError) as problem:
        check_report.write_line(f"{VOICE}: {problem}", is_error=True)
        return ExitCode.TOOL_FAILED
