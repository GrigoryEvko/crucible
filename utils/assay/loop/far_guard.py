"""far_guard — the trace of a test on the far host of the farm, which lets no test change the tree there.

A pass on the far host counts here only when a run here would give the same pass (the tests of assay.loop.farm).  The
near process compares each file that the test read.  This module extends the trace (assay.loop.tracer) for the two
things that such a list does not tell.

Changes
    The filter also stops each write-only open, and each call that makes, changes or removes a path.  When such a call
    would change a file outside the runtime roots (assay.loop.readset), the launcher answers EROFS in place of the
    kernel, and the trace is not complete.  So the tree of the far host stays as the near process sent it, and a test
    that changes the tree gives no pass there.  It runs again on the near host, where its files then are.
      * A call that would fail with no guard too goes to the kernel, such as a mkdir of a folder that is there, or an
        open below a folder that is not there.  The test then gets the same error as here.
      * When the launcher does not get the path of a call that can change a file, it refuses the call.
      * A change of a mode or a time through a descriptor, and each change through io_uring, are not stopped.

Probes
    The filter also stops each stat, access and readlink.  It gives an entry of the kind probe, for which only the type
    and the length of the file count.  So a test that asks for a file, and that takes a different way when it is not
    there, gives a different list on a far host without that file.  The list does not tell the times of a file.

`guard selftest tests.loop.test_far_guard` does a test of the module.
"""

import errno
import os

from assay.loop import readset, tracer

TYPE_CHECKING = False
if TYPE_CHECKING:
    from collections.abc import Mapping, Sequence

# The kinds of a change: a call that makes its path, one that needs its path, and one that does the two.
MAKE = "make"
ALTER = "alter"
REPLACE = "replace"
CHANGES = frozenset({MAKE, ALTER, REPLACE})
# The flags of an open that make or empty a file.  The values are the same on x86_64 and on aarch64.
O_CREAT = 0o100
O_EXCL = 0o200
O_TRUNC = 0o1000


def shapes(*places: tuple[str, int, int]) -> tuple[tracer.Shape, ...]:
    """Return the shape of each path of one call, from its kind, the index of its directory and that of its path."""
    return tuple(tracer.Shape(kind, directory, path, -1) for kind, directory, path in places)


# The calls that each architecture has with a directory descriptor.
PROBE_AT = shapes((readset.PROBE, 0, 1))
MAKE_AT = shapes((MAKE, 0, 1))
ALTER_AT = shapes((ALTER, 0, 1))
SYMLINK_AT = shapes((MAKE, 1, 2))
LINK_AT = shapes((ALTER, 0, 1), (MAKE, 2, 3))
RENAME_AT = shapes((ALTER, 0, 1), (REPLACE, 2, 3))
# The calls with a path from the working directory.
PROBE = shapes((readset.PROBE, -1, 0))
MAKE_ONE = shapes((MAKE, -1, 0))
ALTER_ONE = shapes((ALTER, -1, 0))

# The calls that the guard adds to those of the trace, by the machine and the number of the call.
CALLS: Mapping[str, Mapping[int, tuple[tracer.Shape, ...]]] = {
    "x86_64": {
        # stat, lstat, access, readlink, newfstatat, readlinkat, faccessat, statx, faccessat2
        **dict.fromkeys((4, 6, 21, 89), PROBE),
        **dict.fromkeys((262, 267, 269, 332, 439), PROBE_AT),
        # truncate, rmdir, unlink, chmod, chown, lchown, utime, setxattr, lsetxattr, removexattr, lremovexattr, utimes
        **dict.fromkeys((76, 84, 87, 90, 92, 94, 132, 188, 189, 197, 198, 235), ALTER_ONE),
        # fchownat, futimesat, unlinkat, fchmodat, utimensat, fchmodat2, setxattrat, removexattrat
        **dict.fromkeys((260, 261, 263, 268, 280, 452, 463, 466), ALTER_AT),
        # mkdir, mknod, mkdirat, mknodat
        **dict.fromkeys((83, 133), MAKE_ONE),
        **dict.fromkeys((258, 259), MAKE_AT),
        # creat, rename, link, symlink
        85: shapes((REPLACE, -1, 0)),
        82: shapes((ALTER, -1, 0), (REPLACE, -1, 1)),
        86: shapes((ALTER, -1, 0), (MAKE, -1, 1)),
        88: shapes((MAKE, -1, 1)),
        # renameat, renameat2, linkat, symlinkat
        **dict.fromkeys((264, 316), RENAME_AT),
        265: LINK_AT,
        266: SYMLINK_AT,
    },
    "aarch64": {
        # faccessat, readlinkat, newfstatat, statx, faccessat2
        **dict.fromkeys((48, 78, 79, 291, 439), PROBE_AT),
        # setxattr, lsetxattr, removexattr, lremovexattr, truncate
        **dict.fromkeys((5, 6, 14, 15, 45), ALTER_ONE),
        # unlinkat, fchmodat, fchownat, utimensat, fchmodat2, setxattrat, removexattrat
        **dict.fromkeys((35, 53, 54, 88, 452, 463, 466), ALTER_AT),
        # mknodat, mkdirat, symlinkat, linkat, renameat, renameat2
        **dict.fromkeys((33, 34), MAKE_AT),
        36: SYMLINK_AT,
        37: LINK_AT,
        **dict.fromkeys((38, 276), RENAME_AT),
    },
}


def open_change(flags: int) -> str:
    """Return the kind of the change of an open with some flags, or "" for an open that changes nothing."""
    if flags & tracer.PATH_ONLY:
        return ""
    is_write = bool(flags & (tracer.ACCESS_MODE | O_TRUNC))
    if flags & O_CREAT:
        return REPLACE if is_write and not flags & O_EXCL else MAKE
    return ALTER if is_write else ""


class FarTracer(tracer.Tracer):
    """The tracer of a test on the far host (the changes, the probes)."""

    def __init__(
        self, architecture: tracer.Architecture, roots: Sequence[str], calls: Mapping[int, tuple[tracer.Shape, ...]]
    ) -> None:
        """Prepare a filter that also stops the calls of the guard."""
        super().__init__(architecture, roots, calls)
        self.guarded = {**{number: (shape,) for number, shape in architecture.calls.items()}, **calls}

    def judge(self, ident: int, pid: int, number: int, arguments: Sequence[int]) -> int:
        """Record each path of a stop, and return EROFS for a call that would change a file outside the runtime roots."""
        for shape in self.guarded.get(number, ()):
            flags = self.flags_of(pid, shape, arguments)
            is_open = shape.kind == readset.READ
            change = open_change(flags) if is_open else shape.kind
            path = self.path_of(pid, shape, arguments, flags)
            if path is None or not self.is_valid(ident):
                continue
            if change in CHANGES and self.would_change(change, path, pid, is_open):
                self.is_complete = False
                return errno.EROFS
            is_probe = shape.kind in CHANGES or (is_open and tracer.is_only_write(flags))
            self.keep(readset.PROBE if is_probe else shape.kind, path, pid)
        return 0

    def blind_error(self, number: int, arguments: Sequence[int]) -> int:
        """Return EROFS for a call that can change a file, because the launcher does not know its path."""
        for shape in self.guarded.get(number, ()):
            is_open = shape.kind == readset.READ and shape.flags >= 0
            if shape.kind in CHANGES or (is_open and (shape.in_memory or open_change(arguments[shape.flags]))):
                return errno.EROFS
        return 0

    def would_change(self, change: str, path: str, pid: int, is_open: bool) -> bool:
        """Tell if a call changes a file outside the runtime roots.

        An open follows a link at the end of its path, and each other call works on the link itself.
        """
        folder, name = os.path.split(path.rstrip("/") or "/")
        real = self.real_path(path, pid) if is_open else os.path.join(self.real_path(folder, pid), name)
        if readset.is_runtime(real, self.roots) or not os.path.isdir(os.path.dirname(real)):
            return False
        return change == REPLACE or os.path.lexists(real) == (change == ALTER)
