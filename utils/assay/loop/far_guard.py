"""far_guard — the trace of a test on the far host of the farm, which lets no test change the tree there.

A pass on the far host counts here only when a run here would give the same pass (the tests of assay.loop.farm).  The
near process compares each file that the test read.  This module extends the trace (assay.loop.tracer) for the two
things that such a list does not tell.

Changes
    The filter also stops each write-only open, and each call that makes, changes or removes a path.  When such a call
    would change a file outside the runtime roots (assay.loop.readset), the launcher answers EROFS in place of the
    kernel, and the trace is not complete.  So the tree of the far host stays as the near process sent it, and a test
    that changes the tree gives no pass there.  It runs again on the near host, where its files then are.
      * The launcher follows a link at the end of a path when the kernel does it for that call.  So a link in the TMPDIR
        of the test is no way into the tree.
      * A call that would fail with no guard too goes to the kernel, such as a mkdir of a folder that is there, or an
        open below a folder that is not there.  The test then gets the same error as here.
      * When the launcher does not get the path of a call that can change a file, it refuses the call.
      * A change of a mode or a time through a descriptor is not stopped.
      * A thread that changes the text of a path between the read of the launcher and that of the kernel can pass the
        guard.  No answer to a stop can prevent that.

Probes
    The filter also stops each call that only asks for a path, such as a stat, an access, a readlink or the connect of
    a socket with a path.  It gives an entry of the kind probe, for which only the type and the length of the file
    count.  So a test that asks for a file, and that takes a different way when it is not there, gives a different list
    on a far host without that file.  The list does not tell the times of a file and its extended attributes.  A
    message to a socket with a path and no connect gives no entry.

Refused calls
    Some calls give a test a way to files that no stop of a path tells: a ring of io_uring, a mount, a different root,
    a handle of a file, and each call of a different architecture or of x32.  The launcher answers EPERM to them, and
    the trace is not complete.  So such a test runs on the near host.

`guard selftest tests.loop.test_far_guard` does a test of the module.
"""

import errno
import os
import socket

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
# The flags of a call with a directory descriptor for a link at the end of its path.
AT_SYMLINK_NOFOLLOW = 0x100
AT_SYMLINK_FOLLOW = 0x400
# The index of the path of a call whose path stands in the address of a socket, and the longest such address.
ADDRESS = -2
ADDRESS_SIZE = 110


class Step(tracer.Shape):
    """The arguments of one path of a call of the guard.

    `follows` tells if the kernel follows a link at the end of the path when the flags of the call do not tell it.
    """

    __match_args__ = ("kind", "directory", "path", "flags", "in_memory", "follows")
    follows: bool

    def __init__(self, kind: str, directory: int, path: int, flags: int = -1, follows: bool = False) -> None:
        """Hold the kind, the argument indexes and the rule for a link."""
        super(tracer.Shape, self).__init__(kind, directory, path, flags, False, follows)

    def is_followed(self, flags: int) -> bool:
        """Tell if the kernel follows a link at the end of the path of a call with some flags."""
        return bool(flags & AT_SYMLINK_FOLLOW) or (self.follows and not flags & AT_SYMLINK_NOFOLLOW)


# The calls that each architecture has with a directory descriptor.
PROBE_AT = (Step(readset.PROBE, 0, 1),)
MAKE_AT = (Step(MAKE, 0, 1),)
ALTER_AT = (Step(ALTER, 0, 1),)
SYMLINK_AT = (Step(MAKE, 1, 2),)
LINK_AT = (Step(ALTER, 0, 1, 4), Step(MAKE, 2, 3))
RENAME_AT = (Step(ALTER, 0, 1), Step(REPLACE, 2, 3))
# The change of a mode, an owner or an attribute, with no flags and with the index of its flags.
CHANGE_AT = (Step(ALTER, 0, 1, follows=True),)
CHANGE_FLAGS_2 = (Step(ALTER, 0, 1, 2, follows=True),)
CHANGE_FLAGS_3 = (Step(ALTER, 0, 1, 3, follows=True),)
CHANGE_FLAGS_4 = (Step(ALTER, 0, 1, 4, follows=True),)
# The calls with a path from the working directory.
PROBE = (Step(readset.PROBE, -1, 0),)
MAKE_ONE = (Step(MAKE, -1, 0),)
ALTER_ONE = (Step(ALTER, -1, 0),)
CHANGE_ONE = (Step(ALTER, -1, 0, follows=True),)
# The calls with the path behind other arguments: inotify_add_watch and fanotify_mark, bind and connect.
WATCH = (Step(readset.PROBE, -1, 1),)
MARK = (Step(readset.PROBE, 3, 4),)
BIND = (Step(MAKE, -1, ADDRESS),)
CONNECT = (Step(readset.PROBE, -1, ADDRESS),)

# The calls that have one number on each architecture.
COMMON: Mapping[int, tuple[Step, ...]] = {
    # faccessat2, getxattrat, listxattrat, file_getattr
    **dict.fromkeys((439, 464, 465, 468), PROBE_AT),
    # setxattrat, removexattrat, fchmodat2, file_setattr
    **dict.fromkeys((463, 466), CHANGE_FLAGS_2),
    452: CHANGE_FLAGS_3,
    469: CHANGE_FLAGS_4,
}
# The calls that the guard adds to those of the trace, by the machine and the number of the call.
CALLS: Mapping[str, Mapping[int, tuple[Step, ...]]] = {
    "x86_64": {
        **COMMON,
        # stat, lstat, access, readlink, statfs, getxattr, lgetxattr, listxattr, llistxattr
        **dict.fromkeys((4, 6, 21, 89, 137, 191, 192, 194, 195), PROBE),
        # newfstatat, readlinkat, faccessat, statx, name_to_handle_at
        **dict.fromkeys((262, 267, 269, 332, 303), PROBE_AT),
        # inotify_add_watch, fanotify_mark, bind, connect
        254: WATCH,
        301: MARK,
        49: BIND,
        42: CONNECT,
        # rmdir, unlink, lchown, lsetxattr, lremovexattr
        **dict.fromkeys((84, 87, 94, 189, 198), ALTER_ONE),
        # truncate, chmod, chown, utime, setxattr, removexattr, utimes
        **dict.fromkeys((76, 90, 92, 132, 188, 197, 235), CHANGE_ONE),
        # unlinkat, futimesat, fchmodat, fchownat, utimensat
        263: ALTER_AT,
        **dict.fromkeys((261, 268), CHANGE_AT),
        260: CHANGE_FLAGS_4,
        280: CHANGE_FLAGS_3,
        # mkdir, mknod, mkdirat, mknodat
        **dict.fromkeys((83, 133), MAKE_ONE),
        **dict.fromkeys((258, 259), MAKE_AT),
        # creat, rename, link, symlink
        85: (Step(REPLACE, -1, 0, follows=True),),
        82: (Step(ALTER, -1, 0), Step(REPLACE, -1, 1)),
        86: (Step(ALTER, -1, 0), Step(MAKE, -1, 1)),
        88: (Step(MAKE, -1, 1),),
        # renameat, renameat2, linkat, symlinkat
        **dict.fromkeys((264, 316), RENAME_AT),
        265: LINK_AT,
        266: SYMLINK_AT,
    },
    "aarch64": {
        **COMMON,
        # statfs, getxattr, lgetxattr, listxattr, llistxattr
        **dict.fromkeys((43, 8, 9, 11, 12), PROBE),
        # faccessat, readlinkat, newfstatat, statx, name_to_handle_at
        **dict.fromkeys((48, 78, 79, 291, 264), PROBE_AT),
        # inotify_add_watch, fanotify_mark, bind, connect
        27: WATCH,
        263: MARK,
        200: BIND,
        203: CONNECT,
        # lsetxattr, lremovexattr
        **dict.fromkeys((6, 15), ALTER_ONE),
        # setxattr, removexattr, truncate
        **dict.fromkeys((5, 14, 45), CHANGE_ONE),
        # unlinkat, fchmodat, fchownat, utimensat
        35: ALTER_AT,
        53: CHANGE_AT,
        54: CHANGE_FLAGS_4,
        88: CHANGE_FLAGS_3,
        # mknodat, mkdirat, symlinkat, linkat, renameat, renameat2
        **dict.fromkeys((33, 34), MAKE_AT),
        36: SYMLINK_AT,
        37: LINK_AT,
        **dict.fromkeys((38, 276), RENAME_AT),
    },
}
# The refused calls that have one number on each architecture: io_uring_setup, open_tree, move_mount, fsopen, fsmount,
# fspick, mount_setattr, open_tree_attr.
REFUSED_COMMON = frozenset({425, 428, 429, 430, 432, 433, 442, 467})
# The refused calls: also mount, umount2, pivot_root, chroot, setns, open_by_handle_at.
REFUSED: Mapping[str, frozenset[int]] = {
    "x86_64": REFUSED_COMMON | {165, 166, 155, 161, 308, 304},
    "aarch64": REFUSED_COMMON | {40, 39, 41, 51, 268, 265},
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
    """The tracer of a test on the far host (the changes, the probes, the refused calls)."""

    def __init__(
        self,
        architecture: tracer.Architecture,
        roots: Sequence[str],
        calls: Mapping[int, tuple[Step, ...]],
        refused: frozenset[int],
    ) -> None:
        """Prepare a filter that also stops the calls of the guard."""
        super().__init__(architecture, roots, refused.union(calls))
        self.refused = refused
        self.guarded: dict[int, tuple[tracer.Shape, ...]] = {
            **{number: (shape,) for number, shape in architecture.calls.items()},
            **calls,
        }

    def judge(self, ident: int, pid: int, number: int, arguments: Sequence[int]) -> int:
        """Record each path of a stop, and return the error of a call that the guard refuses, or 0."""
        if number in self.refused or not 0 <= number < tracer.X32_CALLS:
            self.is_complete = False
            return errno.EPERM
        for shape in self.guarded.get(number, ()):
            flags = self.flags_of(pid, shape, arguments)
            is_open = shape.kind == readset.READ
            change = open_change(flags) if is_open else shape.kind
            path = self.path_of(pid, shape, arguments, flags)
            if path is None or not self.is_valid(ident):
                continue
            is_change = change in CHANGES
            if is_change:
                is_followed = shape.is_followed(flags) if isinstance(shape, Step) else True
                real = self.changed_path(path, pid, is_followed)
                if self.would_change(change, real):
                    self.is_complete = False
                    return errno.EROFS
            is_probe = shape.kind in CHANGES or (is_open and tracer.is_only_write(flags))
            self.keep(readset.PROBE if is_probe else shape.kind, path, pid)
            if is_change and change == ALTER and not os.path.lexists(real):
                # The call fails for this path, so the kernel reads no other one.
                return 0
        return 0

    def blind_error(self, number: int, arguments: Sequence[int]) -> int:
        """Return EROFS for a call that can change a file, because the launcher does not know its path."""
        for shape in self.guarded.get(number, ()):
            is_open = shape.kind == readset.READ and shape.flags >= 0
            if shape.kind in CHANGES or (is_open and (shape.in_memory or open_change(arguments[shape.flags]))):
                return errno.EROFS
        return 0

    def miss(self, address: int) -> None:
        """Refuse to go on with a call whose text the launcher cannot read, because the kernel can still read it.

        Raises:
            OSError: For each address other than a null pointer
        """
        if address:
            raise OSError(errno.EFAULT, "the launcher cannot read the memory of the task")

    def path_of(self, pid: int, shape: tracer.Shape, arguments: Sequence[int], flags: int) -> str | None:
        """Return the absolute path of one stopped call, also for the address of a socket, or None for no path."""
        if shape.path != ADDRESS:
            return super().path_of(pid, shape, arguments, flags)
        raw = self.memory(pid, arguments[1], min(arguments[2] & 0xFFFFFFFF, ADDRESS_SIZE))
        if raw is None:
            self.miss(arguments[1])
            return None
        name = raw[2:].partition(b"\0")[0]
        is_path = int.from_bytes(raw[:2], "little") == socket.AF_UNIX and name
        return self.absolute(pid, tracer.AT_FDCWD, name) if is_path else None

    def changed_path(self, path: str, pid: int, is_followed: bool) -> str:
        """Return the real path of the file that a call changes, which can be a link itself."""
        folder, name = os.path.split(path.rstrip("/") or "/")
        return self.way(path, pid)[1] if is_followed else os.path.join(self.way(folder, pid)[1], name)

    def would_change(self, change: str, real: str) -> bool:
        """Tell if a change of a real path changes a file outside the runtime roots, and does not fail."""
        if readset.is_runtime(real, self.roots) or not os.path.isdir(os.path.dirname(real)):
            return False
        return change == REPLACE or os.path.lexists(real) == (change == ALTER)
