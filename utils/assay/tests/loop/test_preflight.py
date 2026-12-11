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
the gate writes it before its tests.  --prune must remove only the old
build directories that preflight made.
"""

import tempfile
import time
from collections.abc import Callable
from dataclasses import replace
from pathlib import Path
from unittest import mock

from assay.core import git, testing
from assay.loop import gate, heavy, preflight
from assay.tests.loop import test_gate as planted

# The ignore file of the planted tree, so the planted build directories are no untracked files of the change.
IGNORED = "build*/\n"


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


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(
        __name__.removeprefix("assay."), argv, (change_cases, run_cases, built_cases, prune_cases), is_lock_test=True
    )
