"""The test of the farm, which runs single compiles of a build on a second host (assay.loop.farm).

`guard selftest tests.loop.test_farm` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.

The far process of each case runs on this host, with a tree of its own beside the planted tree (OWN_HOST).  The planted
compiler is a script.  It copies its source to its object, it writes a dependency file when the command names one, and
it fails for a source with the word fail.  A compile must come back with its files, its two texts and its exit.  A
result from an old input must not come back, and a compile that the far host cannot give must run here.
"""

import asyncio
import contextlib
import errno
import io
import math
import mmap
import os
import socket
import tempfile
import threading
from collections.abc import Iterator, Mapping
from concurrent.futures import ThreadPoolExecutor
from dataclasses import asdict
from pathlib import Path
from typing import Self
from unittest import mock

from assay.core import jobserver, meter, paths, proc, testing
from assay.guard.engines.plugin import runner as plugin_runner
from assay.loop import database, desk, farm, farm_near, gate, heavy, machine, metrics
from assay.readers import sections

# The peak memory in KiB that each compile of a case here gives, and its cost as the desk keeps it: MB and seconds.
HERE_PEAK_KB = 250 << 10
HERE_COST = (250, 1.5)

# The most seconds that a case waits for a different process.  The gate runs many tests at one time, and a case then took
# 17 times longer than alone, so such a wait ends only when the event never comes.
WAIT_S = 300.0
# The planted compiler.  `-print-prog-name=NAME` gives the script itself, as the driver of a compiler gives a program.
COMPILER = """#!/bin/sh
case "$1" in -print-prog-name=*) echo "$0"; exit 0;; esac
output= ; deps= ; source=
while [ $# -gt 0 ]; do
  case "$1" in
    -o) output=$2; shift;;
    -MF) deps=$2; shift;;
    -c) source=$2; shift;;
    -fplugin-arg-crucible_quarantine-out=*) echo "a report" > "${1#*=}/a.0.quarantine";;
  esac
  shift
done
echo "the output text"
echo "the error text" >&2
grep -q lost "$source" && exit 1
[ -n "$deps" ] && printf '%s: %s \\\\\\n  %s\\n' "$output" "$source" "$PWD/include/part.h" > "$deps"
grep -q killed "$source" && echo "Killed signal terminated program cc1plus" >&2 && exit 1
grep -q crowded "$source" && echo "fatal error: a.o: No space left on device" >&2 && exit 1
grep -q silent "$source" && exit 0
grep -q fail "$source" && exit 3
cat "$source" include/part.h > "$output"
exit 0
"""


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
        (tree / "src" / "bad.cpp").write_text("fail\n", encoding="utf-8")
        (tree / "src" / "lost.cpp").write_text("lost\n", encoding="utf-8")
        (tree / "build" / "include").symlink_to(tree / "include")
        # The far process takes the meter of a compile from the tree.  A link inside the tree goes over as a link, so no
        # session of a case copies the package.
        package = tree / "utils" / "assay"
        package.mkdir(parents=True)
        for name in ("__init__.py", "core"):
            (package / name).symlink_to(paths.REPO_ROOT / "utils" / "assay" / name)
        compiler = work / "cc"
        compiler.write_text(COMPILER, encoding="utf-8")
        compiler.chmod(0o755)
        yield tree, work


def compile_words(tree: Path, name: str, output: str, has_deps: bool = True) -> list[str]:
    """Return the words of one planted compile of a source of the tree."""
    words = [str(tree.parent / "cc"), "-o", output, "-c", str(tree / "src" / name)]
    return [*words, "-MF", f"{output}.d"] if has_deps else words


def compiled(
    tree: Path, handed: dict[str, str], words: list[str], expects_error: bool = False, here_exit: int = 0
) -> farm.Reply | None:
    """Ask the farm for one compile in the build directory, and return its reply, or None for a compile here.

    A compile here gives the exit `here_exit` and the cost HERE_COST.  The farm gives the thread of such a compile a low
    priority, and no thread can raise its own again.  So each compile has a thread of its own.  On the thread of the
    test, each later process of the test had a tenth of the CPU time of its neighbors.
    """

    def ask() -> farm.Reply | None:
        """Take a place, and note the cost of a compile here."""
        with farm.placed(words, str(tree / "build"), {**os.environ, **handed}, None, expects_error) as place:
            place.note(here_exit, HERE_PEAK_KB, HERE_COST[1])
            return place.reply

    with ThreadPoolExecutor(max_workers=1) as asking:
        return asking.submit(ask).result()


def preload_cases(expect: testing.Expect) -> None:
    """Hold the library that a compile preloads: the hosts must have the same one, as for the compiler."""
    maps = Path("/proc/self/maps").read_text(encoding="utf-8", errors="surrogateescape").splitlines()
    libc = next(line.split()[-1] for line in maps if "/libc.so" in line)
    with planted_tree() as (tree, work), farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
        words = compile_words(tree, "a.cpp", "a.o")
        known = compiled(tree, {**handed, meter.PRELOAD_ENV: libc}, words)
        unknown = compiled(tree, {**handed, meter.PRELOAD_ENV: str(work / "none.so")}, words)
    expect("a compile that preloads a library of the two hosts goes to the far host", known is not None)
    expect("a compile that preloads a library that the hosts cannot compare runs here", unknown is None)


def reply_cases(expect: testing.Expect) -> None:
    """Hold the files, the texts, the exit and the cost of a far compile, with and without a dependency file."""
    with planted_tree() as (tree, work):
        lines: list[str] = []
        with farm_near.session(farm_near.OWN_HOST, tree, work, lines.append) as handed:
            expect(f"the farm starts: {lines}", list(handed) == [farm.SOCKET_ENV] == [meter.FARM_ENV])
            reply = compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
            object_file = tree / "build" / "a.o"
            expect(
                "a far compile gives its object, its dependency file, its two texts, its exit and its cost",
                reply is not None
                and (reply.exit_code, reply.out, reply.err) == (0, b"the output text\n", b"the error text\n")
                and object_file.read_bytes() == b"source a\npart 1\n"
                and "part.h" in (tree / "build" / "a.o.d").read_text(encoding="utf-8")
                and set(reply.cost) >= {"user_s", "system_s", "instructions", "peak_rss_kb"},
            )
            far = Path(f"{tree}{farm_near.OWN_SUFFIX}")
            expect("the far tree holds the sources", (far / "src" / "a.cpp").read_bytes() == b"source a\n")
            expect("the far tree holds no object", not (far / "build" / "a.o").exists())
            bad = compiled(tree, handed, compile_words(tree, "bad.cpp", "bad.o"))
            expect("a far compile with a dependency file and an error runs again here", bad is None)
            fixture = compiled(tree, handed, compile_words(tree, "bad.cpp", "bad.o", has_deps=False), True)
            expect(
                "a far compile with no dependency file gives its error, as a fixture that must not compile",
                fixture is not None and fixture.exit_code == 3 and fixture.err == b"the error text\n",
            )
        expect(f"the last line gives the counts: {lines[-1]}", '"there": 2' in lines[-1] and '"again": 1' in lines[-1])


def record_cases(expect: testing.Expect) -> None:
    """Hold the record of each compile of a session, and the facts of the far host."""
    found: list[tuple[farm.Head, list[farm_near.Compile]]] = []
    with planted_tree() as (tree, work):
        path = str(work / f"{tree.name}-{farm_near.SOCKET_NAME}")

        def keep(_counts: farm.Head) -> None:
            """Read the records at the end of the session."""
            found.append(farm_near.ended_jobs(path)[:2])

        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None, keep) as handed:
            compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
            compiled(tree, handed, compile_words(tree, "bad.cpp", "bad.o"), here_exit=1)
            compiled(tree, handed, compile_words(tree, "bad.cpp", "bad.o", has_deps=False), True)
        expect("the end of a session removes the file of its records", farm_near.ended_jobs(path) == ({}, [], []))
    facts, compiles = found[0]
    expect(f"the far host gives its facts: {facts}", facts == asdict(machine.read_machine()))
    rows = [(os.path.basename(item.name), item.is_fixture, item.is_far, item.exit_code) for item in compiles]
    expect(
        f"each compile gives its host and its exit, and one that ran again here gives two records: {rows}",
        rows
        == [("a.o", False, True, 0), ("bad.o", False, True, 3), ("bad.o", False, False, 1), ("bad.o", True, True, 3)],
    )
    here = next(item for item in compiles if not item.is_far)
    expect("a compile here gives its cost", (here.cpu_s, here.peak_kb) == (HERE_COST[1], HERE_PEAK_KB))
    expect("each compile has a wall time", all(item.wall_s > 0 for item in compiles))


def input_cases(expect: testing.Expect) -> None:
    """Hold that no result comes from an old input, and that a later session sends only a changed file."""
    with planted_tree() as (tree, work):
        part = tree / "include" / "part.h"
        far_part = Path(f"{tree}{farm_near.OWN_SUFFIX}") / "include" / "part.h"
        words = compile_words(tree, "a.cpp", "a.o")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            first = compiled(tree, handed, words)
            part.write_text("part 2\n", encoding="utf-8")
            second = compiled(tree, handed, words)
            expect(
                "a changed header that the far host does not have gives a compile here",
                first is not None and second is None,
            )
            fixture = compiled(tree, handed, compile_words(tree, "bad.cpp", "b.o", has_deps=False), True)
            third = compiled(tree, handed, words)
            expect(
                "a compile with no dependency file sends the changed header first, and the next compile runs there",
                fixture is not None and third is not None and far_part.read_bytes() == b"part 2\n",
            )
        kept = far_part.stat().st_ino
        (tree / "src" / "a.cpp").write_text("source b\n", encoding="utf-8")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            fourth = compiled(tree, handed, words)
            object_file = tree / "build" / "a.o"
            expect(
                "the next session sends the changed source, and it does not send the unchanged header again",
                fourth is not None
                and object_file.read_bytes() == b"source b\npart 2\n"
                and far_part.stat().st_ino == kept,
            )
        (work / f"tree-{farm_near.SOCKET_NAME}{farm_near.STATE_SUFFIX}").unlink()
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            fifth = compiled(tree, handed, words)
            expect(
                "a session with no state of the last one sends each input again",
                fifth is not None and far_part.stat().st_ino != kept,
            )


def start_cases(expect: testing.Expect) -> None:
    """Hold the first sync of a far tree with rests of an earlier use, and a far host that does not answer."""
    with planted_tree() as (tree, work):
        far = Path(f"{tree}{farm_near.OWN_SUFFIX}")
        rests = [far / "include" / "old.h", far / "build" / "layer-roots" / "old.h", far / "build" / "old.o"]
        for rest in rests:
            rest.parent.mkdir(parents=True, exist_ok=True)
            rest.write_text("old\n", encoding="utf-8")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
        kept = [rest.exists() for rest in rests]
        expect("the first sync removes each other input there, and no object", kept == [False, False, True])
        lines: list[str] = []
        (work / "ssh").write_text("#!/bin/sh\nexit 255\n", encoding="utf-8")
        (work / "ssh").chmod(0o755)
        with (
            testing.environment_variable("PATH", f"{work}{os.pathsep}{os.environ['PATH']}"),
            farm_near.session("no-host", tree, work, lines.append) as handed,
        ):
            lost = compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"))
        expect(f"a far host that does not answer leaves each compile here: {lines[-1]}", lost is None)


def scope_cases(expect: testing.Expect) -> None:
    """Hold the control group of the near process: directly below the user manager, where systemd-oomd ends no group."""
    words = farm_near.scope_words()
    if not words:
        expect("this host starts no scope, so the near process stays in the group of its caller", True)
        return
    shown = 'cat "/sys/fs/cgroup$(cut -d: -f3- /proc/self/cgroup)/cpu.weight" /proc/self/cgroup'
    weight, group = proc.run(proc.Command([*words, "sh", "-c", shown], timeout_s=proc.QUICK_S)).out.split()
    parent = Path(group.removeprefix("0::")).parent.name
    expect(
        f"the near process has the weight 1000 in a group directly below the user manager: {weight} in {parent}",
        weight == "1000" and parent == f"user@{os.getuid()}.service",
    )


def error_cases(expect: testing.Expect) -> None:
    """Hold a compile that must fail: its error comes back with its inputs, and a fatal error runs again here."""
    with planted_tree() as (tree, work), farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
        words = compile_words(tree, "bad.cpp", "b.o")
        error = compiled(tree, handed, words, expects_error=True)
        expect("a compile that must fail gives its error", error is not None and error.exit_code == 3)
        (tree / "include" / "part.h").write_text("part 2\n", encoding="utf-8")
        old = compiled(tree, handed, words, expects_error=True)
        expect("a compile that must fail with an old header there runs again here", old is None)
        lost = compiled(tree, handed, compile_words(tree, "lost.cpp", "l.o"), expects_error=True)
        expect("a compile that must fail and gives no list of its inputs runs again here", lost is None)
        good = compiled(tree, handed, compile_words(tree, "a.cpp", "a.o"), expects_error=True)
        expect("a compile that must fail and does not fail gives its exit", good is not None and good.exit_code == 0)


def report_cases(expect: testing.Expect) -> None:
    """Hold a parse: the report that the plugin wrote comes back, and no old report of the far host does.

    The far process of a test runs each command in the build directory of the near tree, so the two hosts share it.
    """
    with planted_tree() as (tree, work), farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
        folder = tree / "build" / farm.REPORT_FOLDER / "a.o"
        folder.mkdir(parents=True)
        (folder / f"old{farm.REPORT_SUFFIX}").write_text("old\n", encoding="utf-8")
        words = [*compile_words(tree, "a.cpp", "a.o"), f"{farm.REPORT_WORD}{folder}"]
        reply = compiled(tree, handed, words)
        found = sorted(path.name for path in folder.iterdir())
        expect(f"a far parse gives its report: {found}", reply is not None and found == [f"a.0{farm.REPORT_SUFFIX}"])
        times = tree / metrics.FOLDER / "2026-12" / "27" / f"one{metrics.SUFFIX}"
        times.parent.mkdir(parents=True)
        times.write_bytes(b"the times of a round")
        (tree / "test" / "test_a.cpp").write_text("test a\n", encoding="utf-8")
        seen = {path for path, _ in farm.Inputs(str(tree)).walk(["build"])}
        expect("no scan reads a report", bool(seen) and not any(farm.REPORT_FOLDER in path for path in seen))
        expect(
            "no scan reads the times of a landed round, and a scan reads each test",
            str(times) not in seen and str(tree / "test" / "test_a.cpp") in seen,
        )
    names = (farm.REPORT_WORD, farm.REPORT_SUFFIX, farm.REPORT_FOLDER)
    owned = (f"{plugin_runner.PLUGIN_ARGUMENT}out=", sections.REPORT_SUFFIX, str(sections.SYNTAX_DIRECTORY))
    expect(f"the farm has the names of the reports of the plugin: {names}", names == owned)


def plugin_cases(expect: testing.Expect) -> None:
    """Hold the rows of the plugin, which no dependency file names: a compile after a refresh sends the new rows."""
    with planted_tree() as (tree, work):
        folder = tree / "build" / farm.PLUGIN_FOLDER
        (folder / "rows").mkdir(parents=True)
        far_row = Path(f"{tree}{farm_near.OWN_SUFFIX}") / "build" / farm.PLUGIN_FOLDER / "rows" / "row.txt"
        words = compile_words(tree, "a.cpp", "a.o")
        with farm_near.session(farm_near.OWN_HOST, tree, work, lambda _: None) as handed:
            for text in ("row 1", "row 2"):
                (folder / "rows" / "row.txt").write_text(f"{text}\n", encoding="utf-8")
                (folder / "refresh.stamp").write_text(f"{text}\n", encoding="utf-8")
                reply = compiled(tree, handed, words)
                expect(
                    f"a compile after a refresh has {text} there",
                    reply is not None and far_row.read_text(encoding="utf-8") == f"{text}\n",
                )


def round_cases(expect: testing.Expect) -> None:
    """Hold the questions that one run answers together: each run starts after the questions that it answers."""
    runs: list[list[int]] = []

    async def ask_in_turns() -> list[int]:
        """Ask two questions at one time, then two more while the first run is active."""
        is_started, may_end = asyncio.Event(), asyncio.Event()

        async def run(items: list[int]) -> int:
            """Hold the questions of the run until the case lets it end, and give the number of the run."""
            runs.append(items)
            is_started.set()
            await may_end.wait()
            return len(runs)

        rounds = farm_near.Rounds(run)
        first = [asyncio.create_task(rounds.ask(item)) for item in (1, 2)]
        await is_started.wait()
        later = [asyncio.create_task(rounds.ask(item)) for item in (3, 4)]
        await asyncio.sleep(0)
        may_end.set()
        return await asyncio.gather(*first, *later)

    answers = asyncio.run(ask_in_turns())
    expect("one run answers the questions before it, and the next run the later ones", runs == [[1, 2], [3, 4]])
    expect("each question gets the answer of its own run", answers == [1, 1, 2, 2])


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


def known_cost_cases(expect: testing.Expect) -> None:
    """Hold the costs that the farm finds in the database of the gate: their names, a compile with an error, no table."""
    builds = {"default": "build"}
    with planted_tree() as (tree, work):
        near = farm_near.Near("", str(tree), str(work / "no-socket"), lambda: 1000.0, f"{tree}.lock")
        for output, exit_code in (("a.o", 0), ("bad.o", 1)):
            job = {"directory": str(tree / "build"), "outputs": [f"{output}.d", output], "expects_error": False}
            near.note(job, False, exit_code, 2.0, HERE_COST[1], HERE_PEAK_KB)
        jobs = gate.compile_jobs(tree, near.ended, "near", "far")
        for configuration, items in jobs.items():
            database.add_jobs(work / "logs" / "run-000001", configuration, items)
        database.add_jobs(work / "logs" / "run-000001", "other", jobs["default"])
        name = farm.job_name({"directory": str(tree / "build"), "outputs": ["a.o.d", "a.o"]})
        found = farm_near.known_costs(work, str(tree), builds)
        expect(
            f"the next session knows the cost of a good compile of a configuration that it builds: {found}",
            found == {name: HERE_COST} and near.desk.costs.known == found,
        )
        lines: list[str] = []
        with farm_near.session("", tree, work, lines.append, builds=builds):
            pass
        expect(f"the near process reads the costs at its start: {lines[-1]}", '"known_costs": 1' in lines[-1])
        with database.writing(work) as connection:
            connection.execute("DROP TABLE costs")
        said = io.StringIO()
        with contextlib.redirect_stderr(said):
            found = farm_near.known_costs(work, str(tree), builds)
        expect(
            f"a database with no table of the costs gives no cost and one line: {said.getvalue()}",
            found == {} and said.getvalue().count("\n") == 1 and "no such table" in said.getvalue(),
        )


def place_cases(expect: testing.Expect) -> None:
    """Hold the slot of a far compile, the compiles with no farm, and the file that names the far host."""
    with planted_tree() as (tree, work):
        words = compile_words(tree, "a.cpp", "a.o")
        expect("a compile with no farm runs here", compiled(tree, {}, words) is None)
        lost = {farm.SOCKET_ENV: str(work / "no.socket")}
        expect("a compile with a socket that does not answer runs here", compiled(tree, lost, words) is None)
        lines: list[str] = []
        with farm_near.session("", tree, work, lines.append) as handed:
            expect("with no far host, a compile gets its place here", compiled(tree, handed, words) is None)
            compiled(tree, handed, compile_words(tree, "bad.cpp", "bad.o"), here_exit=1)
        expect(f"the last line counts the compiles: {lines[-1]}", '"here": 2' in lines[-1])
        expect("a work directory with no database gives no cost", '"known_costs": 0' in lines[-1])
        expect("a work directory with no file names no far host", farm_near.configured_host(work) == "")
        (work / farm_near.HOST_FILE).write_text("far-host  a comment\n", encoding="utf-8")
        expect("the first word of the file names the far host", farm_near.configured_host(work) == "far-host")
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


def priority_cases(expect: testing.Expect) -> None:
    """Hold the priority of a compile here: a low one with a farm, and no change with no farm.

    The value belongs to one thread, so each compile runs in a thread of its own.
    """
    with planted_tree() as (tree, work):
        words = compile_words(tree, "a.cpp", "a.o")

        def nice_beside(handed: dict[str, str]) -> int:
            """Return the nice value of a thread in the block of a compile here."""
            found: list[int] = []

            def ask() -> None:
                """Take a place, and read the value."""
                with farm.placed(words, str(tree / "build"), {**os.environ, **handed}, None):
                    found.append(os.getpriority(os.PRIO_PROCESS, 0))

            asking = threading.Thread(target=ask)
            asking.start()
            asking.join()
            return found[0]

        own = os.getpriority(os.PRIO_PROCESS, 0)
        expect("a compile with no farm keeps its priority", nice_beside({}) == own)
        with farm_near.session("", tree, work, lambda _line: None) as handed:
            expect("a compile of the farm here gets a low priority", nice_beside(handed) == max(own, desk.COMPILE_NICE))
            kept_here = compiled(tree, handed, words) is None
        expect(
            "the caller keeps its priority, also after a compile of the test here",
            kept_here and os.getpriority(os.PRIO_PROCESS, 0) == own,
        )


def load_cases(expect: testing.Expect) -> None:
    """Hold the load: the count of the compiles here goes to a file, and the reader takes it off the tasks of the host."""
    with planted_tree() as (tree, work):
        words = compile_words(tree, "a.cpp", "a.o")
        with farm_near.session("", tree, work, lambda _line: None) as handed:
            count = farm_near.status_file(handed[farm.SOCKET_ENV], farm_near.LOAD_SUFFIX)
            read = farm_near.other_tasks(handed[farm.SOCKET_ENV])

            def is_count(wanted: int) -> bool:
                """Wait until the file holds a count."""
                return testing.wait_until(
                    lambda: count.is_file() and count.read_text().split()[:1] == [str(wanted)], WAIT_S
                )

            def compile_here() -> None:
                """Hold a place here until the test saw its count."""
                with farm.placed(words, str(tree / "build"), {**os.environ, **handed}, None):
                    seen.append(is_count(1))
                    with mock.patch.object(heavy, "runnable_tasks", lambda: 7.0):
                        seen.append(read() == 6.0)

            seen: list[bool] = []
            compiling = threading.Thread(target=compile_here)
            compiling.start()
            compiling.join()
            expect("the file holds the count of the compiles here, and the reader takes it off", seen == [True, True])
            expect("the count falls at the end of the compile", is_count(0))
        expect("the file goes at the end of the session", not count.exists())
        with mock.patch.object(heavy, "runnable_tasks", lambda: 7.0):
            expect("with no file, the reader gives each task of the host", read() == 7.0)
            near = farm_near.Near("", str(tree), str(work / "no-socket"), lambda: 1000.0, f"{tree}.lock")
            near.desk.near.running = 9
            expect("compiles that wait for the disk do not give the host more places", near.other_work() == 0.0)
            near.desk.near.running = 0
            clock = [0.0]
            near.starved = heavy.Starved(lambda: clock[0])
            with mock.patch.object(heavy, "asking_tests", lambda _pool: {"a.lease": 2}):
                expect("tests that wait take no place from the only host", near.other_work() == 7.0)
                near.desk.open_far(4, 4000, lambda: 4000.0)
                expect("an ask that just began takes no place either", near.other_work() == 7.0)
                clock[0] = heavy.STARVED_S
                expect("with a far host, they take each place but the least part", near.other_work() == math.inf)
                near.desk.near.running = max(1, near.desk.near.count // 16)
                expect("the host then takes no other compile", not near.desk.near.has_place())


class ProbeGate(gate.Gate):
    """A gate that runs no step.  Its verdict names the variables of the farm that each step gets."""

    def check_with(self, candidate: gate.Candidate, is_retry: bool, handed: Mapping[str, str]) -> gate.Verdict:
        """Return a verdict with the names of the handed variables as its configurations."""
        return gate.Verdict(tuple(handed), (), 0.0)


def code_cases(expect: testing.Expect) -> None:
    """Hold the huge pages of the code of a compiler: one advice for each whole page, and no error for another file."""
    advices: list[tuple[int, int, int]] = []

    class Mapped:
        """A mapping of a file that notes each advice, and that refuses the third one."""

        def __init__(self, _descriptor: int, _length: int, flags: int, prot: int) -> None:
            """Take the words of a mapping of code."""
            self.is_code = flags == mmap.MAP_PRIVATE and prot == mmap.PROT_READ | mmap.PROT_EXEC

        def __enter__(self) -> Self:
            """Return the mapping."""
            return self

        def __exit__(self, *_: object) -> None:
            """End the mapping."""

        def __len__(self) -> int:
            """Return the size of the file."""
            return size

        def madvise(self, advice: int, start: int, length: int) -> None:
            """Note an advice."""
            advices.append((advice, start, length))
            if not self.is_code or len(advices) == refused_at:
                raise OSError(errno.EINVAL, "the kernel has no huge page for the file")

    page = farm.HUGE_PAGE_BYTES
    with tempfile.TemporaryDirectory(prefix="farm-code-") as folder:
        program = Path(folder) / "cc1plus"
        program.write_bytes(b"code")
        counts = []
        for size, refused_at in ((3 * page + 5, 0), (3 * page, 2), (page - 1, 0)):
            advices.clear()
            with mock.patch.object(mmap, "mmap", Mapped):
                counts.append((farm.hold_code(str(program)), list(advices)))
        whole = [(farm.MADV_COLLAPSE, at * page, page) for at in range(3)]
        expect(
            f"each whole huge page of a program gets one advice, up to the first one that the kernel refuses: {counts}",
            counts == [(3, whole), (1, whole[:2]), (0, [])],
        )
        (Path(folder) / "empty").touch()
        expect(
            "a small file, an empty file and an absent one keep their pages, with no error",
            [farm.hold_code(str(Path(folder) / name)) for name in ("cc1plus", "empty", "absent")] == [0, 0, 0],
        )
        driver = Path(folder) / "driver"
        driver.write_text(f"#!/bin/sh\necho run >> {folder}/runs\necho {program}\n", encoding="utf-8")
        driver.chmod(0o755)
        held: list[str] = []

        def hold(path: str) -> int:
            """Note a program, and count one page."""
            held.append(Path(path).name)
            return 1

        with mock.patch.object(farm, "hold_code", hold):
            counted = [farm.hold_compiler(str(driver)) for _ in range(2)]
        expect(
            f"each program of a compiler gets huge pages, one time in a process: {held}",
            counted == [4, 4] and held == ["driver", "cc1plus", "cc1plus", "cc1plus"],
        )
        expect("a compiler that does not start changes nothing", farm.hold_compiler(f"{folder}/none") == 0)


def gate_cases(expect: testing.Expect) -> None:
    """Hold the farm of a check, with and without a far host, and the memory that the leases of its steps reserve."""
    candidate = gate.Candidate("", "", ())
    with planted_tree() as (tree, work):
        probe = ProbeGate(work, work, 1, False)
        named = probe.check(candidate, False).configurations
        expect("a check with no host file gives its steps the farm", named == (farm.SOCKET_ENV,))
        (work / farm_near.HOST_FILE).write_text(f"{farm_near.OWN_HOST}\n", encoding="utf-8")
        with mock.patch.object(farm_near, "session", wraps=farm_near.session) as opened:
            named = probe.check(candidate, False).configurations
        expect("a check with a host file gives its steps the farm", named == (farm.SOCKET_ENV,))
        host = opened.call_args.args[0]
        expect(f"the session of that check goes to the host of the file: {host}", host == farm_near.OWN_HOST)
        for environment, wanted in (
            ({}, heavy.gb_per_job_of(gate.ALWAYS)),
            ({farm.SOCKET_ENV: "a socket"}, heavy.PLACED_GB_PER_JOB),
        ):
            value = gate.Step(probe, candidate, environment).gb_per_job(gate.ALWAYS)
            expect(f"a lease of a step with the variables {list(environment)} reserves {wanted} GB", value == wanted)
        own = ProbeGate(work, work, 1, False, own_tree=tree).check(candidate, False).configurations
        expect("a check in a tree of its caller gives its steps no farm", own == ())
    named_locks = [
        gate.lane_lock(name(lane)) == gate.lock_name(lane)
        for lane in range(3)
        for name in (gate.tree_name, gate.base_tree_name)
    ]
    expect("the far process shares the lock that a gate of that host holds for the tree", all(named_locks))


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    replies = (reply_cases, record_cases)
    inputs = (*replies, input_cases, start_cases, error_cases, report_cases, plugin_cases, round_cases, order_cases)
    # The other cases change the priority of this process, so its case comes first.
    places = (priority_cases, load_cases, place_cases, wait_cases)
    groups = (*places, *inputs, scope_cases, preload_cases, known_cost_cases, code_cases, gate_cases)
    return testing.run(__name__.removeprefix("assay."), argv, groups)
