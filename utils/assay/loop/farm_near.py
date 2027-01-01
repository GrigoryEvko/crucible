"""loop farm — the near process of the farm, which gives each compile of a build its place (assay.loop.farm).

usage: loop farm --tree TREE --socket SOCKET --lock LOCK [--host HOST] [--builds BUILDS]

The text of assay.loop.farm gives the rules of the farm.  This module holds the process that serves the compiles of a
build, and the session of the gate that starts it.  It is apart from that module, because each compile imports that one
to ask for its place.  A round has more than 1,000 compiles that wait at one time, and the import of asyncio alone
costs each one 7 MB and 47 ms.
"""

import asyncio
import concurrent.futures
import contextlib
import fcntl
import hashlib
import json
import marshal
import math
import os
import resource
import shlex
import stat
import subprocess
import sys
import time
from collections.abc import AsyncIterator, Awaitable, Callable, Iterator, Mapping
from dataclasses import asdict
from pathlib import Path
from typing import NamedTuple

from assay.core import meter
from assay.core import record as cost_record
from assay.loop import balance, database, desk, farm, heavy, machine, readset
from assay.loop.farm import FarmError, Head

# The folder of the two files that the event loop writes, on a file system in memory (status_file()).
STATUS_FOLDER = Path("/dev/shm")
# The threads that wait for the files of the near host.  A full log of the file system blocks each write for seconds,
# and a small count then also stops the reads that a compile needs.
FILE_THREADS = 128
# The words that start the near process in a control group of its own.  The gate and its tests are in a different one,
# so the near process gets a CPU also beside more tests than CPUs.  It needs less than two CPUs.  The group stands in the
# root slice of the user manager.  Without that slice, it stands in app.slice.  Under memory pressure, systemd-oomd can
# end each group of app.slice, and the end of this process ends the landing.
SCOPE_WORDS = (
    "systemd-run",
    "--user",
    "--scope",
    "--quiet",
    "--collect",
    "--slice=-.slice",
    "-p",
    "CPUWeight=1000",
    "--",
)
# The end of the name of the file with the count of the compiles on the near host, and the seconds between two writes
# of it (the load).
LOAD_SUFFIX = ".running"
LOAD_S = 0.25
# The memory of the compiles that run for each MB of the sum of their peaks.  It was 40 % to 80 % in full rounds of the
# gate on 2026-12-26, because each compile is at its peak for a short time (the memory of assay.loop.desk).
HELD_PART = 0.6
# The end of the name of the file with the samples of the two hosts (the balance).
BALANCE_SUFFIX = ".balance"
# The end of the name of the file with each job of a session and the facts of the far host (ended_jobs()).
COMPILES_SUFFIX = ".compiles"
# The end of the name of the file with the output of each test that failed on the far host, its name in the logs of a
# run, the most tests in it, and the most bytes of the end of one output.
RED_TESTS_SUFFIX = ".red-tests"
RED_TESTS_NAME = "far-red-tests.log"
RED_TESTS = 64
RED_TEST_BYTES = 8192
# The last lines of the program that gives the facts of the far host.  The text of assay.loop.machine stands before them.
FACTS_CALL = "\nimport dataclasses, json\nprint(json.dumps(dataclasses.asdict(read_machine())))\n"
# The seconds that a check of the inputs of ended compiles waits for more of them (the inputs of many compiles).
CHECK_S = 0.05
# The file of the work directory of the gate that names the far host, the name of the socket there, and the first line
# of a near process whose far host can take a compile.
HOST_FILE = "farm-host.txt"
SOCKET_NAME = "farm.socket"
READY = "ready"
# The options of the connection.  A far host that does not answer for one minute ends it, and each compile runs here.  The
# connection is never a shared one, so its server gives it a control group of its own (own_memory_mb() of assay.loop.farm).
SSH_OPTIONS = (
    "BatchMode=yes",
    "ConnectTimeout=10",
    "ServerAliveInterval=15",
    "ServerAliveCountMax=4",
    "ControlPath=none",
)
# The host of a far process on this host, for a test, and the suffix of its tree.
OWN_HOST = "-"
OWN_SUFFIX = "-far"
# The system headers that the two processes of one host compare.  Both read the same files, so a small folder is enough
# to run the comparison, and the whole one has 21,000 files.
OWN_HEADERS = os.path.join(farm.HEADERS, "asm-generic")
# The suffix of the file of the near host that holds the token of the last session and the state of each sent file (the
# inputs between two sessions).
STATE_SUFFIX = ".state"
# The most different reasons of a second run that the farm keeps for its last line.
REASONS = 40
# The most seconds that a test waits for its files on the far host (Near.far_test()).  Some tests have a limit of 10 s
# and need 6 s of it.
PREPARE_S = 1.0
# The steps of the send of a file in their sequence, which the reason of a late test names (Near.late_step()).
SCAN_STEP = "the scan of its build went on"
READ_STEP, STRIP_STEP = "the read of a file went on", "the strip of its program went on"
TURN_STEP, PIPE_STEP = "a file waited for the files before it", "a file was on its way"
SEND_STEPS = (STRIP_STEP, READ_STEP, TURN_STEP, PIPE_STEP)
# The key of the end of a session in the turn of the files.  No file has it.
LAST_TURN = ("", (0, 0, 0, 0), False)
# The most files that send_ahead() reads and sends at one time.  A test that waits for its own file has at most these
# files before it.
AHEAD_FILES = 32
# The most seconds of send_ahead(), about the time of the plan of the tests, and the seconds between two looks at the
# compiles that wait.
AHEAD_S = 10.0
LOOK_S = 0.1
# The seconds between two looks of send_early() at the programs of the tests, the least age of a program that it sends,
# and the most programs that it reads and sends at one time.  The far host reads its messages in sequence, so a compile
# there waits for at most these programs.  Each one has about 1 MB, which takes some milliseconds.
EARLY_S = 2.0
EARLY_AGE_S = 1.0
EARLY_FILES = 4
# The most seconds that the far process can need for one answer other than a compile.  It answers in sequence, so the
# first answer also waits for the first inputs.  Without an answer in this time, each compile runs on the near host.
ANSWER_S = 60.0
# The most seconds that the gate waits for the end of the near process.  Then it ends that process.
END_S = 2 * ANSWER_S
# The texts of a compiler that failed for a reason of its host: a signal, a full disk and no memory.  Such an error is
# no error of the source, so a fixture that must not compile does not pass with it.
HOST_ERRORS = (
    b"Killed signal",
    b"No space left on device",
    b"Cannot allocate memory",
    b"out of memory",
    b"memory exhausted",
)
# The first program of the far host: it reads the text of assay.loop.farm, writes it to a file beside the tree, and runs
# that file with the rest of the standard input.  os.read() takes no byte past the text.  Each compile has a thread in
# the far process, and glibc gives each thread a memory pool of its own, so the variable MALLOC_ARENA_MAX keeps the
# process small.  The variable of the mark tells a later session which process to end.
START = """import os, sys
left, parts = {size}, []
while left:
    part = os.read(0, min(left, 65536))
    if not part:
        sys.exit("the text of the farm ended early")
    parts.append(part)
    left -= len(part)
path = {path!r}
os.makedirs(os.path.dirname(path), exist_ok=True)
with open(path + ".new", "wb") as handle:
    handle.write(b"".join(parts))
os.replace(path + ".new", path)
os.environ["MALLOC_ARENA_MAX"] = "2"
os.environ[{mark!r}] = {tree!r}
os.execv(sys.executable, [sys.executable, path, "far", {tree!r}, {lock!r}])
"""


class Compile(NamedTuple):
    """One compile of a session.  `name` is that of the desk (farm.job_name()), and `is_far` tells the host that ran it.

    A compile that the far host ran and that ran again here has two of these records.
    """

    name: str
    is_fixture: bool
    is_far: bool
    exit_code: int
    wall_s: float
    cpu_s: float
    peak_kb: int


async def receive(reader: asyncio.StreamReader) -> tuple[Head, bytes]:
    """Read one message of a stream of asyncio."""
    text, body = farm.lengths(await reader.readexactly(farm.HEAD.size))
    return json.loads(await reader.readexactly(text)), await reader.readexactly(body)


class Turn[Key]:
    """A lock with one key for each caller that waits.  The next turn goes to a wanted key, and else to the oldest one."""

    def __init__(self) -> None:
        """Hold a free lock."""
        self.is_held = False
        self.waiting: dict[Key, asyncio.Future[None]] = {}
        # The keys that go first.  A key can get into this set while its caller waits.
        self.wanted: set[Key] = set()

    @contextlib.asynccontextmanager
    async def held(self, key: Key) -> AsyncIterator[None]:
        """Hold the lock for the block."""
        if self.is_held:
            turn = self.waiting[key] = asyncio.get_running_loop().create_future()
            try:
                await turn
            except asyncio.CancelledError:
                # The caller can end just after it got its turn.
                if not turn.cancelled():
                    self.give()
                raise
            finally:
                self.waiting.pop(key, None)
        self.is_held = True
        try:
            yield
        finally:
            self.give()

    def give(self) -> None:
        """Give the turn to the next caller, or free the lock.  Complexity: linear in the callers that wait.

        The cancel of a caller ends its future at once, but its key stays until the caller runs again.  Such a caller
        gets no turn.
        """
        live = [key for key, turn in self.waiting.items() if not turn.done()]
        self.is_held = bool(live)
        if live:
            self.waiting.pop(next(filter(self.wanted.__contains__, live), live[0])).set_result(None)


class Rounds[Item, Answer]:
    """Questions that one run of a function answers together.  A run starts after each question that it answers."""

    def __init__(self, run: Callable[[list[Item]], Awaitable[Answer]], pause_s: float = 0.0) -> None:
        """Hold the function, and the seconds that a run waits for more questions."""
        self.run = run
        self.pause_s = pause_s
        # The count of the questions with no answer.
        self.open = 0
        self.items: list[Item] = []
        self.next: asyncio.Task[Answer] | None = None
        self.turn = asyncio.Lock()

    async def ask(self, item: Item) -> Answer:
        """Add a question to the next run, and wait for the answer of that run."""
        if self.next is None:
            self.next = asyncio.create_task(self.start())
        self.items.append(item)
        self.open += 1
        try:
            return await asyncio.shield(self.next)
        finally:
            self.open -= 1

    async def start(self) -> Answer:
        """Run the function after the run before it, with each question so far."""
        async with self.turn:
            await asyncio.sleep(self.pause_s)
            items, self.items, self.next = self.items, [], None
            return await self.run(items)


class Near:
    """The near process of the farm: the connection to the far host, the inputs and the places."""

    def __init__(
        self,
        host: str,
        tree: str,
        socket_path: str,
        read_mb: Callable[[], float],
        lock: str,
        known: Mapping[str, tuple[int, float]] | None = None,
    ) -> None:
        """Hold the far host or "" for none, the tree, the files between two sessions and a reader of the free memory.

        `lock` is the path of the lock file of the tree on the far host (the equal inputs of assay.loop.farm).  `known`
        has the cost of each compile of the last sessions (known_costs()).
        """
        from assay.core import proc

        self.host = host
        self.state = socket_path + STATE_SUFFIX
        near_mb = read_mb()
        near_spare_mb = near_mb * desk.SPARE_PART
        near = desk.Seats(proc.DEFAULT_JOBS, int(near_mb * desk.PEAK_PART), near_spare_mb, desk.paced(read_mb))
        self.far_free_mb = 0
        self.far_own_mb = 0
        self.desk = desk.Desk(near, desk.Costs(known))
        self.starved = heavy.Starved()
        near.other_tasks = desk.paced(self.other_work)
        near.shared_mb = desk.paced(shared_mb)
        # A test gives OWN_HOST in place of a host.  The far process then runs on this host, with a tree of its own.
        is_own = host == OWN_HOST
        self.shell = ["sh", "-c"] if is_own else ["ssh", *(word for each in SSH_OPTIONS for word in ("-o", each)), host]
        self.far_tree = f"{tree}{OWN_SUFFIX}" if is_own else tree
        self.far_lock = f"{lock}{OWN_SUFFIX}" if is_own else lock
        self.headers = OWN_HEADERS if is_own else farm.HEADERS
        self.inputs = farm.Inputs(tree)
        self.tree = tree
        self.is_open = False
        # The event is set when open() ended, with a far host that takes compiles or with the text of the problem.
        self.opened = asyncio.Event()
        self.problem = ""
        self.next_id = 0
        self.waiting: dict[int, asyncio.Future[tuple[Head, bytes]]] = {}
        self.builds: set[str] = set()
        self.scans = Rounds(self.scan)
        # The scan that the first tests of each build wait for (far_test()).
        self.scanning: dict[str, asyncio.Task[None]] = {}
        self.checks = Rounds(self.check, CHECK_S)
        # The paths of each compiler, and each compared path (is_equal()).
        self.compilers: dict[str, asyncio.Task[list[str]]] = {}
        # The compilers whose code this host puts into huge pages (the code pages of assay.loop.farm).
        self.held_code: dict[str, asyncio.Task[int]] = {}
        self.compared: dict[tuple[str, str, str], asyncio.Task[bool]] = {}
        # The state of each path outside the tree that a test read, by its kind and the path (same_reads()).
        self.outside: dict[tuple[str, str], str] = {}
        # The entry of each line of a far read set, because most tests of the tools read the same files.
        self.lines: dict[str, readset.Entry | None] = {}
        self.counts = {"there": 0, "here": 0, "again": 0, "tests_there": 0, "tests_here": 0, "tests_again": 0}
        self.reasons: dict[str, int] = {}
        # The count of the tests that failed on the far host, and the file with their output (keep_red_test()).
        self.red_tests = 0
        self.red_log = status_file(socket_path, RED_TESTS_SUFFIX)
        self.red_log.unlink(missing_ok=True)
        # The send of each state of a file that no scan finds (the tests of assay.loop.farm).
        self.sending: dict[tuple[str, tuple[int, int, int, int], bool], asyncio.Task[None]] = {}
        # The step of each such send at this moment (late_step()).
        self.steps: dict[tuple[str, tuple[int, int, int, int], bool], str] = {}
        self.send_turn: Turn[tuple[str, tuple[int, int, int, int], bool]] = Turn()
        # Each compile and each test that ended, in the sequence of the ends, and the read of the facts of the far host.
        self.ended: list[Compile] = []
        self.tests: list[tuple[str, bool]] = []
        self.facts: asyncio.Task[Head] | None = None
        self.early: asyncio.Task[None] | None = None
        self.writer: asyncio.StreamWriter | None = None
        self.reader: asyncio.StreamReader | None = None
        self.child: asyncio.subprocess.Process | None = None
        self.version = farm.version()

    async def open(self) -> None:
        """Open the farm with connect(), and set the event `opened` at the end.  After an error, each compile runs here."""
        try:
            if self.host:
                await self.connect()
        except (FarmError, OSError) as problem:
            self.shut(str(problem))
        finally:
            self.opened.set()

    def shut(self, reason: str) -> None:
        """End the use of the far host, and fail each open question.  The first reason goes into the last line.

        The function ends the connection too, so a write that waits for the far process ends with an error.
        """
        self.problem = self.problem or reason
        self.is_open = False
        self.desk.close_far()
        for answer in self.waiting.values():
            if not answer.done():
                answer.set_exception(FarmError(reason))
        self.waiting.clear()
        writer, self.writer = self.writer, None
        if writer is not None and self.child is not None:
            # A transport whose process ended first is closed, and it takes no abort.
            if not writer.transport.is_closing():
                writer.transport.abort()
            with contextlib.suppress(ProcessLookupError):
                self.child.kill()

    async def connect(self) -> None:
        """Start the far process, compare the system headers and the processors, and send the sources.

        measure() bounds the time of each step, because the far process answers its questions in sequence.

        Raises:
            FarmError: If the far host does not answer, if a process there holds the lock of the tree, or if its system
                headers or its processor are different
        """
        code = Path(farm.__file__).read_bytes()
        path = f"{self.far_tree}{farm.FAR_SUFFIX}"
        start = START.format(size=len(code), tree=self.far_tree, lock=self.far_lock, mark=farm.FAR_ENV, path=path)
        words = [*self.shell, f"python3 -c {shlex.quote(start)}"]
        pipe = subprocess.PIPE
        child = await asyncio.create_subprocess_exec(*words, stdin=pipe, stdout=pipe, limit=1 << 26)
        assert child.stdin is not None and child.stdout is not None
        self.child, self.writer, self.reader = child, child.stdin, child.stdout
        self.writer.write(code)
        self.is_open = True
        self.answers = asyncio.create_task(self.read_answers())
        near = await asyncio.to_thread(farm.tree_digest, self.headers)
        far, _ = await self.ask({"kind": "digest", "paths": [self.headers]})
        if far.get("digests") != [near]:
            raise FarmError(f"{self.host} has different files below {self.headers}, so its objects can be different")
        held, _ = await self.ask({"kind": "take-token"})
        if held.get("processor") != farm.processor():
            raise FarmError(f"{self.host} has a different processor, so its objects can be different")
        self.far_free_mb = int(held["free_mb"])
        self.desk.open_far(int(held["cpus"]), self.far_free_mb, lambda: self.far_free_mb)
        self.facts = asyncio.create_task(self.far_facts())
        await asyncio.to_thread(self.inputs.load, self.state, str(held.get("token", "")))
        self.inputs.forget(str(name) for name in held["changed"])
        # The tree can still change after these scans, so the first compile of each build waits for one of its own.
        await asyncio.gather(*(self.scans.ask(build) for build in sorted({"", *self.inputs.listed})))
        self.early = asyncio.create_task(self.send_early())

    async def close(self) -> None:
        """Keep the state of the inputs on the two hosts for the next session.

        An error of the connection keeps no state, and the next session then sends each input again.  A scan holds the
        states of files that did not go out yet, so the function waits for its end (the equal inputs).  It also takes
        the turn of the single files.  Else a file that goes out after the question would get into the states, although
        the far host has no such file when the connection ends first.
        """
        if self.early is not None:
            self.early.cancel()
        token = os.urandom(16).hex()
        with contextlib.suppress(FarmError, OSError, TimeoutError):
            async with asyncio.timeout(ANSWER_S), self.scans.turn, self.send_turn.held(LAST_TURN):
                builds = sorted(self.inputs.listed - {""})
                await self.ask({"kind": "keep-token", "token": token, "builds": builds})
                if self.inputs.is_sent():
                    self.inputs.save(self.state, token)

    def other_work(self) -> float:
        """Return the tasks of the near host that can run and are no compiles of the desk (the other work of the desk).

        While a step of tests waits for slots, and the far host takes compiles, the count has no bound.  An ask that
        just began is no wait (heavy.Starved).
        """
        if self.desk.far.count and self.starved.is_any(heavy.asking_tests(heavy.host_pool())):
            return math.inf
        # A compile that waits for the disk or for memory is no runnable task, so the difference can be below zero.
        return max(0.0, (heavy.runnable_tasks() or 0.0) - self.desk.near.running)

    def counts_now(self) -> tuple[int, ...]:
        """Return the counts of the farm at this moment, with the names assay.loop.balance.COUNTS."""
        waiting = sum(map(len, self.desk.queues.values()))
        far = self.desk.far
        places = (self.desk.near.running, far.running)
        memory = (far.budget_mb, sum(far.held_mb), self.far_free_mb, self.far_own_mb)
        return (*places, waiting, self.scans.open, len(self.waiting), self.checks.open, *memory)

    async def ask(self, head: Head) -> tuple[Head, bytes]:
        """Send one question to the far process, and wait for its answer.

        A caller of a test that stops to wait ends the test there.

        Raises:
            FarmError: If the connection ends before the answer
        """
        if not self.is_open or self.writer is None:
            raise FarmError("the connection to the far host is closed")
        self.next_id += 1
        number = self.next_id
        answer: asyncio.Future[tuple[Head, bytes]] = asyncio.get_running_loop().create_future()
        self.waiting[number] = answer
        self.writer.write(farm.encoded({**head, "id": number}))
        try:
            return await answer
        except asyncio.CancelledError:
            self.waiting.pop(number, None)
            if head["kind"] == farm.TEST and self.writer is not None:
                self.writer.write(farm.encoded({"kind": "stop", "number": number}))
            raise

    async def read_answers(self) -> None:
        """Give each answer of the far process to its question.  At the end of the connection, fail each open question.

        A far process that serves nobody gives its reason in place of an answer (farm.CLOSED).
        """
        assert self.reader is not None
        try:
            while True:
                head, body = await receive(self.reader)
                if farm.CLOSED in head:
                    self.shut(f"{self.host}: {head[farm.CLOSED]}")
                    return
                answer = self.waiting.pop(int(head["id"]), None)
                if answer is not None and not answer.done():
                    answer.set_result((head, body))
        except asyncio.IncompleteReadError:
            self.shut("the connection to the far host ended")
        except (OSError, ValueError, KeyError, TypeError) as problem:
            self.shut(f"the far process gives no message of the farm: {type(problem).__name__}: {problem}")

    async def scan(self, asked: list[str]) -> None:
        """Scan the sources and the asked build directories, "" for none, and send each changed file."""
        builds = sorted({build for build in asked if build})
        try:
            changed, gone = await asyncio.to_thread(self.inputs.changes, builds)
            gone += await self.leftovers([name for name in ("", *builds) if name not in self.inputs.listed])
            if gone and self.writer is not None:
                names = [os.path.relpath(path, self.tree) for path in gone]
                self.writer.write(farm.encoded({"kind": "gone", "names": names}))
            states = {path: self.inputs.sent.get(path) for path in changed}
            messages = farm.packed(changed, self.tree)
            # A thread reads the files, so the event loop answers the compiles and the tests while a whole build goes over.
            while (message := await asyncio.to_thread(next, messages, None)) is not None:
                entries, body = message
                if self.writer is None:
                    raise FarmError("the connection to the far host is closed")
                # A test can send a later state of a file while the thread reads the earlier one (send_file()).  This
                # message then puts the earlier bytes back there, so the file must go over again.
                names = [str(entry[0]) for entry in entries]
                full = {name: os.path.join(self.tree, name) for name in names}
                self.inputs.forget(name for name in names if self.inputs.sent.get(full[name]) != states[full[name]])
                self.writer.write(farm.encoded({"kind": "files", "entries": entries}, body))
                await self.writer.drain()
            if changed or gone:
                self.next_id += 1
                kept = [path for path in changed if path in self.inputs.sent]
                self.inputs.sent_at.update(dict.fromkeys(kept, self.next_id))
        except (FarmError, OSError) as problem:
            self.shut(f"the inputs do not go to the far host: {problem}")

    async def check(self, asked: list[list[str]]) -> dict[str, int]:
        """Read the state of each input of some ended compiles one time (Inputs.newest())."""
        return await asyncio.to_thread(self.inputs.newest, {path for named in asked for path in named})

    async def leftovers(self, scopes: list[str]) -> list[str]:
        """Return each input file of the far tree that this tree does not have, for scopes that nobody listed yet.

        Such a file is a rest of an earlier use of the far tree, and an include of it would work only there.
        """
        if not scopes:
            return []
        head, _ = await self.ask({"kind": "list", "builds": [name for name in scopes if name]})
        self.inputs.listed.update(scopes)
        paths = [os.path.join(self.tree, str(name)) for name in head["names"]]
        return [path for path in paths if path not in self.inputs.sent]

    def build_of(self, directory: str) -> str:
        """Return the name of the build directory of the tree that holds a directory, or "" for none."""
        name = os.path.relpath(directory, self.tree).split(os.sep, 1)[0]
        return name if name.startswith(farm.BUILD_MARK) else ""

    async def is_equal(self, path: str, states: tuple[str, str] = ("", "")) -> bool:
        """Tell if a file or a folder outside the tree is the same on the two hosts.

        The function compares a path one time for each pair of its states on the two hosts.  A compile gives no states,
        so its path is compared one time in a session.  An install changes such a path, and no install runs beside a
        round.  A test gives the states of its lists, because it can read each file of the host.
        """

        async def compare() -> bool:
            """Compare the digests of the path, and let the inputs of a compile stand below an equal folder."""
            if key in self.inputs.equal:
                return True
            near = await asyncio.to_thread(farm.path_digest, path)
            far, _ = await self.ask({"kind": "digest", "paths": [path]})
            if not near or far.get("digests") != [near]:
                return False
            if os.path.isdir(path):
                self.inputs.equal_folders += (os.path.realpath(path) + os.sep,)
            elif all(states):
                self.inputs.equal[key] = None
            return True

        key = (path, *states)
        if key not in self.compared:
            self.compared[key] = asyncio.create_task(compare())
        return await asyncio.shield(self.compared[key])

    async def is_known(self, command: list[str], directory: str, preloaded: str) -> bool:
        """Tell if the files outside the tree that a compile reads are the same on the two hosts.

        They are the compiler, each include folder outside the tree, and the library that the environment preloads.
        """
        driver = command[0]
        if driver not in self.compilers:
            self.compilers[driver] = asyncio.create_task(asyncio.to_thread(farm.compiler_paths, driver))
        folders = [path for path in farm.include_folders(command, directory) if self.is_outside(path)]
        libraries = [preloaded] if preloaded else []
        paths = [*await asyncio.shield(self.compilers[driver]), *folders, *libraries]
        return all(await asyncio.gather(*(self.is_equal(path) for path in dict.fromkeys(paths))))

    def is_outside(self, path: str) -> bool:
        """Tell if a folder stands outside the tree and outside HEADERS, also through a link in the tree."""
        full = os.path.realpath(path)
        return not full.startswith(self.tree + os.sep) and not farm.is_header(full)

    def refuse(self, reason: str) -> None:
        """Count the reason of a far compile that runs again here.  REASONS bounds the reasons that the farm keeps."""
        if reason in self.reasons or len(self.reasons) < REASONS:
            self.reasons[reason] = self.reasons.get(reason, 0) + 1

    async def far_run(self, job: Head) -> tuple[Head, bytes] | None:
        """Run a compile on the far host and give its answer, or None for a compile that must run here.

        The compile goes out after each input that it can read.  The first compile of a build, a compile with no
        dependency file, and a compile after a change of the plugin wait for a scan first (the equal inputs).
        """
        directory, command = str(job["directory"]), [str(word) for word in job["command"]]
        build = self.build_of(directory)
        if not build:
            self.refuse("the directory of the compile is not in a build")
            return None
        if not await self.is_known(command, directory, dict(job["environment"]).get(meter.PRELOAD_ENV, "")):
            self.refuse(f"the hosts have different files of {os.path.basename(command[0])} or of an include folder")
            return None
        if build not in self.builds or not farm.word_after(command, "-MF") or self.inputs.is_behind(build):
            await self.scans.ask(build)
            self.builds.add(build)
        head, body = await self.ask({**job, "kind": "compile"})
        if "problem" in head:
            self.refuse(f"the far process gives {head['problem']}")
            return None
        cost = head["cost"]
        self.far_free_mb = int(head["free_mb"])
        self.note(job, True, int(head["exit"]), cost["wall_s"], cost["user_s"] + cost["system_s"], cost["peak_rss_kb"])
        return head, body

    def note(self, job: Head, is_far: bool, exit_code: int, wall_s: float, cpu_s: float, peak_kb: int) -> None:
        """Hold the record of a compile that ended, and its cost for the next compile of its unit.

        A compile with an error can end early, as each compile of a round that a signal stops does.  So its cost counts
        only when the compile must fail.
        """
        name, is_fixture = farm.job_name(job), bool(job["expects_error"])
        self.ended.append(Compile(name, is_fixture, is_far, exit_code, wall_s, cpu_s, peak_kb))
        if exit_code == 0 or is_fixture:
            self.desk.costs.note(name, peak_kb, cpu_s)

    async def far_facts(self) -> Head:
        """Return the facts of the far host (assay.loop.machine), or no fact when it gives none in ANSWER_S.

        The program goes to an interpreter through a connection of its own, because the far process answers its
        questions in sequence.  No verdict reads the facts, so an error gives no line.
        """
        pipe = subprocess.PIPE
        try:
            code = await asyncio.to_thread(Path(machine.__file__).read_text, encoding="utf-8")
            child = await asyncio.create_subprocess_exec(*self.shell, "python3 -", stdin=pipe, stdout=pipe)
        except OSError:
            return {}
        try:
            async with asyncio.timeout(ANSWER_S):
                given, _ = await child.communicate((code + FACTS_CALL).encode())
            return dict(json.loads(given))
        except OSError, TimeoutError, ValueError:
            return {}
        finally:
            if child.returncode is None:
                with contextlib.suppress(ProcessLookupError):
                    child.kill()
                await child.wait()

    async def record(self) -> Head:
        """Return the compiles and the tests of the session and the facts of the far host, for the file of ended_jobs()."""
        facts = await self.facts if self.facts is not None else {}
        return {"far": facts, "compiles": [tuple(item) for item in self.ended], "tests": self.tests}

    def rescan(self, job: Head) -> None:
        """Let the next compile of the build of a compile wait for a scan, which sends a file that the far host lacks."""
        self.builds.discard(self.build_of(str(job["directory"])))

    async def is_current(self, job: Head, head: Head, listed: bytes) -> bool:
        """Tell if the far host had each input of a compile in its state here.  `listed` is its dependency file."""
        named = farm.dependencies(listed.decode("utf-8", "surrogateescape"), str(job["directory"]))
        if not named:
            self.rescan(job)
            self.refuse("a compile gives no list of its inputs")
            return False
        named += farm.plugin_files([str(word) for word in job["command"]])
        newest = await self.checks.ask(named)
        stale = next((path for path in named if newest.get(path, 0) > int(head["id"])), "")
        if stale:
            self.rescan(job)
            top = os.path.relpath(stale, self.tree).split(os.sep, 1)[0]
            suffix = os.path.basename(stale).partition(".")[2]
            self.refuse(f"the far host had no current {top}/*.{suffix}")
        return not stale

    async def far_reply(self, job: Head, head: Head, body: bytes) -> bytes | None:
        """Write the output files of a far compile, and give its reply, or None for a compile that must run here.

        The function writes only the files that the command names, and the reports in its report folder.
        """
        directory, depfile = str(job["directory"]), farm.word_after(job["command"], "-MF")
        data, at = files_of(head, body)
        if head["exit"] != 0 and (not job["expects_error"] or any(text in body[at:] for text in HOST_ERRORS)):
            # A file that only the far host lacks gives such an error too.
            self.rescan(job)
            self.refuse(f"the compile exits {head['exit']}")
            return None
        strange = next((path for path in data if not farm.is_output(job, path)), "")
        if strange:
            self.refuse(f"the far process gives a file that the command does not name: {strange}")
            return None
        if depfile and not await self.is_current(job, head, data.get(depfile, b"")):
            return None
        for path, content in data.items():
            await asyncio.to_thread(Path(directory, path).write_bytes, content)
        reply = {"place": "there", "exit": head["exit"], "cost": head["cost"], "out": head["out"]}
        return farm.encoded(reply, body[at:])

    async def send_file(self, path: str, is_lean: bool, is_wanted: bool = False) -> None:
        """Send a file that a test reads, when the far host does not have its state.  Each state goes over one time.

        With `is_lean`, the file is the program of the test, and it goes over with no debug information.  With
        `is_wanted`, a test waits for the file now, so it goes before each file that goes ahead of its test.  On
        2026-12-28, all of the 162 tests of a round that ran out of time waited for the files before their own one.

        The next file goes into the pipe only when the last one left the buffer (`send_turn`).  The buffer copies all
        of its bytes when it grows.  On 2026-12-26, with some hundred programs in it, those copies stopped the event
        loop for 37 s, and tests with a limit of 10 s ran out of time while they waited for their host.

        Raises:
            FarmError: If the path is no regular file, such as a link whose target can change, if the file is too large
                for a message, if it changed while the function read it, or if the connection ended
            OSError: If the file does not read
        """
        found = os.lstat(path)
        state = farm.signature(found)
        if not stat.S_ISREG(found.st_mode):
            raise FarmError(f"{path} is no regular file")
        if state[0] > farm.MOST_BODY_BYTES:
            raise FarmError(f"{path} is too large for a message")

        async def deliver() -> None:
            """Read the file, send it, and hold its state with the number of the message."""
            self.steps[key] = STRIP_STEP if is_lean else READ_STEP
            data = await asyncio.to_thread(farm.lean_bytes if is_lean else farm.read_file, path)
            self.steps[key] = TURN_STEP
            async with self.send_turn.held(key):
                self.steps[key] = PIPE_STEP
                if self.writer is None:
                    raise FarmError(f"the connection to the far host ended before {path} went over")
                found = os.lstat(path)
                if farm.signature(found) != state:
                    raise FarmError(f"{path} changed before it went over")
                entry = [os.path.relpath(path, self.tree), found.st_mode & 0o777, len(data), None]
                head: Head = {"kind": "files", "entries": [entry]}
                if is_lean or not self.inputs.is_scanned(path):
                    # An input of a compile gets the time of its write, so a build of the far host reads it again.
                    head["length"] = state[0]
                self.writer.write(farm.encoded(head, data))
                self.next_id += 1
                self.inputs.hold(path, state, self.next_id, is_lean)
                await self.writer.drain()

        if self.inputs.has(path, state, is_lean):
            return
        key = (path, state, is_lean)
        if key not in self.sending:
            self.sending[key] = asyncio.create_task(deliver())
            # The states of the inputs tell what the far host has after the send, and a forgotten file goes over again.
            self.sending[key].add_done_callback(lambda task: self.end_send(key, task))
        if is_wanted:
            self.send_turn.wanted.add(key)
        await asyncio.shield(self.sending[key])

    def end_send(self, key: tuple[str, tuple[int, int, int, int], bool], task: asyncio.Task[None]) -> None:
        """Forget the send of a file that ended, and read its error.

        Each test that waits for the file gets the error too.  A test that ended before the send leaves no reader, for
        example for a file that a test makes and removes.  Then asyncio would write a traceback for an error that
        changes nothing.
        """
        if not task.cancelled():
            task.exception()
        self.sending.pop(key, None)
        self.steps.pop(key, None)
        self.send_turn.wanted.discard(key)

    async def scanned(self, build: str) -> None:
        """Wait for a scan of a build that starts now, and count the build as scanned."""
        await self.scans.ask(build)
        self.builds.add(build)

    async def send_ahead(self, build: str) -> None:
        """Send the inputs of a build that just ended, and each changed file that a test there read before.

        The tests of the build wait for this scan (scan_for_test()).  A file that does not go over in AHEAD_S, or that
        is gone, stays for the test that needs it.

        While a compile waits for the far host, the function sends no file of a test.  No test goes there at that time
        (Desk.takes_test()).  And the far process writes each file before it reads the next message, so each compile
        would wait for the files before it.  On 2026-12-27, the programs of four builds stopped the compiles of the far
        host for 50 s.

        Complexity: one stat of each input of the build and of each file of `extra` below it.
        """
        self.scanning[build] = asyncio.create_task(self.scanned(build))
        turn = asyncio.Semaphore(AHEAD_FILES)

        async def send(path: str, is_lean: bool) -> None:
            """Send one file when fewer than AHEAD_FILES are on their way and no compile waits."""
            async with turn:
                while self.desk.is_far_asked():
                    await asyncio.sleep(LOOK_S)
                with contextlib.suppress(FarmError, OSError):
                    await self.send_file(path, is_lean)

        top = os.path.join(self.tree, build) + os.sep
        held = [(path, is_lean) for path, is_lean in self.inputs.extra.items() if path.startswith(top)]
        with contextlib.suppress(TimeoutError):
            async with asyncio.timeout(AHEAD_S):
                await asyncio.gather(*(send(path, is_lean) for path, is_lean in held))

    async def send_early(self) -> None:
        """Send each program of a test soon after its link, until the connection ends (the tests of assay.loop.farm).

        The links of a build end one after the other, so the programs go over in small parts beside the compiles.  The
        function knows only the programs that the far host got before.  A program that does not go over stays for the
        next look, for the end of its build or for its test.

        Complexity: at each look, one stat of each known program.
        """
        turn = asyncio.Semaphore(EARLY_FILES)

        async def send(path: str) -> None:
            """Send one program when fewer than EARLY_FILES are on their way."""
            async with turn:
                with contextlib.suppress(FarmError, OSError):
                    await self.send_file(path, True)

        while self.is_open:
            paths = await asyncio.to_thread(self.inputs.changed_programs, EARLY_AGE_S)
            await asyncio.gather(*(send(path) for path in paths))
            await asyncio.sleep(EARLY_S)

    async def scan_for_test(self, build: str) -> None:
        """Wait for the last scan of a build, or for a new one when no scan of it counts."""
        scan = self.scanning.get(build)
        if build not in self.builds and (scan is None or scan.done()):
            scan = self.scanning[build] = asyncio.create_task(self.scanned(build))
        if scan is not None:
            await asyncio.shield(scan)

    def late_step(self, build: str, paths: set[str]) -> str:
        """Return the step that a test with some files waited for when its time was over (far_test()).

        With some files on their way, it is the step of the file that is the furthest behind.
        """
        scan = self.scanning.get(build)
        if build not in self.builds or (scan is not None and not scan.done()):
            return SCAN_STEP
        late = [step for (path, *_), step in self.steps.items() if path in paths]
        return min(late, key=SEND_STEPS.index, default=PIPE_STEP)

    async def far_test(self, job: Head) -> tuple[Head, bytes] | None:
        """Run a test on the far host and give its answer, or None for a test that must run here.

        The first test of a build waits for a scan, which sends the sources, such as the launcher of the test.  ctest
        counts each wait as time of the test.  So a test whose files are not there after PREPARE_S runs here, and the
        scan and the files still go over for the next test.
        """
        build = self.build_of(str(job["build_dir"]))
        if not build:
            self.refuse("the build directory of the test is not in the tree")
            return None
        try:
            async with asyncio.timeout(PREPARE_S):
                await self.scan_for_test(build)
                if job["program"]:
                    await self.send_file(str(job["program"]), True, is_wanted=True)
                await asyncio.gather(*(self.send_file(str(path), False, is_wanted=True) for path in job["needs"]))
        except TimeoutError:
            step = self.late_step(build, {str(job["program"]), *map(str, job["needs"])})
            self.refuse(f"the files of a test were not there after {PREPARE_S:.0f} s: {step}")
            return None
        head, body = await self.ask(job)
        if "problem" in head:
            self.refuse(f"the far process gives {head['problem']}")
            return None
        self.far_free_mb = int(head["free_mb"])
        return head, body

    async def same_reads(self, read_set: readset.ReadSet, number: int) -> tuple[list[readset.Entry], str]:
        """Return the entries of a far read set with the states of the files here, and the first different path or "".

        A path is the same when it has the same target as a link, the same names as a folder, no file on the two hosts,
        or a file with the same content.  A file of the tree has the same content when the far host got its state
        before the message `number`, which started the test.  Each other file is compared by its digest (is_equal()).
        For a path that the test only asked for, the type and the length count (the kind probe).

        The tests of the tools read some thousand files outside the tree, and most of them read the same ones.  So the
        near process takes the state of such a path one time in a session (`outside`), and it makes no task for a file
        that is known to be equal.  A file that changes after that has an old state in the read set, so the next run of
        the test here is traced again.  On 2026-12-27, with a new state and a task for each file, a test waited 20 s for
        this compare.

        A file that the test made there is the same when this host has no such file, because the test did not run here
        yet.  A file that the test removed there is different, because its content is gone.  A path of the tree with no
        state is different too: the tree is then in a runtime root.
        """

        def compare() -> tuple[list[readset.Entry], dict[str, tuple[str, str]], str]:
            """Take the state of each path here, and return the entries, the files to compare and a different path.

            Each file to compare has its state here and its state there.
            """
            entries, files, different = [], {}, ""
            for entry in read_set.entries:
                is_inside = entry.path.startswith(self.tree + os.sep)
                if is_inside and farm.is_host_file(entry.path):
                    state = readset.state_of(entry.kind, entry.path)
                    if entry.kind != readset.PROBE:
                        entries.append(readset.Entry(entry.kind, entry.role, state, state, entry.path))
                    continue
                if entry.role != readset.KEY:
                    entries.append(entry)
                    # The kernel and the processes of each host write the files of the runtime roots.
                    is_runtime = not is_inside and readset.is_runtime(entry.path, readset.RUNTIME_ROOTS)
                    is_measured = entry.end != readset.NOT_MEASURED and not is_runtime
                    is_blind = is_inside and entry.end == readset.NOT_MEASURED
                    if is_blind or (is_measured and readset.state_of(entry.kind, entry.path) != entry.first):
                        different = different or entry.path
                    continue
                state = "" if is_inside else self.outside.get((entry.kind, entry.path), "")
                if not state:
                    state = readset.state_of(entry.kind, entry.path)
                    if not is_inside:
                        self.outside[entry.kind, entry.path] = state
                # The next run here asks for no probe but that of a folder that the test opened.
                if entry.kind != readset.PROBE or state == readset.DIRECTORY_SIGNATURE:
                    entries.append(readset.Entry(entry.kind, entry.role, state, state, entry.path))
                is_read = entry.kind in (readset.READ, readset.EXEC)
                is_file = is_read and all(part.startswith(readset.FILE_SIGNATURE) for part in (state, entry.end))
                is_program = [text.endswith(readset.EXECUTABLE_SIGNATURE) for text in (state, entry.end)]
                if is_file and is_program[0] == is_program[1]:
                    if is_inside or (entry.path, state, entry.end) not in self.inputs.equal:
                        files[entry.path] = (state, entry.end)
                elif state != entry.end or state == readset.UNKNOWN:
                    different = different or entry.path
            return entries, files, different

        entries, files, different = await asyncio.to_thread(compare)
        if different:
            return entries, different
        inside = [path for path in files if path.startswith(self.tree + os.sep)]
        newest = await self.checks.ask(inside)
        outside = [path for path in files if not path.startswith(self.tree + os.sep)]
        is_same = await asyncio.gather(*(self.is_equal(path, files[path]) for path in outside))
        stale = [path for path in inside if newest.get(path, 0) > number]
        stale += [path for path, same in zip(outside, is_same, strict=True) if not same]
        return entries, stale[0] if stale else ""

    async def test_reply(self, job: Head, head: Head, body: bytes) -> bytes | None:
        """Write the record of a far test and its read set, and give its reply, or None for a test that must run here.

        Only a pass whose read set is the same on the two hosts counts (the tests of assay.loop.farm).  The test that
        failed there runs again here, and its output there stays in the logs (keep_red_test()).
        """
        data, at = files_of(head, body)
        record, reads = (str(path) for path in job["outputs"])
        entries: list[readset.Entry] = []
        problem = f"exits {head['exit']}" if head["exit"] != 0 else ""
        read_set = readset.parse(data.get(reads, b"").decode("utf-8", "surrogateescape"), self.lines)
        if not problem and (record not in data or read_set is None or read_set.status != 0 or not read_set.is_settled):
            problem = "gives no whole list of the files that it read"
        if not problem and read_set is not None:
            opened = readset.opened_files(read_set.entries)
            has_lean = any(self.inputs.extra.get(path) for path in opened)
            entries, different = await self.same_reads(read_set, int(head["id"]))
            if head["changed"]:
                self.inputs.forget([str(head["changed"])])
                problem = f"read a file that changed on the far host: {head['changed']}"
            elif has_lean or str(job["program"]) in opened:
                problem = "opened a program that has no debug information there"
            elif different:
                problem = f"read a file that is different on the hosts: {different}"
        if problem:
            name = os.path.basename(record).removesuffix(cost_record.TEST_SUFFIX)
            self.refuse(f"the test {name} {problem}")
            if head["exit"] != 0:
                await asyncio.to_thread(self.keep_red_test, name, problem, body[at:])
            self.keep_here(job)
            return None
        await asyncio.to_thread(cost_record.write_text, record, data[record].decode("utf-8", "surrogateescape"))
        if job["reads_version"]:
            command = [str(word) for word in job["reads_command"]]
            known = readset.ReadSet(str(job["reads_version"]), 0, True, command, entries)
            await asyncio.to_thread(readset.write, reads, known)
        return farm.encoded({"place": "there", "exit": 0, "cost": {}, "out": head["out"]}, body[at:])

    def keep_red_test(self, name: str, problem: str, output: bytes) -> None:
        """Add the end of the output of a test that failed on the far host to the file of the red tests.

        An error of the write changes no answer, because the test runs again here.
        """
        self.red_tests += 1
        if self.red_tests > RED_TESTS:
            return
        text = output[-RED_TEST_BYTES:].decode("utf-8", "backslashreplace").rstrip()
        with contextlib.suppress(OSError), open(self.red_log, "a", encoding="utf-8") as log:
            log.write(f"== {name} {problem} on {self.host}\n{text}\n\n")

    def keep_here(self, job: Head) -> None:
        """Keep a test on this host until its state changes (the tests of assay.loop.farm)."""
        self.inputs.kept[farm.job_name(job)] = job["state"]

    async def far_reply_of(self, job: Head) -> bytes | None:
        """Run a test on the far host and give its reply, or None for a test that must run here."""
        try:
            answer = await self.far_test(job)
            return None if answer is None else await self.test_reply(job, *answer)
        except (FarmError, OSError) as problem:
            self.refuse(f"no reply of a test: {problem}")
            return None

    async def serve_test(
        self, job: Head, can_go: bool, reader: asyncio.StreamReader, writer: asyncio.StreamWriter
    ) -> None:
        """Run one test on the far host, or tell it to run here and count it until its launcher ends.

        The launcher sends nothing more, so the end of its stream tells that it ended.  ctest ends it at the limit of
        the test, and the test there then ends too.
        """
        name = farm.job_name(job)
        is_kept = self.inputs.kept.get(name) == job["state"]
        ended = asyncio.create_task(reader.read())
        if can_go and not is_kept and self.desk.takes_test(name):
            writer.write(farm.encoded({"place": farm.FAR}))
            running = asyncio.create_task(self.far_reply_of(job))
            with self.desk.tested(name, True):
                await asyncio.wait((running, ended), return_when=asyncio.FIRST_COMPLETED)
            if not running.done():
                running.cancel()
                self.refuse("the launcher of a test ended before the test there")
                self.keep_here(job)
                return
            reply = running.result()
            if reply is not None:
                self.counts["tests_there"] += 1
                self.tests.append((name, True))
                writer.write(reply)
                await writer.drain()
                return
            self.counts["tests_again"] += 1
        self.counts["tests_here"] += 1
        self.tests.append((name, False))
        with self.desk.tested(name, False):
            writer.write(farm.encoded({"place": "here", "nice": 0}))
            await writer.drain()
            await ended

    async def wait_here(self, job: Head, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        """Tell a compile to run on this host, wait for its end, and hold its cost.

        The compile gives its cost in one message.  A compile that ends with no message closes its end of the socket.
        """
        self.counts["here"] += 1
        writer.write(farm.encoded({"place": "here", "nice": job["nice"]}))
        await writer.drain()
        start = time.monotonic()
        with contextlib.suppress(asyncio.IncompleteReadError):
            ended, _ = await receive(reader)
            wall_s = time.monotonic() - start
            self.note(job, False, int(ended["exit"]), wall_s, float(ended["cpu_s"]), int(ended["peak_rss_kb"]))

    async def serve(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        """Give one compile or one test its place: run it on the far host, or hold a place here until the compile ends.

        A compile with a different text of assay.loop.farm gets its place here (the places of that module).
        """

        def lend() -> None:
            """Tell the compile to lend its slot while it waits for a place."""
            writer.write(farm.encoded({"place": farm.WAIT}))

        try:
            asked, _ = await receive(reader)
            can_go = asked.get("version") == self.version
            job: Head = {"command": [], "directory": self.tree, "outputs": [], "expects_error": False, **asked}
            if job.get("kind") == farm.TEST:
                # ctest counts each wait as time of the test, so no test waits for the start of the far host.
                await self.serve_test(job, can_go and self.opened.is_set(), reader, writer)
                return
            await self.opened.wait()
            if job.get("kind") == farm.BUILT:
                build = self.build_of(str(job["directory"]))
                if can_go and self.is_open and build:
                    await self.send_ahead(build)
                return
            answer = None
            name = farm.job_name(job)
            job["nice"] = self.desk.costs.nice_of(name)
            build = desk.FIXTURES if job["expects_error"] else self.build_of(str(job["directory"]))
            driver = str(job["command"][0])
            if driver not in self.held_code:
                self.held_code[driver] = asyncio.create_task(asyncio.to_thread(farm.hold_compiler, driver))
            async with self.desk.seated(name, build, can_go, lend) as is_far:
                if is_far:
                    writer.write(farm.encoded({"place": farm.FAR}))
                    with contextlib.suppress(FarmError, OSError):
                        answer = await self.far_run(job)
                else:
                    await self.wait_here(job, reader, writer)
            if not is_far:
                return
            reply = None
            if answer is not None:
                with contextlib.suppress(FarmError, OSError):
                    reply = await self.far_reply(job, *answer)
            if reply is not None:
                self.counts["there"] += 1
                writer.write(reply)
                await writer.drain()
                return
            self.counts["again"] += 1
            async with self.desk.seated(name, build, False, lend):
                await self.wait_here(job, reader, writer)
        except asyncio.IncompleteReadError, OSError, ValueError, KeyError, TypeError:
            # The compile then ends its wait, and it takes one of the few places with no near process.
            pass
        finally:
            writer.close()


def files_of(head: Head, body: bytes) -> tuple[dict[str, bytes], int]:
    """Return the bytes of each file of a far reply by its path, and the place in the body where the texts start."""
    data: dict[str, bytes] = {}
    at = 0
    for path, size in head["files"]:
        data[path] = body[at : at + size]
        at += size
    return data, at


def status_file(socket_path: str, suffix: str) -> Path:
    """Return the path of a status file of the farm of a socket.

    The event loop of the near process writes these files.  A write to a disk can wait for the log of its file system.
    On 2026-12-26 such a wait took 14 s, and in that time no compile of the two hosts got a place.
    """
    name = hashlib.sha256(socket_path.encode()).hexdigest()[:16]
    return STATUS_FOLDER / f"crucible-farm-{name}{suffix}"


def ended_jobs(socket_path: str) -> tuple[Head, list[Compile], list[tuple[str, bool]]]:
    """Return the facts of the far host and the compiles and the tests of the session that ended.

    A test is the path of its record and True for a run on the far host.  With no file of them, the result is empty.
    """
    try:
        with open(status_file(socket_path, COMPILES_SUFFIX), "rb") as handle:
            held = marshal.load(handle)
        return dict(held["far"]), [Compile(*row) for row in held["compiles"]], held["tests"]
    except OSError, EOFError, ValueError, TypeError, KeyError:
        return {}, [], []


def scope_words() -> list[str]:
    """Return the words of SCOPE_WORDS, or no word on a host where they start no program."""
    try:
        tried = subprocess.run([*SCOPE_WORDS, "true"], capture_output=True, timeout=5.0, check=False)
    except OSError, subprocess.TimeoutExpired:
        return []
    return list(SCOPE_WORDS) if tried.returncode == 0 else []


async def write_load(near: Near, path: Path) -> None:
    """Write the count and the peaks of the compiles on the near host to a file each LOAD_S, until the task is cancelled.

    The peaks are the sum in MB of the compiles that run (the load).  The lock of the file tells that this process
    lives.  The other work of the host can end with no start and no end of a compile, so the desk gives out its places
    here too.  An error of one write or of one read of the host does not end the task.
    """
    descriptor = os.open(path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o600)
    try:
        fcntl.flock(descriptor, fcntl.LOCK_EX | fcntl.LOCK_NB)
        while True:
            seats = near.desk.near
            with contextlib.suppress(OSError):
                os.pwrite(descriptor, f"{seats.running:6d} {sum(seats.held_mb):9d}\n".encode(), 0)
                near.desk.settle()
            await asyncio.sleep(LOAD_S)
    finally:
        os.close(descriptor)
        os.unlink(path)


async def measure(near: Near, table: balance.Balance) -> None:
    """Add a sample of the load of each host to a table each SAMPLE_S, until the task is cancelled (the balance).

    A far process that gives no answer in ANSWER_S ends the use of the far host.  The options of ssh ask only the ssh
    server there, and that one answers also while the far process waits for its disk.  This limit holds for each
    question to the far process, so an error of the table, such as a full disk, does not end the task.
    """
    while True:
        far = None
        if near.is_open:
            try:
                async with asyncio.timeout(ANSWER_S):
                    head, _ = await near.ask({"kind": "load"})
                far = balance.Load(*head["load"])
                near.far_free_mb, near.far_own_mb = int(head["free_mb"]), int(head["own_mb"])
                near.desk.far.follow(near.far_free_mb, near.far_own_mb)
            except TimeoutError:
                near.shut(f"the far process gives no answer in {ANSWER_S:.0f} s")
            except FarmError, OSError:
                pass
        with contextlib.suppress(OSError):
            table.add(balance.Load(*farm.host_load()), far, near.counts_now())
        await asyncio.sleep(balance.SAMPLE_S)


def desk_load(socket_path: str) -> tuple[int, int]:
    """Return the count of the compiles on the near host and the sum of their peaks in MB, or zeros with no near process.

    After the end of that process, its file can stay with old numbers.  Its lock is then free.
    """
    try:
        with open(status_file(socket_path, LOAD_SUFFIX), encoding="ascii") as handle:
            try:
                fcntl.flock(handle, fcntl.LOCK_SH | fcntl.LOCK_NB)
            except BlockingIOError:
                count, held_mb = handle.read().split()
                return int(count), int(held_mb)
    except OSError, ValueError:
        pass
    return 0, 0


def other_tasks(socket_path: str) -> Callable[[], float | None]:
    """Return a reader of the tasks of the host that can run, other than the compiles of the farm (the load)."""

    def read() -> float | None:
        """Return the count now, or None when the host gives none."""
        tasks = heavy.runnable_tasks()
        return None if tasks is None else max(0.0, tasks - desk_load(socket_path)[0])

    return read


def held_gb(socket_path: str) -> Callable[[], float]:
    """Return a reader of the memory in GB that the compiles of the farm hold on the near host (the load)."""
    return lambda: desk_load(socket_path)[1] * HELD_PART / heavy.MB_PER_GB


def shared_mb() -> float:
    """Return the sum in MB of the peaks of compiles that fits beside the leases of the near host (the memory of
    assay.loop.desk).

    The compiles really hold HELD_PART of that sum, as in held_gb().  So the leases and the desk count the memory of
    each other in one unit.
    """
    return heavy.unreserved_gb(heavy.host_pool()) * heavy.MB_PER_GB / HELD_PART


def known_costs(work: Path, tree: str, builds: Mapping[str, str]) -> dict[str, tuple[int, float]]:
    """Return the peak in MB and the CPU time of the last run of each compile, by its name (farm.job_name()).

    `builds` has the build directory of each configuration, because the database names a compile by its configuration.
    With no database, the result is empty.  An error of the database also gives no cost, and it writes one line.  Each
    compile of the round then counts with the preset cost.
    """
    if not (work / database.FILE_NAME).exists():
        return {}
    try:
        costs = database.job_costs(work, database.COMPILE, database.FIXTURE)
        tests = database.job_costs(work, database.TEST)
    except database.DatabaseError as problem:
        print(f"loop farm: the cost of no compile is known, because {problem}", file=sys.stderr, flush=True)
        return {}
    # The desk names a test by its record.
    folder, suffix = cost_record.TEST_DIRECTORY, cost_record.TEST_SUFFIX
    costs |= {(where, f"{folder}/{name}{suffix}"): cost for (where, name), cost in tests.items()}
    return {
        os.path.join(tree, builds[configuration], name): (cost.peak_kb >> 10, cost.cpu_seconds)
        for (configuration, name), cost in costs.items()
        if configuration in builds
    }


async def run_near(host: str, tree: str, socket_path: str, lock: str, builds: Mapping[str, str]) -> int:
    """Serve the compiles of a tree until the standard input ends, and write the count of each place.

    The line "ready" goes to the standard output when a compile can ask the socket.  The connection to the far host
    opens at the same time, so the caller does not wait for it, and the first compiles do.  When the far host cannot
    take a compile, each compile runs here, and the last line gives the problem.
    """

    def read_mb() -> float:
        """Return the memory in MB that this process can still use, or a large number when nothing can be read."""
        free_gb = heavy.available_gb()
        return float(sys.maxsize) if free_gb is None else free_gb * heavy.BYTES_PER_GB / (1 << 20)

    # Each compile that waits holds one descriptor here, and a round has more than 1,000 of them.
    _, most = resource.getrlimit(resource.RLIMIT_NOFILE)
    resource.setrlimit(resource.RLIMIT_NOFILE, (most, most))
    asyncio.get_running_loop().set_default_executor(concurrent.futures.ThreadPoolExecutor(FILE_THREADS))
    real = os.path.realpath(tree)
    known = known_costs(Path(socket_path).parent, real, builds)
    near = Near(host, real, socket_path, read_mb, lock, known)
    with contextlib.suppress(FileNotFoundError):
        os.unlink(socket_path)
    server = await asyncio.start_unix_server(near.serve, socket_path, limit=1 << 26, backlog=1024)
    opening = asyncio.create_task(near.open())
    table = balance.Balance(status_file(socket_path, BALANCE_SUFFIX))
    timers = [
        asyncio.create_task(write_load(near, status_file(socket_path, LOAD_SUFFIX))),
        asyncio.create_task(measure(near, table)),
    ]
    print(READY, flush=True)
    await asyncio.to_thread(sys.stdin.read)
    for timer in timers:
        timer.cancel()
    server.close()
    if host and not opening.done():
        near.shut("the session ended before the far host took a compile")
    await opening
    await near.close()
    with contextlib.suppress(OSError):
        desk.write_marshalled(str(status_file(socket_path, COMPILES_SUFFIX)), await near.record())
    ended = {**near.counts, "known_costs": len(known), "problem": near.problem, "reasons": near.reasons}
    ended["use"] = asdict(table.close())
    print(json.dumps(ended), flush=True)
    with contextlib.suppress(FileNotFoundError):
        os.unlink(socket_path)
    return 0


def configured_host(work: Path) -> str:
    """Return the far host that HOST_FILE of a work directory names, or "" with no such file.

    The file is a fact of the near host and not of the repository.  Its first word is the name of the far host for
    ssh.  To turn the farm off, remove the file.
    """
    try:
        words = Path(work, HOST_FILE).read_text(encoding="utf-8").split()
    except OSError:
        return ""
    return words[0] if words else ""


@contextlib.contextmanager
def session(
    host: str,
    tree: Path,
    work: Path,
    say: Callable[[str], None],
    end: Callable[[Head], object] = lambda _: None,
    lock: Path | None = None,
    builds: Mapping[str, str] | None = None,
) -> Iterator[dict[str, str]]:
    """Run the near process for the block, and give the variables that send the compiles of the block to the farm.

    With the host "", each compile gets its place on this host.  With a near process that does not start, the result is
    empty and each compile runs here at once.  `say` gets one line at the start and one at the end.  `end` gets the
    counts of the near process at the end, and no call when that process gave none.  The table of the balance is there
    until `end` returns.  The name of the tree is a part of the name of the socket, so two checks in different trees of
    one work directory have a socket and a state each.  `lock` is the lock file that a gate of the far host holds while
    it uses the tree, and the preset one is TREE.lock.  `builds` has the build directory of each configuration, from
    which the near process finds the cost of each compile in the database of the work directory (known_costs()).
    """
    path = work / f"{tree.name}-{SOCKET_NAME}"
    loop = str(Path(__file__).resolve().parents[2] / "bin" / "loop")
    words = [*scope_words(), sys.executable, loop, "farm", f"--host={host}", "--tree", str(tree), "--socket", str(path)]
    words += ["--lock", str(lock or f"{tree}.lock"), "--builds", json.dumps(dict(builds or {}))]
    title = f"the farm on {host}" if host else "the farm with no far host"
    environment = {name: value for name, value in os.environ.items() if name != farm.SOCKET_ENV}
    try:
        near = subprocess.Popen(words, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=environment)
    except OSError as problem:
        say(f"the farm cannot start: {problem}")
        yield {}
        return
    assert near.stdin is not None and near.stdout is not None
    first = near.stdout.readline().strip()
    say(f"{title}: {first or 'the near process ended'}")
    try:
        yield {farm.SOCKET_ENV: str(path)} if first == READY else {}
    finally:
        try:
            last = (near.communicate(timeout=END_S)[0] or "").strip()
        except subprocess.TimeoutExpired:
            near.kill()
            near.wait()
            last = f"the near process gives no end in {END_S:.0f} s"
        say(f"{title} ends: {last}")
        with contextlib.suppress(ValueError):
            end(json.loads(last))
        for suffix in (BALANCE_SUFFIX, LOAD_SUFFIX, COMPILES_SUFFIX, RED_TESTS_SUFFIX):
            status_file(str(path), suffix).unlink(missing_ok=True)
        for rest in work.glob(f"{path.name}{farm.ALONE_SUFFIX}*"):
            rest.unlink(missing_ok=True)


def main(argv: list[str]) -> int:
    """Run the near process of the farm.

    Args:
        argv: The words after `loop farm`

    Returns:
        Nothing: the function ends the process
    """
    from assay.core import cli

    parser = cli.parser("loop farm", "give each compile of a build its place on this host or on a second host")
    parser.add_argument("--host", metavar="HOST", default="", help="the name of the far host for ssh, if there is one")
    parser.add_argument("--tree", metavar="TREE", required=True, help="the tree, which has the same path on each host")
    parser.add_argument("--socket", metavar="SOCKET", required=True, help="the socket that each compile asks")
    parser.add_argument("--lock", metavar="LOCK", required=True, help="the lock file of the tree on the far host")
    text = "the build directory of each configuration, as an object of JSON"
    parser.add_argument("--builds", metavar="BUILDS", type=json.loads, default={}, help=text)
    options = parser.parse_args(argv)
    status = asyncio.run(run_near(options.host, options.tree, options.socket, options.lock, options.builds))
    # A thread that reads the standard input can stay, so the process ends with no wait for it.
    sys.stdout.flush()
    os._exit(status)
