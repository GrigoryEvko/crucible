"""The test of the calls on a second host (assay.loop.away, assay.loop.away_far).

`guard selftest tests.loop.test_away` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.

The far process of each case runs on this host, through a shell in place of ssh.  Its main work tree is a clone of the
planted repository, so the far tree stands beside the near one.  The command of a call is a shell script in place of
`loop test`.  The cases need no network, no compiler and no slot of this host.
"""

import contextlib
import io
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from collections.abc import Iterator, Sequence
from dataclasses import dataclass, replace
from pathlib import Path
from unittest import mock

from assay.core import cache, git, jobserver, paths, testing
from assay.core import pins as pin_table
from assay.core import record as cost_record
from assay.loop import affected, away, away_far, farm_near, heavy, history, runs
from assay.loop.away_far import AwayError
from assay.loop.farm import Head
from assay.setup import install

# The most seconds that a case waits for a different process.  Such a wait ends only when the event never comes.
WAIT_S = 300.0
FAR = "planted"
# The free memory of a planted host in MB, which holds each job of a call.
FREE_MB = 150 << 10
IDENTITY = {
    "GIT_AUTHOR_NAME": "A",
    "GIT_AUTHOR_EMAIL": "a@example.com",
    "GIT_COMMITTER_NAME": "A",
    "GIT_COMMITTER_EMAIL": "a@example.com",
}
# A call in a process of its own, for the cases that stop it.  The words are the folder of a planted repository and the
# script of the command.  A caller of the test can ignore SIGHUP, as nohup(1) does, and a call keeps an ignored signal
# ignored.  So the process takes the preset action of the signal first.
STOPPED_CALL = """import signal, sys
from pathlib import Path
from assay.loop import heavy
from assay.tests.loop import test_away
planted = test_away.Planted(Path(sys.argv[1]))
signal.signal(signal.SIGHUP, signal.SIG_DFL)
with heavy.stop_signals_handled(signal.default_int_handler):
    print("exit", planted.run(sys.argv[2]), flush=True)
"""


@dataclass(frozen=True, slots=True)
class Planted:
    """A planted repository with a linked work tree, and its clone as the main work tree of the far host."""

    work: Path

    @property
    def tree(self) -> Path:
        """The near work tree."""
        return self.work / "near" / ".worktrees" / "tree"

    @property
    def far(self) -> Path:
        """The far work tree."""
        return self.work / "far" / ".worktrees" / "tree"

    def host(self) -> away.Host:
        """Return the far host: a shell of this host with the clone."""
        return away.Host(FAR, ("sh", "-c"), str(self.work / "far"))

    def call(self, script: str, given: bytes = b"") -> away.Call:
        """Return a call whose command is a shell script.  The script gets the path of the given file as $1."""

        def command(_tree: str, path: str) -> list[str]:
            """Return the words of the command."""
            return ["bash", "-c", script, "bash", path]

        return away.Call(str(self.work / "near"), str(self.tree), "build", 4, command, given)

    def run(self, script: str, on: str = FAR, given: bytes = b"") -> int | None:
        """Run a call, and return its exit, or None when the caller must run it here."""
        with environment(self.work), away.called(self.call(script, given), on, (), [self.host()]) as code:
            return code


@contextlib.contextmanager
def environment(work: Path) -> Iterator[None]:
    """Give the calls of a case a cache root of their own, a small folder of system headers, and no jobserver."""
    with (
        testing.environment_variable("XDG_CACHE_HOME", str(work / "cache")),
        testing.environment_variable(jobserver.VARIABLE, None),
        testing.environment_variable(heavy.STEP_VARIABLE, None),
        testing.environment_variable(heavy.POOL_VARIABLE, None),
        mock.patch.object(away, "compared_paths", lambda: [farm_near.OWN_HEADERS]),
        mock.patch.multiple(away, FREE_MB=0, FIRST_FREE_MB=0, FULL_MB=0),
    ):
        cache.tools_root().mkdir(parents=True, exist_ok=True)
        yield


@contextlib.contextmanager
def planted() -> Iterator[Planted]:
    """Plant the repository, its linked work tree and the clone for the block."""
    with tempfile.TemporaryDirectory(prefix="away-") as folder:
        found = Planted(Path(folder).resolve())
        near = found.work / "near"
        near.mkdir()
        git.init(near)
        git.run(near, "symbolic-ref", "HEAD", away_far.BRANCH)
        for name, text in {
            "src/a.cpp": "a\n",
            "src/b.cpp": "b\n",
            "tool.sh": "echo\n",
            ".gitignore": "build*/\n",
        }.items():
            (near / name).parent.mkdir(exist_ok=True)
            (near / name).write_text(text, encoding="utf-8")
        (near / ".git" / "info" / "exclude").write_text(".worktrees/\n", encoding="utf-8")
        git.commit_all(near, "first")
        git.run(found.work, "clone", "-q", str(near), str(found.work / "far"))
        git.run(near, "worktree", "add", "-q", "-b", "wt/tree", str(found.tree))
        yield found


def commit(tree: Path, subject: str) -> str:
    """Commit each change of a tree, and return the name of the commit."""
    git.run(tree, "add", "-A", "--", ".")
    git.run(tree, "commit", "-q", "-m", subject, extra=IDENTITY)
    return git.head(tree)


def content(tree: Path) -> dict[str, str]:
    """Return the text of each file of a tree that a call compares."""
    return away_far.Files(str(tree)).names()


def copy_cases(expect: testing.Expect) -> None:
    """Hold the copy of the tree: its files, its git state, and the time that a changed file gets."""
    with planted() as host:
        near, far = host.tree, host.far
        (near / "src" / "new.cpp").write_text("new\n", encoding="utf-8")
        (near / "src" / "a.cpp").write_text("a changed\n", encoding="utf-8")
        (near / "tool.sh").chmod(0o755)
        (near / "link").symlink_to("src/a.cpp")
        (near / "empty").mkdir()
        (near / "build").mkdir()
        (near / "build" / "near.o").write_text("an object\n", encoding="utf-8")
        git.run(near, "add", "src/a.cpp")
        code = host.run("test -f src/new.cpp && test -x tool.sh && test -d empty && test ! -e build")
        expect("a new tree goes over with its new and its changed files, and with no build directory", code == 0)
        expect("each file has the same content and mode on the two hosts", content(near) == content(far))
        states = [git.run(tree, "status", "--porcelain") for tree in (near, far)]
        expect("git tells the same state of the two trees, with the index", states[0] == states[1] != b"")
        expect("the commit is the same", git.head(near) == git.head(far))
        expect("the far tree has no branch", git.symbolic_head(far) is None)

        # An object of the far build is newer than the edit here, although the far build read the older text.
        (far / "build").mkdir()
        edited = near / "src" / "b.cpp"
        edited.write_text("b changed\n", encoding="utf-8")
        (far / "build" / "b.o").write_text("the object of the older text\n", encoding="utf-8")
        host.run("true")
        is_newer = (far / "src" / "b.cpp").stat().st_mtime_ns > (far / "build" / "b.o").stat().st_mtime_ns
        expect("a file whose edit is older than an object there is newer than it after the copy", is_newer)
        expect("the build directory of the far tree stays", (far / "build" / "b.o").is_file())

        kept = (far / "src" / "a.cpp").stat().st_mtime_ns
        os.utime(near / "src" / "a.cpp")
        (near / "src" / "new.cpp").unlink()
        (near / "link").unlink()
        (near / "link").mkdir()
        (near / "link" / "inside.txt").write_text("a folder at the path of a link\n", encoding="utf-8")
        (near / "empty").rmdir()
        (near / "empty").write_text("a file at the path of a folder\n", encoding="utf-8")
        (far / "strange.h").write_text("a file that only the far tree has\n", encoding="utf-8")
        host.run("true")
        expect("a removed file, a folder for a link and a file for a folder go over", content(near) == content(far))
        expect("a new time with the same content sends no file", (far / "src" / "a.cpp").stat().st_mtime_ns == kept)
        (far / "src" / "a.cpp").write_text("an edit on the far host\n", encoding="utf-8")
        host.run("true")
        expect("an edit on the far host does not stay", content(near) == content(far))

        first = git.head(near)
        newest = commit(near, "second")
        main = git.run(host.work / "near", "rev-parse", away_far.BRANCH).decode().strip()
        git.run(host.work / "near", "merge", "-q", "--ff-only", newest)
        host.run("true")
        moved = git.run(host.work / "far", "rev-parse", away_far.BRANCH).decode().strip()
        expect("a new commit goes over", git.head(far) == newest != first)
        expect("the main branch of the far host moves forward with its work tree", moved == newest != main)
        expect("that work tree has no change", git.is_clean(host.work / "far"))


def change_cases(expect: testing.Expect) -> None:
    """Hold an edit of the near tree while its run goes on, and a tree that changes while it goes over."""
    with planted() as host:
        edited = host.tree / "src" / "a.cpp"
        go_on = host.work / "go on"
        script = (
            f"echo started > '{host.work}/started'; while [ ! -e '{go_on}' ]; do sleep 0.02; done; grep -qx a src/a.cpp"
        )
        codes: list[int | None] = []
        running = threading.Thread(target=lambda: codes.append(host.run(script)))
        running.start()
        is_started = testing.wait_until((host.work / "started").exists, WAIT_S)
        edited.write_text("an edit during the run\n", encoding="utf-8")
        go_on.write_text("", encoding="utf-8")
        running.join()
        expect("a run reads its copy, and an edit here during the run does not reach it", is_started and codes == [0])
        expect("the next run has that edit", host.run("grep -q 'during the run' src/a.cpp") == 0)

        real = away_far.Files.names
        edits = iter(range(100))

        def edit(files: away_far.Files, most: int) -> dict[str, str]:
            """Return the names of a tree, and change the near tree after each of the first scans."""
            names = real(files)
            if files.top == str(host.tree) and (number := next(edits)) < most:
                edited.write_text(f"an edit during the copy {number}\n", encoding="utf-8")
            return names

        with mock.patch.object(away_far.Files, "names", lambda files: edit(files, 4)):
            code = host.run("true")
        expect("a tree that changes while it goes over is the same at the start of the run", code == 0)
        expect("its last text is there", content(host.tree) == content(host.far))
        edits = iter(range(100))
        with mock.patch.object(away_far.Files, "names", lambda files: edit(files, 100)):
            expect("a tree that never stays the same gives no run there", host.run("true") is None)


def verdict_cases(expect: testing.Expect) -> None:
    """Hold the verdict: the exit and the texts of the command, and no verdict after each error of the far host."""
    with planted() as host:
        expect("the exit of the command comes back", [host.run(f"exit {code}") for code in (0, 1, 7)] == [0, 1, 7])
        expect("a command that a signal ends gives the exit of a shell", host.run("kill -9 $$") == 137)
        program = "import sys; from pathlib import Path; from assay.tests.loop import test_away; " + (
            f"planted = test_away.Planted(Path({str(host.work)!r})); "
            "sys.exit(planted.run('echo the output; echo the error >&2; cat \"$1\"; ulimit -n', given=b'the file\\n'))"
        )
        words = ["sh", "-c", 'ulimit -Sn 333; exec "$@"', "sh", sys.executable, "-c", program]
        done = subprocess.run(words, capture_output=True, text=True, env=tool_environment(), check=False)
        lines = done.stdout.splitlines()
        expect("the output and the error text go to their own streams", "the output" in lines and done.returncode == 0)
        expect("no line of one stream is in the other", "the error" in done.stderr and "the error" not in lines)
        expect("a file of the caller outside the tree goes over", "the file" in lines)
        expect("the command has the open files of the caller", "333" in lines)
        full = "echo 'fatal error: a.o: No space left on device'"
        expect("a red run that names a full disk gives no verdict", host.run(f"{full}; exit 1") is None)
        expect("a green run that names one keeps its verdict", host.run(f"{full}; exit 0") == 0)
        red = host.call(f"{full}; exit 1")
        with environment(host.work), away.called(red, FAR, (), [host.host()]) as code:
            held = away.reserved_slots(cache.work_root() / away.WORK_NAME / "calls")
        expect("a call with no verdict there holds its slots here", code is None and held == {away.HERE: red.jobs})
        mark = testing.environment_variable("CRUCIBLE_PLANTED_MARK", "kept")
        with mark, testing.environment_variable("PLANTED_API_KEY", "a secret"):
            code = host.run('test "$CRUCIBLE_PLANTED_MARK" = kept && test -z "$PLANTED_API_KEY"')
        expect("the command has the variables of the caller, and no secret one", code == 0)
        deaf = replace(host.host(), shell=("false",))
        with environment(host.work), away.called(host.call("true"), away.AUTO, (), [deaf]) as code:
            expect("a host that does not answer gives no run there", code is None)
        with environment(host.work), away.called(host.call("true"), FAR, (), [deaf]) as code:
            expect("the same holds when the call names that host", code is None)
        with mock.patch.object(away_far, "host_facts", lambda _paths: {"the processor": "a different one"}):
            expect("a host with a different fact gives no run there", host.run("true") is None)
        with mock.patch.object(away, "pinned_tools", lambda _root: ["a tool-1"]):
            expect("a host that lacks a pinned tool gives no run there", host.run("true") is None)
        table = pin_table.load()
        ruff = install.TOOLS["ruff"]
        with environment(host.work):
            tools = cache.tools_root()
            pinned = install.directory_of(ruff, install.pin_of(ruff, table), tools, table)
            for name in (pinned.name, "ruff-0.0.1-x86_64-0123456789abcdef", f"{install.STAGING_PREFIX}one"):
                (tools / name).mkdir()
            found = away.pinned_tools(tools)
        expect("only a tool at a pin of the tree counts, and no older tool and no staging", found == [pinned.name])
        try:
            host.run("true", on="unknown")
            text = ""
        except AwayError as problem:
            text = str(problem)
        expect(f"an unknown host is an error that names the known ones: {text}", FAR in text and away.AUTO in text)


def tool_environment() -> dict[str, str]:
    """Return the environment of a process that imports the package."""
    return {**os.environ, "PYTHONPATH": str(paths.REPO_ROOT / "utils")}


def is_running(pid: int) -> bool:
    """Tell if a process runs."""
    try:
        return Path(f"/proc/{pid}/stat").read_text(encoding="utf-8").rpartition(")")[2].split()[0] not in ("Z", "X")
    except OSError:
        return False


def are_gone(pids: Sequence[int]) -> bool:
    """Wait until none of some processes runs, and tell if it came to that."""
    return testing.wait_until(lambda: not any(map(is_running, pids)), WAIT_S)


def end_cases(expect: testing.Expect) -> None:
    """Hold each end of a call in the middle of its run: no process of the run stays on the far host.

    Each call starts under a caller that ignores SIGHUP, as nohup(1) makes one.  Such a caller must not change a case.
    """
    # The command starts a child in a session of its own, which SIGTERM of the command does not reach.
    script = (
        "trap 'echo stopped > \"{0}/stopped\"; exit 143' TERM; setsid sleep 1000 & "
        'echo $! $$ > "{0}/new"; mv "{0}/new" "{0}/pids"; while true; do sleep 0.05; done'
    )
    for name, number in (
        ("SIGTERM", signal.SIGTERM),
        ("SIGINT", signal.SIGINT),
        ("SIGHUP", signal.SIGHUP),
        ("SIGKILL", 9),
    ):
        with planted() as host:
            words = [sys.executable, "-c", STOPPED_CALL, str(host.work), script.format(host.work)]
            held = signal.signal(signal.SIGHUP, signal.SIG_IGN)
            try:
                call = subprocess.Popen(
                    words, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=tool_environment()
                )
            finally:
                signal.signal(signal.SIGHUP, held)
            pids = host.work / "pids"
            is_started = testing.wait_until(pids.is_file, WAIT_S)
            started = [int(word) for word in pids.read_text(encoding="utf-8").split()] if is_started else []
            os.kill(call.pid, number)
            try:
                out = call.communicate(timeout=WAIT_S)[0]
            except subprocess.TimeoutExpired:
                os.kill(call.pid, signal.SIGTERM)
                out = call.communicate()[0]
                expect(f"{name} ends the call", False)
            expect(f"{name} of the call ends each process of its run", is_started and are_gone(started))
            is_stopped = testing.wait_until((host.work / "stopped").is_file, WAIT_S)
            expect(f"after {name}, the command gets SIGTERM and ends itself", is_stopped)
            expect(f"a call that {name} ends gives no verdict", b"exit" not in out and call.returncode != 0)
            # The far process ends its run before it frees the tree, and a call that names the host waits for that.
            expect(f"the far tree is free after {name}", host.run("true") == 0)


def lost_cases(expect: testing.Expect) -> None:
    """Hold a connection that ends or stays silent during a run: no verdict, and no process that stays."""
    with planted() as host:
        pids = host.work / "pids"
        script = f"echo $$ > '{host.work}/new'; mv '{host.work}/new' '{pids}'; while true; do sleep 0.05; done"
        lines: list[away.Line] = []
        real, real_send = away.Line.__init__, away.Line.send

        def opened(line: away.Line, far: away.Host, work: Path) -> None:
            """Open a connection, and keep it for the case."""
            real(line, far, work)
            lines.append(line)

        def sent(line: away.Line, head: Head, body: bytes = b"") -> None:
            """Send a message.  When the command runs, each later sign of life of the far process comes too late.

            A busy host needs more than the short limit for the steps before the command, so they keep the long one.
            """
            real_send(line, head, body)
            if head["kind"] == "run":
                testing.wait_until(pids.is_file, WAIT_S)
                away.LOST_S = 0.5

        def cut() -> None:
            """End the process of the connection when the command runs, as the end of ssh does."""
            testing.wait_until(pids.is_file, WAIT_S)
            lines[-1].child.kill()

        for name, silent in (("ends", False), ("stays silent", True)):
            pids.unlink(missing_ok=True)
            breaking = threading.Thread(target=cut)
            with contextlib.ExitStack() as stack:
                stack.enter_context(mock.patch.object(away.Line, "__init__", opened))
                if silent:
                    # sent() shortens the limit, and the end of this patch puts the preset value back.
                    stack.enter_context(mock.patch.object(away, "LOST_S", away.LOST_S))
                    stack.enter_context(mock.patch.object(away.Line, "send", sent))
                else:
                    breaking.start()
                code = host.run(script)
            if not silent:
                breaking.join()
            expect(f"a connection that {name} gives no verdict", code is None)
            is_gone = are_gone([int(pids.read_text(encoding="utf-8"))])
            expect(f"the command ends after a connection that {name}", is_gone)
        source = away_far.Source(os.pipe()[0])
        with mock.patch.object(away_far, "SILENT_S", 0.05):
            expect("a far process that hears nothing reads the end of its messages", source.read(1) == b"")


# A git that says when it moves main, and that holds the lock of the index for a moment first, as a long merge does.
SLOW_GIT = """#!/bin/sh
case " $* " in *" merge "*)
    : > "$2/.git/index.lock"; : > "{said}"; sleep 1; rm "$2/.git/index.lock" ;;
esac
exec "{git}" "$@"
"""


def moving_cases(expect: testing.Expect) -> None:
    """Hold a connection that ends while the far process moves main: the step comes to its end."""
    with planted() as host:
        (host.work / "near" / "src" / "a.cpp").write_text("a later main\n", encoding="utf-8")
        git.run(host.work / "near", "commit", "-q", "-a", "-m", "second", extra=IDENTITY)
        said, tools = host.work / "moves", host.work / "tools"
        tools.mkdir()
        (tools / "git").write_text(SLOW_GIT.format(said=said, git=shutil.which("git")), encoding="utf-8")
        (tools / "git").chmod(0o755)
        lines: list[away.Line] = []
        real = away.Line.__init__

        def opened(line: away.Line, far: away.Host, work: Path) -> None:
            """Open a connection, and keep it for the case."""
            real(line, far, work)
            lines.append(line)

        def cut() -> None:
            """End the messages to the far process when git moves main, as the end of ssh does.  The process stays."""
            testing.wait_until(said.is_file, WAIT_S)
            stdin = lines[-1].child.stdin
            assert stdin is not None
            with lines[-1].turn:
                stdin.close()

        breaking = threading.Thread(target=cut)
        with (
            mock.patch.object(away.Line, "__init__", opened),
            testing.environment_variable("PATH", f"{tools}{os.pathsep}{os.environ['PATH']}"),
        ):
            breaking.start()
            code = host.run("true")
        breaking.join()
        far, wanted = host.work / "far", git.head(host.work / "near")
        is_moved = testing.wait_until(lambda: git.head(far) == wanted, WAIT_S)
        rest = git.run(far, "status", "--porcelain", "--untracked-files=no").decode()
        is_locked = (far / ".git" / "index.lock").exists()
        expect("a connection that ends during the move of main gives no verdict", code is None)
        expect(
            f"the far main has the whole move and no lock: {is_moved}, {rest!r}, {is_locked}",
            is_moved and rest == "" and not is_locked,
        )
        expect("a later run works on that host", host.run("true") == 0)


def share_cases(expect: testing.Expect) -> None:
    """Hold two calls of one tree at one time, and the choice of the host."""
    with planted() as host:
        go_on = host.work / "go on"
        script = f"echo > '{host.work}/started'; while [ ! -e '{go_on}' ]; do sleep 0.02; done; exit 5"
        codes: dict[str, int | None] = {}
        first = threading.Thread(target=lambda: codes.update(first=host.run(script)))
        first.start()
        testing.wait_until((host.work / "started").exists, WAIT_S)
        with environment(host.work), away.called(host.call("true"), away.AUTO, (), [host.host()]) as code:
            expect("a second call of a tree runs here while the first one uses the far tree", code is None)
        with mock.patch.object(away, "TAKE_S", 0.05):
            second = threading.Thread(target=lambda: codes.update(second=host.run("exit 6")))
            second.start()
            time.sleep(0.3)
            is_waiting = second.is_alive() and "second" not in codes
            go_on.write_text("", encoding="utf-8")
            first.join()
            second.join()
        expect("a call that names the host waits for the first one", is_waiting and codes == {"first": 5, "second": 6})

    idle, busy = away.Look(away.HERE, 0.0, 224, FREE_MB, True), away.Look(away.HERE, 200.0, 224, FREE_MB, True)
    far, cold = away.Look(FAR, 0.0, 224, FREE_MB, True), away.Look(FAR, 0.0, 224, FREE_MB, False)
    with tempfile.TemporaryDirectory(prefix="away-choice-") as folder_text, environment(Path(folder_text)):
        folder = Path(folder_text) / "calls"

        def chosen(looks: Sequence[away.Look]) -> str:
            """Return the host that a call of 64 slots gets."""
            with away.reserved(folder, looks, 64) as place:
                return place.name

        with mock.patch.object(away, "leased_slots", lambda: 0):
            expect("with two idle hosts, the call runs here", chosen([idle, far]) == away.HERE)
            expect("a busy host gives the call away, also to a host with no build", chosen([busy, cold]) == FAR)
            few = replace(idle, busy=20.0)
            expect("a small load does not pay for a first build", chosen([few, cold]) == away.HERE)
            with away.reserved(folder, [idle, far], 64) as one, away.reserved(folder, [idle, far], 64) as two:
                is_split = {one.name, two.name} == {away.HERE, FAR}
                expect("of two calls that start together, each gets a host of its own", is_split)
                expect("their slots count while they run", away.reserved_slots(folder) == {away.HERE: 64, FAR: 64})
                (two if two.name == FAR else one).move(away.HERE)
                expect("the slots of a call that moves count here", away.reserved_slots(folder) == {away.HERE: 128})
            short = replace(idle, free_mb=25 << 10)
            expect("a host whose memory holds few of the jobs gives the call away", chosen([short, cold]) == FAR)
            shorter = replace(far, free_mb=15 << 10)
            expect("with two such hosts, the one with more memory wins", chosen([shorter, short]) == away.HERE)
            third = away.Look("third", 0.0, 224, FREE_MB, True)
            held = [away.reserved(folder, [idle, far, third], 64) for _ in range(3)]
            with held[0] as one, held[1] as two, held[2] as three:
                names = {one.name, two.name, three.name}
                expect("three hosts share three calls", names == {away.HERE, FAR, "third"})
            expect("no slot counts after the calls", away.reserved_slots(folder) == {})
            (folder / "1-dead.call").write_text(f"{FAR} 64\n", encoding="utf-8")
            expect("the file of a call that ended does not count, and it goes", away.reserved_slots(folder) == {})
            expect("no file stays", not list(folder.glob("*.call")))
        with mock.patch.object(away, "leased_slots", lambda: 128):
            expect("the leases of this host count too", chosen([idle, far]) == FAR)


def reason_cases(expect: testing.Expect) -> None:
    """Hold the calls that never leave this host."""
    with planted() as host, environment(host.work):
        call = host.call("exit 9")

        def runs_here(one: away.Call, words: Sequence[str] = ()) -> bool:
            """Tell if a call that names the far host runs here."""
            with contextlib.redirect_stdout(io.StringIO()), away.called(one, FAR, words, [host.host()]) as code:
                return code is None

        expect("a call with no reason goes to the host that it names", not runs_here(call))
        expect(
            "a word for ctest that names a path keeps a call here", runs_here(call, ["--output-junit", "/tmp/a.xml"])
        )
        expect("the main work tree keeps a call here", runs_here(replace(call, tree=call.repo)))
        expect("a build directory below a folder keeps a call here", runs_here(replace(call, build="a/build")))
        with testing.environment_variable(heavy.STEP_VARIABLE, heavy.STEP_VALUE):
            expect("a step of loop heavy keeps a call here", runs_here(call))
        with jobserver.serving(2) as server, testing.environment_variable(jobserver.VARIABLE, server.makeflags):
            expect("a jobserver, such as that of a landing, keeps a call here", runs_here(call))
        with away.called(call, away.HERE, (), [host.host()]) as code:
            expect("--on here keeps a call here", code is None)
        with away.called(call, away.AUTO, (), []) as code:
            expect("with no other host, a call runs here", code is None)
        no_build = replace(call, must_build=False)
        host.run("true")
        with away.called(no_build, away.AUTO, (), [host.host()]) as code:
            expect("a call with no build goes to the host of the last build", code == 9)
        partial = replace(call, is_partial=True)
        with away.called(partial, away.AUTO, (), [host.host()]) as code:
            expect("a call of some tests goes to the host of the last build", code == 9)
        host.run("true", on=away.HERE)
        for name, one in (("no build", no_build), ("some tests", partial)):
            with away.called(one, away.AUTO, (), [host.host()]) as code:
                expect(f"after a build here, a call with {name} stays here", code is None)
        names = cache.work_root() / "land" / farm_near.HOST_FILE
        names.parent.mkdir(parents=True, exist_ok=True)
        names.write_text("vm-one vm-two\nvm-three\n", encoding="utf-8")
        found = [each.name for each in away.hosts(names.parent)]
        expect(f"the file of the hosts names three of them: {found}", found == ["vm-one", "vm-two", "vm-three"])
        expect("the first one helps a landing", farm_near.configured_host(names.parent) == "vm-one")


def record_cases(expect: testing.Expect) -> None:
    """Hold the way of the records of a far run into the near build directory (assay.loop.away_records)."""
    cost = cost_record.Cost(1.0, 0.5, 0.5, 2.0, 100, 1.0, 3.0)
    with planted() as host:
        near, far, plants = host.tree / "build", host.far / "build", host.work / "plants"
        host.run("true")
        for name in ("test_a", "test_b"):
            test = cost_record.TestRecord(name, "passed", name, 0, cost)
            cost_record.write(cost_record.test_record_file(plants, name), test)
        history.append_line(plants, {"format": history.LINE_FORMAT, "time": "2026-12-28T00:00:00Z", "host": "far host"})
        far.mkdir()
        (far / "old.cost").write_text("a record of an earlier run\n", encoding="utf-8")
        with mock.patch.object(away_far, "RECORD_BYTES", 1):
            code = host.run(f"cp -r '{plants}/.' build/; touch build/*/*; exit 1")
        expect("a red run gives its verdict and its records", code == 1)
        read = [cost_record.read_test(Path(cost_record.test_record_file(near, name))) for name in ("test_a", "test_b")]
        expect("the records are here", [record.cost.wall_s for record in read] == [2.0, 2.0])
        expect("a record of an earlier run there does not come back", not (near / "old.cost").exists())
        with environment(host.work):
            facts, rows = runs.read_run(runs.kept_runs()[-1])
        expect("a kept file holds each measurement", [row.name for row in rows] == ["test_a", "test_b"])
        is_named = facts["host"] == "far host" and facts["tree"] == str(host.tree) and facts["exit"] == 1
        expect("it names the host, the tree and the exit of the call", is_named)
        hosts = [line["host"] for line in history.read_lines(near)]
        expect("the loop history has the line of the run with its host", hosts == ["far host"])


def word_cases(expect: testing.Expect) -> None:
    """Hold the words of a far call of `loop test`: each option of the call goes over, and no second host comes in."""
    with planted() as host:
        only = host.work / "only.txt"
        only.write_text("test_a\n", encoding="utf-8")
        calls: list[away.Call] = []

        @contextlib.contextmanager
        def called(call: away.Call, on: str, words: Sequence[str]) -> Iterator[int]:
            """Keep the call, and give an exit."""
            calls.append(call)
            yield 44 if (on, list(words)) == ("vm", ["-R", "a"]) else 45

        given = ["--on", "vm", "-j", "7", "--no-build", "--all", "--own-passes", "--build-only", "--parse-apart"]
        given += ["--labels", "x|y", "--only", str(only), "--no-keep"]
        with mock.patch.object(away, "called", called):
            code = affected.main([str(host.tree / "build"), *given, "--", "-R", "a"])
        expect("the exit of a far call is the one of the call", code == 44)
        words = calls[0].command("/far/tree", "/far/given")
        expect(
            "the call goes to the loop of the far tree and stays there",
            words[1:][:5] == ["/far/tree/utils/bin/loop", "test", "/far/tree/build", "--on", "here"],
        )
        # Each option of the parser must be in the words, apart from the ones that no far call takes.
        parser = affected.option_parser()
        names = {max(action.option_strings, key=len) for action in parser._actions if action.option_strings}
        apart = {"--help", "--plan", "--self-test", "--ctest"}
        missing = sorted(names - apart - set(words))
        expect(f"each option of the call goes over: {missing}", not missing)
        values = {name: words[words.index(name) + 1] for name in ("--jobs", "--labels", "--only")}
        expect("their values go over", values == {"--jobs": "7", "--labels": "x|y", "--only": "/far/given"})
        expect("the words for ctest go over", words[-3:] == ["--", "-R", "a"])
        expect("the file of --only goes over", calls[0].given == b"test_a\n" and not calls[0].must_build)
        with mock.patch.object(away, "called", called):
            for words in ([], ["--only", str(only)], ["--labels", "x"]):
                affected.main([str(host.tree / "build"), "--on", "vm", *words])
        partial = [each.is_partial for each in calls]
        expect(f"a call of some tests tells it: {partial}", partial == [True, False, True, True])


def tree_change_cases(expect: testing.Expect) -> None:
    """Hold the changes of a command in the far tree: each one comes back, and an edit here during the run stays."""
    with planted() as host:
        near = host.tree
        (near / "old").mkdir()
        (near / "old" / "gone.txt").write_text("a file that the command removes\n", encoding="utf-8")
        commit(near, "a file more")
        kept_ns = (near / "src" / "b.cpp").stat().st_mtime_ns
        script = (
            "echo changed > src/a.cpp; mkdir -p new/deep; echo new > new/deep/file.txt; ln -s a.cpp src/link; "
            "chmod +x tool.sh; rm -r old; mkdir -p build; echo > build/a.o"
        )
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = host.run(f"{script}; exit 3")
        expect("a command with changes keeps its exit", code == 3)
        expect("each change of the tree is here, also with a red exit", content(near) == content(host.far))
        is_whole = (near / "new" / "deep" / "file.txt").read_text(encoding="utf-8") == "new\n"
        expect("a new file, a link and a mode came back", is_whole and os.access(near / "tool.sh", os.X_OK))
        expect("a removed folder is gone here too", not (near / "old").exists())
        expect("no build directory came back", not (near / "build" / "a.o").exists())
        expect("a file with no change keeps its time", (near / "src" / "b.cpp").stat().st_mtime_ns == kept_ns)
        expect("a line names the changes", "src/a.cpp" in out.getvalue() and "new/deep/file.txt" in out.getvalue())

        go_on, edited, removed = host.work / "go on", near / "src" / "a.cpp", near / "src" / "b.cpp"
        script = (
            f"echo > '{host.work}/started'; while [ ! -e '{go_on}' ]; do sleep 0.02; done; "
            "echo there > src/a.cpp; rm src/b.cpp; echo there > tool.sh"
        )
        out = io.StringIO()
        codes: list[int | None] = []
        with contextlib.redirect_stdout(out):
            running = threading.Thread(target=lambda: codes.append(host.run(script)))
            running.start()
            testing.wait_until((host.work / "started").exists, WAIT_S)
            edited.write_text("an edit here\n", encoding="utf-8")
            removed.write_text("an edit of a file that the command removes\n", encoding="utf-8")
            go_on.write_text("", encoding="utf-8")
            running.join()
        texts = [path.read_text(encoding="utf-8") for path in (edited, removed, near / "tool.sh")]
        wanted = ["an edit here\n", "an edit of a file that the command removes\n", "there\n"]
        expect("an edit here during the run stays, and the other changes come", codes == [0] and texts == wanted)
        named = [line for line in out.getvalue().splitlines() if "changed on both hosts" in line]
        expect(f"one line names each such file: {named}", len(named) == 2)


def command_cases(expect: testing.Expect) -> None:
    """Hold `loop heavy` with a second host: its words, its choice of the host, and the records of its builds."""
    with planted() as host:
        calls: list[away.Call] = []

        @contextlib.contextmanager
        def called(call: away.Call, on: str) -> Iterator[int]:
            """Keep the call, and give an exit."""
            calls.append(call)
            yield 44 if on == "vm" else 45

        folder = host.tree / "src"
        with mock.patch.object(away, "called", called):
            words = ["-C", str(folder), "-j", "7", "--on", "vm", "--", "cmake", "--build", "build-tsan"]
            expect("the exit of a far command is the one of the call", heavy.main(words) == 44)
            heavy.main(["-C", str(host.tree), "--on", "vm", "--", "ctest", "--test-dir", "build", "-R", "x"])
            heavy.main(["-C", str(host.tree), "--on", "vm", "--", "bash", "-c", "cmake --build 'build' && ls"])
            heavy.main(["-C", str(host.tree), "--on", "vm", "--", "ls"])
            count = len(calls)
            with mock.patch.object(heavy, "run_step", mock.Mock(return_value=None)) as here:
                heavy.main(["-C", str(host.tree), "--", "ls"])
            expect("with no --on, a command runs here", len(calls) == count and here.call_count == 1)
        found = calls[0].command("/far/tree", "")
        wanted = ["/far/tree/utils/bin/loop", "heavy", "-C", "/far/tree/src", "-j", "7", "--", *words[7:]]
        expect(f"the command goes to the loop of the far tree: {found[1:]}", found[1:] == wanted)
        expect("the call has the slots of the command", calls[0].jobs == 7 and calls[0].title == "loop heavy")
        named = [(call.build, call.must_build) for call in calls]
        expect(
            f"a build can go to each host, and a ctest goes to the host of its programs: {named}",
            named == [("build-tsan", True), ("build", False), ("build", True), ("", False)],
        )
        cost = cost_record.Cost(1.0, 0.5, 0.5, 2.0, 100, 1.0, 3.0)
        for build in ("build", "build-tsan"):
            record = cost_record.TestRecord(f"test_{build}", "passed", "test", 0, cost)
            cost_record.write(cost_record.test_record_file(host.work / "plants" / build, f"test_{build}"), record)
        script = f"cp -r '{host.work}/plants/.' .; touch build*/*/*"
        call = replace(host.call(script), build="", title="loop heavy")
        with environment(host.work), away.called(call, FAR, (), [host.host()]) as code:
            expect("a command that names no build runs there", code == 0)
        tests = [
            Path(cost_record.test_record_file(host.tree / build, f"test_{build}")) for build in ("build", "build-tsan")
        ]
        expect("the records of each of its build directories come back", all(path.is_file() for path in tests))


def clean_cases(expect: testing.Expect) -> None:
    """Hold the removal of the far trees whose near tree is gone."""
    with planted() as host:
        near, repo = host.work / "near", host.work / "far"
        other = near / ".worktrees" / "other"
        git.run(near, "worktree", "add", "-q", "--detach", str(other))
        kept = repo / ".worktrees" / "by-hand"
        git.run(repo, "worktree", "add", "-q", "--detach", str(kept))
        with environment(host.work):
            call = replace(host.call("mkdir -p build && echo > build/a.o"), tree=str(other))
            with away.called(call, FAR, (), [host.host()]) as code:
                pass
            far_other = repo / ".worktrees" / "other"
            expect("a call makes its tree on the far host", code == 0 and (far_other / "build" / "a.o").is_file())
            host.run("true")
            expect("a tree that is still here stays there", far_other.is_dir())
            git.run(near, "worktree", "remove", str(other))
            host.run("true")
        expect("a tree that is gone here goes there with its build directory", not far_other.exists())
        listed = git.run(repo, "worktree", "list", "--porcelain").decode()
        expect("git forgets that tree", str(far_other) not in listed and str(host.far) in listed)
        expect("a tree that no call made stays", kept.is_dir())
        expect("no rest of a removal stays", not list((repo / ".worktrees").glob(f"{away_far.GONE_PREFIX}*")))


def configure_cases(expect: testing.Expect) -> None:
    """Hold the configure of the far build directory with the CMake cache of the near one."""
    with planted() as host:
        cmake = testing.planted_program(
            host.work, "cmake", "import sys\nopen(sys.argv[4] + '/configures', 'a').write('one\\n')\n"
        )
        (host.tree / "build").mkdir()
        near = host.tree / "build" / away_far.CACHE_FILE
        rest = f"CMAKE_COMMAND:INTERNAL={cmake}\n"
        near.write_text(f"# a comment\nOPTION:BOOL=ON\n{rest}", encoding="utf-8")
        script = "test $(wc -l < build/configures) = {}"
        expect("a first call configures the far build directory", host.run(script.format(1)) == 0)
        far = host.far / "build" / away_far.CACHE_FILE
        expect("it has the cache of the near one", far.read_text(encoding="utf-8") == near.read_text(encoding="utf-8"))
        near.write_text(f"# another comment\nOPTION:BOOL=ON\nX:INTERNAL=1\n{rest}", encoding="utf-8")
        expect("an internal entry configures nothing", host.run(script.format(1)) == 0)
        near.write_text(f"OPTION:BOOL=OFF\n{rest}", encoding="utf-8")
        expect("a changed option configures it again", host.run(script.format(2)) == 0)
        other = shutil.copy2(cmake, host.work / "other-cmake")
        rest = f"CMAKE_COMMAND:INTERNAL={other}\n"
        near.write_text(f"OPTION:BOOL=OFF\n{rest}", encoding="utf-8")
        expect("a different cmake configures it again", host.run(script.format(3)) == 0)
        cmake = str(other)
        Path(cmake).write_text("#!/bin/sh\necho no; exit 1\n", encoding="utf-8")
        near.write_text(f"OPTION:BOOL=MAYBE\n{rest}", encoding="utf-8")
        expect("a configure that fails there gives no verdict", host.run("true") is None)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    cases = (copy_cases, change_cases, verdict_cases, end_cases, lost_cases, moving_cases, share_cases, reason_cases)
    rest = (record_cases, word_cases, tree_change_cases, command_cases, clean_cases, configure_cases)
    return testing.run(__name__.removeprefix("assay."), argv, (*cases, *rest))
