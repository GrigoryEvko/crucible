"""The test of the stamps of the quarantine plugin through the build and the compiler cache.

The project
    The test plants a small project with a rule table of its own.  The
    project calls cmake/Ccache.cmake and utils/tools/quarantine/Quarantine.cmake
    as the root CMakeLists.txt does, so it has the plugin, the stamps
    (assay.loop.stamps), the refresh and the options of ccache of a real build.
    It takes a copy of the plugin of the build that runs the test.  Each unit
    reads one name or one file of a local row:

        trait   specializes fixy::Trait, which a home row names
        paste   specializes fixy::Pasted, whose name no file spells, because
                a macro pastes it.  A home row names it too
        key     reads the class fixy::Key of a witness row
        door    reads a header with a path of its own in a layer row
        lang    reads a header with a path of its own in a language row
        closure reads a closure of the base that a macro makes.  The closure has
                no name, so no local row can name it
        plain   reads no such file, and it has a finding

The cases
    Each group of cases has a project and a cache of its own.
    The test builds each unit again after each change of a row, with no object
    on disk, and it reads which units the cache compiled.  These must be the
    units that can use the changed row, and each other unit must hit.  A unit
    with a pasted name can use each local row.  The test also builds a copy of
    the project at a different path, and each unit must hit there.
    Then it compiles a unit with a fact file that is not current, and one with
    no fact file.  Each one must still get the finding of its home row.  A
    header that comes, that gets a different name and that goes away must not
    stop the build, and its fact file must follow it.

ASSAY_TEST_CXX names the compiler, and ASSAY_TEST_BUILD_DIR the build with
the plugin.  ASSAY_TEST_CMAKE and ASSAY_TEST_NINJA name the tools.  With no
ccache on PATH, the test writes a skip line.

`guard selftest tests.loop.test_stamp_cache` runs the test.
"""

import functools
import os
import shutil
import sys
import tempfile
from collections.abc import Callable
from dataclasses import dataclass, replace
from pathlib import Path

from assay.core import proc, testing
from assay.core import report as check_report
from assay.core.paths import REPO_ROOT
from assay.loop import stamps
from assay.readers import compdb, sections

TOOLS = ("ASSAY_TEST_CXX", "ASSAY_TEST_BUILD_DIR", "ASSAY_TEST_CMAKE", "ASSAY_TEST_NINJA")
UNITS = ("trait", "paste", "key", "door", "lang", "closure", "plain")
PROJECT = """cmake_minimum_required(VERSION 3.27)
include("@TREE@/cmake/Ccache.cmake")
crucible_ccache_before_project()
project(stamp_cache LANGUAGES CXX)
set(CRUCIBLE_REAL_CXX "${CMAKE_CXX_COMPILER}")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
crucible_ccache_after_project()
crucible_relocatable_objects()
set(CRUCIBLE_RULE_TABLE "${CMAKE_SOURCE_DIR}/rules.txt")
include("@TREE@/cmake/TestLauncher.cmake")
include("@TREE@/utils/tools/quarantine/Quarantine.cmake")
foreach(unit @UNITS@)
  add_library(${unit} OBJECT app/${unit}.cpp)
  target_include_directories(${unit} PRIVATE include)
endforeach()
"""
RULES = """layer low 0 include/low/
layer mid 1 include/mid/ include/low/Door.h
quarantine app/
language low include/low/core/ include/low/Lang.h
enforce app/plain.cpp report
home trait fixy::Trait include/low/Trait.h | a planted home
home trait fixy::Pasted include/low/Pasted.h | a planted home
witness <low/Key.h> private | fixy::Key | fixy::Key{}
"""
FILES = {
    "include/low/Trait.h": "#pragma once\nnamespace fixy { template <class T> struct Trait { }; }\n",
    "include/low/Pasted.h": "#pragma once\n#define LOW_JOIN(left, right) left##right\n"
    "namespace fixy { template <class T> struct LOW_JOIN(Pas, ted) { }; }\n",
    "include/low/Key.h": "#pragma once\nnamespace fixy { class Key { }; }\n",
    "include/low/Door.h": "#pragma once\nnamespace fixy { inline int read_door() { return 1; } }\n",
    "include/low/Lang.h": "#pragma once\nnamespace fixy { inline int read_language() { return 1; } }\n",
    "include/low/Closure.h": "#pragma once\n#define LOW_CLOSURE [] { return 1; }\n"
    "namespace fixy { template <class T = decltype(LOW_CLOSURE)> struct Branded { }; }\n",
    "app/closure.cpp": "#include <low/Closure.h>\nfixy::Branded<> branded_value;\n",
    "app/trait.cpp": "#include <low/Trait.h>\ntemplate <> struct fixy::Trait<int> { };\n",
    "app/paste.cpp": "#include <low/Pasted.h>\ntemplate <> struct fixy::LOW_JOIN(Pas, ted)<int> { };\n",
    "app/key.cpp": "#include <low/Key.h>\nint read_key(const fixy::Key&) { return 1; }\n",
    "app/door.cpp": "#include <low/Door.h>\nint use_door() { return fixy::read_door(); }\n",
    "app/lang.cpp": "#include <low/Lang.h>\nint use_language() { return fixy::read_language(); }\n",
    "app/plain.cpp": "int* plain_pointer = nullptr;\n",
}
# One change of a row of each local kind, and the units that the change compiles again.
LOCAL_CHANGES = (
    ("home", "fixy::Trait include/low/Trait.h", "fixy::Trait include/low/Trait.h include/low/", {"trait", "paste"}),
    ("home of a pasted name", "fixy::Pasted include/low/Pasted.h", "fixy::Pasted include/low/", {"paste"}),
    ("witness", "fixy::Key | fixy::Key{}", "fixy::Lock | fixy::Lock{}", {"key", "paste"}),
    ("layer", "include/mid/ include/low/Door.h", "include/mid/", {"door", "paste"}),
    ("language", "include/low/core/ include/low/Lang.h", "include/low/core/", {"lang", "paste"}),
    ("enforce", "enforce app/plain.cpp report", "enforce app/plain.cpp error include", {"plain"}),
)
# One row of some global kinds.  The self-test of loop.stamps changes each word of each kind (KIND_SAMPLES).
GLOBAL_ROWS = (
    "allow low <cstdint>",
    "region PROBE: app/ | a planted place",
    "primitive fixy::raw_syscall | a planted primitive",
    "deny brk | a planted denied call",
)


@dataclass(frozen=True, slots=True)
class Project:
    """One planted project: its source root, and the environment and the tools of its builds."""

    root: Path
    environment: dict[str, str]
    cmake: str
    ninja: str
    cxx: str

    @property
    def build_dir(self) -> Path:
        """The build directory, inside the source root as in the tree."""
        return self.root / "build"

    def write_rules(self, text: str) -> None:
        """Write the rule table."""
        (self.root / "rules.txt").write_text(text, encoding="utf-8")

    def plant(self, plugin_dir: Path) -> None:
        """Write the files of the project, and give it a copy of the plugin of PLUGIN_DIR."""
        units = " ".join(UNITS)
        for relative, text in {
            **FILES,
            "CMakeLists.txt": PROJECT.replace("@TREE@", REPO_ROOT.as_posix()).replace("@UNITS@", units),
            "rules.txt": RULES,
        }.items():
            (self.root / relative).parent.mkdir(parents=True, exist_ok=True)
            (self.root / relative).write_text(text, encoding="utf-8")
        (self.build_dir / "quarantine").mkdir(parents=True)
        for name in ("crucible_quarantine.so", "crucible_quarantine.so.key"):
            shutil.copy2(plugin_dir / name, self.build_dir / "quarantine" / name)

    def run(self, command: list[str], log: Path | None = None) -> proc.Completed:
        """Run a command in the root, with LOG as the stats log of ccache."""
        extra = {"CCACHE_STATSLOG": str(log)} if log is not None else {}
        return proc.run(proc.Command(command, timeout_s=proc.TOOL_S, cwd=self.root, env={**self.environment, **extra}))

    def configure(self) -> proc.Completed:
        """Configure the project."""
        return self.run(
            [
                self.cmake, "-S", str(self.root), "-B", str(self.build_dir), "-G", "Ninja",
                f"-DCMAKE_MAKE_PROGRAM={self.ninja}", f"-DCMAKE_CXX_COMPILER={self.cxx}", "-DCMAKE_BUILD_TYPE=Debug",
                "-DCRUCIBLE_USE_CCACHE=ON",
            ]
        )  # fmt: skip

    def builds(self) -> bool:
        """Build the project with the objects on disk, and say if the build goes on and the next one has no work."""
        command = [self.ninja, "-C", str(self.build_dir)]
        return self.run(command).exit == 0 and "no work to do" in self.run(command).out

    def missed_units(self) -> set[str]:
        """Compile each unit with no object on disk, and return the units that the cache did not hold.

        Raises:
            RuntimeError: If a step of the build fails, or ccache did not see each unit one time
        """
        log = self.root / "stats.log"
        log.unlink(missing_ok=True)
        for arguments in (["-t", "clean"], []):
            done = self.run([self.ninja, "-C", str(self.build_dir), *arguments], log)
            if done.exit != 0:
                raise RuntimeError(f"ninja {' '.join(arguments)} failed:\n{done.out}{done.err}")
        results = unit_results(log)
        if results.keys() != set(UNITS):
            raise RuntimeError(f"ccache saw the units {sorted(results)}")
        return {unit for unit, is_hit in results.items() if not is_hit}

    def object_of(self, unit: str) -> Path:
        """Return the object of a unit."""
        return self.build_dir / "CMakeFiles" / f"{unit}.dir" / "app" / f"{unit}.cpp.o"

    def home_kinds(self, unit: str) -> set[str]:
        """Return the kinds of the findings of the rule home in the object of a unit."""
        section = sections.read(self.object_of(unit))
        return {finding.kind for finding in section.findings if finding.rule == "home"} if section else set()

    def compile_alone(self, unit: str) -> str:
        """Compile a unit with its command and with no refresh, and return its dependency file.

        Raises:
            RuntimeError: If the compile fails
        """
        entry = next(entry for entry in compdb.entries(self.build_dir) if entry.file.endswith(f"/{unit}.cpp"))
        depfile = self.root / f"{unit}.d"
        words = entry.argv()
        command = [*words[words.index(self.cxx) :], "-MD", "-MF", str(depfile)]
        done = proc.run(proc.Command(command, timeout_s=proc.QUICK_S, cwd=Path(entry.directory), env=self.environment))
        if done.exit != 0:
            raise RuntimeError(f"the compile of {unit} failed:\n{done.err}")
        return depfile.read_text(encoding="utf-8")


def unit_results(log: Path) -> dict[str, bool]:
    """Return whether each unit of a stats log of ccache is a hit, by its name.  A comment line names the source."""
    results: dict[str, bool] = {}
    unit = ""
    for line in log.read_text(encoding="utf-8").splitlines() if log.is_file() else ():
        if line.startswith("#"):
            unit = Path(line[1:].strip()).stem
        elif line in ("direct_cache_hit", "preprocessed_cache_hit", "cache_miss"):
            results[unit] = line != "cache_miss"
    return results


def on_project(cases: Callable[[testing.Expect, Project], None]) -> testing.Group:
    """Return the group of cases that runs `cases` on a planted project whose cache holds each unit.

    Each group has a project and a cache of its own, so the groups can run at the same time.
    """

    @functools.wraps(cases)
    def group(expect: testing.Expect) -> None:
        """Plant, configure and build the project, and run the cases on it."""
        if shutil.which("ccache") is None:
            check_report.write_line("  skip the cache cases: ccache is not on PATH")
            return
        cxx, build_dir, cmake, ninja = (os.environ.get(name, "") for name in TOOLS)
        expect(f"the environment gives {', '.join(TOOLS)}", all((cxx, build_dir, cmake, ninja)))
        if not all((cxx, build_dir, cmake, ninja)):
            return
        with tempfile.TemporaryDirectory(prefix="stamp-cache-") as scratch:
            work = Path(scratch).resolve()
            (work / "ccache.conf").write_text("sloppiness = include_file_ctime, include_file_mtime\n", encoding="utf-8")
            environment = proc.environment(
                {"CCACHE_DIR": str(work / "cache"), "CCACHE_CONFIGPATH": str(work / "ccache.conf")}
            )
            project = Project(work / "first", environment, cmake, ninja, cxx)
            project.plant(Path(build_dir) / "quarantine")
            done = project.configure()
            expect("the project configures", done.exit == 0)
            if done.exit != 0:
                check_report.write_line(done.out + done.err)
                return
            expect("the first build compiles each unit", project.missed_units() == set(UNITS))
            cases(expect, project)

    return group


def copy_cases(expect: testing.Expect, project: Project) -> None:
    """Read the findings of the first build, and build a copy of the project at a different path."""
    kinds = project.home_kinds("trait")
    expect(
        "a specialization outside the home of its template is a finding, also with a pasted name",
        bool(kinds) and project.home_kinds("paste") == kinds,
    )
    # The plugin of the first project is current after its configure, also when that of the build was not.
    other = replace(project, root=project.root.parent / "a" / "deeper" / "second")
    other.plant(project.build_dir / "quarantine")
    expect("the copy at a different path configures", other.configure().exit == 0)
    expect("each unit of the copy at a different path hits", other.missed_units() == set())


def local_cases(expect: testing.Expect, project: Project) -> None:
    """Build the project after each change of a local row, and compare the units that compiled with those that see it."""
    for name, before, after, units in LOCAL_CHANGES:
        project.write_rules(RULES.replace(before, after))
        missed = project.missed_units()
        expect(f"a changed row of the kind {name} compiles {sorted(units)}: {sorted(missed)}", missed == units)
    project.write_rules(RULES)
    expect("the first rows again hit in each unit", project.missed_units() == set())


def global_cases(expect: testing.Expect, project: Project) -> None:
    """Build the project with each new global row, which each unit reads."""
    for row in GLOBAL_ROWS:
        project.write_rules(f"{RULES}{row}\n")
        expect(f"a new global row compiles each unit: {row}", project.missed_units() == set(UNITS))


def fact_cases(expect: testing.Expect, project: Project) -> None:
    """Compile units whose fact files change, are not current, and are not there."""
    plain, facts = project.root / "app" / "plain.cpp", project.build_dir / "quarantine" / stamps.FACTS_DIRECTORY / "app"
    local = f"quarantine/{stamps.LOCAL_FILE}"
    specialization = FILES["app/trait.cpp"]
    # The cache holds each unit under the first rows and under a changed home row, before a file changes.
    _, before, after, _ = LOCAL_CHANGES[0]
    changed_rules = RULES.replace(before, after)
    for rules in (changed_rules, RULES):
        project.write_rules(rules)
        project.missed_units()

    plain.write_text(specialization, encoding="utf-8")
    text = project.compile_alone("plain")
    expect("a unit with a fact file that is not current reads each local row", local in text)
    expect("and it gets the finding of the home row", project.home_kinds("plain") == project.home_kinds("trait"))

    expect("a build after the edit compiles the unit", project.missed_units() == {"plain"})
    text = project.compile_alone("plain")
    expect(
        "after the refresh of the build, the unit reads its fact file and not each local row",
        local not in text and "files/app/plain.cpp" in text,
    )
    expect("and it gets the finding of the home row again", project.home_kinds("plain") == project.home_kinds("trait"))
    project.write_rules(changed_rules)
    expect("a changed home row now compiles the edited unit", project.missed_units() == {"plain"})
    project.write_rules(RULES)
    project.missed_units()

    # A move to a different commit adds, renames and removes files in an old build directory.
    header, renamed = project.root / "include" / "low" / "Extra.h", project.root / "include" / "low" / "Other.h"
    held = project.build_dir / "quarantine" / stamps.FACTS_DIRECTORY / "include" / "low"
    header.write_text("// Key\n", encoding="utf-8")
    expect("a build after a new header writes its fact file", project.builds() and (held / "Extra.h").is_file())
    header.rename(renamed)
    expect(
        "a build after a rename goes on and moves the fact file",
        project.builds() and (held / "Other.h").is_file() and not (held / "Extra.h").exists(),
    )
    renamed.unlink()
    expect("a build after a header goes away goes on", project.builds() and not (held / "Other.h").exists())

    (facts / "trait.cpp").unlink()
    text = project.compile_alone("trait")
    expect("a unit with no fact file reads each local row", local in text)
    expect("and it gets the finding of the home row", bool(project.home_kinds("trait")))


def main(argv: list[str]) -> int:
    """Run each case, or those of one part, and write one line for each."""
    groups = tuple(map(on_project, (copy_cases, local_cases, global_cases, fact_cases)))
    return testing.run(__name__.removeprefix("assay."), argv, groups)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
