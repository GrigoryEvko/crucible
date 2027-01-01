"""proc — the one module of the package that starts a process.

The tool run
    run(command) starts one Command and waits for its end.  A Command holds
    the program and its arguments as a list of words, which no shell reads.
    It also holds the time limit, the working directory, the environment,
    the bytes of the standard input and the destination of each output.
    run() returns a Completed: the exit, the bytes of each captured output,
    the wall time, the CPU time and the peak memory from wait4, and the raw
    wait status.  The exit is the status, or minus the number of the signal
    that ended the command, as subprocess gives it.  run() raises CannotStart
    when the program cannot start, and TimedOut when the command runs past
    its time limit.  require(completed) raises ToolFailed when the exit is
    not 0, and else it returns the completed run.

The time limit
    Each Command has a time limit, timeout_s, which counts from the start.
    The command runs in a process group of its own.  At the limit, the
    module sends the stop signal to the group and waits grace_s for the end
    of the command and of the rest of the group.  Then it sends SIGKILL to
    the group.  So no process of the group runs on after the limit (the rest
    of the group).  The stop signal is SIGTERM, or SIGINT
    for a Command with stop=Stop.INTERRUPT: afl-fuzz writes its state and
    ends on SIGINT.  Running.stop() sends the same signals in the same
    sequence.  QUICK_S, TOOL_S and BUILD_S are the
    limits of three classes of work: a query that a tool answers at once,
    one run of a tool, and a build or a test run of the tree.  The module
    reaps the command only after its last signal, so the process group keeps
    its identity while the module can send a signal to it.

An interrupt
    The terminal sends SIGINT only to its foreground process group, and the
    command runs in a group of its own.  So a KeyboardInterrupt in the wait
    sends SIGINT to the group of the command, and the wait goes on.  The
    command can then stop in its own way: ctest stops its tests and prints
    its summary, and ninja prints that the build stopped.  When the command
    ends, the wait raises the KeyboardInterrupt again.  The time limit still
    applies.  A second KeyboardInterrupt, or another exception in the wait,
    sends SIGKILL to the group, and then the exception goes on.

    Python runs the handler of a signal on the main thread only when that
    thread runs code again.  A signal that comes just before the select, or
    on a different thread, does not end the select.  So a select waits at
    most INTERRUPT_POLL_S, and an interrupt never waits for the end of the
    command.

    A signal can come after the start of the program and before the wait.
    Its handler would raise there, and the program would go on alone.  So
    HeldSignals keeps each stop signal of the main thread from before the
    start until the first step of the wait, which then handles it as an
    interrupt of the wait.  start() gives the signals before it returns.

The rest of the group
    A command can end on a signal before the other processes of its group.
    An example is cmake, which ends at once, while its ninja still stops its
    jobs.  After an interrupt, the limit or Running.stop(), the wait ends
    only when no process of the group is alive.  The module then looks at the
    group in /proc each GROUP_POLL_S seconds, before the reap of the command.
    After the limit and after Running.stop(), SIGKILL comes grace_s after the
    stop signal, as for the command itself.  After an interrupt, it comes
    GROUP_REST_S after the end of the command.  A group that is alive DRAIN_S
    after SIGKILL holds the wait no longer.  A command of its own session has
    the sweep in place of this wait.  After a normal end, the module does not
    look at the group, so a command can leave a process on purpose.

The environment
    A child gets the environment of this process with no change, or the full
    mapping of its Command.  The module removes each variable of
    REPOSITORY_VARIABLES from that environment.  Such a variable tells git
    which repository to use, whatever directory git runs in, so a child that
    runs git would read or write that repository.  On 2026-09-24 an exported
    GIT_DIR sent the commits of one self-test into the real repository and
    emptied its main branch.  environment(overrides) gives the environment of
    this process with the overrides, for a Command that needs more variables.

The streams
    stdin    The bytes of the Command go to the standard input of the command,
             which then ends.  With no bytes, the standard input is /dev/null.
    stdout   Output.CAPTURE keeps the bytes in the result.  Output.INHERIT
    stderr   writes to the stream of this process.  Output.DISCARD writes to
             /dev/null.  A path writes a new file at that path.  For stderr,
             Output.MERGE writes to the destination of stdout.  For stdout
             with start(), Output.STREAM gives the lines to the caller.
    A command gets no other open descriptor of this process.  The
    descriptors of a Command are the exception: the command and its
    children keep them open, so a lock of flock(2) on one of them lives as
    long as the last of these processes.
    Completed.out and Completed.err decode a captured output as UTF-8, with
    U+FFFD in place of a byte that is not UTF-8, and they change \\r\\n and
    \\r to \\n, as the text mode of subprocess does.

A long run
    start(command) starts one Command and returns a Running.  A loop over
    the Running gives the lines of the standard output, each with its \\n,
    when the stdout of the Command is Output.STREAM.  Running.wait() waits
    for the end and returns the Completed, or it raises TimedOut at the
    limit.  The limit counts from the start, also while the caller reads
    the lines.  The Completed of a stream holds the lines that the loop did
    not give, as UTF-8.  Running.stop() stops the group at once, as the
    limit does.  run(command) is start(command).wait().

    The method poll(within_s) does the loop for at most within_s seconds.  It
    returns the Completed when the command ended, else None.  Between two
    calls, the caller can look at a stop event of its own, and then call the
    method stop().  Only the thread that started a command calls the methods
    of its object, because the loop of the object has no lock.

    Each Running reads and writes its pipes in one loop with a selector, so
    no pipe can fill and stop the command.  A pidfd of the command (Linux
    5.3) tells the loop the end of the command, and the loop reaps the
    command only at the end.

The sweep
    A child of the command in a group of its own does not get the signals
    of the group.  A Command with is_session runs in a session of its own,
    and each child of it stays in that session unless it calls setsid(2).
    At the end of such a command, also a normal end, the module reads the
    session from /proc before the reap of the command (swept_session()).
    It reads only the descendants of this process, so its cost follows its
    own tree and not the processes of the host: a traced test stops each
    open of a file.
    Each live process of the session is a process that the command left,
    and Running.leftovers names it.  The module sends SIGKILL to each such
    process.  It looks again each SWEEP_POLL_S seconds for at most SWEEP_S
    seconds, and Running.survivors names each process that stays alive.
    The module reaps each ended process of the session that is its child.
    The sweep before the reap keeps the number of the session held, because
    the command is then a zombie that holds its pid.

The reap
    become_subreaper() makes this process the reaper of each orphan of its
    descendants (PR_SET_CHILD_SUBREAPER), so an orphan of a command comes
    back to it.  The table of live commands holds the pid of each child that
    this module started and did not reap.  After each end of a command, a
    subreaper reaps each ended child that is not in the table, until a look
    reaps nothing (reaped_orphans()).  A start registers its child under
    the lock of the table, and the reap reads the children under that lock,
    so the reap never takes the end of a live command.  In a subreaper, each
    start goes through this module, because the reap would take the end of a
    child that a different start made.

A forked group
    forked(actions, slots) runs each action of a list in a child process of
    its own.  It gives the end of each action in the sequence of the list.
    The slots are the slots of a jobserver, such as a Client of
    assay.core.jobserver: an object with try_take(), give(slot) and
    fileno().  The function starts a child only on a free slot.  The
    children then use no more jobs than the jobserver permits.  The implicit
    slot of the process is free when no child runs, and the work always goes
    on.
    These are the rules:
      * The process must have one thread, because a fork copies only the
        thread that calls it.  forked() raises ValueError with more threads.
      * Before each fork, the function writes the buffers of sys.stdout and
        sys.stderr.  The child writes its standard output and its standard
        error into one memory file (memfd_create(2)), also from its own
        children.  The child gets new streams sys.stdout and sys.stderr on
        that file, also when the parent redirected its streams to an object
        in memory.  The result of the action holds the bytes of the file.
      * An action returns a member of ExitCode of assay.core.exit.  The child
        ends with os._exit() and that status.  It runs no handler of atexit
        and no finalizer of the parent, such as the removal of a temporary
        directory of the parent.  An action that raises an exception writes
        its traceback, and its child ends with ExitCode.TOOL_FAILED.  A child
        writes its call profile first (the fork of assay.core.calls).
      * One poll(2) waits for a pidfd of each child (Linux 5.3) and for a
        byte of the jobserver.  The function then starts a child when a slot
        becomes free, and it reaps a child when the child ends.
      * On an exception in the function, such as a KeyboardInterrupt, the
        function sends SIGKILL to each child that runs.  Then it reaps the
        child and gives its slot back.

    ForkedChild(action) is one such child beside its caller, with the same
    rules and no slot.  The caller goes on, and end() waits for the child.
    stop() ends a child whose end nobody needs, with each descendant of it.
    The kernel ends the child when its caller ends (PR_SET_PDEATHSIG).

The three starts outside this module
    loop step, loop test-step and loop meter-compiler put a meter in front of
    one compile, one link or one test.  measure() of assay.core.meter starts
    that command with os.posix_spawnp and reads its usage with os.wait4, and
    loop step runs a command that writes no output in its own place with
    os.execvp.  These two starts do not import this module, because CMake
    runs loop step for each compile and each link.  On 2026-10-08, pinned to
    one core, an import of this module made loop step slower at p50: from
    8.36 ms to 8.63 ms for a compile, and from 6.16 ms to 6.38 ms for a
    command in its own place (40 runs after 3 warm runs).  A meter must not
    change its step, so these starts keep the environment that the build tool
    gives, and they keep the process group of the meter: ninja and make
    interrupt the process group of a job.  They have no time limit, because
    the build tool or ctest owns the life of the step, and RLIMIT_CPU of the
    meter stops a step that runs away.
    The third start is the traced start of a test (Tracer.start() of
    assay.loop.tracer), which measure() calls for loop test-step.  It forks,
    and the child installs a seccomp filter before the exec.  No start of this
    module can install the filter between the fork and the exec.  It keeps
    the environment and the process group of the meter, as the spawn does.

The job count
    DEFAULT_JOBS is the one default count of the parallel work of the package.
    That work is a build, a test run, a parse build and the compiles of a
    measure.  The count is the number of CPUs that the process can use
    (os.process_cpu_count()), or 1 when Python cannot read it.  `loop jobs`
    prints the count (main()), and cmake/JobPools.cmake gives it to the Ninja
    pool compile at each configure.  A build then runs no more compiles than
    the count, also with a larger -j N.  A heavy step of a gate or an entry
    decreases its jobs to the free memory (assay.loop.heavy).

Why the module imports little
    loop fixture runs for each negative fixture of each test run, and it
    imports this module.  So the module imports only os and time at its top,
    and start() imports subprocess, selectors and signal when it runs.  The
    records are classes with __slots__ and no dataclass, because dataclasses
    costs 21 ms to import.  The words of a destination are constants of the
    class Output and no enum, because enum costs 1.1 ms (both measured with
    -X importtime on the build host).  TYPE_CHECKING is False when the module
    runs, and the type checker reads the imports of its block.
"""

import _thread
import os
import time

TYPE_CHECKING = False
if TYPE_CHECKING:
    import subprocess
    from collections.abc import Callable, Sequence
    from types import FrameType
    from typing import Protocol

    class SlotPool[SlotT](Protocol):
        """The slots of a jobserver that forked() uses (a forked group)."""

        def try_take(self) -> SlotT | None:
            """Return a free slot with no wait, or None."""

        def give(self, slot: SlotT) -> None:
            """Give a slot back."""

        def fileno(self) -> int:
            """Return a descriptor that select(2) calls readable when a slot can be free."""


# The default count of parallel jobs of a build, a test run or a measure: one for each CPU of the process (the job
# count).
DEFAULT_JOBS = os.process_cpu_count() or 1
# The time limits of three classes of work, in seconds (the time limit).
QUICK_S = 120.0
TOOL_S = 900.0
BUILD_S = 7200.0
# The wait between SIGTERM and SIGKILL to the group of a command at its limit, in seconds.
KILL_GRACE_S = 5.0
# The longest wait for the end of the outputs of a group after SIGKILL, in seconds.  A process that left the group
# can keep a pipe open, and the module then closes the pipe.
DRAIN_S = 5.0
# The bytes of one write to the standard input of a command.  A write of at most PIPE_BUF bytes to a pipe that the
# selector calls writable does not block.
STDIN_CHUNK = 4096
# The bytes of one read of an output pipe.
READ_CHUNK = 65536
# Each variable that tells git which repository, index or object store to use, whatever directory it runs in
# (the environment).
REPOSITORY_VARIABLES = (
    "GIT_DIR",
    "GIT_WORK_TREE",
    "GIT_INDEX_FILE",
    "GIT_OBJECT_DIRECTORY",
    "GIT_ALTERNATE_OBJECT_DIRECTORIES",
    "GIT_COMMON_DIR",
    "GIT_NAMESPACE",
    "GIT_CEILING_DIRECTORIES",
)
# The phases of the end of a run: no signal yet, the stop signal sent, SIGKILL sent.
RUNNING, TERMINATED, KILLED = 0, 1, 2
# The option of prctl(2) that makes a process the reaper of each orphan of its descendants (Linux 3.4, the sweep).
PR_SET_CHILD_SUBREAPER = 36
# The option of prctl(2) that gives a process a signal when its parent ends (a forked group).
PR_SET_PDEATHSIG = 1
# The longest wait for the end of each process of the session of a stopped command, and the pause between two looks,
# in seconds (the sweep).
SWEEP_S = 5.0
SWEEP_POLL_S = 0.02
# The longest wait for the rest of a group after the end of an interrupted command, and the pause between two looks at
# a group, in seconds (the rest of the group).  A ninja with many jobs under load needs some seconds to stop them.
GROUP_REST_S = 30.0
GROUP_POLL_S = 0.05
# The longest select of the loop of a run, in seconds (an interrupt).
INTERRUPT_POLL_S = 0.5
# The table of live commands: the pid of each child that this module started and did not reap yet, and its lock
# (the reap).  A start registers its child under the lock, and reaped_orphans() reads the children under the lock.
_live: set[int] = set()
_live_lock = _thread.allocate_lock()
# Whether become_subreaper() made this process a subreaper (the reap).
_is_subreaper = False


class Stop:
    """The words of the first signal that stops the group of a command (the time limit)."""

    TERMINATE = "terminate"
    INTERRUPT = "interrupt"


STOP_WORDS = frozenset({Stop.TERMINATE, Stop.INTERRUPT})


class Output:
    """The words of the destination of an output of a command (the streams)."""

    CAPTURE = "capture"
    INHERIT = "inherit"
    DISCARD = "discard"
    MERGE = "merge"
    STREAM = "stream"


STDOUT_WORDS = frozenset({Output.CAPTURE, Output.INHERIT, Output.DISCARD, Output.STREAM})
STDERR_WORDS = frozenset({Output.CAPTURE, Output.INHERIT, Output.DISCARD, Output.MERGE})
KEPT_WORDS = frozenset({Output.CAPTURE, Output.STREAM})


class Command:
    """One command: its words, its time limit, its directory, its environment, its input and its outputs."""

    __slots__ = (
        "argv",
        "timeout_s",
        "cwd",
        "env",
        "stdin",
        "stdout",
        "stderr",
        "grace_s",
        "stop",
        "is_session",
        "descriptors",
    )

    def __init__(self, argv: list[str] | tuple[str, ...], *, timeout_s: float,
                 cwd: str | os.PathLike[str] | None = None, env: dict[str, str] | None = None,
                 stdin: bytes = b"", stdout: str | os.PathLike[str] = Output.CAPTURE,
                 stderr: str | os.PathLike[str] = Output.CAPTURE, grace_s: float = KILL_GRACE_S,
                 stop: str = Stop.TERMINATE, is_session: bool = False, descriptors: tuple[int, ...] = ()) -> None:
        """Hold the parts of one command.

        Args:
            argv: The program and its arguments.  A word can be a path
            timeout_s: The time limit, a finite number of seconds from the start, more than 0
            cwd: The working directory, or None for the directory of this process
            env: The full environment of the command, or None for the environment of this process
            stdin: The bytes of the standard input
            stdout: A word of Output other than MERGE, or a path
            stderr: A word of Output other than STREAM, or a path
            grace_s: The wait between the stop signal and SIGKILL at the limit, in seconds
            stop: A word of Stop: the first signal at the limit and of Running.stop()
            is_session: Start the command in a session of its own, so a stop kills each process of the session
                (the sweep)
            descriptors: The open descriptors of this process that the command keeps, such as a lock (the streams)

        Raises:
            ValueError: If argv is empty, a limit is not permitted, a destination is not permitted, or the stop word
                is not a word of Stop
        """
        words = tuple(os.fspath(word) for word in argv)
        if not words or not all(isinstance(word, str) and word for word in words):
            raise ValueError(f"a command has a program and its arguments as words that are not empty, not {argv!r}")
        if not 0 < timeout_s < float("inf") or not 0 <= grace_s < float("inf"):
            raise ValueError(f"the command {words[0]} needs a finite time limit above 0 and a finite grace, not "
                             f"{timeout_s!r} and {grace_s!r}")
        if not isinstance(stdin, bytes):
            raise ValueError(f"the standard input of the command {words[0]} is bytes, not {type(stdin).__name__}")
        check_destination(words[0], "stdout", stdout, STDOUT_WORDS)
        check_destination(words[0], "stderr", stderr, STDERR_WORDS)
        if stop not in STOP_WORDS:
            raise ValueError(f"the stop word of the command {words[0]} is {stop!r}, and the words are "
                             f"{', '.join(sorted(STOP_WORDS))}")
        self.argv = words
        self.timeout_s = float(timeout_s)
        self.cwd = None if cwd is None else os.fspath(cwd)
        self.env = env
        self.stdin = stdin
        self.stdout = stdout
        self.stderr = stderr
        self.grace_s = float(grace_s)
        self.stop = stop
        self.is_session = is_session
        self.descriptors = descriptors

    def shown(self) -> str:
        """Return the words of the command as one line for a message, with each word that holds a space quoted."""
        return " ".join(repr(word) if " " in word else word for word in self.argv)

    def __repr__(self) -> str:
        """Return the command for a message."""
        return f"Command({self.shown()!r}, timeout_s={self.timeout_s:g})"


class Completed:
    """The result of one command: its exit, its kept outputs, its times, its peak memory and its wait status."""

    __slots__ = ("command", "wait_status", "exit", "stdout", "stderr", "wall_s", "user_s", "system_s", "peak_kb")

    def __init__(self, command: Command, wait_status: int, stdout: bytes, stderr: bytes, wall_s: float,
                 user_s: float, system_s: float, peak_kb: int) -> None:
        """Hold the result of one command, from its raw wait status and its resource use."""
        self.command = command
        self.wait_status = wait_status
        self.exit = os.waitstatus_to_exitcode(wait_status)
        self.stdout = stdout
        self.stderr = stderr
        self.wall_s = wall_s
        self.user_s = user_s
        self.system_s = system_s
        self.peak_kb = peak_kb

    @property
    def out(self) -> str:
        """The captured standard output as text (the streams)."""
        return decoded(self.stdout)

    @property
    def err(self) -> str:
        """The captured standard error as text (the streams)."""
        return decoded(self.stderr)

    @property
    def cpu_s(self) -> float:
        """The user and system CPU time of the command and of each process that it waited for."""
        return self.user_s + self.system_s

    def __repr__(self) -> str:
        """Return the result for a message."""
        return f"Completed({self.command.shown()!r}, exit={self.exit}, wall_s={self.wall_s:.3f})"


class ToolFailed(Exception):
    """A command did not give its result: it cannot start, it ran past its limit, or its exit is not 0."""

    def __init__(self, message: str, command: Command, completed: Completed | None = None) -> None:
        """Hold the message, the command and the result of the command, or None when the command did not end."""
        super().__init__(message)
        self.command = command
        self.completed = completed


class CannotStart(ToolFailed):
    """The program of a command cannot start: it does not exist, it cannot run, or its directory does not exist."""

    def __init__(self, message: str, command: Command, error: OSError) -> None:
        """Hold the message, the command and the error of the operating system."""
        super().__init__(message, command)
        self.error = error


class TimedOut(ToolFailed):
    """A command ran past its time limit.  The module stopped its process group, and completed holds its output."""


def decoded(data: bytes, errors: str = "replace") -> str:
    """Return bytes of an output as text: UTF-8, and \\n for \\r\\n and \\r, as the text mode of subprocess gives it.

    Args:
        data: The bytes
        errors: "replace" gives U+FFFD for a byte that is not UTF-8.  "surrogateescape" keeps each byte, so a path
            in the output still names its file

    Complexity: linear in the size of the data.
    """
    text = data.decode("utf-8", errors)
    return text.replace("\r\n", "\n").replace("\r", "\n") if "\r" in text else text


def environment(overrides: dict[str, str] | None = None) -> dict[str, str]:
    """Return the environment of this process with the overrides, and with no variable of REPOSITORY_VARIABLES.

    Complexity: linear in the size of the environment.
    """
    found = {name: value for name, value in os.environ.items() if name not in REPOSITORY_VARIABLES}
    for name, value in (overrides or {}).items():
        if name not in REPOSITORY_VARIABLES:
            found[name] = value
    return found


def require(completed: Completed) -> Completed:
    """Return the completed run when its exit is 0.

    Raises:
        ToolFailed: If the exit is not 0.  The message gives the command, the exit and the end of the captured stderr
    """
    if completed.exit == 0:
        return completed
    lines = completed.err.strip().splitlines()
    detail = f": {' '.join(line.strip() for line in lines[-3:])}" if lines else ""
    ending = f"ends on the signal {-completed.exit}" if completed.exit < 0 else f"exits with {completed.exit}"
    raise ToolFailed(f"the command `{completed.command.shown()}` {ending}{detail}", completed.command, completed)


def run(command: Command) -> Completed:
    """Start one command, wait for its end, and return its result (the tool run).

    Raises:
        ValueError: If the stdout of the command is Output.STREAM, which only start() reads
        CannotStart: If the program cannot start
        TimedOut: If the command runs past its limit
    """
    if command.stdout == Output.STREAM:
        raise ValueError(f"the command {command.argv[0]} gives its lines to a caller: start it with start()")
    return _started(command).wait()


def start(command: Command) -> "Running":
    """Start one command and return the Running (a long run).

    Raises:
        CannotStart: If the program cannot start, an output file cannot open, or the kernel gives no pidfd
        KeyboardInterrupt: If an interrupt came during the start (an interrupt).  The command ended first
    """
    running = _started(command)
    running.give_signals()
    return running


class HeldSignals:
    """The stop signals that come while a command starts (an interrupt).  Each one waits for give().

    Only the main thread runs the handler of a signal, so a start on a different thread holds nothing.  A signal with
    no handler of Python keeps its action.
    """

    __slots__ = ("_came", "_given", "_held")

    def __init__(self) -> None:
        """Hold nothing.  take() holds the signals, so its caller can give them back when a handler raises in it."""
        self._came: list[tuple[int, FrameType | None]] = []
        self._held: dict[int, Callable[[int, FrameType | None], object]] = {}
        self._given: dict[int, Callable[[int, FrameType | None], object]] = {}

    def take(self) -> None:
        """Put a note in place of the handler of each stop signal.  Complexity: two calls of Python a signal."""
        import signal
        import threading

        if threading.current_thread() is not threading.main_thread():
            return
        for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
            handler = signal.getsignal(number)
            if callable(handler):
                self._held[number] = handler
                signal.signal(number, self._note)

    def _note(self, number: int, frame: FrameType | None) -> None:
        """Keep a signal that came."""
        self._came.append((number, frame))

    def give(self) -> None:
        """Give each handler back, and then run the handler of each signal that came.  A second call does nothing.

        A handler can raise an exception, such as KeyboardInterrupt, also between two steps of this function.  Each
        other handler still goes back and runs, and then the first exception goes on.
        """
        first: BaseException | None = None
        while self._held or self._came:
            try:
                self._give_one()
            except BaseException as error:  # noqa: BLE001 - the first one goes on after the loop
                first = first or error
        if first is not None:
            raise first

    def _give_one(self) -> None:
        """Give one handler back, or run the handler of one signal when each handler is back."""
        import signal

        if self._held:
            number, handler = next(iter(self._held.items()))
            self._given[number] = handler
            signal.signal(number, handler)
            del self._held[number]
        else:
            number, frame = self._came.pop(0)
            self._given[number](number, frame)


def _started(command: Command) -> Running:
    """Start one command, and return the Running, which holds the stop signals until its first step (an interrupt).

    Raises:
        CannotStart: As start()
    """
    held = HeldSignals()
    try:
        held.take()
        return Running(command, _popen_of(command), held)
    except BaseException:
        held.give()
        raise


def _popen_of(command: Command) -> subprocess.Popen[bytes]:
    """Start the program of a command, and put its pid into the table of live commands.

    Raises:
        CannotStart: If the program cannot start, or an output file cannot open
    """
    import subprocess

    opened: list[int] = []
    try:
        targets = {Output.CAPTURE: subprocess.PIPE, Output.STREAM: subprocess.PIPE, Output.INHERIT: None,
                   Output.DISCARD: subprocess.DEVNULL, Output.MERGE: subprocess.STDOUT}
        stdout = file_target(command.stdout, opened) if isinstance(command.stdout, os.PathLike) else targets[
            command.stdout]
        stderr = file_target(command.stderr, opened) if isinstance(command.stderr, os.PathLike) else targets[
            command.stderr]
        with _live_lock:
            popen = subprocess.Popen(command.argv, cwd=command.cwd, env=child_environment(command.env),
                                     stdin=subprocess.PIPE if command.stdin else subprocess.DEVNULL, stdout=stdout,
                                     stderr=stderr, process_group=None if command.is_session else 0,
                                     start_new_session=command.is_session, pass_fds=command.descriptors)
            _live.add(popen.pid)
    except OSError as error:
        where = f" in {command.cwd}" if command.cwd else ""
        raise CannotStart(f"the command `{command.shown()}` cannot start{where}: {error}", command, error) from error
    finally:
        for descriptor in opened:
            os.close(descriptor)
    return popen


class Running:
    """A started command: its pid, its pipes, its time limit and the lines that it gave (a long run)."""

    __slots__ = ("command", "pid", "leftovers", "survivors", "_popen", "_started", "_deadline", "_pidfd",
                 "_selector", "_has_exited", "_reads", "_chunks", "_stdout_fd", "_stderr_fd", "_input",
                 "_input_offset", "_lines", "_next_line", "_tail", "_phase", "_phase_at", "_completed", "_timed_out",
                 "_was_interrupted", "_is_swept", "_exited_at", "_held")

    def __init__(self, command: Command, popen: "subprocess.Popen[bytes]", held: HeldSignals) -> None:
        """Watch a command that subprocess started: its pidfd, its pipes and its limit.

        The first step of the loop gives the signals of `held`.

        Raises:
            CannotStart: If the kernel gives no pidfd for the command (Linux 5.3)
        """
        import selectors

        self.command = command
        self.pid = popen.pid
        self._held = held
        self.leftovers: tuple[str, ...] = ()
        self.survivors: tuple[str, ...] = ()
        self._is_swept = False
        self._popen = popen
        self._started = time.monotonic()
        self._deadline = self._started + command.timeout_s
        self._has_exited = False
        self._exited_at = 0.0
        self._phase = RUNNING
        self._phase_at = 0.0
        self._completed: Completed | None = None
        self._timed_out = False
        self._was_interrupted = False
        self._reads: set[int] = set()
        self._chunks: dict[int, list[bytes]] = {}
        self._stdout_fd = popen.stdout.fileno() if popen.stdout is not None else -1
        self._stderr_fd = popen.stderr.fileno() if popen.stderr is not None else -1
        self._lines: list[str] = []
        self._next_line = 0
        self._tail = b""
        self._input = command.stdin
        self._input_offset = 0
        self._selector = selectors.DefaultSelector()
        try:
            self._pidfd = os.pidfd_open(self.pid)
        except OSError as error:
            self._pidfd = -1
            self._kill_now()
            raise CannotStart(f"the kernel gives no pidfd for the command `{command.shown()}` (Linux 5.3 gives "
                              f"one): {error}", command, error) from error
        # The pipes join the selector only after the pidfd, so the failure above closes no pipe that it registered.
        self._selector.register(self._pidfd, selectors.EVENT_READ)
        for stream in (popen.stdout, popen.stderr):
            if stream is not None:
                descriptor = stream.fileno()
                os.set_blocking(descriptor, False)
                self._reads.add(descriptor)
                self._chunks[descriptor] = []
                self._selector.register(descriptor, selectors.EVENT_READ)
        if popen.stdin is not None:
            os.set_blocking(popen.stdin.fileno(), False)
            self._selector.register(popen.stdin.fileno(), selectors.EVENT_WRITE)

    def __iter__(self) -> "Running":
        """Return the Running itself: a loop over it gives the lines of the standard output.

        Raises:
            ValueError: If the stdout of the command is not Output.STREAM
        """
        if self.command.stdout != Output.STREAM:
            raise ValueError(f"the command {self.command.argv[0]} gives no lines: its stdout is not Output.STREAM")
        return self

    def __next__(self) -> str:
        """Return the next line of the standard output, with its \\n, or stop at the end of the output.

        Raises:
            TimedOut: If the command runs past its limit

        Complexity: constant for each line.  The loop clears the list of lines only when it gave each line.
        """
        while self._next_line >= len(self._lines) and self._stdout_fd in self._reads:
            self._lines.clear()
            self._next_line = 0
            self._advance()
        if self._next_line < len(self._lines):
            self._next_line += 1
            return self._lines[self._next_line - 1]
        if self._timed_out or self._was_interrupted:
            self.wait()
        raise StopIteration

    def wait(self) -> Completed:
        """Wait for the end of the command and of its outputs, and return its result.

        Raises:
            KeyboardInterrupt: If an interrupt came in the wait (an interrupt).  The command ended first
            TimedOut: If the command runs past its limit
        """
        while self._completed is None:
            self._advance()
        return self._result(self._completed)

    def poll(self, within_s: float) -> Completed | None:
        """Do the loop for at most within_s seconds, and return the result when the command ended, else None (a long run).

        Raises:
            KeyboardInterrupt: If an interrupt came in the loop (an interrupt).  The command ended first
            TimedOut: If the command runs longer than its limit
        """
        until = time.monotonic() + within_s
        while self._completed is None and time.monotonic() < until:
            self._advance(until)
        return None if self._completed is None else self._result(self._completed)

    def give_signals(self) -> None:
        """Give the stop signals that came during the start (an interrupt).

        Raises:
            KeyboardInterrupt: If an interrupt came during the start.  The command ended first
        """
        self._advance(time.monotonic())
        if self._was_interrupted:
            self.wait()

    def _result(self, completed: Completed) -> Completed:
        """Return the result of a command that ended, or raise the interrupt or the limit of its loop."""
        if self._was_interrupted:
            raise KeyboardInterrupt
        if self._timed_out:
            first = "SIGINT" if self.command.stop == Stop.INTERRUPT else "SIGTERM"
            raise TimedOut(f"the command `{self.command.shown()}` ran past its limit of {self.command.timeout_s:g} s, "
                           f"so its process group got {first} and then SIGKILL", self.command, completed)
        return completed

    def stop(self) -> Completed:
        """Stop the process group of the command now, as the limit does, and return the result of the command.

        The group gets the stop signal of the command, and SIGKILL when it does not end after grace_s.
        """
        if self._completed is None and self._phase == RUNNING:
            self._signal_group(TERMINATED)
        while self._completed is None:
            self._advance()
        return self._completed

    def _advance(self, until: float | None = None) -> None:
        """Do one step of the loop, which waits at most until the monotonic time `until` when it is given.

        The first KeyboardInterrupt sends SIGINT to the group, and the loop
        goes on (an interrupt).  A second one, an interrupt after the limit,
        or another exception sends SIGKILL to the group, and then it goes on.
        """
        try:
            self._held.give()
            self._step(until)
        except KeyboardInterrupt:
            if self._completed is not None:
                raise
            if self._was_interrupted or self._phase != RUNNING:
                self._kill_now()
                raise
            self._was_interrupted = True
            self._signal_interrupt()
        except BaseException:
            if self._completed is None:
                self._kill_now()
            raise

    def _step(self, until: float | None = None) -> None:
        """Send the signal that the time asks for, then do one select and handle each ready pipe and the end.

        The select waits at most until the monotonic time `until` when it is given.
        """
        now = time.monotonic()
        if self._phase == RUNNING and now >= self._deadline:
            self._timed_out = True
            self._signal_group(TERMINATED)
        elif self._phase == TERMINATED and now >= self._phase_at + self.command.grace_s:
            self._signal_group(KILLED)
        elif self._phase == KILLED and self._reads and now >= self._phase_at + DRAIN_S:
            self._close_reads()
        if self._has_exited and not self._reads:
            if self._waits_for_group(now):
                self._close_input()
                self._selector.select(GROUP_POLL_S if until is None else max(0.0, min(GROUP_POLL_S, until - now)))
                return
            self._finish()
            return
        if self._phase == RUNNING:
            wait_s: float | None = self._deadline - now
        elif self._phase == TERMINATED:
            wait_s = self._phase_at + self.command.grace_s - now
        else:
            wait_s = self._phase_at + DRAIN_S - now if self._reads else None
        if until is not None:
            wait_s = until - now if wait_s is None else min(wait_s, until - now)
        wait_s = INTERRUPT_POLL_S if wait_s is None else min(wait_s, INTERRUPT_POLL_S)
        for key, _events in self._selector.select(max(0.0, wait_s)):
            if key.fd == self._pidfd:
                self._has_exited = True
                self._exited_at = time.monotonic()
                self._selector.unregister(key.fd)
                self._sweep()
            elif key.fd in self._reads:
                self._read(key.fd)
            else:
                self._write()

    def _waits_for_group(self, now: float) -> bool:
        """Tell if a stopped command that ended has to wait for a live process of its group (the rest of the group).

        The function sends SIGKILL to the group of an interrupted command GROUP_REST_S after the end of the command.
        The command is a zombie until the reap, so its pid still names the group.  Complexity: one read of the stat of
        each process of the host, and nothing for a command that no signal of this module stopped.
        """
        if self.command.is_session or (self._phase == RUNNING and not self._was_interrupted):
            return False
        if self._phase == KILLED and now >= self._phase_at + DRAIN_S:
            return False
        if not is_group_alive(self.pid):
            return False
        if self._phase == RUNNING and now >= self._exited_at + GROUP_REST_S:
            self._signal_group(KILLED)
        return True

    def _read(self, descriptor: int) -> None:
        """Read one chunk of an output pipe, and close the pipe at its end."""
        try:
            chunk = os.read(descriptor, READ_CHUNK)
        except BlockingIOError:
            return
        if not chunk:
            self._close_read(descriptor)
        elif descriptor == self._stdout_fd and self.command.stdout == Output.STREAM:
            lines = (self._tail + chunk).split(b"\n")
            self._tail = lines.pop()
            self._lines.extend(decoded(line) + "\n" for line in lines)
        else:
            self._chunks[descriptor].append(chunk)

    def _write(self) -> None:
        """Write one chunk of the standard input, and close the pipe after the last byte or when the command closed it."""
        stdin = self._popen.stdin
        if stdin is None:
            return
        try:
            written = os.write(stdin.fileno(), self._input[self._input_offset:self._input_offset + STDIN_CHUNK])
        except BlockingIOError:
            return
        except BrokenPipeError:
            written = len(self._input)
        self._input_offset += written
        if self._input_offset >= len(self._input):
            self._close_input()

    def _unregister(self, descriptor: int) -> None:
        """Remove a descriptor from the selector, when the selector holds it."""
        if descriptor in self._selector.get_map():
            self._selector.unregister(descriptor)

    def _close_input(self) -> None:
        """Close the pipe of the standard input."""
        stdin = self._popen.stdin
        if stdin is not None and not stdin.closed:
            self._unregister(stdin.fileno())
            try:
                stdin.close()
            except BrokenPipeError:
                pass

    def _close_read(self, descriptor: int) -> None:
        """Close one output pipe, and give the last line of a stream that has no \\n."""
        self._unregister(descriptor)
        self._reads.discard(descriptor)
        if descriptor == self._stdout_fd and self._tail:
            self._lines.append(decoded(self._tail))
            self._tail = b""
        for stream in (self._popen.stdout, self._popen.stderr):
            if stream is not None and not stream.closed and stream.fileno() == descriptor:
                stream.close()

    def _close_reads(self) -> None:
        """Close each output pipe that is open: a process that left the group can keep one open after SIGKILL."""
        for descriptor in sorted(self._reads):
            self._close_read(descriptor)

    def _signal_group(self, phase: int) -> None:
        """Send the stop signal (phase TERMINATED) or SIGKILL (phase KILLED) to the process group of the command."""
        import signal

        self._phase = phase
        self._phase_at = time.monotonic()
        stop_signal = signal.SIGINT if self.command.stop == Stop.INTERRUPT else signal.SIGTERM
        try:
            os.killpg(self.pid, stop_signal if phase == TERMINATED else signal.SIGKILL)
        except ProcessLookupError:
            pass

    def _signal_interrupt(self) -> None:
        """Send SIGINT to the process group of the command, as a terminal does to its foreground group."""
        import signal

        try:
            os.killpg(self.pid, signal.SIGINT)
        except ProcessLookupError:
            pass

    def _kill_now(self) -> None:
        """Send SIGKILL to the group, close each pipe, and reap the command."""
        self._signal_group(KILLED)
        self._close_reads()
        self._close_input()
        self._finish()

    def _sweep(self) -> None:
        """Sweep the session of a command of its own session one time, after the end of the command (the sweep).

        A process that the command left can hold an output pipe open, so the loop sweeps at the end of the command,
        and the pipes then close.
        """
        if not self.command.is_session or self._is_swept:
            return
        self._is_swept = True
        self.leftovers, self.survivors = swept_session(self.pid)

    def _finish(self) -> None:
        """Close the input, sweep the session, reap the command, close the pipes, the selector and the pidfd, and make
        the result.

        The sweep of a command of its own session runs before the reap.  The command is then a zombie that holds its
        pid, so no new process can take the number of the session (the sweep).  After the reap, the command leaves the
        table of live commands, and a subreaper reaps each ended orphan (the reap).
        """
        self._close_input()
        self._sweep()
        _pid, wait_status, usage = os.wait4(self.pid, 0)
        with _live_lock:
            _live.discard(self.pid)
        reaped_orphans()
        wall_s = time.monotonic() - self._started
        self._popen.returncode = os.waitstatus_to_exitcode(wait_status)
        for stream in (self._popen.stdout, self._popen.stderr):
            if stream is not None and not stream.closed:
                stream.close()
        self._selector.close()
        if self._pidfd >= 0:
            os.close(self._pidfd)
        stdout = b"".join(self._chunks.get(self._stdout_fd, ()))
        if self.command.stdout == Output.STREAM:
            stdout = "".join(self._lines[self._next_line:]).encode() + self._tail
        stderr = b"".join(self._chunks.get(self._stderr_fd, ()))
        self._completed = Completed(self.command, wait_status, stdout, stderr, wall_s, usage.ru_utime, usage.ru_stime,
                                    usage.ru_maxrss)


class Forked:
    """The end of one action of forked(): its status and the bytes of its two standard streams (a forked group).

    The status is the ExitCode of the action, ExitCode.TOOL_FAILED after an exception, or minus the number of the
    signal that ended its child.
    """

    __slots__ = ("output", "status")

    def __init__(self, status: int, output: bytes) -> None:
        """Keep the status and the output of one action."""
        self.status = status
        self.output = output

    def __repr__(self) -> str:
        """Show the status and the length of the output."""
        return f"Forked(status={self.status}, output={len(self.output)} bytes)"


class ForkedChild:
    """One action in a forked child that runs beside its caller (a forked group).  The caller calls end() or stop()."""

    __slots__ = ("_output", "_pid", "_pidfd")

    def __init__(self, action: Callable[[], int]) -> None:
        """Start the child.

        Raises:
            ValueError: If the process has more than one thread
            OSError: If the fork, the pidfd or the memory file cannot be made
        """
        import sys
        import threading

        if threading.active_count() > 1:
            raise ValueError(f"a fork needs a process of one thread, and this process has {threading.active_count()}")
        parent = os.getpid()

        def attached() -> int:
            """Tie the life of the child to its caller, and run the action."""
            end_with_parent(parent)
            return action()

        self._pid, self._pidfd, self._output = _fork_action(attached, sys.stdout, sys.stderr)

    def end(self) -> Forked:
        """Wait for the end of the child, and return its status and its output."""
        return _reaped(self._pid, self._pidfd, self._output)

    def stop(self) -> None:
        """End the child and each of its descendants with SIGKILL, and reap the child.

        A command of the child has a group of its own, so it would go on without the child.  The child gets SIGSTOP
        first, so it starts no command after the look at its descendants.
        """
        import contextlib
        import signal

        os.kill(self._pid, signal.SIGSTOP)
        for pid in (self._pid, *descendant_pids(self._pid)):
            with contextlib.suppress(ProcessLookupError):
                os.kill(pid, signal.SIGKILL)
        _reaped(self._pid, self._pidfd, self._output)


def forked[SlotT](actions: Sequence[Callable[[], int]], slots: SlotPool[SlotT]) -> list[Forked]:
    """Run each action in a child process of its own on a free slot, and return each end in sequence (a forked group).

    Complexity: one fork and one wait for each action, and one poll(2) for each start or end of a child.

    Raises:
        ValueError: If the process has more than one thread
        OSError: If a fork, a pidfd or a memory file cannot be made
    """
    import select
    import signal
    import sys
    import threading

    if threading.active_count() > 1:
        raise ValueError(f"forked() needs a process of one thread, and this process has {threading.active_count()}")
    ends: list[Forked | None] = [None] * len(actions)
    running: dict[int, tuple[int, int, SlotT, int]] = {}
    next_action = 0
    try:
        while next_action < len(actions) or running:
            while next_action < len(actions):
                slot = slots.try_take()
                if slot is None:
                    break
                try:
                    pid, pidfd, output = _fork_action(actions[next_action], sys.stdout, sys.stderr)
                except BaseException:
                    slots.give(slot)
                    raise
                running[pidfd] = (pid, next_action, slot, output)
                next_action += 1
            poller = select.poll()
            for descriptor in running:
                poller.register(descriptor, select.POLLIN)
            if next_action < len(actions):
                poller.register(slots.fileno(), select.POLLIN)
            for descriptor, _ in poller.poll():
                if descriptor not in running:
                    continue
                pid, index, slot, output = running.pop(descriptor)
                ends[index] = _reaped(pid, descriptor, output)
                slots.give(slot)
    finally:
        for descriptor, (pid, _, slot, output) in running.items():
            os.kill(pid, signal.SIGKILL)
            _reaped(pid, descriptor, output)
            slots.give(slot)
    return [end for end in ends if end is not None]


def _fork_action(action: Callable[[], int], *streams: object) -> tuple[int, int, int]:
    """Fork one child that runs an action into a memory file, and return its pid, its pidfd and the file (a forked group).

    The child joins the table of live commands under its lock (the reap).
    """
    global _live_lock, _is_subreaper
    for stream in streams:
        flush = getattr(stream, "flush", None)
        if flush is not None:
            flush()
    output = os.memfd_create("forked-action", os.MFD_CLOEXEC)
    with _live_lock:
        try:
            pid = os.fork()
        except OSError:
            os.close(output)
            raise
        if pid == 0:
            # The child holds a copy of the held lock and of the table of its parent, so it takes new ones.
            _live_lock = _thread.allocate_lock()
            _live.clear()
            _is_subreaper = False
            _run_child(action, output)
        _live.add(pid)
    try:
        pidfd = os.pidfd_open(pid)
    except OSError:
        os.kill(pid, 9)
        os.waitpid(pid, 0)
        with _live_lock:
            _live.discard(pid)
        os.close(output)
        raise
    return pid, pidfd, output


def _run_child(action: Callable[[], int], output: int) -> None:
    """Run an action in a forked child with its two streams in a memory file, and end the child (a forked group).

    An action that raises, or that returns a status that is not a member of ExitCode, writes its traceback.  The child
    then ends with ExitCode.TOOL_FAILED.  The exception goes on to the finally block, which ends the child.
    """
    import contextlib
    import io
    import sys
    import traceback

    from assay.core.exit import ExitCode

    status = ExitCode.TOOL_FAILED
    try:
        os.dup2(output, 1)
        os.dup2(output, 2)
        # The streams of the parent can be objects in memory, such as a StringIO of contextlib.redirect_stdout.  New
        # streams on the two descriptors write each line into the memory file with no wait.  The lines then stay in
        # sequence with the writes of the children of the action.
        for descriptor, name in ((1, "stdout"), (2, "stderr")):
            raw = io.FileIO(descriptor, "w", closefd=False)
            setattr(sys, name, io.TextIOWrapper(raw, encoding="utf-8", errors="replace", line_buffering=True))
        status = ExitCode(action())
    except BaseException:
        traceback.print_exc()
        status = ExitCode.TOOL_FAILED
        raise
    finally:
        if "assay.core.calls" in sys.modules:
            from assay.core import calls

            calls.finish()
        for stream in (sys.stdout, sys.stderr):
            with contextlib.suppress(OSError, ValueError):
                stream.flush()
        os._exit(ExitCode(status))


def _reaped(pid: int, pidfd: int, output: int) -> Forked:
    """Wait for one child, close its pidfd, and return its status and the bytes of its memory file (a forked group)."""
    _, wait_status = os.waitpid(pid, 0)
    with _live_lock:
        _live.discard(pid)
    os.close(pidfd)
    try:
        os.lseek(output, 0, os.SEEK_SET)
        chunks: list[bytes] = []
        while chunk := os.read(output, READ_CHUNK):
            chunks.append(chunk)
    finally:
        os.close(output)
    return Forked(os.waitstatus_to_exitcode(wait_status), b"".join(chunks))


def become_subreaper() -> None:
    """Make this process the reaper of each orphan of its descendants with prctl(2), PR_SET_CHILD_SUBREAPER (the sweep).

    A call again changes nothing.

    Raises:
        OSError: If the kernel refuses the option
    """
    import ctypes

    global _is_subreaper
    library = ctypes.CDLL(None, use_errno=True)
    if library.prctl(ctypes.c_int(PR_SET_CHILD_SUBREAPER), ctypes.c_ulong(1), ctypes.c_ulong(0), ctypes.c_ulong(0),
                     ctypes.c_ulong(0)) != 0:
        error = ctypes.get_errno()
        raise OSError(error, f"prctl(PR_SET_CHILD_SUBREAPER) fails: {os.strerror(error)}")
    _is_subreaper = True


def end_with_parent(parent: int) -> None:
    """In a forked child: let the kernel send SIGKILL to this process when `parent`, its caller, ends.

    A caller that ended before the call sent no signal, so the child then ends at once.

    Raises:
        OSError: If the kernel refuses the option
    """
    import ctypes

    from assay.core.exit import ExitCode

    library = ctypes.CDLL(None, use_errno=True)
    if library.prctl(ctypes.c_int(PR_SET_PDEATHSIG), ctypes.c_ulong(9), ctypes.c_ulong(0), ctypes.c_ulong(0),
                     ctypes.c_ulong(0)) != 0:
        error = ctypes.get_errno()
        raise OSError(error, f"prctl(PR_SET_PDEATHSIG) fails: {os.strerror(error)}")
    if os.getppid() != parent:
        os._exit(ExitCode.TOOL_FAILED)


def child_pids(pid: int | None = None) -> list[int]:
    """Return the pid of each child of a process, or of this process, from the children of each of its threads in /proc.

    A process that ends during the read has no children (the reap).  Complexity: one read for each thread of the
    process.
    """
    tasks = f"/proc/{'self' if pid is None else pid}/task"
    found: list[int] = []
    try:
        threads = os.listdir(tasks)
    except OSError:
        return found
    for thread in threads:
        try:
            with open(f"{tasks}/{thread}/children", "rb") as handle:
                found.extend(int(word) for word in handle.read().split())
        except OSError:
            continue
    return found


def descendant_pids(ancestor: int | None = None) -> list[int]:
    """Return the pid of each descendant of a process, or of this process, from the children in /proc, depth first.

    Complexity: one read for each thread of each descendant.  The read touches no other process of the host, so a
    traced test, whose tracer stops each open, pays only for its own tree.
    """
    found: list[int] = []
    waiting = child_pids(ancestor)
    while waiting:
        pid = waiting.pop()
        found.append(pid)
        waiting.extend(child_pids(pid))
    return found


def reaped_orphans() -> list[int]:
    """Reap each ended child of a subreaper that no live command of this module holds, and return their pids.

    A process that is no subreaper reaps nothing, because a different part of it can wait for a child of its own.  The
    function holds the lock of the table of live commands, so no start registers a child while it reads the children.
    It reads the children again until a look reaps nothing (the reap).  Complexity: one read of the children of each
    thread for each look.
    """
    if not _is_subreaper:
        return []
    reaped: list[int] = []
    with _live_lock:
        while True:
            count = len(reaped)
            for pid in child_pids():
                if pid in _live:
                    continue
                try:
                    ended, _status = os.waitpid(pid, os.WNOHANG)
                except ChildProcessError:
                    continue
                if ended == pid:
                    reaped.append(pid)
            if len(reaped) == count:
                return reaped


def session_members(session: int) -> list[tuple[int, str, int]]:
    """Return the pid, the state and the parent pid of each descendant of this process in a session (the sweep).

    The sweep reads only the descendants of this process.  In a subreaper, each orphan of a command stays a
    descendant, so each process of the session of a command is in reach.  A process that ends during the read is not
    in the list.  Complexity: one read of the stat and the children of each descendant.
    """
    found: list[tuple[int, str, int]] = []
    for pid in descendant_pids():
        try:
            with open(f"/proc/{pid}/stat", "rb") as handle:
                data = handle.read()
        except OSError:
            continue
        # The fields after the name in parentheses: the state, the parent, the group and the session.
        fields = data[data.rindex(b")") + 2:].split()
        if int(fields[3]) == session:
            found.append((pid, fields[0].decode("ascii"), int(fields[1])))
    return found


def is_group_alive(group: int) -> bool:
    """Tell if a process of a process group other than its leader is alive (the rest of the group).

    An orphan of a command is no descendant of this process when this process is no subreaper.  So the function asks the
    kernel for the group of each process of the host.  A process that ends during the look is not alive.  Complexity:
    one getpgid(2) for each process of the host, and one read of the stat of each member of the group.
    """
    for entry in os.listdir("/proc"):
        if not entry.isdigit() or int(entry) == group:
            continue
        try:
            if os.getpgid(int(entry)) != group:
                continue
            with open(f"/proc/{entry}/stat", "rb") as handle:
                data = handle.read()
        except OSError:
            continue
        # The fields after the name in parentheses: the state, the parent and the group.
        fields = data[data.rindex(b")") + 2:].split()
        if int(fields[2]) == group and fields[0] not in (b"Z", b"X"):
            return True
    return False


def process_name(pid: int) -> str:
    """Return the pid and the words of the command line of a process for a message, or the pid alone.

    The command line is empty for a moment in the start of a program (execve), and for a zombie.  The name of the
    program then stands for it.
    """
    try:
        with open(f"/proc/{pid}/cmdline", "rb") as handle:
            words = handle.read().rstrip(b"\0").replace(b"\0", b" ")
        if not words:
            with open(f"/proc/{pid}/comm", "rb") as handle:
                words = handle.read().rstrip(b"\n")
    except OSError:
        return str(pid)
    return f"{pid} ({decoded(words)[:120]})"


def swept_session(session: int) -> tuple[tuple[str, ...], tuple[str, ...]]:
    """Kill each live process of a session, and reap each ended one that is a child of this process (the sweep).

    The leader of the session is the command, which the caller reaps.  It stays out of the sweep.  A process that left
    the session with setsid(2) is out of the reach of the sweep.  The sweep sends SIGKILL to each live process of the
    session, and it looks again each SWEEP_POLL_S seconds for at most SWEEP_S seconds.  A child of this process that
    ends gets its reap: an orphan of the session is such a child when this process is a subreaper
    (become_subreaper()).  No live command of this module is in the session, because each such command is the leader
    of its own session or in the session of this process.

    Returns:
        The name of each process that was alive at the first look, which the command left, and the name of each
        process that stays alive at the end of the wait

    Complexity: one read of the processes of the host for each look.
    """
    import signal

    deadline = time.monotonic() + SWEEP_S
    own = os.getpid()
    left: tuple[str, ...] | None = None
    while True:
        alive: list[int] = []
        for pid, state, parent in session_members(session):
            if pid == session:
                continue
            if state in ("Z", "X"):
                if parent == own:
                    try:
                        os.waitpid(pid, os.WNOHANG)
                    except ChildProcessError:
                        pass
                continue
            alive.append(pid)
        if left is None:
            left = tuple(process_name(pid) for pid in alive)
        if not alive:
            return left, ()
        if time.monotonic() >= deadline:
            return left, tuple(process_name(pid) for pid in alive)
        for pid in alive:
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        time.sleep(SWEEP_POLL_S)


def check_destination(program: str, name: str, value: object, words: frozenset[str]) -> None:
    """Refuse a destination of an output that is not a permitted word and not a path.

    Raises:
        ValueError: If the destination is not permitted
    """
    if (isinstance(value, str) and value in words) or isinstance(value, os.PathLike):
        return
    raise ValueError(f"the {name} of the command {program} is {value!r}: give one of {sorted(words)} or a path")


def file_target(path: os.PathLike[str], opened: list[int]) -> int:
    """Open a new file at a path for one output, and return its descriptor.  start() closes it after the start."""
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC | os.O_CLOEXEC, 0o644)
    opened.append(descriptor)
    return descriptor


def child_environment(env: dict[str, str] | None) -> dict[str, str]:
    """Return the environment of a child: the mapping or environment(), with no variable of REPOSITORY_VARIABLES."""
    if env is None:
        return environment()
    return {name: value for name, value in env.items() if name not in REPOSITORY_VARIABLES}


def main(argv: list[str]) -> int:
    """Print DEFAULT_JOBS for cmake/JobPools.cmake (`loop jobs`, the job count).

    Returns:
        0, or 2 when the call gives an argument
    """
    import sys

    if argv:
        print("usage: loop jobs", file=sys.stderr)
        return 2
    print(DEFAULT_JOBS)
    return 0
