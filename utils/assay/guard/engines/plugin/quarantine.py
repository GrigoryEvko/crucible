"""quarantine — the count of quarantine findings and opt-out regions in each directory and kind can only fall.

Findings
    The rule reads the finding lines of the rule quarantine in the sections
    of the objects of the target all of one build.  The runner reads them
    (assay.guard.engines.plugin.runner, the sections).  The rule also reads
    the census of each negative fixture of the build: the findings of the
    plugin in the source of the fixture, from the record of its run
    (assay.guard.engines.plugin.fixtures).  The same line from two objects
    counts one time, for example a finding of a header that two units
    include.  A build with no fixture run, such as a parse build, gives the
    lines of its objects only (no fixture run of the fixtures module).

Key
    The ledger counts the findings of each directory and kind.  The directory
    of a file is its parent directory with '/' at its end, as the ledger names
    files (directory_of()).  include/fixy/os/Time.h has the directory
    include/fixy/os/, and a file of the build directory has @build/ or a
    directory under it.  A file at the root has the directory ./.  The
    directory of the source of a fixture, such as test/foundation/neg/, is a
    directory of the ledger too.  A row holds no entity and no line, so a
    change that only moves code in a directory keeps each row.  A kind such
    as replace-pending:std::bit_cast holds a name, and that name is part of
    the key.

    The rule cannot see a change that replaces a finding with a different
    finding of the same kind in one directory.  The owner accepts that loss.
    `guard list --build-dir DIR --path DIRECTORY/` prints each finding of a
    directory with its file, its line and its entity, for a person who
    removes the findings of a directory.

Opt-out regions
    A finding in an opt-out region has the kind opted-out (misc/GUIDE.md section
    XXII, R7).  A line of the kind region gives the file, the first line and
    the key of each region of a unit.  The key is the class and the tag that
    start the reason of the region, CRUCIBLE_I_KNOW_WHAT_IM_DOING("CLASS[tag]:
    reason"), such as PROBE[moved-handle-use].  The plugin refuses a region
    that opens in a different region, and a region that a different file
    closes.  The region of an opted-out finding is then the region of its file
    with the last first line at or before its line.

    Each region is a reviewed exception, so its rows keep its key as the
    entity.  A change of the words of the reason keeps the rows.  A row of the
    kind region counts the regions of a directory with one key.  A key names
    one region of a directory: two regions of one directory with one key are
    an error (duplicate_keys()).  The build directory @build/ is the one
    exception, because a generator there writes one region into many files.
    A row of the kind opted-out counts the findings that the region covers.
    A region that covers more increases a count of opted-out, and a new
    region increases a count of region.  The
    rule refuses each one until `guard write --admit` writes it.  The rule
    counts only the regions that a build compiles, or that the census of a
    fixture holds.  A region in a file or a preprocessor arm that no build of
    the landing gate compiles has no row.

Named kinds
    A region says that its lines need a raw type or a raw call.  Its reason names
    each kind of a borrow, a move, a linear value, a brand, a forged proof, a cast
    into an enumeration, a contract or shared state that it covers too, after the
    tag, such as
    PROBE[spent-handle](moved-use) (the cover by_name of kinds.def).  The key of
    the region then holds its names, in the order of their texts.  A region that
    names none covers each of these kinds (regions.cpp of the plugin).  The
    findings of each of these kinds have a row of the kind opted-out of their
    own, with the key CLASS[tag](KIND), also in a region that names none.  So
    such a kind cannot take the place of a raw type or of a different kind at the
    same count.  The row CLASS[tag] of the kind opted-out counts the other
    findings of the region.

    A name that covers no finding is an error (unused_names()).  A finding can
    stand in one configuration only, such as an arm of aarch64 or a unit of the
    vessel.  So one build cannot judge a name alone.  A name has a use when this
    build counts a finding of it, or when the ledger holds a row of it.  The
    reduce of the landing gate is the judge of a dead name, because it reads the
    counts of each configuration of the gate and of the preset vessel.  For a
    configuration that the round did not build, it reads the kept counts of the
    last landed commit that built it, and with no such counts the round has no
    reduce of the rule (kept_reduce_words() of assay.loop.gate).  So a finding
    that stands only in such a configuration keeps its row and its name.  When no
    configuration counts a finding of a name, the reduce lowers each row, and then
    it exits with an error that names the region (unused_rows()).  The gate refuses
    the round, so the change that corrects the code also removes the name.

    Kept counts can hold a region as it was before the change.  So the reduce
    judges only a name of a region that a build of the round counts.  Kept counts
    can also hold a finding that the change corrected, and the name then stays
    with no error.  The reduce writes a line for each name of a region of the
    round whose finding no build of the round counts (kept_names()), and the gate
    prints the line.  The gate builds release only with --v4, so a name that needs
    release has no judge in a different round.  A region that only release compiles
    gets a line (unjudged_regions()).  A name with no finding and no kept counts is
    an error, and its text names --v4 (on_request_advice() of the runner).

Kinds of a probe
    In the census of a fixture, the rule also counts the kinds detail-use,
    lifetime-start, unchecked-use and door-use (the kinds of the fixtures
    module).  Each row of such a kind is a reviewed exception, and its REASON
    cell tells what the fixtures of the directory probe.  A row of such a
    kind with no reason of its own is an error (reason_problems()).  A reason
    row of a prefix gives it no reason.  --admit with --reason TEXT writes a
    new count of such a kind.

Ledger
    utils/ledgers/quarantine.txt holds the count of each directory and kind,
    in the rows of assay.core.ledger (the policy count).  `guard write`
    writes each row through assay.core.ledger.  The rows are sorted and each
    row holds one fact.  The resolution of a merge conflict is then a new
    write.  The rows after the head comment:

        format 1
        rule quarantine
        reason PREFIX | REASON                 The reason of each count row of
                                               a directory under PREFIX
        DIRECTORY | KIND | COUNT | - | -       The count of the key
        DIRECTORY | KIND | COUNT | REASON | -  The count of a key of the kind
                                               region or opted-out
        DIRECTORY | KIND | COUNT | - | REASON  The count of a key of a kind of
                                               a probe

    One set of rows judges each build.  The count of a key is its largest
    count over the configurations of the landing gate (the reduce of
    assay.core.ledger).  The run and the write are those of
    assay.guard.engines.plugin.counted, which the rule heavy-include also
    uses.

Verdict
    * A count more than its ledger count is an error.  A change can only
      lower a count, as rule R11 of misc/01_10_2026_quarantine.md says.  A new
      finding cannot stay when a finding of a different kind or of a
      different directory goes.
    * A directory that the ledger does not hold and that has a finding is an
      error: a new directory has no finding (misc/GUIDE.md section XXII).
    * A count less than its ledger count gives no finding, because a ledger
      fails only on a growth (the policies of assay.core.ledger).  The landing
      gate writes the lower count (the reduce of assay.loop.gate).
    * An opted-out finding of a file with no region line is an error, because
      the rule cannot give it its region.
    * A row of a kind of a probe with no reason is an error (the kinds of a
      probe).
    * A name of a region that covers no finding is an error (the named
      kinds).
    * A count at its row gives no output.  `guard list --build-dir DIR --path
      DIRECTORY/` prints the findings and the regions that stay.
    * Each problem of the census of the runner is an error.  Each problem of
      the census of the fixtures, and each file that only the compiles of
      fixtures read, is an error too (the problems and the files of the
      fixtures of the fixtures module).

Write the ledger
    `guard write --rule quarantine --build-dir DIR` writes the counts of one
    build.  It lowers no row, because one build cannot see the findings of a
    different build (the write of assay.core.ledger).  Only the landing gate
    lowers a row (the reduce of assay.core.ledger).  The rows of the
    directories of the fixtures come from the builds of objects with a
    fixture run.  The reduce refuses its builds when no build of objects has
    a fixture run (no fixture run of the fixtures module).  The write gives
    the ledger its head comment.  It refuses a count more than its row:
    remove the new finding.
    * --raise writes such a count too.  Use it only when the plugin or the
      rule table changed what the plugin reports, or when a change moves a
      finding to a different directory.  Give the reason in the commit.
    * --admit writes a count of opted-out, of region or of a kind of a probe
      more than its row, and no other count.  Use it only for a region of a
      reason class of misc/GUIDE.md section XXII, or for the probe of a fixture.
      Such a region must cover more, or it is a new region.  Give the reason
      of the region, with its class, in the message of the commit.
    * --reason TEXT gives the reason cell of each new row.
    * The write reads no git history.  A change that moves a finding to a
      different directory raises the count of that directory: write it with
      --raise.  The landing gate then lowers the row of the directory that the
      finding left.

Order
    The test guard_plugin starts after each fixture test
    (test/CMakeLists.txt), and it then reads the records of the run.

Not applicable
    The rule exits 77 when the runner does not apply to the build (the status
    of the runner).

Usage
    guard check --rule quarantine --build-dir DIR [--warnings-dir DIR]
    guard check --engine plugin --build-dir DIR [--warnings-dir DIR]
    guard write --rule quarantine --build-dir DIR [--raise | --admit] [--reason TEXT]
    guard list --build-dir DIR [--path FILE|DIRECTORY|DIRECTORY/] [--kind KIND]

Complexity: linear in the finding lines of the build, and O(k log k) for k rows of the ledger and counts of the build.
"""

import bisect
from collections.abc import Mapping, Sequence
from pathlib import Path

from assay.core import kinds as plugin_kinds
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import ruletable
from assay.guard.engines.plugin import counted, fixtures, runner
from assay.readers import census as build_census
from assay.readers import sections as quarantine_sections

RULE = fixtures.RULE
OPTED_OUT = quarantine_sections.OPTED_OUT
REGION = quarantine_sections.REGION
# The kinds that --admit writes with a count more than their rows: a region that covers more, a new region, and a
# kind of a probe (the kinds of a probe).
ADMITTED_KINDS = frozenset((OPTED_OUT, REGION, *fixtures.PROBE_KINDS))
# The directory of a file at the root of the tree (the key).
ROOT_DIRECTORY = "./"
# The highest character, which sorts after each reason of a region.
LAST_CHARACTER = chr(0x10FFFF)
# The prefix of a directory of the build directory (the key).
BUILD_PREFIX = ruletable.BUILD_PREFIX
# The advice of a write that refuses a count above its row.
REFUSAL = (
    "Remove the new findings.  Give --admit only for a region that must cover more or a new region, and --raise only "
    "when the plugin or the rule table changed what it reports, or when the change moves a finding to a different "
    "directory"
)
# The head comment that each write gives the ledger (assay.core.ledger, the head comment).
LEDGER_COMMENT = (
    "# utils/ledgers/quarantine.txt — the findings of the quarantine plugin and the opt-out regions in each\n"
    "# directory and kind.\n"
    "#\n"
    "# The rule quarantine reads this ledger (`python3 utils/bin/guard explain quarantine`).  Its module\n"
    "# utils/assay/guard/engines/plugin/quarantine.py writes each count row and this head through\n"
    "# utils/assay/core/ledger.py.  Do not edit a count row by hand.  The rule reads the section\n"
    "# .crucible.quarantine of each object of the target all, and the census in the record of the run\n"
    "# of each negative fixture.  It counts each finding line one time.  The directory of the source of a\n"
    "# fixture, such as test/foundation/neg/, is a directory of this ledger too.\n"
    "#\n"
    "# A count above its row fails the rule, because a change can only lower a count (rule R11 of\n"
    "# misc/01_10_2026_quarantine.md).  A directory that the ledger does not hold and that has a finding\n"
    "# fails too: a new directory has no finding.  A count below its row passes.  A row holds no entity,\n"
    "# so a change that replaces a finding with a different finding of the same kind in one directory\n"
    "# passes.  A move of code to a different directory needs `guard write --raise` with the reason in\n"
    "# the commit.\n"
    "#     python3 utils/bin/guard list --build-dir build --path DIRECTORY/\n"
    "# prints each finding of a directory with its file, its line and its entity.\n"
    "# On a merge conflict in this file, take the version of main, and write each raise of the change again.\n"
    "#\n"
    "# Rows (the rows grammar of utils/assay/core/rows.py)\n"
    "#   reason PREFIX | REASON         The reason of each count row of a directory under PREFIX: the\n"
    "#                                  step of the plan that removes its findings.  A person writes these\n"
    "#                                  rows, and a write removes a row that holds no count row (Reason\n"
    "#                                  of a prefix of utils/assay/core/ledger.py).\n"
    "#   DIRECTORY | KIND | COUNT | - | -\n"
    "#                                  The number of findings of the kind KIND in the files of the\n"
    "#                                  directory, with no file of a directory under it.  A directory has\n"
    "#                                  '/' at its end, and the build directory has the prefix @build/.\n"
    "#                                  The head comment of utils/tools/quarantine/plugin.h gives the\n"
    "#                                  kinds.\n"
    "#\n"
    "# Opt-out regions\n"
    "#   DIRECTORY | region | COUNT | CLASS[TAG] | -\n"
    "#   DIRECTORY | opted-out | COUNT | CLASS[TAG] | -\n"
    "#   Each region is a reviewed exception, so its rows keep its key: the class and the tag that\n"
    '#   start its reason, CRUCIBLE_I_KNOW_WHAT_IM_DOING("CLASS[TAG]: reason").  A row of the kind\n'
    "#   region counts the regions of the directory with the key, and a key names one region of a\n"
    "#   directory.  A row of the kind opted-out counts the findings that the region covers.\n"
    "#   DIRECTORY | region | COUNT | CLASS[TAG](KIND, KIND) | -\n"
    "#   DIRECTORY | opted-out | COUNT | CLASS[TAG](KIND) | -\n"
    "#   A reason names each kind of a borrow, a move, a linear value, a brand, a forged proof, a cast into\n"
    "#   an enumeration, a contract or shared state that its region covers.  Each such kind has a row of its\n"
    "#   own, also when the reason names none.  A name with no row of findings fails the rule.\n"
    "#   A region that covers more, and a new region, fail the rule until\n"
    "#       python3 utils/bin/guard write --rule quarantine --build-dir build --admit\n"
    "#   writes the new count.  Use --admit only for a region of a reason class of misc/GUIDE.md\n"
    "#   section XXII, and give the reason in the commit.  Only a region that a build compiles, or\n"
    "#   that the census of a fixture holds, has a row.\n"
    "#\n"
    "# Kinds of a probe\n"
    "#   DIRECTORY | KIND | COUNT | - | REASON\n"
    "#   In the census of a fixture, the rule also counts the kinds detail-use, lifetime-start,\n"
    "#   unchecked-use and door-use.  Each such row is a reviewed exception, and REASON tells what the\n"
    "#   fixtures of the directory probe.  A row of such a kind with no reason fails the rule.  A new\n"
    "#   count of such a kind needs `guard write --rule quarantine --build-dir build --admit --reason TEXT`.\n"
    "#\n"
    "# One set of rows\n"
    "#   One set of rows judges each build.  The count of a key is its largest count over the\n"
    "#   configurations of the landing gate: each configure preset with the tier gate, the builds of\n"
    "#   objects and the two parse builds (utils/assay/loop/gate.py).  A build of a different\n"
    "#   configuration gets the same verdict, for example an aarch64 build of objects in CI.  A count\n"
    "#   above its row fails it.  A build with no fixture run, such as a parse build, gives the counts\n"
    "#   of its objects only, and the rows of the fixtures come from the builds of objects.\n"
    "#   python3 utils/bin/guard write --rule quarantine --build-dir build\n"
    "#   writes the counts of one build.  It lowers no row, because one build cannot see the findings of\n"
    "#   a different build.  A landing of `python3 utils/bin/loop land` that builds each configuration of\n"
    "#   the gate lowers each row to that largest count, and it folds the ledger into the commit\n"
    "#   (Reduce of utils/assay/loop/gate.py).\n"
    "#   The vessel units that need PyTorch compile only when TORCH_DIR is set.  No configuration of the\n"
    "#   gate sets TORCH_DIR, but the gate also builds the preset vessel for a change that can change it\n"
    "#   (Vessel of utils/assay/loop/gate.py).  These rows count the findings of the vessel units too,\n"
    "#   and a count of the vessel above its row fails the gate.\n"
    "#   No configuration turns on CRUCIBLE_SENSE_HUB_V2.  Each build compiles the SenseHub v2 sources\n"
    "#   in two object libraries that no target links, with and without CRUCIBLE_SENSE_HUB_EXTENDED\n"
    "#   (CMakeLists.txt), so these rows count each arm of those sources.  A finding of an arm that only\n"
    "#   a preset outside the gate compiles, such as the verify preset or a PGO preset, fails its build.\n"
)

# The directory, the kind and the entity of one count: the key of a row of the ledger (the key).
Key = rule_ledger.Key


# ── The keys ───────────────────────────────────────────────────────


def directory_of(path: str) -> str:
    """Return the directory of a file of the ledger: its parent directory with '/' at its end (the key).

    A file at the root has the directory ROOT_DIRECTORY.
    """
    parent, slash, _ = path.rpartition("/")
    return f"{parent}/" if slash else ROOT_DIRECTORY


def base_key(key: str) -> str:
    """Return the key CLASS[tag] of a region with no names (the named kinds)."""
    return key.partition("(")[0]


def names_in(key: str) -> tuple[str, ...]:
    """Return the kinds that the key of a region names, or no kind (the named kinds)."""
    _, _, names = key.partition("(")
    return tuple(names.removesuffix(")").split(", ")) if names else ()


def cover_key(region_key: str, entity: str) -> str:
    """Return the key of the row of an opted-out line: CLASS[tag](KIND) for a named kind, and else CLASS[tag].

    The entity of an opted-out line starts with the kind of the finding (the report of plugin.cpp).
    """
    kind = entity.partition(" ")[0]
    base = base_key(region_key)
    return f"{base}({kind})" if kind in plugin_kinds.tree_table().named_kinds() else base


# ── The findings ───────────────────────────────────────────────────


def reasons_of(
    lines: Sequence[quarantine_sections.Finding], regions: Mapping[str, Sequence[tuple[int, str]]]
) -> tuple[dict[quarantine_sections.Finding, str], list[check_report.Finding]]:
    """Give each opted-out line the key of its row (cover_key()), and an error to each one with no region.

    Complexity: O(f log r) for f opted-out lines and r regions of a file.
    """
    reasons: dict[quarantine_sections.Finding, str] = {}
    problems: list[check_report.Finding] = []
    for item in lines:
        if item.kind != OPTED_OUT:
            continue
        reason = reason_at(regions.get(item.file, ()), item.line)
        if reason is None:
            problems.append(
                check_report.Finding(
                    "error",
                    item.file,
                    item.line,
                    RULE,
                    f"the finding {item.text()!r} is opted out, and no section and no census of a fixture gives a "
                    f"region of {item.file} at or before its line.  The plugin writes a line of the kind region for "
                    f"each region: compile the unit or run the fixture again",
                )
            )
            continue
        reasons[item] = cover_key(reason, item.entity)
    return reasons, problems


def reason_at(starts: Sequence[tuple[int, str]], line: int) -> str | None:
    """Return the key of the region with the last first line at or before `line`, or None with no such region.

    `starts` holds the first line and the key of each region of one file, in sorted sequence (the opt-out
    regions).  Complexity: O(log r) for r regions.
    """
    index = bisect.bisect_right(starts, (line, LAST_CHARACTER)) - 1
    return starts[index][1] if index >= 0 else None


def duplicate_keys(regions: Mapping[str, Sequence[tuple[int, str]]]) -> list[check_report.Finding]:
    """Give one error for each key that names more than one region of a directory (the opt-out regions).

    A directory of the build, with the prefix BUILD_PREFIX, gives no error: a generator writes one region into many
    files there.  Complexity: O(r log r) for r regions.
    """
    places: dict[tuple[str, str], list[tuple[str, int]]] = {}
    for file, starts in regions.items():
        directory = directory_of(file)
        if directory.startswith(BUILD_PREFIX):
            continue
        for line, key in starts:
            places.setdefault((directory, base_key(key)), []).append((file, line))
    problems: list[check_report.Finding] = []
    for (directory, key), sites in sorted(places.items()):
        if len(sites) < 2:
            continue
        first, *others = sorted(sites)
        shown = ", ".join(f"{file}:{line}" for file, line in others)
        problems.append(
            check_report.Finding(
                "error",
                first[0],
                first[1],
                RULE,
                f"the key {key} names {len(sites)} regions of {directory}: this one and {shown}.  The key names one "
                f"region of a directory in the ledger: give each region its own tag",
            )
        )
    return problems


def merged_regions(*parts: Mapping[str, Sequence[tuple[int, str]]]) -> dict[str, tuple[tuple[int, str], ...]]:
    """Return the regions of each file of the parts: the first line and the reason of each one, sorted, one time.

    Complexity: O(r log r) for r regions.
    """
    grouped: dict[str, set[tuple[int, str]]] = {}
    for part in parts:
        for file, starts in part.items():
            grouped.setdefault(file, set()).update(starts)
    return {file: tuple(sorted(starts)) for file, starts in grouped.items()}


def findings(context: runner.PluginContext) -> list[check_report.Finding]:
    """Give one error for each finding line and each region of the build and its fixtures, keyed by its row.

    The path of a finding is the directory of its file, and its entity is the key of its region for the kinds region
    and opted-out (the key).  The message keeps the file, the line and the entity of the line.  A problem has
    no kind.  An opted-out finding with no region gives a problem and no count.  The lines of the census of the
    fixtures count with the lines of the objects (the findings).

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    fixture_context = fixtures.context_of(context)
    census = fixture_context.objects()
    part = fixture_context.part()
    paths = fixture_context.paths
    part_lines = [item for item in part.lines if not paths or build_census.is_within(item.file, paths)]
    part_regions = {
        file: starts for file, starts in part.regions.items() if not paths or build_census.is_within(file, paths)
    }
    lines = sorted({*census.of_rule(RULE), *part_lines})
    regions = merged_regions(census.regions, part_regions)
    reasons, problems = reasons_of(lines, regions)
    found = [
        *census.errors(RULE),
        *part.problems,
        *fixture_context.file_problems(),
        *problems,
        *duplicate_keys(regions),
    ]
    for item in lines:
        if item.kind != OPTED_OUT:
            found.append(
                check_report.Finding("error", directory_of(item.file), item.line, RULE, item.text(), item.kind)
            )
        elif item in reasons:
            found.append(
                check_report.Finding(
                    "error", directory_of(item.file), item.line, RULE, item.text(), OPTED_OUT, reasons[item]
                )
            )
    for file, items in sorted(regions.items()):
        for line, reason in items:
            found.append(
                check_report.Finding(
                    "error", directory_of(file), line, RULE, f"an opt-out region of {file}: {reason}", REGION, reason
                )
            )
    return found


# ── The verdict ────────────────────────────────────────────────────


def reason_problems(ledger: rule_ledger.Ledger) -> list[check_report.Finding]:
    """Give one error for each row of a kind of a probe with no reason of its own (the kinds of a probe).

    Complexity: linear in the rows of the ledger.
    """
    shown = rule_ledger.shown_path(RULE)
    return [
        check_report.Finding(
            "error",
            shown,
            entry.line,
            RULE,
            f"the row of {entry.key.path} with the kind {entry.key.kind} gives no reason.  The REASON cell of a row "
            f"of a kind of a probe tells what the fixtures of the directory probe",
        )
        for entry in ledger.base.values()
        if entry.key.kind in fixtures.PROBE_KINDS and not entry.reason
    ]


def unused_names(*parts: Mapping[Key, int]) -> list[tuple[Key, str]]:
    """Return each name of a region of the parts that no part gives a finding, with the key of its region.

    A part is the counts of a build or the rows of a ledger.  Complexity: O(k log k) for k keys of the parts.
    """
    regions = sorted({key for part in parts for key, count in part.items() if key.kind == REGION and count > 0})
    return [
        (key, name)
        for key in regions
        for name in names_in(key.entity)
        if all(part.get(named_row(key, name), 0) == 0 for part in parts)
    ]


def named_row(region: Key, name: str) -> Key:
    """Return the key of the row that counts the findings of a named kind in a region."""
    return Key(region.path, OPTED_OUT, f"{base_key(region.entity)}({name})")


def unused_rows(ledger: rule_ledger.Ledger, per_build: runner.BuildCounts) -> str:
    """Return the error of a written ledger with a name that has no row of findings, or an empty text (named kinds).

    Only a name of a region that a build of the write counts is an error.  A region that stands only in a counts file
    can be a region of an earlier commit.
    """
    built = rule_ledger.largest_counts(item.counts for item in per_build.read)
    unused = [f"{key.path} {key.entity}: {name}" for key, name in unused_names(ledger.expected()) if built.get(key)]
    return (
        f"a region names a kind, and no build of the write and no row gives a finding of the kind: "
        f"{', '.join(unused)}.  Remove the name from the region.  When only a different build shows the finding, "
        f"write that build too{runner.on_request_advice(per_build)}"
        if unused
        else ""
    )


def kept_names(ledger: rule_ledger.Ledger, per_build: runner.BuildCounts) -> list[str]:
    """Return a text for each name of a region of the builds that has a row and no finding in a build (named kinds).

    The text names the configuration of each counts file that gives the finding.  With no such file, the row stays
    because its directory holds a unit that the write did not read in full (the unread units of the runner).  A region
    that only an unbuilt configuration on request counts gets a text too (unjudged_regions()).
    """
    expected = ledger.expected()
    unbuilt = runner.unbuilt_on_request(per_build)
    texts = unjudged_regions(per_build, unbuilt)
    for region, name in unused_names(rule_ledger.largest_counts(item.counts for item in per_build.read)):
        row = named_row(region, name)
        if expected.get(row, 0) == 0:
            continue
        holders = sorted(item.configuration for item in per_build.stored if item.counts.get(row, 0) > 0)
        source = (
            f"only the kept counts of {', '.join(holders)} give a finding of it"
            if holders
            else "no counts give a finding of it, and its row stays because the directory holds an unread unit"
        )
        advice = ".  To judge the name, land with --v4" if set(holders) & set(unbuilt) else ""
        texts.append(
            f"the region {region.entity} of {region.path} names the kind {name}, and {source}.  If the change corrected "
            f"the code, remove the name{advice}"
        )
    return texts


def unjudged_regions(per_build: runner.BuildCounts, unbuilt: Sequence[str]) -> list[str]:
    """Return a text for each region with a name that only the kept counts of a configuration of `unbuilt` hold.

    No build of the round compiled such a region, so the round judges no name of it.  A region whose tag stands in a
    build of the round, or in the kept counts of a different configuration, is no such region: its key changed, or
    these counts judge it.  Complexity: O(k log k) for k keys.
    """
    old = [item for item in per_build.stored if item.configuration in unbuilt]
    judged = {
        (key.path, base_key(key.entity))
        for item in (*per_build.read, *per_build.stored)
        if item.configuration not in unbuilt
        for key, count in item.counts.items()
        if key.kind == REGION and count > 0
    }
    return [
        f"the region {key.entity} of {key.path} stands only in the kept counts of {', '.join(unbuilt)}, which this round "
        f"did not build, so the round judges no name of it.  To judge its names, land with --v4"
        for key in sorted(rule_ledger.largest_counts(item.counts for item in old))
        if key.kind == REGION and names_in(key.entity) and (key.path, base_key(key.entity)) not in judged
    ]


def evaluate(
    counts: Mapping[Key, int], ledger: rule_ledger.Ledger, _inputs: None, build_shown: str
) -> list[check_report.Finding]:
    """Compare each count of the build with its ledger count, and give an error for each count above its row.

    A row of a kind of a probe with no reason and a name of a region with no use are errors too.  Complexity:
    O(k log k) for k counts of the build and the ledger.
    """
    findings_found = reason_problems(ledger)
    expected = ledger.expected()
    findings_found.extend(
        check_report.Finding(
            "error",
            rule_ledger.shown_path(RULE),
            ledger.line_of(key),
            RULE,
            f"the region {key.entity} of {key.path} names the kind {name}, and it covers no finding of the kind.  This "
            f"build counts none, and the ledger holds no row of one from a different configuration.  Remove the name",
        )
        for key, name in unused_names(counts, expected)
        if counts.get(key, 0) > 0
    )
    held = {key.path for key in expected}
    named = plugin_kinds.tree_table().named_kinds()
    shown = rule_ledger.shown_path(RULE)
    command = f"python3 utils/bin/guard write --rule {RULE} --build-dir {build_shown}"
    for key in sorted(set(counts) | set(expected)):
        directory, kind, region_key = key.path, key.kind, key.entity
        measured, admitted = counts.get(key, 0), expected.get(key, 0)
        if measured <= admitted:
            continue
        listing = f"`python3 utils/bin/guard list --build-dir {build_shown} --path {directory} --kind {kind}`"
        if kind == OPTED_OUT and names_in(region_key):
            message = (
                f"{directory} has {measured} findings of the kind {names_in(region_key)[0]} in the opt-out region "
                f"{base_key(region_key)}, and the ledger admits {admitted}.  A region for a raw type gives no reason "
                f"for such a finding.  List them with {listing}, and correct the code.  If a test makes the finding "
                f"on purpose, name the kind after the tag of the region, and write the ledger with "
                f"`{command} --admit` and the reason in the commit"
            )
        elif kind == OPTED_OUT:
            message = (
                f"{directory} has {measured} findings in the opt-out region {region_key}, and the ledger "
                f"admits {admitted}.  A region can only shrink.  List them with {listing}, and move the code out of "
                f"the region.  If the reason class of the region (misc/GUIDE.md section XXII) makes the code necessary, "
                f"write the ledger with `{command} --admit` and give the reason in the commit"
            )
        elif kind == REGION:
            message = (
                f"{directory} has {measured} opt-out regions with the key {region_key}, and the ledger admits "
                f"{admitted}.  The number of regions can only fall: use a type of fixy or foundation, and remove the "
                f"region.  If the reason class of the region (misc/GUIDE.md section XXII) makes the region necessary, "
                f"write the ledger with `{command} --admit` and give the reason in the commit"
            )
        elif kind in fixtures.PROBE_KINDS:
            message = (
                f"{directory} has {measured} findings of the kind {kind} of a probe, and the ledger admits "
                f"{admitted}.  List them with {listing}.  A fixture uses such a name only for its probe.  If the "
                f"probe makes the use necessary, write the ledger with `{command} --admit --reason TEXT`, and give "
                f"the reason of the probe"
            )
        elif directory not in held:
            message = (
                f"{directory} has {measured} findings of the kind {kind}, and the ledger holds no row of the "
                f"directory.  A new directory has no finding (misc/GUIDE.md section XXII).  List them with {listing}, and "
                f"use a type of fixy or foundation.  If the change moves code to this directory, write the ledger "
                f"with `{command} --raise`, and give the reason in the commit"
            )
        else:
            message = (
                f"{directory} has {measured} findings of the kind {kind}, and the ledger admits {admitted}.  The "
                f"change adds {measured - admitted}, and a change can only lower a count.  List them with {listing}, "
                f"and use a type of fixy or foundation"
            )
        if kind in named:
            message += (
                f".  An opt-out region that names other kinds after its tag does not cover the kind {kind}, so such a "
                f"region must name it too"
            )
        findings_found.append(check_report.Finding("error", shown, ledger.line_of(key), RULE, message))
    return findings_found


def summary(counts: Mapping[Key, int], units: int, verb: str) -> str:
    """Return the line that tells the findings, the regions, the rows and the directories of one run or one write.

    `units` is the number of the objects and of the fixtures with a census (the context of the fixtures module).
    """
    regions = sum(count for key, count in counts.items() if key.kind == REGION)
    directories = {key.path for key in counts}
    return (
        f"{RULE}: {verb} {sum(counts.values()) - regions} findings and {regions} regions in {len(counts)} rows "
        f"of {len(directories)} directories, from {units} objects and fixtures"
    )


# ── The run and the write ──────────────────────────────────────────


SPEC = counted.CountedRule(
    RULE,
    findings,
    counted.no_inputs,
    evaluate,
    summary,
    ADMITTED_KINDS,
    REFUSAL,
    context_of=fixtures.FixtureContext,
    comment=LEDGER_COMMENT,
    row_refusal=unused_rows,
    row_notes=kept_names,
)


def judge(rule: rule_registry.Rule, context: runner.PluginContext) -> list[check_report.Finding]:
    """Return the findings of the build judged against the ledger of the tree of the context (the verdict).

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read
    """
    return counted.judge(SPEC, rule, fixtures.context_of(context))


def prepare(context: runner.PluginContext) -> None:
    """Start the reads of the fixtures in a child, before the first rule of a run."""
    fixtures.context_of(context).start()


def finish(context: runner.PluginContext) -> None:
    """End the child of prepare() when no rule took its answer."""
    fixtures.context_of(context).stop()


def run(rule: rule_registry.Rule, context: runner.PluginContext, warnings_dir: Path | None) -> int:
    """Run the rule on the build of the context, judge its counts against the ledger, and write the findings.

    Returns:
        0 with no error, 1 with an error, SKIPPED when the rule does not apply
    """
    return counted.run(SPEC, rule, fixtures.context_of(context), warnings_dir)


def counts(_rule: rule_registry.Rule, context: runner.PluginContext) -> Mapping[rule_ledger.Key, int]:
    """Return the counts of the build of the context with the census of its fixtures, as the write counts them.

    Raises:
        NotApplicable: If the rule does not apply to the build
        BuildError: If the build cannot be read, or an object of the build has a problem
    """
    return counted.build_counts(SPEC, fixtures.context_of(context))


def units(context: runner.PluginContext) -> int:
    """Return the number of the objects and of the fixtures that the counts of a context come from."""
    return fixtures.context_of(context).read_units()


def write(rule: rule_registry.Rule, request: runner.WriteRequest) -> int:
    """Write the counts of the builds of the request (write the ledger).

    A write of more than one build is a reduce, and it refuses builds with no fixture run (no fixture run of the
    fixtures module).

    Returns:
        0 when the ledger is written.  1 when an object has a problem, a count increased, an input cannot be read or
        the reduce has no fixture run.  SKIPPED when the rule does not apply to a build
    """
    refusal = "" if request.is_partial else fixtures.reduce_refusal(request.root, request.builds)
    if refusal:
        check_report.write_line(f"{RULE}: the ledger is not written: {refusal}", is_error=True)
        return 1
    return counted.write(SPEC, rule, request)
