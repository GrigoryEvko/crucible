"""The test of the driver of a parse build (assay.loop.syntax).

`guard selftest tests.loop.test_syntax` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The cases hold the words of a parse and the native flags of a cross compiler.
They also hold the refusal of a build that is no parse build.  Other cases
parse one unit with a planted compiler that writes a report, and hold the
check of a planted parse build, which parses nothing.
"""

import contextlib
import io
import os
import signal
import tempfile
import threading
import time
from collections.abc import Iterator
from pathlib import Path
from unittest import mock

from assay.core import configuration as build_config
from assay.core import jobserver, meter, testing
from assay.guard.engines.plugin import runner as plugin_runner
from assay.loop import farm, syntax
from assay.readers import cmake, compdb, ninja, sections

# A compiler that writes one report file into the directory of its plugin argument out=, and a dependency file with
# the source when the words give -MF.  It exits 3 for a unit named bad.cpp, with its settings of glibc on standard error,
# and it exits 0 with no file for quiet.cpp.
FAKE_COMPILER = """
import os, pathlib, sys
if "quiet.cpp" in sys.argv:
    sys.exit(0)
out= next(word.split("=", 1)[1] for word in sys.argv if word.startswith("-fplugin-arg-crucible_quarantine-out="))
pathlib.Path(out).mkdir(parents=True, exist_ok=True)
(pathlib.Path(out) / "a.cpp.0000000000000000.quarantine").write_text("# unit a.cpp\\n", encoding="utf-8")
if "-MF" in sys.argv:
    source = next(word for word in sys.argv if word.endswith(".cpp"))
    pathlib.Path(sys.argv[sys.argv.index("-MF") + 1]).write_text(f"a.o: {source}\\n", encoding="utf-8")
if "bad.cpp" in sys.argv:
    sys.stderr.write(f"heap {os.environ.get('GLIBC_TUNABLES')}\\n")
    sys.exit(3)
"""


# A cmake for `cmake --build` and for the configure `cmake BUILD`.  The configure writes the word configure to calls.txt
# and writes the graph.  `cmake --build` writes its targets to calls.txt, and it fails with the error of Ninja when the
# build has no graph.  Then it configures the build again, as Ninja does before each build after a change of a glob or
# a CMake file.  The graph then names only the new input target.  The cmake refuses a target that the new graph does
# not name, with the error of Ninja.
FAKE_CMAKE = """
import pathlib, sys
words = sys.argv[1:]
if "--build" not in words:
    build = pathlib.Path(words[-1])
    with (build / "calls.txt").open("a", encoding="utf-8") as calls:
        calls.write("configure\\n")
    (build / "build.ninja").write_text("build cmake_object_order_depends_target_new: phony\\n", encoding="utf-8")
    sys.exit(0)
build = pathlib.Path(words[words.index("--build") + 1])
targets = words[words.index("--target") + 1 :]
with (build / "calls.txt").open("a", encoding="utf-8") as calls:
    calls.write(" ".join(targets) + "\\n")
graph = build / "build.ninja"
if not graph.is_file():
    print("ninja: error: loading 'build.ninja': No such file or directory")
    sys.exit(1)
graph.write_text("build cmake_object_order_depends_target_new: phony\\n", encoding="utf-8")
unknown = [target for target in targets if target != "build.ninja" and f"build {target}:" not in graph.read_text()]
if unknown:
    print(f"ninja: error: unknown target '{unknown[0]}'")
    sys.exit(1)
"""


def word_cases(expect: testing.Expect) -> None:
    """Hold the words of the parse of a compile command."""
    report = Path("/build/quarantine/syntax/a.o")
    words = ("g++", "-DX", "-MD", "-MT", "a.o", "-MF", "a.d", "-march=native", "-o", "a.o", "-c", "a.cpp")
    parsed = syntax.parse_words(words, report)
    expect(
        "a parse drops -c, the output and the dependency file, writes its own dependency file, and adds the report "
        "argument last",
        parsed
        == [
            "g++",
            "-DX",
            "-march=native",
            "a.cpp",
            "-fsyntax-only",
            "-MD",
            "-MF",
            str(report / syntax.DEPENDENCY_FILE),
            "-fdiagnostics-color=never",
            f"{plugin_runner.PLUGIN_ARGUMENT}out={report}",
        ],
    )
    native_dropped = syntax.parse_words(words, report, drops_native=True)
    expect(
        "a parse for a compiler that refuses -march=native drops the native flag",
        "-march=native" not in native_dropped and "a.cpp" in native_dropped,
    )


def native_cases(expect: testing.Expect) -> None:
    """Hold the test of a compiler that refuses -march=native."""
    with tempfile.TemporaryDirectory(prefix="syntax-native-") as scratch_text:
        scratch = Path(scratch_text)
        native = testing.planted_program(scratch, "native-g++", "import sys\nsys.exit(0)\n")
        cross = testing.planted_program(
            scratch, "cross-g++", "import sys\nsys.exit(1 if '-march=native' in sys.argv else 0)\n"
        )
        expect("a compiler that takes -march=native does not refuse it", not syntax.refuses_native(native))
        expect("a cross compiler refuses -march=native", syntax.refuses_native(cross))
        expect("a compiler that cannot run refuses it", syntax.refuses_native(str(scratch / "missing-g++")))


def build_cases(expect: testing.Expect) -> None:
    """Hold the refusal of a build that is no parse build."""
    with tempfile.TemporaryDirectory(prefix="syntax-build-") as scratch_text:
        scratch = Path(scratch_text)
        cmake.plant(scratch, cache={build_config.SYNTAX_OPTION: ("BOOL", "OFF")})
        try:
            syntax.units_of(scratch, scratch)
            is_refused = False
        except syntax.ParseError as problem:
            is_refused = build_config.SYNTAX_OPTION in str(problem) and "preset" in str(problem)
        expect("a build that is no parse build is refused, with the option and the presets", is_refused)
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as errors:
            status = syntax.run(scratch, scratch, 2)
        expect(
            "the run of a build that is no parse build exits 1", status == 1 and "no parse build" in errors.getvalue()
        )


def stale_graph_cases(expect: testing.Expect) -> None:
    """Hold the build of the input targets of a warm build.  Its graph names a target that a configure removes.

    A build with a cache and no graph gets a configure before the build of its graph.
    """
    with tempfile.TemporaryDirectory(prefix="syntax-stale-") as scratch_text:
        scratch = Path(scratch_text)
        cmake.plant(scratch, cache={"CMAKE_COMMAND": testing.planted_program(scratch, "cmake", FAKE_CMAKE)})
        (scratch / ninja.GRAPH_NAME).write_text(
            "build cmake_object_order_depends_target_old: phony\n", encoding="utf-8"
        )
        try:
            syntax.build_input_targets(scratch, 1)
            problem_text = ""
        except syntax.ParseError as problem:
            problem_text = str(problem)
        expect("the build of the input targets of a stale graph succeeds", problem_text == "")
        calls = (scratch / "calls.txt").read_text(encoding="utf-8").splitlines()
        expect(
            "the run builds build.ninja first, and then only the input target of the new graph",
            calls == [syntax.REGENERATE_TARGET, "cmake_object_order_depends_target_new"],
        )
    with tempfile.TemporaryDirectory(prefix="syntax-no-graph-") as scratch_text:
        scratch = Path(scratch_text)
        cmake.plant(scratch, cache={"CMAKE_COMMAND": testing.planted_program(scratch, "cmake", FAKE_CMAKE)})
        try:
            syntax.build_input_targets(scratch, 1)
            problem_text = ""
        except syntax.ParseError as problem:
            problem_text = str(problem)
        calls_file = scratch / "calls.txt"
        calls = calls_file.read_text(encoding="utf-8").splitlines() if calls_file.is_file() else []
        expect(
            f"a build with a cache and no graph, as an interrupted configure leaves it, gets a configure first, and "
            f"then the run builds build.ninja and the input target: the calls {calls} and the problem {problem_text!r}",
            problem_text == ""
            and calls == ["configure", syntax.REGENERATE_TARGET, "cmake_object_order_depends_target_new"],
        )


def parsed_unit(unit: syntax.Unit, build: Path, enforce: str) -> tuple[syntax.Parsed, list[str], str, Path]:
    """Parse one unit with no native refuser, and return the result, the words, the key and the report directory."""
    report_dir = sections.report_directory(build, unit.object_path)
    words = syntax.parse_words(unit.words, report_dir)
    key = syntax.words_key(words, enforce)
    return syntax.parse_unit(unit, words, key, report_dir, threading.Event()), words, key, report_dir


def unit_cases(expect: testing.Expect) -> None:
    """Hold the parse of one unit: its report directory, its stamp, a unit that does not parse, and a kept report."""
    import os

    with tempfile.TemporaryDirectory(prefix="syntax-unit-") as scratch_text:
        scratch = Path(scratch_text)
        compiler = testing.planted_program(scratch, "g++", FAKE_COMPILER)
        source = scratch / "a.cpp"
        source.write_text("int a;\n", encoding="utf-8")
        os.utime(source, ns=(1, 1))
        build = scratch / "build"
        good = syntax.Unit(build / "t.dir" / "a.cpp.o", "s1", (compiler, "-c", "a.cpp", "-o", "a.o"), str(scratch))
        parsed, _, key, report_dir = parsed_unit(good, build, "e1")
        expect("a unit that parses exits 0", parsed.exit == 0)
        expect(
            "a unit that parses gives its report and its stamp to the reader",
            sections.read_report(report_dir) == sections.Section("s1", ()),
        )
        expect(
            "the report of a parse stays with the same key and stamp, and with no dependency newer than the parse",
            syntax.is_kept(good, report_dir, key, {}),
        )
        expect("a different key gives a new parse", not syntax.is_kept(good, report_dir, key + "0", {}))
        stamped = syntax.Unit(good.object_path, "s2", good.words, good.directory)
        expect("a different stamp gives a new parse", not syntax.is_kept(stamped, report_dir, key, {}))
        os.utime(source)
        expect("a dependency newer than the parse gives a new parse", not syntax.is_kept(good, report_dir, key, {}))
        os.utime(source, ns=(1, 1))
        source.unlink()
        expect("a dependency that does not exist gives a new parse", not syntax.is_kept(good, report_dir, key, {}))
        bad = syntax.Unit(build / "t.dir" / "bad.cpp.o", "s1", (compiler, "-c", "bad.cpp"), str(scratch))
        failed, _, bad_key, bad_dir = parsed_unit(bad, build, "e1")
        expect(
            "a unit that does not parse gives its exit, and the run writes no stamp and no key for it",
            failed.exit == 3
            and not (bad_dir / sections.STAMP_FILE).exists()
            and not (bad_dir / syntax.KEY_FILE).exists()
            and not syntax.is_kept(bad, bad_dir, bad_key, {}),
        )
        expect(f"a parse gets a heap with huge pages: {failed.errors!r}", failed.errors == f"heap {meter.HUGE_HEAP}\n")
        quiet = syntax.Unit(build / "t.dir" / "quiet.cpp.o", "s1", (compiler, "-c", "quiet.cpp"), str(scratch))
        quiet_dir = sections.report_directory(build, quiet.object_path)
        quiet_dir.mkdir(parents=True)
        old = quiet_dir / f"quiet{sections.REPORT_SUFFIX}"
        old.write_text("# unit quiet.cpp\n", encoding="utf-8")
        silent, _, quiet_key, _ = parsed_unit(quiet, build, "e1")
        expect(
            "a parse that exits 0 with no report is an error, and the old report goes and gets no stamp",
            silent.exit != 0
            and "no report" in silent.errors
            and not old.exists()
            and not (quiet_dir / sections.STAMP_FILE).exists()
            and not syntax.is_kept(quiet, quiet_dir, quiet_key, {}),
        )
        syntax.prune_reports(build, {report_dir})
        expect(
            "the prune removes the report directory of a unit that the build does not have, and keeps the others",
            report_dir.is_dir() and not bad_dir.exists(),
        )


def far_cases(expect: testing.Expect) -> None:
    """Hold a parse that the farm runs on the second host: its exit, its text and its CPU time are those of the reply."""
    place = farm.Place()
    cost = {"user_s": 1.5, "system_s": 0.5}
    heaps: set[str | None] = set()

    @contextlib.contextmanager
    def placed(_words: list[str], _folder: str, environment: dict[str, str], _limit_s: int) -> Iterator[farm.Place]:
        """Give the planted place, and keep the settings of glibc of the parse."""
        heaps.add(environment.get(meter.TUNABLES_ENV))
        yield place

    with (
        tempfile.TemporaryDirectory(prefix="syntax-far-") as scratch_text,
        mock.patch.object(farm, "placed", placed),
    ):
        build = Path(scratch_text) / "build"
        unit = syntax.Unit(build / "t.dir" / "a.cpp.o", "s1", ("no-compiler", "-c", "a.cpp"), scratch_text)
        report_dir = sections.report_directory(build, unit.object_path)
        place.reply = farm.Reply(3, b"", b"an error of the far host\n", cost)
        failed = parsed_unit(unit, build, "e1")[0]
        place.reply = farm.Reply(0, b"", b"", cost)
        without = parsed_unit(unit, build, "e1")[0]
        is_stamped = (report_dir / sections.STAMP_FILE).exists()
    expect(
        f"a far parse gives its exit, its error text and its CPU time: {failed.exit}, {failed.errors!r}, {failed.cpu_s}",
        (failed.exit, failed.errors, failed.cpu_s) == (3, "an error of the far host\n", 2.0),
    )
    expect("a far parse that exits 0 with no report gets no stamp", without.exit != 0 and not is_stamped)
    expect(f"a far parse gets a heap with huge pages: {heaps}", heaps == {meter.HUGE_HEAP})


# A cmake that builds the input target as a configure after a change of the plugin does.  After --build, it writes the
# new stamp into the compile database of the build directory.
RECONFIGURE_CMAKE = """
import pathlib, sys
database = pathlib.Path(sys.argv[sys.argv.index("--build") + 1]) / "compile_commands.json"
database.write_text(database.read_text().replace("stamp=0ld0ld", "stamp=fe5hfe5h"))
"""
# A ninja that gives the object of the planted build as the one input of the target all.
INPUTS_NINJA = """
import pathlib, sys
build = pathlib.Path(sys.argv[sys.argv.index("-C") + 1])
print(build / "t.dir" / "a.cpp.o")
"""


def planted_build(scratch: Path, cmake_text: str = RECONFIGURE_CMAKE) -> tuple[Path, str]:
    """Plant a parse build of one unit a.cpp in a scratch directory, and return the build and the object of the unit.

    The cmake of the build writes a new stamp into the compile database at its first build of the input targets.  A
    configure after a change of the plugin does the same.  `cmake_text` is the program of that cmake.
    """
    build = scratch / "build"
    build.mkdir()
    compiler = testing.planted_program(scratch, "g++", FAKE_COMPILER)
    cmake.cache_file(build).write_text("")
    cmake.plant(
        build,
        cache={
            build_config.SYNTAX_OPTION: ("BOOL", "ON"),
            "CMAKE_GENERATOR": "Ninja",
            "CMAKE_MAKE_PROGRAM": testing.planted_program(scratch, "ninja", INPUTS_NINJA),
            "CMAKE_COMMAND": testing.planted_program(scratch, "cmake", cmake_text),
        },
    )
    output = str(build / "t.dir" / "a.cpp.o")
    arguments = [compiler, f"{plugin_runner.PLUGIN_ARGUMENT}stamp=0ld0ld", "-c", "a.cpp", "-o", output]
    compdb.plant(
        build,
        [{"directory": str(scratch), "file": str(scratch / "a.cpp"), "arguments": arguments, "output": output}],
    )
    ninja.plant_graph(build, f"rule phony_rule\n  command = true\nbuild {syntax.INPUT_PREFIX}t: phony_rule\n")
    return build, output


def stamp_cases(expect: testing.Expect) -> None:
    """Hold the stamp of a run after a change of the plugin: the run reads the compile commands after step 1."""
    with tempfile.TemporaryDirectory(prefix="syntax-stamp-") as scratch_text:
        scratch = Path(scratch_text)
        build, output = planted_build(scratch)
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as errors:
            status = syntax.run(build, scratch, 2)
        section = sections.read_report(sections.report_directory(build, output))
        expect(
            "a run after a change of the plugin writes the stamp that the input targets gave the compile database",
            status == 0 and section is not None and section.stamp == "fe5hfe5h" and not errors.getvalue(),
        )


# A compiler whose parse of a.cpp tells its start, and writes a file at its end after a long time.  The probe of the
# native target gets its answer at once.
SLOW_COMPILER = """
import pathlib, sys, time
if "a.cpp" not in sys.argv:
    sys.exit(0)
pathlib.Path("started").write_text("")
time.sleep(30)
pathlib.Path("ended").write_text("")
"""


def stop_cases(expect: testing.Expect) -> None:
    """Hold the interrupt of a run while a parse runs: the parse ends then, and not at its own end."""
    with tempfile.TemporaryDirectory(prefix="syntax-stop-") as scratch_text:
        scratch = Path(scratch_text)
        build, _ = planted_build(scratch)
        testing.planted_program(scratch, "g++", SLOW_COMPILER)

        def interrupt() -> None:
            """Send the interrupt of a terminal to this process when the parse runs."""
            while not (scratch / "started").exists():
                time.sleep(0.01)
            os.kill(os.getpid(), signal.SIGINT)

        sender = threading.Thread(target=interrupt, daemon=True)
        # A shell can start a test with an ignored SIGINT.
        earlier = signal.signal(signal.SIGINT, signal.default_int_handler)
        is_interrupted = False
        try:
            sender.start()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                syntax.run(build, scratch, 2)
        except KeyboardInterrupt:
            is_interrupted = True
        finally:
            signal.signal(signal.SIGINT, earlier)
        is_ended_early = not (scratch / "ended").exists()
    expect("the interrupt of a run ends the parse that runs", is_interrupted and is_ended_early)


def order_cases(expect: testing.Expect) -> None:
    """Hold the order of the parses, the times that a run keeps, and a file of times that does not read."""

    def planted_unit(name: str) -> syntax.Unit:
        """Return a unit with the name of its object."""
        return syntax.Unit(Path("/b") / name, "s1", ("g++",), "/b")

    names = ("short.o", "long.o", "fresh.o", "middle.o")
    units = {name: planted_unit(name) for name in names}
    planned = [syntax.Planned(unit, (), "") for unit in units.values()]
    ordered = syntax.longest_first(planned, {"/b/short.o": 1.0, "/b/long.o": 9.0, "/b/middle.o": 4.0})
    expect(
        "a unit with no known time parses first, and then the longest one",
        [item.unit.object_path.name for item in ordered] == ["fresh.o", "long.o", "middle.o", "short.o"],
    )
    with tempfile.TemporaryDirectory(prefix="syntax-order-") as scratch_text:
        build = Path(scratch_text)
        expect("a build with no earlier run has no times", syntax.parse_costs(build) == {})
        results = [
            syntax.Parsed(units["long.o"], 0, 8.0, ""),
            syntax.Parsed(units["fresh.o"], 1, 3.0, ""),
            syntax.Parsed(units["short.o"], 0, 0.0, "", True),
        ]
        known = {"/b/short.o": 1.0, "/b/long.o": 9.0, "/b/removed.o": 5.0}
        syntax.write_costs(build, list(units.values()), known, results)
        found = syntax.parse_costs(build)
        expect(
            f"a run keeps the time of each good parse and the earlier time of each other unit of the build: {found}",
            found == {"/b/short.o": 1.0, "/b/long.o": 8.0},
        )
        for text in ("{", "[]", '{"/b/long.o": []}'):
            (build / syntax.COSTS_FILE).write_text(text, encoding="utf-8")
            expect(f"a file of times with {text!r} gives no times", syntax.parse_costs(build) == {})


def check_cases(expect: testing.Expect) -> None:
    """Hold the check of a parse build: it parses nothing, and only a current report keeps its unit (the check)."""
    import os

    with tempfile.TemporaryDirectory(prefix="syntax-check-") as scratch_text:
        scratch = Path(scratch_text)
        build, output = planted_build(scratch)
        source = scratch / "a.cpp"
        source.write_text("int a;\n", encoding="utf-8")
        os.utime(source, ns=(1, 1))
        before = syntax.locked_plan(build, scratch, 2)
        expect(
            "the check of a parse build with no report plans the parse of its unit, and writes no report",
            [item.unit.object_path for item in before.planned] == [Path(output)]
            and not before.kept
            and not sections.report_directory(build, output).exists(),
        )
        expect("the check holds the lock file of the build", (build / syntax.LOCK_FILE).is_file())
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            status = syntax.run(build, scratch, 2)
        after = syntax.locked_plan(build, scratch, 2)
        expect(
            "after a run, the check keeps the unit with its current report",
            status == 0 and not after.planned and [unit.object_path for unit in after.kept] == [Path(output)],
        )
        os.utime(source)
        expect(
            "a dependency that changed after the run makes the check plan the parse again",
            len(syntax.locked_plan(build, scratch, 2).planned) == 1,
        )


def plugin_cases(expect: testing.Expect) -> None:
    """Hold a report of a different plugin: other bytes of the plugin of the build parse the unit again.

    A stop of a configure could leave a plugin of different sources under the stamp of the earlier plugin (the key of
    the plugin of utils/tools/quarantine/Quarantine.cmake).  The next configure builds the plugin of the tree again,
    with the same stamp.  A report of the stale plugin must not stay, so a batch that changed the plugin and then a
    batch that did not parse the second batch with the plugin of the tree.
    """
    import os

    with tempfile.TemporaryDirectory(prefix="syntax-plugin-") as scratch_text:
        scratch = Path(scratch_text)
        build, _output = planted_build(scratch)
        source = scratch / "a.cpp"
        source.write_text("int a;\n", encoding="utf-8")
        os.utime(source, ns=(1, 1))
        plugin = build / syntax.PLUGIN_FILE
        plugin.parent.mkdir(parents=True, exist_ok=True)
        plugin.write_bytes(b"the plugin of a change of its sources")
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            status = syntax.run(build, scratch, 2)
        same = syntax.locked_plan(build, scratch, 2)
        plugin.write_bytes(b"the plugin of the sources of the tree")
        other = syntax.locked_plan(build, scratch, 2)
        expect(
            "a report stays with the plugin that made it, and a plugin of other bytes under the same stamp plans the "
            "parse again",
            status == 0 and not same.planned and len(same.kept) == 1 and len(other.planned) == 1 and not other.kept,
        )


# A cmake that writes the words of each call to argv.txt of the build, and then does what RECONFIGURE_CMAKE does.
ARGV_CMAKE = """
import pathlib, sys
build = pathlib.Path(sys.argv[sys.argv.index("--build") + 1])
with (build / "argv.txt").open("a", encoding="utf-8") as calls:
    calls.write(" ".join(sys.argv[1:]) + "\\n")
database = build / "compile_commands.json"
database.write_text(database.read_text().replace("stamp=0ld0ld", "stamp=fe5hfe5h"))
"""


def jobserver_cases(expect: testing.Expect) -> None:
    """Hold a run with a jobserver: the builds of step 1 get no -j, and the parses hold the slots (the jobserver)."""
    with jobserver.serving(1) as server:
        flags = {jobserver.VARIABLE: server.makeflags}
        expect(
            "a build gets -j JOBS with no jobserver, and no -j with a jobserver",
            syntax.build_job_words(4, {}) == ["-j", "4"] and syntax.build_job_words(4, flags) == [],
        )
        with tempfile.TemporaryDirectory(prefix="syntax-jobserver-") as scratch_text:
            scratch = Path(scratch_text)
            build, output = planted_build(scratch, ARGV_CMAKE)
            saved = os.environ.get(jobserver.VARIABLE)
            os.environ[jobserver.VARIABLE] = server.makeflags
            try:
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as errors:
                    status = syntax.run(build, scratch, 4)
            finally:
                if saved is None:
                    os.environ.pop(jobserver.VARIABLE, None)
                else:
                    os.environ[jobserver.VARIABLE] = saved
            calls = (build / "argv.txt").read_text(encoding="utf-8").splitlines()
            section = sections.read_report(sections.report_directory(build, output))
            expect(
                f"a run with a jobserver of one job parses its unit on the implicit slot, and its builds get no -j: "
                f"{calls} {errors.getvalue()!r}",
                status == 0
                and section is not None
                and len(calls) == 2
                and not any("-j" in line.split() for line in calls),
            )


def macro_cases(expect: testing.Expect) -> None:
    """Hold the names that is_arm_macro() accepts, and the names that it refuses."""
    accepted = (
        "__aarch64__",
        "__x86_64__",
        "__x86_64",
        "__i386__",
        "__mips",
        "__ARM_NEON",
        "__ARM_NEON__",
        "__ARM_FEATURE_SVE",
        "__AVX2__",
        "__AVX512BW__",
        "__SSE4_2__",
        "__FMA__",
        "__AMX_TILE__",
        "_M_ARM64",
    )
    refused = (
        "__linux__",
        "__APPLE__",
        "__SANITIZE_THREAD__",
        "__SHARED__",
        "__clang__",
        "__cplusplus",
        "PLANTED_AVX2",
        "__AVX2",
        "__ARM_",
        "ARM_NEON",
        "_M_PLANTED",
    )
    expect(
        "is_arm_macro accepts each macro of an architecture or an ISA extension",
        all(syntax.is_arm_macro(name) for name in accepted),
    )
    expect("is_arm_macro refuses each other macro", not any(syntax.is_arm_macro(name) for name in refused))


def change_cases(expect: testing.Expect) -> None:
    """Hold arm_files() on a planted change, and build_directory() on a planted presets file."""
    from assay.core import git

    simd = b"int lanes() {\n#if defined(__AVX2__) && !defined(__AVX512BW__)\n    return 8;\n#endif\n    return 1;\n}\n"
    neon = b"#ifdef __ARM_NEON\nint wide = 4;\n#elif defined(OTHER)\nint wide = 2;\n#endif\n"
    plain = b"// __aarch64__ in a comment is no arm.\nint one() { return 1; }\n"
    presets = (
        b'{"version": 6, "configurePresets": [{"name": "syntax-planted", '
        b'"binaryDir": "${sourceDir}/build-${presetName}"}, {"name": "bare"}]}'
    )
    files = {"src/simd.cpp": simd, "src/neon.h": neon, "src/plain.cpp": plain, "notes.txt": b"__AVX2__\n"}
    with git.scratch_repository({**files, "CMakePresets.json": presets}) as root:
        git.commit_all(root, "The base of the change")
        expect("a tree with no change gives no arm file", syntax.arm_files(root) == {})
        (root / "src" / "plain.cpp").write_bytes(plain + b"int two() { return 2; }\n")
        (root / "notes.txt").write_bytes(b"__aarch64__\n")
        expect(
            "a change of a file with no arm and of a file that is no C++ gives no arm file",
            syntax.arm_files(root) == {},
        )
        (root / "src" / "simd.cpp").write_bytes(b"int lanes() { return 1; }\n")
        (root / "src" / "neon.h").unlink()
        (root / "src" / "fresh.cpp").write_bytes(b"#if __x86_64__\nint x = 1;\n#endif\n")
        removed = {"src/neon.h": frozenset({"__ARM_NEON"}), "src/simd.cpp": frozenset({"__AVX2__", "__AVX512BW__"})}
        expect(
            "an arm that the change removes, a removed file with an arm, and a new file with an arm are changes of arms",
            syntax.arm_files(root) == {"src/fresh.cpp": frozenset({"__x86_64__"}), **removed},
        )
        expect(
            "build_directory expands sourceDir and presetName",
            syntax.build_directory(root, "syntax-planted") == root / "build-syntax-planted",
        )
        for preset, text in (("bare", "gives no binaryDir"), ("missing", "gives the configure preset missing")):
            try:
                syntax.build_directory(root, preset)
                problem = ""
            except syntax.ParseError as error:
                problem = str(error)
            expect(f"build_directory refuses the preset {preset}", text in problem)


def part_cases(expect: testing.Expect) -> None:
    """Hold part_files() on a planted test program with two parts, and on a program with one file."""
    from assay.core import git

    files = {
        "test/test_whole.cpp": b'#include "part_first.cpp"\n#include "part_second.cpp"\n',
        "test/part_first.cpp": b'#include "rig.h"\n#include <planted/Outer.h>\n',
        "test/part_second.cpp": b"int second() { return outer(); }\n",
        "test/rig.h": b"int rig();\n",
        "test/test_alone.cpp": b"#include <planted/Other.h>\n",
        "include/planted/Outer.h": b"#include <planted/Inner.h>\n",
        "include/planted/Inner.h": b"int outer();\n",
        "include/planted/Other.h": b"int other();\n",
    }
    inputs = frozenset(files) - {"test/test_alone.cpp", "include/planted/Other.h"}
    with git.scratch_repository(files) as root:
        git.commit_all(root, "The base of the change")
        expect(
            "part_inputs gives the source, its parts and each file that a part reads",
            syntax.part_inputs(root) == inputs,
        )
        expect("a tree with no change needs no parse build", not syntax.needs_parse_builds(root))
        for path in ("test/test_alone.cpp", "include/planted/Other.h"):
            (root / path).write_bytes(files[path] + b"int more();\n")
        expect("a change of a file that no part reads needs no parse build", not syntax.needs_parse_builds(root))
        for path in ("include/planted/Inner.h", "test/part_second.cpp", "test/test_whole.cpp"):
            (root / path).write_bytes(files[path] + b"int more();\n")
            expect(
                f"a change of {path} needs the parse builds",
                syntax.part_files(root) == {path} and syntax.needs_parse_builds(root),
            )
            (root / path).write_bytes(files[path])


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            word_cases,
            native_cases,
            build_cases,
            stale_graph_cases,
            unit_cases,
            far_cases,
            stamp_cases,
            stop_cases,
            order_cases,
            check_cases,
            plugin_cases,
            jobserver_cases,
            macro_cases,
            change_cases,
            part_cases,
        ),
    )
