"""The test of preflight (assay.loop.preflight).

`guard selftest tests.loop.test_preflight` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The cases run preflight on the planted repository of the test of the gate
(assay.tests.loop.test_gate), whose planted masters and builds give a
verdict with no compiler and no CMake.  The change of a tree must be its
diff against the base and its untracked files.  A clean run must give the
verdict of acceptance, write no commit and change no file of the tree.  A
red test must give the words of the refusal of the gate.  Each lease must
have the priority of a plain heavy step and no growth past its slice.  A
change that no commit holds must get its built file in the work tree, as
the gate writes it before its tests.  The count of the units to build must
count the dirty compile edges of the default targets, also when the check
of the globs makes build.ninja dirty.  --prune must remove only the old
build directories that preflight made.  A signal to the copy of a work tree
must stop the run of the copy of main and each process of its steps.
"""

import contextlib
import os
import shutil
import signal
import sys
import tempfile
import time
from collections.abc import Callable
from dataclasses import replace
from pathlib import Path
from unittest import mock

from assay.core import git, paths, proc, testing
from assay.loop import gate, heavy, preflight
from assay.readers import cmake as cmake_reader
from assay.readers import ninja as ninja_reader
from assay.tests.loop import test_gate as planted

# The ignore file of the planted tree, so the planted build directories are no untracked files of the change.
IGNORED = "build*/\n"
# The planted graph of the count of the units: two compile edges of the default target, one compile edge outside it,
# and, after GLOBS_MARK, the check of the globs, which is always dirty and makes build.ninja dirty.  The part before
# the mark builds the first unit.
GLOBS_MARK = "# globs\n"
UNITS_GRAPH = f"""rule CXX_COMPILER__unit_Debug
  command = cp $in $out
build a.o: CXX_COMPILER__unit_Debug a.cpp
build b.o: CXX_COMPILER__unit_Debug b.cpp
build c.o: CXX_COMPILER__unit_Debug c.cpp
build all: phony a.o b.o
default all
{GLOBS_MARK}rule VERIFY_GLOBS
  command = true
build globs_force: phony
build globs: VERIFY_GLOBS globs_force
build build.ninja: VERIFY_GLOBS globs
"""
# The planted master of a main work tree for the case of the stop.  With no --tree, it is the copy of a work tree.  It
# then runs the master again with --tree (the code of main).  With --tree, it writes its pid to run.pid and runs the
# plan with the Gate of a case.
STOP_MASTER = """import functools, os, pathlib, sys
sys.path.insert(0, "@UTILS@")
from assay.loop import preflight
from assay.tests.loop import test_preflight as cases
work = pathlib.Path("@WORK@")
if "--tree" in sys.argv:
    (work / "run.pid").write_text(f"{os.getpid()}\\n")
preflight.driver_tree = lambda root: work / "main"
preflight.preflight = functools.partial(preflight.preflight, work=work / "preflight", adjust=cases.adjusted(work))
sys.exit(preflight.main(sys.argv[2:]))
"""
# The most time that the case of the stop waits for the start and for the end of a process, in seconds.  It is only the
# guard against a hang, and the verdict does not read a time.
STOP_LIMIT_S = 60.0


def pid_in(path: Path) -> int:
    """Wait for the pid that a process writes to a file with a line end, and return it, or 0 when none comes."""
    is_written = testing.wait_until(
        lambda: path.is_file() and path.read_text(encoding="ascii").endswith("\n"), STOP_LIMIT_S
    )
    return int(path.read_text(encoding="ascii")) if is_written else 0


def planted_tree(work: Path, files: dict[str, str] | None = None) -> tuple[Path, str]:
    """Plant the repository of the test of the gate with an ignore file of the builds, and return it and its commit.

    `files` adds files to the planted tree.  The branch main names the planted commit, so the change of a later commit
    starts there (the change).
    """
    root = work / "repo"
    head = planted.planted_repository(root, {".gitignore": IGNORED, **(files or {})})
    git.run(root, "branch", "-f", preflight.MAIN_BRANCH, head)
    return root, head


def adjusted(work: Path) -> Callable[[gate.Gate], gate.Gate]:
    """Return the change of the Gate of a case: a root of the locks outside the tree, a planted slot pool, much memory
    and no vessel."""

    def adjust(made: gate.Gate) -> gate.Gate:
        """Return the Gate of the case from the Gate of preflight."""
        pool = planted.planted_pool(work)
        return replace(made, root=work / "locks", pool=pool, read=lambda: planted.MUCH_MEMORY_GB, vessel=None)

    return adjust


def change_cases(expect: testing.Expect) -> None:
    """Hold the change of a tree: the diff against the base, and the untracked files that git does not ignore."""
    with tempfile.TemporaryDirectory(prefix="preflight-change-") as work_text:
        work = Path(work_text)
        root, head = planted_tree(work)
        committed = planted.commit_change(root, "src/a.cpp", "int a;\n", "Change a source")
        (root / "src" / "b.cpp").write_text("int b;\n", encoding="utf-8")
        (root / "notes.txt").write_text("a note\n", encoding="utf-8")
        (root / "build").mkdir()
        (root / "build" / "out.txt").write_text("an output\n", encoding="utf-8")
        candidate = preflight.candidate_of(root, preflight.Options(base=head))
        expect(
            "the change holds the committed path, the untracked files and no ignored file, from the base to HEAD: "
            f"{candidate.changed}",
            candidate.changed == ("notes.txt", "src/a.cpp", "src/b.cpp")
            and candidate.head == head
            and candidate.commit == committed,
        )
        expect(
            "with no --base, the base is the merge base of HEAD and main, the planted commit",
            preflight.base_of(root, "") == head,
        )


def run_cases(expect: testing.Expect) -> None:
    """Hold a run: the verdict of acceptance with no write, and the words of the gate for a red test."""
    with tempfile.TemporaryDirectory(prefix="preflight-run-") as work_text:
        work = Path(work_text)
        root, head = planted_tree(work)
        planted.commit_change(root, "src/a.cpp", "int a;\n", "Change a source")
        for name, mode in {"build": "clean", **planted.OTHER_BUILDS}.items():
            planted.plant_build(work, root, name, mode)
        before = (git.head(root), git.run(root, "status", "--porcelain").decode())
        options = preflight.Options(base=head, jobs=planted.PLANTED_JOBS)
        with mock.patch.object(heavy, "leased", wraps=heavy.leased) as spy:
            status, printed = testing.captured(
                lambda: preflight.preflight(root, options, work / "preflight", adjusted(work))
            )
        leases = [bool(call.kwargs.get("is_gate")) or not call.kwargs.get("is_capped") for call in spy.call_args_list]
        after = (git.head(root), git.run(root, "status", "--porcelain").decode())
        holds = (
            status == 0
            and "loop preflight: the gate would accept the change" in printed
            and before == after
            and bool(leases)
            and not any(leases)
        )
        label = (
            f"a clean run gives the verdict of acceptance, writes no commit and changes no tracked file, and each of "
            f"its {len(leases)} leases has the priority of a plain heavy step and never grows past its slice"
        )
        expect(label if holds else f"{label}.  The output:\n{printed}", holds)
        planted.plant_build(work, root, "build", "broken")
        status, printed = testing.captured(
            lambda: preflight.preflight(root, options, work / "preflight", adjusted(work))
        )
        holds = (
            status == 1
            and "loop preflight: REJECTED, default: red alone too: test_broken, see " in printed
            and "loop preflight: the gate would refuse the change" in printed
        )
        label = "a red test gives the refusal with the words of the gate, and the verdict of a refusal"
        expect(label if holds else f"{label}.  The output:\n{printed}", holds)


def built_cases(expect: testing.Expect) -> None:
    """Hold the built files of a change that no commit holds: the run names the built file that the gate writes."""
    with tempfile.TemporaryDirectory(prefix="preflight-built-") as work_text:
        work = Path(work_text)
        root, head = planted_tree(work, {planted.INVENTORY: planted.STALE_INVENTORY})
        for name, mode in {"build": "clean", **planted.OTHER_BUILDS}.items():
            planted.plant_build(work, root, name, mode)
        (root / "build" / "inventory.txt").write_text(planted.BUILT_INVENTORY, encoding="utf-8")
        ledger = root / "utils" / "ledgers" / "mint.txt"
        ledger.parent.mkdir(parents=True, exist_ok=True)
        ledger.write_text("a change of the ledger of the mints\n", encoding="utf-8")
        options = preflight.Options(jobs=planted.PLANTED_JOBS)
        status, printed = testing.captured(
            lambda: preflight.preflight(root, options, work / "preflight", adjusted(work))
        )
        inventory = (root / planted.INVENTORY).read_text(encoding="utf-8")
        last = printed.strip().splitlines()[-1] if printed.strip() else ""
        holds = (
            status == 0
            and f"loop preflight: wrote {planted.INVENTORY} in the work tree" in printed
            and "loop preflight: the gate would accept the change" in printed
            and last
            == f"loop preflight: the run wrote {planted.INVENTORY}: the gate writes these files, so do not commit them"
            and git.head(root) == head
            and inventory == planted.BUILT_INVENTORY
        )
        label = (
            f"a change of an input of {planted.INVENTORY} that no commit holds writes the built file in the work tree "
            f"before the tests, as the gate does, with no commit, and the last line names it"
        )
        expect(label if holds else f"{label}.  The output:\n{printed}", holds)


def units_cases(expect: testing.Expect) -> None:
    """Hold the count of the units to build: the dry run counts the dirty compile edges of the default targets."""
    ninja = shutil.which("ninja")
    if ninja is None:
        expect("the host has a ninja for the count of the units to build", False)
        return
    with tempfile.TemporaryDirectory(prefix="preflight-units-") as work_text:
        build = Path(work_text) / "build"
        build.mkdir()
        cmake_reader.cache_file(build).write_text("", encoding="utf-8")
        cmake_reader.plant(build, cache={gate.NINJA_ENTRY: ninja})
        for name in ("a.cpp", "b.cpp", "c.cpp"):
            (build / name).write_text(f"// {name}\n", encoding="utf-8")
        ninja_reader.plant_graph(build, UNITS_GRAPH.split(GLOBS_MARK)[0])
        proc.require(proc.run(proc.Command([ninja, "-C", str(build), "a.o"], timeout_s=proc.TOOL_S)))
        ninja_reader.plant_graph(build, UNITS_GRAPH)
        line = preflight.units_line("default", build)
        fresh = preflight.units_line("tsan", build / "fresh")
        expect(
            f"the dry run counts the dirty unit of the default targets and no unit outside them: {line!r}, {fresh!r}",
            line == "loop preflight: default: 1 of 2 units to build"
            and fresh == "loop preflight: tsan: a new build directory, so each unit compiles"
            and not (build / ".ninja_log").read_text(encoding="utf-8").count("b.o"),
        )


def prune_cases(expect: testing.Expect) -> None:
    """Hold --prune: it removes an old build directory that preflight made, and no other directory."""
    with tempfile.TemporaryDirectory(prefix="preflight-prune-") as work_text:
        work = Path(work_text)
        tree = work / "tree"
        for name in ("build-old", "build-new", "build-own"):
            (tree / name).mkdir(parents=True)
            (tree / name / "object.o").write_bytes(b"\0" * 4096)
        now = time.time()
        state_dir = work / "state"
        preflight.write_state(
            state_dir,
            {
                "build-old": {"made": now - 30 * preflight.DAY_S, "used": now - 10 * preflight.DAY_S},
                "build-new": {"made": now - 30 * preflight.DAY_S, "used": now - preflight.DAY_S},
            },
        )
        removed = preflight.pruned(tree, state_dir, 7.0, now)
        expect(
            f"--prune removes only the build directory that preflight made and did not use for 7 days: {removed}",
            [name for name, _ in removed] == ["build-old"]
            and not (tree / "build-old").exists()
            and (tree / "build-new").is_dir()
            and (tree / "build-own").is_dir()
            and sorted(preflight.read_state(state_dir)) == ["build-new"],
        )


def stop_cases(expect: testing.Expect) -> None:
    """Hold the stop: a signal to the copy of a work tree ends the run of the copy of main and the child of a step."""
    for number in heavy.STOP_SIGNALS:
        with tempfile.TemporaryDirectory(prefix="preflight-stop-") as work_text:
            work = Path(work_text)
            root, head = planted_tree(work)
            planted.commit_change(root, "src/a.cpp", "int a;\n", "Change a source")
            for name, mode in {"build": "deep", **planted.OTHER_BUILDS}.items():
                planted.plant_build(work, root, name, mode)
            master = work / "main" / preflight.MASTER_PATH
            master.parent.mkdir(parents=True)
            marks = {"@UTILS@": str(paths.REPO_ROOT / "utils"), "@WORK@": str(work)}
            text = STOP_MASTER
            for mark, value in marks.items():
                text = text.replace(mark, value)
            master.write_text(text, encoding="utf-8")
            output = work / "output.txt"
            running = proc.start(
                proc.Command(
                    [sys.executable, str(master), "preflight", "--base", head],
                    timeout_s=proc.TOOL_S,
                    cwd=root,
                    env=proc.environment({"PYTHONDONTWRITEBYTECODE": "1"}),
                    stdout=output,
                    stderr=proc.Output.MERGE,
                )
            )
            run, child = pid_in(work / "run.pid"), pid_in(root / "build" / "deep.pid")
            try:
                os.kill(running.pid, number)
                has_ended = (
                    run != 0
                    and child != 0
                    and testing.is_gone(child, STOP_LIMIT_S)
                    and testing.is_gone(run, STOP_LIMIT_S)
                )
                status = running.wait().exit
            finally:
                # A run that the signal did not reach stops on SIGINT, with each process of its steps.
                if run and not testing.is_gone(run, 0.0):
                    with contextlib.suppress(ProcessLookupError):
                        os.kill(run, signal.SIGINT)
                    testing.is_gone(run, STOP_LIMIT_S)
            printed = output.read_text(encoding="utf-8", errors="replace")
            holds = (
                has_ended
                and status == heavy.SIGNAL_EXIT_BASE + signal.SIGINT
                and "loop preflight: a signal stopped the run, so it gives no verdict" in printed
                and "Traceback" not in printed
            )
            label = (
                f"{number.name} to the copy of a work tree stops the run of the copy of main and the child of a step "
                f"in a process group of its own, and gives no verdict: exit {status}"
            )
            expect(label if holds else f"{label}.  The output:\n{printed}", holds)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (change_cases, run_cases, built_cases, units_cases, prune_cases, stop_cases),
        is_lock_test=True,
    )
