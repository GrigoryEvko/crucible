"""gauge_plugin — the cost of the quarantine plugin for each unit and for each source of the plugin.

`loop gauge --plugin` measures the compile of each unit of a fixed sample with the plugin and with no plugin.  It
also samples one compile with the plugin through perf, and it gives the time of each source of the plugin.  The table
is the base line of each change that makes the plugin faster.  The measure takes minutes, so only its self-test is a
test.

Sample
    SAMPLE below fixes the units, so each run measures the same compiles.  A unit is the compile of one object of a
    build directory of the tree: the name of the build directory (build or build-vessel) and the end of the path of
    the object.  The end must name exactly one compile of the compile database (assay.readers.compdb).  The sample
    holds the largest product units, the sentinel unit of the Scan check, the three units of the tests with the
    largest plugin part (the rank below), and five small units, one from each layer.  A change of the sample makes
    each earlier record incomparable, so change it only together with a new base line.

Measure
    The compile is the compile of the build.  For an object build, it is a full compile into a temporary object, with
    no dependency file.  For a parse build (assay.core.configuration.is_parse_build), it is the parse of `loop syntax`
    (assay.loop.syntax.parse_words) with a temporary report directory.  The form with no plugin also removes -fplugin=,
    each plugin argument and the define CRUCIBLE_QUARANTINE_ACTIVE.  Each other word stays.

    Each round compiles the unit with no plugin and then with the plugin, one compile at a time, in the directory of
    the compile.  assay.core.meter gives the wall time, the CPU time, the user instructions of the compile and of each
    process that it starts, the system part of the CPU time, and the load average at the start.  A table gives the
    median (p50) of the rounds and the spread: the largest value less the smallest, as a part of the median.  The
    plugin part is the median with the plugin less the median with no plugin.  The wall time comes first, because the
    owner judges the speed of a build by its wall time.  The instruction count does not change with the load of the
    host, so it shows a change that is smaller than the spread of the wall time.  The perf samples below hold user
    cycles only, so the plugin part of the system time is the one view of the work of the kernel for the plugin, such
    as a call of realpath().

Profile
    After the rounds, `perf record` samples PERF_RUNS compiles with the plugin: the event PERF_EVENT at
    PERF_FREQUENCY samples each second, with the user call chain of each sample from the DWARF unwinder.  Two facts of
    the build host give two options.  With perf_event_paranoid 2, the kernel refuses a call chain that can hold kernel
    frames, so the record takes the user chain only (--user-callchains).  The lock limit of the user refuses a buffer
    of more than PERF_PAGES pages.  The record copies PERF_STACK bytes of the stack, the largest size that perf takes:
    a frame of the plugin can hold a large local array, and a smaller copy stops the unwinder inside such a frame.
    `perf report --stats` gives the lost records and the lost samples, and the table shows them.

Attribution
    `perf script` gives the frames of each sample, from the leaf, with the offset of each frame in its file.  For each
    frame in the plugin, addr2line gives the inline chain of the address from the debug information of the plugin:
    each function from the innermost, with the file of its body.  A caller frame holds a return address, so the
    address of such a frame is the return address less one, which is in the call.  The plugin compiles with
    -ffile-prefix-map, so the file of a function of the plugin is relative (for example ./include.cpp).  A library
    header or a header of GCC has an absolute path.

    A sample with no frame in the plugin is the work of the compiler.  Each other sample is the work of the plugin, and
    it goes to two places:
      * its source: the innermost function of the frames whose body is in a .cpp file of the plugin.  A sample whose
        plugin functions are all in plugin.h or rows.h goes to HEADER_SOURCE.
      * its function: the innermost function whose body is in a file of the plugin, plugin.h too.
    The time of a function then holds the time of the functions of GCC and of the library that it calls.  The seconds
    of a source are its part of the cycles of the compile, times the median wall time of the compile with the plugin.

The wrapper of the parse
    The plugin can put a function of its own in place of a language hook of GCC, such as lang_hooks.parse_file, and
    that function calls the hook of GCC.  The whole parse of the front end then runs under a frame of the plugin.  A
    sample whose innermost plugin function is such a wrapper is the work of GCC, and the table counts it apart.  A
    sample with a different plugin function inside the wrapper, such as a callback of a finished function, is the work
    of the plugin.  hook_names() reads the names of the wrappers from the sources of the plugin: each statement
    "lang_hooks.HOOK = NAME;".  Without this rule, the wrapper parse_and_walk got 42 % of the compile of Vigil.cpp.

Rank
    `--rank` measures each unit of one build whose source path, relative to the tree, matches a regular expression.
    It does no negative fixture.  Each unit compiles two times, with no plugin and with the plugin, in the form of the
    build, and JOBS compiles run at one time.  Each job runs in a process of its own, because the instruction counter
    of a process counts each process that it starts.  The rank sorts the units by the plugin part of the instructions,
    which the load of the host does not change, and it prints the largest and the smallest.

Record and compare
    --save FILE writes the result as JSON: the tree, its HEAD (with the words "with changes" for a tree whose tracked
    files differ from it), the load average at the start and at the end, and each run and each profile.  --compare
    FILE reads such a record, and it prints the change of the plugin part of each unit and of the time of each
    source.  Two records of different hours can have a different load of the host, so their wall times compare badly.

The pair
    --against TREE measures each unit in a second tree too, such as a tree of main beside a tree of a change.  Each
    round compiles the unit with no plugin in the first tree, and then with the plugin of each tree, in an order that
    changes in each round.  The second tree takes the compile with no plugin of the round as its own.  A drift of
    the load then reaches the two trees alike.  The command prints the tables of each tree and the change of the
    first tree against the second.  --save-against FILE writes the record of the second tree.

Usage
    loop gauge --plugin [--tree ROOT] [--runs N] [--perf-runs N] [--unit BUILD:OBJECT]... [--save FILE]
                        [--compare FILE] [--against TREE [--save-against FILE]]
    loop gauge --plugin --rank [--tree ROOT] [--build BUILD] [--match REGEX] [--jobs N] [--top N] [--save FILE]
    guard selftest tests.loop.test_gauge_plugin

    Run a measure inside `loop heavy -j 1`, so the slot pool of the host counts it and no other job of the pool
    shares its core.  Run a rank inside `loop heavy -j JOBS`.

Exit codes
    0  Each unit gives its numbers
    1  A unit is not in its compile database, a compile or a record fails, or a record file does not read
    2  A usage error
"""

from __future__ import annotations

import argparse
import concurrent.futures
import contextlib
import json
import os
import re
import statistics
import sys
import tempfile
from collections import Counter
from collections.abc import Iterable, Mapping, Sequence
from dataclasses import asdict, dataclass, field, replace
from pathlib import Path

from assay.core import cache, git, proc
from assay.core import configuration as build_config
from assay.core import meter as cost_meter
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT
from assay.guard.engines.plugin import runner as plugin_runner
from assay.loop import syntax
from assay.readers import compdb

DEFAULT_BUILD = "build"
VESSEL_BUILD = "build-vessel"
# The fixed sample (the sample): the build directory of each unit under the tree, and the end of the path of its
# object.  The order is the order of the tables.
# The three units of the tests with the largest plugin part came from a rank of the parse build of x86-64 on
# 2026-12-03, and the five small units are the smallest compiles of their directories there.
SAMPLE: tuple[tuple[str, str], ...] = (
    (VESSEL_BUILD, "crucible_dispatch_register_0.dir/register.cpp.o"),
    (DEFAULT_BUILD, "crucible_vigil.dir/src/Vigil.cpp.o"),
    (DEFAULT_BUILD, "layer_sentinel_foundation.dir/checks/foundation/core/Scan.cpp.o"),
    (DEFAULT_BUILD, "test_product_borrow_roster.dir/test_product_borrow_roster.cpp.o"),
    (DEFAULT_BUILD, "test_background_thread_run_in_row.dir/test_background_thread_run_in_row_meta.cpp.o"),
    (DEFAULT_BUILD, "test_background_thread_run_in_row.dir/test_background_thread_run_in_row_sweep.cpp.o"),
    (DEFAULT_BUILD, "foundation.dir/src/foundation/os/Poison.cpp.o"),
    (DEFAULT_BUILD, "fixy.dir/src/fixy/os/MonotonicClock.cpp.o"),
    (DEFAULT_BUILD, "test_core_scalar_values.dir/test_core_scalar_values.cpp.o"),
    (DEFAULT_BUILD, "test_cyclic.dir/test_cyclic.cpp.o"),
    (DEFAULT_BUILD, "layer_sentinel_foundation.dir/checks/foundation/reflect/Mix.cpp.o"),
)
RUNS = 3
PERF_RUNS = 1
PERF_EVENT = "cycles:u"
PERF_FREQUENCY = "499"
PERF_PAGES = "64"
PERF_STACK = "dwarf,65528"
PERF_RECORD = (
    "perf",
    "record",
    "-q",
    "-e",
    PERF_EVENT,
    "-F",
    PERF_FREQUENCY,
    "-m",
    PERF_PAGES,
    "--user-callchains",
    "--call-graph",
    PERF_STACK,
)
COMPILE_TIMEOUT_S = 3600.0
JOBS = 16
TOP = 12
# The sources of a rank with no --match: the tests of the tree, and the generated tests of a build directory.
RANK_MATCH = r"^(test|build[^/]*/test)/"
# The words that write a file beside the object of the build, and the object itself (the measure).
OPTIONS_WITH_VALUE = frozenset({"-o", "-MF", "-MT", "-MQ"})
OPTIONS_ALONE = frozenset({"-MD", "-MMD"})
PLUGIN_WORD = "-fplugin="
QUARANTINE_DEFINE = "-DCRUCIBLE_QUARANTINE_ACTIVE"
ROOT_ARGUMENT = f"{plugin_runner.PLUGIN_ARGUMENT}root="
PLUGIN_SOURCES = Path("utils") / "tools" / "quarantine"
# The process of the compiler proper, which loads the plugin.
COMPILER_PROCESS = "cc1plus"
# A statement of a plugin source that puts a function of the plugin in place of a language hook (the wrapper).
HOOK_STATEMENT = re.compile(r"\blang_hooks\.\w+\s*=\s*(\w+)\s*;")
# The source of a sample whose plugin functions are all in a header, and of a sample with no function in a file of
# the plugin (the attribution).
HEADER_SOURCE = "(plugin.h or rows.h)"
LIBRARY_SOURCE = "(library code only)"
# A frame line of perf script: the offset of the frame in its file, in the last parentheses.
FRAME_LINE = re.compile(r"\((?P<file>[^()]*)\+0x(?P<offset>[0-9a-fA-F]+)\)\s*$")
STATS_LINE = re.compile(r"^\s*(?P<kind>LOST|LOST_SAMPLES) events:\s*(?P<count>\d+)")
CLONE_SUFFIX = re.compile(r"\s*\[clone [^\]]*\]")
# The parts of the path of a fixture that must not compile: a directory neg/ or *_neg/, a file neg_*, and a witness.
FIXTURE_PARTS = ("/neg/", "_neg/", "/neg_", "/witness/")
FUNCTIONS_SHOWN = 30
NAME_WIDTH = 110
RECORD_FORMAT = 1
NONE_FORM = "none"
PLUGIN_FORM = "plugin"


class GaugeError(RuntimeError):
    """A unit, a compile, a record or a record file does not give its numbers."""


@dataclass(frozen=True)
class Unit:
    """One unit of the sample: the build directory under the tree, and the end of the path of its object."""

    build: str
    suffix: str

    @property
    def key(self) -> str:
        """The name of the unit in a record and on the command line: BUILD:OBJECT."""
        return f"{self.build}:{self.suffix}"


@dataclass(frozen=True)
class Compile:
    """The compile of one unit: its directory, its words with the plugin, its object, and the form of its build."""

    directory: str
    words: tuple[str, ...]
    object_path: str
    is_parse: bool


@dataclass(frozen=True)
class Run:
    """One compile of a round: its form, its exit, its wall and CPU time, its user instructions, the load and the
    system part of its CPU time."""

    form: str
    exit_code: int
    wall_s: float
    cpu_s: float
    instructions: int | None
    load: float
    system_s: float = 0.0


@dataclass
class Profile:
    """The samples of the records of one unit, in cycles of the event (the attribution).

    `total` holds each process of the compile, `compiler` the compiler proper, `plugin` the work of the plugin, and
    `wrapper` the work of GCC under a wrapper of a language hook.  `sources` and `functions` divide `plugin`.
    """

    records: int = 0
    samples: int = 0
    lost_records: int = 0
    lost_samples: int = 0
    total: int = 0
    compiler: int = 0
    plugin: int = 0
    wrapper: int = 0
    sources: Counter[str] = field(default_factory=Counter)
    functions: Counter[tuple[str, str]] = field(default_factory=Counter)

    def stored(self) -> dict[str, object]:
        """Return the profile as a JSON object of a record (record and compare)."""
        counts = ("records", "samples", "lost_records", "lost_samples", "total", "compiler", "plugin", "wrapper")
        stored: dict[str, object] = {name: getattr(self, name) for name in counts}
        stored["sources"] = dict(self.sources)
        stored["functions"] = [[name, source, period] for (name, source), period in self.functions.items()]
        return stored


@dataclass
class UnitResult:
    """The runs and the profile of one unit, or the problem that stopped its measure."""

    unit: Unit
    object_path: str = ""
    runs: list[Run] = field(default_factory=list)
    profile: Profile | None = None
    problem: str = ""


@dataclass(frozen=True)
class Spread:
    """The median of some values and their spread: the largest less the smallest, as a part of the median."""

    median: float
    spread: float


@dataclass(frozen=True)
class Summary:
    """The medians of one unit with no plugin and with the plugin, and the plugin part, in seconds and in G."""

    none_wall: Spread
    plugin_wall: Spread
    none_instructions: Spread
    plugin_instructions: Spread
    none_system: Spread
    plugin_system: Spread

    @property
    def part_s(self) -> float:
        """The plugin part of the wall time."""
        return self.plugin_wall.median - self.none_wall.median

    @property
    def system_part_s(self) -> float:
        """The plugin part of the system CPU time: the work of the kernel for the plugin, which perf cycles:u omits."""
        return self.plugin_system.median - self.none_system.median

    @property
    def part_g(self) -> float:
        """The plugin part of the instructions, in G."""
        return self.plugin_instructions.median - self.none_instructions.median


@dataclass(frozen=True)
class RankRow:
    """The compiles of one unit of a rank: its source, its object, and the two counts and wall times."""

    source: str
    object_path: str
    none_exit: int
    plugin_exit: int
    none_instructions: int
    plugin_instructions: int
    none_wall_s: float
    plugin_wall_s: float

    @property
    def part(self) -> int:
        """The plugin part of the instructions."""
        return self.plugin_instructions - self.none_instructions


def spread_of(values: Sequence[float]) -> Spread:
    """Return the median of some values and their spread (the measure).  Complexity: O(n log n)."""
    if not values:
        return Spread(0.0, 0.0)
    median = statistics.median(values)
    return Spread(median, (max(values) - min(values)) / median if median else 0.0)


def is_plugin_word(word: str) -> bool:
    """Tell if a word of a compile loads the plugin, gives it an argument, or turns on its region macros."""
    return word.startswith((PLUGIN_WORD, plugin_runner.PLUGIN_ARGUMENT)) or word == QUARANTINE_DEFINE


def without_plugin(words: Iterable[str]) -> list[str]:
    """Return the words of a compile with no plugin (the measure).  Complexity: linear in the words."""
    return [word for word in words if not is_plugin_word(word)]


def full_words(words: Iterable[str], target: str) -> list[str]:
    """Return the words of a full compile into the object `target`, with no dependency file (the measure)."""
    kept: list[str] = []
    skip_next = False
    for word in words:
        if skip_next:
            skip_next = False
            continue
        if word in OPTIONS_WITH_VALUE:
            skip_next = True
            continue
        if word in OPTIONS_ALONE:
            continue
        kept.append(word)
    return [*kept, "-o", target]


def form_words(compile_unit: Compile, form: str, scratch: Path, drops_native: bool = False) -> list[str]:
    """Return the words of one compile of a unit in a form, with its outputs in the directory `scratch`.

    Args:
        compile_unit: The compile of the unit
        form: NONE_FORM or PLUGIN_FORM
        scratch: An empty directory for the object or the report of the compile
        drops_native: Remove each native flag from a parse, as `loop syntax` does for a cross compiler
    """
    if compile_unit.is_parse:
        words = syntax.parse_words(compile_unit.words, scratch, drops_native)
    else:
        words = full_words(compile_unit.words, str(scratch / "unit.o"))
    return without_plugin(words) if form == NONE_FORM else words


def find_compile(build_dir: Path, suffix: str, is_parse: bool) -> Compile:
    """Return the compile of the one entry of the compile database of a build whose object ends with `suffix`.

    Raises:
        GaugeError: If the database cannot be read, or no entry or more than one entry ends with `suffix`, or the
            entry loads no plugin
    """
    try:
        rows = compdb.entries(build_dir)
    except compdb.CompdbError as problem:
        raise GaugeError(str(problem)) from None
    found = [row for row in rows if row.output is not None and row.output.endswith(suffix)]
    if len(found) != 1:
        shown = ", ".join(str(row.output) for row in found[:5]) or "none"
        raise GaugeError(
            f"{len(found)} compiles of {build_dir} have an object that ends with {suffix} ({shown}).  Give an end of "
            f"the object path that names exactly one compile"
        )
    row = found[0]
    words = row.argv()
    if not any(word.startswith(PLUGIN_WORD) for word in words):
        raise GaugeError(f"the compile of {row.output} in {build_dir} loads no quarantine plugin")
    return Compile(row.directory, words, str(row.output), is_parse)


def plugin_of(words: Sequence[str]) -> str:
    """Return the path of the plugin that a compile loads, or an empty text."""
    return next((word.removeprefix(PLUGIN_WORD) for word in words if word.startswith(PLUGIN_WORD)), "")


def root_of(words: Sequence[str]) -> str:
    """Return the source root that a compile gives the plugin, or an empty text."""
    return next((word.removeprefix(ROOT_ARGUMENT) for word in words if word.startswith(ROOT_ARGUMENT)), "")


def measure_compile(directory: str, words: list[str]) -> Run:
    """Run one compile in its directory, and return its numbers with no form.

    Raises:
        OSError: If the compiler cannot start
    """
    with contextlib.chdir(directory):
        measured = cost_meter.measure(words, count_instructions=True)
    return Run(
        "",
        measured.exit_code,
        measured.wall_s,
        measured.cpu_s,
        measured.instructions,
        measured.load,
        measured.system_s,
    )


def one_compile(compile_unit: Compile, form: str, drops_native: bool) -> Run:
    """Run one compile of a unit in a form, with its outputs in a temporary directory (the measure).

    Raises:
        GaugeError: If the compiler cannot start, or a signal ended the compile
    """
    with tempfile.TemporaryDirectory(prefix="plugin-gauge-") as scratch:
        try:
            words = form_words(compile_unit, form, Path(scratch), drops_native)
            measured = measure_compile(compile_unit.directory, words)
        except OSError as problem:
            raise GaugeError(f"the compiler of {compile_unit.object_path} cannot start: {problem}") from None
    if measured.exit_code < 0:
        raise GaugeError(f"the signal {-measured.exit_code} ended the compile of {compile_unit.object_path}")
    return replace(measured, form=form)


def run_rounds(compiles: Sequence[Compile], runs: int, drops_native: bool) -> list[list[Run]]:
    """Run the rounds of one unit in one tree, or in two trees, and return the runs of each tree (the measure).

    Each round compiles the unit with no plugin in the first tree, and then with the plugin of each tree.  The second
    tree takes the compile with no plugin of the round as its own, and the order of the two plugins changes in each
    round, so a drift of the load reaches the two trees alike (the pair).

    Raises:
        GaugeError: If a compile cannot start, or a signal ended it
    """
    done: list[list[Run]] = [[] for _ in compiles]
    for round_index in range(runs):
        none = one_compile(compiles[0], NONE_FORM, drops_native)
        for side in done:
            side.append(none)
        order = list(range(len(compiles)))
        for index in order if round_index % 2 == 0 else reversed(order):
            done[index].append(one_compile(compiles[index], PLUGIN_FORM, drops_native))
    return done


def hook_names(source_dir: Path) -> frozenset[str]:
    """Return the name of each function of the plugin that takes the place of a language hook (the wrapper).

    Complexity: linear in the size of the sources.
    """
    names: set[str] = set()
    for path in sorted(source_dir.glob("*.cpp")):
        names.update(HOOK_STATEMENT.findall(path.read_text(encoding="utf-8", errors="replace")))
    return frozenset(names)


def bare_name(name: str) -> str:
    """Return the last part of a function name of addr2line, with no parameters, no scope and no clone suffix.

    For example, "crucible_plugin::(anonymous namespace)::parse_and_walk()" gives "parse_and_walk".
    Complexity: linear in the length of the name.
    """
    text = CLONE_SUFFIX.sub("", name).strip()
    if text.endswith(")"):
        depth = 0
        for index in range(len(text) - 1, -1, -1):
            if text[index] == ")":
                depth += 1
            elif text[index] == "(":
                depth -= 1
                if depth == 0:
                    text = text[:index]
                    break
    depth = 0
    start = 0
    for index, character in enumerate(text):
        if character in "(<":
            depth += 1
        elif character in ")>":
            depth -= 1
        elif depth == 0 and text.startswith("::", index):
            start = index + 2
    return text[start:]


def plugin_source(path: str) -> str | None:
    """Return the file of the plugin that a debug path names, or None for a file outside the plugin (the attribution).

    The plugin compiles with -ffile-prefix-map, so its own files have relative paths, such as ././include.cpp.
    """
    if not path or path.startswith(("/", "?")):
        return None
    while path.startswith("./"):
        path = path[2:]
    return path or None


def read_samples(lines: Iterable[str], plugin: str) -> tuple[Counter[tuple[str, tuple[int, ...]]], int]:
    """Return the period of each process and chain of plugin addresses in the text of `perf script` (the attribution).

    The text is the output of perf script --no-inline -F comm,period,ip,dsoff: a head line with the process and the
    period of the sample, one line for each frame from the leaf, and an empty line.  The address of a frame of the
    plugin is its offset, less one for a frame that is not the leaf.  `plugin` is the path of the plugin, as the
    compile loads it.

    Returns:
        The period of each distinct process and chain, and the number of samples

    Complexity: linear in the lines.
    """
    names = {plugin, os.path.realpath(plugin)}
    found: Counter[tuple[str, tuple[int, ...]]] = Counter()
    count = 0
    process = ""
    period = 0
    position = 0
    addresses: list[int] = []
    is_open = False
    for line in lines:
        if not line.strip():
            if is_open:
                found[(process, tuple(addresses))] += period
                count += 1
            is_open, addresses, position = False, [], 0
            continue
        if not line[0].isspace():
            words = line.split()
            if len(words) < 2 or not words[-1].isdigit():
                continue
            process, period, is_open = " ".join(words[:-1]), int(words[-1]), True
            continue
        match = FRAME_LINE.search(line)
        if is_open and match is not None and match["file"] in names:
            offset = int(match["offset"], 16)
            addresses.append(offset if position == 0 else offset - 1)
        position += 1
    if is_open:
        found[(process, tuple(addresses))] += period
        count += 1
    return found, count


def read_chains(text: str) -> dict[int, tuple[tuple[str, str], ...]]:
    """Return the inline chain of each address in the output of addr2line -a -i -f -C (the attribution).

    Each chain holds each function from the innermost, with the file of its body.  Complexity: linear in the text.
    """
    chains: dict[int, tuple[tuple[str, str], ...]] = {}
    current: list[tuple[str, str]] = []
    address: int | None = None
    lines = text.splitlines()
    index = 0
    while index < len(lines):
        line = lines[index]
        if line.startswith("0x"):
            if address is not None:
                chains[address] = tuple(current)
            address, current = int(line, 16), []
            index += 1
            continue
        location = lines[index + 1] if index + 1 < len(lines) else "??:0"
        current.append((line, location.rsplit(":", 1)[0] if ":" in location else location))
        index += 2
    if address is not None:
        chains[address] = tuple(current)
    return chains


def symbolize(plugin: str, addresses: Iterable[int]) -> dict[int, tuple[tuple[str, str], ...]]:
    """Return the inline chain of each address of the plugin, from addr2line and the debug information of the plugin.

    Raises:
        GaugeError: If addr2line cannot start or fails
    """
    listing = "".join(f"{address:#x}\n" for address in sorted(set(addresses)))
    try:
        command = ["addr2line", "-a", "-i", "-f", "-C", "-e", plugin]
        done = proc.run(proc.Command(command, timeout_s=proc.TOOL_S, stdin=listing.encode("ascii")))
    except proc.ToolFailed as problem:
        raise GaugeError(f"addr2line does not run on {plugin}: {problem}") from None
    if done.exit != 0:
        raise GaugeError(f"addr2line exits with {done.exit} on {plugin}: {done.err[-2000:]}")
    return read_chains(done.out)


def attribute(
    found: Mapping[tuple[str, tuple[int, ...]], int],
    chains: Mapping[int, tuple[tuple[str, str], ...]],
    hooks: frozenset[str],
    profile: Profile,
) -> None:
    """Add the samples of one record to a profile (the attribution, the wrapper of the parse).

    Complexity: linear in the frames of the distinct chains.
    """
    for (process, addresses), period in found.items():
        profile.total += period
        if process != COMPILER_PROCESS:
            continue
        profile.compiler += period
        if not addresses:
            continue
        entries = [entry for address in addresses for entry in chains.get(address, ())]
        named = [(name, source) for name, path in entries if (source := plugin_source(path)) is not None]
        if named and bare_name(named[0][0]) in hooks:
            profile.wrapper += period
            continue
        profile.plugin += period
        unit_source = next((source for _, source in named if source.endswith(".cpp")), None)
        if unit_source is None:
            unit_source = HEADER_SOURCE if named else LIBRARY_SOURCE
        profile.sources[unit_source] += period
        if named:
            profile.functions[named[0]] += period
        else:
            profile.functions[(entries[0][0] if entries else "??", LIBRARY_SOURCE)] += period


def read_lost(text: str) -> tuple[int, int]:
    """Return the lost records and the lost samples of the first block of `perf report --stats` (the profile)."""
    counts: dict[str, int] = {}
    for line in text.splitlines():
        match = STATS_LINE.match(line)
        if match is not None and match["kind"] not in counts:
            counts[match["kind"]] = int(match["count"])
    return counts.get("LOST", 0), counts.get("LOST_SAMPLES", 0)


def record_profile(compile_unit: Compile, records: int, drops_native: bool, profile: Profile) -> None:
    """Sample `records` compiles of a unit with the plugin through perf, and add them to a profile (the profile).

    The data of perf goes to a temporary directory of the work root of assay.core.cache, which is not in a checkout.
    One record can hold some hundred MB.

    Raises:
        GaugeError: If perf cannot start, a record fails, or the compile names no plugin or no root
    """
    plugin, root = plugin_of(compile_unit.words), root_of(compile_unit.words)
    if not plugin or not root:
        raise GaugeError(f"the compile of {compile_unit.object_path} gives no plugin or no root argument")
    hooks = hook_names(Path(root) / PLUGIN_SOURCES)
    work = cache.work_root()
    work.mkdir(parents=True, exist_ok=True)
    for _ in range(records):
        with tempfile.TemporaryDirectory(prefix="plugin-gauge-perf-", dir=work) as scratch:
            data = str(Path(scratch) / "perf.data")
            outputs = Path(scratch) / "outputs"
            outputs.mkdir()
            words = form_words(compile_unit, PLUGIN_FORM, outputs, drops_native)
            done = run_tool([*PERF_RECORD, "-o", data, "--", *words], compile_unit.directory, proc.Output.DISCARD)
            if done.exit != 0:
                problem = done.err[-2000:]
                raise GaugeError(f"perf record of {compile_unit.object_path} exits with {done.exit}: {problem}")
            stats = run_tool(["perf", "report", "--stats", "-i", data], compile_unit.directory, proc.Output.CAPTURE)
            lost_records, lost_samples = read_lost(stats.out)
            found, count = script_samples(data, plugin, compile_unit.directory)
        chains = symbolize(plugin, (address for _, addresses in found for address in addresses))
        attribute(found, chains, hooks, profile)
        profile.records += 1
        profile.samples += count
        profile.lost_records += lost_records
        profile.lost_samples += lost_samples


def run_tool(command: list[str], directory: str, stdout: str) -> proc.Completed:
    """Run one command of perf in a directory, and return its result.

    Raises:
        GaugeError: If the command cannot start or runs past COMPILE_TIMEOUT_S
    """
    try:
        return proc.run(proc.Command(command, timeout_s=COMPILE_TIMEOUT_S, cwd=directory, stdout=stdout))
    except proc.ToolFailed as problem:
        raise GaugeError(f"{command[0]} {command[1]} does not run: {problem}") from None


def script_samples(data: str, plugin: str, directory: str) -> tuple[Counter[tuple[str, tuple[int, ...]]], int]:
    """Return the samples of one record of perf and their number (read_samples()), from a stream of `perf script`.

    Raises:
        GaugeError: If perf script cannot start, runs past COMPILE_TIMEOUT_S, or fails
    """
    command = ["perf", "script", "--no-inline", "-i", data, "-F", "comm,period,ip,dsoff"]
    try:
        running = proc.start(
            proc.Command(
                command,
                timeout_s=COMPILE_TIMEOUT_S,
                cwd=directory,
                stdout=proc.Output.STREAM,
                stderr=proc.Output.DISCARD,
            )
        )
        found = read_samples(running, plugin)
        done = running.wait()
    except proc.ToolFailed as problem:
        raise GaugeError(f"perf script does not run: {problem}") from None
    if done.exit != 0:
        raise GaugeError(f"perf script exits with {done.exit} on {data}")
    return found


def measure_unit(trees: Sequence[Path], unit: Unit, runs: int, records: int) -> list[UnitResult]:
    """Measure one unit in each tree: the rounds, and then a profile of each tree when `records` is more than 0.

    One tree gives the measure, and two trees give the pair (the measure, the profile, the pair).  The result of each
    tree is in the order of `trees`.
    """
    results = [UnitResult(unit) for _ in trees]
    try:
        compiles = []
        for result, tree in zip(results, trees, strict=True):
            build_dir = tree / unit.build
            compile_unit = find_compile(build_dir, unit.suffix, build_config.is_parse_build(build_dir))
            result.object_path = os.path.relpath(compile_unit.object_path, build_dir)
            compiles.append(compile_unit)
        drops_native = compiles[0].is_parse and syntax.refuses_native(compiles[0].words[0])
        for result, done in zip(results, run_rounds(compiles, runs, drops_native), strict=True):
            result.runs = done
        failed = [run for result in results for run in result.runs if run.exit_code != 0]
        if failed:
            first = failed[0].exit_code
            for result in results:
                result.problem = f"{len(failed)} compiles exit with a status that is not 0, the first with {first}"
            return results
        for result, compile_unit in zip(results, compiles, strict=True):
            if records > 0:
                profile = Profile()
                record_profile(compile_unit, records, drops_native, profile)
                result.profile = profile
    except GaugeError as problem:
        for result in results:
            result.problem = str(problem)
    return results


def summary_of(runs: Sequence[Run]) -> Summary:
    """Return the medians and the spreads of the runs of one unit (the measure)."""

    def values(form: str, name: str) -> list[float]:
        picked = [run for run in runs if run.form == form]
        if name == "wall":
            return [run.wall_s for run in picked]
        if name == "system":
            return [run.system_s for run in picked]
        return [run.instructions / 1e9 for run in picked if run.instructions is not None]

    return Summary(
        spread_of(values(NONE_FORM, "wall")),
        spread_of(values(PLUGIN_FORM, "wall")),
        spread_of(values(NONE_FORM, "instructions")),
        spread_of(values(PLUGIN_FORM, "instructions")),
        spread_of(values(NONE_FORM, "system")),
        spread_of(values(PLUGIN_FORM, "system")),
    )


def source_ms(result: UnitResult) -> dict[str, float]:
    """Return the milliseconds of each source of the plugin in a unit: its part of the cycles times the wall p50."""
    profile = result.profile
    if profile is None or profile.total == 0:
        return {}
    wall = summary_of(result.runs).plugin_wall.median
    return {source: 1000.0 * wall * period / profile.total for source, period in profile.sources.items()}


def load_text() -> str:
    """Return the load average of the host over 1, 5 and 15 minutes."""
    try:
        return " ".join(f"{value:.1f}" for value in os.getloadavg())
    except OSError:
        return "unknown"


def units_table(results: Sequence[UnitResult]) -> list[str]:
    """Return the lines of the table of the units (the output): the medians, the spreads and the plugin part."""
    head = (
        f"{'#':>3}  {'wall no plugin':>15}  {'wall plugin':>15}  {'part s':>7}  {'part %':>6}"
        f"  {'instr no plugin':>16}  {'instr plugin':>16}  {'part G':>7}  {'part %':>6}  {'sys s':>5}"
        f"  {'perf s':>6}  {'perf %':>6}  {'samples':>7}  {'lost':>4}  {'load':>4}  unit"
    )
    lines = [head]
    for index, result in enumerate(results, start=1):
        if result.problem:
            lines.append(f"{index:3}  {result.unit.key}: {result.problem}")
            continue
        summary = summary_of(result.runs)
        load = statistics.median(run.load for run in result.runs) if result.runs else 0.0
        perf_s, perf_part, samples, lost = "-", "-", "-", "-"
        profile = result.profile
        if profile is not None and profile.total:
            share = profile.plugin / profile.total
            perf_s, perf_part = f"{share * summary.plugin_wall.median:.2f}", f"{share:.1%}"
            samples, lost = str(profile.samples), f"{profile.lost_records}/{profile.lost_samples}"
        wall_share = summary.part_s / summary.plugin_wall.median if summary.plugin_wall.median else 0.0
        count_share = summary.part_g / summary.plugin_instructions.median if summary.plugin_instructions.median else 0.0
        lines.append(
            f"{index:3}  {summary.none_wall.median:7.2f} s {summary.none_wall.spread:5.1%}"
            f"  {summary.plugin_wall.median:7.2f} s {summary.plugin_wall.spread:5.1%}"
            f"  {summary.part_s:7.2f}  {wall_share:6.1%}"
            f"  {summary.none_instructions.median:8.2f} G {summary.none_instructions.spread:5.2%}"
            f"  {summary.plugin_instructions.median:8.2f} G {summary.plugin_instructions.spread:5.2%}"
            f"  {summary.part_g:7.2f}  {count_share:6.1%}  {summary.system_part_s:5.2f}"
            f"  {perf_s:>6}  {perf_part:>6}  {samples:>7}  {lost:>4}"
            f"  {load:4.0f}  {result.unit.key}"
        )
    return lines


def sources_table(results: Sequence[UnitResult], against: Mapping[str, Mapping[str, float]] | None = None) -> list[str]:
    """Return the lines of the table of the sources: the milliseconds of each source in each unit (the output).

    With `against`, each cell is the change against the milliseconds of the same unit and source in a record.
    """
    by_unit = {result.unit.key: source_ms(result) for result in results}
    totals = dict.fromkeys((source for spent in (against or {}).values() for source in spent), 0.0)
    for spent in by_unit.values():
        for source, value in spent.items():
            totals[source] = totals.get(source, 0.0) + value
    columns = [f"{index:>8}" for index in range(1, len(results) + 1)]
    lines = [f"{'source':24}{''.join(columns)}   (ms; a column is the unit of that number in the table of the units)"]
    for source, _ in sorted(totals.items(), key=lambda item: (-item[1], item[0])):
        cells = []
        for result in results:
            spent = by_unit[result.unit.key]
            if against is None:
                cells.append(f"{spent.get(source, 0.0):8.0f}" if spent else f"{'-':>8}")
                continue
            before = against.get(result.unit.key)
            change = None if before is None or not spent else spent.get(source, 0.0) - before.get(source, 0.0)
            cells.append(f"{'-':>8}" if change is None else f"{change:+8.0f}")
        lines.append(f"{source:24}{''.join(cells)}")
    return lines


def functions_table(index: int, result: UnitResult) -> list[str]:
    """Return the lines of the FUNCTIONS_SHOWN functions of one unit with the most samples (the output)."""
    profile = result.profile
    if profile is None or not profile.total:
        return []
    wall = summary_of(result.runs).plugin_wall.median
    lines = [
        f"unit {index} ({result.unit.key}): the {FUNCTIONS_SHOWN} plugin functions with the most samples",
        f"{'ms':>8}  {'% of compile':>12}  {'file':22}  function",
    ]
    for (name, source), period in profile.functions.most_common(FUNCTIONS_SHOWN):
        share = period / profile.total
        lines.append(f"{1000.0 * wall * share:8.0f}  {share:12.2%}  {source:22}  {name[:NAME_WIDTH]}")
    return lines


def compare_table(results: Sequence[UnitResult], before: Mapping[str, UnitResult]) -> list[str]:
    """Return the lines of the change of the plugin part of each unit against a record (record and compare)."""
    lines = ["  #  part s before   after  change    part G before    after   change  unit"]
    for index, result in enumerate(results, start=1):
        earlier = before.get(result.unit.key)
        if earlier is None or earlier.problem or result.problem:
            lines.append(f"{index:3}  no compare: the record or this run has no numbers for {result.unit.key}")
            continue
        old, new = summary_of(earlier.runs), summary_of(result.runs)
        lines.append(
            f"{index:3}  {old.part_s:13.2f} {new.part_s:7.2f} {new.part_s - old.part_s:+7.2f}"
            f"  {old.part_g:15.2f} {new.part_g:8.2f} {new.part_g - old.part_g:+8.2f}  {result.unit.key}"
        )
    return lines


def record_of(tree: Path, results: Sequence[UnitResult], loads: tuple[str, str]) -> dict[str, object]:
    """Return the JSON object of a record of a measure (record and compare)."""
    head = head_of(tree)
    units = [
        {
            "unit": result.unit.key,
            "object": result.object_path,
            "problem": result.problem,
            "runs": [asdict(run) for run in result.runs],
            "profile": None if result.profile is None else result.profile.stored(),
        }
        for result in results
    ]
    return {"format": RECORD_FORMAT, "tree": str(tree), "head": head, "load": list(loads), "units": units}


def read_record(path: Path) -> dict[str, UnitResult]:
    """Return the result of each unit of a record file, by the key of the unit (record and compare).

    Raises:
        GaugeError: If the file cannot be read or does not have the format of a record
    """
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
        if document.get("format") != RECORD_FORMAT:
            raise ValueError(f"the format is {document.get('format')!r}, not {RECORD_FORMAT}")
        results: dict[str, UnitResult] = {}
        for item in document["units"]:
            build, _, suffix = str(item["unit"]).partition(":")
            runs = [Run(**run) for run in item["runs"]]
            result = UnitResult(Unit(build, suffix), str(item["object"]), runs, None, str(item["problem"]))
            stored = item["profile"]
            if stored is not None:
                sources = Counter({str(source): int(period) for source, period in stored.pop("sources").items()})
                pairs = {(str(name), str(source)): int(period) for name, source, period in stored.pop("functions")}
                result.profile = Profile(**stored, sources=sources, functions=Counter(pairs))
            results[result.unit.key] = result
    except (OSError, ValueError, KeyError, TypeError) as problem:
        raise GaugeError(f"the record {path} does not read: {problem}") from None
    return results


def parsed_unit(text: str) -> Unit:
    """Return the unit of a word BUILD:OBJECT of --unit.

    Raises:
        argparse.ArgumentTypeError: If the word has no build or no object
    """
    build, colon, suffix = text.partition(":")
    if not colon or not build or not suffix or "/" in build:
        raise argparse.ArgumentTypeError(
            f"give a unit as BUILD:OBJECT, such as build:crucible_vigil.dir/src/Vigil.cpp.o, not {text!r}"
        )
    return Unit(build, suffix)


@dataclass(frozen=True)
class Request:
    """The words of a measure: the tree, the tree of the pair or None, the rounds, the perf records and the files."""

    tree: Path
    against: Path | None
    runs: int
    records: int
    save: Path | None
    save_against: Path | None
    compare: Path | None


def measure(request: Request, units: Sequence[Unit]) -> int:
    """Measure each unit in the tree, and in the tree of the pair, print the tables, and write or compare records.

    Returns:
        ExitCode.OK when each unit gives its numbers, else ExitCode.FINDINGS
    """
    before = read_record(request.compare) if request.compare is not None else None
    trees = [request.tree] if request.against is None else [request.tree, request.against]
    start_load = load_text()
    write_lines([f"loop gauge --plugin: {len(units)} units, {request.runs} rounds, {request.records} perf records"])
    write_lines(f"tree {index}: {tree} at {head_of(tree)}" for index, tree in enumerate(trees, start=1))
    sides: list[list[UnitResult]] = [[] for _ in trees]
    for index, unit in enumerate(units, start=1):
        measured = measure_unit(trees, unit, request.runs, request.records)
        for side, result in zip(sides, measured, strict=True):
            side.append(result)
        write_lines([f"unit {index} {unit.key}: {measured[0].problem or 'measured'}; load average {load_text()}"])
    loads = (start_load, load_text())
    for tree, results in zip(trees, sides, strict=True):
        write_tables(tree, results, loads)
    if before is not None:
        write_compare(sides[0], before, str(request.compare))
    if request.against is not None:
        write_compare(sides[0], {result.unit.key: result for result in sides[1]}, f"{request.against} in each round")
    for path, tree, results in ((request.save, trees[0], sides[0]), (request.save_against, trees[-1], sides[-1])):
        if path is not None:
            path.write_text(f"{json.dumps(record_of(tree, results, loads), indent=1)}\n", encoding="utf-8")
            write_lines(["", f"the record of {tree} is in {path}"])
    return ExitCode.FINDINGS if any(result.problem for side in sides for result in side) else ExitCode.OK


def head_of(tree: Path) -> str:
    """Return the HEAD commit of a tree, with the words "with changes" when a tracked file differs from it.

    A directory that is no git work tree gives "unknown".
    """
    try:
        head = git.head(tree)
        return head if git.is_clean(tree) else f"{head} with changes"
    except git.GitError:
        return "unknown"


def write_tables(tree: Path, results: Sequence[UnitResult], loads: tuple[str, str]) -> None:
    """Write the table of the units, the table of the sources and the functions of each unit of one tree."""
    write_lines(["", f"units of {tree} (p50 and spread; load average at the start {loads[0]}, at the end {loads[1]})"])
    write_lines(units_table(results))
    write_lines(["", f"sources of the plugin of {tree}", *sources_table(results)])
    for index, result in enumerate(results, start=1):
        lines = functions_table(index, result)
        write_lines(["", *lines] if lines else [])


def write_compare(results: Sequence[UnitResult], before: Mapping[str, UnitResult], name: str) -> None:
    """Write the change of the plugin part of each unit, and of the ms of each source, against the results `before`."""
    write_lines(["", f"change of the plugin part against {name}", *compare_table(results, before)])
    earlier = {key: source_ms(result) for key, result in before.items()}
    write_lines(["", f"change of the ms of each source against {name}", *sources_table(results, earlier)])


def write_lines(lines: Iterable[str]) -> None:
    """Write each line to the standard output."""
    for line in lines:
        check_report.write_line(line)


@dataclass(frozen=True)
class RankTask:
    """One unit of a rank: its source relative to the tree, its compile and whether the compile drops native flags."""

    source: str
    compile_unit: Compile
    drops_native: bool


def rank_one(task: RankTask) -> RankRow:
    """Compile one unit of a rank with no plugin and with the plugin, and return its row (the rank).

    A process of the pool calls it, so its instruction counter counts only the compiles of this unit.
    """
    counts: dict[str, Run] = {}
    for form in (NONE_FORM, PLUGIN_FORM):
        with tempfile.TemporaryDirectory(prefix="plugin-rank-") as scratch:
            words = form_words(task.compile_unit, form, Path(scratch), task.drops_native)
            try:
                counts[form] = measure_compile(task.compile_unit.directory, words)
            except OSError:
                counts[form] = Run(form, 127, 0.0, 0.0, None, 0.0)
    none, plugin = counts[NONE_FORM], counts[PLUGIN_FORM]
    return RankRow(
        task.source,
        task.compile_unit.object_path,
        none.exit_code,
        plugin.exit_code,
        none.instructions or 0,
        plugin.instructions or 0,
        none.wall_s,
        plugin.wall_s,
    )


def is_fixture(source: str) -> bool:
    """Tell if a source path is a negative fixture or a witness fixture (the rank)."""
    return any(part in f"/{source}" for part in FIXTURE_PARTS)


def rank_tasks(tree: Path, build_dir: Path, match: re.Pattern[str]) -> list[RankTask]:
    """Return a task for each unit of a build that loads the plugin and whose source matches (the rank).

    Raises:
        GaugeError: If the compile database cannot be read
    """
    try:
        rows = compdb.entries(build_dir)
    except compdb.CompdbError as problem:
        raise GaugeError(str(problem)) from None
    is_parse = build_config.is_parse_build(build_dir)
    native: dict[str, bool] = {}
    tasks = []
    for row in rows:
        source = os.path.relpath(row.file, tree)
        if row.output is None or is_fixture(source) or not match.search(source):
            continue
        words = row.argv()
        if not any(word.startswith(PLUGIN_WORD) for word in words):
            continue
        if is_parse and words[0] not in native:
            native[words[0]] = syntax.refuses_native(words[0])
        compile_unit = Compile(row.directory, words, str(row.output), is_parse)
        tasks.append(RankTask(source, compile_unit, is_parse and native[words[0]]))
    return tasks


def rank_table(rows: Sequence[RankRow], top: int) -> list[str]:
    """Return the lines of the rank: the `top` units with the largest plugin part, then the `top` smallest compiles."""
    good = [row for row in rows if row.none_exit == 0 and row.plugin_exit == 0]
    head = f"{'part G':>8}  {'no plugin G':>11}  {'plugin G':>8}  {'part %':>6}  source"
    lines = [
        f"{len(good)} units compile in the two forms, {len(rows) - len(good)} do not",
        f"the {top} units with the largest plugin part of the instructions",
        head,
        *(rank_line(row) for row in sorted(good, key=lambda row: -row.part)[:top]),
        f"the {top} units with the smallest compile with the plugin",
        head,
        *(rank_line(row) for row in sorted(good, key=lambda row: row.plugin_instructions)[:top]),
    ]
    for row in rows:
        if row not in good:
            lines.append(f"FAILED {row.source}: exit {row.none_exit} with no plugin, {row.plugin_exit} with the plugin")
    return lines


def rank_line(row: RankRow) -> str:
    """Return the line of one unit of the rank."""
    share = row.part / row.plugin_instructions if row.plugin_instructions else 0.0
    counts = f"{row.part / 1e9:8.2f}  {row.none_instructions / 1e9:11.2f}  {row.plugin_instructions / 1e9:8.2f}"
    return f"{counts}  {share:6.1%}  {row.source}"


def rank(tree: Path, build: str, match: re.Pattern[str], jobs: int, top: int, save: Path | None) -> int:
    """Rank the units of a build by the plugin part of the instructions, and print the rank (the rank).

    Returns:
        ExitCode.OK when each unit compiles in the two forms, else ExitCode.FINDINGS
    """
    tasks = rank_tasks(tree, tree / build, match)
    write_lines([f"loop gauge --plugin --rank: {len(tasks)} units of {tree / build}, {jobs} jobs"])
    write_lines([f"load average at the start {load_text()}"])
    with concurrent.futures.ProcessPoolExecutor(max_workers=jobs) as pool:
        rows = list(pool.map(rank_one, tasks))
    write_lines([f"load average at the end {load_text()}", *rank_table(rows, top)])
    if save is not None:
        document = {"format": RECORD_FORMAT, "tree": str(tree), "build": build, "rows": [asdict(row) for row in rows]}
        save.write_text(f"{json.dumps(document, indent=1)}\n", encoding="utf-8")
        write_lines([f"the rank is in {save}"])
    failed = [row for row in rows if row.none_exit != 0 or row.plugin_exit != 0]
    return ExitCode.FINDINGS if failed or not rows else ExitCode.OK


def parser_of() -> argparse.ArgumentParser:
    """Return the parser of the words after `loop gauge --plugin`."""
    description = "Measure the quarantine plugin for each unit and each plugin source."
    parser = argparse.ArgumentParser(prog="loop gauge --plugin", description=description)
    parser.add_argument("--tree", type=Path, default=REPO_ROOT, help="the tree of the build directories")
    parser.add_argument("--runs", type=int, default=RUNS, help="the rounds of each unit")
    parser.add_argument("--perf-runs", type=int, default=PERF_RUNS, help="the perf records of each unit, 0 for none")
    unit_help = "a unit BUILD:OBJECT in place of the sample; give it again for more units"
    parser.add_argument("--unit", type=parsed_unit, action="append", default=None, help=unit_help)
    parser.add_argument("--save", type=Path, default=None, help="write the record as JSON to this file")
    parser.add_argument("--compare", type=Path, default=None, help="print the change against this record")
    against_help = "measure the units of this tree too, in the same rounds, and print the change against it"
    parser.add_argument("--against", type=Path, default=None, help=against_help)
    parser.add_argument("--save-against", type=Path, default=None, help="write the record of --against to this file")
    parser.add_argument("--rank", action="store_true", help="rank the units of a build by the plugin part")
    parser.add_argument("--build", default=DEFAULT_BUILD, help="the build directory of a rank, under the tree")
    parser.add_argument("--match", default=RANK_MATCH, help="the regular expression of the sources of a rank")
    parser.add_argument("--jobs", type=int, default=JOBS, help="the compiles of a rank at one time")
    parser.add_argument("--top", type=int, default=TOP, help="the units of each list of a rank")
    return parser


def main(argv: list[str]) -> int:
    """Parse the words after `loop gauge --plugin`, and run the measure or the rank.

    Args:
        argv: The words after `loop gauge --plugin`

    Returns:
        The exit status
    """
    options = parser_of().parse_args(argv)
    if options.runs < 1 or options.perf_runs < 0 or options.jobs < 1 or options.top < 1:
        text = "loop gauge --plugin: --runs, --jobs and --top take a positive number, and --perf-runs takes 0 or more."
        check_report.write_line(text, is_error=True)
        return ExitCode.USAGE
    try:
        match = re.compile(options.match)
    except re.error as problem:
        check_report.write_line(f"loop gauge --plugin: --match is no regular expression: {problem}", is_error=True)
        return ExitCode.USAGE
    if options.save_against is not None and options.against is None:
        check_report.write_line("loop gauge --plugin: --save-against takes a tree of --against.", is_error=True)
        return ExitCode.USAGE
    tree = options.tree.resolve()
    against = options.against.resolve() if options.against is not None else None
    try:
        if options.rank:
            return rank(tree, options.build, match, options.jobs, options.top, options.save)
        units = options.unit or [Unit(build, suffix) for build, suffix in SAMPLE]
        request = Request(
            tree, against, options.runs, options.perf_runs, options.save, options.save_against, options.compare
        )
        return measure(request, units)
    except GaugeError as problem:
        check_report.write_line(f"loop gauge --plugin: {problem}", is_error=True)
        return ExitCode.FINDINGS


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
