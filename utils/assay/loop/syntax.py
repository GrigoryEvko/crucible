"""loop syntax — parse each unit of the target all of a parse build with the quarantine plugin.

usage: loop syntax BUILD_DIR [-j JOBS] [--root ROOT]
       loop syntax --changed [--root ROOT]

Parse build
    A parse build is a configured build directory with CRUCIBLE_SYNTAX_ONLY
    (assay.core.configuration.is_parse_build), such as a build of the presets
    syntax-x86-64 and syntax-aarch64.  It compiles the preprocessor arms of
    its target, and no build of an object compiles them: the build of the
    preset default compiles at x86-64-v3, and a parse at x86-64 compiles the
    arms of x86-64 and x86-64-v2.  The ledgers of the
    rules quarantine, heavy-include and syscalls count its
    findings in a configuration of their own (misc/GUIDE.md section XXII,
    The ratchet).

Run
    1. Ninja builds the target build.ninja first.  A change of a glob, a
       CMake file, the plugin or the rule table then makes CMake configure
       the build again.  Then the run reads the graph of the build, and
       Ninja builds each input target of it, with the name
       cmake_object_order_depends_target_*.  A graph that the run reads
       before the configure can name a target that the configure removes.
       Ninja then stops on that unknown target.  This occurs in a warm tree
       that a different commit configured.  The input targets write the
       inputs of the compiles, and they do no compile and no link.  The rule build-graph holds that no such target waits for a
       link.  The compile database holds the stamp of the last configure,
       and the run reads the compile commands after this step.
       A build with a CMake cache and no graph gets a configure first:
       `cmake BUILD_DIR` reads the source directory from the cache.  An
       interrupt of a configure, such as the stop of a run of the gate, can
       leave such a build, and Ninja cannot load a graph that is not there.
    2. The run removes each report directory of SYNTAX_DIRECTORY that no
       unit of the build has.  No report of an object that is not in the
       build then stays.
    3. Each compile of an object of all that loads the plugin runs with
       -fsyntax-only and with no output.  It writes the dependency file
       DEPENDENCY_FILE of its report directory, and it gets the plugin
       argument out= of that directory (assay.readers.sections, the report of
       a parse build).  A cross compiler has no native target, and it
       refuses -march=native.  For such a compiler, the parse drops each
       native flag of NATIVE_FLAGS that a bench target or the flag matrix
       gives.  The compiler then uses its default target.  After a parse
       with the exit 0, the run writes the stamp of the compile command into
       the stamp file of the report directory.  It also writes the key of the
       parse into KEY_FILE (the kept reports).  At most JOBS parses run at
       one time, and a jobserver can give fewer (the jobserver).  The unit
       with the most CPU time in its earlier parse starts first, and a unit
       with no earlier parse starts before it (COSTS_FILE).  With the order
       of the names, units of 20 s to 30 s started last on 2026-12-26, and a
       round of the gate waited for them with idle CPUs.  An
       interrupt cancels each parse that did not start, and it ends each
       parse that runs here.  A parse is a process group of its own, so the
       interrupt of a terminal does not reach it.
    4. The run prints the number of units, the number of kept reports and
       each unit that does not parse.  It also prints the wall time and the
       CPU time of the parses, and the time of step 1.
    Then `guard check --rule quarantine --build-dir BUILD_DIR` reads the
    reports (assay.guard.engines.plugin.runner, the sections).  One run of
    a parse build holds the lock LOCK_FILE of the build, and a second run
    or a check waits for it.  Two runs of `loop test` in two build
    directories can start a parse of one parse build at the same time.  The
    lock keeps the two parses apart.

Jobserver
    MAKEFLAGS can name the FIFO of a jobserver, as the gate of `loop land`
    gives it (assay.core.jobserver).  The parses of step 3 then share the
    jobs of that server with each other process of the server.  Each parse
    holds one slot of the server, and the first parse uses the implicit slot
    of the run.  The builds of step 1 get no -j, because ninja obeys the
    jobserver only with no -j.  With no such MAKEFLAGS, the parses use no
    slot, and the builds get -j JOBS.

Check
    plan_of() does step 1 of the run, and it finds the units that keep their
    reports (the kept reports).  It parses nothing.  locked_plan() calls it
    with the lock of the build.  The rule parse-builds calls it, and it
    refuses a parse build with a unit that has no current report
    (assay.guard.engines.buildsys.parse_builds).

    The parse of the 1019 units of the tree is a build.  On 2026-10-11 it
    took 62.0 s of wall time and 964 s of CPU time with 16 jobs.  The parse
    of the 954 units of the aarch64 parse build took 64.1 s and 995 s.  That
    time is too long for the test of a rule.  For that reason, `loop test`
    runs the parse after its build, and the test of the rule only reads the
    reports.

Kept reports
    The key of a parse is the hash of the words of the parse, of the enforce
    rows of the build (ENFORCE_FILE) and of the bytes of the plugin of the
    build (PLUGIN_FILE).  The stamp in the words names the key of the sources
    of the plugin, and a stop of a configure could leave a plugin of different
    sources under that stamp (the key of the plugin of
    utils/tools/quarantine/Quarantine.cmake).  A report of a different plugin
    then never stays.  KEY_FILE also holds
    the time when the parse started.  That time is the change time of
    STARTED_FILE, which the run writes before the parse.  The file system
    then gives the two times that the run compares, and the run reads no
    wall clock.  The run keeps the report of a unit,
    and does not parse it, when these conditions hold:
      * KEY_FILE holds the hash of this run, and the stamp file holds the
        stamp of the compile command
      * the report directory holds the report file of the plugin
      * each file of DEPENDENCY_FILE is in the tree, and it changed before
        the earlier parse started.
    A change of the plugin, of the rule table or of the configure changes
    the stamp, and each unit then parses again.  The run removes the key and
    the stamp of a unit before its parse.  A parse that fails then keeps no
    report.  An include can find a new file before the file of the earlier
    parse.  That new file is no file of DEPENDENCY_FILE, and it gives no
    parse, as in a build of Ninja.  Complexity: one stat of each different
    dependency.

Change of an arm
    An arm is the code of a preprocessor conditional on a macro of an
    architecture or of an ISA extension (is_arm_macro()).  Examples of such
    a macro are __aarch64__, __AVX2__ and __ARM_NEON.  arm_files() reads the
    change of a tree (assay.core.git, the change) and the parse tree of each
    changed C++ file (assay.readers.tsast).  It gives each such file with an
    arm in its copy in the working tree or at the base.  A change that
    removes an arm is then a change of an arm too.

    A change of an arm makes each parse build of PARSE_PRESETS necessary,
    because the arms of one conditional go to the builds of different
    targets.  The change selects work and advice, and it gives no verdict.
    `loop syntax --changed` prints each preset that the change of ROOT makes
    necessary, one on each line, and the gate of `loop land` runs those
    parse configurations (assay.loop.gate).  For such a change, `loop test`
    prints the command that configures each parse build that is not
    configured (assay.loop.affected).  `loop test` runs `loop syntax` on each
    configured parse build after its build, also for a change with no arm,
    and the rule parse-builds judges its reports (the check).
    build_directory() gives the build directory of a preset from the presets
    files of a tree.

Change of a part
    A test program can compile several files as one unit.  One source of
    test/ then includes the other files by name, and each of those files is
    a part.  In the unit, a part can use a header that only an earlier part
    includes.  The parse builds hold each part as a unit of its own, so a
    missing include is an error there.  A header can also lose an include
    that only a later part needs.  So a change of a part, of a file that a
    part reads, or of the source that includes the parts makes each parse
    build necessary, as a change of an arm does (part_files()).

Exit status: 0 when each unit parses, 1 when a unit does not parse or a step
fails, 2 on a usage error.  `guard selftest tests.loop.test_syntax` does a test
of the module.
"""

import contextlib
import fcntl
import json
import math
import os
import posixpath
import re
import shutil
import tempfile
import threading
import time
from collections.abc import Iterator, Mapping, Sequence
from dataclasses import dataclass, replace
from pathlib import Path
from typing import TYPE_CHECKING

from assay.core import cache, jobserver, meter, paths, proc
from assay.core import configuration as build_config
from assay.core import report as check_report
from assay.guard.engines.plugin import runner as plugin_runner
from assay.loop import farm
from assay.readers import compdb, ninja
from assay.readers import sections as quarantine_sections

if TYPE_CHECKING:
    from assay.readers import tsast

# The prefix of the name of each input target (the run, step 1).
INPUT_PREFIX = "cmake_object_order_depends_target_"
REGENERATE_TARGET = ninja.GRAPH_NAME
# The words of a compile command that a parse drops with the word that follows each one.
DROPPED_WITH_VALUE = frozenset({"-o", "-MF", "-MT", "-MQ"})
# The words of a compile command that a parse drops.
DROPPED = frozenset({"-c", "-MD", "-MMD"})
# The native flags that a parse drops for a compiler that refuses them (the run).
NATIVE_FLAGS = frozenset({"-march=native", "-mcpu=native", "-mtune=native"})
# The dependency file, the key and the start mark of the parse of a unit, in its report directory (the kept
# reports).
DEPENDENCY_FILE = "parse.d"
KEY_FILE = "key"
STARTED_FILE = "started"
# The enforce rows and the plugin of a build, below the build directory (utils/tools/quarantine/Quarantine.cmake).
ENFORCE_FILE = Path("quarantine") / "enforce.txt"
PLUGIN_FILE = Path("quarantine") / "crucible_quarantine.so"
# The time limit of one parse, in seconds.
PARSE_TIMEOUT_S = 900.0
# The most seconds from the interrupt of a run to the stop signal of its parses.
STOP_LOOK_S = 0.2
# The time limit of the build of the input targets, in seconds.
INPUT_TIMEOUT_S = 1800.0
# The lines of the errors of a unit that the run prints.
SHOWN_ERROR_LINES = 12
# The parses at one time, the default of -j.  Step 1 of the run builds with this job count in the check too.
JOBS = proc.DEFAULT_JOBS
# The lock of the runs and the checks of one parse build, below the build directory (the run).
LOCK_FILE = Path("quarantine") / "syntax.lock"
# The CPU time in seconds of the last parse of each object of a parse build, below the build directory (the run).
COSTS_FILE = Path("quarantine") / "syntax-costs.json"
# The presets of the parse builds, which a change of an arm or of a part makes necessary (the change of an arm).
PARSE_PRESETS = ("syntax-x86-64", "syntax-aarch64")
# The include of a part in a source of test/, and each include of a file (the change of a part).
PART_INCLUDE = re.compile(rb'^#include "([^"/\n]+\.cpp)"', re.MULTILINE)
INCLUDE_LINE = re.compile(rb'^[ \t]*#[ \t]*include[ \t]*(?:"([^"\n]+)"|<([^>\n]+)>)', re.MULTILINE)
# The architectures of the macros __NAME__ and __NAME that the compiler gives (is_arm_macro()).
ARCHITECTURES = frozenset(
    {
        "x86_64",
        "i386",
        "i486",
        "i586",
        "i686",
        "amd64",
        "aarch64",
        "arm",
        "thumb",
        "riscv",
        "powerpc",
        "powerpc64",
        "ppc64",
        "s390x",
        "loongarch64",
        "mips",
    }
)
# The ISA extensions of the macros __NAME__: each family by its first letters, and each other extension by its name.
ISA_FAMILIES = ("SSE", "AVX", "AMX_")
ISA_EXTENSIONS = frozenset(
    {
        "SSSE3",
        "BMI",
        "BMI2",
        "FMA",
        "FMA4",
        "F16C",
        "POPCNT",
        "LZCNT",
        "PCLMUL",
        "AES",
        "SHA",
        "VAES",
        "VPCLMULQDQ",
        "GFNI",
        "ADX",
        "AMX",
        "MOVBE",
    }
)
# The prefix of an ARM macro, such as __ARM_NEON, and the architecture macros of the other compilers.
ARM_PREFIX = "__ARM_"
OTHER_ARCHITECTURES = frozenset({"_M_X64", "_M_AMD64", "_M_ARM64", "_M_IX86"})
# The field of each preprocessor conditional of the parse tree that holds the names of its condition.
CONDITION_FIELDS = {
    "preproc_if": "condition",
    "preproc_elif": "condition",
    "preproc_ifdef": "name",
    "preproc_elifdef": "name",
}


class ParseError(Exception):
    """A step of the run fails, or the build directory is no parse build."""


@dataclass(frozen=True, slots=True)
class Unit:
    """One unit of the run: its object, the stamp and the words of its compile command, and its directory."""

    object_path: Path
    stamp: str
    words: tuple[str, ...]
    directory: str


@dataclass(frozen=True, slots=True)
class Parsed:
    """The result of the parse of one unit: its exit, its CPU time and the text of its errors."""

    unit: Unit
    exit: int
    cpu_s: float
    errors: str
    is_kept: bool = False


@dataclass(frozen=True, slots=True)
class Planned:
    """One unit that a run parses: the unit, the words of its parse and the key of the parse (the kept reports)."""

    unit: Unit
    words: tuple[str, ...]
    key: str


@dataclass(frozen=True, slots=True)
class Plan:
    """The decision of the kept reports for each unit of a parse build (the check).

    `kept` holds each unit that keeps its report, and `planned` holds each other unit.  `report_dirs` gives the
    report directory of each unit, and `input_s` the wall time of step 1 of the run.
    """

    kept: tuple[Unit, ...]
    planned: tuple[Planned, ...]
    report_dirs: Mapping[Unit, Path]
    input_s: float


def refuses_native(compiler: str) -> bool:
    """Return True when the compiler refuses -march=native, as a cross compiler does (the run).

    A compiler that cannot run refuses it too, and its parse then gives the error of the compiler.
    """
    try:
        done = proc.run(
            proc.Command(
                [compiler, "-march=native", "-Q", "--help=target"],
                timeout_s=proc.QUICK_S,
                stdout=proc.Output.DISCARD,
                stderr=proc.Output.DISCARD,
            )
        )
    except proc.ToolFailed:
        return True
    return done.exit != 0


def parse_words(words: tuple[str, ...], report_dir: Path, drops_native: bool = False) -> list[str]:
    """Return the words of the parse of a compile: -fsyntax-only, no output, no dependency file, and the report.

    With drops_native, the words hold no flag of NATIVE_FLAGS.  Complexity: linear in the words.
    """
    parsed: list[str] = []
    skip_next = False
    for word in words:
        if skip_next:
            skip_next = False
            continue
        if word in DROPPED_WITH_VALUE:
            skip_next = True
            continue
        if word in DROPPED or (drops_native and word in NATIVE_FLAGS):
            continue
        parsed.append(word)
    # GCC takes a plugin argument only after the -fplugin= of its plugin, so the report argument goes last.
    return [
        *parsed,
        "-fsyntax-only",
        "-MD",
        "-MF",
        str(report_dir / DEPENDENCY_FILE),
        "-fdiagnostics-color=never",
        f"{plugin_runner.PLUGIN_ARGUMENT}out={report_dir}",
    ]


def words_key(words: list[str], build_hash: str) -> str:
    """Return the hash of the words of a parse and of the build_key() of the build (the kept reports)."""
    import hashlib

    return hashlib.sha256("\0".join([*words, build_hash]).encode("utf-8", "surrogateescape")).hexdigest()


def build_key(build_dir: Path) -> str:
    """Return the hash of the enforce rows and of the bytes of the plugin of a build (the kept reports).

    A file that is not there gives an empty part.  Complexity: one read of each of the two files.
    """
    import hashlib

    parts: list[str] = []
    for name in (ENFORCE_FILE, PLUGIN_FILE):
        try:
            parts.append(hashlib.sha256((build_dir / name).read_bytes()).hexdigest())
        except OSError:
            parts.append("")
    return " ".join(parts)


def is_kept(unit: Unit, report_dir: Path, key: str, changed_ns: dict[str, int | None]) -> bool:
    """Return True when the report of a unit can stay, with no parse (the kept reports).

    `changed_ns` holds the change time of each dependency that an earlier call read, or None for a path with no file.
    Complexity: linear in the dependencies of the unit, one stat of each new one.
    """
    from assay.loop.fixture import store as compile_store

    try:
        kept_key, _, started_text = (report_dir / KEY_FILE).read_text(encoding="utf-8").partition("\n")
        stamp = (report_dir / quarantine_sections.STAMP_FILE).read_text(encoding="utf-8").strip()
        dependency_text = (report_dir / DEPENDENCY_FILE).read_text(encoding="utf-8", errors="surrogateescape")
        has_report = bool(paths.listing(report_dir, f"*{quarantine_sections.REPORT_SUFFIX}"))
    except OSError:
        return False
    if kept_key != key or stamp != unit.stamp or not has_report or not started_text.strip().isdigit():
        return False
    started_ns = int(started_text.strip())
    dependencies = compile_store.parse_dependency_file(dependency_text)
    if not dependencies:
        return False
    for name in dependencies:
        path = os.path.join(unit.directory, name)
        if path not in changed_ns:
            try:
                changed_ns[path] = os.stat(path).st_mtime_ns
            except OSError:
                changed_ns[path] = None
        changed = changed_ns[path]
        if changed is None or changed >= started_ns:
            return False
    return True


def require_parse_build(build_dir: Path) -> None:
    """Refuse a build directory that is no parse build (the parse build).

    Raises:
        ParseError: If the CMake cache of the build does not set SYNTAX_OPTION
    """
    if not build_config.is_parse_build(build_dir):
        raise ParseError(
            f"{build_dir} is no parse build: its CMake cache does not set "
            f"{build_config.SYNTAX_OPTION}=ON.  Configure it with the preset {' or '.join(PARSE_PRESETS)}"
        )


def units_of(build_dir: Path, root: Path) -> list[Unit]:
    """Return each unit of the run: each object of all with a compile that loads the plugin.

    Raises:
        ParseError: If the build is no parse build, or its objects or its compile database cannot be read
    """
    require_parse_build(build_dir)
    try:
        objects = {str(path): stamp for path, stamp, _ in plugin_runner.plugin_objects(build_dir, root, False)}
        rows = compdb.entries(build_dir)
    except (plugin_runner.NotApplicable, plugin_runner.BuildError, compdb.CompdbError) as problem:
        raise ParseError(f"the units of {build_dir} cannot be read: {problem}") from None
    units = [
        Unit(Path(row.output), objects[row.output], row.argv(), row.directory)
        for row in rows
        if row.output is not None and row.output in objects
    ]
    if not units:
        raise ParseError(f"no compile of the target all of {build_dir} loads the quarantine plugin")
    return sorted(units, key=lambda unit: str(unit.object_path))


def build_input_targets(build_dir: Path, jobs: int) -> float:
    """Configure the build again if it is stale or has no graph, then build each input target with Ninja (the run, step 1).

    Return the wall time of the two builds.

    Raises:
        ParseError: If the graph of the build cannot be read, or a build fails
    """
    from assay.setup import pins

    try:
        cmake = pins.configured_program(build_dir, "cmake")
    except pins.PinError as problem:
        raise ParseError(f"the input targets of {build_dir} cannot be read: {problem}") from None
    start = time.monotonic()
    if not ninja.graph_file(build_dir).is_file():
        _configure(cmake, build_dir)
    _build_targets(cmake, build_dir, jobs, [REGENERATE_TARGET], "the graph")
    try:
        graph = ninja.graph(build_dir)
    except ninja.NinjaError as problem:
        raise ParseError(f"the input targets of {build_dir} cannot be read: {problem}") from None
    targets = sorted({output for edge in graph.edges for output in edge.outputs if output.startswith(INPUT_PREFIX)})
    if targets:
        _build_targets(cmake, build_dir, jobs, targets, "the input targets")
    return time.monotonic() - start


def build_job_words(jobs: int, environment: Mapping[str, str]) -> list[str]:
    """Return the words of the jobs of `cmake --build`: none with a jobserver, else -j JOBS (the jobserver).

    ninja obeys the jobserver of MAKEFLAGS only when its command line gives no -j.
    """
    return [] if jobserver.client_path(environment) is not None else ["-j", str(jobs)]


def _configure(cmake: str, build_dir: Path) -> None:
    """Configure a build with a CMake cache and no graph again, from the source directory of its cache (the run, step 1).

    Raises:
        ParseError: If the configure does not run or does not exit with 0
    """
    try:
        done = proc.run(
            proc.Command(
                [cmake, str(build_dir)],
                timeout_s=INPUT_TIMEOUT_S,
                stdout=proc.Output.CAPTURE,
                stderr=proc.Output.MERGE,
            )
        )
    except proc.ToolFailed as problem:
        raise ParseError(f"the configure of {build_dir}, which has no graph, does not run: {problem}") from None
    if done.exit != 0:
        raise ParseError(
            f"the configure of {build_dir}, which has no graph, exits with {done.exit}:\n{done.out[-4000:]}"
        )


def _build_targets(cmake: str, build_dir: Path, jobs: int, targets: list[str], what: str) -> None:
    """Build the targets with `cmake --build`, for the build of what in an error.

    Raises:
        ParseError: If the build does not run or does not exit with 0
    """
    try:
        done = proc.run(
            proc.Command(
                [cmake, "--build", str(build_dir), *build_job_words(jobs, os.environ), "--target", *targets],
                timeout_s=INPUT_TIMEOUT_S,
                stdout=proc.Output.CAPTURE,
                stderr=proc.Output.MERGE,
            )
        )
    except proc.ToolFailed as problem:
        raise ParseError(f"the build of {what} of {build_dir} does not run: {problem}") from None
    if done.exit != 0:
        raise ParseError(f"the build of {what} of {build_dir} exits with {done.exit}:\n{done.out[-4000:]}")


def parse_unit(unit: Unit, words: list[str], key: str, report_dir: Path, stop: threading.Event) -> Parsed:
    """Parse one unit into its report directory, and write its stamp and its key after a parse with the exit 0.

    The run removes the key, the stamp and each old report before the parse, and it reads the start time from
    STARTED_FILE (the kept reports).  With a farm (assay.loop.farm), the parse can run on the second host, and its
    report comes back.  A parse that exits 0 and gives no report counts as an error, so no old report gets the stamp.
    """
    report_dir.mkdir(parents=True, exist_ok=True)
    reports = f"*{quarantine_sections.REPORT_SUFFIX}"
    for old in (KEY_FILE, quarantine_sections.STAMP_FILE, *(path.name for path in paths.listing(report_dir, reports))):
        (report_dir / old).unlink(missing_ok=True)
    started_mark = report_dir / STARTED_FILE
    started_mark.write_bytes(b"")
    started_ns = started_mark.stat().st_mtime_ns
    environment = meter.compiler_environment(os.environ)
    with farm.placed(words, unit.directory, environment, int(PARSE_TIMEOUT_S)) as place:
        if place.reply is not None:
            cost = place.reply.cost
            cpu_s = float(cost["user_s"]) + float(cost["system_s"])
            parsed = Parsed(unit, place.reply.exit_code, cpu_s, place.reply.err.decode("utf-8", "replace"))
        else:
            parsed, peak_kb = parse_here(unit, words, environment, stop)
            place.note(parsed.exit, peak_kb, parsed.cpu_s)
    if parsed.exit == 0 and not paths.listing(report_dir, reports):
        return replace(parsed, exit=1, errors=f"the parse exits 0, and the plugin wrote no report into {report_dir}")
    if parsed.exit == 0:
        (report_dir / quarantine_sections.STAMP_FILE).write_text(f"{unit.stamp}\n", encoding="utf-8")
        (report_dir / KEY_FILE).write_text(f"{key}\n{started_ns}\n", encoding="utf-8")
    return parsed


def parse_here(unit: Unit, words: list[str], environment: dict[str, str], stop: threading.Event) -> tuple[Parsed, int]:
    """Run the parse of one unit on this host, and give its result and its peak memory in KiB.

    The parse ends early when `stop` is set, which the interrupt of the run does (the run, step 3).
    """
    meter.fit_pages()
    try:
        running = proc.start(
            proc.Command(
                words,
                timeout_s=PARSE_TIMEOUT_S,
                cwd=unit.directory,
                env=environment,
                stdout=proc.Output.DISCARD,
                stderr=proc.Output.CAPTURE,
            )
        )
        done = None
        while done is None:
            done = running.stop() if stop.is_set() else running.poll(STOP_LOOK_S)
    except proc.ToolFailed as problem:
        return Parsed(unit, 127, 0.0, str(problem)), 0
    return Parsed(unit, done.exit, done.cpu_s, done.err), done.peak_kb


def parse_in_slot(item: Planned, report_dir: Path, client: jobserver.Client | None, stop: threading.Event) -> Parsed:
    """Parse one unit of the plan, and hold one slot of the jobserver for the parse when a client is given (the jobserver)."""
    if client is None:
        return parse_unit(item.unit, list(item.words), item.key, report_dir, stop)
    with client.held():
        return parse_unit(item.unit, list(item.words), item.key, report_dir, stop)


def parse_costs(build_dir: Path) -> dict[str, float]:
    """Return the CPU time of the last parse of each object of a build, or nothing for a file that does not read.

    The times choose only the order of the parses, so a wrong one changes no result.
    """
    try:
        found = json.loads((build_dir / COSTS_FILE).read_text(encoding="utf-8"))
        return {str(name): float(cpu_s) for name, cpu_s in found.items()}
    except OSError, ValueError, TypeError, AttributeError:
        return {}


def longest_first(planned: Sequence[Planned], costs: Mapping[str, float]) -> list[Planned]:
    """Return the parses with the longest one first, and each one with no known time before them (the run, step 3).

    Complexity: one sort of the parses.
    """
    return sorted(planned, key=lambda item: -costs.get(str(item.unit.object_path), math.inf))


def write_costs(build_dir: Path, units: Sequence[Unit], costs: Mapping[str, float], results: Sequence[Parsed]) -> None:
    """Write the CPU time of each parse of a run with the exit 0, and the earlier time of each other unit."""
    parsed = [result for result in results if result.exit == 0 and not result.is_kept]
    known = {**costs, **{str(result.unit.object_path): result.cpu_s for result in parsed}}
    names = [str(unit.object_path) for unit in units]
    kept = {name: known[name] for name in names if name in known}
    cache.write_atomic(build_dir / COSTS_FILE, json.dumps(kept).encode())


def prune_reports(build_dir: Path, kept_dirs: set[Path]) -> None:
    """Remove each report directory of SYNTAX_DIRECTORY that no unit of the build has (the run, step 2).

    A report directory holds the stamp file, the key file or the dependency file, and the directory of an object holds
    no other report directory.  Complexity: linear in the files of SYNTAX_DIRECTORY.
    """
    syntax_dir = build_dir / quarantine_sections.SYNTAX_DIRECTORY
    if not syntax_dir.is_dir():
        return
    marks = {quarantine_sections.STAMP_FILE, KEY_FILE, DEPENDENCY_FILE, STARTED_FILE}
    stale = {
        path.parent for path in paths.listing(syntax_dir, "**/*") if path.name in marks and path.parent not in kept_dirs
    }
    for directory in sorted(stale):
        shutil.rmtree(directory, ignore_errors=True)


def partition(
    units: Sequence[Unit], report_dirs: Mapping[Unit, Path], native_refusers: frozenset[str], build_hash: str
) -> tuple[tuple[Unit, ...], tuple[Planned, ...]]:
    """Return the units that keep their reports, and the parse of each other unit (the kept reports).

    `native_refusers` holds each compiler that refuses -march=native, and `build_hash` is the build_key() of the
    build.  Complexity: linear in the units and their dependencies, one stat of each different dependency.
    """
    kept: list[Unit] = []
    planned: list[Planned] = []
    changed_ns: dict[str, int | None] = {}
    for unit in units:
        words = parse_words(unit.words, report_dirs[unit], bool(unit.words) and unit.words[0] in native_refusers)
        key = words_key(words, build_hash)
        if is_kept(unit, report_dirs[unit], key, changed_ns):
            kept.append(unit)
        else:
            planned.append(Planned(unit, tuple(words), key))
    return tuple(kept), tuple(planned)


@contextlib.contextmanager
def locked(build_dir: Path) -> Iterator[None]:
    """Hold the lock LOCK_FILE of a parse build for the block, and wait while a different process holds it (the run)."""
    path = build_dir / LOCK_FILE
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def is_locked(build_dir: Path) -> bool:
    """Tell if a different process holds the lock of a parse build now, so a run of this process would wait (the run)."""
    path = build_dir / LOCK_FILE
    if not path.is_file():
        return False
    with open(path, "a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return True
    return False


def plan_of(build_dir: Path, root: Path, jobs: int) -> Plan:
    """Do step 1 of the run, and find the units of a parse build that keep their reports (the check).

    The caller holds the lock of the build (locked()).  Complexity: one build of the input targets, one compile of a
    probe for each compiler, and partition().

    Raises:
        ParseError: If the build is no parse build, step 1 fails, or the units of the build cannot be read
    """
    input_s = build_input_targets(build_dir, jobs)
    units = units_of(build_dir, root)
    report_dirs = {unit: quarantine_sections.report_directory(build_dir, unit.object_path) for unit in units}
    compilers = sorted({unit.words[0] for unit in units if unit.words})
    native_refusers = frozenset(compiler for compiler in compilers if refuses_native(compiler))
    kept, planned = partition(units, report_dirs, native_refusers, build_key(build_dir))
    return Plan(kept, planned, report_dirs, input_s)


def locked_plan(build_dir: Path, root: Path, jobs: int) -> Plan:
    """Return the plan of a parse build, with the lock of the build (the check).  The call parses nothing.

    Raises:
        ParseError: If the build is no parse build, step 1 fails, or the units of the build cannot be read
    """
    require_parse_build(build_dir)
    with locked(build_dir):
        return plan_of(build_dir, root, jobs)


def run(build_dir: Path, root: Path, jobs: int) -> int:
    """Do the run of a parse build (the run), and print what it did.

    Returns:
        0 when each unit parses, 1 when a unit does not parse or a step fails
    """
    from concurrent.futures import ThreadPoolExecutor

    try:
        require_parse_build(build_dir)
    except ParseError as problem:
        check_report.write_line(f"loop syntax: {problem}", is_error=True)
        return 1
    with locked(build_dir):
        try:
            plan = plan_of(build_dir, root, jobs)
        except ParseError as problem:
            check_report.write_line(f"loop syntax: {problem}", is_error=True)
            return 1
        prune_reports(build_dir, set(plan.report_dirs.values()))
        start = time.monotonic()
        results = [Parsed(unit, 0, 0.0, "", True) for unit in plan.kept]
        costs = parse_costs(build_dir)
        stop = threading.Event()
        try:
            with jobserver.client_of(os.environ) as client, ThreadPoolExecutor(max_workers=jobs) as pool:
                futures = [
                    pool.submit(parse_in_slot, item, plan.report_dirs[item.unit], client, stop)
                    for item in longest_first(plan.planned, costs)
                ]
                try:
                    results += [future.result() for future in futures]
                except BaseException:
                    stop.set()
                    for future in futures:
                        future.cancel()
                    raise
        except jobserver.JobserverError as problem:
            check_report.write_line(f"loop syntax: {problem}", is_error=True)
            return 1
        if plan.planned:
            write_costs(build_dir, list(plan.report_dirs), costs, results)
        wall_s = time.monotonic() - start
        input_s = plan.input_s
    failed = [result for result in results if result.exit != 0]
    for result in failed:
        lines = [line for line in result.errors.splitlines() if line.strip()][:SHOWN_ERROR_LINES]
        check_report.write_line(
            f"loop syntax: {os.path.relpath(result.unit.object_path, build_dir)} does not parse (exit {result.exit}):",
            is_error=True,
        )
        for line in lines:
            check_report.write_line(f"    {line}", is_error=True)
    cpu_s = sum(result.cpu_s for result in results)
    kept = sum(1 for result in results if result.is_kept)
    check_report.write_line(
        f"loop syntax: {len(results) - len(failed)} of {len(results)} units parse, {kept} of them with the kept report "
        f"of an earlier parse, in {wall_s:.1f} s of wall time and {cpu_s:.1f} s of CPU time, at most {jobs} at one "
        f"time and fewer when a jobserver gives fewer slots.  The input targets took {input_s:.1f} s"
    )
    return 1 if failed else 0


def is_arm_macro(name: str) -> bool:
    """Return True for a macro of an architecture or of an ISA extension that a compiler gives (the change of an arm).

    The macros are __NAME__ and __NAME of ARCHITECTURES, each macro with the prefix ARM_PREFIX, and each macro of
    OTHER_ARCHITECTURES.  A macro __NAME__ of an ISA extension of ISA_FAMILIES or ISA_EXTENSIONS is one too.
    """
    if name in OTHER_ARCHITECTURES:
        return True
    if not name.startswith("__"):
        return False
    if name.startswith(ARM_PREFIX):
        return len(name) > len(ARM_PREFIX)
    bare = name[2:].removesuffix("__")
    if bare in ARCHITECTURES:
        return True
    return name.endswith("__") and (bare in ISA_EXTENSIONS or bare.startswith(ISA_FAMILIES))


def arm_macros(tree: tsast.Tree) -> frozenset[str]:
    """Return each macro of is_arm_macro() that a preprocessor condition of a parse tree names (the change of an arm).

    A comment and a string hold no identifier node.  A macro name in one then counts for nothing.  Complexity: linear
    in the nodes of the tree.
    """
    from assay.readers import tsast

    found: set[str] = set()
    for node in tree.find(*CONDITION_FIELDS):
        part = node.child_by_field(CONDITION_FIELDS[node.type])
        if part is None:
            continue
        leaves = [part] if part.type == "identifier" else list(part.descendants("identifier"))
        found.update(word for leaf in leaves if is_arm_macro(word := tsast.lexeme(leaf)))
    return frozenset(found)


def arm_files(root: Path) -> dict[str, frozenset[str]]:
    """Return each changed C++ file of a tree that holds an arm, with the macros of its arms (the change of an arm).

    The macros of a file are those of its copy in the working tree and of its copy at the base of the change.  A tree
    with no base of a change gives no file.  Complexity: one diff, one read of each changed C++ file at the base, and
    one parse tree of each copy.

    Raises:
        ParseError: If git cannot read the change, a file cannot be read, or the parse kit is not installed
    """
    from assay.core import git
    from assay.readers import tsast

    try:
        base = git.change_base(root)
        if base is None:
            return {}
        paths = [path for path in git.changed_files(root, base) if tsast.is_in_cpp_scope(path)]
        earlier = git.blobs(root, [f"{base}:{path}" for path in paths])
    except git.GitError as problem:
        raise ParseError(f"the change of {root} cannot be read: {problem}") from None
    found: dict[str, set[str]] = {}
    try:
        with tempfile.TemporaryDirectory(prefix="syntax-base-") as scratch:
            kept: list[str] = []
            for path, data in zip(paths, earlier, strict=True):
                if data is not None:
                    copy = Path(scratch) / path
                    copy.parent.mkdir(parents=True, exist_ok=True)
                    copy.write_bytes(data)
                    kept.append(path)
            present = [path for path in paths if (root / path).is_file()]
            trees = [*tsast.parse_files(root, present), *tsast.parse_files(Path(scratch), kept)]
    except (OSError, tsast.KitMissing) as problem:
        raise ParseError(f"the changed C++ files of {root} cannot be parsed: {problem}") from None
    for tree in trees:
        macros = arm_macros(tree)
        if macros:
            found.setdefault(tree.path.as_posix(), set()).update(macros)
    return {path: frozenset(macros) for path, macros in sorted(found.items())}


def part_inputs(root: Path) -> frozenset[str]:
    """Return the files whose change is a change of a part (the change of a part).

    These are each part, each file that a part reads, and each source that includes a part.  A name in an include can
    be the path from include/ or, in quotes, the path from the directory of the file.  A name that is no file of the
    tree gives nothing.  Complexity: one read of each source of test/ and of each file found.

    Raises:
        ParseError: If a file cannot be read
    """
    found: set[str] = set()
    waiting: list[str] = []
    try:
        for source in sorted((root / "test").glob("*.cpp")):
            parts = [f"test/{name.decode()}" for name in PART_INCLUDE.findall(source.read_bytes())]
            if parts:
                found.add(f"test/{source.name}")
                waiting += parts
        while waiting:
            path = posixpath.normpath(waiting.pop())
            if path in found or not (root / path).is_file():
                continue
            found.add(path)
            for quoted, angled in INCLUDE_LINE.findall((root / path).read_bytes()):
                name = (quoted or angled).decode()
                waiting.append(f"include/{name}")
                if quoted:
                    waiting.append(posixpath.join(posixpath.dirname(path), name))
    except OSError as problem:
        raise ParseError(f"the parts of the test programs of {root} cannot be read: {problem}") from None
    return frozenset(found)


def part_files(root: Path) -> frozenset[str]:
    """Return each changed file of a tree that part_inputs() holds (the change of a part).

    A tree with no base of a change gives no file.  Complexity: one diff and one call of part_inputs().

    Raises:
        ParseError: If git cannot read the change, or a file cannot be read
    """
    from assay.core import git

    try:
        base = git.change_base(root)
        changed = () if base is None else git.changed_files(root, base)
    except git.GitError as problem:
        raise ParseError(f"the change of {root} cannot be read: {problem}") from None
    return part_inputs(root).intersection(changed) if changed else frozenset()


def needs_parse_builds(root: Path) -> bool:
    """Tell if the change of a tree makes the parse builds necessary: a change of an arm or a change of a part.

    Raises:
        ParseError: If the change cannot be read
    """
    return bool(arm_files(root)) or bool(part_files(root))


def build_directory(root: Path, preset: str) -> Path:
    """Return the build directory of a configure preset of the presets files of a tree (the change of an arm).

    assay.readers.cmake gives the binaryDir of the preset or of a parent, with its macros expanded.

    Raises:
        ParseError: If no presets file gives the preset, or no binaryDir of the preset or of a parent applies
    """
    from assay.readers import cmake

    try:
        return cmake.build_directory(root, preset)
    except cmake.CmakeError as problem:
        raise ParseError(str(problem)) from None


def main(argv: list[str]) -> int:
    """Parse the arguments, and do the run of a parse build, or print the parse presets of a change.

    Args:
        argv: The words after `loop syntax`

    Returns:
        The exit status (the docstring of the module)
    """
    from assay.core import cli
    from assay.core.paths import REPO_ROOT

    parser = cli.parser("loop syntax", "parse each unit of all of a parse build with the quarantine plugin")
    parser.add_argument("build_dir", metavar="BUILD_DIR", nargs="?", help="a build of a preset syntax-*")
    parser.add_argument("-j", "--jobs", type=int, default=JOBS, help=f"the parses at one time; {JOBS} when not given")
    parser.add_argument("--changed", action="store_true", help="print each parse preset that the change needs")
    parser.add_argument("--root", type=Path, default=REPO_ROOT, help="the tree of BUILD_DIR or of --changed")
    options = parser.parse_args(argv)
    if options.jobs < 1:
        parser.error(f"JOBS must be a positive integer, not '{options.jobs}'")
    if options.changed == (options.build_dir is not None):
        parser.error("give BUILD_DIR or --changed, and not the two")
    if options.changed:
        try:
            needed = PARSE_PRESETS if needs_parse_builds(options.root.resolve()) else ()
        except ParseError as problem:
            check_report.write_line(f"loop syntax: {problem}", is_error=True)
            return 1
        for preset in needed:
            check_report.write_line(preset)
        return 0
    return run(Path(options.build_dir).resolve(), options.root.resolve(), options.jobs)
