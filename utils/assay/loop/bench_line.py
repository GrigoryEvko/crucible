"""bench_line — the line of the claims of `loop bench` that wait for reserved cores.

A claim of `loop bench` (assay.loop.bench) holds no core while it waits.  So a
claim of two cores starts between the others at once, but a claim of 16 cores
needs a moment in which all are free.  When small claims follow one another,
that moment never comes.

So a claim that waits takes a place in the line, a file in LINE_DIR of the
directory of the core locks.  The name of the file orders the places by the
time of the first wait.  While the first place is younger than PATIENCE_S, each
claim takes the cores that it finds, so the cores do not idle for a claim that
gets its cores soon.  After that time, no other claim takes a core until the
first one holds its cores.  Then the next place is the first one.

The first claim can wait for a program that runs for hours or does not end.  So
it goes first for at most FIRST_S.  Then it takes a new place at the end of the
line, and the others run.  A claim that waits for a process of a killed run
takes a new place at each try, because only a person can end that process.

A claim holds an exclusive lock of flock(2) on its place.  The kernel frees the
lock when the process ends in any way, so a place whose lock is free belongs to
nobody, and the next reader removes it.  A claim gets the lock before its place
gets a name of the line, so no reader sees a live place with a free lock.

The claim of the compare with main (assay.loop.speed) is Turn.AT_ONCE.  A landing
waits for it, so its place has the time 0: it is the first one, and no other claim
takes a core while it waits.

The booking
    A claim of some minutes that starts just before the compare still holds it up.
    So a landing that can need the compare books the cores at its start
    (booked()).  While the booking lives, a claim in the line starts only when it
    holds its cores for at most SHORT_S (`loop bench --at-most`).  A longer one waits
    with no place in the line, so the short ones go on.  The compare ends the
    booking when it is done (end_bookings()), and the end of the landing ends it
    too.  A booking is a file of LINE_DIR with a lock, as a place is, so the
    booking of a landing that was killed binds nobody.

`guard selftest tests.loop.test_bench_line` does a test of the module.
"""

from __future__ import annotations

import contextlib
import enum
import fcntl
import os
import time
from collections.abc import Iterator
from pathlib import Path

# The directory of the places, in the directory of the locks of the cores.
LINE_DIR = "line"
# The time for which the first place of the line lets other claims go before it, in seconds.
PATIENCE_S = 60.0
# The time for which one claim keeps the others from the cores, in seconds.
FIRST_S = 600.0
# The most seconds that a claim holds its cores when it starts beside a booking of a landing.
SHORT_S = 180.0
# The start of the name of a place, of a booking, and of a file that has no lock yet.
PLACE_PREFIX = "place-"
BOOKING_PREFIX = "landing-"
MADE_PREFIX = "made-"


class Turn(enum.Enum):
    """Whether a claim lets the first place of the line go before it."""

    IN_LINE = "in line"
    # For the compare with main (assay.loop.speed): its claims are short, a landing waits for them, and it gives a
    # bench up after a bounded wait.  Its place in the line goes before each other one.
    AT_ONCE = "at once"


def locked_file(directory: Path, prefix: str, name: str, text: str) -> tuple[Path, int]:
    """Make a file of the line with its text and an exclusive lock, and return its path and the descriptor of the lock.

    The file gets its name after its lock, so no reader sees it with a free lock.

    Raises:
        OSError: If the file cannot be made
    """
    directory.mkdir(parents=True, exist_ok=True)
    made = directory / f"{MADE_PREFIX}{name}"
    lock = os.open(made, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_CLOEXEC, 0o644)
    try:
        fcntl.flock(lock, fcntl.LOCK_EX)
        os.write(lock, text.encode())
        path = directory / f"{prefix}{name}"
        made.rename(path)
    except BaseException:
        os.close(lock)
        made.unlink(missing_ok=True)
        raise
    return path, lock


class Line:
    """The line of one directory of core locks, as one claim sees it, with the place of the claim when it has one.

    close() gives the place back.  Use it with contextlib.closing.
    """

    __slots__ = ("directory", "first_since", "lock", "place")

    def __init__(self, lock_dir: Path) -> None:
        """See the line of a directory of core locks, with no place in it."""
        self.directory = lock_dir / LINE_DIR
        self.place: Path | None = None
        self.lock: int | None = None
        # The time at which this claim began to keep the others from the cores.
        self.first_since: float | None = None

    def join(self, now: float, text: str) -> None:
        """Take a place at the time `now`, in seconds since the epoch, or keep the one that the claim has.

        `text` tells the other claims who waits, such as "16 cores for pid 4242".
        """
        if self.place is not None:
            return
        # The address of the object separates two claims of one process at one time.
        name = f"{int(now * 1000):015d}-{os.getpid()}-{id(self)}"
        self.place, self.lock = locked_file(self.directory, PLACE_PREFIX, name, text)

    def close(self) -> None:
        """Give the place back, when the claim has one."""
        if self.place is not None:
            self.place.unlink(missing_ok=True)
            self.place = None
        if self.lock is not None:
            os.close(self.lock)
            self.lock = None
        self.first_since = None

    def is_spent(self, now: float) -> bool:
        """Tell whether this claim kept the others from the cores for FIRST_S."""
        return self.first_since is not None and now - self.first_since >= FIRST_S

    def waiting(self) -> Iterator[Path]:
        """Give each place whose claim lives, the oldest first, and remove each other one that comes before it.

        Complexity: one open file for each place that the caller reads.
        """
        if not self.directory.is_dir():
            return
        for place in sorted(self.directory.glob(f"{PLACE_PREFIX}*")):
            if place == self.place or is_locked(place):
                yield place
            else:
                place.unlink(missing_ok=True)

    def claim_before(self, now: float) -> str | None:
        """Return the text of the claim that goes before this one at the time `now`, or None when this claim can take
        cores (the text of the module)."""
        first = next(self.waiting(), None)
        if first is None or now - time_of(first) < PATIENCE_S:
            return None
        if first == self.place:
            self.first_since = now if self.first_since is None else self.first_since
            return None
        with contextlib.suppress(FileNotFoundError):
            return first.read_text()
        return None


@contextlib.contextmanager
def booked(lock_dir: Path, text: str) -> Iterator[None]:
    """Hold a booking of the reserved cores for the block (the booking).

    `text` tells a claim that waits who booked the cores, such as "the landing of 1a2b3c4d5e".

    Raises:
        OSError: If the file of the booking cannot be made
    """
    booking, lock = locked_file(lock_dir / LINE_DIR, BOOKING_PREFIX, f"{os.getpid()}-{time.monotonic_ns()}", text)
    try:
        yield
    finally:
        booking.unlink(missing_ok=True)
        os.close(lock)


def booking_of(lock_dir: Path) -> str | None:
    """Return the text of a booking whose landing lives, or None, and remove each other booking.

    Complexity: one open file for each booking.
    """
    for booking in (lock_dir / LINE_DIR).glob(f"{BOOKING_PREFIX}*"):
        if is_locked(booking):
            with contextlib.suppress(FileNotFoundError):
                return booking.read_text()
        else:
            booking.unlink(missing_ok=True)
    return None


def end_bookings(lock_dir: Path) -> None:
    """End each booking of the cores, because the compare of the landing needs them no more."""
    for booking in (lock_dir / LINE_DIR).glob(f"{BOOKING_PREFIX}*"):
        booking.unlink(missing_ok=True)


def time_of(place: Path) -> float:
    """Return the time at which a claim took its place, in seconds since the epoch."""
    return int(place.name.removeprefix(PLACE_PREFIX).split("-", 1)[0]) / 1000


def is_locked(place: Path) -> bool:
    """Tell whether a claim holds the lock of a place.  A place that is absent has no claim."""
    try:
        descriptor = os.open(place, os.O_RDONLY | os.O_CLOEXEC)
    except FileNotFoundError:
        return False
    try:
        fcntl.flock(descriptor, fcntl.LOCK_SH | fcntl.LOCK_NB)
    except BlockingIOError:
        return True
    finally:
        os.close(descriptor)
    return False
