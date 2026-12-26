"""page_cache — give the page cache of a control group back before the group reaches its memory limit.

Reason
    A round of the gate reads and writes many more files than the memory limit of the user slice holds.  At the limit,
    each task that asks for memory takes page cache back itself.  Hundreds of tasks then wait for the same locks of the
    kernel.  In a round on 2026-12-26, the links of one configuration used 1,368 s of system time in place of 56 s.

Return
    A Keeper reads the memory of the group with the smallest limit each PAUSE_S.  Above START_SHARE of the limit, it
    asks the kernel for page cache until the memory is GOAL_SHARE of the limit.  One thread then does the work in place
    of each task of the round.  The request leaves the memory of the processes alone (REQUEST).

Door
    A process asks through the file memory.reclaim of a group (door_of()).  A user can write that file only for the
    groups that systemd gave to the user.  So the door is the outermost such group below the group with the limit.  A
    host with no limit or with no such group gets no return, and its round then runs as before.

Steps
    One request asks for at most STEP_BYTES, because the kernel answers it only after the work.  The end of a round then
    waits for one step at most.  The kernel gives an error when it finds less than the request, and the Keeper then
    waits for REFUSED_S.

`guard selftest tests.loop.test_page_cache` does the test of the module.
"""

import os
import threading
import time
from dataclasses import dataclass
from pathlib import Path
from types import TracebackType
from typing import Self

from assay.loop import heavy, memory_use

# The file of a control group that takes a request for memory.
DOOR_FILE = "memory.reclaim"
# The shares of the limit at which the return starts and ends (the return).
START_SHARE = 0.88
GOAL_SHARE = 0.82
# The most bytes of one request (the steps).
STEP_BYTES = heavy.BYTES_PER_GB
# The seconds between two reads of the memory, and after a request that the kernel did not fill.
PAUSE_S = 0.2
REFUSED_S = 0.5
# The request, for a count of bytes.  With swappiness 0 the kernel takes only page cache, and no memory of a process.
REQUEST = "{} swappiness=0"


@dataclass(frozen=True, slots=True)
class Returned:
    """The work of a Keeper: the bytes that it asked for, the seconds of its requests, and the requests with an error."""

    asked_bytes: int = 0
    seconds: float = 0.0
    refused: int = 0

    def line(self) -> str:
        """Return the work as a text for a person."""
        asked_gb = self.asked_bytes / heavy.BYTES_PER_GB
        return f"{asked_gb:.0f} GB of page cache given back in {self.seconds:.0f} s, {self.refused} requests not filled"


def door_of(chain: list[Path], limited: Path) -> Path | None:
    """Return the file for a request of the outermost group that this process can ask, or None (the door).

    `chain` is the chain of the control groups of a process, the innermost first, and `limited` is one of them.
    """
    inside = chain[: chain.index(limited) + 1]
    return next((group / DOOR_FILE for group in reversed(inside) if os.access(group / DOOR_FILE, os.W_OK)), None)


def surplus_bytes(group: Path, share: float) -> int:
    """Return the bytes of a control group above a share of its limit, and 0 for a group below it or with no limit."""
    limit, current = heavy.group_limit_bytes(group), heavy.cgroup_bytes(group / "memory.current")
    return 0 if limit is None or current is None else max(0, current - int(limit * share))


class Keeper:
    """The thread that gives page cache back for the block of a with statement (the return)."""

    __slots__ = ("_door", "_group", "_stop", "_thread", "returned")

    def __init__(self, chain: list[Path] | None = None) -> None:
        """Find the group with the limit and its door in a chain of control groups.  None gives that of this process."""
        groups = heavy.cgroup_chain() if chain is None else chain
        self._group = memory_use.limited_group(groups)
        self._door = door_of(groups, self._group) if self._group is not None else None
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, name="page-cache", daemon=True)
        self.returned = Returned()

    def __enter__(self) -> Self:
        """Start the thread, when the process has a limit and a door."""
        if self._door is not None:
            self._thread.start()
        return self

    def __exit__(
        self, kind: type[BaseException] | None, value: BaseException | None, trace: TracebackType | None
    ) -> None:
        """Stop the thread after its request, and wait for it."""
        self._stop.set()
        if self._door is not None:
            self._thread.join()

    def _run(self) -> None:
        """Read the memory until the stop, and give page cache back above the start of the return."""
        assert self._group is not None
        pause_s = 0.0
        while not self._stop.wait(pause_s):
            pause_s = PAUSE_S
            if surplus_bytes(self._group, START_SHARE):
                pause_s = PAUSE_S if self._give_back() else REFUSED_S

    def _give_back(self) -> bool:
        """Ask for page cache down to the goal, and return False when the kernel does not fill a request."""
        assert self._group is not None
        while (surplus := surplus_bytes(self._group, GOAL_SHARE)) and not self._stop.is_set():
            if not self._ask(min(surplus, STEP_BYTES)):
                return False
        return True

    def _ask(self, count: int) -> bool:
        """Ask the kernel for some bytes of page cache, add the request to the work, and tell if the kernel filled it."""
        assert self._door is not None
        began_s = time.monotonic()
        try:
            self._door.write_text(REQUEST.format(count), encoding="ascii")
            is_filled = True
        except OSError:
            is_filled = False
        last = self.returned
        self.returned = Returned(
            last.asked_bytes + count, last.seconds + time.monotonic() - began_s, last.refused + (not is_filled)
        )
        return is_filled
