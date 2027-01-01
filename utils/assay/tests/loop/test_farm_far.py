"""The test of the far process of the farm (run_far() of assay.loop.farm), with the messages of the test as its input.

`guard selftest tests.loop.test_farm_far` runs the test.  Each case writes one line.  Exit 0 when each case holds, else
1.  The far process runs on this host.  Its tree, its lock file and its compiler are planted.
"""

import contextlib
import fcntl
import os
import resource
import subprocess
import sys
import tempfile
from collections.abc import Iterator
from pathlib import Path

from assay.core import paths, testing
from assay.loop import farm, farm_near, heavy
from assay.tests.loop.test_farm import WAIT_S, compile_words, compiled, planted_tree

# The program of the far process.  The words are the seconds of silence, the rest of its marker, the tree and the lock
# file.
PROGRAM = (
    "import sys; from assay.loop import farm; farm.SILENT_S = int(sys.argv[1]); farm.MARK_REST_S = float(sys.argv[2]); "
    "sys.exit(farm.run_far(*sys.argv[3:]))"
)
# The name of the private slot pool of a planted far process, beside its tree.
POOL = "slots"
# The open files that the far process can have at its start.
FEW_FILES = 256
# The planted compiler leaves a temporary file, as a compiler that a signal ends does.  It writes its object, and then
# it waits until the other end of the pipe `hold` closes.
COMPILER = """#!/bin/sh
case "$1" in -print-prog-name=*) echo "$0"; exit 0;; esac
echo "a temporary file" > "$TMPDIR/left.s"
echo "$TMPDIR" > folder
echo "an object" > "$2"
read -r _ < hold
exit 0
"""


@contextlib.contextmanager
def planted_far(
    silent_s: int, mark_rest_s: float = farm.MARK_REST_S
) -> Iterator[tuple[subprocess.Popen[bytes], Path, Path]]:
    """Run a far process with a planted tree for the block, and give it with the tree and the lock file.

    The process has a private slot pool, so its marker stops no lease of this host.  Its TMPDIR is beside its tree, so
    the folder of its compiles goes with the tree, also when a case ends the process with a signal.
    """
    with tempfile.TemporaryDirectory(prefix="farm-far-") as work_text:
        work = Path(work_text).resolve()
        tree, lock = work / "tree", work / "tree.lock"
        (tree / "build").mkdir(parents=True)
        # The helper of a compile takes the meter from the tree, and the far process takes the marker of a lease.
        package = tree / "utils" / "assay"
        package.mkdir(parents=True)
        for name in ("__init__.py", "core", "loop"):
            (package / name).symlink_to(paths.REPO_ROOT / "utils" / "assay" / name)
        (tree / "cc").write_text(COMPILER, encoding="utf-8")
        (tree / "cc").chmod(0o755)
        os.mkfifo(tree / "build" / "hold")
        process = subprocess.Popen(
            # The server of ssh starts a program with a small limit of open files.
            ["sh", "-c", f'ulimit -Sn {FEW_FILES}; exec "$@"', "sh"]
            + [sys.executable, "-c", PROGRAM, str(silent_s), str(mark_rest_s), str(tree), str(lock)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            env={
                **os.environ,
                "PYTHONPATH": str(paths.REPO_ROOT / "utils"),
                "TMPDIR": str(work),
                heavy.POOL_VARIABLE: str(work / POOL),
            },
        )
        try:
            yield process, tree, lock
        finally:
            farm.end_marked(farm.FAR_ENV, str(tree))
            process.kill()
            process.communicate()


def send(process: subprocess.Popen[bytes], head: farm.Head) -> None:
    """Send one message to the far process."""
    assert process.stdin is not None
    process.stdin.write(farm.encoded(head))
    process.stdin.flush()


def send_compile(process: subprocess.Popen[bytes], tree: Path) -> bool:
    """Start one compile that waits, and tell if it wrote its object."""
    command = [str(tree / "cc"), "-o", "a.o", "-c", "a.cpp"]
    head = {"kind": "compile", "id": 1, "command": command, "directory": str(tree / "build"), "outputs": ["a.o"]}
    send(process, {**head, "environment": {"PATH": os.environ["PATH"]}, "cpu_limit_s": None, "nice": 0})
    return testing.wait_until((tree / "build" / "a.o").is_file, WAIT_S)


def is_free(lock: Path) -> bool:
    """Tell if no process has a share of the lock file, so a gate of the host could take all of it."""
    with open(lock, "a", encoding="ascii") as handle:
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
        return True


def silent_cases(expect: testing.Expect) -> None:
    """Hold a connection that stays open with no message, as after a stop of the near host."""
    with planted_far(2) as (process, _tree, lock):
        assert process.stdout is not None
        send(process, {"kind": "load", "id": 7})
        head, _ = farm.read_message(process.stdout)
        expect("a far process with messages answers and holds its lock", head["id"] == 7 and not is_free(lock))
        soft, hard = resource.prlimit(process.pid, resource.RLIMIT_NOFILE)
        expect(f"it can open as many files as the host lets it: {soft} of {hard}", FEW_FILES < soft == hard)
        ended = testing.wait_until(lambda: process.poll() is not None, WAIT_S)
        expect("a far process with no message ends itself and frees the lock", ended and is_free(lock))


def orphan_cases(expect: testing.Expect) -> None:
    """Hold a compile whose far process ends with no end of its own: the lock stays until the compile ends too."""
    with planted_far(farm.SILENT_S) as (process, tree, lock):
        is_running = send_compile(process, tree)
        process.kill()
        process.wait()
        expect("a compile of an ended far process still holds the lock of the tree", is_running and not is_free(lock))
        end_compile(tree)
        expect("the lock is free after the end of the compile", testing.wait_until(lambda: is_free(lock), WAIT_S))


def scratch_cases(expect: testing.Expect) -> None:
    """Hold the temporary files of a compile that the end of the connection stops."""
    with planted_far(farm.SILENT_S) as (process, tree, _lock):
        is_running = send_compile(process, tree)
        folder = Path((tree / "build" / "folder").read_text(encoding="utf-8").strip())
        is_used = (folder / "left.s").is_file()
        expect(f"the folder is in the TMPDIR of the far process: {folder}", folder.parent == tree.parent)
        assert process.stdin is not None
        process.stdin.close()
        process.wait(WAIT_S)
        expect(f"the far process removes the temporary files of its compiles: {folder}", is_running and is_used)
        expect("the folder is gone after the end of the connection", not folder.exists())


def yields(tree: Path) -> bool:
    """Tell if a run of other work on the host of a planted far process gives its slots back, as beside a gate here.

    The run has a busy lease of 8 slots in the pool of that process.  A look at the pool also removes each marker whose
    process ended.
    """
    lease = heavy.Lease(heavy.Pool(tree.parent / POOL, 64), 8, False)
    try:
        lease.register()
        lease.take(8)
        demand = lease.demand()
        grown = heavy.grown_count(lease, demand, 8)
        return bool(heavy.must_give_back(lease, demand) and grown == 0 and heavy.pulled_count(lease, demand, 8, 0) == 7)
    finally:
        lease.close()


def left_markers(tree: Path) -> list[str]:
    """Return the names of the markers in the pool of a planted far process."""
    return sorted(path.name for path in (tree.parent / POOL / heavy.LEASES_NAME).glob("*"))


def end_compile(tree: Path) -> None:
    """End the compile of send_compile(), which waits for the end of the pipe."""
    with open(tree / "build" / "hold", "w", encoding="ascii"):
        pass


def mark_cases(expect: testing.Expect) -> None:
    """Hold the marker of the far process: other work of its host makes room while a job runs, and at no other time.

    A marker that stays would leave each run of the host one job for ever, so each end of the process has a case.
    """
    with planted_far(farm.SILENT_S, 0.0) as (process, tree, _lock):
        assert process.stdout is not None
        send(process, {"kind": "load", "id": 7})
        farm.read_message(process.stdout)
        expect("a far process with no job takes no room from the other work", not yields(tree))
        is_running = send_compile(process, tree)
        expect("the other work of the host makes room while a job runs there", is_running and yields(tree))
        end_compile(tree)
        farm.read_message(process.stdout)
        is_gone = testing.wait_until(lambda: not left_markers(tree), WAIT_S)
        expect("the marker goes after the last job, and the far process goes on", is_gone and process.poll() is None)
        is_running = send_compile(process, tree)
        expect("the next job gives a marker again", is_running and yields(tree))
    with planted_far(farm.SILENT_S) as (process, tree, _lock):
        is_running = send_compile(process, tree) and yields(tree)
        end_compile(tree)
        assert process.stdout is not None
        farm.read_message(process.stdout)
        expect("the marker stays for a pause between two jobs", is_running and yields(tree))
        process.kill()
        process.wait()
        expect("after a SIGKILL, the other work makes no room", not yields(tree))
        expect(f"the next look removes the marker of that process: {left_markers(tree)}", not left_markers(tree))
    with planted_far(farm.SILENT_S) as (process, tree, _lock):
        is_running = send_compile(process, tree) and yields(tree)
        process.kill()
        process.wait()
        expect("a compile that outlives its far process keeps no marker", is_running and not yields(tree))
        end_compile(tree)
    with planted_far(farm.SILENT_S) as (process, tree, _lock):
        is_running = send_compile(process, tree) and yields(tree)
        assert process.stdin is not None
        process.stdin.close()
        process.wait(WAIT_S)
        expect("the end of the connection leaves no marker", is_running and not left_markers(tree))
    with planted_far(2) as (process, tree, _lock):
        is_running = send_compile(process, tree)
        process.wait(WAIT_S)
        expect("a connection that stays silent leaves no marker", is_running and not left_markers(tree))


def session_cases(expect: testing.Expect) -> None:
    """Hold the marker of a whole session, whose far process starts as on a second host and takes the tools of its tree."""
    with planted_tree() as (tree, work):
        (tree / "utils" / "assay" / "loop").symlink_to(paths.REPO_ROOT / "utils" / "assay" / "loop")
        pool = testing.environment_variable(heavy.POOL_VARIABLE, str(work / POOL))
        with pool, farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            is_far = compiled(tree, handed, compile_words(tree, "a.cpp", "a.o")) is not None
            expect("a session gives its far host a marker with its first job", is_far and yields(tree))
        # The far process ends itself after the end of its connection, and the session does not wait for it.
        is_gone = testing.wait_until(lambda: not left_markers(tree), WAIT_S)
        expect("the end of the session leaves no marker", is_gone)


def option_cases(expect: testing.Expect) -> None:
    """Hold the files that an option of the plugin names."""
    with tempfile.TemporaryDirectory(prefix="farm-option-") as work_text:
        listed = Path(work_text) / "list.txt"
        listed.write_text("a row\n", encoding="utf-8")
        values = (f"list={work_text}//list.txt", f"root={work_text}", "mode=on", f"other={work_text}/none.txt")
        found = farm.plugin_files(["cc", "-DA=/etc/passwd", *(f"-fplugin-arg-p-{value}" for value in values)])
        expect(f"only the files that an option of the plugin names are inputs: {found}", found == [str(listed)])


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    cases = (silent_cases, orphan_cases, scratch_cases, mark_cases, session_cases, option_cases)
    return testing.run(__name__.removeprefix("assay."), argv, cases)
