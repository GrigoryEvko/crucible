"""The root of the repository and the masters, found from the location of this file.

This file is utils/assay/core/paths.py, and the root is three directories
above it.  Each module of the package gets the root from REPO_ROOT here.

REPO_ROOT is correct in each copy of the tree: a checkout, a git worktree, the warm
tree of the gate, and a self-test copy.  Git and the working directory of the
caller do not change the result.

listing() gives the entries of a directory, sorted.  The file system gives
the entries of a directory in a sequence that changes from one host to the
next host.  The rule determinism holds that a rule module sorts each listing.

RealPaths resolves many paths of a few directories with one resolution for
each directory.
"""

import os
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
# The three masters, the only commands of utils/.  A module that starts a
# command of the package starts one of them.
GUARD = REPO_ROOT / "utils" / "bin" / "guard"
LOOP = REPO_ROOT / "utils" / "bin" / "loop"
SETUP = REPO_ROOT / "utils" / "bin" / "setup"


def listing(directory: Path, pattern: str = "*") -> tuple[Path, ...]:
    """Return the entries of a directory that a pattern of pathlib matches, sorted by path.

    A pattern with "**" matches in the subdirectories too.  A missing
    directory gives no entry.  Complexity: O(n log n) for n entries.
    """
    return tuple(sorted(directory.glob(pattern)))


class RealPaths:
    """Give the path of os.path.realpath() for many paths, with one resolution for each directory.

    os.path.realpath() asks for the state of each component of each path.  An object of this class keeps the result of
    each directory, so a path of a known directory costs one question.  A link of a directory must not change while
    the object lives.
    """

    __slots__ = ("_directories",)

    def __init__(self) -> None:
        """Know no directory."""
        self._directories: dict[str, str] = {}

    def of(self, path: str) -> str:
        """Return the real path of a path.  Complexity: one lstat for a path of a known directory that is no link."""
        directory, name = os.path.split(path)
        if name in ("", os.curdir, os.pardir):
            return os.path.realpath(path)
        real = self._directories.get(directory)
        if real is None:
            real = self._directories[directory] = os.path.realpath(directory)
        joined = os.path.join(real, name)
        return os.path.realpath(joined) if os.path.islink(joined) else joined
