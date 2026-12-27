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
import subprocess
import sys
import time
from collections.abc import Awaitable, Callable, Iterator, Mapping
from dataclasses import asdict
from pathlib import Path
from typing import NamedTuple

from assay.core import meter
from assay.loop import balance, database, desk, farm, heavy, machine
from assay.loop.farm import FarmError, Head

# The folder of the two files that the event loop writes, on a file system in memory (status_file()).
STATUS_FOLDER = Path("/dev/shm")
# The threads that wait for the files of the near host.  A full log of the file system blocks each write for seconds,
# and a small count then also stops the reads that a compile needs.
FILE_THREADS = 128
# The words that start the near process in a control group of its own.  The gate and its tests are in a different one,
# so the near process gets a CPU also beside more tests than CPUs.  It needs less than two CPUs.
SCOPE_WORDS = ("systemd-run", "--user", "--scope", "--quiet", "--collect", "-p", "CPUWeight=1000", "--")
# The end of the name of the file with the count of the compiles on the near host, and the seconds between two writes
# of it (the load).
LOAD_SUFFIX = ".running"
LOAD_S = 0.25
# The memory of the compiles that run for each MB of the sum of their peaks.  It was 40 % to 80 % in full rounds of the
# gate on 2026-12-26, because each compile is at its peak for a short time (the memory of assay.loop.desk).
HELD_PART = 0.6
# The end of the name of the file with the samples of the two hosts (the balance).
BALANCE_SUFFIX = ".balance"
# The end of the name of the file with each compile of a session and the facts of the far host (ended_compiles()).
COMPILES_SUFFIX = ".compiles"
# The last lines of the program that gives the facts of the far host.  The text of assay.loop.machine stands before them.
FACTS_CALL = "\nimport dataclasses, json\nprint(json.dumps(dataclasses.asdict(read_machine())))\n"
# The seconds that a check of the inputs of ended compiles waits for more of them (the inputs of many compiles).
CHECK_S = 0.05
# The file of the work directory of the gate that names the far host, the name of the socket there, and the first line
# of a near process whose far host can take a compile.
HOST_FILE = "farm-host.txt"
SOCKET_NAME = "farm.socket"
READY = "ready"
# The options of the connection.  A far host that does not answer for one minute ends it, and each compile runs here.
SSH_OPTIONS = ("BatchMode=yes", "ConnectTimeout=10", "ServerAliveInterval=15", "ServerAliveCountMax=4")
# The host of a far process on this host, for a test, and the suffix of its tree.
OWN_HOST = "-"
OWN_SUFFIX = "-far"
# The suffix of the file of the near host that holds the token of the last session and the state of each sent file (the
# inputs between two sessions).
STATE_SUFFIX = ".state"
# The most different reasons of a second run that the farm keeps for its last line.
REASONS = 40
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
        self.desk = desk.Desk(near, desk.Costs(known))
        self.starved = heavy.Starved()
        near.other_tasks = desk.paced(self.other_work)
        near.shared_mb = desk.paced(shared_mb)
        # A test gives OWN_HOST in place of a host.  The far process then runs on this host, with a tree of its own.
        is_own = host == OWN_HOST
        self.shell = ["sh", "-c"] if is_own else ["ssh", *(word for each in SSH_OPTIONS for word in ("-o", each)), host]
        self.far_tree = f"{tree}{OWN_SUFFIX}" if is_own else tree
        self.far_lock = f"{lock}{OWN_SUFFIX}" if is_own else lock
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
        self.checks = Rounds(self.check, CHECK_S)
        # The paths of each compiler, and each compared path (is_equal()).
        self.compilers: dict[str, asyncio.Task[list[str]]] = {}
        self.compared: dict[str, asyncio.Task[bool]] = {}
        self.counts = {"there": 0, "here": 0, "again": 0}
        self.reasons: dict[str, int] = {}
        # Each compile that ended, in the sequence of the ends, and the read of the facts of the far host.
        self.ended: list[Compile] = []
        self.facts: asyncio.Task[Head] | None = None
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
        near = await asyncio.to_thread(farm.tree_digest, farm.HEADERS)
        far, _ = await self.ask({"kind": "digest", "paths": [farm.HEADERS]})
        if far.get("digests") != [near]:
            raise FarmError(f"{self.host} has different files below {farm.HEADERS}, so its objects can be different")
        held, _ = await self.ask({"kind": "take-token"})
        if held.get("processor") != farm.processor():
            raise FarmError(f"{self.host} has a different processor, so its objects can be different")
        self.far_free_mb = int(held["free_mb"])
        self.desk.open_far(int(held["cpus"]), self.far_free_mb, lambda: self.far_free_mb)
        self.facts = asyncio.create_task(self.far_facts())
        await asyncio.to_thread(self.inputs.load, self.state, str(held.get("token", "")))
        # The tree can still change after these scans, so the first compile of each build waits for one of its own.
        await asyncio.gather(*(self.scans.ask(build) for build in sorted({"", *self.inputs.listed})))

    async def close(self) -> None:
        """Keep the state of the inputs on the two hosts for the next session.

        An error of the connection keeps no state, and the next session then sends each input again.  A scan holds the
        states of files that did not go out yet, so the function waits for its end (the equal inputs).
        """
        token = os.urandom(16).hex()
        with contextlib.suppress(FarmError, OSError, TimeoutError):
            async with asyncio.timeout(ANSWER_S), self.scans.turn:
                await self.ask({"kind": "keep-token", "token": token, "builds": sorted(self.inputs.listed - {""})})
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
        places = (self.desk.near.running, self.desk.far.running)
        return (*places, waiting, self.scans.open, len(self.waiting), self.checks.open)

    async def ask(self, head: Head) -> tuple[Head, bytes]:
        """Send one question to the far process, and wait for its answer.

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
        return await answer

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
            for entries, body in farm.packed(changed, self.tree):
                if self.writer is None:
                    raise FarmError("the connection to the far host is closed")
                self.writer.write(farm.encoded({"kind": "files", "entries": entries}, body))
                await self.writer.drain()
            if changed or gone:
                self.next_id += 1
                self.inputs.sent_at.update(dict.fromkeys(changed, self.next_id))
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

    async def is_equal(self, path: str) -> bool:
        """Tell if a file or a folder outside the tree is the same on the two hosts.  Each one is compared one time."""

        async def compare() -> bool:
            """Compare the digests of the path, and let the inputs of a compile stand below an equal folder."""
            near = await asyncio.to_thread(farm.path_digest, path)
            far, _ = await self.ask({"kind": "digest", "paths": [path]})
            if not near or far.get("digests") != [near]:
                return False
            self.inputs.equal_folders += (os.path.realpath(path) + os.sep,)
            return True

        if path not in self.compared:
            self.compared[path] = asyncio.create_task(compare())
        return await asyncio.shield(self.compared[path])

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
        """Return each compile of the session and the facts of the far host, for the file of ended_compiles()."""
        facts = await self.facts if self.facts is not None else {}
        return {"far": facts, "compiles": [tuple(item) for item in self.ended]}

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
        data: dict[str, bytes] = {}
        at = 0
        for path, size in head["files"]:
            data[path] = body[at : at + size]
            at += size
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
        """Give one compile its place: run it on the far host, or hold a place here until the compile ends.

        A compile with a different text of assay.loop.farm gets its place here (the places of that module).
        """

        def lend() -> None:
            """Tell the compile to lend its slot while it waits for a place."""
            writer.write(farm.encoded({"place": farm.WAIT}))

        try:
            asked, _ = await receive(reader)
            can_go = asked.get("version") == self.version
            job: Head = {"command": [], "directory": self.tree, "outputs": [], "expects_error": False, **asked}
            await self.opened.wait()
            answer = None
            name = farm.job_name(job)
            job["nice"] = self.desk.costs.nice_of(name)
            build = desk.FIXTURES if job["expects_error"] else self.build_of(str(job["directory"]))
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


def status_file(socket_path: str, suffix: str) -> Path:
    """Return the path of a status file of the farm of a socket.

    The event loop of the near process writes these files.  A write to a disk can wait for the log of its file system.
    On 2026-12-26 such a wait took 14 s, and in that time no compile of the two hosts got a place.
    """
    name = hashlib.sha256(socket_path.encode()).hexdigest()[:16]
    return STATUS_FOLDER / f"crucible-farm-{name}{suffix}"


def ended_compiles(socket_path: str) -> tuple[Head, list[Compile]]:
    """Return the facts of the far host and each compile of the session that ended, or nothing with no file of them."""
    try:
        with open(status_file(socket_path, COMPILES_SUFFIX), "rb") as handle:
            held = marshal.load(handle)
        return dict(held["far"]), [Compile(*row) for row in held["compiles"]]
    except OSError, EOFError, ValueError, TypeError, KeyError:
        return {}, []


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
                near.far_free_mb = int(head["free_mb"])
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
    except database.DatabaseError as problem:
        print(f"loop farm: the cost of no compile is known, because {problem}", file=sys.stderr, flush=True)
        return {}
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
        for suffix in (BALANCE_SUFFIX, LOAD_SUFFIX, COMPILES_SUFFIX):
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
