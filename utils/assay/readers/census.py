"""census — the translation units of one build, the files that each one reads, and the cost of each one.

Unit
    A unit is one compile that the build or the test run does.
      * An object of the target all: an output of the compile database that
        `ninja -t inputs all` lists.  An object that only another target
        makes (a one-line unit of layer_alone) does not count, so the census
        of a build does not depend on the targets that it built after all.
      * A negative fixture: a test of the build (assay.readers.ctest) whose
        command runs `utils/bin/loop fixture` (fixture_words()).  The driver
        writes the record build/neg-compile/NAME/NAME.inputs after each run,
        and assay.core.record reads it (the records of that module).

Files of a unit
    The files of an object come from the dependency log of Ninja
    (assay.readers.ninja): the source and each header that its compile read.
    A ccache hit records its dependencies too.  The files of a fixture come
    from its record.  Each name resolves to its real path, and a unit counts
    one real path one time.

Cost of a unit
    The cost of an object comes from the record OUTPUT.cost of `loop step`:
    the cost block of a compile, or the last cost that the record of a ccache
    hit keeps.  That last cost is the cost of the compile that made the object
    of the hit, from the cost store (assay.core.cost_store).  The cost of a
    fixture comes from its record.  So the cost of a unit is the cost of the
    real compile of its output, and a sum over the units is the cost of a cold
    build.  The instructions of a unit are those of its
    compiler run: the record of an object gives them also for a ccache miss
    (utils/assay/core/meter.py, a compile through ccache), and the fixture
    driver runs the compiler directly.

Tools
    assay.readers.ninja runs the ninja of the CMake cache of the build, and
    assay.readers.ctest runs its ctest.

Failures
    read_census() raises NotApplicable when an input does not exist by the
    design of the build: the generator is not ninja, the build made only some
    targets, or no fixture ran in the build directory.  It raises CensusError
    when an input exists and cannot be read, or when only some fixtures have a
    record.
"""

from __future__ import annotations

import os
from collections.abc import Callable, Iterable, Mapping, Sequence
from dataclasses import dataclass, field
from pathlib import Path

from assay.core import paths
from assay.core import record as cost_record
from assay.readers import compdb, ctest, ninja

# A reader of the record of a fixture, with the errors of assay.core.record.read_fixture().
type ReadRecord = Callable[[Path], cost_record.FixtureRecord]

# The command of a negative fixture runs the master loop with the subcommand fixture.
FIXTURE_MASTER = "utils/bin/loop"
FIXTURE_SUBCOMMAND = "fixture"
# The number of names that a message lists before it gives only the count.
SHOWN_NAMES = 5
# The start of the name of a file of the build directory and of a file of no tree (file_key()).
BUILD_KEY = "<build>/"
SYSTEM_KEY = "<system>/"
# The target of Ninja that holds each target of a build.
ALL_TARGET = "all"


class NotApplicable(Exception):
    """An input of the census does not exist by the design of the build."""


class CensusError(Exception):
    """An input of the census exists and cannot be read, or it is not whole."""


@dataclass(frozen=True, slots=True)
class Cost:
    """The CPU time and the user instructions of the compiler run of the real compile of a unit, each None when
    unknown."""

    cpu_s: float | None = None
    instructions: int | None = None


@dataclass(slots=True)
class Unit:
    """One compile of the build or of the test run.

    `kind` is "object" or "fixture".  `item` is the object relative to the
    build directory, or the name of the fixture.  `files` holds the real path
    of each file that the compile read, when the census reads the files.
    """

    kind: str
    item: str
    source: str
    cost: Cost
    files: list[str] = field(default_factory=list)


@dataclass(slots=True)
class Census:
    """The units of one build."""

    build_dir: Path
    units: list[Unit]


def shown(path: Path | str, root: Path) -> str:
    """Return a path relative to the root when it is inside the root, else the path itself.

    A reduce of the landing gate calls the function for more than 100,000 paths.  So it compares the texts of the two
    paths, which takes about a sixth of the time of Path.relative_to().
    """
    text, start = str(Path(path)), str(root)
    return "." if text == start else text.removeprefix(start.removesuffix("/") + "/")


def names_text(names: Iterable[str]) -> str:
    """Return the first names of a list and the count of the others, as words for a message."""
    listed = sorted(names)
    head = ", ".join(listed[:SHOWN_NAMES])
    rest = len(listed) - SHOWN_NAMES
    return head + (f" and {rest} more" if rest > 0 else "")


def objects_of_all(build_dir: Path, root: Path, has_objects: bool = True) -> list[tuple[Path, str]]:
    """Return each object of the target all, with its source as a message shows it (objects_of_targets()).

    Raises:
        NotApplicable: If the generator of the build is not Ninja, or an object of all is missing, because the build
            made only some targets
        CensusError: If the compile database or the inputs of all cannot be read
    """
    return objects_of_targets(build_dir, root, (ALL_TARGET,), has_objects)


def objects_of_targets(
    build_dir: Path, root: Path, targets: Sequence[str], has_objects: bool = True
) -> list[tuple[Path, str]]:
    """Return each object of the targets, with its source as a message shows it.

    The objects of a target are the outputs of the compile database that `ninja -t inputs TARGET` lists, also through
    the libraries that the target links.  A build that makes only some targets, such as the build of the vessel
    targets in the landing gate, gives the objects of those targets.  A build of a configuration that only parses has
    no object (`loop syntax`).  For such a build, has_objects is False, and a missing object is no problem.
    Complexity: linear in the rows of the compile database and the inputs of the targets.

    Raises:
        NotApplicable: If the generator of the build is not Ninja, or an object of a target is missing, because the
            build did not make that target
        CensusError: If the compile database or the inputs of a target cannot be read
    """
    shown_targets = " and ".join(targets)
    objects = listed_objects(build_dir, root, targets)
    missing = [path for path in objects if has_objects and not os.path.isfile(path)]
    if missing:
        raise NotApplicable(
            f"{len(missing)} of the {len(objects)} objects of the target {shown_targets} do not exist, so the "
            f"build made only some targets: {names_text(shown(path, build_dir) for path in missing)}"
        )
    return [(Path(path), source) for path, source in sorted(objects.items())]


@dataclass(frozen=True, slots=True)
class PathObjects:
    """The objects of a partial read (objects_within()): each object under the paths that the build made, and the
    count of the objects under the paths that the targets list."""

    objects: list[tuple[Path, str]]
    total: int


def is_within(source: str, paths: Sequence[str]) -> bool:
    """Tell if a source as a message shows it is one of the paths, or a file under one of them.

    A path names a file or a directory, with or without a slash at its end.  Complexity: linear in the paths.
    """
    return any(source == path.rstrip("/") or source.startswith(path.rstrip("/") + "/") for path in paths)


def objects_within(
    build_dir: Path, root: Path, targets: Sequence[str], paths: Sequence[str], has_objects: bool = True
) -> PathObjects:
    """Return the objects of the targets whose source is under the paths, for a build that made only some of them.

    The read is partial: an object under the paths that the build did not make is no problem, and the result counts
    each object under the paths that the targets list.  A build of a configuration that only parses has no object,
    and each of its objects under the paths counts as made.  Complexity: linear in the rows of the compile database
    and the inputs of the targets.

    Raises:
        NotApplicable: If the generator of the build is not Ninja
        CensusError: If the compile database or the inputs of a target cannot be read
    """
    under = {
        path: source for path, source in listed_objects(build_dir, root, targets).items() if is_within(source, paths)
    }
    made = [(Path(path), source) for path, source in sorted(under.items()) if not has_objects or os.path.isfile(path)]
    return PathObjects(made, len(under))


def listed_objects(build_dir: Path, root: Path, targets: Sequence[str]) -> dict[str, str]:
    """Return each object of the targets that the compile database lists, with its source as a message shows it.

    Complexity: linear in the rows of the compile database and the inputs of the targets.

    Raises:
        NotApplicable: If the generator of the build is not Ninja
        CensusError: If the compile database or the inputs of a target cannot be read, or no row of the database is an
            input of the targets
    """
    shown_targets = " and ".join(targets)
    try:
        inputs = {os.path.normpath(os.path.join(build_dir, name)) for name in ninja.inputs(build_dir, *targets)}
    except ninja.NotNinja as problem:
        raise NotApplicable(str(problem)) from None
    except ninja.NinjaError as problem:
        raise CensusError(f"the inputs of the target {shown_targets} cannot be read: {problem}") from None
    database = compdb.database_file(build_dir)
    try:
        compiles = compdb.entries(build_dir)
    except compdb.CompdbError as problem:
        raise CensusError(f"the compile database cannot be read: {problem}") from None
    objects: dict[str, str] = {}
    for compile_entry in compiles:
        if compile_entry.output is None:
            raise CensusError(
                f"the row of {compile_entry.file} in {database} has no output field.  CMake 3.20 or "
                f"a subsequent version writes it"
            )
        output = str(compile_entry.output)
        if output in inputs:
            objects[output] = shown(os.path.normpath(compile_entry.file), root)
    if not objects:
        raise CensusError(f"no row of {database} is an input of the target {shown_targets}")
    return objects


def read_dependencies(build_dir: Path, keys: list[str]) -> dict[str, tuple[str, ...]]:
    """Read the files of the list of each object from the dependency log of Ninja.

    Complexity: linear in the length of the output of the log.

    Raises:
        NotApplicable: If the generator of the build is not Ninja
        CensusError: If ninja fails, or the log holds no VALID list with a file for an object
    """
    try:
        lists = ninja.deps(build_dir, keys)
    except ninja.NotNinja as problem:
        raise NotApplicable(str(problem)) from None
    except ninja.NinjaError as problem:
        raise CensusError(f"the dependency log of Ninja cannot be read: {problem}") from None
    bad = [key for key in keys if lists[key].state != ninja.DepsState.VALID or not lists[key].files]
    if bad:
        first = lists[min(bad)]
        raise CensusError(
            f"the dependency log of Ninja holds no VALID list of {len(bad)} objects: {names_text(bad)}.  The list of "
            f"the first one is {first.state}{f' ({first.why})' if first.why else ''}.  Build them again"
        )
    return {key: lists[key].files for key in keys}


def object_dependencies(build_dir: Path, root: Path) -> dict[str, tuple[str, ...]]:
    """Read the files of the list of each object of the build, as read_census() does.

    Raises:
        NotApplicable: If the generator of the build is not Ninja, or the build did not make a target
        CensusError: As objects_of_all() and read_dependencies()
    """
    return read_dependencies(build_dir, [shown(path, build_dir) for path, _ in objects_of_all(build_dir, root)])


def object_cost(path: Path) -> Cost:
    """Return the cost of the real compile of one object, from its record (assay.core.record).

    An object with no record, or with a record that cannot be read, has an unknown cost.
    """
    try:
        record = cost_record.read_of(path)
    except cost_record.RecordError:
        return Cost()
    block = record.real_cost
    return Cost() if block is None else Cost(block.cpu_s, block.compiler_instructions)


def fixtures_of(build_dir: Path) -> list[tuple[str, str]]:
    """Return the name and the source of each negative fixture of the build, from the test list (assay.readers.ctest).

    Raises:
        CensusError: If ctest cannot list the tests, or a fixture command does not have the form of the driver
    """
    try:
        tests = ctest.tests(build_dir)
    except ctest.CtestError as problem:
        raise CensusError(f"the test list of ctest cannot be read: {problem}") from None
    fixtures: list[tuple[str, str]] = []
    for test in tests:
        rest = fixture_words(list(test.command))
        if rest is None:
            continue
        if rest[:1] == ["--warnings-dir"]:
            rest = rest[2:]
        if len(rest) < 3:
            raise CensusError(
                f"the command of the test {test.name} runs `loop {FIXTURE_SUBCOMMAND}` with no "
                f"build directory, source and fixture name"
            )
        fixtures.append((rest[2], rest[1]))
    return fixtures


def fixture_words(command: list[str]) -> list[str] | None:
    """Return the words after `utils/bin/loop fixture` of a test command, or None when the command runs no fixture.

    Complexity: O(n) for n words.

    Args:
        command: The words of the command of one test

    Returns:
        The words that the fixture driver gets, or None
    """
    for index, word in enumerate(command[:-1]):
        if (word == FIXTURE_MASTER or word.endswith(f"/{FIXTURE_MASTER}")) and command[index + 1] == FIXTURE_SUBCOMMAND:
            return command[index + 2 :]
    return None


def read_fixture(
    build_dir: Path,
    name: str,
    source: str,
    root: Path,
    read_files: bool,
    read_record: ReadRecord = cost_record.read_fixture,
) -> tuple[Unit | None, list[str] | None, str]:
    """Read the record of one fixture with `read_record`.

    Returns:
        The unit and its file names, or None and None with the reason that the record cannot count ("missing" for
        no record)
    """
    path = Path(cost_record.fixture_record_file(build_dir, name))
    try:
        record = read_record(path)
    except cost_record.MissingRecord:
        return None, None, "missing"
    except cost_record.RecordError as problem:
        return None, None, str(problem)
    if record.inputs is None:
        return None, None, f"the record {path} says that the driver does not know the files of the compile"
    names = list(record.inputs) if read_files else None
    if read_files and not names:
        return None, None, f"the record {path} names no file"
    return Unit("fixture", name, shown(source, root), Cost(record.cpu_s, record.instructions)), names, ""


def read_census(
    build_dir: Path,
    root: Path,
    read_files: bool = True,
    read_costs: bool = True,
    fixtures: Sequence[tuple[str, str]] | None = None,
    dependencies: Callable[[], Mapping[str, tuple[str, ...]]] | None = None,
    read_record: ReadRecord = cost_record.read_fixture,
) -> Census:
    """Read the units of one build, and with read_files the real path of each file that they read.

    Without read_costs, each object has an unknown cost, and the function reads no record of an object.
    A stat of each real path makes sure that the file is there.  A caller that read a part already gives it:
    `fixtures` holds the name and the source of each fixture (fixtures_of()), `dependencies` gives the result of
    object_dependencies(), and `read_record` gives the record of a path.  Complexity: linear in the total length of the
    file lists, with one realpath and one stat for each distinct name.

    Raises:
        NotApplicable: If an input does not exist by the design of the build
        CensusError: If an input exists and cannot be read, or only some fixtures have a record
    """
    objects = objects_of_all(build_dir, root)
    units: list[Unit] = [
        Unit("object", shown(path, build_dir), source, object_cost(path) if read_costs else Cost())
        for path, source in objects
    ]
    names_of: list[Sequence[str]] = []
    if read_files:
        lists = dependencies() if dependencies is not None else {}
        if not all(unit.item in lists for unit in units):
            lists = read_dependencies(build_dir, [unit.item for unit in units])
        names_of = [lists[unit.item] for unit in units]
    fixtures = fixtures_of(build_dir) if fixtures is None else list(fixtures)
    missing: list[str] = []
    problems: list[str] = []
    for name, source in fixtures:
        unit, names, reason = read_fixture(build_dir, name, source, root, read_files, read_record)
        if unit is None:
            (missing if reason == "missing" else problems).append(name if reason == "missing" else reason)
            continue
        units.append(unit)
        if names is not None:
            names_of.append(names)
    if fixtures and len(missing) == len(fixtures):
        raise NotApplicable(
            f"no fixture of the build has a record, because the fixtures did not run in this build "
            f"directory.  The record is {cost_record.fixture_record_file('', 'NAME')}, and ctest -R '^neg_' "
            f"writes it"
        )
    if missing:
        raise CensusError(
            f"{len(missing)} of the {len(fixtures)} fixtures have no record, because they did not run "
            f"in this build directory: {names_text(missing)}.  Run every fixture, then the check"
        )
    if problems:
        raise CensusError(f"{len(problems)} fixture records cannot count.  The first: {problems[0]}")
    if read_files:
        real_paths = paths.RealPaths()
        resolved: dict[str, str] = {}
        stated: set[str] = set()
        for unit, unit_names in zip(units, names_of, strict=True):
            # A build gives more than two million names of about twenty thousand files.  So the loop in Python takes
            # only each new name, and the built-in types do the rest.
            for name in sorted(set(unit_names).difference(resolved)):
                real = resolved[name] = real_paths.of(os.path.join(build_dir, name))
                if real not in stated:
                    try:
                        os.stat(real)
                        stated.add(real)
                    except OSError as problem:
                        raise CensusError(
                            f"the file {real}, which the compile of {unit.item} read, cannot be "
                            f"read ({problem}).  Build the tree and run the fixtures again"
                        ) from None
            unit.files = list(dict.fromkeys(map(resolved.__getitem__, unit_names)))
    return Census(build_dir, units)


def file_key(real: str, root: Path, build_dir: Path) -> str:
    """Return the name of a file in a ledger, which does not depend on the host.

    A file of the build directory is <build>/PATH, a file of the tree is its
    path in the tree, and another file is <system>/PATH after the first
    include/ component of its path, for example <system>/c++/16.2.1/tuple.
    """
    path = Path(real)
    if path.is_relative_to(build_dir):
        return f"{BUILD_KEY}{path.relative_to(build_dir).as_posix()}"
    if path.is_relative_to(root):
        return path.relative_to(root).as_posix()
    _, marker, tail = real.partition("/include/")
    return f"{SYSTEM_KEY}{tail}" if marker else real
