"""scratch — the temporary directories of the tools, and the sweep of what an ended process left.

The owned directory
    owned_directory(label) makes a directory LABEL-PID-NAMESPACE-RANDOM in the
    temporary directory of the host, gives it to the block, and removes its
    tree at the end of the block, also on an exception.  PID is the process
    that made it, and NAMESPACE is the number of its PID namespace.  A process
    that a signal such as SIGKILL ends runs no finally block, so its tree
    stays.

The sweep
    sweep(label) removes each tree LABEL-PID-... of the temporary directory
    whose process ended.  owned_directory() sweeps its label before it makes
    a directory, so the next run of a tool removes what a killed run left.
    The sweep keeps an entry when any of these holds:
      * Its name does not have the form LABEL-PID-NAMESPACE-..., with PID a
        number and NAMESPACE the PID namespace of this process.  A process of
        another namespace, such as one of the host for a container that shares
        the temporary directory, looks ended here, and its tree can be in use.
      * It is not a directory, or it is a symbolic link.
      * The user of this process does not own it.
      * The process PID still runs, or the probe cannot tell: the probe is
        os.kill(PID, 0), and only ProcessLookupError means ended.
    A process that runs again with a reused PID keeps the tree of the ended
    one until it ends too.  The error of one entry stops no sweep, and a
    tree that another sweep removes at the same time counts in no count.

The registrations of OpenMP
    The OpenMP runtime of LLVM, which PyTorch can load, registers each
    process in the file __KMP_REGISTERED_LIB_PID_UID of the shared memory of
    the host, and removes the file at the exit of the process.  A process
    that a signal ends leaves its file.  When a later process gets the same
    PID, its runtime opens that file, maps it and reads it, with no look at
    its size.  A process that a signal ends between the open of its file and
    the set of its size leaves an empty file.  A read of the map of an empty
    file is a SIGBUS, so the later process ends in its first step, with no
    text.  sweep_registrations() removes each such file of this user whose
    process ended.  A process that starts after the sweep then finds no file.
      * The probe of the PID comes directly before the removal of its file.
      * A file that another sweep removes at the same time is no error.
      * A process of another PID namespace that shares the directory looks
        ended here, and it can lose its file.  That does no harm.  The file
        only tells the runtime of a second copy of itself in the process.  A
        process whose file went away runs on, and it ends with no error.

Complexity: a sweep lists its directory one time, and does a probe for each
entry of the label.  The sweep of the trees also reads the status of each one.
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
# The directory where the C library keeps the shared memory of a name, and the name under which the OpenMP runtime of
# LLVM registers a process there, before the PID and the UID (the registrations of OpenMP).
SHARED_MEMORY = "/dev/shm"
REGISTRATION_LABEL = "__KMP_REGISTERED_LIB_"


def is_test_scratch(path: str) -> bool:
    """Return True when the path names an owned directory of the test launcher, LABEL-PID-... of TEST_LABEL."""
    return owner_of(os.path.basename(os.path.normpath(path)), TEST_LABEL) is not None


def pid_namespace() -> int:
    """Return the number of the PID namespace of this process, or 0 for a host with no /proc."""
    try:
        return os.stat("/proc/self/ns/pid").st_ino
    except OSError:
        return 0


def owned_prefix(label: str, pid: int | None = None) -> str:
    """Return the prefix of a name of an owned directory of a process of this PID namespace: LABEL-PID-NAMESPACE-.

    Args:
        label: The label of the directory
        pid: The process that owns it.  The preset value is this process
    """
    return f"{label}-{os.getpid() if pid is None else pid}-{pid_namespace()}-"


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
    """Remove each tree LABEL-PID-NAMESPACE-... of root whose process ended, and return the count of trees removed.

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
        names = sorted(name for name in os.listdir(base) if name.startswith(f"{label}-"))
    except OSError:
        return 0
    removed = 0
    for name in names:
        pid = owner_of(name, label)
        if pid is None or not name.startswith(owned_prefix(label, pid)) or not has_ended(pid):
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


def registered_pid(name: str) -> int | None:
    """Return the PID of a registration of OpenMP of this user, or None for another name."""
    number, separator, user = name.removeprefix(REGISTRATION_LABEL).partition("_")
    is_registration = name.startswith(REGISTRATION_LABEL) and separator and user == str(os.getuid())
    return int(number) if is_registration and number.isdecimal() else None


def sweep_registrations(root: str = SHARED_MEMORY) -> int:
    """Remove each registration of OpenMP in root whose process ended (the registrations of OpenMP).

    Args:
        root: The directory to sweep.  The preset value is the shared memory of the host

    Returns:
        The count of the files that the sweep removed
    """
    try:
        names = os.listdir(root)
    except OSError:
        return 0
    removed = 0
    for name in names:
        pid = registered_pid(name)
        if pid is None or not has_ended(pid):
            continue
        with contextlib.suppress(OSError):
            os.unlink(os.path.join(root, name))
            removed += 1
    return removed


@contextlib.contextmanager
def owned_directory(label: str, root: Path | None = None) -> Iterator[Path]:
    """Sweep the label, make a directory LABEL-PID-NAMESPACE-RANDOM for the block, and remove its tree at the end.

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
