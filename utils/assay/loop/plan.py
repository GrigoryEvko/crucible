"""plan — the plan of the tree: each item that an entry runs, with its tier and its entry (`loop plan`).

Items
    plan() reads the tree and some builds of it (the builds), and it gives
    one item of a kind of Kind for each of these:
      preset       a configure preset of the presets file (assay.loop.tiers)
      test-preset  a test preset of the presets file
      test         a test of a build (assay.readers.ctest)
      fixture      a test of a build that runs `loop fixture`
      rule         a rule of utils/registry.txt
      bench        a bench target of the code model of a build (assay.loop.bench)
      harness      a boundary harness of the fuzz campaigns (assay.loop.fuzz)
      derive       a target of `loop derive` (assay.loop.derive)
      step         a step of STEPS
    No file holds the plan.  Each call reads the tree again.

Covers
    A cover of an item is a tier and a text that tells what runs the item:
      * A preset gets the tier of its block.  The tier manual is a cover
        too, because the reason of the block tells what a person runs.  A
        preset with no tier gives a problem and no item
      * A test and a fixture get the tier of the preset of each build that
        registers them with no property DISABLED
      * A test can run a file of a bench target of its build.  Such a test
        also gets the covers of that bench target, also with the property
        DISABLED.  The program of a test behind the test launcher is the
        program after the launcher
      * A rule gets the tier of the build of each test that runs `guard check
        --rule ID`, or `guard check --engine E` for a rule of E with a module
        (assay.guard.engines.meta.registry_tests).  A rule with a holder
        gets the cover of the row of its holder in HOLDERS.  A rule that a
        rule of the registry holds gets the covers of that rule, with no row.
        A rule that a step names gets the tier of the step
      * A bench target and a harness get the tier of each step with `each`
        of their kind
      * A target of `loop derive` gets the covers of each rule with a module
        that imports the module of the target, or that the module of the
        target imports.  That rule compares the bytes that the target writes
        with the tree
      * A step gets its own tier
      * An item of MANUAL gets a cover of the tier manual, with the reason
        why no entry can run it and what a person runs.
    The tier of an item is the first tier of ORDER of its covers, else
    manual.  ENTRIES of assay.loop.tiers gives the command of its entry.  An
    item with no cover runs nowhere.

Sampled items
    A sampled item gives only a part of its evidence in one run, and `loop
    evidence` adds the evidence of each run to its key.  Each class of
    TARGETS of assay.loop.evidence.targets gives a nightly target and a
    release target to its items, and the step evidence runs them.  A
    boundary harness is a sampled item with no class: no runner of `loop
    evidence` adds the CPU seconds of a campaign to the key of a harness.
    The step fuzz runs a campaign of each harness with the AFL++ of the pin
    aflplusplus, and the kept state of `loop fuzz` gives each campaign the
    corpus of the earlier ones (the kept corpus of assay.loop.fuzz).

    An item is not sampled when one run gives the full evidence for its
    inputs.  The step gauge judges the medians of the runs of one call, the
    step pgo writes a new profile, and `loop derive header-costs --measure`
    counts instructions.

Builds
    read_builds() reads the build directories that the call names.  With no
    name, it reads the build directory of each configure preset with a tier
    and with no parse option, when CMake configured that directory.  A build
    gives its tests, the bench targets of its code model, and the name of its
    configuration from build-configuration.txt (assay.core.meter).  It also
    gives the files of each bench target.  A build directory of no configure
    preset is an error.

Steps
    STEPS gives each step that an entry runs and that is no preset.  A step
    has a tier, the words of its command and a text.  It can name the
    configure preset of its build and the rules that it runs.  A command that
    ends with --build-dir takes the build directory of that preset.  A step
    with `each` runs each item of that kind.  The command `loop evidence run
    KIND` runs the items of the class of KIND in a time budget, and the
    command `loop fuzz` runs one campaign of each harness
    (assay.loop.entry, the work).  A command that starts with ctest runs
    that ctest in the build of the preset of its step, through the launcher
    of assay.loop.caps (assay.loop.entry, the privileged tests).  A command
    that starts with cmake builds the build of the preset of its step, and
    it runs no test (assay.loop.entry, the build steps).  The tests of that
    build keep the tier of the preset.

Commands
    Each subcommand of utils/bin/loop has a class:
      * a hidden subcommand (a row of SUBCOMMANDS with no help line) is a tool
        of a different subcommand
      * ENTRY_COMMANDS run the items of a tier, and TOOL_COMMANDS read or
        print the facts of a build
      * ITEM_COMMANDS have targets that are items of the plan
      * the subcommand of a step of STEPS.
    A subcommand with no class is a problem.

Problems
    These are the problems of a plan (ProblemKind):
      preset-block   a problem of the presets file or of the block of a preset
      stale-entry    a row of STEPS, HOLDERS, MANUAL or of a class of the
                     commands that names no preset, rule, step, item or
                     subcommand
      no-class       a holder of a rule with no row of HOLDERS that is no
                     rule of the registry, and a subcommand of
                     utils/bin/loop with no class
      configuration  a build with a configuration that is not the
                     configuration of the block of its preset.  The problem
                     applies only when the two names start with the same
                     processor, because a host of a different processor gives
                     a different name

Usage
    loop plan [--build-dir DIR]... [--kind KIND] [--tier TIER]

    The command prints each item with its tier, its kind, its name and the
    text of each cover.  An item with no cover shows "runs nowhere".  Exit 0
    when the plan has no problem and each item has a cover, else 1.  With
    the builds of a host, the command is the check of the plan of the tests
    and of the rules of those builds.

`guard selftest tests.loop.test_plan` does a test of the module and of the plan of this tree with a planted build.
"""

import ast
import enum
from collections.abc import Callable, Iterable, Mapping, Sequence
from dataclasses import dataclass, replace
from pathlib import Path

from assay.core import cli, meter, paths
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.guard.engines.meta import registry_tests
from assay.guard.engines.meta import runner as meta_runner
from assay.loop import bench, fuzz, tiers
from assay.loop import teststep as test_launcher
from assay.loop.evidence import targets as evidence_targets
from assay.readers import cmake as cmake_reader
from assay.readers import ctest as ctest_reader
from assay.readers import python as python_reader

# The master of the subcommands of the commands, and the property of a test that no entry runs.
LOOP_MASTER = "utils/bin/loop"
DERIVE_MODULE = "utils/assay/loop/derive/__init__.py"
DISABLED = "DISABLED"
# The word of a build directory at the end of the command of a step (the steps), and the path of this module.
BUILD_OPTION = "--build-dir"
MODULE_PATH = Path(__file__).resolve().relative_to(paths.REPO_ROOT).as_posix()


class Kind(enum.StrEnum):
    """The kind of an item of the plan (the items)."""

    PRESET = "preset"
    TEST_PRESET = "test-preset"
    TEST = "test"
    FIXTURE = "fixture"
    RULE = "rule"
    BENCH = "bench"
    HARNESS = "harness"
    DERIVE = "derive"
    STEP = "step"


class ProblemKind(enum.StrEnum):
    """The kind of a problem of the plan (the problems)."""

    PRESET_BLOCK = "preset-block"
    STALE_ENTRY = "stale-entry"
    NO_CLASS = "no-class"
    CONFIGURATION = "configuration"


class PlanError(Exception):
    """A build directory of the call is the build of no configure preset, or its tests cannot be read."""


@dataclass(frozen=True, slots=True)
class Cover:
    """One cover of an item: a tier, and the text that tells what runs the item (the covers)."""

    tier: tiers.Tier
    text: str


@dataclass(frozen=True, slots=True)
class Item:
    """One item of the plan: its kind, its name, the file and the line that give it, and its covers."""

    kind: Kind
    name: str
    path: str
    line: int = 0
    covers: tuple[Cover, ...] = ()

    @property
    def tier(self) -> tiers.Tier | None:
        """The first tier of ORDER of the covers, else manual, or None for an item with no cover (the covers)."""
        given = {cover.tier for cover in self.covers}
        return next((tier for tier in (*tiers.ORDER, tiers.Tier.MANUAL) if tier in given), None)

    @property
    def entry(self) -> str:
        """The command of the entry of the tier, or "" for the tier manual and for an item with no cover."""
        return tiers.ENTRIES.get(self.tier, "") if self.tier is not None else ""

    @property
    def entity(self) -> str:
        """The kind and the name of the item, which `loop plan` shows."""
        return f"{self.kind} {self.name}"


@dataclass(frozen=True, slots=True)
class Problem:
    """One problem of the plan: its kind, the file and the line that give it, its entity and its message."""

    kind: ProblemKind
    path: str
    line: int
    entity: str
    message: str


@dataclass(frozen=True, slots=True)
class Build:
    """One build of a configure preset: its tests, its bench targets and the name of its configuration (the builds).

    `bench_programs` holds the resolved path of each file of each bench target, with the name of its target.
    """

    preset: tiers.PresetTier
    directory: Path
    tests: tuple[ctest_reader.TestEntry, ...] = ()
    benches: tuple[str, ...] = ()
    configuration: str | None = None
    bench_programs: tuple[tuple[str, str], ...] = ()

    @property
    def name(self) -> str:
        """The name of the build directory."""
        return self.directory.name


@dataclass(frozen=True, slots=True)
class Step:
    """One step of an entry that is no preset (the steps)."""

    name: str
    tier: tiers.Tier
    command: tuple[str, ...]
    text: str
    preset: str = ""
    rules: tuple[str, ...] = ()
    each: Kind | None = None


@dataclass(frozen=True, slots=True)
class Target:
    """One target of `loop derive`: its name and the dotted name of its module (assay.loop.derive, the targets)."""

    name: str
    module: str


@dataclass(frozen=True, slots=True)
class Holding:
    """The cover of the rules of one holder: the suite of each build, the covers of a rule, or the tier of a step."""

    is_suite: bool = False
    rule: str = ""
    step: str = ""


@dataclass(frozen=True, slots=True)
class Plan:
    """The plan of a tree: each item, each build that it read, and each problem."""

    items: tuple[Item, ...]
    builds: tuple[Build, ...] = ()
    problems: tuple[Problem, ...] = ()

    @property
    def uncovered(self) -> tuple[Item, ...]:
        """Each item with no cover, which runs nowhere."""
        return tuple(item for item in self.items if not item.covers)


STEPS = (
    Step("gauge", tiers.Tier.NIGHTLY, ("loop", "gauge"), "measures the edit loop in a clone of the tree"),
    Step(
        "bench",
        tiers.Tier.NIGHTLY,
        ("loop", "evidence", "run", str(evidence_targets.MEASUREMENT.kind)),
        "runs each bench target of the build of its preset on a reserved core, and adds the valid runs to its evidence",
        preset=bench.DEFAULT_PRESET,
        each=Kind.BENCH,
    ),
    Step(
        "beside",
        tiers.Tier.NIGHTLY,
        ("loop", "beside"),
        "measures the memory of a program with the allocator of the base beside four others, and keeps the rows",
        preset=bench.DEFAULT_PRESET,
    ),
    Step(
        "cold-wakes",
        tiers.Tier.NIGHTLY,
        ("loop", "cold-wakes"),
        "times the first takes of 512 threads after a rest of 16 s on reserved cores, and keeps the rows",
        preset=bench.DEFAULT_PRESET,
    ),
    Step(
        "fuzz",
        tiers.Tier.NIGHTLY,
        ("loop", "fuzz"),
        "runs an AFL++ campaign on a boundary harness, in two instrumented builds of its own",
        each=Kind.HARNESS,
    ),
    Step(
        "reconfigure-noop",
        tiers.Tier.NIGHTLY,
        ("guard", "check", "--rule", "reconfigure-noop", BUILD_OPTION),
        "configures the build again, builds it two times and examines the Ninja log",
        preset="default",
        rules=("reconfigure-noop",),
    ),
    Step(
        "analyzer",
        tiers.Tier.NIGHTLY,
        ("guard", "check", "--rule", "analyzer", BUILD_OPTION),
        "counts the findings of GCC -fanalyzer in the SARIF files of the build of its preset, after the job of the "
        "preset, against the ledger row of each directory and kind",
        preset="analyzer",
        rules=("analyzer",),
    ),
    Step(
        "borrow-programs",
        tiers.Tier.NIGHTLY,
        (
            "guard",
            "selftest",
            "tests.guard.engines.plugin.test_borrow_programs",
            "--files",
            "800",
            "--first",
            "1000",
            BUILD_OPTION,
        ),
        "compares the answers of the rule view-escape for 144,000 random programs with a model and with their runs",
        preset="default",
    ),
    Step(
        "later-calls",
        tiers.Tier.NIGHTLY,
        (
            "guard",
            "selftest",
            "tests.guard.engines.plugin.test_later_calls",
            "--all",
            "--jobs",
            "32",
            BUILD_OPTION,
        ),
        "compares the answers of the rule view-escape for each program of the table of the later calls with a model "
        "and with their runs",
        preset="default",
    ),
    Step(
        "thread-bodies",
        tiers.Tier.NIGHTLY,
        (
            "guard",
            "selftest",
            "tests.guard.engines.plugin.test_thread_bodies",
            "--all",
            "--jobs",
            "32",
            BUILD_OPTION,
        ),
        "compiles each program of the table of two bodies at the same time, and compares the refusals with a model of "
        "the races",
        preset="default",
    ),
    Step(
        "linear-steps",
        tiers.Tier.NIGHTLY,
        (
            "guard",
            "selftest",
            "tests.guard.engines.plugin.test_linear_steps",
            "--files",
            "20",
            "--jobs",
            "32",
            BUILD_OPTION,
        ),
        "compares the answers of the rule must-consume for 24,000 random programs with linear values with a model of "
        "each path, and with the oracles of the values",
        preset="default",
    ),
    Step(
        "thread-races",
        tiers.Tier.NIGHTLY,
        (
            "guard",
            "selftest",
            "tests.guard.engines.plugin.test_thread_bodies",
            "--runs",
            "--jobs",
            "32",
            BUILD_OPTION,
        ),
        "runs each pair of bodies of that table on two threads, and compares ThreadSanitizer with the model of the races",
        preset="tsan",
    ),
    Step(
        "bpf",
        tiers.Tier.NIGHTLY,
        ("ctest", "--label-regex", "^bpf$"),
        "runs each test with the label bpf in the build of its preset, with the capabilities of the launcher "
        "crucible-caps",
        preset="default",
    ),
    Step(
        "aarch64-compile",
        tiers.Tier.NIGHTLY,
        ("cmake", "--build"),
        "compiles each target of the aarch64 cross build with no test, so a break of that build shows in the next "
        "night.  The gate only parses the aarch64 arms, and the release entry runs the tests under qemu-user",
        preset="aarch64",
    ),
    Step(
        "pgo",
        tiers.Tier.RELEASE,
        ("loop", "pgo"),
        "collects the profile of profile-guided optimization for the tier of the host",
        preset="pgo-generate",
    ),
    Step(
        "levels",
        tiers.Tier.RELEASE,
        ("loop", "levels"),
        "builds the two vessel libraries at each x86-64 level, v1 to v4, installs one level root, and runs the vessel "
        "tests at each level of the host from the root",
    ),
    Step(
        "evidence",
        tiers.Tier.NIGHTLY,
        ("loop", "evidence", "run"),
        "adds evidence to the sampled checks in a time budget, against the targets of each class",
    ),
    Step(
        "output-levels",
        tiers.Tier.NIGHTLY,
        ("loop", "evidence", "levels"),
        "runs each test with output digests in the builds of release-v3 and of the preset bench, at the level of the "
        "host, and compares the digest of each output",
    ),
)
SUITE = Holding(is_suite=True)
HOLDERS = {
    "loop-fixture": SUITE,
    "loop-gauge": Holding(step="gauge"),
}
# The items that no entry can run, by their kind and their name.  Each one has the reason, and what a person runs
# (the covers).
MANUAL = {
    (Kind.DERIVE, "aten-ops"): (
        "The target reads native_functions.yaml of the source tree of the patched PyTorch, and no file or pin of the "
        "tree names that source tree.  A person runs it with --torch-dir and --pytorch-src"
    ),
}
ENTRY_COMMANDS = ("land", "nightly", "preflight", "release", "syntax", "test")
TOOL_COMMANDS = ("audit", "cells", "gaps", "heavy", "history", "metrics", "plan", "speed")
ITEM_COMMANDS = ("bench", "derive")


# ── The builds ─────────────────────────────────────────────────────────────


def read_build(preset: tiers.PresetTier, directory: Path) -> Build:
    """Return one build of a configure preset: its tests, its bench targets and its configuration (the builds).

    A build with no code model of CMake has no bench target.  Complexity: one run of ctest, and linear in the targets.

    Raises:
        PlanError: If ctest cannot list the tests of the build
    """
    try:
        tests = ctest_reader.tests(directory)
    except ctest_reader.CtestError as problem:
        raise PlanError(f"the tests of the build {directory} of the preset {preset.name}: {problem}") from None
    configuration = meter.read_configuration(str(directory))
    try:
        model = cmake_reader.codemodel(directory)
    except cmake_reader.CmakeError:
        return Build(preset, directory, tests, (), configuration)
    benches = bench.bench_targets(model)
    return Build(preset, directory, tests, benches, configuration, bench_program_paths(model, benches))


def bench_program_paths(model: cmake_reader.CodeModel, benches: Sequence[str]) -> tuple[tuple[str, str], ...]:
    """Return the resolved path of each file of each bench target of a code model, with the name of its target.

    Complexity: linear in the targets and in their files.
    """
    names = set(benches)
    return tuple(
        (str(Path(path).resolve()), target.name)
        for target in model.targets
        if target.name in names
        for path in target.artifacts
    )


def read_builds(presets: tiers.Tiers, directories: Sequence[Path] = ()) -> tuple[Build, ...]:
    """Return the builds of some build directories, or of each configured build of a preset (the builds).

    Complexity: one run of ctest for each build, and linear in the presets.

    Raises:
        PlanError: If a directory is the build of no configure preset, or the tests of a build do not read
    """
    by_directory = {item.build.resolve(): item for item in presets.configure if item.build is not None}
    if not directories:
        return tuple(
            read_build(item, item.build)
            for item in presets.configure
            if item.tier is not None
            and not item.is_parse
            and item.build is not None
            and cmake_reader.is_configured(item.build)
        )
    builds: list[Build] = []
    for directory in directories:
        preset = by_directory.get(directory.resolve())
        if preset is None:
            raise PlanError(f"the build directory {directory} is the build of no configure preset of the presets file")
        builds.append(read_build(preset, directory))
    return tuple(builds)


# ── The items ──────────────────────────────────────────────────────────────


def preset_items(presets: tiers.Tiers) -> list[Item]:
    """Return an item for each configure preset and each test preset with a tier, with the cover of its tier.

    A preset with no tier gives no item, because it gives a problem (the problems).  A plain test preset of a configure
    preset with no tier gives no item too, because its configure preset gives the problem (assay.loop.tiers).
    """
    found: list[Item] = []
    for item in presets.configure:
        if item.tier is tiers.Tier.MANUAL:
            found.append(Item(Kind.PRESET, item.name, tiers.PRESETS_FILE, 0, (Cover(item.tier, item.reason),)))
        elif item.tier is not None:
            work = "parses each unit with the plugin" if item.is_parse else "builds and tests it"
            cover = Cover(item.tier, f"{tiers.ENTRIES[item.tier]} configures it and {work} in {item.build}")
            found.append(Item(Kind.PRESET, item.name, tiers.PRESETS_FILE, 0, (cover,)))
    for item in presets.tests:
        if item.tier is not None:
            text = f"the tier of its configure preset {item.configure}" if item.is_inherited else "its block"
            cover = Cover(item.tier, text if item.tier is not tiers.Tier.MANUAL else item.reason)
            found.append(Item(Kind.TEST_PRESET, item.name, tiers.PRESETS_FILE, 0, (cover,)))
    return found


def is_fixture(test: ctest_reader.TestEntry, root: Path) -> bool:
    """Tell if a test runs the driver of a negative fixture, `loop fixture`."""
    run = registry_tests.master_of(test, root)
    return run is not None and (run[0], run[1][:1]) == (registry_tests.FIXTURE[0], [registry_tests.FIXTURE[1]])


def bench_target_of(test: ctest_reader.TestEntry, programs: Mapping[str, str]) -> str | None:
    """Return the bench target that has the program of a test as a file, or None (the covers).

    The program comes after the launcher and after the emulator of a cross build (assay.loop.teststep, the emulator).
    """
    program = test_launcher.launched_program(list(test.command))
    if program is None or not programs:
        return None
    return programs.get(str(Path(program).resolve()))


def test_items(builds: Sequence[Build], root: Path) -> list[Item]:
    """Return an item for each test of the builds, with the tier of each build that runs it (the covers).

    Complexity: linear in the tests of the builds.
    """
    bench_steps = [step for step in STEPS if step.each is Kind.BENCH]
    covers: dict[str, list[Cover]] = {}
    first: dict[str, tuple[Kind, str, int]] = {}
    for build in builds:
        programs = dict(build.bench_programs)
        for test in build.tests:
            path, line = registry_tests.place_of(test, root)
            first.setdefault(test.name, (Kind.FIXTURE if is_fixture(test, root) else Kind.TEST, path, line))
            listed = covers.setdefault(test.name, [])
            if build.preset.tier is not None and DISABLED not in test.properties:
                entry = tiers.ENTRIES.get(build.preset.tier, "a person")
                listed.append(Cover(build.preset.tier, f"{entry} runs it in {build.name}"))
            target = bench_target_of(test, programs)
            if target is None:
                continue
            for step in bench_steps:
                cover = Cover(step.tier, f"the step {step.name} runs its program, the bench target {target}")
                if cover not in listed:
                    listed.append(cover)
    return [Item(kind, name, path, line, tuple(covers[name])) for name, (kind, path, line) in first.items()]


def test_covers(builds: Sequence[Build], registry: rule_registry.Registry, root: Path) -> dict[str, list[Cover]]:
    """Return the covers of each rule from the tests of the builds that run `guard check` of the rule (the covers).

    Complexity: O(t * a) for t tests of a words.
    """
    covers: dict[str, list[Cover]] = {}
    for build in builds:
        if build.preset.tier is None:
            continue
        for test in build.tests:
            run = registry_tests.master_of(test, root)
            if run is None or DISABLED in test.properties:
                continue
            master, words = run
            if master != "guard" or words[:1] != ["check"] or "--self-test" in words:
                continue
            rule_ids = [*registry_tests.rule_words(words)]
            rule_ids += [rule.id for rule in registry_tests.engine_rules(words, registry)]
            for rule_id in rule_ids:
                text = f"the test {test.name} of {build.name}"
                covers.setdefault(rule_id, []).append(Cover(build.preset.tier, text))
    return covers


def holding_of(word: str, registry: rule_registry.Registry) -> Holding | None:
    """Return the cover of the rules of a holder: its row of HOLDERS, the covers of a rule of the registry, or None."""
    if word in HOLDERS:
        return HOLDERS[word]
    return Holding(rule=word) if word in registry.rules else None


def rule_items(builds: Sequence[Build], registry: rule_registry.Registry, root: Path) -> list[Item]:
    """Return an item for each rule of the registry, with the covers of its tests, its holder and its steps.

    Complexity: O(t * a) for t tests of a words, and linear in the rules.
    """
    covers = test_covers(builds, registry, root)
    for step in STEPS:
        for rule_id in step.rules:
            covers.setdefault(rule_id, []).append(Cover(step.tier, f"the step {step.name}"))
    steps = {step.name: step for step in STEPS}
    held: dict[str, list[Cover]] = {}
    for rule in registry.rules.values():
        holding = holding_of(rule.held_by or "", registry)
        if holding is None:
            continue
        listed = held.setdefault(rule.id, [])
        if holding.is_suite:
            listed += [
                Cover(build.preset.tier, f"{rule.held_by} judges it in the suite of {build.name}")
                for build in builds
                if build.preset.tier is not None
            ]
        elif holding.rule:
            through = covers.get(holding.rule, [])
            listed += [Cover(cover.tier, f"the rule {holding.rule}: {cover.text}") for cover in through]
        elif holding.step in steps:
            listed.append(Cover(steps[holding.step].tier, f"{rule.held_by} judges it in the step {holding.step}"))
    path = rule_registry.REGISTRY_PATH
    return [
        Item(Kind.RULE, rule.id, path, rule.line, (*covers.get(rule.id, []), *held.get(rule.id, [])))
        for rule in sorted(registry.rules.values(), key=lambda rule: rule.line)
    ]


def module_imports(root: Path, module: str) -> tuple[str, ...]:
    """Return the dotted name of each module that a module of the package in a tree imports, or none when it is missing.

    Raises:
        python_reader.PythonError: If the module does not parse
    """
    path = meta_runner.module_file(root, module)
    if path is None:
        return ()
    return python_reader.imports(python_reader.read(path, path.relative_to(root).as_posix()))


def derive_items(
    root: Path, registry: rule_registry.Registry, rules: Sequence[Item], targets: Sequence[Target]
) -> list[Item]:
    """Return an item for each target of `loop derive`, with the covers of each rule that compares it (the covers).

    Complexity: one parse of the module of each rule and of each target.

    Raises:
        python_reader.PythonError: If the module of a rule does not parse
    """
    by_id = {item.name: item for item in rules}
    modules: dict[str, tuple[str, frozenset[str]]] = {}
    for rule in sorted(registry.rules.values(), key=lambda rule: rule.id):
        module = registry_tests.implementing_module(rule, root)
        if module is not None:
            modules[rule.id] = (module, frozenset(module_imports(root, module)))
    found: list[Item] = []
    for target in targets:
        imported = frozenset(module_imports(root, target.module))
        comparing = [rule_id for rule_id, (own, names) in modules.items() if target.module in names or own in imported]
        covers = tuple(
            Cover(cover.tier, f"the rule {rule_id} compares it: {cover.text}")
            for rule_id in comparing
            for cover in by_id[rule_id].covers
        )
        path = meta_runner.module_file(root, target.module)
        shown = path.relative_to(root).as_posix() if path else target.module
        found.append(Item(Kind.DERIVE, target.name, shown, 0, covers))
    return found


def each_items(kind: Kind, names: Iterable[str], path_of: Callable[[str], str]) -> list[Item]:
    """Return an item of a kind for each name, with the tier of each step that takes an item of that kind.

    `path_of` gives the file of the item of a name.
    """
    covers = tuple(Cover(step.tier, f"the step {step.name}") for step in STEPS if step.each is kind)
    return [Item(kind, name, path_of(name), 0, covers) for name in sorted(set(names))]


def harness_names(root: Path) -> tuple[str, ...]:
    """Return the name of each boundary harness of a tree: each crucible_boundary_fuzzer line of fuzz.HARNESS_LIST.

    A helper header of fuzz.HARNESSES, such as tensor_meta_claims.h, is no harness, so no job builds a target
    that no CMake line makes (fuzz.harness_names()).
    """
    return fuzz.harness_names(root)


def harness_file(name: str) -> str:
    """Return the header of the boundary harness of a name, relative to the root of the tree."""
    return (fuzz.HARNESSES / f"{name}.h").as_posix()


def step_items() -> list[Item]:
    """Return an item for each step of STEPS, with its own tier."""
    return [Item(Kind.STEP, step.name, MODULE_PATH, 0, (Cover(step.tier, step.text),)) for step in STEPS]


def manual_items(items: Sequence[Item]) -> tuple[list[Item], list[Problem]]:
    """Give each item of MANUAL its cover of the tier manual, and a problem for each row that names no item.

    Complexity: linear in the items and in the rows of MANUAL.
    """
    found = [
        replace(item, covers=(*item.covers, Cover(tiers.Tier.MANUAL, MANUAL[(item.kind, item.name)])))
        if (item.kind, item.name) in MANUAL
        else item
        for item in items
    ]
    named = {(item.kind, item.name) for item in items}
    problems = [
        Problem(
            ProblemKind.STALE_ENTRY,
            MODULE_PATH,
            0,
            f"{kind} {name}",
            f"the row {kind} {name} of MANUAL names no item of the plan.  Remove the row",
        )
        for kind, name in MANUAL
        if (kind, name) not in named
    ]
    return found, problems


# ── The problems ───────────────────────────────────────────────────────────


def preset_problems(presets: tiers.Tiers) -> list[Problem]:
    """Return a problem for each problem of the presets file and of the block of a preset (the problems)."""
    found = [Problem(ProblemKind.PRESET_BLOCK, tiers.PRESETS_FILE, 0, "", text) for text in presets.problems]
    found += [
        Problem(ProblemKind.PRESET_BLOCK, tiers.PRESETS_FILE, 0, item.name, item.problem)
        for item in (*presets.configure, *presets.tests)
        if item.problem
    ]
    return found


def subcommands(root: Path) -> dict[str, bool]:
    """Return each subcommand of the master loop of a tree, and True for a subcommand with a help line.

    Complexity: linear in the nodes of the syntax tree of the master.

    Raises:
        OSError: If the master cannot be read
        python_reader.PythonError: If the master does not parse
    """
    found: dict[str, bool] = {}
    for key, value in table_rows(python_reader.read(root / LOOP_MASTER, LOOP_MASTER), "SUBCOMMANDS"):
        if isinstance(value, ast.Tuple):
            line = value.elts[1] if len(value.elts) > 1 else None
            found[key] = not (isinstance(line, ast.Constant) and line.value is None)
    return found


def table_rows(source: python_reader.Source, name: str) -> list[tuple[str, ast.expr]]:
    """Return the text key and the value of each row of a dictionary that a source gives a name at module level.

    Complexity: linear in the statements of the module.
    """
    found: list[tuple[str, ast.expr]] = []
    for node in source.tree.body:
        if not isinstance(node, ast.Assign) or not isinstance(node.value, ast.Dict):
            continue
        if not any(isinstance(target, ast.Name) and target.id == name for target in node.targets):
            continue
        for key, value in zip(node.value.keys, node.value.values, strict=True):
            if isinstance(key, ast.Constant) and isinstance(key.value, str):
                found.append((key.value, value))
    return found


def step_problems(
    registry: rule_registry.Registry, presets: tiers.Tiers, commands: Mapping[str, bool]
) -> list[Problem]:
    """Return a problem for each row of STEPS and HOLDERS that names nothing, and each holder with no row."""
    configure = {item.name for item in presets.configure}
    found: list[Problem] = []
    for step in STEPS:
        texts = [f"the configure preset {step.preset}"] if step.preset and step.preset not in configure else []
        texts += [f"the rule {rule_id}" for rule_id in step.rules if rule_id not in registry.rules]
        if step.command[0] == "loop" and step.command[1] not in commands:
            texts.append(f"the subcommand loop {step.command[1]}")
        entity = f"step {step.name}"
        message = f"the step {step.name} names {{}}, and the tree does not give it"
        found += [Problem(ProblemKind.STALE_ENTRY, MODULE_PATH, 0, entity, message.format(text)) for text in texts]
    words = {rule.held_by for rule in registry.rules.values() if rule.held_by is not None}
    steps = {step.name for step in STEPS}
    for word, holding in sorted(HOLDERS.items()):
        is_named = (holding.rule and holding.rule not in registry.rules) or (holding.step and holding.step not in steps)
        if word not in words or is_named:
            message = f"the row {word} of HOLDERS names no holder of a rule, or a rule or a step that is not there"
            found.append(Problem(ProblemKind.STALE_ENTRY, MODULE_PATH, 0, f"holder {word}", message))
    for rule in sorted(registry.rules.values(), key=lambda rule: rule.line):
        if rule.held_by is not None and holding_of(rule.held_by, registry) is None:
            message = (
                f"the rule {rule.id} has the holder {rule.held_by}, which is no rule of the registry, and "
                f"HOLDERS of {MODULE_PATH} gives it no row"
            )
            entity = f"holder {rule.held_by}"
            found.append(Problem(ProblemKind.NO_CLASS, rule_registry.REGISTRY_PATH, rule.line, entity, message))
    return found


def command_problems(commands: Mapping[str, bool]) -> list[Problem]:
    """Return a problem for each subcommand of utils/bin/loop with no class, and each class name with no subcommand."""
    path = MODULE_PATH
    stepped = {step.command[1] for step in STEPS if step.command[0] == "loop"}
    classed = {*ENTRY_COMMANDS, *TOOL_COMMANDS, *ITEM_COMMANDS}
    found = [
        Problem(
            ProblemKind.NO_CLASS,
            LOOP_MASTER,
            0,
            f"loop {name}",
            f"the subcommand loop {name} has no class.  Give it a step of STEPS, or put it in ENTRY_COMMANDS, "
            f"TOOL_COMMANDS or ITEM_COMMANDS of {path}",
        )
        for name, is_visible in sorted(commands.items())
        if is_visible and name not in classed | stepped
    ]
    for name in sorted(classed - set(commands)):
        message = f"{path} gives a class to loop {name}, which {LOOP_MASTER} does not have"
        found.append(Problem(ProblemKind.STALE_ENTRY, path, 0, f"loop {name}", message))
    return found


def processor_of(configuration: str) -> str:
    """Return the processor of the name of a configuration: the word before its first hyphen."""
    return configuration.partition("-")[0]


def configuration_problems(builds: Sequence[Build]) -> list[Problem]:
    """Return a problem for each build with a configuration that is not the configuration of the block of its preset."""
    found: list[Problem] = []
    for build in builds:
        declared, given = build.preset.configuration, build.configuration
        if not declared or not given or declared == given or processor_of(declared) != processor_of(given):
            continue
        message = (
            f"the block of the preset {build.preset.name} gives the configuration {declared}, and its build {build.name} "
            f"has the configuration {given}.  Give the block the configuration of the build"
        )
        found.append(Problem(ProblemKind.CONFIGURATION, tiers.PRESETS_FILE, 0, build.preset.name, message))
    return found


# ── The plan ───────────────────────────────────────────────────────────────


def plan(
    root: Path,
    registry: rule_registry.Registry,
    presets: tiers.Tiers,
    builds: Sequence[Build],
    targets: Sequence[Target],
) -> Plan:
    """Return the plan of a tree with some builds and the targets of `loop derive` (the items, the problems).

    Complexity: linear in the presets, the tests of the builds and the rules.  One parse of the module of each rule and
    of each target.

    Raises:
        OSError: If the master loop cannot be read
        python_reader.PythonError: If the master loop or the module of a rule does not parse
    """
    rules = rule_items(builds, registry, root)
    items, stale = manual_items(
        [
            *preset_items(presets),
            *test_items(builds, root),
            *rules,
            *each_items(
                Kind.BENCH, (name for build in builds for name in build.benches), lambda _: "bench/CMakeLists.txt"
            ),
            *each_items(Kind.HARNESS, harness_names(root), harness_file),
            *derive_items(root, registry, rules, targets),
            *step_items(),
        ]
    )
    commands = subcommands(root)
    problems = [
        *preset_problems(presets),
        *step_problems(registry, presets, commands),
        *command_problems(commands),
        *configuration_problems(builds),
        *stale,
    ]
    return Plan(tuple(items), tuple(builds), tuple(problems))


def derive_targets(root: Path) -> tuple[Target, ...]:
    """Return each target of `loop derive` of a tree, with its module, from the table TARGETS of DERIVE_MODULE.

    A row of the table is a name and a call with the module as its first argument (assay.loop.derive, the targets).
    A tree with no such module has no target.  Complexity: linear in the nodes of the syntax tree of the module.

    Raises:
        python_reader.PythonError: If the module does not parse
    """
    path = root / DERIVE_MODULE
    if not path.is_file():
        return ()
    found: list[Target] = []
    for key, value in table_rows(python_reader.read(path, DERIVE_MODULE), "TARGETS"):
        first = value.args[0] if isinstance(value, ast.Call) and value.args else None
        if isinstance(first, ast.Constant) and isinstance(first.value, str):
            found.append(Target(key, first.value))
    return tuple(found)


def tree_plan(root: Path, registry: rule_registry.Registry, directories: Sequence[Path] = ()) -> Plan:
    """Return the plan of a tree with its builds of the builds.

    Raises:
        PlanError: If a build directory is the build of no configure preset, or its tests do not read
        OSError: If the master loop cannot be read
        python_reader.PythonError: If the master loop or the module of a rule does not parse
    """
    presets = tiers.read(root)
    return plan(root, registry, presets, read_builds(presets, directories), derive_targets(root))


# ── The command ────────────────────────────────────────────────────────────


def show(found: Plan, kind: str | None, tier: str | None) -> int:
    """Print the items and the problems of a plan, and return the exit status of `loop plan`.

    Complexity: linear in the items and the problems.
    """
    is_clean = not found.problems
    for item in found.items:
        shown_tier = str(item.tier) if item.tier is not None else "none"
        if (kind and item.kind != kind) or (tier and shown_tier != tier):
            continue
        if not item.covers:
            is_clean = False
        texts = "; ".join(cover.text for cover in item.covers) or "runs nowhere"
        check_report.write_line(f"{shown_tier:8} {item.kind:11} {item.name}  ({texts})")
    for problem in found.problems:
        check_report.write_line(f"{problem.path}:{problem.line}: {problem.kind}: {problem.message}")
    return ExitCode.OK if is_clean else ExitCode.FINDINGS


def main(argv: list[str]) -> int:
    """Print the plan of the tree (Usage)."""
    parser = cli.parser("loop plan", "Print each item of the plan with its tier.")
    parser.add_argument("--build-dir", type=Path, action="append", default=[], dest="build_dirs")
    parser.add_argument("--kind", choices=[str(item) for item in Kind])
    parser.add_argument("--tier", choices=[*(str(item) for item in tiers.Tier), "none"])
    parser.add_argument("--root", type=Path, default=paths.REPO_ROOT)
    options = parser.parse_args(argv)
    root = options.root.resolve()
    registry = rule_registry.load(root / rule_registry.REGISTRY_PATH)
    try:
        found = tree_plan(root, registry, options.build_dirs)
    except (PlanError, OSError, python_reader.PythonError) as problem:
        check_report.write_line(f"loop plan: {problem}", is_error=True)
        return ExitCode.MISSING_INPUT
    return show(found, options.kind, options.tier)
