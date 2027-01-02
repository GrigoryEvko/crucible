"""The test of the farm when a part of it fails or stops (assay.loop.farm, assay.loop.farm_near).

`guard selftest tests.loop.test_farm_failures` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The tree, the compiler and the far process are those of tests.loop.test_farm.  A failure must never give a result of an
old input, a wait with no end, or more compiles on this host than it can hold.
"""

import asyncio
import contextlib
import fcntl
import itertools
import marshal
import os
import subprocess
import tempfile
import threading
import time
from collections.abc import Callable
from pathlib import Path
from unittest import mock

from assay.core import testing
from assay.loop import balance, farm, farm_near, heavy
from assay.tests.loop.test_farm import WAIT_S, compile_words, compiled, planted_tree

# The seconds until a case gives up an answer that never comes.
SHORT_S = 0.5
# The compiles that ask at the same time with no near process.
ALONE_COMPILES = 6


def near_of(tree: Path, work: Path, host: str = "") -> farm_near.Near:
    """Return a near process of a tree in this process, with no server."""
    return farm_near.Near(host, str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")


def state_cases(expect: testing.Expect) -> None:
    """Hold the states that a session keeps: only the ones of files that went to the far host."""
    with planted_tree() as (tree, work):

        async def closed(hold: Callable[[farm_near.Near], contextlib.AbstractAsyncContextManager[object]]) -> bool:
            """End a session whose scan found each file, and tell if the session kept its states."""
            near = near_of(tree, work)
            near.inputs.changes([])
            with mock.patch.object(near, "ask", mock.AsyncMock(return_value=({}, b""))):
                async with hold(near):
                    await near.close()
            return Path(near.state).exists()

        @contextlib.asynccontextmanager
        async def nothing(_near: farm_near.Near):  # type: ignore[no-untyped-def]
            """Leave each file with no message."""
            yield

        @contextlib.asynccontextmanager
        async def sent(near: farm_near.Near):  # type: ignore[no-untyped-def]
            """Give each file the number of a message."""
            near.inputs.sent_at = dict.fromkeys(near.inputs.sent_at, 1)
            yield

        @contextlib.asynccontextmanager
        async def scanning(near: farm_near.Near):  # type: ignore[no-untyped-def]
            """Hold the turn of a scan that does not end."""
            near.inputs.sent_at = dict.fromkeys(near.inputs.sent_at, 1)
            with mock.patch.object(farm_near, "ANSWER_S", SHORT_S):
                async with near.scans.turn:
                    yield

        expect("a session with a file that no message held keeps no state", not asyncio.run(closed(nothing)))
        expect("a session that ends during a scan keeps no state", not asyncio.run(closed(scanning)))
        expect("a session that sent each file keeps its states", asyncio.run(closed(sent)))
        hidden = tree / "src" / "a.cpp"
        hidden.chmod(0)
        refused = False
        try:
            list(farm.packed([str(hidden)], str(tree)))
        except OSError:
            refused = True
        expect("a file that is there and does not read is an error, and no skip", refused or os.geteuid() == 0)
        gone = list(farm.packed([str(tree / "src" / "none.cpp")], str(tree)))
        expect("a file that is gone makes no entry", gone == [])


def token_cases(expect: testing.Expect) -> None:
    """Hold the token of the far host: it counts only until the next start of that host."""
    with planted_tree() as (tree, work):
        far = Path(f"{tree}{farm_near.OWN_SUFFIX}")
        words = compile_words(tree, "a.cpp", "a.o")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            compiled(tree, handed, words)
        kept = (far / "include" / "part.h").stat().st_ino
        token = far / farm.TOKEN_FILE
        facts = marshal.loads(token.read_bytes())
        token.write_bytes(marshal.dumps({**facts, "boot": "another start"}))
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            reply = compiled(tree, handed, words)
        sent_again = (far / "include" / "part.h").stat().st_ino != kept
        expect("after a new start of the far host, each input goes over again", reply is not None and sent_again)


def rest_cases(expect: testing.Expect) -> None:
    """Hold the rests of an earlier session on the far host: its compiles, and a folder at the path of a file."""
    with planted_tree() as (tree, work):
        far = f"{tree}{farm_near.OWN_SUFFIX}"
        others = [f"{tree}-other{farm_near.OWN_SUFFIX}", far]
        # Each process waits for the end of its standard input, so it lives until the case ends it.
        left = [
            subprocess.Popen(["cat"], stdin=subprocess.PIPE, env={**os.environ, farm.FAR_ENV: name}) for name in others
        ]
        folder = Path(far, "src", "a.cpp")
        folder.mkdir(parents=True)
        (folder / "old.h").write_text("old\n", encoding="utf-8")
        try:
            with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
                reply = compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
                ended = testing.wait_until(lambda: left[1].poll() is not None, WAIT_S)
            expect("a new session ends each compile of an earlier one in its tree", ended)
            expect("it ends no compile of a different tree", left[0].poll() is None)
            expect("a file replaces a folder at its path", reply is not None and folder.is_file())
        finally:
            for process in left:
                process.kill()
                process.communicate()


def store_cases(expect: testing.Expect, far: Path) -> None:
    """Hold the store of a message with many files: its threads, the bytes of each file, and an error of one file."""
    texts = {f"include/{number % 7}/{number}.h": b"%d" % number * (number % 5) for number in range(300)}
    entries: list[tuple[str, int, int, str | None]] = [(name, 0o640, len(text), None) for name, text in texts.items()]
    entries.insert(100, ("include/link.h", 0o777, 0, "0/0.h"))
    stored: dict[str, farm.State] = {}
    # Two files must be on their way at one time to open the gate.
    gate, real, calls = threading.Barrier(2), os.replace, itertools.count()

    def gated(source: str, target: str) -> None:
        """Move a file to its path, and let the first two wait for each other."""
        if next(calls) < 2:
            gate.wait(WAIT_S)
        real(source, target)

    with mock.patch.object(os, "replace", gated), contextlib.suppress(threading.BrokenBarrierError):
        farm.store_files(str(far), entries, b"".join(texts.values()), stored)
    expect("the far process writes some files of a message at one time", not gate.broken)
    found = {name: (far / name).read_bytes() for name in texts if (far / name).is_file()}
    is_link = (far / "include" / "link.h").is_symlink() and os.readlink(far / "include" / "link.h") == "0/0.h"
    expect("each file of a message has its own bytes, and a link its target", found == texts and is_link)
    now = {name: farm.signature(os.lstat(far / name)) for name, *_ in entries if os.path.lexists(far / name)}
    expect("the far process holds the state of each file of a large message", stored == now and len(now) == 301)
    far.mkdir(exist_ok=True)
    (far / "file").write_text("no folder\n", encoding="utf-8")
    kept = dict(stored)
    with contextlib.suppress(OSError):
        farm.store_files(str(far), [("a.h", 0o644, 0, None), ("file/b.h", 0o644, 0, None)], b"", stored)
        stored["no error"] = (0, 0, 0, 0)
    expect("a file that cannot be written gives an error, and no state of its message", stored == kept)


def stored_cases(expect: testing.Expect) -> None:
    """Hold the token of a far tree and the state of each file that a session stored there."""
    with tempfile.TemporaryDirectory(prefix="farm-token-") as far_text:
        far = Path(far_text)
        token_file = far / farm.TOKEN_FILE
        names = ["include/part.h", "build/program", "build/quarantine/row.txt", "build/quarantine/gone.txt"]
        stored: dict[str, farm.State] = {}
        farm.store_files(far_text, [(name, 0o644, 4, None) for name in names], b"part" * len(names), stored)
        expect("the far process holds the state of each file that it stored", list(stored) == names)
        store_cases(expect, far / "many")
        token_file.mkdir()
        farm.keep_token(far_text, "a token", ["build"], stored)
        token_file.rmdir()
        nothing: tuple[str, dict[str, farm.State], list[str]] = ("", {}, [])
        expect("a token that cannot be written is no error, and no token counts", farm.taken_token(far_text) == nothing)
        farm.keep_token(far_text, "a token", ["build"], stored)
        taken = [farm.taken_token(far_text) for _ in range(2)]
        once = [("a token", stored, []), nothing]
        expect("a token counts for one session, with the state of each file", taken == once)
        farm.keep_token(far_text, "a token", ["build"], stored)
        (far / names[1]).write_text("a program of another user\n", encoding="utf-8")
        (far / names[3]).unlink()
        strange, kept = far / "build" / "quarantine" / "new.txt", far / "build" / "a.o"
        for path in (strange, kept):
            path.write_text("a file of another user\n", encoding="utf-8")
        token, left, changed = farm.taken_token(far_text)
        expect(
            "the token names each stored file that changed or is gone, and the other files keep their state",
            token == "a token" and sorted(changed) == [names[1], names[3]] and list(left) == [names[0], names[2]],
        )
        is_clean = not strange.exists() and kept.exists()
        expect("the far host removes an input that nobody stored, and no other file", is_clean)
        token_file.write_bytes(b"no record\n")
        expect("a damaged token does not count", farm.taken_token(far_text) == nothing and not token_file.exists())


def foreign_cases(expect: testing.Expect) -> None:
    """Hold another user of the far tree, such as the gate of the far host: no compile there reads what it left."""

    async def refused(tree: Path, work: Path) -> tuple[str, bool]:
        """Open a farm that asks for the load first, and return its problem, and whether the samples go on."""
        near = near_of(tree, work, farm_near.OWN_HOST)
        with mock.patch.object(balance, "SAMPLE_S", 0.001):
            asking = asyncio.create_task(farm_near.measure(near, mock.Mock()))
            await near.open()
            await asyncio.sleep(0.1)
        is_sampled = not asking.done()
        asking.cancel()
        return near.problem, is_sampled

    with planted_tree() as (tree, work):
        far = Path(f"{tree}{farm_near.OWN_SUFFIX}")
        words = compile_words(tree, "a.cpp", "a.o")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            compiled(tree, handed, words)
        changed, added = far / "include" / "part.h", far / "include" / "added.h"
        changed.write_text("a text of another user\n", encoding="utf-8")
        added.write_text("a file of another user\n", encoding="utf-8")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            reply = compiled(tree, handed, words)
        expect(
            "a file of the far tree that changed between two sessions goes over again, and a new one goes away",
            reply is not None and changed.read_bytes() == b"part 1\n" and not added.exists(),
        )
        lines: list[str] = []
        with open(f"{tree}.lock{farm_near.OWN_SUFFIX}", "a", encoding="ascii") as gate_lock:
            fcntl.flock(gate_lock, fcntl.LOCK_EX)
            with farm_near.session(farm_near.OWN_HOST, tree, work, lines.append) as handed:
                reply = compiled(tree, handed, words)
            problem, is_sampled = asyncio.run(refused(tree, work))
        expect(
            f"while a gate of the far host holds its tree, each compile runs here: {lines[-1]}",
            reply is None and "holds the lock" in lines[-1],
        )
        expect(
            f"the reason of the refusal comes also when another question is the first one: {problem}",
            "holds the lock" in problem and is_sampled,
        )
        other_work = work / "other"
        other_work.mkdir()
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            compiled(tree, handed, words)
            with farm_near.session(farm_near.OWN_HOST, tree, other_work, lambda _: None) as later:
                reply = compiled(tree, later, words)
                left = compiled(tree, handed, words)
        expect("a new session ends the far process of an earlier one", reply is not None and left is None)


def late_cases(expect: testing.Expect) -> None:
    """Hold the files that change after the start scan of a session, and that no dependency file names.

    The gate puts the change into its tree after the start of a session.  A header that only the near host has can hide
    an older one of the same name, and the compile there then names just the older one.
    """
    with planted_tree() as (tree, work):
        far = Path(f"{tree}{farm_near.OWN_SUFFIX}")
        listed, marker = tree / "src" / "list.txt", tree / "src" / "marker.txt"
        listed.write_text("row 1\n", encoding="utf-8")
        words = [*compile_words(tree, "a.cpp", "a.o"), f"{farm.PLUGIN_WORD}p-list={listed}"]
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            compiled(tree, handed, words)
        marker.write_text("the start scan\n", encoding="utf-8")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            is_scanned = testing.wait_until((far / "src" / "marker.txt").is_file, WAIT_S)
            (tree / "include" / "hidden.h").write_text("a new header\n", encoding="utf-8")
            reply = compiled(tree, handed, words)
            expect(
                "the first compile of a build sends a file that came after the start scan",
                is_scanned and reply is not None and (far / "include" / "hidden.h").is_file(),
            )
            listed.write_text("row 2\n", encoding="utf-8")
            old, new = compiled(tree, handed, words), compiled(tree, handed, words)
            expect("a compile whose plugin read an old file there runs again here", old is None)
            is_sent = (far / "src" / "list.txt").read_text(encoding="utf-8") == "row 2\n"
            expect("the next compile goes there after the file", new is not None and is_sent)
            (tree / "include" / "late.h").write_text("a later header\n", encoding="utf-8")
            error = compiled(tree, handed, compile_words(tree, "bad.cpp", "b.o"))
            reply = compiled(tree, handed, words)
            expect(
                "the next compile after an error sends each new file first",
                error is None and reply is not None and (far / "include" / "late.h").is_file(),
            )


def timer_cases(expect: testing.Expect) -> None:
    """Hold the two timers of the near process when a file of them fails, and a far host whose process ended first."""

    async def is_going_on(task: asyncio.Task[None], called: mock.Mock) -> bool:
        """Wait until a function that fails got three calls or the timer ended, and tell if the timer goes on."""
        while called.call_count < 3 and not task.done():
            await asyncio.sleep(0.001)
        goes_on = not task.done()
        task.cancel()
        await asyncio.gather(task, return_exceptions=True)
        return goes_on

    async def run(tree: Path, work: Path) -> tuple[list[bool], str]:
        """Run each timer with a function that fails, then end the use of a far host whose process is gone."""
        near, failing = near_of(tree, work), mock.Mock(side_effect=OSError("a planted error"))
        found: list[bool] = []
        with mock.patch.object(balance, "SAMPLE_S", 0.001), mock.patch.object(farm_near, "LOAD_S", 0.001):
            measuring = asyncio.create_task(farm_near.measure(near, mock.Mock(add=failing)))
            found.append(await is_going_on(measuring, failing))
            failing.reset_mock()
            with mock.patch.object(near.desk, "settle", failing):
                writing = asyncio.create_task(farm_near.write_load(near, work / "load"))
                found.append(await is_going_on(writing, failing))
        lost = near_of(tree, work, "no-host")
        lost.shell = ["sh", "-c", "exit 0 #"]
        await lost.open()
        errors = await asyncio.gather(lost.answers, return_exceptions=True)
        return found, f"{lost.problem}, {errors}"

    with planted_tree() as (tree, work):
        found, problem = asyncio.run(run(tree, work))
    expect(f"an error of the table or of the desk ends no timer: {found}", found == [True, True])
    ended = "the connection to the far host ended, [None]"
    expect(f"a far process that ends at once gives its reason and no other error: {problem}", problem == ended)


def memory_cases(expect: testing.Expect) -> None:
    """Hold the memory of the far host: what a session measures there, and the budget and the table that get it."""
    with tempfile.TemporaryDirectory(prefix="farm-group-") as folder:
        Path(folder, "memory.stat").write_text(f"anon {300 << 20}\nfile {900 << 20}\n", encoding="ascii")
        with mock.patch.object(farm, "own_group", lambda: folder):
            expect("the own memory of a session holds no file page", farm.own_memory_mb() == 300)
        with mock.patch.object(farm, "own_group", lambda: f"{folder}/none"):
            expect("a host that gives no number gives 0", farm.own_memory_mb() == 0)

    async def followed(tree: Path, work: Path) -> list[tuple[int, ...]]:
        """Run the samples of a session whose far host gets free, and return the counts of each row."""
        near, rows = near_of(tree, work), []
        near.is_open = True
        near.desk.open_far(200, 20_000, lambda: 20_000.0)
        looks = iter([(20_000, 0), (90_000, 10_000), (30_000, 10_000)])

        async def answer(_head: farm.Head) -> tuple[farm.Head, bytes]:
            """Give the load of the far host with the next look at its memory."""
            free_mb, own_mb = next(looks)
            return {"load": farm.host_load(), "free_mb": free_mb, "own_mb": own_mb}, b""

        table = mock.Mock(add=lambda _near, _far, counts: rows.append(counts))
        with mock.patch.object(balance, "SAMPLE_S", 0.001), mock.patch.object(near, "ask", answer):
            measuring = asyncio.create_task(farm_near.measure(near, table))
            with contextlib.suppress(StopIteration, RuntimeError):
                await measuring
        return rows

    with planted_tree() as (tree, work):
        rows = asyncio.run(followed(tree, work))
    names = [balance.COUNTS.index(name) for name in balance.FAR_MEMORY]
    budgets, _, free, own = ([row[at] for row in rows[:3]] for at in names)
    expect(
        f"the budget of the far host follows its memory at each sample: {budgets}", budgets[1] > budgets[2] > budgets[0]
    )
    expect("the table has the memory of each sample", (free, own) == ([20_000, 90_000, 30_000], [0, 10_000, 10_000]))


def write_cases(expect: testing.Expect) -> None:
    """Hold a far tree that takes no file, as with a full disk: each compile runs here, and the last line tells why."""
    with planted_tree() as (tree, work):
        closed = Path(f"{tree}{farm_near.OWN_SUFFIX}", "src")
        closed.mkdir(parents=True)
        closed.chmod(0o500)
        lines: list[str] = []
        try:
            with farm_near.session(farm_near.OWN_HOST, tree, work, lines.append) as handed:
                reply = compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
        finally:
            closed.chmod(0o700)
        is_told = reply is None and "Permission denied" in lines[-1]
        expect(f"a far tree that takes no file leaves each compile here: {lines[-1]}", is_told or os.geteuid() == 0)
        kept = Path(f"{tree}{farm_near.OWN_SUFFIX}", farm.TOKEN_FILE).exists()
        expect("such a session keeps no token", not kept or os.geteuid() == 0)


def silent_cases(expect: testing.Expect) -> None:
    """Hold a far process that gives no answer, and one whose shell writes a line first: each compile then runs here.

    The first reason stays, also after a later one.
    """

    async def problem_of(tree: Path, work: Path, script: str) -> str:
        """Open a farm whose shell runs a script, and return the problem."""
        near = near_of(tree, work, "no-host")
        near.shell = ["sh", "-c", script]
        asking = asyncio.create_task(farm_near.measure(near, mock.Mock()))
        # The first sample comes before the connection, so the next one asks the far process.
        with mock.patch.object(balance, "SAMPLE_S", 0.05):
            await near.open()
        asking.cancel()
        near.shut("a later reason")
        return near.problem

    with planted_tree() as (tree, work):
        # The shell keeps its standard output open and gives no answer, so only the limit of the answer ends the wait.
        with mock.patch.object(farm_near, "ANSWER_S", SHORT_S):
            silent = asyncio.run(problem_of(tree, work, "cat > /dev/null; exit"))
        expect(f"a silent far process ends the use of the far host: {silent}", "no answer" in silent)
        noisy = asyncio.run(problem_of(tree, work, "echo a line of a start file; exec cat > /dev/null"))
        expect(f"a line before the first message does too: {noisy}", "no message of the farm" in noisy)


def alone_cases(expect: testing.Expect) -> None:
    """Hold the compiles whose near process ended: only a few of them run at the same time."""
    with planted_tree() as (tree, work), mock.patch.object(farm, "CPUS_PER_ALONE", 1 << 20):
        path = str(work / "gone.socket")
        guard = threading.Lock()
        running, most = [0], [0]

        def compile_here() -> None:
            """Hold a place with no near process, and count the places at that time."""
            with farm.placed(compile_words(tree, "a.cpp", "a.o"), str(tree), {farm.SOCKET_ENV: path}, None):
                with guard:
                    running[0] += 1
                    most[0] = max(most[0], running[0])
                time.sleep(0.02)
                with guard:
                    running[0] -= 1

        threads = [threading.Thread(target=compile_here) for _ in range(ALONE_COMPILES)]
        with mock.patch.object(farm, "ALONE_S", 0.01):
            for thread in threads:
                thread.start()
            for thread in threads:
                thread.join()
        expect(f"{ALONE_COMPILES} compiles with no near process run one after the other: {most[0]}", most == [1])


def refusal_cases(expect: testing.Expect) -> None:
    """Hold each reply that must not count: a missing object, a killed compiler, a strange file and another text."""
    with planted_tree() as (tree, work):
        for name in ("silent", "killed", "crowded"):
            (tree / "src" / f"{name}.cpp").write_text(f"{name}\n", encoding="utf-8")
        lines: list[str] = []
        with farm_near.session(farm_near.OWN_HOST, tree, work, lines.append) as handed:
            silent = compiled(tree, handed, compile_words(tree, "silent.cpp", "s.o"))
            killed = compiled(tree, handed, compile_words(tree, "killed.cpp", "k.o"), expects_error=True)
            crowded = compiled(tree, handed, compile_words(tree, "crowded.cpp", "c.o"), expects_error=True)
            with mock.patch.object(farm, "version", lambda: "another text"):
                other = compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
        expect("a compile that exits 0 with no object runs again here", silent is None and "writes no" in lines[-1])
        expect("a compile whose program a signal ended runs again here", killed is None)
        expect("a compile that must fail and fails on a full disk runs again here", crowded is None)
        counted = '"there": 0, "here": 4, "again": 3' in lines[-1]
        expect(f"a compile with another text of the module gets its place here: {lines[-1]}", other is None and counted)
        folder = f"{farm.REPORT_FOLDER}/a.o"
        job = {"command": ["cc", f"{farm.REPORT_WORD}{folder}"], "outputs": ["a.o"]}
        taken = [
            farm.is_output(job, path)
            for path in ("a.o", f"{folder}/x{farm.REPORT_SUFFIX}", "b.o", "/etc/a", f"../x{farm.REPORT_SUFFIX}")
        ]
        expect(f"only the named files and the reports of a compile count: {taken}", taken == [True, True, *[False] * 3])
        broken = work / "broken-cc"
        broken.write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
        broken.chmod(0o755)
        refused = False
        with contextlib.suppress(farm.FarmError):
            farm.compiler_programs(str(broken))
            refused = True
        expect("a driver that does not name its programs is an error", not refused)


def load_cases(expect: testing.Expect) -> None:
    """Hold the file of the desk after the end of its process: its old numbers count for nothing."""
    with planted_tree() as (tree, work):
        socket_path = str(work / f"{tree.name}.socket")
        path = farm_near.status_file(socket_path, farm_near.LOAD_SUFFIX)
        path.write_text("     7      9000\n", encoding="ascii")
        try:
            expect("an old file with no lock gives zeros", farm_near.desk_load(socket_path) == (0, 0))
            with open(path, encoding="ascii") as handle:
                fcntl.flock(handle, fcntl.LOCK_EX)
                found = farm_near.desk_load(socket_path)
                held = farm_near.held_gb(socket_path)()
            expect(f"a file with its lock gives its numbers: {found}", found == (7, 9000))
            expect(f"the memory is a part of the peaks: {held:.2f} GB", 0.0 < held < 9000 / heavy.MB_PER_GB)
        finally:
            path.unlink()
        with mock.patch.object(heavy, "unreserved_gb", lambda _pool: held):
            near = near_of(tree, work)
            left = near.desk.near.shared_mb()
        expect(f"the desk gives the compiles the peaks that hold that memory: {left:.0f} MB", round(left) == 9000)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    groups = (
        state_cases,
        token_cases,
        stored_cases,
        rest_cases,
        foreign_cases,
        late_cases,
        timer_cases,
        memory_cases,
        write_cases,
        silent_cases,
        alone_cases,
        refusal_cases,
        load_cases,
    )
    return testing.run(__name__.removeprefix("assay."), argv, groups)
