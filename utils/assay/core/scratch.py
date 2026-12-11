"""scratch — the temporary directories of the tools, and the sweep of those that an ended process left.

The owned directory
    owned_directory(label) makes a directory LABEL-PID-RANDOM in the
    temporary directory of the host, gives it to the block, and removes its
    tree at the end of the block, also on an exception.  PID is the process
    that made it.  A process that a signal such as SIGKILL ends runs no
    finally block, so its tree stays.

The sweep
    sweep(label) removes each tree LABEL-PID-... of the temporary directory
    whose process ended.  owned_directory() sweeps its label before it makes
    a directory, so the next run of a tool removes what a killed run left.
    The sweep keeps an entry when any of these holds:
      * Its name does not have the form LABEL-PID-..., with PID a number.
      * It is not a directory, or it is a symbolic link.
      * The user of this process does not own it.
      * The process PID still runs, or the probe cannot tell: the probe is
        os.kill(PID, 0), and only ProcessLookupError means ended.
    A process that runs again with a reused PID keeps the tree of the ended
    one until it ends too.  The error of one entry stops no sweep, and a
    tree that another sweep removes at the same time counts in no count.

Complexity: a sweep lists the temporary directory one time, and does a probe
and a status read for each entry of the label.
"""

import contextlib
import os
from collections.abc import Iterator
from pathlib import Path

# The two functions that make and remove trees import shutil and tempfile themselves, so a reader of TEST_LABEL, such
# as the key of the fixture store, pays no import of them.

# The label of the directory that the test launcher gives each test as its TMPDIR (the scratch of a test of
# assay.loop.teststep).  The key of a compile of the fixture store reads such a TMPDIR as one placeholder.
TEST_LABEL = "crucible-test"


def is_test_scratch(path: str) -> bool:
    """Return True when the path names an owned directory of the test launcher, LABEL-PID-RANDOM of TEST_LABEL."""
    return owner_of(os.path.basename(os.path.normpath(path)), TEST_LABEL) is not None


def owned_prefix(label: str) -> str:
    """Return the prefix of a name of an owned directory of this process: LABEL-PID-."""
    return f"{label}-{os.getpid()}-"


def owner_of(name: str, label: str) -> int | None:
    """Return the PID of a name LABEL-PID-..., or None for a name of another form."""
    head = f"{label}-"
    if not name.startswith(head):
        return None
    number, separator, _ = name[len(head) :].partition("-")
    if not separator or not number.isdigit():
        return None
    return int(number)


def has_ended(pid: int) -> bool:
    """Return True when no process PID runs.  A probe that cannot tell gives False."""
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    except OSError:
        return False
    return False


def sweep(label: str, root: Path | None = None) -> int:
    """Remove each tree LABEL-PID-... of root whose process ended, and return the count of trees removed.

    Args:
        label: The label of the trees, the first part of their names
        root: The directory to sweep.  The preset value is the temporary directory of the host

    Returns:
        The count of the trees that the sweep removed
    """
    import shutil
    import tempfile

    base = Path(tempfile.gettempdir()) if root is None else root
    try:
        names = sorted(os.listdir(base))
    except OSError:
        return 0
    removed = 0
    for name in names:
        pid = owner_of(name, label)
        if pid is None or pid == os.getpid() or not has_ended(pid):
            continue
        entry = base / name
        try:
            status = entry.lstat()
        except OSError:
            continue
        if not entry.is_dir() or entry.is_symlink() or status.st_uid != os.geteuid():
            continue
        shutil.rmtree(entry, ignore_errors=True)
        removed += 0 if entry.exists() else 1
    return removed


@contextlib.contextmanager
def owned_directory(label: str, root: Path | None = None) -> Iterator[Path]:
    """Sweep the label, make a directory LABEL-PID-RANDOM for the block, and remove its tree at the end.

    Args:
        label: The label of the directory
        root: The directory that holds it.  The preset value is the temporary directory of the host

    Yields:
        The directory
    """
    import shutil
    import tempfile

    base = Path(tempfile.gettempdir()) if root is None else root
    sweep(label, base)
    directory = Path(tempfile.mkdtemp(prefix=owned_prefix(label), dir=base))
    try:
        yield directory
    finally:
        shutil.rmtree(directory, ignore_errors=True)
