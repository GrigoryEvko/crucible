"""derived-files — each target of `loop derive` gives the bytes that the tree holds.

Targets
    A target of `loop derive` writes a file of the tree from other files.  The
    rule reads the findings of the function drift() of each target, and it
    gives them as its own findings:
        witness-fixtures  the negative fixtures of the witness rows and their
                          manifest (assay.loop.derive.witness_fixtures)
        header-costs      the kind of each heavy and light row of the rule
                          table (assay.loop.derive.header_costs)
        walk-units        test/layer/walk-checks.txt, the check files that the
                          walk units compile a second time, from the parse
                          trees of include/ and test/layer/checks/
                          (assay.loop.derive.walk_units)
        header-lists      test/layer/walk-headers.cmake and
                          test/permission-row-headers.cmake, the header lists
                          of CMake, from the parse trees of include/
                          (assay.loop.derive.header_lists)
        mint-inventory    misc/mint-inventory.md, from the mint records of the
                          quarantine plugin in the objects of a build
                          (assay.loop.derive.mint_inventory)
        row-hashes        utils/tools/row_hash_golden.txt, the output of the
                          program dump_row_hashes of a build
                          (assay.loop.derive.row_hashes)
    The targets aten-ops and session-oracle read inputs that are not in the
    tree, and their own checks hold them.

Parse trees
    The targets walk-units and header-lists read the parse trees of one
    context of the engine tsast (assay.guard.engines.tsast.runner).  The
    context keeps each tree, so the two targets load each tree one time.
    Each target gives an error for each file that the kit cannot parse.
    With no pinned parse kit, the rule and its witness do not apply
    (applies()).

Build
    The targets mint-inventory and row-hashes read the build of --build-dir:
    the records of its objects, and the output of its program
    dump_row_hashes.  Each of the two runs in a process of its own beside
    the other targets, because no target reads the result of another.  With no
    build directory, or with a build that does not apply, the run does not
    compare such a target, and it gives no finding for it.  The run writes one
    plain line that names each target that it did not compare, with the
    reason.  It compares the other targets.  A build for a machine other than
    x86_64 does not apply to the golden (assay.loop.derive.row_hashes, the
    machine).

Plants
    The control control-agree holds a rule table with a witness row and the
    heavy and light rows.  It also holds a registry, the header of the
    witness row, its fixture and the manifest.  It also holds the list of the
    walk units and the two header lists, with no row and no header.  The copy
    of each other plant starts with that tree, and the files of the plant go
    over it (runner.copy_overlay()).  A plant has no build.  The plants hold
    the targets witness-fixtures, header-costs, walk-units and header-lists.
    A copy cannot remove a file of the base.  Thus the tests of the modules
    walk_units and header_lists hold a tree with no list and a tree with no
    fragment.  The test of the module mint_inventory compares the inventory
    with a planted census.  The test of the module row_hashes compares the
    golden with the output of a planted program.

Complexity: linear in the rows of the rule table, the fixtures, the mint records and the lines of the golden.  The
parse trees add the cost of the analysis of the walk units (assay.loop.derive.walk_units).
"""

import multiprocessing
import threading
from collections.abc import Callable
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.core import ruletable
from assay.guard.engines.meta.runner import MetaContext, NotApplicable, copy_overlay
from assay.guard.engines.plugin import runner as plugin_runner
from assay.guard.engines.tsast.runner import TsastContext
from assay.loop.derive import header_costs, header_lists, mint_inventory, row_hashes, walk_units, witness_fixtures
from assay.readers import tsast

RULE = "derived-files"
# The control that gives the first tree of each plant (the plants).
BASE = "control-agree"


def applies() -> None:
    """Return when the pinned parse kit is installed (the parse trees).  The witness runs no plant without it.

    Raises:
        NotApplicable: If the pinned parse kit is not installed
    """
    try:
        tsast.kit_dir()
    except tsast.KitMissing as problem:
        raise NotApplicable(f"the parse kit is not installed: {problem}") from None


def plant_context(plant: Path, scratch: Path) -> MetaContext:
    """Copy the tree of the base control and then the files of a plant to a throwaway repository (the plants)."""
    return copy_overlay(plant, scratch, BASE)


def witness_part(context: MetaContext) -> list[check_report.Finding]:
    """Return the findings of the target witness-fixtures, or one error when its rule table cannot be read."""
    try:
        return witness_fixtures.drift(context.root)
    except (ruletable.TableError, OSError) as problem:
        message = f"the witness rows cannot be read: {problem}"
        return [check_report.Finding("error", witness_fixtures.TABLE.as_posix(), 0, RULE, message)]


def header_part(context: MetaContext) -> list[check_report.Finding]:
    """Return the findings of the target header-costs, or one error when its rows or the registry cannot be read."""
    try:
        return header_costs.drift(context.root)
    except (header_costs.CostError, OSError, rows_grammar.RowsError) as problem:
        message = f"the heavy and light rows cannot be read: {problem}"
        return [check_report.Finding("error", header_costs.TABLE.as_posix(), 0, RULE, message)]


def tree_part(context: MetaContext) -> list[check_report.Finding]:
    """Return the findings of the targets walk-units and header-lists, which read the parse trees (the parse trees).

    Raises:
        NotApplicable: If the pinned parse kit is not installed
    """
    applies()
    trees = TsastContext(context.root, context.build_dir, keep=True)
    return [*walk_units.drift(trees), *header_lists.drift(trees)]


# The result of a target that reads a build: its findings, or the reason why the run did not compare it (the build).
BuildPart = tuple[list[check_report.Finding], str | None]


def inventory_part(context: MetaContext) -> BuildPart:
    """Return the findings of the target mint-inventory, or the reason why the build does not apply (the build)."""
    if context.build_dir is None:
        return [], "it needs the mint records of a build, and the call gives no --build-dir"
    try:
        return mint_inventory.drift(plugin_runner.PluginContext(context.root, context.build_dir)), None
    except plugin_runner.NotApplicable as problem:
        return [], str(problem)
    except mint_inventory.InventoryError as problem:
        message = f"the inventory cannot be made: {problem}"
        return [check_report.Finding("error", mint_inventory.INVENTORY, 0, RULE, message)], None


def golden_part(context: MetaContext) -> BuildPart:
    """Return the findings of the target row-hashes, or the reason why the build does not apply (the build)."""
    if context.build_dir is None:
        return [], "it needs the program dump_row_hashes of a build, and the call gives no --build-dir"
    try:
        return row_hashes.drift(context.root, context.build_dir), None
    except plugin_runner.NotApplicable as problem:
        return [], str(problem)
    except row_hashes.GoldenError as problem:
        message = f"the golden cannot be compared: {problem}"
        return [check_report.Finding("error", row_hashes.GOLDEN, 0, RULE, message)], None


def skipped_line(skipped: dict[str, str]) -> str:
    """Return the one plain line that names each target that the run did not compare, with its reason (the build)."""
    named = " and ".join(skipped)
    reasons = "  ".join(f"{target}: {reason}." for target, reason in skipped.items())
    noun = "target" if len(skipped) == 1 else "targets"
    return f"{RULE}: the run did not compare the {noun} {named}.  {reasons}"


# Each target that reads a build, and its part (the build).
BUILD_PARTS: dict[str, Callable[[MetaContext], BuildPart]] = {
    "mint-inventory": inventory_part,
    "row-hashes": golden_part,
}


def source_parts(context: MetaContext) -> list[check_report.Finding]:
    """Return the findings of the targets that read no build.

    Raises:
        NotApplicable: If the pinned parse kit is not installed (the parse trees)
    """
    return [*tree_part(context), *witness_part(context), *header_part(context)]


def findings(context: MetaContext) -> list[check_report.Finding]:
    """Give the findings of each target of the targets, and one plain line for the targets that it did not compare.

    With a build, each part of BUILD_PARTS runs in a process of its own beside the other targets.  A process with more
    than one thread cannot fork without a risk, so it runs each part itself.

    Raises:
        NotApplicable: If the pinned parse kit is not installed (the parse trees)
    """
    applies()
    if context.build_dir is None or threading.active_count() > 1:
        found = source_parts(context)
        results = [part(context) for part in BUILD_PARTS.values()]
    else:
        with ProcessPoolExecutor(len(BUILD_PARTS), mp_context=multiprocessing.get_context("fork")) as pool:
            running = [pool.submit(part, context) for part in BUILD_PARTS.values()]
            found = source_parts(context)
            results = [item.result() for item in running]
    skipped: dict[str, str] = {}
    for target, (part_found, reason) in zip(BUILD_PARTS, results, strict=True):
        found += part_found
        if reason is not None:
            skipped[target] = reason
    if skipped:
        check_report.write_line(skipped_line(skipped))
    return found
