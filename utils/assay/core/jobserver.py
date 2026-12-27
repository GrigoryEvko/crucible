"""jobserver — the GNU make jobserver of one heavy step, and a client of it for a pool of threads.

The protocol
    A jobserver is a FIFO that holds one byte for each job that can start.
    A process gives its children the variable MAKEFLAGS with the words -jN
    and --jobserver-auth=fifo:PATH.  Each child opens the FIFO by its path.
    A child takes one byte before a job, and it gives the same byte back
    after the job.  Each process also has one implicit slot, which its parent
    gave it when the parent started it.  A process runs its first job on that
    slot, and it takes a byte for each other job.  The jobs of all the
    processes together are then at most N, and their memory stays that of
    one build of N jobs.  On 2026-10-17, ninja 1.13.2 obeyed the jobserver
    only when its command line gave no -j, and ctest 4.4.2 obeyed it also
    with -j N.

The server
    serving(jobs) makes the FIFO in a new private directory of the process,
    after a sweep of the directories that ended servers left, and it writes
    jobs - 1 bytes into it.  The process of the server keeps the last slot
    as its own implicit slot.  The server keeps a descriptor of the FIFO open
    for the block.  Linux keeps the bytes of a FIFO only while a descriptor
    of it is open.  At the end of the block, also on an exception, the
    server closes its descriptor, and it removes the FIFO and its directory.
    A child with an open descriptor of the FIFO keeps that descriptor.

    serving(jobs, tokens) writes only `tokens` bytes, with jobs - 1 as the
    most.  MAKEFLAGS still gives -jJOBS.  The owner of the server can then
    add bytes and remove idle bytes while its children run (the valve).

The valve
    valve(path) gives the valve of a FIFO for the block.  Valve.idle() gives
    the bytes in the FIFO at the time of the call, from the ioctl FIONREAD.
    These bytes are the idle tokens: no child holds them.  Valve.put(count)
    writes `count` bytes.  Valve.pull(count) reads at most `count` bytes with
    no wait, and it gives the count that it read.  The valve reads only
    bytes that the FIFO holds.  It never takes a token that a child holds.
    Valve.wait_idle(timeout) waits until the FIFO holds a byte, for example
    a token that a child gives back.

Lent slots
    A job can run on a second host while its process here waits
    (assay.loop.farm).  The process then keeps its token, because its parent
    holds it, but it uses no CPU and no memory of this host.  The directory
    of a server holds a second FIFO, LENT_NAME, with one byte for each such
    process.  lent_slot() of assay.core.lending writes that byte for a
    block, and it takes a byte back at the end of the block.  Valve.lent()
    gives the count.  The owner of the server can then add a token for each
    lent one.  With no second FIFO, as with a jobserver of a different
    program, the block runs with no change.  A process that a signal ends in
    the block, such as SIGKILL or SIGTERM, leaves its byte.  The owner then
    counts one job too few until the server ends.

The client
    client_of(environment) gives the client of the jobserver that MAKEFLAGS
    names, or None when MAKEFLAGS names no FIFO.  connected(path) gives the
    client of a FIFO, for the threads of the server itself.  Client.held()
    holds one slot for a block: the implicit slot when it is free, else one
    byte of the FIFO.  The client opens its own descriptor of the FIFO with
    O_NONBLOCK, and it waits for a byte with select(2) and a timeout of
    WAIT_S seconds.  A wait with a stop event ends when the event is set.
    Client.try_take() gives a slot only when a slot is free at the time of
    the call, and else None.  Client.fileno() gives the descriptor of the
    FIFO.  A caller can then wait for a byte and for a different event in one
    select(2).

    A byte that a child holds when SIGKILL ends it does not come back.  The
    jobs of the heavy step then become fewer.  The implicit slot of each
    process keeps one job of that process alive.  A byte that does not come
    back then cannot stop the work of a process.

Slots of a process
    A process that does more than one job at the same time holds a slot for
    each job.  held_slot() holds one slot of the process for a block, for a
    thread that waits for a compiler.  each_forked() does the work of each
    item of a list in a forked child on a slot, for work in Python.
    Beside(work) starts one work in Python in a forked child, and the
    process goes on with other work.  result() gives the result of the
    child.  With no free slot or with a second thread, result() does the
    work in the process itself.
    The two read MAKEFLAGS, and with no FIFO there, TEST_JOBSERVER_ENV of
    assay.core.meter, where the launcher puts the jobserver of a test.  With
    no jobserver, held_slot() holds nothing, and each_forked() makes a server
    of its own.
    The property PROCESSORS of a test does not tell the jobserver of its
    jobs.  On 2026-12-25, ctest 4.4.2 took one slot of 16 for a test with the
    value 1 and also for a test with the value 8.

`guard selftest tests.core.test_jobserver` does a test of the module.
"""

import contextlib
import fcntl
import functools
import os
import pickle
import select
import struct
import tempfile
import termios
import threading
from collections.abc import Callable, Iterator, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import meter as cost_meter
from assay.core import scratch
from assay.core.lending import AUTH_PREFIX, FIFO_PREFIX, LENT_NAME, TOKEN, fifo_of

# The variable of the jobserver (the protocol).
VARIABLE = cost_meter.MAKEFLAGS_ENV
# The label of the directory of a server and the FIFO in it (the server).  The directory is LABEL-PID-RANDOM, and a new
# server sweeps the directories of the ended processes of the label (assay.core.scratch).  A write of at most PIPE_BUF
# bytes to a pipe is atomic.  A server then holds at most that many tokens.
DIRECTORY_LABEL = "crucible-jobserver"
# The label of the folder that holds the temporary files of the child of Beside.
BESIDE_LABEL = "crucible-beside"
FIFO_NAME = "jobs.fifo"
MAX_JOBS = 4096
# The longest wait of select(2) for a token, in seconds.  A stop event and a free implicit slot get a look after it.
WAIT_S = 0.1


class JobserverError(Exception):
    """The FIFO of a jobserver cannot be made, opened or read."""


@dataclass(frozen=True, slots=True)
class Server:
    """The jobserver of one block: the path of its FIFO and its jobs (the server)."""

    path: Path
    jobs: int

    @property
    def makeflags(self) -> str:
        """The value of MAKEFLAGS that gives a child the jobserver (the protocol)."""
        return f"-j{self.jobs} {AUTH_PREFIX}{FIFO_PREFIX}{self.path}"


@dataclass(frozen=True, slots=True)
class Slot:
    """One slot that a client holds: the byte of the FIFO, or no byte for the implicit slot (the client)."""

    token: bytes

    @property
    def is_implicit(self) -> bool:
        """Tell if the slot is the implicit slot of the process."""
        return not self.token


class Client:
    """A client of one jobserver: its descriptor of the FIFO, and the implicit slot of the process (the client).

    Each thread of the process can call take(), give() and held().
    """

    __slots__ = ("_descriptor", "_is_implicit_free", "_lock", "path")

    def __init__(self, path: Path, descriptor: int) -> None:
        """Keep the path of the FIFO and an open descriptor of it.  The client owns the descriptor."""
        self.path = path
        self._descriptor = descriptor
        self._lock = threading.Lock()
        self._is_implicit_free = True

    def take(self, stop: threading.Event | None = None) -> Slot | None:
        """Wait for one slot, and return it.  With a stop event, return None when the event is set.

        Raises:
            JobserverError: If the FIFO gives an end of file.  The FIFO of a server in its block gives none
        """
        while True:
            if stop is not None and stop.is_set():
                return None
            with self._lock:
                if self._is_implicit_free:
                    self._is_implicit_free = False
                    return Slot(b"")
            try:
                token = os.read(self._descriptor, 1)
            except BlockingIOError:
                token = None
            if token:
                return Slot(token)
            if token == b"":
                raise JobserverError(f"the jobserver FIFO {self.path} gives an end of file, so its server ended")
            select.select([self._descriptor], [], [], WAIT_S)

    def try_take(self) -> Slot | None:
        """Return the implicit slot when it is free, else one byte of the FIFO, else None with no wait (the client).

        Raises:
            JobserverError: If the FIFO gives an end of file.  The FIFO of a server in its block gives none
        """
        with self._lock:
            if self._is_implicit_free:
                self._is_implicit_free = False
                return Slot(b"")
        try:
            token = os.read(self._descriptor, 1)
        except BlockingIOError:
            return None
        if token == b"":
            raise JobserverError(f"the jobserver FIFO {self.path} gives an end of file, so its server ended")
        return Slot(token)

    def fileno(self) -> int:
        """Return the descriptor of the FIFO, which select(2) calls readable when the FIFO holds a byte."""
        return self._descriptor

    def give(self, slot: Slot) -> None:
        """Give a slot back: free the implicit slot, or write the byte of the slot into the FIFO."""
        if slot.is_implicit:
            with self._lock:
                self._is_implicit_free = True
            return
        os.write(self._descriptor, slot.token)

    @contextlib.contextmanager
    def held(self, stop: threading.Event | None = None) -> Iterator[bool]:
        """Hold one slot for the block, and give True.  With a stop event that is set, give False and hold nothing."""
        slot = self.take(stop)
        if slot is None:
            yield False
            return
        try:
            yield True
        finally:
            self.give(slot)

    def close(self) -> None:
        """Close the descriptor of the FIFO."""
        if self._descriptor >= 0:
            os.close(self._descriptor)
            self._descriptor = -1


def held_bytes(descriptor: int) -> int:
    """Return the bytes that a FIFO holds at this time."""
    answer = fcntl.ioctl(descriptor, termios.FIONREAD, struct.pack("i", 0))
    return int(struct.unpack("i", answer)[0])


class Valve:
    """The valve of the two FIFOs of a server: its own descriptors of the tokens and of the lent slots (the valve)."""

    __slots__ = ("_descriptor", "_lent", "path")

    def __init__(self, path: Path, descriptor: int, lent: int) -> None:
        """Keep the path of the FIFO, and an open descriptor of each FIFO.  The valve owns the two descriptors."""
        self.path = path
        self._descriptor = descriptor
        self._lent = lent

    def idle(self) -> int:
        """Return the bytes that the FIFO holds at this time: the idle tokens."""
        return held_bytes(self._descriptor)

    def lent(self) -> int:
        """Return the count of the jobs that run on a second host at this time (the lent slots)."""
        return held_bytes(self._lent)

    def wait_idle(self, timeout_s: float) -> bool:
        """Wait at most `timeout_s` seconds until the FIFO holds an idle token, and tell if it holds one."""
        readable, _, _ = select.select([self._descriptor], [], [], timeout_s)
        return bool(readable)

    def put(self, count: int) -> None:
        """Write `count` tokens into the FIFO."""
        if count > 0:
            os.write(self._descriptor, TOKEN * count)

    def pull(self, count: int) -> int:
        """Read at most `count` idle tokens with no wait, and return the count that the read gave."""
        if count <= 0:
            return 0
        try:
            return len(os.read(self._descriptor, count))
        except BlockingIOError:
            return 0

    def close(self) -> None:
        """Close the descriptor of each FIFO."""
        for descriptor in (self._descriptor, self._lent):
            if descriptor >= 0:
                os.close(descriptor)
        self._descriptor = self._lent = -1


@contextlib.contextmanager
def valve(path: Path) -> Iterator[Valve]:
    """Give the valve of the FIFOs of a server for the block, and close its descriptors at the end (the valve).

    Raises:
        JobserverError: If a FIFO cannot be opened
    """
    opened: list[int] = []
    try:
        for each in (path, path.with_name(LENT_NAME)):
            opened.append(os.open(each, os.O_RDWR | os.O_NONBLOCK | os.O_CLOEXEC))
    except OSError as problem:
        for descriptor in opened:
            os.close(descriptor)
        raise JobserverError(f"the jobserver FIFO {path} cannot be opened: {problem}") from None
    held = Valve(path, *opened)
    try:
        yield held
    finally:
        held.close()


@contextlib.contextmanager
def serving(jobs: int, tokens: int | None = None) -> Iterator[Server]:
    """Make a jobserver of `jobs` jobs for the block, and remove its FIFO at the end, also on an exception (the server).

    `tokens` is the count of bytes that the server writes, else jobs - 1.

    Raises:
        ValueError: If jobs is not in the range 1 to MAX_JOBS, or tokens is not in the range 0 to jobs - 1
        JobserverError: If the FIFO cannot be made or written
    """
    if not 1 <= jobs <= MAX_JOBS:
        raise ValueError(f"a jobserver takes 1 to {MAX_JOBS} jobs, not {jobs}")
    written = jobs - 1 if tokens is None else tokens
    if not 0 <= written <= jobs - 1:
        raise ValueError(f"a jobserver of {jobs} jobs takes 0 to {jobs - 1} tokens, not {written}")
    # A process that a signal ended left its directory, and this sweep removes it.
    scratch.sweep(DIRECTORY_LABEL)
    directory = Path(tempfile.mkdtemp(prefix=scratch.owned_prefix(DIRECTORY_LABEL)))
    path = directory / FIFO_NAME
    opened: list[int] = []
    try:
        try:
            for each in (path, directory / LENT_NAME):
                os.mkfifo(each, 0o600)
                opened.append(os.open(each, os.O_RDWR | os.O_NONBLOCK | os.O_CLOEXEC))
            os.write(opened[0], TOKEN * written)
        except OSError as problem:
            raise JobserverError(f"the jobserver FIFO {path} cannot be made: {problem}") from None
        yield Server(path, jobs)
    finally:
        for descriptor in opened:
            os.close(descriptor)
        for each in (path, directory / LENT_NAME):
            each.unlink(missing_ok=True)
        with contextlib.suppress(OSError):
            directory.rmdir()


def client_path(environment: Mapping[str, str]) -> Path | None:
    """Return the FIFO that MAKEFLAGS of an environment names, or None when it names no FIFO (the client)."""
    fifo = fifo_of(environment.get(VARIABLE, ""))
    return Path(fifo) if fifo else None


@contextlib.contextmanager
def connected(path: Path) -> Iterator[Client]:
    """Give the client of a FIFO for the block, and close its descriptor at the end (the client).

    Raises:
        JobserverError: If the FIFO cannot be opened
    """
    try:
        descriptor = os.open(path, os.O_RDWR | os.O_NONBLOCK | os.O_CLOEXEC)
    except OSError as problem:
        raise JobserverError(
            f"the jobserver FIFO {path} cannot be opened: {problem}.  Run the command under its server, or remove "
            f"--jobserver-auth from {VARIABLE}"
        ) from None
    client = Client(path, descriptor)
    try:
        yield client
    finally:
        client.close()


@contextlib.contextmanager
def client_of(environment: Mapping[str, str]) -> Iterator[Client | None]:
    """Give the client of the jobserver that MAKEFLAGS of an environment names, or None, for the block (the client).

    Raises:
        JobserverError: If MAKEFLAGS names a FIFO that cannot be opened
    """
    path = client_path(environment)
    if path is None:
        yield None
        return
    with connected(path) as client:
        yield client


@functools.cache
def _client_of_process(process: int, path: Path) -> Client | None:
    """Return the one client of a process for a FIFO, which stays open, or None when the FIFO cannot be opened.

    The number of the process is a part of the key, because a forked child has an implicit slot of its own.
    """
    del process
    try:
        return Client(path, os.open(path, os.O_RDWR | os.O_NONBLOCK | os.O_CLOEXEC))
    except OSError:
        return None


def own_client() -> Client | None:
    """Return the client of this process, or None with no jobserver that opens (the slots of a process)."""
    path = client_path(os.environ) or client_path({VARIABLE: os.environ.get(cost_meter.TEST_JOBSERVER_ENV, "")})
    return None if path is None else _client_of_process(os.getpid(), path)


@contextlib.contextmanager
def held_slot() -> Iterator[None]:
    """Hold one slot of this process for the block, or nothing with no jobserver (the slots of a process)."""
    client = own_client()
    with contextlib.nullcontext() if client is None else client.held():
        yield


class ChildFailed(RuntimeError):
    """A forked child of each_forked() or Beside gave no result.  The message holds its status and its output."""


class Beside[Result]:
    """One work in Python that runs beside this process in a forked child on a slot (the slots of a process).

    The owner calls result() one time, or stop() when it needs no result.  Each temporary file of the child stands in
    a folder of this object, because a child that a signal ends removes none.  The end of the object removes the
    folder.
    """

    __slots__ = ("_child", "_file", "_folder", "_held", "_work")

    def __init__(self, work: Callable[[], Result]) -> None:
        """Start the child, or keep the work for result().

        The work stays in the process when the process has a second thread, when no slot is free, or when the kernel
        refuses the child or its files.
        """
        from assay.core import proc

        self._work = work
        self._child: proc.ForkedChild | None = None
        self._file = -1
        self._folder = ""
        # The slot, the memory file and the folder of the child.
        self._held = contextlib.ExitStack()
        if threading.active_count() > 1:
            return
        try:
            if self._has_slot():
                self._file = os.memfd_create("beside-result", os.MFD_CLOEXEC)
                self._held.callback(os.close, self._file)
                self._folder = os.fspath(self._held.enter_context(scratch.owned_directory(BESIDE_LABEL)))
                self._child = proc.ForkedChild(self._keep)
        except OSError:
            self._held.close()
        except BaseException:
            self._held.close()
            raise

    def _has_slot(self) -> bool:
        """Take a slot for the child, and tell if the child can start.  With no jobserver, it needs none."""
        client = own_client()
        if client is None:
            return True
        # The process works on beside the child, so the implicit slot stays with the process.
        own, slot = client.try_take(), client.try_take()
        if own is not None:
            client.give(own)
        if slot is not None:
            self._held.callback(client.give, slot)
        return slot is not None

    def _keep(self) -> int:
        """Do the work in the child, and write its result into the memory file."""
        tempfile.tempdir = self._folder
        with open(self._file, "wb", closefd=False) as file:
            pickle.dump(self._work(), file)
        return 0

    def result(self) -> Result:
        """Wait for the child, and return its result.  Without a child, do the work here.

        An exception during the wait, such as a KeyboardInterrupt, leaves the child to stop().

        Raises:
            ChildFailed: If the child gives no result, for example after an exception of the work
        """
        from assay.core import proc

        if self._child is None:
            return self._work()
        end = self._child.end()
        self._child = None
        with self._held:
            text = proc.decoded(end.output)
            if end.status != 0:
                raise ChildFailed(f"the child beside this process ended with the status {end.status}:\n{text}")
            print(text, end="", flush=True)
            with open(self._file, "rb", closefd=False) as file:
                file.seek(0)
                kept: Result = pickle.load(file)
                return kept

    def stop(self) -> None:
        """End the child when result() did not take its result.  A second call does nothing."""
        if self._child is not None:
            child, self._child = self._child, None
            with self._held:
                child.stop()


def each_forked[Item, Result](work: Callable[[Item], Result], items: Sequence[Item]) -> list[Result]:
    """Do the work of each item in a forked child on a slot, and return the results in sequence (the slots of a process).

    A process with a second thread cannot fork without a risk, so it does the work itself.  The output of each child
    comes after the end of the last one, in sequence.  Complexity: one child and one file for each item.

    Raises:
        ChildFailed: If a child gives no result, for example after an exception of the work
    """
    from assay.core import proc

    if len(items) < 2 or threading.active_count() > 1:
        return [work(item) for item in items]
    with contextlib.ExitStack() as stack:
        client = own_client()
        if client is None:
            server = stack.enter_context(serving(min(len(items), proc.DEFAULT_JOBS)))
            client = stack.enter_context(connected(server.path))
        folder = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix="forked-results-")))

        def keep(index: int) -> int:
            """Write the result of one item into its file."""
            (folder / str(index)).write_bytes(pickle.dumps(work(items[index])))
            return 0

        ends = proc.forked([functools.partial(keep, index) for index in range(len(items))], client)
        for index, end in enumerate(ends):
            text = proc.decoded(end.output)
            if end.status != 0:
                raise ChildFailed(f"the child of item {index} ended with the status {end.status}:\n{text}")
            print(text, end="", flush=True)
        return [pickle.loads((folder / str(index)).read_bytes()) for index in range(len(items))]
