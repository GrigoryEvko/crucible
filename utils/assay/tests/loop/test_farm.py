"""The test of the farm, which runs single compiles of a build on a second host (assay.loop.farm).

`guard selftest tests.loop.test_farm` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import contextlib
import os
import socket
import tempfile
import threading
from collections.abc import Iterator
from pathlib import Path

from assay.core import jobserver, testing
from assay.loop import farm

# The peak memory in KiB that each compile of a case here gives.
HERE_PEAK_KB = 250 << 10

# The most seconds that a case waits for a different process.  The gate runs many tests at one time, and a case then took
# 17 times longer than alone, so such a wait ends only when the event never comes.
WAIT_S = 300.0


@contextlib.contextmanager
def planted_tree() -> Iterator[tuple[Path, Path]]:
    """Give the tree and the work directory of a case.  The build directory of the tree links its headers."""
    with tempfile.TemporaryDirectory(prefix="farm-") as work_text:
        work = Path(work_text).resolve()
        tree = work / "tree"
        (tree / "include").mkdir(parents=True)
        (tree / "src").mkdir()
        (tree / "build").mkdir()
        (tree / "include" / "part.h").write_text("part 1\n", encoding="utf-8")
        (tree / "src" / "a.cpp").write_text("source a\n", encoding="utf-8")
        (tree / "build" / "include").symlink_to(tree / "include")
        yield tree, work


def compile_words(tree: Path, name: str, output: str) -> list[str]:
    """Return the words of one planted compile of a source of the tree."""
    return [str(tree.parent / "cc"), "-o", output, "-c", str(tree / "src" / name), "-MF", f"{output}.d"]


def order_cases(expect: testing.Expect) -> None:
    """Hold the order of the messages and the files outside the tree, which no scan reads."""
    with planted_tree() as (tree, work):
        inputs = farm.Inputs(str(tree))
        part, outside = str(tree / "include" / "part.h"), str(work / "cc")
        expect("a file that no scan read has no message", inputs.newest([part]) == {part: farm.PENDING})
        inputs.changes([])
        expect("a file that waits for its message has no message", inputs.newest([part]) == {part: farm.PENDING})
        inputs.sent_at[part] = 5
        expect("a changed file has the number of its message", inputs.newest([part]) == {part: 5})
        found = inputs.newest([part, outside])
        expect("a file outside the tree that nobody compared has none", found == {part: 5, outside: farm.PENDING})
        inputs.sent_at.clear()
        expect("a file with no change in this session is current", inputs.newest([part]) == {})
        os.unlink(part)
        expect("a file that is gone has no message", inputs.newest([part]) == {part: farm.PENDING})
        inputs.equal_folders += (f"{work}{os.sep}",)
        expect("a file below a compared folder is current", inputs.newest([outside]) == {})
        words = ["cc", "-Ione", "-I", "two", "-isystem", "/three", "-c", "a.cpp"]
        folders = sorted(farm.include_folders(words, "/build"))
        expect("a command names its include folders", folders == ["/build/one", "/build/two", "/three"])


def place_cases(expect: testing.Expect) -> None:
    """Hold the compiles that no farm answers, and the slot that a far compile lends."""
    with planted_tree() as (tree, work):
        words = compile_words(tree, "a.cpp", "a.o")
        with farm.placed(words, str(tree / "build"), {}, None) as place:
            expect("a compile with no farm runs here", place.reply is None)
        lost = {farm.SOCKET_ENV: str(work / "no.socket")}
        with farm.placed(words, str(tree / "build"), lost, None) as place:
            expect("a compile with a socket that does not answer runs here", place.reply is None)
        with farm.lent_slot():
            expect("a compile with no jobserver runs its block", True)
        with (
            jobserver.serving(2) as server,
            testing.environment_variable(jobserver.VARIABLE, server.makeflags),
            jobserver.valve(server.path) as opened,
        ):
            with farm.lent_slot(), farm.lent_slot():
                expect("the server counts each lent slot", (opened.lent(), opened.idle()) == (2, 1))
            expect("the end of the block takes the count back", (opened.lent(), opened.idle()) == (0, 1))


def wait_cases(expect: testing.Expect) -> None:
    """Hold the slot of a compile that waits for a place: it is lent until the place comes."""
    asked: list[farm.Head] = []

    def answer(server: socket.socket) -> None:
        """Answer one compile as the near process does: it must wait, and then it runs here."""
        line, _ = server.accept()
        with line, line.makefile("rb") as stream:
            asked.append(farm.read_message(stream)[0])
            line.sendall(farm.encoded({"place": farm.WAIT}))
            lent.append(is_lent(1))
            line.sendall(farm.encoded({"place": "here"}))
            asked.append(farm.read_message(stream)[0])

    def is_lent(count: int) -> bool:
        """Wait until the jobserver counts some lent slots, and tell if it does."""
        return testing.wait_until(lambda: opened.lent() == count, WAIT_S)

    lent: list[bool] = []
    with (
        planted_tree() as (tree, work),
        jobserver.serving(2) as slots,
        testing.environment_variable(jobserver.VARIABLE, slots.makeflags),
        jobserver.valve(slots.path) as opened,
        socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server,
    ):
        server.bind(str(work / "desk.socket"))
        server.listen()
        near = threading.Thread(target=answer, args=(server,))
        near.start()
        handed = {farm.SOCKET_ENV: str(work / "desk.socket")}
        with farm.placed(compile_words(tree, "a.cpp", "a.o"), str(tree / "build"), handed, None) as place:
            expect("a compile that waits lends its slot", lent == [True])
            expect("a compile that got a place here holds its slot", place.reply is None and opened.lent() == 0)
            place.note(0, HERE_PEAK_KB, 2.5)
        near.join()
    expect("a compile here gives its cost", asked[1] == {"exit": 0, "peak_rss_kb": HERE_PEAK_KB, "cpu_s": 2.5})


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (order_cases, place_cases, wait_cases))
