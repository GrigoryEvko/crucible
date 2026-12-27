"""The test of the jobserver of a heavy step (assay.core.jobserver).

`guard selftest tests.core.test_jobserver` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The cases make a jobserver, and hold the value of MAKEFLAGS, the tokens of
the FIFO and the implicit slot.  Threads with more jobs than the tokens must
run at most the jobs of the server at one time.  A wait with a stop event
must end when the event is set.  The FIFO must go at the end of the block,
also after an exception.  A child process must take a token through
MAKEFLAGS and give it back.  The valve of a server with fewer tokens than
its jobs must count, add and pull only the idle tokens.  The slots of a
process must come from the jobserver of a test, for a block and for the
forked children of a list of items.
"""

import contextlib
import errno
import os
import select
import signal
import sys
import tempfile
import threading
import time
from collections.abc import Iterator
from pathlib import Path
from unittest import mock

from assay.core import jobserver, lending, paths, proc, scratch, testing
from assay.core import meter as cost_meter

# The jobs of the server of the cases, the workers that share them, and the time of one job, in seconds.
JOBS = 3
WORKERS = 12
JOB_S = 0.05
# The wait before the stop event of a case is set, in seconds.
STOP_AFTER_S = 0.3
# A child that takes two slots through MAKEFLAGS: its implicit slot and one token.  It gives them back and exits 0.
CHILD = """import os, sys
sys.path.insert(0, sys.argv[1])
from assay.core import jobserver
with jobserver.client_of(os.environ) as client:
    first, second = client.take(), client.take()
    print("implicit" if first.is_implicit else "token", "token" if not second.is_implicit else "implicit")
    client.give(second)
    client.give(first)
"""


def protocol_cases(expect: testing.Expect) -> None:
    """Hold MAKEFLAGS, the tokens of the FIFO, the implicit slot and a wait that a stop event ends."""
    with jobserver.serving(JOBS) as server, jobserver.connected(server.path) as client:
        expect(
            f"the server gives MAKEFLAGS with -j and the FIFO of the block: {server.makeflags}",
            server.makeflags == f"-j{JOBS} --jobserver-auth=fifo:{server.path}" and server.path.exists(),
        )
        slots = [client.take() for _ in range(JOBS)]
        expect(
            "the first slot of a client is its implicit slot, and the FIFO holds one token less than the jobs",
            [slot is not None and slot.is_implicit for slot in slots] == [True] + [False] * (JOBS - 1),
        )
        stop = threading.Event()
        timer = threading.Timer(STOP_AFTER_S, stop.set)
        started = time.monotonic()
        timer.start()
        late = client.take(stop)
        waited_s = time.monotonic() - started
        timer.join()
        expect(
            f"with each slot held, a wait with a stop event ends with no slot when the event is set: {waited_s:.2f} s",
            late is None and STOP_AFTER_S <= waited_s < STOP_AFTER_S + 5.0,
        )
        for slot in slots:
            if slot is not None:
                client.give(slot)
        again = [client.take() for _ in range(JOBS)]
        expect(
            "each slot that a client gives back can be taken again",
            all(slot is not None for slot in again) and client.take(stop) is None,
        )
        for slot in again:
            if slot is not None:
                client.give(slot)


def try_take_cases(expect: testing.Expect) -> None:
    """Hold a take that does not wait, and the descriptor of the FIFO for select(2) (the client)."""
    with jobserver.serving(2) as server, jobserver.connected(server.path) as client:
        first, second = client.try_take(), client.try_take()
        started = time.monotonic()
        third = client.try_take()
        waited_s = time.monotonic() - started
        expect(
            f"try_take gives the implicit slot, then a token, then None at once with each slot held: {waited_s:.3f} s",
            first is not None
            and first.is_implicit
            and second is not None
            and not second.is_implicit
            and third is None
            and waited_s < 1.0,
        )
        empty, _, _ = select.select([client.fileno()], [], [], 0)
        if second is not None:
            client.give(second)
        full, _, _ = select.select([client.fileno()], [], [], 0)
        expect(
            "select(2) calls the descriptor of the FIFO readable only when the FIFO holds a token",
            not empty and full == [client.fileno()],
        )
        again = client.try_take()
        expect(
            "a token that a client gives back can be taken again at once", again is not None and not again.is_implicit
        )
        for slot in (again, first):
            if slot is not None:
                client.give(slot)


def bound_cases(expect: testing.Expect) -> None:
    """Hold the bound: workers with more jobs than the slots run at most the jobs of the server at one time."""
    with jobserver.serving(JOBS) as server, jobserver.connected(server.path) as client:
        lock = threading.Lock()
        running = 0
        peak = 0

        def work() -> None:
            """Hold one slot for one job, and keep the peak of the jobs at one time."""
            nonlocal running, peak
            with client.held() as is_held:
                if not is_held:
                    return
                with lock:
                    running += 1
                    peak = max(peak, running)
                time.sleep(JOB_S)
                with lock:
                    running -= 1

        threads = [threading.Thread(target=work) for _ in range(WORKERS)]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        expect(
            f"{WORKERS} workers on a server of {JOBS} jobs run at most {JOBS} jobs at one time: the peak is {peak}",
            1 <= peak <= JOBS and running == 0,
        )


def removal_cases(expect: testing.Expect) -> None:
    """Hold the end of a server: its FIFO and its directory go at the end, also after an exception."""
    with jobserver.serving(1) as server:
        kept = server.path
        expect("a server of one job holds no token, and its FIFO exists in the block", kept.exists())
    expect("the FIFO and its directory go at the end of the block", not kept.exists() and not kept.parent.exists())

    class Planted(Exception):
        """The exception of the block of the case."""

    gone = Path()
    try:
        with jobserver.serving(2) as server:
            gone = server.path
            raise Planted
    except Planted:
        pass
    expect(
        "the FIFO and its directory go after an exception in the block",
        gone != Path() and not gone.exists() and not gone.parent.exists(),
    )
    try:
        with jobserver.serving(0):
            pass
        refused = False
    except ValueError:
        refused = True
    expect("a server of no job is refused", refused)


def environment_cases(expect: testing.Expect) -> None:
    """Hold the FIFO of MAKEFLAGS: no variable, no FIFO, the last word, and a FIFO that is not there."""
    expect(
        "an environment with no MAKEFLAGS, with no --jobserver-auth, or with two descriptors names no FIFO",
        jobserver.client_path({}) is None
        and jobserver.client_path({"MAKEFLAGS": "-j8"}) is None
        and jobserver.client_path({"MAKEFLAGS": "-j8 --jobserver-auth=3,4"}) is None,
    )
    expect(
        "the last --jobserver-auth of MAKEFLAGS names the FIFO",
        jobserver.client_path({"MAKEFLAGS": "-j8 --jobserver-auth=fifo:/a --jobserver-auth=fifo:/b"}) == Path("/b"),
    )
    with jobserver.client_of({}) as client:
        expect("an environment with no FIFO gives no client", client is None)
    try:
        with jobserver.client_of({"MAKEFLAGS": "-j2 --jobserver-auth=fifo:/nonexistent/jobs.fifo"}):
            pass
        problem = ""
    except jobserver.JobserverError as error:
        problem = str(error)
    expect(f"a FIFO that is not there gives an error that names it: {problem}", "/nonexistent/jobs.fifo" in problem)


def child_cases(expect: testing.Expect) -> None:
    """Hold a child process that takes a token through MAKEFLAGS and gives it back."""
    utils = str(paths.REPO_ROOT / "utils")
    with jobserver.serving(2) as server:
        command = proc.Command(
            [sys.executable, "-S", "-B", "-c", CHILD, utils],
            timeout_s=proc.QUICK_S,
            env=proc.environment({jobserver.VARIABLE: server.makeflags}),
        )
        completed = proc.run(command)
        with jobserver.connected(server.path) as client:
            stop = threading.Event()
            stop.set()
            mine, token = client.take(), client.take()
            late = client.take(stop)
        expect(
            f"a child takes its implicit slot and the token of MAKEFLAGS, and the token comes back: "
            f"{completed.out.strip()!r}",
            completed.exit == 0
            and completed.out.split() == ["implicit", "token"]
            and mine is not None
            and mine.is_implicit
            and token is not None
            and not token.is_implicit
            and late is None,
        )


def valve_cases(expect: testing.Expect) -> None:
    """Hold the valve: a server with fewer tokens, the idle count, a put, and a pull of only the idle tokens."""
    with jobserver.serving(8, 2) as server, jobserver.valve(server.path) as opened:
        expect(
            f"a server of 8 jobs with 2 tokens gives -j8 and holds 2 idle tokens: {server.makeflags}",
            server.makeflags.startswith("-j8 ") and opened.idle() == 2,
        )
        opened.put(3)
        with jobserver.connected(server.path) as client:
            held = [client.try_take() for _ in range(3)]
            idle_after_take = opened.idle()
            pulled = opened.pull(10)
            expect(
                f"a put adds tokens, and a pull reads only the idle tokens: {idle_after_take} idle after a take of "
                f"the implicit slot and two tokens, {pulled} pulled of 10",
                idle_after_take == 3 and pulled == 3 and opened.idle() == 0 and opened.pull(1) == 0,
            )
            for slot in held:
                if slot is not None:
                    client.give(slot)
            expect("each token that a child gives back is idle again", opened.idle() == 2)
        with lending.lent_slot(str(server.path)):
            during = opened.lent(), opened.idle()
        expect(f"a lent slot counts for its block, and it takes no token: {during}", during == (1, 2))
        expect("the end of the block takes the count back", opened.lent() == 0)
        server.path.with_name(lending.LENT_NAME).unlink()
        with lending.lent_slot(str(server.path)), lending.lent_slot(""):
            expect("a jobserver with no count of the lent slots runs the block", opened.lent() == 0)
    for jobs, tokens in ((4, 4), (4, -1)):
        try:
            with jobserver.serving(jobs, tokens):
                pass
            refused = False
        except ValueError:
            refused = True
        expect(f"a server of {jobs} jobs with {tokens} tokens is refused", refused)


@contextlib.contextmanager
def jobserver_of_test(makeflags: str | None) -> Iterator[None]:
    """Give the block the environment of a test: no MAKEFLAGS, and its value in TEST_JOBSERVER_ENV, or no jobserver."""
    with (
        testing.environment_variable(jobserver.VARIABLE, None),
        testing.environment_variable(cost_meter.TEST_JOBSERVER_ENV, makeflags),
    ):
        yield


def slot_cases(expect: testing.Expect) -> None:
    """Hold held_slot(): the slot of the process, then a token, and nothing with no jobserver that opens."""
    with (
        jobserver.serving(JOBS) as server,
        jobserver.valve(server.path) as opened,
        jobserver_of_test(server.makeflags),
    ):
        with jobserver.held_slot():
            idle = [opened.idle()]
            with jobserver.held_slot():
                idle.append(opened.idle())
        idle.append(opened.idle())
        expect(
            f"the first slot of a test is its own, the second is a token, and the token comes back: {idle} idle",
            idle == [JOBS - 1, JOBS - 2, JOBS - 1],
        )
    held = []
    for makeflags in (None, "-j2 --jobserver-auth=fifo:/nonexistent/jobs.fifo"):
        with jobserver_of_test(makeflags), jobserver.held_slot(), jobserver.held_slot():
            held.append(jobserver.own_client() is None)
    expect("with no jobserver that opens, the block runs and holds nothing", held == [True, True])


def timed_child(item: int) -> tuple[int, int, float, float]:
    """Return the item, the process, and the start and the end of one job of JOB_S seconds on the slot of the child."""
    with jobserver.held_slot():
        started = time.monotonic()
        time.sleep(JOB_S)
        return item, os.getpid(), started, time.monotonic()


def forked_cases(expect: testing.Expect) -> None:
    """Hold each_forked(): the sequence, the bound, a child that fails, and a process with a second thread."""
    items = range(WORKERS)
    with (
        jobserver.serving(JOBS) as server,
        jobserver.valve(server.path) as opened,
        jobserver_of_test(server.makeflags),
    ):
        done = jobserver.each_forked(timed_child, items)
        peak = max(sum(start <= at < end for _, _, start, end in done) for _, _, at, _ in done)
        expect(
            "the results come in the sequence of the items, each from a child of its own",
            [item for item, *_ in done] == list(items)
            and len({os.getpid(), *(pid for _, pid, *_ in done)}) == WORKERS + 1,
        )
        expect(
            f"at most {JOBS} children run on a server of {JOBS} jobs, and each token comes back: the peak is {peak}",
            1 <= peak <= JOBS and opened.idle() == JOBS - 1,
        )

        def fails(item: int) -> int:
            """Raise an exception for the item 1."""
            if item == 1:
                raise ValueError("a planted defect of one item")
            return item

        try:
            jobserver.each_forked(fails, range(3))
            problem = ""
        except jobserver.ChildFailed as error:
            problem = str(error)
        expect(
            "a child that fails is an error with its item and its output",
            "the child of item 1 " in problem and "a planted defect of one item" in problem,
        )
        ended = threading.Event()
        waiting = threading.Thread(target=ended.wait)
        waiting.start()
        try:
            done = jobserver.each_forked(timed_child, range(2))
        finally:
            ended.set()
            waiting.join()
        expect("a process with a second thread does the work itself", {pid for _, pid, *_ in done} == {os.getpid()})
    with jobserver_of_test(None):
        done = jobserver.each_forked(timed_child, range(2))
    expect("with no jobserver, each item also gets a child", os.getpid() not in {pid for _, pid, *_ in done})


def beside_cases(expect: testing.Expect) -> None:
    """Hold Beside: a child on a token of its own, the work in the process with no token or a second thread, and stop()."""

    def fails() -> int:
        """Write a line, and raise an exception."""
        print("a line of the child", flush=True)
        raise ValueError("a planted defect beside the process")

    with (
        jobserver.serving(2) as server,
        jobserver.valve(server.path) as opened,
        jobserver_of_test(server.makeflags),
    ):
        first = jobserver.Beside(os.getpid)
        idle_with_child = opened.idle()
        second = jobserver.Beside(os.getpid)
        found = first.result(), second.result()
        expect(
            "the first work gets a child on the one token, and with no token the second work runs in the process",
            found[0] != os.getpid() and found[1] == os.getpid() and (idle_with_child, opened.idle()) == (0, 1),
        )
        broken = jobserver.Beside(fails)
        try:
            broken.result()
            problem = ""
        except jobserver.ChildFailed as error:
            problem = str(error)
        expect(
            "a work that raises is an error with its output, and the token comes back",
            "a line of the child" in problem and "a planted defect beside" in problem and opened.idle() == 1,
        )
        endless = jobserver.Beside(lambda: time.sleep(600))
        endless.stop()
        endless.stop()
        expect("stop() ends a child whose result nobody takes, and the token comes back", opened.idle() == 1)
        beside_end_cases(expect, opened)
        ended = threading.Event()
        waiting = threading.Thread(target=ended.wait)
        waiting.start()
        try:
            alone = jobserver.Beside(os.getpid).result()
        finally:
            ended.set()
            waiting.join()
        expect("a process with a second thread does the work itself", alone == os.getpid())
    with jobserver_of_test(None):
        status, text = testing.captured(lambda: int(jobserver.Beside(lambda: print("a line") or 7).result()))
    expect(
        "with no jobserver the work also gets a child, and its output comes with its result",
        (status, text) == (7, "a line\n"),
    )


def beside_folders() -> list[Path]:
    """Return each folder of a child of this process that is on the disk."""
    return sorted(Path(tempfile.gettempdir()).glob(f"{scratch.owned_prefix(jobserver.BESIDE_LABEL)}*"))


def beside_end_cases(expect: testing.Expect, opened: jobserver.Valve) -> None:
    """Hold each end of a child of Beside: its commands, its temporary files, its token and its descriptors."""
    with tempfile.TemporaryDirectory(prefix="beside-cases-") as folder:
        named = Path(folder) / "pid"

        def leaves() -> None:
            """Make a temporary folder, and run a command in a group of its own that writes its pid and sleeps."""
            tempfile.mkdtemp(prefix="left-")
            script = 'echo $$ > "$0.part"; mv "$0.part" "$0"; exec sleep 600'
            proc.run(proc.Command(["sh", "-c", script, str(named)], timeout_s=600))

        left = jobserver.Beside(leaves)
        is_started = testing.wait_until(named.exists)
        held = [len(list(folder.iterdir())) for folder in beside_folders()]
        left.stop()
        expect(
            f"stop() ends the command of the child and removes the files of the child: {held}",
            is_started and held == [1] and testing.is_gone(int(named.read_text())) and beside_folders() == [],
        )
        named.unlink()
        before = len(os.listdir("/proc/self/fd"))
        with mock.patch.object(os, "fork", side_effect=BlockingIOError(errno.EAGAIN, "a planted refusal")):
            refused = jobserver.Beside(os.getpid)
        expect(
            "a refused fork leaves the work to the process, and it keeps no token, no descriptor and no folder",
            refused.result() == os.getpid()
            and (opened.idle(), len(os.listdir("/proc/self/fd")), beside_folders()) == (1, before, []),
        )
        waiting = jobserver.Beside(leaves)
        is_started = testing.wait_until(named.exists)
        is_interrupted = False
        with mock.patch.object(proc, "_reaped", side_effect=KeyboardInterrupt), contextlib.suppress(KeyboardInterrupt):
            is_interrupted = True
            waiting.result()
            is_interrupted = False
        waiting.stop()
        expect(
            "an interrupt during the wait leaves the child to stop(), which gives the token back",
            is_started
            and is_interrupted
            and testing.is_gone(int(named.read_text()))
            and (opened.idle(), len(os.listdir("/proc/self/fd")), beside_folders()) == (1, before, []),
        )
        named.unlink()
        code = (
            "import os, sys, time\n"
            "from pathlib import Path\n"
            "from assay.core import jobserver\n"
            "def work():\n"
            "    Path(sys.argv[1] + '.part').write_text(str(os.getpid()))\n"
            "    os.replace(sys.argv[1] + '.part', sys.argv[1])\n"
            "    time.sleep(600)\n"
            "child = jobserver.Beside(work)\n"
            "time.sleep(600)\n"
        )
        with testing.environment_variable("PYTHONPATH", str(Path(jobserver.__file__).parents[2])):
            owner = proc.start(proc.Command([sys.executable, "-c", code, str(named)], timeout_s=600))
        is_started = testing.wait_until(named.exists)
        os.kill(owner.pid, signal.SIGKILL)
        owner.wait()
        expect(
            "a child ends when a signal ends its owner",
            is_started and testing.wait_until(lambda: testing.is_gone(int(named.read_text()))),
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            protocol_cases,
            try_take_cases,
            bound_cases,
            removal_cases,
            environment_cases,
            child_cases,
            valve_cases,
            slot_cases,
            forked_cases,
            beside_cases,
        ),
    )
