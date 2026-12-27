"""The test of the guard of the tests on the far host (assay.loop.far_guard).

`guard selftest tests.loop.test_far_guard` runs the test.  The cases run `loop test-step` on planted programs, with the
variable of the far host, as the farm runs a test there.  The build of the programs is in the work root of
assay.core.cache, because each test can write below /tmp.  On a host that refuses the filter of the trace, the cases
write a note and hold.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import errno
import os
import shlex
import sys
import tempfile
from collections.abc import Sequence
from pathlib import Path
from unittest import mock

from assay.core import cache, meter, testing
from assay.core import report as check_report
from assay.loop import far_guard, farm, readset, tracer
from assay.loop import teststep as test_launcher
from assay.tests.loop.test_tracer import Planted, run_filter

# Each call that changes a path, as a line of Python.  The line has the names `there`, an existing file, `folder`, an
# empty folder, `gone`, a path with no file, and `own`, a file of the TMPDIR.
CHANGES = (
    "open(there, 'w')",
    "open(there, 'a')",
    "open(there, 'r+')",
    "open(gone, 'w')",
    "os.open(gone, os.O_RDONLY | os.O_CREAT)",
    "os.open(there, os.O_RDONLY | os.O_TRUNC)",
    "os.open(folder, os.O_RDWR | os.O_TMPFILE)",
    "os.truncate(there, 0)",
    "os.rename(there, gone)",
    "os.replace(own, there)",
    "os.link(there, own + '.link')",
    "os.symlink(there, gone)",
    "os.mkdir(gone)",
    "os.mkfifo(gone)",
    "os.unlink(there)",
    "os.rmdir(folder)",
    "os.chmod(there, 0o600)",
    "os.utime(there, (1, 1))",
    "os.setxattr(there, 'user.name', b'value')",
    "os.chdir(folder) or open('../there', 'w')",
    "open(way(there), 'w')",
    "call('creat', way(there), 0o600)",
    "os.truncate(way(there), 0)",
    "os.chmod(way(there), 0o600)",
    "os.utime(way(there), (1, 1))",
    "os.setxattr(way(there), 'user.name', b'value')",
    "call('linkat', -100, way(there), -100, own + '.hard', 0x400)",
    "socket.socket(socket.AF_UNIX).bind(gone)",
)
# Calls that change nothing, each with its error on a host with no guard.
HARMLESS = (
    ("os.mkdir(folder)", errno.EEXIST),
    ("os.unlink(gone)", errno.ENOENT),
    ("open(gone + '/below', 'w')", errno.ENOENT),
    ("os.open(there, os.O_WRONLY | os.O_CREAT | os.O_EXCL)", errno.EEXIST),
    ("os.symlink('any', there)", errno.EEXIST),
    ("os.rename(gone, there)", errno.ENOENT),
)
# Calls that give a test a way to files that no path tells.
REFUSED = (
    "call('syscall', 425, 1, 0)",
    "call('mount', '/', folder, '', 4096, 0)",
    "call('chroot', folder)",
)
# Calls that ask for a path with no file, each one with no other call for it.
ASKED = (
    "os.stat(gone)",
    "call('statfs', gone, space)",
    "os.getxattr(gone, 'user.name')",
    "os.listxattr(gone)",
    "call('inotify_add_watch', call('inotify_init'), gone, 2)",
    "call('name_to_handle_at', -100, gone, space, space, 0)",
    "socket.socket(socket.AF_UNIX).connect(gone)",
)
# The program of the calls.  It prints the error of each line, or 0.
PROGRAM = """
import ctypes, os, socket, sys, tempfile
base, lines = sys.argv[1], sys.argv[2:]
there, folder, gone = (os.path.join(base, name) for name in ('there', 'folder', 'gone'))
library, space = ctypes.CDLL(None, use_errno=True), ctypes.create_string_buffer(4096)
def call(name, *words):
    found = getattr(library, name)(*(os.fsencode(word) if isinstance(word, str) else word for word in words))
    if found < 0:
        raise OSError(ctypes.get_errno(), name)
    return found
def way(path):
    os.symlink(path, own + '.way')
    return own + '.way'
for line in lines:
    own = tempfile.mkstemp()[1]
    os.chdir('/')
    try:
        eval(line)
        print(0)
    except OSError as problem:
        print(problem.errno)
"""


def tree_state(folder: Path) -> list[tuple[str, int, int, int, bytes]]:
    """Return the name, the mode, the time, the count of links and the bytes of each path below a folder."""
    found = []
    for path in sorted(folder.rglob("*")):
        state = path.lstat()
        data = path.read_bytes() if path.is_file() else b""
        found.append((str(path), state.st_mode, state.st_mtime_ns, state.st_nlink, data))
    return found


class Guarded:
    """A planted build whose tests run as on the far host."""

    def __init__(self, root: Path) -> None:
        """Make the build with a file and an empty folder."""
        self.planted = Planted(root)
        self.base = Path(os.path.realpath(self.planted.data))
        (self.base / "there").write_text("the file\n")
        (self.base / "folder").mkdir()
        self.output = root / "output"

    def run(self, name: str, script: str, is_far: bool = True) -> tuple[int, readset.ReadSet | None]:
        """Run a planted test with a script for sh, and return its exit and its list."""
        far = {meter.FAR_TREE_ENV: str(self.planted.build)} if is_far else {}
        with mock.patch.dict(os.environ, far):
            status = self.planted.launch(self.planted.program(name), script)
        return status, self.planted.read_set(name)

    def errors(self, name: str, lines: Sequence[str], is_far: bool = True) -> tuple[list[int], readset.ReadSet | None]:
        """Run some lines of Python in one test, and return the error of each one and the list of the test."""
        with tempfile.TemporaryDirectory(prefix="far-guard-") as folder:
            told = Path(folder) / "told"
            words = shlex.join([sys.executable, "-S", "-c", PROGRAM, str(self.base), *lines])
            _, found = self.run(name, f"{words} > {told}", is_far)
            return [int(line) for line in told.read_text().split()], found


def table_cases(expect: testing.Expect) -> None:
    """Hold the names of the far host and the filter of each architecture."""
    expect("the launcher knows the variable of the far host", meter.FAR_TREE_ENV == farm.FAR_ENV)
    for machine, architecture in tracer.ARCHITECTURES.items():
        calls, refused = far_guard.CALLS[machine], far_guard.REFUSED[machine]
        program = tracer.filter_program(architecture, refused.union(calls))
        # A jump of the filter skips at most 255 instructions, and struct.pack() refuses a longer one.
        is_apart = not calls.keys() & (architecture.calls.keys() | refused)
        expect(f"{machine}: the guard adds {len(calls)} calls to those of the trace", bool(program) and is_apart)
        numbers = [*calls, *refused, *architecture.calls, tracer.X32_CALLS, tracer.X32_CALLS + 2]
        is_stopped = all(run_filter(program, number, architecture.audit) == tracer.RETURN_NOTIFY for number in numbers)
        is_foreign = run_filter(program, 1000, architecture.audit ^ 1) == tracer.RETURN_NOTIFY
        is_free = run_filter(program, 1000, architecture.audit) == tracer.RETURN_ALLOW
        expect(
            f"{machine}: the filter stops each of these calls, and each call of x32 and of a different architecture",
            is_stopped and is_foreign and is_free,
        )
        owner = far_guard.FarTracer(architecture, (), calls, refused)
        errors = []
        for number in (tracer.FOREIGN, tracer.X32_CALLS, *refused):
            owner.is_complete = True
            errors.append((owner.judge(0, 0, number, (0,) * 6), owner.is_complete))
        expect(f"{machine}: the guard refuses the calls with no path", set(errors) == {(errno.EPERM, False)})
        try:
            is_missed = owner.text(os.getpid(), 1) is None
        except OSError:
            is_missed = False
        plain = tracer.Tracer(architecture, ())
        expect(
            f"{machine}: the guard goes on with no text that it cannot read, and the trace of a run here does",
            not is_missed and owner.text(os.getpid(), 0) is None and plain.text(os.getpid(), 1) is None,
        )
    kinds = {
        os.O_RDONLY: "",
        os.O_WRONLY: far_guard.ALTER,
        os.O_RDWR | os.O_CREAT: far_guard.REPLACE,
        os.O_RDONLY | os.O_CREAT: far_guard.MAKE,
        os.O_WRONLY | os.O_CREAT | os.O_EXCL: far_guard.MAKE,
        os.O_RDONLY | os.O_TRUNC: far_guard.ALTER,
        tracer.PATH_ONLY | os.O_RDWR: "",
    }
    found = {flags: far_guard.open_change(flags) for flags in kinds}
    expect(f"open_change() gives the change of an open: {found}", found == kinds)


def change_cases(expect: testing.Expect, guarded: Guarded) -> None:
    """Hold the calls that change the tree, those that change nothing, and those in the TMPDIR of the test."""
    before = tree_state(guarded.base)
    for number, line in enumerate(CHANGES):
        errors, found = guarded.errors(f"test_change_{number}", [line])
        is_refused = errors == [errno.EROFS] and found is not None and not found.is_settled
        expect(f"the guard refuses {line}, and the list is not settled: {errors}", is_refused)
    expect("the refused calls leave the tree as it was", tree_state(guarded.base) == before)
    errors, found = guarded.errors("test_harmless", [line for line, _ in HARMLESS])
    is_same = errors == [error for _, error in HARMLESS]
    expect(f"a call that changes nothing gets its own error: {errors}", is_same and bool(found and found.is_settled))
    own = [line.replace("there", "own").replace("gone", "own + '.new'") for line in CHANGES if "folder" not in line]
    errors, found = guarded.errors("test_own", own)
    expect(f"a test changes its own files: {errors}", set(errors) == {0} and bool(found and found.is_settled))
    errors, _ = guarded.errors("test_near", ["open(gone, 'w')"], is_far=False)
    (guarded.base / "gone").unlink()
    expect("a test on the near host has no guard", errors == [0])


def probe_cases(expect: testing.Expect, guarded: Guarded) -> None:
    """Hold the entry of each path that a test only asks for, and the refusal of a call with no readable path."""
    for number, line in enumerate(ASKED):
        errors, found = guarded.errors(f"test_asked_{number}", [line])
        key = (readset.PROBE, str(guarded.base / "gone"), readset.ABSENT)
        is_kept = found is not None and key in {(entry.kind, entry.path, entry.end) for entry in found.key_parts()}
        expect(f"the list has the path of {line}: {errors}", errors == [errno.ENOENT] and is_kept)
    for number, line in enumerate(REFUSED):
        errors, found = guarded.errors(f"test_refused_{number}", [line])
        is_refused = errors == [errno.EPERM] and found is not None and not found.is_settled
        expect(f"the guard refuses {line}, and the list is not settled: {errors}", is_refused)
    (guarded.base / "way").symlink_to("there")
    lines = ["os.stat(there)", "os.access(gone, os.R_OK)", "os.stat(folder)", "os.readlink(base + '/way')"]
    errors, found = guarded.errors("test_probes", lines)
    states = {entry.path: entry.end for entry in found.entries if entry.kind == readset.PROBE} if found else {}
    links = [entry.path for entry in found.entries if entry.kind == readset.LINK] if found else []
    size = (guarded.base / "there").stat().st_size
    wanted = {"there": f"f:{size}", "gone": readset.ABSENT, "folder": readset.DIRECTORY_SIGNATURE}
    is_whole = all(states.get(str(guarded.base / name)) == state for name, state in wanted.items())
    expect(f"each path that a test asks for is in its list: {errors}", is_whole and set(errors) == {0})
    expect("a link that a test asks for is in its list", str(guarded.base / "way") in links)
    there = guarded.base / "there"
    status, found = guarded.run("test_reads", f"read -r line < {there} && test -f {there}")
    probes = [entry.path for entry in found.entries if entry.kind == readset.PROBE] if found else [""]
    is_once = str(there) not in probes
    expect("a file that a test reads and asks for has one entry", status == 0 and is_once)
    closed = "__import__('ctypes').CDLL(None).prctl(4, 0, 0, 0, 0) or open(there, 'w')"
    errors, found = guarded.errors("test_closed", [closed])
    is_refused = errors == [errno.EROFS] and found is not None and not found.is_settled
    expect("the guard refuses a write of a process whose memory the kernel refuses", is_refused)


def guard_cases(expect: testing.Expect) -> None:
    """Run the cases of the calls on a host that admits the filter.

    A traced test cannot hold a listener of its own, so the launcher must not trace this test.
    """
    if os.environ.get(test_launcher.TRACED_ENV):
        expect("the launcher of this test does not trace it.  Give the test the option --trace never", False)
        return
    work = cache.work_root()
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="test-far-guard-", dir=work) as scratch:
        guarded = Guarded(Path(scratch))
        _, found = guarded.run("test_filter", "exit 0")
        if found is None:
            check_report.write_line("  note: the host refused the filter, so the cases of the calls hold with no list")
            return
        change_cases(expect, guarded)
        probe_cases(expect, guarded)


def main(argv: Sequence[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(__name__.removeprefix("assay."), argv, (table_cases, guard_cases))
