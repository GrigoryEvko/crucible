"""The test of the return of the page cache (assay.loop.page_cache), on planted control groups.

`guard selftest tests.loop.test_page_cache` runs the test.  A planted door changes the memory of its group, as the
kernel does.  Exit 0 when each case holds, else 1.
"""

import tempfile
import threading
from pathlib import Path
from unittest import mock

from assay.core import testing
from assay.loop import heavy, page_cache

GIB = heavy.BYTES_PER_GB


def plant_group(group: Path, limit_gb: int | None, current_gb: int, *, has_door: bool = True) -> Path:
    """Write the files of a control group: its limit, its memory, and its door, which this process can write or not."""
    group.mkdir(parents=True, exist_ok=True)
    (group / "memory.high").write_text("max" if limit_gb is None else str(limit_gb * GIB), encoding="ascii")
    (group / "memory.max").write_text("max", encoding="ascii")
    (group / "memory.current").write_text(str(current_gb * GIB), encoding="ascii")
    if has_door:
        (group / page_cache.DOOR_FILE).write_text("", encoding="ascii")
    return group


def door_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the door: the outermost group that takes a request, and none above the group with the limit."""
    top = plant_group(scratch / "top", None, 1)
    slice_group = plant_group(top / "slice", 100, 1, has_door=False)
    manager = plant_group(slice_group / "manager", None, 1)
    scope = plant_group(manager / "scope", None, 1)
    chain = [scope, manager, slice_group, top]
    door = page_cache.door_of(chain, slice_group)
    expect(f"the door is the outermost group below the limit: {door}", door == manager / page_cache.DOOR_FILE)
    alone = [slice_group, top]
    expect("a door above the group with the limit does not count", page_cache.door_of(alone, slice_group) is None)
    with page_cache.Keeper(alone) as keeper:
        expect("a process with no door starts no thread", not running())
    with page_cache.Keeper([top]) as other:
        expect("a process with no limit starts no thread", not running())
    expect("neither of them gives anything back", keeper.returned == other.returned == page_cache.Returned())


def running() -> bool:
    """Tell if the thread of a Keeper runs."""
    return any(thread.name == "page-cache" for thread in threading.enumerate())


def surplus_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the bytes above a share of the limit."""
    group = plant_group(scratch / "surplus", 100, 90)
    found = page_cache.surplus_bytes(group, 0.75)
    expect(f"a group above the share has a surplus: {found}", found == 15 * GIB)
    expect("a group below the share has none", page_cache.surplus_bytes(group, 0.95) == 0)
    unlimited = plant_group(scratch / "open", None, 90)
    expect("a group with no limit has none", page_cache.surplus_bytes(unlimited, 0.1) == 0)


def return_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the return: it starts above one share, it goes in steps to the other one, and an error of the kernel ends it."""
    group = plant_group(scratch / "group", 100, 90)
    asked: list[str] = []

    def write_text(path: Path, text: str, **_: object) -> int:
        """Take the memory of a request from the group, or refuse the request below 85 GB."""
        asked.append(text)
        current = int((path.parent / "memory.current").read_text(encoding="ascii"))
        if current <= floor_gb * GIB:
            raise BlockingIOError
        with open(path.parent / "memory.current", "w", encoding="ascii") as handle:
            handle.write(str(current - int(text.split()[0])))
        return len(text)

    floor_gb = 0
    keeper = page_cache.Keeper([group])
    with mock.patch.object(Path, "write_text", write_text):
        is_filled = keeper._give_back()
        expect("a return down to the goal is filled", is_filled and keeper.returned.refused == 0)
        expect(f"it asks for 8 steps of page cache alone: {asked}", asked == [f"{GIB} swappiness=0"] * 8)
        expect(f"the work holds each step: {keeper.returned}", keeper.returned.asked_bytes == 8 * GIB)
        asked.clear()
        expect("a group at the goal gets no request", keeper._give_back() and not asked)
    plant_group(group, 100, 90)
    floor_gb = 85
    with mock.patch.object(Path, "write_text", write_text):
        expect("a request that the kernel does not fill ends the return", not keeper._give_back() and len(asked) == 6)
    expect("the work counts it", keeper.returned.refused == 1 and "1 requests not filled" in keeper.returned.line())


def block_cases(expect: testing.Expect, scratch: Path) -> None:
    """Hold the block: the thread gives memory back while it runs, also after an error, and it ends with the block."""
    group = plant_group(scratch / "block", 100, 87)
    asked = threading.Event()

    def ask(_keeper: page_cache.Keeper, _count: int) -> bool:
        """Hold that the thread asks, and refuse the request."""
        asked.set()
        return False

    with mock.patch.object(page_cache.Keeper, "_ask", ask), mock.patch.object(page_cache, "REFUSED_S", 0.0):
        with page_cache.Keeper([group]):
            expect("a group below the start of the return gets no request", not asked.wait(2 * page_cache.PAUSE_S))
            plant_group(group, 100, 90)
            expect("a group above it gets one", asked.wait(testing.WAIT_LIMIT_S))
            asked.clear()
            expect("the thread asks again after an error", asked.wait(testing.WAIT_LIMIT_S))
        expect("the thread ends with the block", not running())


def cases(expect: testing.Expect) -> None:
    """Run the cases in one scratch directory."""
    with tempfile.TemporaryDirectory(prefix="test-page-cache-") as scratch:
        for case in (door_cases, surplus_cases, return_cases, block_cases):
            case(expect, Path(scratch))


def main(argv: list[str]) -> int:
    """Run the cases, and return 0 when each one holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (cases,))
