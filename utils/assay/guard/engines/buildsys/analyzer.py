"""analyzer — the findings of GCC -fanalyzer in an analyzer build, counted for each directory and kind.

Build
    The preset analyzer of CMakePresets.json configures a build with
    CRUCIBLE_ANALYZER=ON.  CMakeLists.txt then compiles each consumer of the
    dialect with -fanalyzer, the -Wanalyzer options and SARIF_OPTION.  GCC
    writes the diagnostics of each such compile into a SARIF file beside its
    object, and it prints the text output too.  The name of the file is the
    object less its suffix .o, plus the suffix of the source and .sarif: the
    object test.cpp.o of test.cpp gives test.cpp.cpp.sarif (sarif_path()).
    The preset compiles with no ccache, because a ccache hit gives back the
    text of the warnings and no SARIF file.

Rule
    The rule reads the SARIF file of each compile of the compile database
    whose words hold SARIF_OPTION, with read_results() of
    assay.readers.sarif: the results alone, because a related location of
    an analyzer result has no property gcc/kind.  Each warning of
    an option -Wanalyzer-KIND at a file of the source root is a finding of the
    kind KIND.  The rule resolves the links of a path, so a file that a
    compile opens through the links of layer-roots/ of the build is a file of
    the source root.  A warning at a file outside the source root, such as a
    header of the standard library, gives no finding.  A place is the file,
    the line, the column and the kind, and each place gives one finding.  So a
    place of a header that many units include counts one time.  The rule
    refuses:
      KIND        a count of a directory and a kind above its row, and a
                  directory and a kind with a finding and no row
      no-sarif    a compile whose object is there and whose SARIF file is
                  not.  The compile ran through a cache or with other options,
                  so the rule cannot read its findings
      unreadable  a SARIF file that the reader refuses
    No ledger row admits a finding of no-sarif or unreadable.  A compile with
    no object, which did not run or failed, gives no finding of no-sarif, and
    the rule reads its SARIF file when the file is there.

Ledger
    The ledger counts the findings of each directory and kind, as the rule
    quarantine does.  The directory of a file is its parent directory with
    '/' at its end (directory_of()).  A row holds no entity and no line, so a
    change that only moves code in a directory keeps each row.  A correction
    of a place lowers its row through `guard write --rule analyzer
    --build-dir BUILD`.

Applies
    The rule judges only a build whose CMake cache gives CRUCIBLE_ANALYZER
    the value ON.  It raises NotApplicable for each other build, so the test
    guard_analyzer of each other build exits 77.  The nightly entry runs the
    rule after the job of the preset analyzer (the step analyzer of
    assay.loop.plan).

Plants
    plant_context() makes the planted build of a plant
    (assay.guard.engines.buildsys.planted).  Its build.txt gives the cache
    entry and each compile with its words.  Then plant_context() runs each
    compile of the planted database whose words hold SARIF_OPTION, so the
    patched compiler writes the real object and the real SARIF file, and the
    witness reads what GCC writes.  applies() raises NotApplicable when no
    variable names the patched compiler, and the witness then exits 77.

Complexity: linear in the bytes of the SARIF files, plus one compile of each analyzer unit of a plant.
"""

import os
from pathlib import Path, PurePosixPath

from assay.core import proc, testing
from assay.core import report as check_report
from assay.guard.engines.buildsys import planted
from assay.guard.engines.buildsys.runner import BuildContext
from assay.guard.engines.meta import runner as meta_runner
from assay.readers import cmake as cmake_reader
from assay.readers import compdb, sarif

RULE = "analyzer"
SARIF_OPTION = "-fdiagnostics-add-output=sarif"
SARIF_SUFFIX = ".sarif"
OBJECT_SUFFIX = ".o"
ANALYZER_OPTION = "-Wanalyzer-"
ANALYZER_VARIABLE = "CRUCIBLE_ANALYZER"
# The values of a CMake cache entry that mean ON, in uppercase.
ON_VALUES = frozenset({"ON", "TRUE", "YES", "Y", "1"})
NO_SARIF_KIND = "no-sarif"
UNREADABLE_KIND = "unreadable"
# The kinds of the findings that no ledger row admits (assay.guard.engines.meta.runner, the refused kinds).
REFUSED_KINDS = frozenset({NO_SARIF_KIND, UNREADABLE_KIND})
# The directory of a file at the root of the tree (directory_of()).
ROOT_DIRECTORY = "./"


def directory_of(path: str) -> str:
    """Return the directory of a file of the ledger: its parent directory with '/' at its end (the ledger)."""
    parent, slash, _ = path.rpartition("/")
    return f"{parent}/" if slash else ROOT_DIRECTORY


def sarif_path(entry: compdb.CompileEntry) -> Path | None:
    """Return the SARIF file that GCC writes for a compile, or None for a compile with no object of the suffix .o.

    The file is the object less .o, plus the suffix of the source, plus .sarif (the build).
    """
    if entry.output is None or not entry.output.endswith(OBJECT_SUFFIX):
        return None
    return Path(entry.output.removesuffix(OBJECT_SUFFIX) + PurePosixPath(entry.file).suffix + SARIF_SUFFIX)


def is_analyzer_build(build: Path) -> bool:
    """Return True when the CMake cache of a build gives CRUCIBLE_ANALYZER the value ON (the applies)."""
    try:
        value = cmake_reader.cache_value(build, ANALYZER_VARIABLE)
    except cmake_reader.CmakeError:
        return False
    return value is not None and value.upper() in ON_VALUES


def source_file(path: str, directory: str, root: Path) -> str | None:
    """Return the path of a file of a record relative to the source root, or None for a file outside it.

    A relative path of a record is relative to the directory of its compile, and the links of a path resolve.
    """
    absolute = path if os.path.isabs(path) else os.path.join(directory, path)
    relative = os.path.relpath(os.path.realpath(absolute), root)
    if relative == os.curdir or relative.startswith(os.pardir + os.sep) or relative == os.pardir:
        return None
    return PurePosixPath(relative).as_posix()


def compile_name(entry: compdb.CompileEntry, root: Path) -> str:
    """Return the source of a compile relative to the source root, or its absolute path for a source outside it."""
    return source_file(entry.file, entry.directory, root) or entry.file


def findings(context: BuildContext) -> list[check_report.Finding]:
    """Give one finding for each place of a warning of the analyzer, and an error for each SARIF file that is missing.

    Raises:
        NotApplicable: If the call gives no build directory, or the build is not an analyzer build
    """
    build = context.require_build()
    if not is_analyzer_build(build):
        raise meta_runner.NotApplicable(
            f"the build {build} is not an analyzer build: its CMake cache does not give {ANALYZER_VARIABLE} the "
            f"value ON"
        )
    root = Path(os.path.realpath(context.root))
    places: dict[tuple[str, int, int, str], str] = {}
    found: list[check_report.Finding] = []
    for entry in context.entries():
        path = sarif_path(entry)
        if path is None or SARIF_OPTION not in entry.argv():
            continue
        if not path.is_file():
            if entry.output is not None and Path(entry.output).is_file():
                found.append(
                    check_report.Finding(
                        "error",
                        compile_name(entry, root),
                        0,
                        RULE,
                        f"the compile of the object {entry.output} wrote no SARIF file {path.name}, so the rule "
                        f"cannot read its findings.  Compile the analyzer build with no ccache "
                        f"(CRUCIBLE_USE_CCACHE=OFF), and give each analyzer compile {SARIF_OPTION}",
                        NO_SARIF_KIND,
                    )
                )
            continue
        try:
            records = sarif.read_results(path)
        except (sarif.SarifError, OSError) as problem:
            found.append(
                check_report.Finding(
                    "error",
                    compile_name(entry, root),
                    0,
                    RULE,
                    f"the SARIF file {path} does not read: {problem}.  Compile the unit again",
                    UNREADABLE_KIND,
                )
            )
            continue
        for record in records:
            if record.kind != sarif.Kind.WARNING or not record.option.startswith(ANALYZER_OPTION):
                continue
            file = source_file(record.path, entry.directory, root)
            if file is not None:
                key = (file, record.line, record.column, record.option.removeprefix(ANALYZER_OPTION))
                places.setdefault(key, record.message)
    for (file, line, column, kind), message in sorted(places.items()):
        found.append(
            check_report.Finding(
                "error",
                directory_of(file),
                line,
                RULE,
                f"{file}:{line}:{column}: {message} [{ANALYZER_OPTION}{kind}].  Correct the code that the analyzer "
                f"reads, or give the count of the directory and the kind a row with its reason",
                kind,
            )
        )
    return found


def applies() -> None:
    """Raise NotApplicable when no variable names the patched compiler, which the plants need (the plants)."""
    if not testing.patched_compiler():
        raise meta_runner.NotApplicable("no variable names the patched compiler, and each plant compiles a unit")


def plant_context(plant: Path, scratch: Path) -> BuildContext:
    """Make the planted build of a plant, and run each of its analyzer compiles with the patched compiler (the plants).

    Raises:
        NotApplicable: If build.txt does not read, or an analyzer compile of the plant cannot run
    """
    context = planted.plant_context(plant, scratch)
    if context.build_dir is None:
        return context
    for entry in context.entries():
        words = entry.argv()
        if SARIF_OPTION not in words:
            continue
        try:
            proc.run(proc.Command(list(words), timeout_s=proc.TOOL_S, cwd=entry.directory))
        except (proc.CannotStart, proc.TimedOut) as problem:
            raise meta_runner.NotApplicable(f"the analyzer compile of {entry.file} cannot run: {problem}") from None
    return context
