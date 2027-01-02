"""guard write — write the ledger of one rule through assay.core.ledger, with the checks of its policy.

usage: guard write --rule ID [--raise | --admit] [--reason TEXT] [--root DIR] [--build-dir DIR [--target TARGET]...]...
                   [--path PATH]... [--counts FILE]... [--counts-out DIR] [--checked-counts] [--written-since FILE]
                   [--renames FILE]
       guard write --rule ID --row ITEM... [--kind KIND] --reason TEXT [--root DIR]
       guard write --rule ID --row ITEM... [--kind KIND] --lower --reason TEXT [--root DIR] --build-dir DIR...
       guard write --rule ID --row ITEM... --reason TEXT [--root DIR] --build-dir DIR
       guard write --rule ID [ARG]...      a rule with a legacy module

A rule with a module of its own: the command runs the rule and writes its
ledger in the mode of the call (assay.core.ledger, the write).  The default
mode lowers each count, removes each row that admits nothing, and refuses a
new finding.  A write from one build (see the builds below) lowers no row.  --raise
also writes a count above its row: use it only when the rule changed what it
reports, and give the reason in the commit.
--admit also writes a row for each new finding, with the reason of --reason.
A rule of the policy max or baseline judges its ledger itself, so its module
writes the ledger: the function written(context, ledger, reason) of the module
gives the new ledger, and --reason gives the reason of a changed row.  A held
rule of such a policy has no module of its own.  The command then calls
written() of assay.guard.engines.buildsys.held (the write of that module).

The module of a rule can name kinds in REFUSED_KINDS, and no row admits a
finding of such a kind (assay.guard.engines.meta.runner, the refused kinds).
The command refuses each such finding in each mode.

A module of a rule with more than one part can give the function
unread_parts(context): the parts of the rule that do not apply to the
context, such as a part that reads a build in a call with no --build-dir.
The command then refuses the write, because the write would remove the rows
of those parts (assay.guard.engines.meta.registry, the build).

--path names paths of the rows of the ledger.  The command then writes only
the rows of those paths, and it keeps each other row (the paths of
assay.core.ledger).  It applies to a rule of the engine build, meta, tsast or
plugin with the policy count or admit.  A plugin rule whose module writes its
ledger itself refuses it.  With --reason and no mode, each row of those paths
that the write keeps gets the reason, and its count does not change.  A row
that must stay then tells why, and a stale reason gets a correct one.

--row names one row of the ledger for each item: by its path, by its
entity, or by both as "PATH | ENTITY".  --kind narrows the rows to one
kind.  The command then writes the reason of --reason into each named row,
and it changes no value and no other row (the reason of a row of
assay.core.ledger).  It reads no build, so it takes no --build-dir, no mode
and no --path, and it applies to each rule with a ledger, also of the
policy max.  An item that names no row, and an item that names more than
one row, are refused, and the ledger stays.  This write corrects the reason
of a row whose value holds, so no change of a ledger needs a hand edit.

--lower with --row lowers each named row of a rule of the module
assay.guard.engines.buildsys.cost_budgets to the largest measure of its
item over the builds of --build-dir, with the reason of --reason (the lower
of that module).  The builds must be one build of each configuration of
objects of the landing gate (lower_refusal()), so the row holds the largest
value that the gate measures.  The write takes no mode and no --path.  The
landing gate makes this write for `loop land --lower` (the lower of a budget
of assay.loop.gate).

--row with one --build-dir and --reason, and with no mode, no --path and no
--kind, is the write of a rule of KEYED_RULES of assay.core.budget, such as
step-memory, from that build, with the copy of that module: each named item
of the build above its limit that only a row of each build keeps gets a row
of the configuration of the build, and the row of each build stays.  Each
named item must get such a row, else the write refuses the call, and the
ledger stays (write_copied()).

A rule whose module gives the function raised(context, ledger, items,
reason) takes the same call for the raise of its rows, such as alloc-memory.
The module changes only the named rows, and it gives the form of an item
(assay.guard.engines.buildsys.cell_budgets, the raise of a named row).

A rule of the policy none has no ledger.  Its module can write a data file
from a build.  Then the function refresh(context) of the module writes the
file again, and the command prints the line that the function returns.  The
list test/layer/header-constexpr-ops.txt of the rule header-constexpr-ops is
such a file.

Builds
    A rule of the engine plugin writes through
    assay.guard.engines.plugin.runner, and a rule of the engine elf through
    the function write(rule, request) of its module
    (assay.guard.engines.elf.runner).  Each such write reads the builds of
    --build-dir.

    One --build-dir gives the counts of one build, and the write lowers no
    row (the write of assay.core.ledger).  More than one --build-dir is a
    reduce (the reduce of assay.core.ledger).  The builds must be one build
    of each configuration of the landing gate that checks the rule
    (assay.loop.gate, the counted rules).  --counts FILE gives the counts of
    one more build of a plugin rule from its counts file, which `guard check
    --counts-out DIR` writes (assay.guard.counts_file).  Such a file counts
    as the build of its configuration in a reduce, and the write does not
    read that build.  A row of a unit that only such a configuration
    compiles keeps its value, as a row of a build that the write does not
    read does.  --counts-out DIR writes the counts file of each build that
    the write reads, with its targets, into DIR/CONFIGURATION/RULE.json,
    for a plugin rule with no --path.  The vessel build of the landing gate
    gives the counts of the vessel targets.  The landing gate keeps these
    files, and the reduce of a later round reads them with --counts.
    With --checked-counts, the write takes the counts that the test
    guard_plugin wrote into a build, and it reads no object of that build
    (the checked counts of the runner).  Give it only when no build ran
    since that test, as the landing gate does.
    --written-since FILE gives the ledger of the base of a change to a
    reduce of a plugin rule.  The reduce then refuses each row that the
    change writes and that no build and no counts file gives, such as an
    admit of an entity that is not there (the written rows of the runner).
    A missing FILE is an empty ledger.  --renames FILE gives a table of
    rows 'PATH | KIND | NEW ENTITY | OLD ENTITY' to a write of a plugin
    rule, such as a region of the rule quarantine whose entity became a
    tag (read_renames()).  A row that a build of the write measures keeps
    its count, and a new such row takes the reason of its old row.  A row
    that the write keeps because no build read its units moves to its new
    key with its count and reason.  When such a row splits, each new row
    gets the count of its table row, ' | COUNT | NOTE', or the old count as a
    bound, with a note (the renames of the runner).  A rule of
    VESSEL_COUNTED_RULES of
    the gate also takes the vessel build.  The write then lowers each row to
    the largest count over the builds.  A row of a path with a unit that a
    configured build of the presets lists and no build of the target all in
    the write lists keeps its value, so a reduce with no vessel build, or
    with a vessel build of named targets, keeps the rows of vessel/torch
    (known_builds(), the unread units of assay.guard.engines.plugin.runner).
    A rule of the engine elf with one set keeps the rows of a group whose
    units only a build that the write did not read lists (kept_rows of
    assay.guard.engines.elf.artifacts).  The landing gate makes this write.
    The command exits 77 when the rule does not apply to a build.

    --target names a target of the --build-dir before it, for a build that
    made only some targets, such as the vessel build.  The write then reads
    the objects of those targets in that build, and each other build reads
    the target all (the targets of the runner).  Only a rule of the engine
    plugin takes it.

A rule with a legacy module: the command calls the module with the words of
its mode, then --write, then each ARG, as `guard check --rule ID --write`
does.
"""

import argparse
import sys
from collections.abc import Sequence
from pathlib import Path

from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import rows as rows_grammar
from assay.core.paths import REPO_ROOT
from assay.guard import check, counts_file

# The name is only for a type, and the command imports the module of the rules of a budget only for a lower.
TYPE_CHECKING = False
if TYPE_CHECKING:
    from assay.guard.engines.buildsys.cost_budgets import LowerRequest

# The policies with rows that --path can divide by their path, and the engines that write the ledger in the runner.
PARTIAL_POLICIES = (rule_registry.Policy.COUNT, rule_registry.Policy.ADMIT)
OWN_WRITE_ENGINES = (rule_registry.Engine.PLUGIN, rule_registry.Engine.ELF)
# The policies of a rule that judges its ledger itself.  The module of such a rule writes the ledger.
JUDGED_POLICIES = (rule_registry.Policy.MAX, rule_registry.Policy.BASELINE)
# The rules of COUNTED_RULES of assay.guard.engines.buildsys.parse_builds whose reduce can also come with no parse
# build.  The gate of a landing runs the code of main, so it gives no parse build for a rule that main does not count in
# one.
LATE_PARSE_RULES = ("owners",)
# The cells of a row of a table of renames: the path, the kind, the new entity and the old entity, and then the count
# and the note of a split, which a row can leave out (the renames).
RENAME_CELLS = (4, 6)


class BuildTarget(argparse.Action):
    """The action of --target: it binds the target to the --build-dir before it (the targets of a build).

    The value of the option is a mapping from the position of a build in the --build-dir list to its targets.  Each
    other build reads the target all.
    """

    def __call__(
        self,
        parser: argparse.ArgumentParser,
        namespace: argparse.Namespace,
        values: str | Sequence[object] | None,
        option_string: str | None = None,
    ) -> None:
        """Add the target to the targets of the last --build-dir of the call, or refuse a target before each build."""
        builds = getattr(namespace, "build_dirs", None) or []
        if not builds:
            parser.error("--target names a target of the --build-dir before it, and no --build-dir comes before it")
        if not isinstance(values, str):
            parser.error("--target takes one target name")
        bound: dict[int, tuple[str, ...]] = dict(getattr(namespace, self.dest, None) or {})
        position = len(builds) - 1
        bound[position] = (*bound.get(position, ()), values)
        setattr(namespace, self.dest, bound)


def reduce_refusal(rule_id: str, root: Path, builds: Sequence[Path], stored: Sequence[str] = ()) -> str:
    """Return the reason that the builds of a reduce are not one build of each configuration of the gate, or "".

    The configurations are those of the landing gate that check the rule (the builds).  `stored` names the
    configuration of each counts file of the reduce, which counts as a build of that configuration (the stored
    counts).  Complexity: one read of the build kind and the CMake cache of each build, and one read of the presets of
    the tree.
    """
    from assay.core import configuration as build_config
    from assay.loop import gate

    names: list[str] = list(stored)
    for build in builds:
        try:
            names.append(build_config.read_configuration(build).name)
        except build_config.ConfigurationError as problem:
            return str(problem)
    try:
        checking = [item for item in gate.configurations(root) if gate.is_checked(item, rule_id)]
        vessel = gate.vessel_configuration(root)
    except gate.GateError as problem:
        return str(problem)
    required = sorted(item.configuration_name for item in checking)
    accepted = [required]
    if rule_id in LATE_PARSE_RULES:
        accepted.append(sorted(item.configuration_name for item in checking if not item.is_parse))
    # The vessel build of a rule of VESSEL_COUNTED_RULES joins the reduce when the gate built the vessel.  A reduce
    # with no vessel build keeps each row of a unit that only the vessel compiles (the unread units of the runner).
    if vessel is not None and rule_id in gate.VESSEL_COUNTED_RULES:
        accepted += [sorted([*names_of_gate, vessel.configuration_name]) for names_of_gate in accepted]
    if sorted(names) not in accepted:
        return (
            f"a write with more than one --build-dir lowers the rows, and it takes one build of each configuration of "
            f"the landing gate that checks the rule: {', '.join(required)}, with the vessel build or with none for a "
            f"rule of the vessel.  The builds have the configurations {', '.join(sorted(names))}"
        )
    return ""


def read_renames(path: Path) -> tuple[rule_ledger.Rename, ...]:
    """Read a table of renames: one row for each renamed key (the renames).

    A row is 'PATH | KIND | NEW ENTITY | OLD ENTITY', or 'PATH | KIND | NEW ENTITY | OLD ENTITY | COUNT | NOTE' with
    the count of the new row of a kept row that splits, or '-' for none, and a note that joins its reason.  A blank
    line and a line that starts with '#' are no row.  Complexity: linear in the lines.

    Raises:
        OSError: If the file cannot be read
        ValueError: If a row has not four or six cells, has a count that is not a number, or names one new key two
            times
    """
    renames: dict[rule_ledger.Key, rule_ledger.Rename] = {}
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), start=1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        cells = [cell.strip() for cell in line.split(" | ")]
        if len(cells) not in RENAME_CELLS or not all(cells):
            raise ValueError(
                f"{path}:{number}: a row is 'PATH | KIND | NEW ENTITY | OLD ENTITY', with or with no ' | COUNT | NOTE'"
            )
        count_text, note = (cells[4], cells[5]) if len(cells) == max(RENAME_CELLS) else ("-", "")
        if count_text != "-" and not count_text.isdigit():
            raise ValueError(f"{path}:{number}: the count {count_text!r} is no number and no '-'")
        new = rule_ledger.Key(cells[0], cells[1], cells[2])
        if new in renames:
            raise ValueError(f"{path}:{number}: the new key {cells[0]} | {cells[1]} | {cells[2]} has a second row")
        count = None if count_text == "-" else int(count_text)
        renames[new] = rule_ledger.Rename(new, rule_ledger.Key(cells[0], cells[1], cells[3]), count, note)
    return tuple(renames[key] for key in sorted(renames))


def known_builds(root: Path) -> tuple[Path, ...]:
    """Return each configured build of the presets of the landing gate and of the vessel preset of a tree.

    A configured build holds a compile database.  A reduce must read each unit that these builds list to lower the
    row of its path (the unread units of assay.guard.engines.plugin.runner).  A tree whose presets do not read gives
    no build.  Complexity: one read of the presets file, and one test of a file for each preset.
    """
    from assay.loop import gate
    from assay.readers import compdb

    try:
        vessel = gate.vessel_configuration(root)
        presets = (*gate.configurations(root), *((vessel,) if vessel is not None else ()))
    except gate.GateError:
        return ()
    builds = ((root / item.build).resolve() for item in presets)
    return tuple(build for build in builds if compdb.database_file(build).is_file())


def lower_refusal(root: Path, builds: Sequence[Path]) -> str:
    """Return the reason that the builds of a lower are not one build of each configuration of objects of the gate, or "".

    A parse configuration builds no object, so it measures no item of a rule of a budget.  Complexity: one read of the
    build kind and the CMake cache of each build, and one read of the presets of the tree.
    """
    from assay.core import configuration as build_config
    from assay.loop import gate

    names: list[str] = []
    for build in builds:
        try:
            names.append(build_config.read_configuration(build).name)
        except build_config.ConfigurationError as problem:
            return str(problem)
    try:
        required = sorted(item.configuration_name for item in gate.configurations(root) if not item.is_parse)
    except gate.GateError as problem:
        return str(problem)
    if sorted(names) != required:
        return (
            f"a lower writes the largest measure that the landing gate gives, so it takes one build of each "
            f"configuration of objects of the gate: {', '.join(required)}.  The builds have the configurations "
            f"{', '.join(sorted(names))}.  `loop land --lower RULE ITEM --lower-reason TEXT` makes the gate write it"
        )
    return ""


def write_lowered(rule: rule_registry.Rule, root: Path, builds: Sequence[Path], request: LowerRequest) -> int:
    """Lower each row that the request names to the largest measure of its item over the builds (the lower).

    Returns:
        0 when the ledger is written, 1 when the lower is refused, 2 for a rule with no lower or builds that do not
        apply
    """
    from assay.guard.engines.buildsys import cost_budgets
    from assay.guard.engines.buildsys import runner as build_runner

    if rule.id not in cost_budgets.RULES:
        check_report.write_line(
            f"guard write: --lower applies to the rules {', '.join(sorted(cost_budgets.RULES))}, not to {rule.id}",
            is_error=True,
        )
        return 2
    refusal = lower_refusal(root, builds)
    if refusal:
        check_report.write_line(f"guard write: the ledger of {rule.id} is not written: {refusal}", is_error=True)
        return 2
    contexts: list[build_runner.BuildContext] = []
    for build in builds:
        context = build_runner.BuildContext(root, build)
        context.rule = rule
        contexts.append(context)
    try:
        written, lines = cost_budgets.lowered_ledger(rule.id, contexts, rule_ledger.read(rule, root), request)
    except (rule_ledger.LedgerError, rows_grammar.RowsError) as problem:
        print(f"guard write: the ledger of {rule.id} is not written: {problem}", file=sys.stderr)
        return 1
    changed = rule_ledger.store(written, root)
    for line in lines:
        print(f"guard write: the lower of {rule.id}: {line}")
    print(
        f"guard write: {rule_ledger.shown_path(rule.id)} holds {len(written.base)} rows"
        + ("" if changed else ", with no change")
    )
    return 0


def write_copied(rule: rule_registry.Rule, root: Path, build: Path, items: Sequence[str], reason: str) -> int:
    """Write the ledger of a rule of KEYED_RULES from a build, with a row of its configuration for each named item.

    The copy of assay.core.budget gives the rows.  Complexity: one write of the rule, and linear in the rows times the
    items.

    Returns:
        0 when the ledger is written, 1 when a named item gets no row of the configuration or the write fails, 2 for a
        rule that is not keyed or a build that does not apply
    """
    from assay.core import budget as cost_budget
    from assay.core import meter as cost_meter
    from assay.guard.engines.buildsys import cost_budgets
    from assay.guard.engines.buildsys import runner as build_runner
    from assay.guard.engines.meta import runner

    if rule.id not in cost_budget.KEYED_RULES:
        check_report.write_line(
            f"guard write: --row with --build-dir writes rows of one configuration, and only the rules "
            f"{', '.join(sorted(cost_budget.KEYED_RULES))} have them, not {rule.id}",
            is_error=True,
        )
        return 2
    context = build_runner.BuildContext(root, build)
    context.rule = rule
    try:
        configuration = cost_budgets.configuration_name(context)
        if not configuration:
            check_report.write_line(
                f"guard write: the build {build} gives no configuration, so no row of one configuration names it",
                is_error=True,
            )
            return 2
        written = cost_budgets.budget_written(rule.id, context, rule_ledger.read(rule, root), reason, frozenset(items))
    except runner.NotApplicable as problem:
        print(f"guard write: the rule {rule.id} does not apply: {problem}", file=sys.stderr)
        return 2
    except (rule_ledger.LedgerError, rows_grammar.RowsError) as problem:
        print(f"guard write: the ledger of {rule.id} is not written: {problem}", file=sys.stderr)
        return 1
    configured_items: set[str] = set()
    for key in written.base:
        form = cost_budgets.ledger_forms(rule.id, (key.kind,))[key.kind]
        scope = cost_meter.row_scope(key.path, key.entity, form)
        if scope is not None and scope[1] == configuration:
            configured_items.add(scope[0])
    missing = [item for item in items if item not in configured_items]
    if missing:
        print(
            f"guard write: the ledger of {rule.id} is not written: --row {missing[0]} names no item of the build above "
            f"its limit, so it gets no row of the configuration {configuration}",
            file=sys.stderr,
        )
        return 1
    changed = rule_ledger.store(written, root)
    print(
        f"guard write: {rule_ledger.shown_path(rule.id)} holds {len(written.base)} rows"
        + ("" if changed else ", with no change")
    )
    return 0


def raises_named_rows(rule: rule_registry.Rule) -> bool:
    """Tell if the module of a rule gives raised(), the raise of the rows that a call names."""
    from assay.guard.engines.meta import runner

    return rule.held_by is None and getattr(runner.rule_module(rule), "raised", None) is not None


def write_reasons(rule: rule_registry.Rule, root: Path, request: rule_ledger.RowReason) -> int:
    """Write the reason of each row that the request names into the ledger of a rule (the reason of a row).

    Returns:
        0 when the ledger is written, 1 when the request names no row or gives no reason, 2 for a rule with no ledger
    """
    if rule.policy == rule_registry.Policy.NONE:
        check_report.write_line(f"guard write: the rule {rule.id} has no ledger", is_error=True)
        return 2
    try:
        written = rule_ledger.reasoned(rule_ledger.read(rule, root), request)
    except (rule_ledger.LedgerError, rows_grammar.RowsError) as problem:
        print(f"guard write: the ledger of {rule.id} is not written: {problem}", file=sys.stderr)
        return 1
    changed = rule_ledger.store(written, root)
    print(
        f"guard write: {rule_ledger.shown_path(rule.id)} holds {len(written.base)} rows"
        + ("" if changed else ", with no change")
    )
    return 0


def main(argv: list[str]) -> int:
    """Write the ledger of the rule that the command line names.

    Returns:
        0 when the ledger is written, 1 when the mode refuses a finding, 2 on a usage error
    """
    registry = check.load_registry()
    if registry is None:
        return 2
    if len(argv) >= 2 and argv[0] == "--rule":
        rule = registry.rules.get(argv[1])
        if rule is not None and rule.legacy is not None:
            return check.run_legacy(rule, ["--write", *argv[2:]])
    from assay.core import cli
    from assay.guard.engines.meta import runner

    parser = cli.parser("guard write", "write the ledger of one rule")
    parser.add_argument("--rule", required=True, metavar="ID")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--raise", dest="mode", action="store_const", const=rule_ledger.WriteMode.RAISE)
    modes.add_argument("--admit", dest="mode", action="store_const", const=rule_ledger.WriteMode.ADMIT)
    parser.add_argument("--reason", default=None)
    parser.add_argument("--root", type=Path, default=REPO_ROOT)
    parser.add_argument("--build-dir", dest="build_dirs", type=Path, action="append", default=[], metavar="DIR")
    parser.add_argument("--target", dest="build_targets", action=BuildTarget, default={}, metavar="TARGET")
    parser.add_argument("--path", dest="paths", action="append", default=[], metavar="PATH")
    parser.add_argument("--counts", dest="counts_files", action="append", default=[], type=Path, metavar="FILE")
    parser.add_argument("--counts-out", type=Path, default=None, metavar="DIR")
    parser.add_argument("--checked-counts", dest="has_checked_counts", action="store_true")
    parser.add_argument("--written-since", type=Path, default=None, metavar="FILE")
    parser.add_argument("--renames", type=Path, default=None, metavar="FILE")
    parser.add_argument("--row", dest="rows", action="append", default=[], metavar="ITEM")
    parser.add_argument("--kind", default="", metavar="KIND")
    parser.add_argument("--lower", dest="is_lower", action="store_true")
    options = parser.parse_args(argv)
    requested = registry.rules.get(options.rule)
    is_held_write = requested is not None and requested.held_by is not None and requested.policy in JUDGED_POLICIES
    chosen = [requested] if requested is not None and is_held_write else check.selected(registry, [options.rule], [])
    if isinstance(chosen, str):
        print(f"guard write: {chosen}", file=sys.stderr)
        return 2
    rule = chosen[0]
    if options.is_lower:
        if (
            not options.rows
            or not options.reason
            or not options.build_dirs
            or options.mode is not None
            or options.paths
        ):
            check_report.write_line(
                "guard write: --lower lowers the rows that --row names: give one --row ITEM or more, at most --kind "
                "KIND, --reason TEXT with the reason of the cut, and one --build-dir DIR for each configuration of "
                "objects of the gate, with no mode and no --path",
                is_error=True,
            )
            return 2
        from assay.guard.engines.buildsys import cost_budgets

        lowered = cost_budgets.LowerRequest(tuple(options.rows), options.kind, options.reason)
        return write_lowered(rule, options.root.resolve(), [path.resolve() for path in options.build_dirs], lowered)
    if options.rows and options.build_dirs:
        if (
            not options.reason
            or options.mode is not None
            or options.paths
            or options.kind
            or len(options.build_dirs) > 1
        ):
            check_report.write_line(
                "guard write: --row with --build-dir raises each named row, or it gives each named item of the build a "
                "row of its configuration: give one --row ITEM or more, --reason TEXT and one --build-dir DIR, with no "
                "mode, no --path and no --kind",
                is_error=True,
            )
            return 2
        if not raises_named_rows(rule):
            return write_copied(
                rule, options.root.resolve(), options.build_dirs[0].resolve(), tuple(options.rows), options.reason
            )
    elif options.rows or options.kind:
        if not options.rows or options.mode is not None or options.paths or options.build_dirs:
            check_report.write_line(
                "guard write: --row writes only the reason of the rows that it names: give one --row ITEM or more, "
                "--reason TEXT and at most --kind KIND, with no mode, no --path and no --build-dir",
                is_error=True,
            )
            return 2
        named_rows = rule_ledger.RowReason(tuple(options.rows), options.kind, options.reason or "")
        return write_reasons(rule, options.root.resolve(), named_rows)
    if options.paths and (rule.engine == rule_registry.Engine.ELF or rule.policy not in PARTIAL_POLICIES):
        check_report.write_line(
            "guard write: --path applies only to a rule of the engine build, meta, tsast or plugin with "
            "the policy count or admit",
            is_error=True,
        )
        return 2
    root = options.root.resolve()
    builds = [path.resolve() for path in options.build_dirs]
    build_dir = builds[0] if builds else None
    is_build_write = rule.engine in OWN_WRITE_ENGINES
    if is_build_write and not builds:
        check_report.write_line(
            f"guard write: the rule {rule.id} reads the objects of a build: give --build-dir DIR", is_error=True
        )
        return 2
    stored = [path.resolve() for path in options.counts_files]
    if stored and rule.engine != rule_registry.Engine.PLUGIN:
        check_report.write_line(
            "guard write: --counts applies only to a rule of the engine plugin, whose check writes a counts file",
            is_error=True,
        )
        return 2
    counts_out = options.counts_out.resolve() if options.counts_out is not None else None
    if counts_out is not None and (rule.engine != rule_registry.Engine.PLUGIN or options.paths or not builds):
        check_report.write_line(
            "guard write: --counts-out applies only to a write of a rule of the engine plugin with a --build-dir and "
            "no --path",
            is_error=True,
        )
        return 2
    if options.has_checked_counts and (rule.engine != rule_registry.Engine.PLUGIN or options.paths):
        check_report.write_line(
            "guard write: --checked-counts applies only to a write of a rule of the engine plugin with no --path",
            is_error=True,
        )
        return 2
    written_since = options.written_since.resolve() if options.written_since is not None else None
    is_reduce = len(builds) + len(stored) > 1
    if written_since is not None and (rule.engine != rule_registry.Engine.PLUGIN or options.paths or not is_reduce):
        check_report.write_line(
            "guard write: --written-since applies only to a reduce of a rule of the engine plugin: more than one "
            "--build-dir or --counts, and no --path",
            is_error=True,
        )
        return 2
    renames: tuple[rule_ledger.Rename, ...] = ()
    if options.renames is not None:
        if rule.engine != rule_registry.Engine.PLUGIN:
            check_report.write_line("guard write: --renames applies only to a rule of the engine plugin", is_error=True)
            return 2
        try:
            renames = read_renames(options.renames)
        except (OSError, ValueError) as problem:
            check_report.write_line(f"guard write: the table of renames does not read: {problem}", is_error=True)
            return 2
    try:
        stored_names = [counts_file.read(path, rule.id).configuration for path in stored]
    except counts_file.CountsError as problem:
        check_report.write_line(f"guard write: the ledger of {rule.id} is not written: {problem}", is_error=True)
        return 2
    if len(builds) + len(stored) > 1:
        refusal = (
            reduce_refusal(rule.id, root, builds, stored_names)
            if is_build_write
            else "more than one --build-dir applies only to a rule of the engine plugin or elf"
        )
        if refusal:
            check_report.write_line(f"guard write: the ledger of {rule.id} is not written: {refusal}", is_error=True)
            return 2
    if options.build_targets and rule.engine != rule_registry.Engine.PLUGIN:
        check_report.write_line(
            "guard write: --target applies only to a rule of the engine plugin, which reads the objects of the "
            "targets of a build",
            is_error=True,
        )
        return 2
    mode = options.mode or rule_ledger.WriteMode.LOWER
    if rule.engine == rule_registry.Engine.ELF:
        from assay.guard.engines.elf import runner as elf_runner

        known = known_builds(root) if len(builds) > 1 else ()
        elf_request = elf_runner.WriteRequest(root, build_dir, mode, options.reason, tuple(builds[1:]), known)
        return elf_runner.write(rule, elf_request)
    if is_build_write:
        from assay.guard.engines.plugin import runner as plugin_runner

        build_targets = tuple((builds[index], tuple(names)) for index, names in sorted(options.build_targets.items()))
        # A reduce keeps each row of a unit that only a build that it does not read lists.  A counts file lists no
        # unit, so the units of its configuration count as not read, and their rows only fall through a read build.
        known = known_builds(root) if len(builds) + len(stored) > 1 else ()
        request = plugin_runner.WriteRequest(
            root,
            build_dir,
            mode,
            options.reason,
            tuple(builds[1:]),
            tuple(options.paths),
            build_targets,
            known,
            tuple(stored),
            counts_out,
            written_since,
            renames,
            options.has_checked_counts,
        )
        return plugin_runner.write(rule, request)
    context = check.rule_context(rule, root, build_dir, options.paths)
    try:
        if rule.policy == rule_registry.Policy.NONE:
            refresh = getattr(runner.rule_module(rule), "refresh", None)
            if refresh is None:
                check_report.write_line(
                    f"guard write: the rule {rule.id} has no ledger, and its module writes no data file", is_error=True
                )
                return 2
            check_report.write_line(f"guard write: {refresh(context)}")
            return 0
        ledger = rule_ledger.read(rule, root)
        if rule.policy in JUDGED_POLICIES and rule.held_by is not None:
            from assay.guard.engines.buildsys import held

            written = held.written(rule, context, ledger, options.reason)
        elif options.rows:
            written = runner.rule_module(rule).raised(context, ledger, tuple(options.rows), options.reason)
        elif rule.policy in JUDGED_POLICIES:
            written = runner.rule_module(rule).written(context, ledger, options.reason)
        else:
            unread_parts = getattr(runner.rule_module(rule), "unread_parts", None)
            unread = list(unread_parts(context)) if unread_parts is not None else []
            if unread:
                check_report.write_line(
                    f"guard write: the ledger of {rule.id} is not written: the parts {', '.join(unread)} do not "
                    f"apply, and the write would remove their rows",
                    is_error=True,
                )
                return 2
            found = context.findings_of(rule)
            refused = runner.refused_kinds(rule)
            unread = [item for item in found if item.level == "error" and item.kind in refused]
            if unread:
                check_report.emit(unread, rule.id, None)
                check_report.write_line(
                    f"guard write: the ledger of {rule.id} is not written: {len(unread)} findings "
                    f"of a kind that no row admits.  Correct them first",
                    is_error=True,
                )
                return 1
            named = frozenset(options.paths)
            found = [item for item in found if not named or item.path in named]
            written = rule_ledger.write(
                rule, rule_ledger.rows_of_paths(ledger, named), found, mode=mode, reason=options.reason
            )
            written = rule_ledger.merged_paths(ledger, written, named, mode, options.reason)
    except runner.NotApplicable as reason:
        print(f"guard write: the rule {rule.id} does not apply: {reason}", file=sys.stderr)
        return 2
    except (rule_ledger.LedgerError, rows_grammar.RowsError) as problem:
        print(f"guard write: the ledger of {rule.id} is not written: {problem}", file=sys.stderr)
        return 1
    changed = rule_ledger.store(written, root)
    print(
        f"guard write: {rule_ledger.shown_path(rule.id)} holds {len(written.base)} rows"
        + ("" if changed else ", with no change")
    )
    return 0
