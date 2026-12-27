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
from assay.loop import farm
from assay.tests.loop.test_farm import WAIT_S

# The program of the far process.  The words are the seconds of silence, the tree and the lock file.
PROGRAM = (
    "import sys; from assay.loop import farm; farm.SILENT_S = int(sys.argv[1]); sys.exit(farm.run_far(*sys.argv[2:]))"
)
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
def planted_far(silent_s: int) -> Iterator[tuple[subprocess.Popen[bytes], Path, Path]]:
    """Run a far process with a planted tree for the block, and give it with the tree and the lock file."""
    with tempfile.TemporaryDirectory(prefix="farm-far-") as work_text:
        work = Path(work_text).resolve()
        tree, lock = work / "tree", work / "tree.lock"
        (tree / "build").mkdir(parents=True)
        # The helper of a compile takes the meter from the tree.
        package = tree / "utils" / "assay"
        package.mkdir(parents=True)
        for name in ("__init__.py", "core"):
            (package / name).symlink_to(paths.REPO_ROOT / "utils" / "assay" / name)
        (tree / "cc").write_text(COMPILER, encoding="utf-8")
        (tree / "cc").chmod(0o755)
        os.mkfifo(tree / "build" / "hold")
        process = subprocess.Popen(
            # The server of ssh starts a program with a small limit of open files.
            ["sh", "-c", f'ulimit -Sn {FEW_FILES}; exec "$@"', "sh"]
            + [sys.executable, "-c", PROGRAM, str(silent_s), str(tree), str(lock)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            env={**os.environ, "PYTHONPATH": str(paths.REPO_ROOT / "utils")},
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
        # The end of the pipe ends the compile.
        with open(tree / "build" / "hold", "w", encoding="ascii"):
            pass
        expect("the lock is free after the end of the compile", testing.wait_until(lambda: is_free(lock), WAIT_S))


def scratch_cases(expect: testing.Expect) -> None:
    """Hold the temporary files of a compile that the end of the connection stops."""
    with planted_far(farm.SILENT_S) as (process, tree, _lock):
        is_running = send_compile(process, tree)
        folder = Path((tree / "build" / "folder").read_text(encoding="utf-8").strip())
        is_used = (folder / "left.s").is_file()
        assert process.stdin is not None
        process.stdin.close()
        process.wait(WAIT_S)
        expect(f"the far process removes the temporary files of its compiles: {folder}", is_running and is_used)
        expect("the folder is gone after the end of the connection", not folder.exists())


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
    cases = (silent_cases, orphan_cases, scratch_cases, option_cases)
    return testing.run(__name__.removeprefix("assay."), argv, cases)
