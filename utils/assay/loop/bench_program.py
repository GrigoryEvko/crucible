"""bench_program — the program of a bench that no landing runs: its build, its commit and the digest of its sources.

`loop beside` and `loop cold-wakes` keep the rows of such a program (assay.loop.bench_rows).  A row names the commit of
the measured code, so the command builds the program itself, in the build of the preset bench of a tree with no change.
The digest tells two versions of the program apart, because a changed program changes its numbers as a changed code does.

`guard selftest tests.loop.test_beside` and `guard selftest tests.loop.test_cold_wakes` do the tests of the module.
"""

from __future__ import annotations

import hashlib
import os
import sys
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import git, proc
from assay.core import report as check_report
from assay.loop import bench

BUILD_JOBS = 64
DIGEST_LETTERS = 16


class ProgramError(Exception):
    """The program does not build, or its commit has no name.  The text tells what to do."""


@dataclass(frozen=True, slots=True)
class BenchProgram:
    """The program of a command: the name of the command, the bench target, and the sources that decide the work."""

    command: str
    target: str
    sources: tuple[str, ...]

    def path(self, tree: Path) -> Path:
        """Return the file of the program in the build of the preset bench of a tree."""
        return tree / bench.DEFAULT_BUILD / "bench" / self.target


def build_commands(program: BenchProgram, tree: Path, has_host: bool) -> list[list[str]]:
    """Return the commands that configure and build a program.

    They take a lease of the slot pool with `loop heavy`.  In a step that holds the host, such a lease would wait for the
    lock of the step itself, so they run as they are.
    """
    configure = ["cmake", "--preset", bench.DEFAULT_PRESET]
    build = ["cmake", "--build", str(tree / bench.DEFAULT_BUILD), "--target", program.target]
    if has_host:
        return [configure, [*build, "-j", str(BUILD_JOBS)]]
    leased = [sys.executable, str(tree / "utils" / "bin" / "loop"), "heavy", "-j", str(BUILD_JOBS), "--"]
    return [[*leased, *configure], [*leased, *build]]


def built(program: BenchProgram, tree: Path, should_build: bool, has_host: bool) -> Path:
    """Configure and build a program in the build of the preset bench of a tree, and return its path.

    Args:
        program: The program
        tree: The work tree
        should_build: False takes the program that the build holds
        has_host: True in a step that holds the whole host (is_host_step() of assay.loop.heavy)

    Raises:
        ProgramError: If a step fails, or the program does not exist
        proc.ToolFailed: If a step cannot start
    """
    path = program.path(tree)
    for words in build_commands(program, tree, has_host) if should_build else ():
        shown = " ".join(words[words.index("cmake") :])
        check_report.write_line(f"loop {program.command}: {shown}")
        done = proc.run(
            proc.Command(
                words,
                cwd=tree,
                timeout_s=proc.BUILD_S,
                stdout=proc.Output.DISCARD,
                stderr=proc.Output.INHERIT,
            )
        )
        if done.exit != 0:
            raise ProgramError(f"`{shown}` ends with {done.exit} in {tree}")
    if not os.access(path, os.X_OK):
        raise ProgramError(f"the program {path} is not there.  Leave --no-build out")
    return path


def clean_commit(tree: Path) -> str:
    """Return the whole name of HEAD of a tree, or "" for a tree with a changed file, whose code no commit holds.

    Raises:
        git.GitError: If git fails
    """
    return git.head(tree) if git.is_clean(tree) else ""


def digest_of_sources(tree: Path, names: Sequence[str]) -> str:
    """Return the digest of some sources of a tree, which tells two versions of a program apart.

    Complexity: linear in the bytes of the sources.

    Raises:
        ProgramError: If a source does not read
    """
    digest = hashlib.sha256()
    for name in names:
        try:
            content = (tree / name).read_bytes()
        except OSError as problem:
            raise ProgramError(f"the source {name} of the program does not read: {problem}") from None
        digest.update(f"{name} {len(content)}\n".encode())
        digest.update(content)
    return digest.hexdigest()[:DIGEST_LETTERS]
