"""lending — mark the slot of this process as lent while its work runs on a second host.

Each compile of a gate that waits for a place, or that a second host runs, is one process here (assay.loop.farm).  A
round has more than 1,000 of them at one time.  So this module imports only os and contextlib, and the module of the
whole jobserver (assay.core.jobserver) takes its names from here.
"""

import contextlib
import os

TYPE_CHECKING = False
if TYPE_CHECKING:
    from collections.abc import Iterator

# One slot of the jobserver, and the start of the word of MAKEFLAGS that names the FIFO of a jobserver.
TOKEN = b"+"
AUTH_PREFIX = "--jobserver-auth="
FIFO_PREFIX = "fifo:"
# The name of the FIFO beside that of the jobserver, which holds one byte for each lent slot.
LENT_NAME = "lent.fifo"


def fifo_of(makeflags: str) -> str:
    """Return the path of the FIFO that a value of MAKEFLAGS names, or "" when it names no FIFO.

    The last word --jobserver-auth= decides, as GNU make reads it.  A jobserver of two descriptors gives "".
    Complexity: linear in the words of the value.
    """
    words = [word for word in makeflags.split() if word.startswith(AUTH_PREFIX)]
    value = words[-1].removeprefix(AUTH_PREFIX) if words else ""
    return value.removeprefix(FIFO_PREFIX) if value.startswith(FIFO_PREFIX) else ""


@contextlib.contextmanager
def lent_slot(fifo: str) -> Iterator[None]:
    """Tell the server of a FIFO for the block that the job of this process runs on a second host (the lent slots).

    With "" in place of a FIFO, and with a jobserver that has no FIFO for the lent slots, the block runs with no change.
    """
    try:
        lent = os.path.join(os.path.dirname(fifo), LENT_NAME)
        descriptor = os.open(lent, os.O_RDWR | os.O_NONBLOCK | os.O_CLOEXEC) if fifo else -1
    except OSError:
        descriptor = -1
    if descriptor < 0:
        yield
        return
    try:
        os.write(descriptor, TOKEN)
        try:
            yield
        finally:
            # The FIFO holds the byte of this process at least, and each other reader takes only one byte for its own.
            with contextlib.suppress(BlockingIOError):
                os.read(descriptor, 1)
    finally:
        os.close(descriptor)
