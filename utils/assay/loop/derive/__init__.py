"""loop derive — write each generated file of the tree and compare each one, or write, compare or print one.

usage: loop derive              write each generated file of REFRESH, then run each check of CHECKS
       loop derive --check      run each check of CHECKS, and write nothing
       loop derive TARGET [ARG]...

Refresh
    A commit that moves, renames or deletes a path can leave a generated file
    that names it, and two kinds of drift need a check:
      * A path goes dead.  A sentence of the guide names a file that is no
        longer there.  The rule prose-bans finds it.  A ledger row of such a
        file passes, and a write of its rule removes it.
      * The content goes stale while each path still resolves.  The mint
        inventory can stop counting a mint, and only a new write shows it.
        The rule derived-files compares each file that a target writes with
        the bytes that its target gives.
    `loop derive` writes each generated file of REFRESH, and then it runs
    each check of CHECKS.  The mint inventory and the row-hash golden read
    the build directory REPO_ROOT/build.  Run it before `git commit`.  It
    names each file that the writes changed, and those files belong in the
    same commit.  A change of the tree from before the run is not named.  A check that is
    still red after the writes reads a list that a person keeps, so it needs
    an edit and not a second run.

Targets
    TARGETS gives the module of each target.  The command calls the function
    main of that module with the words of the target and each ARG.  For a
    target with a write and a check, --write gives the words of its write
    and --check the words of its check, and each other ARG goes unchanged.

    mint-inventory    misc/mint-inventory.md, from the mint records of a build (--write, --check, --stdout,
                      --build-dir DIR)
    row-hashes        utils/tools/row_hash_golden.txt, the output of the program dump_row_hashes of a build
                      (--write, --check, --stdout, --build-dir DIR)
    witness-fixtures  the negative fixtures of the witness rows of utils/rule-table.txt (--write, --check)
    walk-units        test/layer/walk-checks.txt (--write, --check, --measure BUILD_DIR, --explain CHECK_FILE)
    header-lists      test/layer/walk-headers.cmake and test/permission-row-headers.cmake (--write, --check)
    header-costs      the heavy and light rows of utils/rule-table.txt (--write, --check, --measure BUILD_DIR
                      [HEADER...])
    aten-ops          vessel/torch/aten_op_table.h, from the PyTorch tree of TORCH_DIR
    vmlinux           include/crucible/perf/bpf/vmlinux.h for the BPF target of GCC, from a C dump of the BTF of a
                      kernel (--write [--dump FILE], --check)
    session-oracle    test/session_oracle/golden.csv and the tests that it gives: the modes regenerate, derive and
                      emit of utils/assay/oracle/runner.py

Exit 0 when each step passed, 1 when a check is still red, 2 on a usage error, or the value that main of a target
returns.
"""

from __future__ import annotations

import sys
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import git, proc
from assay.core.paths import GUARD, LOOP, REPO_ROOT


@dataclass(frozen=True, slots=True)
class Target:
    """One target: its module, the words before the words of the call, and the words of its write and its check."""

    module: str
    words: tuple[str, ...] = ()
    write: tuple[str, ...] | None = None
    check: tuple[str, ...] | None = None

    def translate(self, argv: Sequence[str]) -> list[str]:
        """Return the words for main of the module: --write and --check give their words, and each other word stays."""
        translated = list(self.words)
        for word in argv:
            if word == "--write" and self.write is not None:
                translated.extend(self.write)
            elif word == "--check" and self.check is not None:
                translated.extend(self.check)
            else:
                translated.append(word)
        return translated


TARGETS = {
    "mint-inventory": Target("assay.loop.derive.mint_inventory", (), ("--write",), ("--check",)),
    "row-hashes": Target("assay.loop.derive.row_hashes", (), ("--write",), ("--check",)),
    "witness-fixtures": Target("assay.loop.derive.witness_fixtures", (), ("--write",), ("--check",)),
    "walk-units": Target("assay.loop.derive.walk_units", (), ("--write",), ("--check",)),
    "header-lists": Target("assay.loop.derive.header_lists", (), ("--write",), ("--check",)),
    "header-costs": Target("assay.loop.derive.header_costs", (), ("--write",), ("--check",)),
    "aten-ops": Target("assay.loop.derive.aten_ops"),
    "vmlinux": Target("assay.loop.derive.vmlinux", (), ("--write",), ("--check",)),
    "session-oracle": Target("assay.oracle.runner"),
}
# The targets that the refresh writes, in this order.
REFRESH = ("mint-inventory", "row-hashes", "witness-fixtures", "walk-units", "header-lists", "header-costs")
# The build directory of the mint inventory and of the row-hash golden in the refresh.
BUILD = REPO_ROOT / "build"
# The checks of the refresh, in the order that a moved path breaks them: a label and a command.
CHECKS = (
    ("prose", (sys.executable, str(GUARD), "check", "--rule", "prose-bans")),
    ("derived files", (sys.executable, str(GUARD), "check", "--rule", "derived-files", "--build-dir", str(BUILD))),
)
LABEL_WIDTH = 34


def tree_state(root: Path) -> set[str]:
    """Return one line for each path that differs from HEAD: the hash of its content and the path, or - and the path.

    A path with no regular file, or a link, gives - and the path.  The writes
    run between two calls, and a path whose line changed between them is a
    path that the writes made, changed or deleted.  Complexity: linear in the
    number and the size of the changed files.

    Args:
        root: The tree

    Returns:
        The lines
    """
    paths = git.listed_paths(root, ["--modified", "--deleted", "--others", "--exclude-standard"])
    files = [path for path in paths if (root / path).is_file() and not (root / path).is_symlink()]
    lines = {f"- {path}" for path in paths if path not in set(files)}
    lines |= {f"{digest} {path}" for digest, path in zip(git.hash_files(root, files), files, strict=True)}
    return lines


def changed_paths(before: set[str], after: set[str]) -> list[str]:
    """Return each path whose line is in one state and not in the other, sorted."""
    return sorted({line.split(" ", 1)[1] for line in before ^ after})


def run_step(label: str, command: Sequence[str], root: Path) -> bool:
    """Run one step with its output captured, print its label and its verdict, and its output when it failed.

    Args:
        label: The name of the step in the report
        command: The command
        root: The working directory

    Returns:
        Whether the step passed.  A step that cannot start, or that runs past the limit TOOL_S of assay.core.proc,
        did not pass
    """
    print(f"  {label:<{LABEL_WIDTH}} ", end="", file=sys.stderr, flush=True)
    completed: proc.Completed | None
    try:
        completed = proc.run(proc.Command(list(command), timeout_s=proc.TOOL_S, cwd=root))
        failure = "" if completed.exit == 0 else f"exit {completed.exit}"
    except proc.ToolFailed as problem:
        completed, failure = problem.completed, str(problem)
    if not failure:
        print("ok", file=sys.stderr)
        return True
    print(f"FAILED ({failure})", file=sys.stderr)
    output = "" if completed is None else completed.out + completed.err
    for line in output.splitlines():
        print(f"      {line}", file=sys.stderr)
    return False


def refresh(root: Path, should_write: bool) -> int:
    """Write each generated file of REFRESH when should_write, then run each check, as the refresh tells.

    Args:
        root: The tree
        should_write: Whether to write the generated files first

    Returns:
        0 when each step passed, 1 when a step is red
    """
    failures = 0
    before: set[str] = set()
    if should_write:
        print("loop derive: writing", file=sys.stderr)
        before = tree_state(root)
        for name in REFRESH:
            failures += not run_step(name, (sys.executable, str(LOOP), "derive", name, "--write"), root)
    print("loop derive: checking", file=sys.stderr)
    for label, command in CHECKS:
        failures += not run_step(label, command, root)
    if should_write:
        rewritten = changed_paths(before, tree_state(root))
        if rewritten:
            print("\nloop derive: the writes changed these files, and they belong in the same commit:", file=sys.stderr)
            for path in rewritten:
                print(f"  {path}", file=sys.stderr)
    if failures:
        print(f"\nloop derive: {failures} step(s) still red after the writes.", file=sys.stderr)
        print(
            "A red that stays after a write reads a list that a person keeps, so it needs an edit and not a second "
            "run.",
            file=sys.stderr,
        )
        return 1
    print("\nloop derive: clean.", file=sys.stderr)
    return 0


def self_test() -> int:
    """Check the words of each target and the changed paths of two states of a planted repository.

    Returns:
        0 when every case holds, 2 otherwise
    """
    failures: list[str] = []

    def expect(name: str, holds: bool) -> None:
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            failures.append(name)

    expect(
        "--write and --check give the words of the target, and each other word stays",
        TARGETS["witness-fixtures"].translate(["--write"]) == ["--write"]
        and TARGETS["walk-units"].translate(["--check"]) == ["--check"]
        and TARGETS["mint-inventory"].translate(["--stdout"]) == ["--stdout"]
        and TARGETS["session-oracle"].translate(["emit"]) == ["emit"],
    )
    expect(
        "each target of the refresh has a write and a check",
        all(TARGETS[name].write is not None and TARGETS[name].check is not None for name in REFRESH),
    )
    with git.scratch_repository({"kept.txt": b"one\n", "changed.txt": b"one\n", "deleted.txt": b"one\n"}) as root:
        (root / "before.txt").write_text("an edit before the run\n", encoding="utf-8")
        before = tree_state(root)
        (root / "changed.txt").write_text("two\n", encoding="utf-8")
        (root / "deleted.txt").unlink()
        (root / "made.txt").write_text("new\n", encoding="utf-8")
        expect(
            "the changed paths are the files that the writes made, changed or deleted, and not an earlier edit",
            changed_paths(before, tree_state(root)) == ["changed.txt", "deleted.txt", "made.txt"],
        )

    if failures:
        print(f"loop derive --self-test: FAILED, {len(failures)} case(s) did not hold")
        return 2
    print("loop derive --self-test: every case holds.")
    return 0


def main(argv: list[str]) -> int:
    """Refresh, check, run the self-test, or run the module of one target.

    Args:
        argv: The words after the subcommand: nothing, --check, --self-test, or TARGET and the words for its module

    Returns:
        The exit status, or the value that main of the module returns
    """
    if not argv:
        return refresh(REPO_ROOT, should_write=True)
    if argv == ["--check"]:
        return refresh(REPO_ROOT, should_write=False)
    if argv == ["--self-test"]:
        return self_test()
    target = TARGETS.get(argv[0])
    if target is None:
        print(
            f"usage: loop derive [--check | TARGET [ARG]...]  (TARGET is one of: {', '.join(TARGETS)})", file=sys.stderr
        )
        return 2
    __import__(target.module)
    return sys.modules[target.module].main(target.translate(argv[1:]))
