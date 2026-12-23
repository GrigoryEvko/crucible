"""guard check — give the findings of the rules of the registry, and judge them against their ledgers.

usage:
    guard check --rule ID [ARG]...                        a rule with a legacy module
    guard check [--rule ID]... [--engine E]... [--part K/N] [--build-dir DIR] [--warnings-dir DIR] [--root DIR]
                [--path PATH]... [--target TARGET]... [--counts-out DIR]

utils/registry.txt (assay.core.registry) gives each rule.  A rule with a
legacy module runs alone: the command calls the function main of the module
with the words of its mode (legacy-args) and then each ARG, unchanged, and it
exits with the value that main returns.  A rule with a module of its own runs
through the runner of its engine, which judges its findings against its ledger
(assay.core.ledger).  The engines meta, tsast, plugin, elf and build have a
runner.
The tsast rules of one call share the trees that they read
(assay.guard.engines.tsast.runner, the shared trees).  --part K/N gives a
tsast rule part K of N of its files, and only a tsast rule whose module
sets READS_PARTS takes it (assay.guard.engines.meta.runner, the parts).
The plugin rules of one call
read the sections of the objects of the build one time
(assay.guard.engines.plugin.runner, the sections).  --target names the
targets whose objects they read, in place of the target all, for a build
that made only those targets, such as the build of the vessel in the
landing gate.  An elf rule takes it too, and it then reads the linked
libraries and programs of those targets.  No other rule takes it.  The elf
rules of one call read each fact of the build one time
(assay.guard.engines.elf.runner, the build).  A plugin rule or an elf rule
with no --build-dir is a usage error.
The build rules of one call read each input of the build one time
(assay.guard.engines.buildsys.runner, the context).  --path names the paths
that a build rule reads, and the run then judges only their ledger rows (the
paths of that module).  A plugin rule takes --path too: it reads only the
units under the paths that the build made, also in a build that made only
some of them, and it gives the findings under the paths (the partial read of
assay.guard.engines.plugin.runner).  Such a read gives the status 77 only when
the build made no unit under the paths.  The last line of the call then tells
that the read was partial, with the count of the units that it read, so a
pass is no full check of the paths.  A rule with a holder has no run of its own: the
holder applies it.

--counts-out DIR writes the counts of each plugin rule of the policy count
or admit that the call runs into DIR/RULE.json, from the read of its check
(assay.guard.counts_file).  A reduce reads such a file with `guard write
--counts FILE` as the counts of a build that it does not read again.  A
partial read writes no counts file.

Each run also holds the cache of the compiled modules of the package in its
limit, when its turn is due (assay.core.cache, the compiled modules).  It
holds the cost store of the build launcher in its limit in the same way
(assay.core.cost_store, the store).  A failure of that work changes no
verdict of a rule.
"""

import importlib
import sys
from collections.abc import Sequence
from pathlib import Path
from typing import TYPE_CHECKING

from assay.core import cache, cost_store
from assay.core import registry as rule_registry
from assay.core import rows as rows_grammar
from assay.core.paths import REPO_ROOT

if TYPE_CHECKING:
    from assay.guard.engines.meta.runner import RuleContext

USAGE = ("usage: guard check --rule ID [ARG]...  |  guard check [--rule ID]... [--engine E]... [--part K/N] "
         "[--build-dir DIR] [--warnings-dir DIR] [--root DIR] [--path PATH]... [--target TARGET]... "
         "[--counts-out DIR]")
# The engines with a runner at this time.
RUNNERS = (rule_registry.Engine.META, rule_registry.Engine.TSAST, rule_registry.Engine.PLUGIN,
           rule_registry.Engine.ELF, rule_registry.Engine.BUILD)
# The engines of the rules that read the objects of a build.  Their rules take the targets of --target too.
BUILD_ENGINES = (rule_registry.Engine.PLUGIN, rule_registry.Engine.ELF)
# The engines of the rules that can read a part of their files (the parts of assay.guard.engines.meta.runner).
PART_ENGINES = (rule_registry.Engine.TSAST,)
# The engines of the rules that read the paths of --path: a build rule judges only their rows, and a plugin rule reads
# only the units under them, also in a build that made only some of them (the partial read of
# assay.guard.engines.plugin.runner).
PATH_ENGINES = (rule_registry.Engine.BUILD, rule_registry.Engine.PLUGIN)


def load_registry() -> rule_registry.Registry | None:
    """Read the registry of this tree, or print why it cannot and give None."""
    try:
        return rule_registry.load()
    except (rows_grammar.RowsError, OSError) as problem:
        print(f"guard: the registry cannot be read: {problem}.  `guard check --rule registry` gives each "
              f"problem", file=sys.stderr)
        return None


def run_legacy(rule: rule_registry.Rule, words: list[str]) -> int:
    """Call the function main of the legacy module of a rule with the words of its mode and the words of the call."""
    assert rule.legacy is not None
    module = importlib.import_module(rule.legacy.qualified)
    return int(module.main([*rule.legacy.words, *words]))


def selected(registry: rule_registry.Registry, ids: list[str], engines: list[str]) -> list[rule_registry.Rule] | str:
    """Return the rules of the IDs and the engines, or the reason that the selection cannot run."""
    unknown = [rule_id for rule_id in ids if rule_id not in registry.rules]
    if unknown:
        return f"the registry has no rule {', '.join(unknown)}"
    bad_engines = [engine for engine in engines if engine not in {item.value for item in rule_registry.Engine}]
    if bad_engines:
        return f"the engine {', '.join(bad_engines)} is not one of {', '.join(item.value for item in rule_registry.Engine)}"
    chosen = [registry.rules[rule_id] for rule_id in ids]
    chosen += [rule for rule in registry.rules.values() if rule.engine.value in engines and rule.has_module
               and rule not in chosen]
    if not chosen:
        return "give a rule or an engine"
    for rule in chosen:
        if rule.legacy is not None:
            return f"the rule {rule.id} has the legacy module assay.{rule.legacy.module}, and it runs alone: guard check --rule {rule.id} [ARG]..."
        if rule.held_by is not None:
            return f"the rule {rule.id} has no run of its own: {rule.held_by} applies it"
        if rule.engine not in RUNNERS:
            return f"the engine {rule.engine.value} of the rule {rule.id} has no runner at this time"
    return chosen


def rule_context(rule: rule_registry.Rule, root: Path, build_dir: Path | None,
                 paths: Sequence[str] = ()) -> RuleContext:
    """Return the context of the engine of a rule on a tree, for a command that runs the module of one rule.

    A rule of the engine tsast or build gets the context of its engine, with
    the rule that its scope reads.  A rule of the engine build also gets the
    paths that the command names (assay.guard.engines.buildsys.runner, the
    paths).  Each other rule gets the context of the engine meta.
    """
    from assay.guard.engines.meta import runner

    if rule.engine == rule_registry.Engine.TSAST:
        from assay.guard.engines.tsast import runner as tree_runner

        tree_context = tree_runner.TsastContext(root, build_dir)
        tree_context.rule = rule
        return tree_context
    if rule.engine == rule_registry.Engine.BUILD:
        from assay.guard.engines.buildsys import runner as build_runner

        build_context = build_runner.BuildContext(root, build_dir, paths=paths)
        build_context.rule = rule
        return build_context
    return runner.MetaContext(root, build_dir)


def main(argv: list[str]) -> int:
    """Run the rules that the command line names.

    Args:
        argv: The words after the subcommand

    Returns:
        The status of the legacy module, or 0 with no error, 1 with an error, 2 on a usage error, 77 when each rule
        does not apply
    """
    registry = load_registry()
    if registry is None:
        return 2
    for hold in (cache.hold_compiled_bound, cost_store.hold_bound):
        try:
            hold()
        except OSError:
            pass
    if len(argv) >= 2 and argv[0] == "--rule":
        rule = registry.rules.get(argv[1])
        if rule is not None and rule.legacy is not None:
            return run_legacy(rule, argv[2:])
    from assay.core import cli
    from assay.guard.engines.meta import runner

    parser = cli.parser("guard check", "give the findings of the rules, and judge them against their ledgers")
    parser.add_argument("--rule", dest="rules", action="append", default=[], metavar="ID")
    parser.add_argument("--engine", dest="engines", action="append", default=[], metavar="E")
    parser.add_argument("--part", default=None, metavar="K/N")
    parser.add_argument("--build-dir", type=Path, default=None)
    parser.add_argument("--warnings-dir", type=Path, default=None)
    parser.add_argument("--root", type=Path, default=REPO_ROOT)
    parser.add_argument("--path", dest="paths", action="append", default=[], metavar="PATH")
    parser.add_argument("--target", dest="targets", action="append", default=[], metavar="TARGET")
    parser.add_argument("--counts-out", type=Path, default=None, metavar="DIR")
    options = parser.parse_args(argv)
    chosen = selected(registry, options.rules, options.engines)
    part = runner.parsed_part(options.part) if options.part is not None else None
    if not isinstance(chosen, str) and options.part is not None and part is None:
        chosen = f"the part {options.part} is not K/N with 1 <= K <= N"
    if not isinstance(chosen, str) and part is not None:
        whole = [rule.id for rule in chosen if rule.engine not in PART_ENGINES or not runner.reads_parts(rule)]
        if whole:
            chosen = (f"the rule {', '.join(whole)} reads no part of its files.  Give --part only to a tsast rule "
                      f"whose module sets READS_PARTS")
    if not isinstance(chosen, str) and options.paths \
            and any(rule.engine not in PATH_ENGINES for rule in chosen):
        chosen = "only a rule of the engine build or plugin reads the paths of --path"
    if not isinstance(chosen, str) and options.targets \
            and any(rule.engine not in BUILD_ENGINES for rule in chosen):
        chosen = "only a rule of the engine plugin or elf reads the targets of --target"
    if not isinstance(chosen, str) and options.build_dir is None \
            and any(rule.engine in BUILD_ENGINES for rule in chosen):
        chosen = "a rule of the engine plugin or elf reads the objects of a build: give --build-dir DIR"
    if isinstance(chosen, str):
        print(f"guard check: {chosen}\n{USAGE}", file=sys.stderr)
        return 2
    root = options.root.resolve()
    build_dir = options.build_dir.resolve() if options.build_dir is not None else None
    context = runner.MetaContext(root, build_dir)
    statuses = [runner.run(rule, context, options.warnings_dir) for rule in chosen
                if rule.engine == rule_registry.Engine.META]
    tree_rules = [rule for rule in chosen if rule.engine == rule_registry.Engine.TSAST]
    if tree_rules:
        from assay.guard.engines.tsast import runner as tree_runner

        statuses += tree_runner.run(tree_rules, root, build_dir, options.warnings_dir, part)
    partial = None
    plugin_rules = [rule for rule in chosen if rule.engine == rule_registry.Engine.PLUGIN]
    if plugin_rules:
        from assay.guard.engines.plugin import runner as plugin_runner

        targets = tuple(options.targets) or plugin_runner.ALL_TARGETS
        counts_out = options.counts_out.resolve() if options.counts_out is not None else None
        plugin_run = plugin_runner.run(
            plugin_rules, root, build_dir, options.warnings_dir, targets, options.paths, counts_out
        )
        statuses += plugin_run.statuses
        partial = plugin_run.partial
    elf_rules = [rule for rule in chosen if rule.engine == rule_registry.Engine.ELF]
    if elf_rules:
        from assay.guard.engines.elf import runner as elf_runner

        linked_targets = tuple(options.targets) or elf_runner.ALL_TARGETS
        statuses += elf_runner.run(elf_rules, root, build_dir, options.warnings_dir, linked_targets)
    build_rules = [rule for rule in chosen if rule.engine == rule_registry.Engine.BUILD]
    if build_rules:
        from assay.guard.engines.buildsys import runner as build_runner

        statuses += build_runner.run(build_rules, root, build_dir, options.warnings_dir, options.paths)
    is_red = any(status == 1 for status in statuses)
    if partial is not None:
        print(f"guard check: {'a refusal' if is_red else 'a pass'} of a {partial.text}, so it is no full check of the "
              f"paths")
    if is_red:
        return 1
    return runner.SKIPPED if all(status == runner.SKIPPED for status in statuses) else 0
