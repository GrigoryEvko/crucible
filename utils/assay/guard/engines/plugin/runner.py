"""The runner of the engine plugin: the sections of the objects of a build, the configuration of the build, and each rule.

Sections
    The quarantine plugin of utils/tools/quarantine/ writes the findings of
    each unit into the section .crucible.quarantine of its object
    (assay.readers.sections).  The runner reads the section of each object of
    the target all with a compile that loads the plugin (objects_of_all of
    assay.readers.census).  It reads each section one time for each call.  A
    finding is one finding line.  The same line from two objects counts one
    time, for example a finding of a header that two units include.  A line
    of the kind region is no finding: the census keeps the first line and the
    reason of each opt-out region of each file.  The reason has one space
    between each two words (assay.readers.sections, the entities of the
    records).

    A build of a configuration that only parses has no object
    (assay.core.configuration.is_parse_build).  `loop syntax` parses each
    unit of all there.  The runner reads the report file of each unit in its
    report directory (assay.readers.sections, the report of a parse build).
    The stamp file of that directory has the function of the stamp of a
    section.

Targets
    A call can name targets in place of all (`guard check --target`), for a
    build that made only those targets, such as the build of the vessel
    targets in the landing gate (assay.loop.gate, the vessel).  The runner
    then reads the objects that the targets list, also through the libraries
    that they link (objects_of_targets of assay.readers.census).  A named
    target that the build did not make gives SKIPPED, as a build of only some
    targets does for all.

Partial read
    A call can name paths (`guard check --path`).  The census then reads only
    the objects of the targets whose source is under a path, and only those
    that the build made (objects_within of assay.readers.census).  So an agent
    can check the units of vessel/torch in a vessel build that made only some
    of them.  The rules then judge the findings under the paths.  A finding at
    a file or a directory of the tree outside the paths does not count, and a
    finding at a path of no file, such as a problem of an object, stays.  A
    count under the paths can only be lower than the count of a full build,
    so a count above its row is a real rise and an error.  A pass is no full
    check: each rule writes one line that tells the read is partial, with
    the count of the units that it read (PartialRead), and the call gives
    that read with its statuses (PluginRun).  The call gives SKIPPED only when
    the build made no unit under the paths.

Unread headers
    The plugin reads some facts of a header only in the sentinel unit of the
    header, whose compile names the header with the argument sentinel.
    test/layer/CMakeLists.txt keeps the sentinel units of most headers out of
    the target all of a build with no CRUCIBLE_EACH_LAYER_UNIT.  The census
    names each such header (Census.unread_headers), from the compile database
    and the objects of the targets.  A rule that expects a fact of each header
    then does not expect it of an unread header.  A header with no sentinel
    unit in the compile database is no unread header.  Each count of a ledger
    is the largest count over the builds of the gate, and the presets default
    and release-v3 read each header, so an unread header lowers no row.

Problems
    The census gives a problem for each object with a compile that loads the
    plugin and with no section.  It also gives a problem for each section
    with a stamp that is not the stamp of the compile command of its object.
    The stamp holds the plugin and the rule table.  A compiler cache that does
    not hash the stamp then gives the findings of a different plugin or rule
    table.  Each rule of a call gives each problem as an error, because the
    findings of the rule are then not complete.

Write
    `guard write --rule RULE --build-dir DIR` writes the ledger of a rule from
    one build.  The counts of one build are partial, and the write lowers no
    row (the write of assay.core.ledger).  The landing gate gives one write
    a build of each of its configurations, and that write is complete (the
    reduce of assay.core.ledger).  The write reads the counts of each build
    (counts_of_builds()).  A build that the rule does not apply to, a build
    that cannot be read, and a build with a problem make the write write
    nothing.  Each build reads the targets that the request gives it, or
    the target all (WriteRequest.targets_of()).

Builds at the same time
    The read of a build is work of one interpreter: the paths, the sections
    and the findings of its objects.  A reduce of the landing gate reads five
    to eight builds.  When MAKEFLAGS names a jobserver, a write of two builds
    or more reads each build in a child process on a free slot
    (read_builds()).  The counts, the lines and the status are those of a
    read of one build after the other, because the write takes the ends of
    the children in the sequence of the builds.  A write with no jobserver
    reads the builds in its own process.

Checked counts
    The test guard_plugin reads each object of its build for each rule, and it
    writes the counts files into the folder CHECKED_FOLDER of the build
    (assay.guard.counts_file).  The landing gate does the same for a parse
    build and for the vessel targets, which have no such test, and each file
    names its targets.  A write with WriteRequest.has_checked_counts
    takes these files as the counts of the build, and it reads no object
    (checked_counts()).  The file does not tell that the build is the same
    since the check, so the caller must know that.  The landing gate removes
    the folder before each run of the tests of a build, and nothing builds
    the objects again between the tests and the reduce.  A build with no file
    of the rule gets its read.

Unread units
    A reduce reads a unit when a build of the target all lists the unit
    (read_units()), or when the named targets of a build hold each compile of
    it (targeted_units()).  Each other unit that a configured build of the
    presets of the tree lists is an unread unit, such as a fixture of
    test/vessel_neg, which no build of the landing gate runs.  A row of a
    folder that holds an unread unit, and a row of a header beside one, keep
    their value, as in a partial write (UnitReads.is_kept()).  So a reduce
    never lowers the count of a unit that it did not read.  A folder row
    counts only the files directly in its folder, so a unit of a subfolder
    does not keep it.  The row of a unit that the reduce read falls, also
    beside an unread unit, because no different file adds to that row.

Shared folders
    A folder is shared when it holds a unit that only the named targets of a
    build read, such as vessel/torch and test (UnitReads.has_bound()).  No
    build of the reduce then reads each unit of the folder, so the largest
    count can be below the count of a build of the whole vessel.  An example
    is a header with one finding through a unit of the default build, and with
    two different ones through a unit of the vessel.  A build of the whole
    vessel counts at most the sum of the two.  So the row of such a folder
    falls to the sum of the largest count of the builds of the target all and
    of the count of each build of named targets (reduced_counts()).  A row at
    or below the sum keeps its value.  A row with a sum of zero goes, and the
    write names it in a line of NOTE.  The row of a header in such a folder
    keeps its value.  A round with no vessel build reads no unit that only the
    vessel compiles, so each such row then keeps its value.

Rules
    Each finding line has a rule of the engine plugin of utils/registry.txt.
    A record of the library code has a tag and no rule (assay.readers.sections,
    the section), and no rule of the engine reads it.
    A rule is the function findings(context) of its module,
    assay/guard/engines/plugin/ID.py with underscores for the hyphens.  Its
    errors are its violations, and assay.core.ledger judges them against the
    ledger of the rule (assay.guard.engines.meta.runner.judged).  A module
    that judges its ledger itself also gives judge(rule, context),
    run(rule, context, warnings_dir) and write(rule, request).  The module of
    the rule quarantine does that.

Stored counts
    rule_counts() gives the counts of a rule in one build as its write
    counts them: the function counts(rule, context) of a module with a
    write of its own, else the count of its errors (finding_counts()).  A
    run with counts_out writes the counts file of each rule of the policy
    count or admit, from the context of the check, so the build is read
    once (assay.guard.counts_file).  A write reads each file of
    WriteRequest.stored as the counts of one more build, after the counts of
    its builds (counts_of_builds()).  A write with such a file is no partial
    write.  A write with WriteRequest.counts_out also writes the counts file
    of each build that it reads, with the targets of the build, into the
    folder of the configuration of the build:
    COUNTS_OUT/CONFIGURATION/RULE.json.  So the vessel build of the landing
    gate, which reads only the vessel targets, keeps its counts too.  It
    writes the files only after it read each build, and a file that it
    cannot write makes the write write nothing.  The landing gate keeps
    these files for the next reduce (assay.loop.gate, the reduce).

Renames
    WriteRequest.renames maps each new key to an old key, such as a region
    of the rule quarantine whose entity became a tag (renamed_rows() of
    assay.core.ledger).  A row that a build of the write measured keeps its
    measured count, and a new such row takes the reason of the row of its
    old key.  A row that the write keeps because no build read its units
    moves to its new key with its count and its reason.  When it splits into
    more new keys, each one gets the count of its rename or the old count as
    a bound, with a note in its reason.  The plain write and the write of
    assay.guard.engines.plugin.counted apply the renames.  A module with a
    different write of its own refuses a request with renames.

Written rows
    A reduce with WriteRequest.written_since gets the ledger of the base of
    a change.  It refuses each row that the change writes and that no build
    and no counts file of the reduce gives, and the write then writes
    nothing (written_refusal()).  A stale row that the change did not write
    is no refusal: the reduce removes it, as a lower to 0.

Status
    A run exits 0 with no error and 1 with an error.  It exits 77, SKIPPED of
    assay.guard.engines.meta.runner, when the rule does not apply to the
    build:
      * The call gives no build directory
      * The build has no build kind
      * The build made only some targets, or its generator is not Ninja
      * No compile of the target all loads the plugin.
    A build that the runner cannot read gives one error.

`guard selftest tests.guard.engines.plugin.test_runner` does a test of the module.
"""

import concurrent.futures
import contextlib
import os
import tempfile
import threading
from collections import Counter
from collections.abc import Callable, Collection, Iterable, Mapping, Sequence
from dataclasses import dataclass, field, replace
from functools import partial
from pathlib import Path
from typing import Any

from assay.core import configuration as build_config
from assay.core import jobserver, proc
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.core import target as build_target
from assay.core.exit import ExitCode
from assay.guard import counts_file
from assay.guard.engines.meta import runner as meta_runner
from assay.readers import census as build_census
from assay.readers import compdb
from assay.readers import sections as quarantine_sections

PLUGIN_ARGUMENT = "-fplugin-arg-crucible_quarantine-"
# The threads that read the objects of a build, and those that read the records of its fixtures.  More threads wait less
# for a cold disk, and they wait more for the lock of the interpreter.  On 2026-12-27, the census of 2,295 objects took
# 3.6 s in one thread, 1.5 s in four and 1.4 s in eight with a cold page cache, and 1.0 s, 1.2 s and 1.3 s with a warm
# one.
READ_THREADS = 4
STAMP_ARGUMENT = f"{PLUGIN_ARGUMENT}stamp="
# The argument that names the header of a sentinel unit, relative to the root (the unread headers).
SENTINEL_ARGUMENT = f"{PLUGIN_ARGUMENT}sentinel="
# The rule of the region lines of a section (the head comment of utils/tools/quarantine/plugin.h).
REGION_RULE = "quarantine"
# The targets whose objects a census reads when the call names none (targets).
ALL_TARGETS = (build_census.ALL_TARGET,)
# The start of a line of a write that the landing gate prints.
NOTE = "guard write: note: "
SKIPPED = meta_runner.SKIPPED
# The policies of a rule whose counts a check writes into a counts file (the stored counts).
COUNTED_POLICIES = (rule_registry.Policy.COUNT, rule_registry.Policy.ADMIT)
# The name of the spec of a module that writes its ledger through assay.guard.engines.plugin.counted, whose write
# carries the reasons of renamed rows (the renames).
COUNTED_SPEC = "SPEC"
NotApplicable = meta_runner.NotApplicable


class BuildError(Exception):
    """The runner cannot read the build: its compile database, the inputs of all, its CMake cache or its target."""


@dataclass(frozen=True, slots=True)
class Problem:
    """One problem of the census: an object with no section, a section of a different stamp, or a section that does
    not read."""

    path: str
    message: str


@dataclass(frozen=True, slots=True)
class ObjectSection:
    """The section of one object as the runner read it.

    `shown` is the object as a message shows it, `stamp` is the stamp of its compile command, `section` is the
    section or None, and `problem` is the text of a read that did not succeed.
    """

    shown: str
    stamp: str
    section: quarantine_sections.Section | None
    problem: str = ""


@dataclass(frozen=True, slots=True)
class PartialRead:
    """A census of the units under some paths of a build that made only some of them (the partial read).

    `read` counts the units under the paths that the build made, and `total` counts each unit under the paths that the
    targets list.
    """

    paths: tuple[str, ...]
    read: int
    total: int

    @property
    def text(self) -> str:
        """The words that tell the read: partial, with the count of the units that it read."""
        return f"partial: the read holds {self.read} of the {self.total} units under {' '.join(self.paths)}"


@dataclass(frozen=True, slots=True)
class Census:
    """The finding lines of the objects of all, the opt-out regions, and the problems of the objects.

    `findings` holds each finding line one time, with no line of the kind region.  `regions` holds the first line
    and the reason of each region of each file, sorted.  `partial` tells the read of a census of some paths, and it is
    None for a census of each unit of the targets (the partial read).  `unread_headers` holds each header, relative to
    the root, whose sentinel unit the build keeps out of the targets (the unread headers).
    """

    objects: int
    findings: frozenset[quarantine_sections.Finding] = frozenset()
    regions: Mapping[str, tuple[tuple[int, str], ...]] = field(default_factory=dict)
    problems: tuple[Problem, ...] = ()
    partial: PartialRead | None = None
    unread_headers: frozenset[str] = frozenset()

    def of_rule(self, rule_id: str) -> list[quarantine_sections.Finding]:
        """Return the finding lines of one rule, sorted."""
        return sorted(item for item in self.findings if item.rule == rule_id)

    def errors(self, rule_id: str) -> list[check_report.Finding]:
        """Return each problem of the census as an error of one rule (the problems)."""
        return [check_report.Finding("error", problem.path, 0, rule_id, problem.message) for problem in self.problems]

    def line_errors(
        self, rule_id: str, message: Callable[[quarantine_sections.Finding], str]
    ) -> list[check_report.Finding]:
        """Return each problem of the census, and one error for each finding line of one rule.

        Args:
            rule_id: The rule of the finding lines
            message: The function that gives the message of the error of one finding line
        """
        return [
            *self.errors(rule_id),
            *(
                check_report.Finding("error", item.file, item.line, rule_id, message(item), item.kind, item.entity)
                for item in self.of_rule(rule_id)
            ),
        ]


@dataclass(frozen=True, slots=True)
class WriteRequest:
    """What one write of the ledger of a plugin rule does (the write).

    `mode` is the mode of assay.core.ledger.  `more_builds` holds the other builds of a reduce, after `build_dir`
    (the reduce of assay.core.ledger).  A write with no other build reads one build, and it lowers no row.  `paths`
    holds the paths of the rows that the write writes, or none for each row (the paths of assay.core.ledger).
    `build_targets` gives the targets of each build that made only some targets, such as the vessel build of the
    landing gate, and each other build reads the target all (targets).  `known_builds` holds the configured builds
    of the presets of the tree, whose units a reduce must read to lower a row (the unread units).  `stored` holds the
    counts files of more builds of a reduce, whose counts the write reads with no build (the stored counts).
    `counts_out` is the folder that gets the counts file of each build that the write reads, with its targets, or
    None.  `written_since` is the ledger of the base of a change, or None (the written rows).  With
    `has_checked_counts`, the write reads the counts that the check of a build wrote into the build (the checked
    counts).
    """

    root: Path
    build_dir: Path | None
    mode: rule_ledger.WriteMode = rule_ledger.WriteMode.LOWER
    reason: str | None = None
    more_builds: tuple[Path, ...] = ()
    paths: tuple[str, ...] = ()
    build_targets: tuple[tuple[Path, tuple[str, ...]], ...] = ()
    known_builds: tuple[Path, ...] = ()
    stored: tuple[Path, ...] = ()
    counts_out: Path | None = None
    written_since: Path | None = None
    renames: tuple[rule_ledger.Rename, ...] = ()
    has_checked_counts: bool = False

    def targets_of(self, build: Path) -> tuple[str, ...]:
        """Return the targets whose objects the write reads in a build: its targets, or all."""
        for named, targets in self.build_targets:
            if named == build:
                return targets
        return ALL_TARGETS

    @property
    def builds(self) -> tuple[Path, ...]:
        """The builds of the write: `build_dir` and `more_builds`, or none when the request has no build."""
        return (self.build_dir, *self.more_builds) if self.build_dir is not None else ()

    @property
    def is_partial(self) -> bool:
        """True when the write reads the counts of one build only, and its counts are partial (the write of
        assay.core.ledger)."""
        return not self.more_builds and not self.stored


# ── The sections ───────────────────────────────────────────────────


def argument_of(command: str, argument: str) -> str | None:
    """Return the value of a plugin argument of a compile command, or None when the command does not hold it.

    `argument` ends with the sign `=`, such as STAMP_ARGUMENT.
    """
    start = command.find(argument)
    if start < 0:
        return None
    rest = command[start + len(argument) :]
    return rest.split(None, 1)[0] if rest and not rest[0].isspace() else ""


def stamp_of(command: str) -> str | None:
    """Return the value of the plugin argument stamp= of a compile command, or None when the command has none."""
    return argument_of(command, STAMP_ARGUMENT)


def headers_unread(rows: Sequence[compdb.CompileEntry], objects: Collection[str]) -> frozenset[str]:
    """Return each header whose sentinel units are all outside the objects that a census reads (the unread headers).

    Args:
        rows: The compiles of the compile database of the build
        objects: The absolute path of each object that the census reads

    Complexity: linear in the rows.
    """
    read: set[str] = set()
    named: set[str] = set()
    for row in rows:
        header = argument_of(row.command, SENTINEL_ARGUMENT)
        if header:
            named.add(header)
            if (row.output or row.directory) in objects:
                read.add(header)
    return frozenset(named - read)


def plugin_objects(
    build_dir: Path, root: Path, has_objects: bool = True, targets: Sequence[str] = ALL_TARGETS
) -> list[tuple[Path, str, str]]:
    """Return each object of the targets with a compile that loads the plugin, with the stamp and the compile command.

    has_objects is False for a build of a configuration that only parses, which has no object.  The targets are all,
    or the targets that a build made (targets).  Complexity: linear in the rows of the compile database and the
    inputs of the targets.

    Raises:
        NotApplicable: If the build did not make a target, or its generator is not Ninja
        BuildError: If the compile database or the inputs of a target cannot be read
    """
    try:
        objects = {str(path) for path, _ in build_census.objects_of_targets(build_dir, root, targets, has_objects)}
    except build_census.NotApplicable as reason:
        raise NotApplicable(str(reason)) from None
    except build_census.CensusError as problem:
        raise BuildError(str(problem)) from None
    return stamped_objects(build_dir, objects)


def plugin_objects_within(
    build_dir: Path, root: Path, paths: Sequence[str], has_objects: bool = True, targets: Sequence[str] = ALL_TARGETS
) -> tuple[list[tuple[Path, str, str]], PartialRead]:
    """Return each object under the paths that the build made with a compile that loads the plugin, and the read.

    the partial read gives the rule.  Complexity: linear in the rows of the compile database and the inputs of the
    targets.

    Raises:
        NotApplicable: If the build made no unit under the paths, or its generator is not Ninja
        BuildError: If the compile database or the inputs of a target cannot be read
    """
    try:
        listing = build_census.objects_within(build_dir, root, targets, paths, has_objects)
    except build_census.NotApplicable as reason:
        raise NotApplicable(str(reason)) from None
    except build_census.CensusError as problem:
        raise BuildError(str(problem)) from None
    if not listing.objects:
        raise NotApplicable(
            f"the build made none of the {listing.total} units under {' '.join(paths)} of the target "
            f"{' and '.join(targets)}"
        )
    read = PartialRead(tuple(paths), len(listing.objects), listing.total)
    return stamped_objects(build_dir, {str(path) for path, _ in listing.objects}), read


def compile_rows(build_dir: Path) -> tuple[compdb.CompileEntry, ...]:
    """Return each compile of the compile database of a build.

    Raises:
        BuildError: If the compile database cannot be read
    """
    try:
        return compdb.entries(build_dir)
    except compdb.CompdbError as problem:
        raise BuildError(f"the compile database cannot be read: {problem}") from None


def stamped_objects(build_dir: Path, objects: Collection[str]) -> list[tuple[Path, str, str]]:
    """Return each of the objects with a compile that loads the plugin, with the stamp and the compile command, sorted.

    Complexity: linear in the rows of the compile database.

    Raises:
        BuildError: If the compile database cannot be read
    """
    found: list[tuple[Path, str, str]] = []
    for row in compile_rows(build_dir):
        output = row.output or row.directory
        stamp = stamp_of(row.command)
        if output in objects and stamp is not None:
            found.append((Path(output), stamp, row.command))
    return sorted(found)


def read_object(path: Path, stamp: str, build_dir: Path) -> ObjectSection:
    """Read the section of one object.  A read that does not succeed gives its problem."""
    shown = build_census.shown(path, build_dir)
    try:
        section = quarantine_sections.read(path)
    except (OSError, quarantine_sections.SectionError) as problem:
        return ObjectSection(shown, stamp, None, str(problem))
    return ObjectSection(shown, stamp, section)


def read_parsed(path: Path, stamp: str, build_dir: Path) -> ObjectSection:
    """Read the report of one unit of a parse build (the sections).  A missing report or a different stamp is a problem."""
    shown = build_census.shown(path, build_dir)
    rerun = f"Run `python3 utils/bin/loop syntax {build_dir}` again"
    try:
        section = quarantine_sections.read_report(quarantine_sections.report_directory(build_dir, path))
    except (OSError, quarantine_sections.SectionError) as problem:
        return ObjectSection(shown, stamp, None, f"{problem}.  {rerun}")
    if section is None:
        return ObjectSection(shown, stamp, None, f"the parse build has no report of the unit of this object.  {rerun}")
    if section.stamp != stamp:
        return ObjectSection(
            shown,
            stamp,
            None,
            f"the report holds the stamp {section.stamp!r}, and the compile command has the stamp {stamp!r}.  The "
            f"plugin, the rule table or the configure step changed after the parse.  {rerun}",
        )
    return ObjectSection(shown, stamp, section)


def census_of(items: Sequence[ObjectSection]) -> Census:
    """Return the census of the sections of the objects: each finding line one time, the regions and the problems.

    A test or a witness can give planted sections here.  Complexity: linear in the finding lines of the sections.
    """
    findings: set[quarantine_sections.Finding] = set()
    problems: list[Problem] = []
    # The file, the first line and the reason of each region of each unit.
    regions: set[tuple[str, int, str]] = set()
    for item in items:
        if item.problem:
            problems.append(Problem(item.shown, item.problem))
        elif item.section is None:
            problems.append(
                Problem(
                    item.shown,
                    "the compile of the object loads the quarantine plugin, and the "
                    "object holds no section .crucible.quarantine.  Compile it again",
                )
            )
        elif item.section.stamp != item.stamp:
            problems.append(
                Problem(
                    item.shown,
                    f"the section holds the stamp {item.section.stamp!r}, and the "
                    f"compile command has the stamp {item.stamp!r}.  The compiler cache "
                    f"gave the findings of a different plugin or rule table: its key "
                    f"must hold the stamp argument",
                )
            )
        else:
            for found in item.section.findings:
                if found.kind == quarantine_sections.REGION:
                    reason = quarantine_sections.quarantine_entity(found.kind, found.entity).text
                    regions.add((found.file, found.line, reason))
                else:
                    findings.add(found)
    grouped: dict[str, list[tuple[int, str]]] = {}
    for file, line, reason in sorted(regions):
        grouped.setdefault(file, []).append((line, reason))
    return Census(
        len(items),
        frozenset(findings),
        {file: tuple(starts) for file, starts in grouped.items()},
        tuple(problems),
    )


def read_census(build_dir: Path, root: Path, targets: Sequence[str] = ALL_TARGETS, paths: Sequence[str] = ()) -> Census:
    """Read the section of each object of the targets with a compile that loads the plugin (the sections).

    With paths, the census reads only the objects under the paths that the build made, and it keeps only the finding
    lines and the regions of the files under the paths (the partial read).  READ_THREADS threads read the objects,
    because the page cache often holds none of them after a round of the gate, and most of the read is then a wait for
    the disk.  Complexity: linear in the sections and the finding lines of the objects.

    Raises:
        NotApplicable: If the build has no build kind or did not make a target.  Also if its generator is not
            Ninja, or no compile of the targets loads the plugin.  With paths, if the build made no unit under them
        BuildError: If the compile database or the inputs of a target cannot be read
    """
    if build_target.kind_of(build_dir) is None:
        raise NotApplicable(
            f"{build_census.shown(build_dir, root)} has no build-kind.txt, which cmake/BuildLauncher.cmake writes"
        )
    is_parse = build_config.is_parse_build(build_dir)
    partial: PartialRead | None = None
    if paths:
        objects, partial = plugin_objects_within(build_dir, root, paths, has_objects=not is_parse, targets=targets)
    else:
        objects = plugin_objects(build_dir, root, has_objects=not is_parse, targets=targets)
    if not objects:
        raise NotApplicable(f"no compile of the target {' and '.join(targets)} loads the quarantine plugin")
    reader = read_parsed if is_parse else read_object
    with concurrent.futures.ThreadPoolExecutor(READ_THREADS) as threads:
        items = list(threads.map(lambda item: reader(item[0], item[1], build_dir), objects))
    unread = headers_unread(compile_rows(build_dir), {str(path) for path, _, _ in objects})
    census = replace(census_of(items), unread_headers=unread)
    if partial is None:
        return census
    return replace(
        census,
        findings=frozenset(item for item in census.findings if build_census.is_within(item.file, paths)),
        regions={file: starts for file, starts in census.regions.items() if build_census.is_within(file, paths)},
        partial=partial,
    )


# ── The context ────────────────────────────────────────────────────


class PluginContext:
    """The build that the rules of the engine plugin read: the root of the tree, the build directory and its census.

    The context reads the census one time, on the first use.  A test or a witness can give a planted census, and then
    no build directory.  With paths, the census reads only the units under them, and the findings of a rule hold only
    the findings under them (the partial read).  The context also keeps the findings of each rule (once()), so a check
    that writes the counts files calculates them one time.
    """

    __slots__ = ("_census", "_kept", "build_dir", "paths", "root", "targets")

    def __init__(
        self,
        root: Path,
        build_dir: Path | None = None,
        census: Census | None = None,
        targets: Sequence[str] = ALL_TARGETS,
        paths: Sequence[str] = (),
    ) -> None:
        """Keep the root, the build directory, a planted census, the targets whose objects the census reads, and the
        paths of a partial read."""
        self.root = root
        self.build_dir = build_dir
        self._census = census
        self._kept: dict[str, Any] = {}
        self.targets = tuple(targets)
        self.paths = tuple(paths)

    def once[Value](self, key: str, make: Callable[[], Value]) -> Value:
        """Return the value that `make` gives at the first use of a key, and the same value at each later use.

        The value comes from the build of the context, as its census does.  An exception of `make` keeps nothing.
        """
        if key not in self._kept:
            self._kept[key] = make()
        value: Value = self._kept[key]
        return value

    @property
    def partial(self) -> PartialRead | None:
        """The read of a census of some paths that the context read, or None (the partial read)."""
        return self._census.partial if self._census is not None else None

    def build_shown(self) -> str:
        """Return the build directory as a message shows it, relative to the root when the root holds it."""
        return build_census.shown(self.build_dir, self.root) if self.build_dir is not None else "-"

    def census(self) -> Census:
        """Return the census of the build (the sections).

        Raises:
            NotApplicable: If the call gives no build directory, or the rules do not apply to the build
            BuildError: If the build cannot be read
        """
        if self._census is None:
            if self.build_dir is None:
                raise NotApplicable(
                    "the engine plugin reads the objects of a build, and the call gives no --build-dir DIR"
                )
            self._census = read_census(self.build_dir, self.root, self.targets, self.paths)
        return self._census

    def read_units(self) -> int:
        """Return the number of the units of the census that the context read, or 0 before its first read."""
        return self._census.objects if self._census is not None else 0

    def findings_of(self, rule: rule_registry.Rule) -> list[check_report.Finding]:
        """Return the findings of the function findings(context) of the module of a rule.

        A context with paths drops each finding at a file or a directory of the tree outside them.  A finding at a
        path of no file of the tree, such as a problem of an object of the census, stays (the partial read).

        Raises:
            NotApplicable: If the rule does not apply to the build
            BuildError: If the build cannot be read
        """
        found = list(self.once(f"findings of {rule.id}", lambda: tuple(meta_runner.rule_module(rule).findings(self))))
        if not self.paths:
            return found
        return [
            item
            for item in found
            if build_census.is_within(item.path, self.paths) or not (self.root / item.path).exists()
        ]


# ── The runs ───────────────────────────────────────────────────────


def census_or_status(rule: rule_registry.Rule, context: PluginContext, warnings_dir: Path | None) -> Census | int:
    """Return the census of the context, or the status of a rule that cannot read it, after its output.

    A rule that does not apply writes one line and gives SKIPPED.  A build that cannot be read gives one error.
    """
    try:
        return context.census()
    except NotApplicable as reason:
        check_report.write_line(f"{rule.id}: {reason}.  The rule does not apply")
        return SKIPPED
    except BuildError as problem:
        return check_report.emit(
            [check_report.Finding("error", context.build_shown(), 0, rule.id, str(problem))], rule.id, warnings_dir
        )


def run_rule(rule: rule_registry.Rule, context: PluginContext, warnings_dir: Path | None) -> int:
    """Run one rule on the build of the context, judge its findings against its ledger and write them (the rules).

    Returns:
        0 with no error, 1 with an error, SKIPPED when the rule does not apply
    """
    own_run = getattr(meta_runner.rule_module(rule), "run", None)
    if own_run is not None:
        return int(own_run(rule, context, warnings_dir))
    census = census_or_status(rule, context, warnings_dir)
    if isinstance(census, int):
        return census
    return meta_runner.run(rule, context, warnings_dir)


@dataclass(frozen=True, slots=True)
class PluginRun:
    """The statuses of the rules of one run, in the sequence of the rules, and the read of a census of some paths, or
    None (the partial read)."""

    statuses: list[int]
    partial: PartialRead | None = None


def run(
    rules: Sequence[rule_registry.Rule],
    root: Path,
    build_dir: Path | None,
    warnings_dir: Path | None,
    targets: Sequence[str] = ALL_TARGETS,
    paths: Sequence[str] = (),
    counts_out: Path | None = None,
) -> PluginRun:
    """Run the rules on one context of the targets, and give the status of each.  The call then reads each section
    one time.

    With paths, the context reads only the units under them, and each rule that read the census writes one line that
    tells the read is partial (the partial read).  With `counts_out`, each rule of the policy count or admit that
    applies writes its counts file into that folder from the same context (the stored counts).  A partial read writes
    no counts file.

    A module with a function prepare() gets the context before the first rule, and starts its slow reads there.  Its
    function finish() gets the context after the last rule, and also on an exception.
    """
    context = PluginContext(root, build_dir, targets=targets, paths=paths)
    modules = [meta_runner.rule_module(rule) for rule in rules]
    with contextlib.ExitStack() as stack:
        stack.enter_context(compdb.kept_read())
        for module in modules:
            if hasattr(module, "prepare"):
                stack.callback(module.finish, context)
                module.prepare(context)
        statuses = run_rules(rules, context, warnings_dir, counts_out)
    return PluginRun(statuses, context.partial)


def run_rules(
    rules: Sequence[rule_registry.Rule], context: PluginContext, warnings_dir: Path | None, counts_out: Path | None
) -> list[int]:
    """Run each rule on the context, and return the statuses in sequence, as run() tells."""
    statuses: list[int] = []
    for rule in rules:
        status = run_rule(rule, context, warnings_dir)
        statuses.append(status)
        if context.partial is not None:
            check_report.write_line(f"{rule.id}: {context.partial.text}")
        elif counts_out is not None and status != SKIPPED and rule.policy in COUNTED_POLICIES:
            stored_counts(rule, context, counts_out)
    return statuses


def stored_counts(rule: rule_registry.Rule, context: PluginContext, folder: Path) -> None:
    """Write the counts file of a rule in the build of the context into a folder, or one line why it cannot.

    The file names the configuration of the build (assay.guard.counts_file).
    """
    path = counts_file.path_of(folder, rule.id)
    try:
        counts = rule_counts(rule, context)
        configuration = build_config.read_configuration(context.build_dir).name if context.build_dir else ""
        # A module whose counts hold more than the objects of the context gives the number of its units.
        units = getattr(meta_runner.rule_module(rule), "units", PluginContext.read_units)(context)
        stored = counts_file.StoredCounts(rule.id, configuration, counts, units, tuple(context.targets))
        counts_file.written(path, stored)
    except (NotApplicable, BuildError, build_config.ConfigurationError, OSError) as problem:
        path.unlink(missing_ok=True)
        check_report.write_line(f"{rule.id}: no counts file: {problem}")


def judged(rule: rule_registry.Rule, context: PluginContext) -> list[check_report.Finding]:
    """Return the findings of one rule judged against its ledger in the tree of the context.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    return meta_runner.module_judged(rule, context)


# The counts of a rule in the build of a context.
type CountsOf = Callable[[PluginContext], Mapping[rule_ledger.Key, int]]
# The context of a root and a build.
type ContextOf = Callable[[Path, Path | None], PluginContext]


def counts_of_build(
    rule_id: str, request: WriteRequest, build: Path, counts: CountsOf, context_of: ContextOf
) -> counts_file.StoredCounts | int:
    """Return the counts of one build of a write with the number of its units, or the status of a build that the write
    cannot use, after its line (the write)."""
    try:
        context = context_of(request.root, build)
        context.targets = request.targets_of(build)
        found = counts(context)
        return counts_file.StoredCounts(rule_id, "", found, context.read_units(), request.targets_of(build))
    except NotApplicable as reason:
        check_report.write_line(
            f"guard write: the rule {rule_id} does not apply to {build}: {reason}.  The write writes nothing",
            is_error=True,
        )
        return SKIPPED
    except (BuildError, rows_grammar.RowsError, OSError) as problem:
        check_report.write_line(
            f"guard write: the ledger of {rule_id} is not written: {build}: {problem}", is_error=True
        )
        return 1


def forked_counts(
    rule_id: str,
    builds: Sequence[Path],
    read: Callable[[Path], counts_file.StoredCounts | int],
    slots: jobserver.Client,
) -> list[counts_file.StoredCounts] | int:
    """Read each build in a child process on a free slot, and return the counts, or the status of the first build that
    the write cannot use (the builds at the same time).

    A child gives its counts in a counts file of a temporary folder.  The output of each child comes in the sequence of
    the builds.  Complexity: one child for each build, and each child holds one census, about 250 MB for a build of
    the base and 600 MB with its fixtures.
    """
    with tempfile.TemporaryDirectory(prefix="guard-counts-") as folder:

        def read_into(build: Path, path: Path) -> int:
            """Read one build in a child, and write its counts file."""
            found = read(build)
            if isinstance(found, int):
                return found
            counts_file.written(path, found)
            return ExitCode.OK

        paths = [Path(folder) / f"{index}.json" for index in range(len(builds))]
        actions = [partial(read_into, build, path) for build, path in zip(builds, paths, strict=True)]
        found: list[counts_file.StoredCounts] = []
        for build, path, end in zip(builds, paths, proc.forked(actions, slots), strict=True):
            text = proc.decoded(end.output).removesuffix("\n")
            if text:
                check_report.write_line(text, is_error=True)
            if end.status in (ExitCode.FINDINGS, SKIPPED):
                return end.status
            if end.status != ExitCode.OK:
                check_report.write_line(
                    f"guard write: the ledger of {rule_id} is not written: the read of {build} ended with the status "
                    f"{end.status}",
                    is_error=True,
                )
                return ExitCode.FINDINGS
            found.append(counts_file.read(path, rule_id))
        return found


def checked_counts(rule_id: str, request: WriteRequest, build: Path) -> counts_file.StoredCounts | None:
    """Return the counts that the check of a build wrote into the build, or None when the write must read the build (the
    checked counts).

    A build with no such file gets its read.  So does one with a file of other targets or of another configuration, or
    with a file that does not read.
    """
    if not request.has_checked_counts:
        return None
    path = counts_file.path_of(build / counts_file.CHECKED_FOLDER, rule_id)
    if not path.is_file():
        return None
    try:
        found = counts_file.read(path, rule_id)
        name = build_config.read_configuration(build).name
    except (counts_file.CountsError, build_config.ConfigurationError) as problem:
        check_report.write_line(f"guard write: the write reads {build}, because {problem}", is_error=True)
        return None
    is_same = found.configuration == name and found.targets == request.targets_of(build)
    return found if is_same else None


def read_builds(
    rule_id: str, request: WriteRequest, counts: CountsOf, context_of: ContextOf
) -> list[counts_file.StoredCounts] | int:
    """Return the counts of each build of a write, or the status of the first build that the write cannot use.

    A build with checked counts gets no read.  With a jobserver in MAKEFLAGS, two other builds or more and one thread,
    each of them gets a child of its own (the builds at the same time).  Else this process reads one after the other.
    """
    checked = [checked_counts(rule_id, request, build) for build in request.builds]
    unread = [build for build, item in zip(request.builds, checked, strict=True) if item is None]
    read = unchecked_counts(rule_id, request, unread, counts, context_of)
    if isinstance(read, int):
        return read
    rest = iter(read)
    return [next(rest) if item is None else item for item in checked]


def unchecked_counts(
    rule_id: str, request: WriteRequest, builds: Sequence[Path], counts: CountsOf, context_of: ContextOf
) -> list[counts_file.StoredCounts] | int:
    """Read some builds of a write, and return their counts, or the status of the first build that the write cannot
    use (the builds at the same time)."""
    read = partial(counts_of_build, rule_id, request, counts=counts, context_of=context_of)
    try:
        with jobserver.client_of(os.environ) as client:
            if client is not None and len(builds) > 1 and threading.active_count() == 1:
                return forked_counts(rule_id, builds, read, client)
    except jobserver.JobserverError as problem:
        check_report.write_line(f"guard write: one process reads each build: {problem}", is_error=True)
    found: list[counts_file.StoredCounts] = []
    for build in builds:
        item = read(build)
        if isinstance(item, int):
            return item
        found.append(item)
    return found


@dataclass(frozen=True, slots=True)
class BuildCounts:
    """The counts that a write reads: `stored` of its counts files, and `read` of its builds.

    The builds hold the tree of the write.  A counts file can hold the counts of an earlier commit, because the landing
    gate gives the kept counts of each configuration that its round did not build.
    """

    stored: list[counts_file.StoredCounts]
    read: list[counts_file.StoredCounts]

    @property
    def counts(self) -> list[Mapping[rule_ledger.Key, int]]:
        """The counts of each counts file, and then of each build."""
        return [item.counts for item in (*self.stored, *self.read)]

    @property
    def units(self) -> int:
        """The number of the units of the builds."""
        return sum(item.units for item in self.read)


def counts_of_builds(
    rule_id: str, request: WriteRequest, counts: CountsOf, context_of: ContextOf = PluginContext
) -> BuildCounts | int:
    """Return the counts of each build of a write, or the status of a build that the write cannot use (the write).

    `counts` gives the counts of one build, and it raises BuildError for a build with a problem.  It can run in a child
    process, so it returns each result and changes nothing else.  The function writes one line for a build that the
    rule does not apply to and for a build that cannot be read, and the write then writes nothing.  Complexity: one
    call of `counts` for each build.

    Returns:
        The counts of each build, in the sequence of the builds.  SKIPPED when the rule does not apply to a build,
        and 1 when a build cannot be read or has a problem
    """
    if not request.builds and not request.stored:
        check_report.write_line(
            f"guard write: the rule {rule_id} does not apply: the call gives no --build-dir DIR", is_error=True
        )
        return SKIPPED
    stored: list[counts_file.StoredCounts] = []
    for stored_path in request.stored:
        try:
            stored.append(counts_file.read(stored_path, rule_id))
        except counts_file.CountsError as problem:
            check_report.write_line(f"guard write: the ledger of {rule_id} is not written: {problem}", is_error=True)
            return 1
    read = read_builds(rule_id, request, counts, context_of)
    if isinstance(read, int):
        return read
    found = BuildCounts(stored, read)
    if request.written_since is not None:
        try:
            refusal = written_refusal(rule_id, request, found)
        except (rule_ledger.LedgerError, rows_grammar.RowsError, BuildError, OSError, ValueError) as problem:
            refusal = f"the rows that the change writes cannot be read: {problem}"
        if refusal:
            check_report.write_line(f"guard write: the ledger of {rule_id} is not written: {refusal}", is_error=True)
            return 1
    if request.counts_out is not None:
        try:
            for build, item in zip(request.builds, read, strict=True):
                configuration = build_config.read_configuration(build).name
                path = counts_file.path_of(request.counts_out / configuration, rule_id)
                counts_file.written(path, replace(item, configuration=configuration))
        except (build_config.ConfigurationError, OSError) as problem:
            check_report.write_line(
                f"guard write: the ledger of {rule_id} is not written: a counts file of --counts-out cannot be "
                f"written: {problem}",
                is_error=True,
            )
            return 1
    return found


def unbuilt_on_request(per_build: BuildCounts) -> tuple[str, ...]:
    """Return the configuration of each counts file that the landing gate builds only on request, such as release.

    The gate builds each other configuration that a change can change, so the kept counts of such a one are those of the
    tree of the write.  Only the kept counts of a configuration on request can be older than the change.
    """
    from assay.loop import gate

    names = {gate.BY_NAME[name].configuration_name for name in gate.ON_REQUEST}
    return tuple(sorted(item.configuration for item in per_build.stored if item.configuration in names))


def on_request_advice(per_build: BuildCounts) -> str:
    """Return the end of a refusal that names each unbuilt configuration on request and its option, or an empty text."""
    unbuilt = unbuilt_on_request(per_build)
    return (
        f".  This round did not build {', '.join(unbuilt)}.  When only that build gives the finding, land with --v4"
        if unbuilt
        else ""
    )


def written_refusal(rule_id: str, request: WriteRequest, per_build: BuildCounts) -> str:
    """Return why a reduce refuses the rows that a change writes, or "" (the written rows).

    A row that the change writes is a row of the ledger of the tree that the ledger of WriteRequest.written_since does
    not hold with the same value and reason: a new row, or a row whose value or reason changed.  The reduce refuses
    such a row when no build and no counts file of the write gives a count of its key, and the write keeps no row of
    its path (kept_test()).  An example is an admit of an entity that is not there, or a key with a typo.  A missing
    file of the base is an empty ledger, so each row of a new ledger is a written row.  Complexity: O(r + k) for r rows
    and k counts.

    The rule comes from the registry of the tree of this module, which is the tree of the write in the gate.

    Raises:
        rule_ledger.LedgerError: If the registry has no such rule
        rows_grammar.RowsError: If a ledger or the registry does not obey its schema
        BuildError: If the compile database of a build cannot be read
        OSError: If a file cannot be read
    """
    if request.written_since is None:
        return ""
    rule = rule_ledger.rule_of(rule_id)
    current = rule_ledger.read(rule, request.root)
    base = rule_ledger.read(rule, request.root, file=request.written_since)

    def is_written(key: rule_ledger.Key, entry: rule_ledger.Entry) -> bool:
        """Tell if the change writes the row of a key: a new row, or a new value or reason."""
        old = base.base.get(key)
        return old is None or (old.value, old.reason) != (entry.value, entry.reason)

    counts = rule_ledger.largest_counts(per_build.counts)
    is_kept = kept_test(request)
    stale = sorted(
        key
        for key, entry in current.base.items()
        if is_written(key, entry) and counts.get(key, 0) <= 0 and not (is_kept is not None and is_kept(key.path))
    )
    if not stale:
        return ""
    first = stale[0]
    return (
        f"the change writes {len(stale)} rows that no build gives, such as {first.path} "
        f"({rule_ledger.described(first)}).  Remove each such row, or correct its key{on_request_advice(per_build)}"
    )


# The units of a build are the source of each compile and each fixture of its compile database, as a message shows it.
type UnitsOfBuilds = Mapping[Path, frozenset[str]]


def listed_units(builds: Iterable[Path], root: Path) -> UnitsOfBuilds:
    """Return the units of each build (the unread units).

    The builds of a tree list almost the same sources, so the function shows each different source one time.
    Complexity: linear in the rows of the compile databases and of the fixture lists.

    Raises:
        BuildError: If the compile database of a build cannot be read
    """
    shown: dict[str, str] = {}
    listed: dict[Path, frozenset[str]] = {}
    for build in builds:
        try:
            files = compdb.sources(build)
        except compdb.CompdbError as problem:
            raise BuildError(f"the compile database of {build} cannot be read: {problem}") from None
        for file in sorted(files.difference(shown)):
            shown[file] = build_census.shown(os.path.normpath(file), root)
        listed[build] = frozenset(map(shown.__getitem__, files))
    return listed


def full_builds(request: WriteRequest) -> list[Path]:
    """Return each build of a write that the write reads in full: a build of the target all (the unread units)."""
    return [build for build in request.builds if request.targets_of(build) == ALL_TARGETS]


def read_units(request: WriteRequest, listed: UnitsOfBuilds) -> frozenset[str]:
    """Return each unit that a build of the target all of a write lists, so the write reads all its findings.

    `listed` gives the units of each build of the write.  Complexity: linear in these units.
    """
    return frozenset().union(*(listed[build] for build in full_builds(request)))


def targeted_units(request: WriteRequest) -> frozenset[str]:
    """Return each unit whose each compile in a build of named targets of a write is an object of those targets.

    The write reads each object of the named targets, so it reads each finding of such a unit in that build.  A unit
    that a different target of the build compiles too, such as with different flags, is not such a unit.  Complexity:
    linear in the rows of the compile database and the inputs of the targets of each such build.

    Raises:
        BuildError: If the compile database or the inputs of the targets of a build cannot be read
    """
    found: set[str] = set()
    for build in request.builds:
        targets = request.targets_of(build)
        if targets == ALL_TARGETS:
            continue
        try:
            objects = build_census.listed_objects(build, request.root, targets)
            compiles = compdb.entries(build)
        except (build_census.NotApplicable, build_census.CensusError, compdb.CompdbError) as problem:
            raise BuildError(f"the objects of the targets of {build} cannot be read: {problem}") from None
        outside = {
            build_census.shown(os.path.normpath(entry.file), request.root)
            for entry in compiles
            if str(entry.output) not in objects
        }
        found |= set(objects.values()) - outside
    return frozenset(found)


def outside_units(request: WriteRequest, listed: UnitsOfBuilds) -> frozenset[str]:
    """Return each unit that a build lists and that no build of the target all of a write lists (the unread units).

    The named targets of a build of the write can read such a unit, and each other one is unread.  The known builds are
    the configured builds of the presets of the tree (WriteRequest.known_builds), so a source that no build compiles,
    such as a program of BPF, is no such unit.  `listed` gives the units of each of these builds.  Complexity: linear
    in the units of each build.
    """
    full = full_builds(request)
    unknown = [listed[build] for build in named_builds(request) if build not in full]
    return frozenset().union(*unknown) - read_units(request, listed)


def named_builds(request: WriteRequest) -> tuple[Path, ...]:
    """Return each known build and each build of a write, one time (the unread units)."""
    return tuple(dict.fromkeys((*request.known_builds, *request.builds)))


def folder_of(path: str) -> str:
    """Return the folder of the path of a row, with no '/' at its end: the parent of a file, or the folder itself."""
    return path.rsplit("/", 1)[0]


@dataclass(frozen=True, slots=True)
class UnitReads:
    """What the builds of a reduce read.

    `read` holds each unit that they read, `unread_folders` each folder with an unread unit (the unread units), and
    `shared_folders` each folder with a unit that only the named targets of a build read (the shared folders).
    """

    read: frozenset[str]
    unread_folders: frozenset[str]
    shared_folders: frozenset[str]

    def is_kept(self, path: str) -> bool:
        """Tell if the write keeps the row of a path: a folder with an unread unit, or a header in such a folder or in a
        shared one."""
        folder = folder_of(path)
        if path.endswith("/"):
            return folder in self.unread_folders
        return path not in self.read and (folder in self.unread_folders or folder in self.shared_folders)

    def has_bound(self, path: str) -> bool:
        """Tell if the row of a path falls to the bound of a shared folder."""
        return path.endswith("/") and not self.is_kept(path) and folder_of(path) in self.shared_folders


def unit_reads(request: WriteRequest) -> UnitReads | None:
    """Return what the builds of a reduce read, or None when the builds of the target all list each unit.

    A partial write keeps each row, so it gets None too.  Complexity: linear in the units of each build.

    Raises:
        BuildError: If the compile database of a build cannot be read
    """
    if request.is_partial or set(named_builds(request)) == set(full_builds(request)):
        return None
    listed = listed_units(named_builds(request), request.root)
    outside = outside_units(request, listed)
    if not outside:
        return None
    with compdb.kept_read():
        targeted = targeted_units(request)
    return UnitReads(
        read_units(request, listed) | targeted,
        frozenset(map(folder_of, outside - targeted)),
        frozenset(map(folder_of, outside & targeted)),
    )


def kept_test(request: WriteRequest) -> Callable[[str], bool] | None:
    """Return the test of the path of a row that the write keeps as a partial write does, or None (the unread units).

    Raises:
        BuildError: If the compile database of a build cannot be read
    """
    reads = unit_reads(request)
    return reads.is_kept if reads is not None else None


def reduced_counts(
    rule_id: str, request: WriteRequest, per_build: BuildCounts, rows: Mapping[rule_ledger.Key, int]
) -> tuple[dict[rule_ledger.Key, int], Callable[[str], bool] | None]:
    """Return the count that a write gives each key, and the test of the rows that it keeps (kept_test()).

    The count is the largest one over the builds.  A row of a shared folder falls no lower than its bound: the largest
    count of the builds of the target all plus the count of each build of named targets.  `rows` gives the count of
    each row before the write.  No result is below the count of a build, so the write still refuses each count above
    its row.  Each row of a shared folder that no build counts gets a line of NOTE, because the write takes it away.
    Complexity: linear in the counts of the builds and in the rows.

    Raises:
        BuildError: If the compile database of a build cannot be read
    """
    counts = rule_ledger.largest_counts(per_build.counts)
    reads = unit_reads(request)
    if reads is None:
        return counts, None
    items = (*per_build.stored, *per_build.read)
    whole = rule_ledger.largest_counts(item.counts for item in items if item.targets == ALL_TARGETS)
    parts = [item.counts for item in items if item.targets != ALL_TARGETS]
    for key, row in sorted(rows.items()):
        if not reads.has_bound(key.path):
            continue
        bound = whole.get(key, 0) + sum(part.get(key, 0) for part in parts)
        if bound > 0:
            counts[key] = max(counts.get(key, 0), min(row, bound))
        else:
            check_report.write_line(
                f"{NOTE}{rule_id}: the row of {key.path} with {rule_ledger.described(key)} goes, because no "
                f"configuration counts a finding of it"
            )
    return counts, reads.is_kept


def rule_counts(rule: rule_registry.Rule, context: PluginContext) -> Mapping[rule_ledger.Key, int]:
    """Return the count of each key of a rule in the build of the context, as the write of its ledger counts them.

    A module with a count of its own gives the function counts(rule, context), and its write uses the same function.
    Each other rule counts its errors (finding_counts()).

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read, or its census has a problem
    """
    counts = getattr(meta_runner.rule_module(rule), "counts", None)
    if counts is not None:
        found: Mapping[rule_ledger.Key, int] = counts(rule, context)
        return found
    return finding_counts(rule, context)


def finding_counts(rule: rule_registry.Rule, context: PluginContext) -> Counter[rule_ledger.Key]:
    """Return the count of each key of the errors of a rule in the build of the context, as write() of the ledger
    counts them.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read, or its census has a problem
    """
    problems = context.census().problems
    if problems:
        raise BuildError(f"the census has {len(problems)} problems, such as {problems[0].path}: {problems[0].message}")
    return Counter(rule_ledger.key_of(item) for item in context.findings_of(rule) if item.level == "error")


def write(rule: rule_registry.Rule, request: WriteRequest) -> int:
    """Write the ledger of one plugin rule from the builds of the request (the write).

    A module that writes its ledger itself writes it, and it refuses the paths of a request.  For each other rule,
    assay.core.ledger writes it.  A request with paths writes only the rows of those paths (the paths of
    assay.core.ledger).

    Returns:
        0 when the ledger is written.  1 when the mode refuses a finding or a build cannot be read.  2 for the paths
        of a rule whose module writes its ledger.  SKIPPED when the rule does not apply to a build
    """
    module = meta_runner.rule_module(rule)
    own_write = getattr(module, "write", None)
    if own_write is not None:
        if request.paths:
            check_report.write_line(
                f"guard write: --path does not apply to the rule {rule.id}, whose module writes its ledger itself",
                is_error=True,
            )
            return 2
        if request.renames and not hasattr(module, COUNTED_SPEC):
            check_report.write_line(
                f"guard write: --renames does not apply to the rule {rule.id}, whose module writes its ledger with "
                f"no table of renames",
                is_error=True,
            )
            return 2
        return int(own_write(rule, request))
    per_build = counts_of_builds(rule.id, request, lambda context: finding_counts(rule, context))
    if isinstance(per_build, int):
        return per_build
    named = frozenset(request.paths)
    try:
        ledger = rule_ledger.read(rule, request.root)
        reduced, is_kept = reduced_counts(rule.id, request, per_build, ledger.expected())
        counts = {key: count for key, count in reduced.items() if not named or key.path in named}
        written = rule_ledger.write_counts(
            rule,
            rule_ledger.rows_of_paths(ledger, named),
            counts,
            mode=request.mode,
            reason=request.reason,
            is_partial=request.is_partial,
            is_kept=is_kept,
        )
        written = rule_ledger.merged_paths(ledger, written, named, request.mode, request.reason)
        written = rule_ledger.renamed_rows(written, ledger, request.renames, is_kept)
    except (rule_ledger.LedgerError, rows_grammar.RowsError, OSError, BuildError) as problem:
        check_report.write_line(f"guard write: the ledger of {rule.id} is not written: {problem}", is_error=True)
        return 1
    rule_ledger.store(written, request.root)
    check_report.write_line(f"guard write: {rule_ledger.shown_path(rule.id)} holds {len(written.base)} rows")
    return 0


def print_findings(root: Path, build_dir: Path, place: str | None, kind: str | None) -> int:
    """Write each finding line and each region line of a build and of the census of its fixtures, of a place and kind.

    A place is a file, or a directory and each directory under it.  A place with '/' at its end selects the files of
    that one directory, the key of a row of the rule quarantine (the key of assay.guard.engines.plugin.quarantine).
    The census of the fixtures gives the lines of their sources (assay.guard.engines.plugin.fixtures).

    Returns:
        0, or SKIPPED when the build does not apply, or 1 when the build cannot be read
    """
    from assay.guard.engines.plugin import fixtures, quarantine

    context = fixtures.FixtureContext(root, build_dir)
    try:
        census = context.objects()
        part = context.part()
    except NotApplicable as reason:
        check_report.write_line(f"guard list: {reason}.  The build does not apply")
        return SKIPPED
    except BuildError as problem:
        check_report.write_line(f"guard list: the build cannot be read: {problem}", is_error=True)
        return 1
    lines = {
        *census.findings,
        *part.lines,
        *(
            quarantine_sections.Finding(file, line, 1, REGION_RULE, quarantine_sections.REGION, reason)
            for file, items in quarantine.merged_regions(census.regions, part.regions).items()
            for line, reason in items
        ),
    }
    prefix = (place or "").rstrip("/")

    def is_in_place(file: str) -> bool:
        """Say if a file is in the place of the call."""
        if not place:
            return True
        if place.endswith("/"):
            return quarantine.directory_of(file) == place
        return file == prefix or file.startswith(f"{prefix}/")

    selected = sorted(item for item in lines if is_in_place(item.file) and (kind is None or item.kind == kind))
    for item in selected:
        check_report.write_line(item.text())
    check_report.write_line(f"guard list: {len(selected)} findings")
    return 0
