"""admit — write the rows of the opt-out regions of a path into the ledger of the rule quarantine, for review.

usage: guard admit --rule quarantine --build-dir DIR [--target TARGET]... --path PATH... --reason TEXT [--root DIR]

Purpose
    A change that adds an opt-out region, or that lets a region cover more,
    raises a row of the kind region or opted-out of the ledger of the rule
    quarantine (assay.guard.engines.plugin.quarantine).  The agent of the
    change writes such a row with this command, with a reason, and the
    coordinator reviews it at the land.  `guard write --admit` writes each
    admitted kind of the whole ledger, and this command writes less.

The read
    The command reads the findings of the build under the paths only, with
    the partial read of assay.guard.engines.plugin.runner.  So a build that
    made only the targets of the paths reads.  A header under a path that
    only units outside the paths include gives no count here, so its row
    does not rise, and the gate refuses it later.

The write
    The command writes only the rows of the kinds region and opted-out of a
    directory under a path whose count rises or is new.  A new row gets the
    reason of --reason.  A row that rises keeps its reason, and the reason
    of --reason joins it.  Each other row of the ledger stays as it is.

Refusals
    The command writes nothing, and it exits 1, for each of these:
      * a reason that is empty or has fewer than MIN_WORDS words.  The
        reason tells what crosses the boundary and why.
      * a count of a different kind under a path that rises: a finding
        outside an opted-out region, which no row admits.  Remove it.
      * a row whose entity is no key CLASS[tag] of a region, with a class of
        REGION_CLASSES of assay.core.ruletable (is_region_key()).  The
        plugin refuses such a region, so this is a confidence check.
    A path with no rise writes nothing, and it exits 0.

Output
    The command prints one line for each written row, for review: "+ ROW"
    for a new row, and "~ DIRECTORY | KIND | OLD -> NEW | ENTITY | REASON"
    for a row that rises.  The landing gate names each such row of a request
    again (the admitted rows of assay.loop.land).

`guard selftest tests.guard.test_admit` does a test of the module.
"""

import argparse
from collections.abc import Callable, Collection, Mapping
from dataclasses import replace
from pathlib import Path

from assay.core import kinds as plugin_kinds
from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.core import ruletable
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT
from assay.guard.engines.plugin import counted, quarantine
from assay.guard.engines.plugin import runner as plugin_runner
from assay.readers import census as build_census

# The rule of the command, its kinds of a row, and the fewest words of a reason.
RULE_ID = quarantine.RULE
ADMITTED_KINDS = frozenset((quarantine.OPTED_OUT, quarantine.REGION))
MIN_WORDS = 8
PROGRAM = "guard admit"


class AdmitError(Exception):
    """The command refuses its call, with the reason (the refusals)."""


def reason_problem(reason: str) -> str:
    """Return why a reason is refused, or "" for a reason of at least MIN_WORDS words."""
    count = len(reason.split())
    if count < MIN_WORDS:
        return (
            f"the reason has {count} words, and it needs at least {MIN_WORDS}: tell what crosses the boundary and "
            "why the code needs the region"
        )
    return ""


def is_under(path: str, paths: Collection[str]) -> bool:
    """Tell if the directory of a row is one of the paths or under one, with or with no '/' at the end of a path."""
    return build_census.is_within(path.rstrip("/"), [item.rstrip("/") for item in paths])


def class_problem(key: rule_ledger.Key) -> str:
    """Return why the entity of a row is no key of a region with a class of REGION_CLASSES, or "".

    A key is CLASS[tag], or CLASS[tag](KIND, KIND) with kinds that a region covers only by name, in the order of
    their texts.  The key of a row of the kind opted-out has at most one such kind (the named kinds of
    assay.guard.engines.plugin.quarantine).
    """
    base, names = quarantine.base_key(key.entity), quarantine.names_in(key.entity)
    is_named = (
        set(names) <= plugin_kinds.tree_table().named_kinds()
        and list(names) == sorted(set(names))
        and (key.kind != quarantine.OPTED_OUT or len(names) <= 1)
        and key.entity == base + (f"({', '.join(names)})" if names else "")
    )
    if ruletable.is_region_key(base) and is_named:
        return ""
    return (
        f"the row {key.path} | {key.kind} names the region {key.entity!r}, which is no key CLASS[tag] or "
        f"CLASS[tag](KIND) of a region with a class of {', '.join(ruletable.REGION_CLASSES)}"
    )


def rises_of(
    ledger: rule_ledger.Ledger, counts: Mapping[rule_ledger.Key, int], paths: Collection[str]
) -> tuple[dict[rule_ledger.Key, int], list[str]]:
    """Return the count of each admitted key under the paths that rises or is new, and each refusal (the write).

    Complexity: linear in the counts.
    """
    expected = ledger.expected()
    admitted: dict[rule_ledger.Key, int] = {}
    refusals: list[str] = []
    for key, count in sorted(counts.items(), key=lambda item: (item[0].path, item[0].kind, item[0].entity)):
        if not is_under(key.path, paths) or count <= expected.get(key, 0):
            continue
        if key.kind not in ADMITTED_KINDS:
            refusals.append(
                f"{key.path} has {count} findings of {rule_ledger.described(key)}, more than its row "
                f"{expected.get(key, 0)}: a finding outside an opted-out region, which no row admits.  Remove it"
            )
            continue
        problem = class_problem(key)
        if problem:
            refusals.append(problem)
            continue
        admitted[key] = count
    return admitted, refusals


def admitted_ledger(
    ledger: rule_ledger.Ledger, admitted: Mapping[rule_ledger.Key, int], reason: str
) -> rule_ledger.Ledger:
    """Return the ledger with each admitted count, and each other row as it is (the write).

    A new row gets the reason.  A row that rises keeps its reason, and the reason joins it.
    """
    base = dict(ledger.base)
    for key, count in admitted.items():
        old = base.get(key)
        kept = old.reason if old is not None and old.reason not in ("", "-") else ""
        base[key] = rule_ledger.Entry(key, count, rule_ledger.joined_reason(kept, reason))
    return rule_ledger.needed_reasons(replace(ledger, base=base))


def diff_lines(
    before: rule_ledger.Ledger, after: rule_ledger.Ledger, admitted: Collection[rule_ledger.Key]
) -> list[str]:
    """Return one line for each written row: "+" for a new row, "~" for a row that rises, with its old count."""
    lines: list[str] = []
    for key in sorted(admitted, key=lambda item: (item.path, item.kind, item.entity)):
        entry = after.base[key]
        old = before.base.get(key)
        if old is None:
            lines.append(f"+ {key.path} | {key.kind} | {entry.value} | {key.entity} | {entry.reason}")
        else:
            lines.append(f"~ {key.path} | {key.kind} | {old.value} -> {entry.value} | {key.entity} | {entry.reason}")
    return lines


def counts_under(
    root: Path, build_dir: Path, targets: tuple[str, ...], paths: tuple[str, ...]
) -> Mapping[rule_ledger.Key, int]:
    """Return the counts of the rule quarantine of a build under the paths, with the partial read (the read).

    Raises:
        AdmitError: If the rule does not apply to the build, or the build cannot be read
    """
    request = plugin_runner.WriteRequest(
        root, build_dir, rule_ledger.WriteMode.ADMIT, None, (), paths, ((build_dir, targets),) if targets else ()
    )

    def context_of(context_root: Path, build: Path | None) -> plugin_runner.PluginContext:
        """Return the context of the fixtures of the rule, with the paths of the partial read."""
        context = quarantine.SPEC.context_of(context_root, build)
        context.paths = paths
        return context

    def build_counts(context: plugin_runner.PluginContext) -> Mapping[rule_ledger.Key, int]:
        """Return the counts of one build."""
        return counted.build_counts(quarantine.SPEC, context)

    found = plugin_runner.counts_of_builds(RULE_ID, request, build_counts, context_of)
    if isinstance(found, int):
        raise AdmitError(f"the build {build_dir} gives no counts of the rule {RULE_ID} under {' '.join(paths)}")
    return found.counts[0]


def admit(
    root: Path,
    build_dir: Path,
    targets: tuple[str, ...],
    paths: tuple[str, ...],
    reason: str,
    counts: Callable[[], Mapping[rule_ledger.Key, int]] | None = None,
) -> list[str]:
    """Write the admitted rows of the paths into the ledger, and return the lines of the diff (the write).

    `counts` gives the counts under the paths, or None for the counts of the build (counts_under()).

    Raises:
        AdmitError: If the call is refused (the refusals)
    """
    problem = reason_problem(reason)
    if problem:
        raise AdmitError(problem)
    registry, problems = rule_registry.examine((root / rule_registry.REGISTRY_PATH).read_text(encoding="utf-8"))
    rule = registry.rules.get(RULE_ID)
    if problems or rule is None:
        raise AdmitError(f"the registry of {root} gives no rule {RULE_ID}")
    try:
        ledger = rule_ledger.read(rule, root)
    except (OSError, rows_grammar.RowsError, rule_ledger.LedgerError) as error:
        raise AdmitError(f"the ledger of {RULE_ID} does not read: {error}") from None
    found = counts() if counts is not None else counts_under(root, build_dir, targets, paths)
    admitted, refusals = rises_of(ledger, found, paths)
    if refusals:
        raise AdmitError(f"{len(refusals)} counts cannot be admitted: {'; '.join(refusals)}")
    if not admitted:
        return []
    written = admitted_ledger(ledger, admitted, reason)
    rule_ledger.store(written, root)
    return diff_lines(ledger, written, admitted)


def main(argv: list[str]) -> int:
    """Admit the rows of the opt-out regions of the paths, and print the diff (the usage)."""
    parser = argparse.ArgumentParser(prog=PROGRAM, description="admit the rows of the opt-out regions of a path")
    parser.add_argument("--rule", required=True)
    parser.add_argument("--build-dir", required=True, type=Path)
    parser.add_argument("--target", dest="targets", action="append", default=[])
    parser.add_argument("--path", dest="paths", action="append", required=True)
    parser.add_argument("--reason", required=True)
    parser.add_argument("--root", type=Path, default=REPO_ROOT)
    options = parser.parse_args(argv)
    if options.rule != RULE_ID:
        check_report.write_line(f"{PROGRAM}: the command admits only rows of the rule {RULE_ID}", is_error=True)
        return ExitCode.USAGE
    root = options.root.resolve()
    try:
        lines = admit(root, options.build_dir.resolve(), tuple(options.targets), tuple(options.paths), options.reason)
    except AdmitError as problem:
        check_report.write_line(f"{PROGRAM}: the ledger is not written: {problem}", is_error=True)
        return ExitCode.FINDINGS
    if not lines:
        check_report.write_line(f"{PROGRAM}: no row of an opt-out region under {' '.join(options.paths)} rises")
        return ExitCode.OK
    for line in lines:
        print(line)
    check_report.write_line(
        f"{PROGRAM}: wrote {len(lines)} rows of {rule_ledger.shown_path(RULE_ID)} for review.  Commit the ledger with "
        "the change, and the landing gate names each row for the coordinator"
    )
    return ExitCode.OK
