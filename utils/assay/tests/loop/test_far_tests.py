"""The test of the tests that the far host runs (the tests of assay.loop.farm).

`guard selftest tests.loop.test_far_tests` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
The far process runs on this host with a tree of its own, and a shell script stands for the launcher of a test.
"""

import asyncio
import contextlib
import gc
import io
import json
import os
import resource
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
from collections.abc import Callable, Iterator, Sequence
from pathlib import Path
from unittest import mock

from assay.core import paths, testing, x86level
from assay.loop import desk, farm, farm_near, readset, teststep
from assay.tests.loop.test_farm import WAIT_S, compile_words, compiled, planted_tree

# The seconds of a planted slow step.
SLOW_S = 0.2
# The state of a file on a host with a different disk, and that of a program there.
FAR_FILE = "f:1:2:3"
FAR_PROGRAM = f"{FAR_FILE}{readset.EXECUTABLE_SIGNATURE}"
VERSION = "5a5a"


def entry(path: Path, state: str, kind: str = readset.READ, role: str = readset.KEY) -> readset.Entry:
    """Return an entry of a far read set with one state at the start and at the end."""
    return readset.Entry(kind, role, state, state, str(path))


@contextlib.contextmanager
def open_session(
    tree: Path, work: Path, say: Callable[[str], None], end: Callable[[farm.Head], object] = lambda _: None
) -> Iterator[dict[str, str]]:
    """Run a session with an open far host.  No test waits for the start of the far host, so one compile does it."""
    with farm_near.session(farm_near.OWN_HOST, tree, work, say, end) as handed:
        compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
        yield handed


class PlantedTest:
    """A planted test of a build: its program, its launcher, its record, its read set, and the files that it needs."""

    def __init__(self, tree: Path, name: str) -> None:
        """Write a program and a file of data into the build, and a launcher that passes and gives the record."""
        self.tree = tree
        self.build = tree / "build"
        self.name = name
        self.program = self.build / name
        self.program.write_text("a program\n", encoding="utf-8")
        self.program.chmod(0o755)
        self.data = self.build / f"{name}.bin"
        self.data.write_text("data\n", encoding="utf-8")
        folder = self.build / "test-records"
        folder.mkdir(exist_ok=True)
        self.record = folder / f"{name}.test.cost"
        self.reads = folder / f"{name}.test.reads"
        self.needs = [self.data]
        self.entries = [entry(self.program, FAR_PROGRAM, readset.EXEC), entry(self.data, FAR_FILE)]
        self.version = VERSION
        # The shell commands of the launcher before its end, and its exit.
        self.commands = ""
        self.exit_code = 0
        self.is_settled = True
        self.open_files = 100
        self.directory = self.build
        # The state of a script test, or "" for a test with a program of the build.
        self.script_state = ""

    def run(self, handed: dict[str, str], has_list: bool = True) -> farm.Reply | None:
        """Ask the farm for the test, and return the reply of the far host, or None for a test that runs here."""
        found = readset.ReadSet("far version", 0, self.is_settled, ["far"], self.entries)
        text = self.tree.parent / f"{self.name}.list"
        text.write_text(readset.record_text(found) if has_list else "", encoding="utf-8")
        script = (
            f"printf 'the record\\n' > {self.record}; cat {text} > {self.reads}; {self.commands}\n"
            f"echo the output; echo the error >&2; exit {self.exit_code}"
        )
        words: farm.Head = {
            "outputs": [str(self.record), str(self.reads)],
            "open_files": self.open_files,
            "program": "" if self.script_state else str(self.program),
            "build_dir": str(self.build),
            "state": self.script_state or list(farm.signature(os.lstat(self.program))),
            "needs": [str(path) for path in self.needs],
            "reads_version": self.version,
            "reads_command": [str(self.program)],
        }
        environment = {**os.environ, **handed}
        with farm.placed(["sh", "-c", script], str(self.directory), environment, None, test=words) as place:
            return place.reply

    def far(self, path: Path) -> Path:
        """Return the path of a file of the tree in the far tree."""
        return Path(f"{self.tree}{farm_near.OWN_SUFFIX}") / path.relative_to(self.tree)


def pass_cases(expect: testing.Expect) -> None:
    """Hold a far test that passes: its texts, its record, its read set with the states here, and its files."""
    counts: list[farm.Head] = []
    jobs: list[list[tuple[str, bool]]] = []
    with planted_tree() as (tree, work):
        test = PlantedTest(tree, "test_pass")
        link, folder, absent = tree / "build" / "link", tree / "build" / "folder", tree / "build" / "absent"
        link.symlink_to("folder")
        folder.mkdir()
        (folder / "one").write_text("", encoding="utf-8")
        facts = [entry(Path("/proc/self/maps"), "?", role=readset.FACT)]
        test.entries += [
            entry(link, readset.link_signature(str(link)), readset.LINK),
            entry(folder, readset.signature(str(folder)), readset.LIST),
            entry(absent, readset.ABSENT),
            entry(tree.parent / "cc", FAR_PROGRAM),
            *facts,
        ]

        def keep(ended: farm.Head) -> None:
            """Hold the counts and the tests of a session."""
            counts.append(ended)
            jobs.append(farm_near.ended_jobs(str(work / f"tree-{farm_near.SOCKET_NAME}"))[2])

        with open_session(tree, work, lambda _: None, keep) as handed:
            reply = test.run(handed)
            expect(
                "a far test that passes gives its two texts and the exit 0",
                reply is not None and (reply.exit_code, reply.out, reply.err) == (0, b"the output\n", b"the error\n"),
            )
            expect("the farm writes the record of the far test", test.record.read_bytes() == b"the record\n")
            known = readset.read(str(test.reads))
            expect(
                "the read set has the version and the command of the run here, and each state is that of this host",
                known is not None
                and (known.version, known.status, known.is_settled) == (VERSION, 0, True)
                and known.command == (str(test.program),)
                and [(item.kind, item.role, item.path) for item in known.entries]
                == [(item.kind, item.role, item.path) for item in test.entries]
                and known.is_current(),
            )
            sent = test.far(test.program)
            expect(
                "the far tree has the program and the data of the test, and no record of it",
                sent.read_bytes() == b"a program\n"
                and os.access(sent, os.X_OK)
                and test.far(test.data).exists()
                and not test.far(test.record).exists(),
            )
            test.reads.unlink()
            test.version = ""
            reply = test.run(handed)
            is_kept = reply is not None and test.record.exists() and not test.reads.exists()
            expect("a test with a current read set gets no new one", is_kept)
        inode = sent.stat().st_ino
        with open_session(tree, work, lambda _: None, keep) as handed:
            is_far = test.run(handed) is not None
            expect("the next session does not send an unchanged program again", is_far and sent.stat().st_ino == inode)
            test.program.write_text("a new program\n", encoding="utf-8")
            is_far = test.run(handed) is not None
            expect("a changed program goes over again", is_far and sent.read_bytes() == b"a new program\n")
            test.data.unlink()
            test.needs, test.entries = [], test.entries[:1]
            (tree / "build" / "src.cpp").write_text("", encoding="utf-8")
            test.build = tree / "build-other"
            test.build.mkdir()
            is_far = test.run(handed) is not None
            expect("a test in a second build runs there", is_far)
    ended = [tuple(item[name] for name in ("tests_there", "tests_here", "tests_again", "there")) for item in counts]
    expect(f"the last line counts the tests apart from the compiles: {ended}", ended == [(2, 0, 0, 1), (3, 0, 0, 1)])
    expect("the session gives the record and the host of each test", jobs[0] == [(str(test.record), True)] * 2)


def refused_cases(expect: testing.Expect) -> None:
    """Hold each end of a far test that does not count, so that the test runs here."""
    lines: list[str] = []
    kept: list[str] = []
    with planted_tree() as (tree, work):
        red_log = farm_near.status_file(str(work / f"{tree.name}-{farm_near.SOCKET_NAME}"), farm_near.RED_TESTS_SUFFIX)
        with open_session(tree, work, lines.append, lambda _: kept.append(red_log.read_text("utf-8"))) as handed:
            red = PlantedTest(tree, "test_red")
            red.exit_code = 1
            red.commands = f"head -c {2 * farm_near.RED_TEST_BYTES} /dev/zero | tr '\\0' x; echo"
            expect("a red far test runs again here", red.run(handed) is None)
            is_clean = not red.record.exists() and not red.reads.exists()
            expect("a red far test leaves no record and no read set", is_clean)
            bare = PlantedTest(tree, "test_bare")
            expect("a far test with no read set runs again here", bare.run(handed, has_list=False) is None)
            moving = PlantedTest(tree, "test_moving")
            moving.is_settled = False
            expect("a far test whose file changed while it ran runs again here", moving.run(handed) is None)
            stale = PlantedTest(tree, "test_stale")
            stale.commands = f"echo more >> {stale.data}"
            expect("a file that changes here after its message makes the test run here", stale.run(handed) is None)
            spoiled = PlantedTest(tree, "test_spoiled")
            # On two hosts, the tree has one path.  Here the list needs the path of the far tree.
            spoiled.entries[1] = entry(spoiled.far(spoiled.data), FAR_FILE)
            spoiled.commands = f"echo evil > {spoiled.far(spoiled.data)}"
            expect("a file that a far test changes on its host makes the test run here", spoiled.run(handed) is None)
            spoiled.program.write_text("a second program\n", encoding="utf-8")
            spoiled.commands = f"cat {spoiled.far(spoiled.data)}; "
            reply = spoiled.run(handed)
            is_repaired = reply is not None and reply.out.startswith(b"data\n")
            expect("the changed file goes over again before the next test", is_repaired)
            unsent = PlantedTest(tree, "test_unsent")
            unsent.needs = []
            expect("a test that read a file which nobody sent runs here", unsent.run(handed) is None)
            lost = PlantedTest(tree, "test_lost")
            lost.entries[1] = entry(lost.data, readset.ABSENT)
            expect("a file that only this host has makes the test run here", lost.run(handed) is None)
            extra = PlantedTest(tree, "test_extra")
            extra.entries.append(entry(tree / "build" / "only-there", FAR_FILE))
            expect("a file that only the far host has makes the test run here", extra.run(handed) is None)
            mode = PlantedTest(tree, "test_mode")
            mode.entries[1] = entry(mode.data, FAR_PROGRAM)
            expect("a file that is a program only on one host makes the test run here", mode.run(handed) is None)
            listing = PlantedTest(tree, "test_listing")
            listing.entries.append(entry(tree / "build", "d:0000000000000000", readset.LIST))
            expect("a folder with other names there makes the test run here", listing.run(handed) is None)
            linked = PlantedTest(tree, "test_linked")
            (tree / "build" / "link").symlink_to("one")
            linked.entries.append(entry(tree / "build" / "link", "l:two", readset.LINK))
            expect("a link with a different target there makes the test run here", linked.run(handed) is None)
            script = PlantedTest(tree, "test_script")
            script.script_state, script.exit_code = "one", 1
            script.entries = script.entries[1:]
            is_again = script.run(handed) is None and script.run(handed) is None
            script.script_state, script.exit_code = "two", 0
            script.directory = tree
            expect(
                "a refused script test stays here until a file that it read changes, and it can start in the tree",
                is_again and script.run(handed) is not None,
            )
            expect("a script test sends no program", not script.far(script.program).exists())
            opened = PlantedTest(tree, "test_opened")
            opened.entries.append(entry(opened.program, FAR_PROGRAM))
            expect("a test that opens its program, which is lean there, runs here", opened.run(handed) is None)
            asked = PlantedTest(tree, "test_asked")
            asked.entries.append(entry(tree / "build" / "nowhere", "f:5", readset.PROBE))
            expect("a test that asked for a file which only the far host has runs here", asked.run(handed) is None)
            longer = PlantedTest(tree, "test_longer")
            longer.entries.append(entry(red.data, "f:4", readset.PROBE))
            expect("a test that asked for a file with another length there runs here", longer.run(handed) is None)
            folder = PlantedTest(tree, "test_folder")
            folder.entries.append(entry(tree / "build" / "no-folder", "d:", readset.PROBE))
            expect("a test that opened a folder which only the far host has runs here", folder.run(handed) is None)
            blind = PlantedTest(tree, "test_blind")
            blind.entries.append(entry(red.data, readset.NOT_MEASURED, role=readset.FACT))
            expect("a file of the tree with no state in the list makes the test run here", blind.run(handed) is None)
            behind = PlantedTest(tree, "test_behind")
            behind.program.rename(tree / "build" / "behind-target")
            behind.program.symlink_to("behind-target")
            expect("a test whose program is a link runs here", behind.run(handed) is None)
            other = PlantedTest(tree, "test_other")
            other.entries.append(entry(red.program, FAR_PROGRAM))
            expect("a test that opens the lean program of a different test runs here", other.run(handed) is None)
            gone = PlantedTest(tree, "test_gone")
            gone.needs.append(tree / "build" / "no-file")
            expect("a test that needs a file which is not there runs here", gone.run(handed) is None)
            last = PlantedTest(tree, "test_last")
            expect("a refused test does not end the use of the far host", last.run(handed) is not None)
            whole = PlantedTest(tree, "test_whole")
            whole.needs.append(last.program)
            whole.entries.append(entry(last.program, FAR_PROGRAM))
            expect("a program that a test needs as a file goes over whole", whole.run(handed) is not None)
        again: list[str] = []
        with open_session(tree, work, again.append) as handed:
            red.exit_code = 0
            expect("a refused test stays here, also in the next session", red.run(handed) is None)
            red.program.write_text("a corrected program\n", encoding="utf-8")
            expect("a refused test with a new program can go to the far host again", red.run(handed) is not None)
        is_once = '"tests_there": 1, "tests_here": 1, "tests_again": 0' in again[-1]
        expect("a test that stays here does not run twice", is_once)
        ended = json.loads(lines[-1].partition("ends: ")[2])
        is_gone = not red_log.exists()
    heads = [line for line in kept[0].splitlines() if line.startswith("== ")]
    expect(
        f"the logs hold the output of each test that failed there, and of no other one: {heads}",
        heads == [f"== {name} exits 1 on {farm_near.OWN_HOST}" for name in ("test_red", "test_script")],
    )
    first = kept[0].partition("\n\n")[0]
    expect(
        f"the logs hold the end of a long output with both of its texts: {len(first)} characters",
        first.endswith("xx\nthe output\nthe error") and len(first) <= farm_near.RED_TEST_BYTES + len(heads[0]) + 1,
    )
    expect("the end of a session removes the file of the red tests", is_gone)
    counts = [ended[name] for name in ("tests_there", "tests_here", "tests_again")]
    expect(f"each refused test counts as one that ran again: {counts}", counts == [4, 21, 20])
    told = [name for name in ("test_red exits 1", "test_bare gives no", "test_stale read") if name in lines[-1]]
    expect(f"the last line gives the reason of each one: {lines[-1]}", len(told) == 3)


def equal_cases(expect: testing.Expect) -> None:
    """Hold the files outside the tree: one compare for each pair of states, also in the next session."""
    with planted_tree() as (tree, work):
        outside, state, socket_path = work / "outside", str(work / "states"), str(work / "near.socket")
        outside.write_text("a library\n", encoding="utf-8")

        def session(pairs: Sequence[tuple[str, str]], digest: str) -> tuple[list[bool], int]:
            """Compare a file for some pairs of states in a new session, and return the answers and the asked digests.

            `digest` is the digest of the file on the far host.
            """

            async def compared() -> tuple[list[bool], int]:
                """Take the states of the last session, compare, and keep the states for the next one."""
                near = farm_near.Near("", str(tree), socket_path, lambda: 1000.0, f"{tree}.lock")
                near.inputs.load(state, "token")
                far = mock.AsyncMock(return_value=({"digests": [digest]}, b""))
                with mock.patch.object(near, "ask", far):
                    answers = [await near.is_equal(str(outside), pair) for pair in pairs]
                near.inputs.save(state, "token")
                return answers, far.await_count

            return asyncio.run(compared())

        same = farm.path_digest(str(outside))
        first, second, compile_pair = ("f:1", FAR_FILE), ("f:1", "f:1:2:4"), ("", "")
        found = session([first, first], same)
        expect(f"a session compares a pair of states one time: {found}", found == ([True, True], 1))
        found = session([first], "a different digest")
        expect(f"the next session does not compare an equal pair again: {found}", found == ([True], 0))
        found = session([second, second], "a different digest")
        expect(f"a new state of the file gives a new compare: {found}", found == ([False, False], 1))
        found = session([second], same)
        expect(f"a session keeps no pair that was different: {found}", found == ([True], 1))
        asked = [session([compile_pair], same)[1] for _ in range(2)]
        expect(f"a path with no states is compared in each session: {asked}", asked == [1, 1])
        with mock.patch.object(farm, "MOST_EQUAL", 1):
            session([], same)
        found = session([second, first], same)
        expect(f"a session keeps the last equal files up to a bound: {found}", found == ([True, True], 1))


def memory_cases(expect: testing.Expect) -> None:
    """Hold the memory of the files outside the tree: one state and one compare for all tests of a session."""
    with planted_tree() as (tree, work):
        outside, inside = work / "outside", tree / "src.cpp"
        for path in (outside, inside):
            path.write_text("int one;\n", encoding="utf-8")
        asked: list[str] = []
        state_of = readset.state_of

        def counted(kind: str, path: str) -> str:
            """Hold the path of each state, and return the state."""
            asked.append(path)
            return state_of(kind, path)

        async def compared() -> tuple[list[str], int]:
            """Compare one read set three times in a session, and return the different paths and the asked digests."""
            near = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
            near.inputs.changes([])
            near.inputs.sent_at.clear()
            found = readset.ReadSet("far", 0, True, ["far"], [entry(outside, FAR_FILE), entry(inside, FAR_FILE)])
            far = mock.AsyncMock(return_value=({"digests": [farm.path_digest(str(outside))]}, b""))
            with mock.patch.object(near, "ask", far), mock.patch.object(readset, "state_of", counted):
                answers = [(await near.same_reads(found, 1))[1] for _ in range(3)]
            return answers, far.await_count

        answers, digests = asyncio.run(compared())
        counts = [asked.count(str(path)) for path in (outside, inside)]
        expect(f"three tests that read one equal file ask one digest: {answers}", (answers, digests) == ([""] * 3, 1))
        expect(
            f"a file outside has one state in a session, and a file of the tree one for each test: {counts}",
            counts == [1, 3],
        )


def host_cases(expect: testing.Expect) -> None:
    """Hold the files of a build that each host writes for itself, and the folder of the cache of Python."""
    names = (farm.LEVEL_FILE, farm.HOST_PROFILES_FOLDER)
    expect("the farm knows the files of a host", names == (x86level.CACHE_FILE, teststep.HOST_PROFILES_DIR))
    with planted_tree() as (tree, work), open_session(tree, work, lambda _: None) as handed:
        test = PlantedTest(tree, "test_host")
        level = tree / "build" / farm.LEVEL_FILE
        level.write_text("boot here - 4\n", encoding="utf-8")
        profile = tree / "build" / farm.HOST_PROFILES_FOLDER / "launch" / "one.profile"
        test.entries += [
            entry(level, "f:9:2:3"),
            entry(level, "f:9", readset.PROBE),
            entry(profile, readset.NOT_MEASURED, role=readset.FACT),
        ]
        is_far = test.run(handed) is not None
        expect("a test that reads the level or the profiles of its host can run there", is_far)
        known = readset.read(str(test.reads))
        held = [item for item in known.entries if item.path == str(level)] if known is not None else []
        is_near = [(item.kind, item.end) for item in held] == [(readset.READ, readset.signature(str(level)))]
        expect("the read set has the level file of this host", is_near)
        stored: dict[str, farm.State] = {f"build/{farm.LEVEL_FILE}": (1, 2, 3, 4), "build/other": (1, 2, 3, 4)}
        lists = [os.fsencode(tree / "build" / name) for name in (farm.LEVEL_FILE, "other")]
        found = [farm.changed_input(str(tree), b"read\t" + path, stored) for path in lists]
        expect(f"a level file that its host wrote is no changed input: {found}", found == ["", "build/other"])


def made_cases(expect: testing.Expect) -> None:
    """Hold a test that makes or removes a file there, and the files of a message in the far tree."""

    def made(path: Path, first: str, end: str) -> readset.Entry:
        """Return the entry of a path that the test changed while it ran."""
        return readset.Entry(readset.READ, readset.FACT, first, end, str(path))

    with planted_tree() as (tree, work), open_session(tree, work, lambda _: None) as handed:
        here, nowhere = tree / "build" / "state.db", tree / "build" / "nowhere.db"
        here.write_text("damaged\n", encoding="utf-8")
        finds = PlantedTest(tree, "test_finds")
        finds.entries.append(made(here, readset.ABSENT, FAR_FILE))
        expect("a file that the test made there and that is here makes it run here", finds.run(handed) is None)
        removes = PlantedTest(tree, "test_removes")
        removes.entries.append(made(nowhere, FAR_FILE, readset.ABSENT))
        expect("a test that removed a file there runs here", removes.run(handed) is None)
        makes = PlantedTest(tree, "test_makes")
        makes.entries.append(made(nowhere, readset.ABSENT, FAR_FILE))
        makes.record.parent.rename(tree / "build" / "moved")
        expect(
            "a file that the test made there and that is not here is the same, and the farm makes the folder of the record",
            makes.run(handed) is not None and makes.record.exists(),
        )
        timed, source = PlantedTest(tree, "test_timed"), tree / "build" / "timed.h"
        source.write_text("int timed;\n", encoding="utf-8")
        timed.needs.append(source)
        is_far = timed.run(handed) is not None
        times = [timed.far(path).stat().st_mtime for path in (source, timed.data)]
        expect(
            f"an input of a compile that goes over for a test has the time of its write: {times}",
            is_far and times[0] > times[1] == 0,
        )
    with tempfile.TemporaryDirectory(prefix="far-stored-") as far:
        stored: dict[str, farm.State] = {}
        farm.store_files(far, [("build/input", 0o644, 4, None)], b"text", stored)
        farm.store_files(far, [("build/lean", 0o755, 4, None)], b"lean", stored, 9000)
        source, lean = Path(far) / "build" / "input", Path(far) / "build" / "lean"
        data = lean.read_bytes()
        expect("a lean program has the length of the whole one", (data[:4], len(data)) == (b"lean", 9000))
        is_older = lean.stat().st_mtime == 0 < source.stat().st_mtime
        expect("a build of the far host makes a program of a test again, because each input is newer", is_older)


def ahead_cases(expect: testing.Expect) -> None:
    """Hold the files that go over at the end of a build, before a test asks for them."""
    with planted_tree() as (tree, work), open_session(tree, work, lambda _: None) as handed:
        test = PlantedTest(tree, "test_ahead")
        gone = PlantedTest(tree, "test_gone")
        is_there = test.run(handed) is not None and gone.run(handed) is not None
        gone.program.unlink()
        test.program.write_text("a program of the next build\n", encoding="utf-8")
        # A program with a later time counts as one that a link still writes, so it does not go over early.
        later = time.time() + 3600
        os.utime(test.program, (later, later))
        test.data.write_text("the next data\n", encoding="utf-8")
        source = tree / "build" / "made.h"
        source.write_text("int made;\n", encoding="utf-8")
        with mock.patch.dict(os.environ, handed):
            farm.announce_build(str(tree / "build-other"))
            with mock.patch.object(farm, "version", lambda: "a different text"):
                farm.announce_build(str(tree / "build"))
            # A compile on the far host gives a wrong send the time to arrive.
            compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
            is_kept = test.far(test.program).read_bytes() == b"a program\n"
            farm.announce_build(str(tree / "build"))
        paths_ahead = (test.program, test.data, source)
        is_ahead = wait_until(
            lambda: all(
                test.far(path).exists() and test.far(path).read_bytes() == path.read_bytes() for path in paths_ahead
            )
        )
        expect("a message of another build or of another text of the farm sends no program", is_there and is_kept)
        expect("the end of a build sends its inputs and each changed file of its tests, with no test", is_ahead)
        inode = test.far(test.program).stat().st_ino
        is_far = test.run(handed) is not None
        expect("the next test takes the file that went ahead", is_far and test.far(test.program).stat().st_ino == inode)
    problems: list[str] = []
    for path in (None, str(work / "no.socket")):
        with testing.environment_variable(farm.SOCKET_ENV, path):
            try:
                farm.announce_build(str(tree))
            except OSError as problem:
                problems.append(str(problem))
    expect(f"the message gives no error with no farm and with a farm that ended: {problems}", not problems)


def early_cases(expect: testing.Expect) -> None:
    """Hold the programs that go over after their link, with no end of a build and no test that asks for them."""
    with planted_tree() as (tree, work), open_session(tree, work, lambda _: None) as handed:
        test = PlantedTest(tree, "test_early")
        is_there = test.run(handed) is not None
        test.program.write_text("a program of the next build\n", encoding="utf-8")
        test.data.write_text("the next data\n", encoding="utf-8")
        is_early = wait_until(lambda: test.far(test.program).read_bytes() == test.program.read_bytes())
        expect("a program goes over soon after its link, while no build ended", is_there and is_early)
        is_kept = test.far(test.data).read_bytes() != test.data.read_bytes()
        expect("a file of data waits for the end of its build", is_kept)
        inode = test.far(test.program).stat().st_ino
        is_far = test.run(handed) is not None
        expect("the next test takes the early program", is_far and test.far(test.program).stat().st_ino == inode)
    with planted_tree() as (tree, _):
        inputs = farm.Inputs(str(tree))
        names = [str(tree / name) for name in ("old", "young", "same", "whole", "gone")]
        for path in names[:-1]:
            Path(path).write_text("a program\n", encoding="utf-8")
        for path in (names[0], names[2], names[3]):
            os.utime(path, (1, 1))
        inputs.extra = {path: path != names[3] for path in names}
        inputs.sent = {names[2]: farm.signature(os.lstat(names[2]))}
        found = [os.path.basename(path) for path in inputs.changed_programs(60.0)]
        expect(f"only a changed program that no link writes now is early: {found}", found == ["old"])


async def files_ahead(tree: Path, work: Path, is_far_asked: bool) -> list[str]:
    """Tell a near process the end of a build, and return the files that it sends for the tests of the build."""
    near = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
    near.inputs.extra = {str(tree / "build" / "test_one"): True, str(tree / "build-other" / "test_two"): True}
    sent = mock.AsyncMock()
    with (
        mock.patch.object(near, "send_file", sent),
        mock.patch.object(near.scans, "ask", mock.AsyncMock()),
        mock.patch.object(near.desk, "is_far_asked", return_value=is_far_asked),
        mock.patch.multiple(farm_near, AHEAD_S=SLOW_S, LOOK_S=SLOW_S / 10),
    ):
        await near.send_ahead("build")
    return [os.path.basename(call.args[0]) for call in sent.await_args_list]


def pause_cases(expect: testing.Expect) -> None:
    """Hold the files of the tests while a compile waits for the far host."""
    with planted_tree() as (tree, work):
        found = [asyncio.run(files_ahead(tree, work, is_far_asked)) for is_far_asked in (True, False)]
    expect(f"no file of a test goes ahead while a compile waits: {found}", found == [[], ["test_one"]])


def process_cases(expect: testing.Expect) -> None:
    """Hold the limit of open files of a far test, and the end of a process that leaves its session and environment."""
    with planted_tree() as (tree, work):
        mark = tree / "orphan"
        with open_session(tree, work, lambda _: None) as handed:
            limited = PlantedTest(tree, "test_limited")
            limited.open_files = 77
            limited.commands = "ulimit -Sn; "
            reply = limited.run(handed)
            expect("a far test has the limit of open files of its launcher here", bool(reply and b"77\n" in reply.out))
            leaves = PlantedTest(tree, "test_leaves")
            # The outer shell ends at once, so its child gets a new parent.
            orphan = f"echo $$ > {mark}; exec sleep {WAIT_S}"
            leaves.commands = f"setsid env -i sh -c '{orphan}' > /dev/null 2>&1 & sleep 0.2; "
            is_there = leaves.run(handed) is not None and wait_until(mark.exists)
            number = mark.read_text(encoding="ascii").strip()
            is_alive = is_running(number)
        expect(
            "the end of the session ends a process with no session and no environment of its test",
            is_there and is_alive and wait_until(lambda: not is_running(number)),
        )


def end_cases(expect: testing.Expect) -> None:
    """Hold a test whose launcher ends first: the test there ends too, also when it has children."""
    with planted_tree() as (tree, work), open_session(tree, work, lambda _: None) as handed:
        test = PlantedTest(tree, "test_endless")
        mark = tree / "pids"
        test.commands = f"sleep {WAIT_S} & echo $$ $! > {mark}.new; mv {mark}.new {mark}; wait"
        launcher = os.fork()
        if launcher == 0:
            test.run(handed)
            os._exit(0)
        is_started = wait_until(mark.exists)
        os.kill(launcher, signal.SIGKILL)
        os.waitpid(launcher, 0)
        numbers = mark.read_text(encoding="ascii").split()
        is_ended = wait_until(lambda: not any(is_running(number) for number in numbers))
        expect("the end of the launcher here ends each process of the test there", is_started and is_ended)
        test.commands = ""
        expect("a test whose launcher ended early stays here", test.run(handed) is None)


def wait_until(is_true: Callable[[], bool]) -> bool:
    """Wait until a condition holds, and tell if it did in WAIT_S."""
    end = time.monotonic() + WAIT_S
    while not is_true() and time.monotonic() < end:
        time.sleep(0.01)
    return is_true()


def is_running(number: str) -> bool:
    """Tell if a process runs.  A process that ended and that nobody waited for does not run."""
    try:
        return Path(f"/proc/{number}/stat").read_text(encoding="utf-8").rpartition(")")[2].split()[0] != "Z"
    except OSError:
        return False


def state_cases(expect: testing.Expect) -> None:
    """Hold the states of the files between the event loop, its threads and two sessions."""
    with planted_tree() as (tree, work):
        near = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
        outside = work / "outside"
        outside.write_text("good\n", encoding="utf-8")
        same = ({"digests": [farm.path_digest(str(outside))]}, b"")

        async def compared() -> list[bool]:
            """Compare a file two times in one state, and then in a new one."""
            with mock.patch.object(near, "ask", mock.AsyncMock(return_value=same)) as asked:
                found = [await near.is_equal(str(outside), ("one", "far")) for _ in range(2)]
                found.append(asked.await_count == 1)
                outside.write_text("bad\n", encoding="utf-8")
                return [*found, await near.is_equal(str(outside), ("two", "far"))]

        found = asyncio.run(compared())
        expect("a file outside the tree is compared one time for each state", found == [True, True, True, False])
        large = tree / "build" / "large.bin"
        with open(large, "wb") as handle:
            handle.truncate(farm.MOST_BODY_BYTES + 1)
        problem = ""
        try:
            asyncio.run(near.send_file(str(large), False))
        except farm.FarmError as error:
            problem = str(error)
        expect("a file that is too large for a message is an error of one test", "too large" in problem)

        class Late(dict[str, farm.State]):
            """The sent files, with one more that goes out just before a reader copies them."""

            def __iter__(self) -> Iterator[str]:
                """Hold the program of a test, and give the names."""
                inputs.hold(str(late), (1, 2, 3, 4), 7, True)
                return super().__iter__()

        late = tree / "build" / "late"
        late.write_text("a program\n", encoding="utf-8")
        inputs = farm.Inputs(str(tree))
        inputs.sent = Late()
        _, gone = inputs.changes(["build"])
        expect("a program that goes out during a scan is not gone", gone == [] and str(late) in inputs.extra)

        async def late_steps() -> list[str]:
            """Let the file of a test wait in each step of its send, and return the steps that the reason names."""
            owner = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
            job = {"build_dir": str(tree / "build"), "program": str(late), "state": "", "needs": []}
            owner.builds.add("build")
            full = asyncio.Event()
            owner.writer = mock.Mock(drain=full.wait)

            def slow(path: str) -> bytes:
                """Read a program slowly, as a strip of a large one does."""
                time.sleep(SLOW_S)
                return farm.read_file(path)

            with mock.patch.object(farm_near, "PREPARE_S", SLOW_S / 10), mock.patch.object(farm, "lean_bytes", slow):
                await owner.far_test(job)
                async with owner.send_turn.held(farm_near.LAST_TURN):
                    await asyncio.sleep(2 * SLOW_S)
                    await owner.far_test(job)
                await asyncio.sleep(0)
                # The file is in the pipe, and a test that needs it again waits for the same send.
                owner.inputs.forget([str(late.relative_to(tree))])
                await owner.far_test(job)
                full.set()
                await asyncio.gather(*owner.sending.values())
            return list(owner.reasons)

        named_first = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
        named_first.builds.add("build")
        state = (0, 0, 0, 0)
        named_first.steps = {("a", state, False): farm_near.TURN_STEP, ("b", state, True): farm_near.STRIP_STEP}
        first = [named_first.late_step("build", paths) for paths in ({"a", "b"}, {"a"}, {"c"})]
        wanted = [farm_near.STRIP_STEP, farm_near.TURN_STEP, farm_near.PIPE_STEP]
        expect("with two late files, the reason names the step of the one that is behind", first == wanted)
        steps = asyncio.run(late_steps())
        named = (farm_near.STRIP_STEP, farm_near.TURN_STEP, farm_near.PIPE_STEP)
        is_named = len(steps) == 3 and all(step in reason for step, reason in zip(named, steps, strict=True))
        expect(f"the reason of a late test names the step of its file: {steps}", is_named)

        async def waits() -> tuple[bool, set[str]]:
            """End a session while a file has the turn, and let a scan of a build take longer than a test waits."""
            owner = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")

            async def slow(_asked: list[str]) -> None:
                """Take longer than a test waits."""
                await asyncio.sleep(SLOW_S)

            job = {"build_dir": str(tree / "build"), "program": str(late), "state": "", "needs": []}
            with mock.patch.object(owner.scans, "run", slow), mock.patch.object(farm_near, "PREPARE_S", SLOW_S / 10):
                await owner.far_test(job)
                await owner.scanning["build"]
            with mock.patch.object(owner, "ask", mock.AsyncMock(return_value=({}, b""))):
                async with owner.send_turn.held(("a file", (0, 0, 0, 0), False)):
                    closing = asyncio.create_task(owner.close())
                    await asyncio.sleep(SLOW_S)
                    is_waiting = not closing.done()
                await closing
            return is_waiting, owner.builds

        is_waiting, builds = asyncio.run(waits())
        expect("the end of a session waits for a file that goes out", is_waiting)
        expect("a scan that is slower than the wait of a test counts for the next test", builds == {"build"})
        expect("a scan with earlier bytes of a file makes the file go over again", asyncio.run(overtaken(tree, work)))


def turn_cases(expect: testing.Expect) -> None:
    """Hold the sequence of the files on their way: the one that a test waits for goes before those that go ahead."""

    async def sent(tree: Path, work: Path) -> list[str]:
        """Queue five files ahead, ask for the fourth one and for a new one as a test does, and return the sequence."""
        near = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
        names: list[str] = []

        def write(data: bytes) -> None:
            """Hold the name of the file of a message."""
            names.append(farm.read_message(io.BytesIO(data))[0]["entries"][0][0])

        near.writer = mock.Mock(write=write, drain=mock.AsyncMock())
        paths = [tree / "build" / f"ahead {number}" for number in range(5)]
        for path in (*paths, tree / "build" / "wanted"):
            path.write_text("a file\n", encoding="utf-8")
        async with near.send_turn.held(farm_near.LAST_TURN):
            ahead: list[asyncio.Task[None]] = []
            # A thread reads each file, so the next one comes only when this one waits for its turn.
            for path in paths:
                ahead.append(asyncio.create_task(near.send_file(str(path), False)))
                while len(near.send_turn.waiting) < len(ahead):
                    await asyncio.sleep(0.001)
            wanted = [paths[3], tree / "build" / "wanted"]
            tests = [asyncio.create_task(near.send_file(str(path), False, is_wanted=True)) for path in wanted]
            while len(near.send_turn.waiting) < len(paths) + 1:
                await asyncio.sleep(0.001)
        await asyncio.gather(*ahead, *tests)
        left = (near.sending, near.steps, near.send_turn.wanted, near.send_turn.waiting)
        expect("no file is left in the queue", not any(left) and not near.send_turn.is_held)
        return [os.path.basename(name) for name in names]

    async def ended() -> list[str]:
        """End a caller that waits and one that just got its turn, and return the callers that held the lock."""
        turn: farm_near.Turn[str] = farm_near.Turn()
        held: list[str] = []

        async def hold(name: str) -> None:
            """Hold the lock for a moment."""
            async with turn.held(name):
                held.append(name)
                await asyncio.sleep(0)

        async with turn.held("first"):
            tasks = {name: asyncio.create_task(hold(name)) for name in ("a", "b", "c")}
            await asyncio.sleep(0)
            tasks["a"].cancel()
            await asyncio.sleep(0)
        # The end of the block gave the turn to b, which did not run yet.
        tasks["b"].cancel()
        await asyncio.gather(*tasks.values(), return_exceptions=True)
        async with turn.held("second"):
            tasks = {name: asyncio.create_task(hold(name)) for name in ("d", "e")}
            await asyncio.sleep(0)
            # The end of the block comes in the same step as the cancel, before d takes its key out.
            tasks["d"].cancel()
        await asyncio.gather(*tasks.values(), return_exceptions=True)
        async with turn.held("third"):
            alone = asyncio.create_task(hold("f"))
            await asyncio.sleep(0)
            alone.cancel()
        await asyncio.gather(alone, return_exceptions=True)
        await hold("last")
        return held

    with planted_tree() as (tree, work):
        found = asyncio.run(sent(tree, work))
        unread, texts = asyncio.run(asyncio.wait_for(failed_sends(tree, work), WAIT_S))
    expect(f"the error of a send whose only reader ended gives no traceback: {unread}", unread == [])
    expect(
        f"a send that fails tells a changed file from a lost connection: {texts}",
        len(texts) == 2 and "changed before" in texts[0] and "connection to the far host ended" in texts[1],
    )
    sequence = ["ahead 3", "wanted", "ahead 0", "ahead 1", "ahead 2", "ahead 4"]
    expect(f"a file that a test waits for goes first, also when it went ahead: {found}", found == sequence)
    found = asyncio.run(asyncio.wait_for(ended(), WAIT_S))
    expect(f"a caller that ends gives its turn to the next one: {found}", found == ["c", "e", "last"])


async def failed_sends(tree: Path, work: Path) -> tuple[list[str], list[str]]:
    """Let three sends fail: one whose reader ended, one of a file that changes, and one with no connection.

    Returns:
        The errors that nobody read, and the errors that the two readers got
    """
    near = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
    near.writer = mock.Mock(drain=mock.AsyncMock())
    unread: list[str] = []
    asyncio.get_running_loop().set_exception_handler(lambda _loop, context: unread.append(context["message"]))
    texts: list[str] = []
    for name in ("no reader", "changed", "no connection"):
        path = tree / "build" / name
        path.write_text("a file\n", encoding="utf-8")
        async with near.send_turn.held(farm_near.LAST_TURN):
            reader = asyncio.create_task(near.send_file(str(path), False))
            while not near.send_turn.waiting:
                await asyncio.sleep(0.001)
            if name == "no reader":
                reader.cancel()
                await asyncio.gather(reader, return_exceptions=True)
            if name == "no connection":
                near.writer = None
            else:
                path.write_text("a longer file\n", encoding="utf-8")
        while near.sending:
            await asyncio.sleep(0.001)
        [result] = await asyncio.gather(reader, return_exceptions=True)
        if isinstance(result, farm.FarmError):
            texts.append(str(result))
    # asyncio reports an error that nobody read when the task goes away.
    gc.collect()
    return unread, texts


async def overtaken(tree: Path, work: Path) -> bool:
    """Send a later state of a file for a test while a scan holds its earlier bytes, and tell if it counts as sent."""
    owner = farm_near.Near("", str(tree), str(work / "near.socket"), lambda: 1000.0, f"{tree}.lock")
    owner.writer = mock.Mock(drain=mock.AsyncMock())
    source = tree / "include" / "overtaken.h"
    source.parent.mkdir(exist_ok=True)
    source.write_text("earlier\n", encoding="utf-8")
    read_messages = farm.packed

    def slow(paths: Sequence[str], root: str) -> Iterator[tuple[list[list[object]], bytes]]:
        """Give the messages with the earlier bytes, after a test sent the later ones."""
        messages = list(read_messages(paths, root))
        source.write_text("later bytes\n", encoding="utf-8")
        asyncio.run_coroutine_threadsafe(owner.send_file(str(source), False), loop).result()
        yield from messages

    loop = asyncio.get_running_loop()
    no_rest = mock.AsyncMock(return_value=[])
    with mock.patch.object(farm, "packed", slow), mock.patch.object(owner, "leftovers", no_rest):
        await owner.scan([])
    return bool(owner.inputs.newest([str(source)]))


def near_cases(expect: testing.Expect) -> None:
    """Hold a test with no far host, a test with a lost near process, and a test of a commit with a different farm."""
    with planted_tree() as (tree, work):
        test = PlantedTest(tree, "test_near")
        lost = {farm.SOCKET_ENV: str(work / "no.socket")}
        expect("a test with a socket that does not answer runs here", test.run(lost) is None)
        lines: list[str] = []
        with farm_near.session("", tree, work, lines.append) as handed:
            expect("with no far host, a test runs here", test.run(handed) is None)
        expect("the last line counts the test", '"tests_here": 1, "tests_again": 0' in lines[-1])
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server:
            server.bind(str(work / "earlier.socket"))
            server.listen()

            def answer() -> None:
                """Answer one test as a near process that knows no test: with the nice value of a compile."""
                line, _ = server.accept()
                with line, line.makefile("rb") as stream:
                    farm.read_message(stream)
                    line.sendall(farm.encoded({"place": "here", "nice": 7}))

            before = os.getpriority(os.PRIO_PROCESS, 0)
            answering = threading.Thread(target=answer)
            answering.start()
            is_here = test.run({farm.SOCKET_ENV: str(work / "earlier.socket")}) is None
            answering.join()
        after = os.getpriority(os.PRIO_PROCESS, 0)
        expect(f"a test keeps its priority for each answer: {before} and {after}", is_here and before == after)


def lean_cases(expect: testing.Expect) -> None:
    """Hold the bytes of a program for the far host, of a file that is no program, and of a damaged program."""
    with planted_tree() as (_tree, work):
        text = work / "text"
        text.write_bytes(b"a text\n")
        damaged = work / "damaged"
        damaged.write_bytes(farm.ELF_MAGIC + b" and no more")
        expect("a file that is no program goes over as it is", farm.lean_bytes(str(text)) == b"a text\n")
        expect("a damaged program goes over as it is", farm.lean_bytes(str(damaged)) == damaged.read_bytes())
        program = os.path.realpath(sys.executable)
        lean = farm.lean_bytes(program)
        is_program = lean.startswith(farm.ELF_MAGIC) and b".debug_info" not in lean
        expect("a program goes over with no debug information", is_program and len(lean) <= os.path.getsize(program))


def desk_cases(expect: testing.Expect) -> None:
    """Hold the host that the desk picks for each test, and the places of the tests on the far host."""

    def hosts_of(counter: desk.Desk, count: int) -> list[bool]:
        """Start some tests that all run at one time, and return True for each one of the far host."""
        found = []
        with contextlib.ExitStack() as running:
            for _ in range(count):
                found.append(counter.takes_test("test"))
                running.enter_context(counter.tested("test", found[-1]))
        return found

    def opened(cpus: int, free_mb: int = 900_000) -> desk.Desk:
        """Return a desk with 100 CPUs here and a far host."""
        counter = desk.Desk(desk.Seats(100, 900_000), desk.Costs({"test": (100, 1.0)}))
        counter.open_far(cpus, free_mb, lambda: float(free_mb))
        return counter

    alone = desk.Desk(desk.Seats(100, 900_000), desk.Costs())
    expect("with no far host, each test runs here", hosts_of(alone, 3) == [False] * 3)
    even = hosts_of(opened(100), 100)
    expect(f"two equal hosts take the tests by turns: {sum(even)} of 100 there", even[:4] == [True, False] * 2)
    share = sum(hosts_of(opened(50), 90))
    expect(f"a host with half the CPUs takes a third of the tests: {share} of 90", abs(share - 30) <= 1)
    busy = opened(100)
    busy.near.other_tasks = lambda: 60.0
    first = hosts_of(busy, 61)
    expect(f"other work here sends the tests to the far host: {sum(first)} of 61", first == [True] * 61)
    full = opened(100, 1000)
    count = sum(hosts_of(full, 100))
    expect(f"the memory of the far host bounds its tests: {count}", 0 < count < 20)
    _ends(expect, opened(100))


def _ends(expect: testing.Expect, counter: desk.Desk) -> None:
    """Hold the place that a test gives back at its end on each host."""
    with counter.tested("test", True), counter.tested("test", False):
        held = (counter.far.running, sum(counter.far.held_mb), counter.tests_here)
    after = (counter.far.running, sum(counter.far.held_mb), counter.tests_here)
    expect(f"a test gives its place back at its end: {held}, {after}", (held, after) == ((1, 100, 1), (0, 0, 0)))


def launcher_cases(expect: testing.Expect) -> None:
    """Hold the words of a test that the launcher gives the farm, and each test that the launcher keeps here."""
    root = paths.REPO_ROOT
    with tempfile.TemporaryDirectory(prefix="far-words-") as build:
        program = f"{build}/test_words"
        Path(program).write_text("a program\n", encoding="utf-8")
        reads = readset.read_set_file(build, "test_words")
        os.makedirs(os.path.dirname(reads))

        def words_of(*entries: readset.Entry, status: int = 0, is_settled: bool = True) -> farm.Head | None:
            """Return the words of a test whose last run read some paths and ended with a status."""
            readset.write(reads, readset.ReadSet("version", status, is_settled, [program], list(entries)))
            return teststep.far_words(build, "test_words", program, [program], None)

        first = teststep.far_words(build, "test_words", program, [program], None)
        expect("a test with no read set of an earlier run runs here", first is None)
        alone = words_of()
        is_alone = alone is not None and (alone["program"], alone["needs"]) == (program, [])
        expect("a test that read no file needs only its program", is_alone)
        there, lost = entry(root / "README.md", FAR_FILE), entry(root / "no-file", FAR_FILE)
        outside, absent = entry(Path("/etc/passwd"), FAR_FILE), entry(root / "absent", readset.ABSENT)
        words = words_of(there, lost, outside, absent)
        expect(
            "a test needs each file of the tree that its last run read and that is there",
            words is not None and words["needs"] == [str(root / "README.md")] and words["reads_version"] == "",
        )
        expect("a test whose last run did not pass, such as a skip, runs here", words_of(there, status=77) is None)
        expect("a test whose last list is not settled runs here", words_of(there, is_settled=False) is None)
        opened = words_of(entry(Path(program), FAR_PROGRAM))
        expect("a test whose last run opened its program runs here", opened is None)
        limit = resource.getrlimit(resource.RLIMIT_NOFILE)[0]
        expect("a test gives its limit of open files", words is not None and words["open_files"] == limit)
        started = entry(Path(program), FAR_PROGRAM, readset.EXEC)
        expect("the start of a program is no open of it", words_of(started) is not None)
        leveled = teststep.far_words(build, "test_words", program, [program], None, has_level=True)
        probe = x86level.probe_file(build)
        expect("a test with a level needs the level probe", leveled is not None and leveled["needs"] == [probe])
        for listed in (".", "build/folder", "utils/__pycache__", ".github"):
            is_here = words_of(entry(root / listed, "d:0", readset.LIST)) is None
            expect(f"a test that listed the folder {listed} runs here", is_here)
        level = Path(build) / farm.LEVEL_FILE
        level.write_text("boot - 4\n", encoding="utf-8")
        with mock.patch.object(teststep, "__file__", f"{build}/utils/assay/loop/teststep.py"):
            sent = words_of(entry(level, FAR_FILE), entry(Path(program), FAR_PROGRAM, readset.EXEC))
        expect("the level file of this host does not go over", sent is not None and sent["needs"] == [])
        sources = words_of(entry(root / "utils" / "assay", "d:0", readset.LIST))
        expect("a test that listed a source folder can go to the far host", sources is not None)

        def script_words(state: str) -> farm.Head:
            """Return the words of a script test that read one file of the tree with a state."""
            words_of(entry(root / "README.md", state), entry(Path("/usr/bin/python3"), FAR_PROGRAM))
            words = teststep.far_words(build, "test_words", "/usr/bin/python3", ["/usr/bin/python3", "x.py"], None)
            return words or {}

        script, same, other = (script_words(state) for state in (FAR_FILE, FAR_FILE, "f:1:2:4"))
        expect("a script test has no program, and it can open its interpreter", script["program"] == "")
        is_state = script["state"] == same["state"] != other["state"]
        expect("the state of a script test follows the files of the tree that it read", is_state)
    lines: list[str] = []
    with planted_tree() as (tree, work):
        planted = tree / "build" / "test_planted"
        planted.write_bytes(Path("/usr/bin/true").read_bytes())
        planted.chmod(0o755)
        launcher = [sys.executable, "-S", str(root / "utils/bin/loop"), "test-step", "--build-dir", str(tree / "build")]

        def launch(environment: dict[str, str], *options: str, has_run: bool = True) -> int:
            """Run the planted program behind the launcher, and return the exit.

            With `has_run`, the program has the read set of an earlier pass.  The case writes it, because a launcher in
            a traced test cannot trace a test of its own (assay.loop.teststep).
            """
            if has_run:
                reads = readset.read_set_file(str(tree / "build"), planted.name)
                os.makedirs(os.path.dirname(reads), exist_ok=True)
                readset.write(reads, readset.ReadSet("version", 0, True, [str(planted)], []))
            words = [*launcher, *options, str(planted)]
            return subprocess.run(words, env={**os.environ, **environment}, check=False).returncode

        with open_session(tree, work, lines.append) as handed:
            exits = [launch(handed, has_run=False), launch(handed, "--far", "never"), launch(handed)]
        ended = json.loads(lines[-1].partition("ends: ")[2])
    asked = ended["tests_there"] + ended["tests_here"]
    expect(
        f"a first run and a run with --far never do not ask the farm, and a later run does: {exits}, {asked}",
        (exits, asked) == ([0, 0, 0], 1),
    )


def main(argv: Sequence[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    groups = (
        pass_cases,
        refused_cases,
        equal_cases,
        memory_cases,
        host_cases,
        made_cases,
        ahead_cases,
        early_cases,
        pause_cases,
        process_cases,
        end_cases,
        state_cases,
        turn_cases,
        near_cases,
        lean_cases,
        desk_cases,
        launcher_cases,
    )
    return testing.run(__name__.removeprefix("assay."), list(argv), groups)
