"""Test the store, the cost budget, the test record, the rule of the reason and the plugin handling of `loop fixture`.

`guard selftest tests.loop.test_fixture --cxx COMPILER --build-dir DIR [--part K/N]`
runs the test.  Each check makes a small tree of headers, fixtures and a
compile database in a temporary directory, with a store of its own.  It runs
the driver as CTest does,
and it reads the lines that the driver writes about the store.  Each check
compiles with the compiler that `--cxx` names.  `--build-dir` names the build
directory of the tree, whose compile database gives the quarantine plugin of
the build and its flags.  The exit code is 0 when each check passes, 1 when a
check fails, and 3 when the compiler cannot run or when the host cannot give
the condition of each check of the part.

With `--part K/N`, the test runs only the checks whose position modulo N is K.
CTest runs each part as one test, so the parts run at the same time.  N must be
at least the number of checks, so each part runs one check.  Part 0 also
checks the parse of a dependency file, of a search list and of a list of the
loader, the search roots, the compile environment, and the errors that no
regex reaches.

The store refuses a result while an input of the compile changed in its
settle period.  Each check waits for that period after it makes its tree, and
after each check step that adds, deletes or edits a file that a later step
stores.  A wait can only make a file older, so a slow host cannot change the
verdict of a step after a wait.  A step that expects a refusal for a new file
gives the driver the change time of that file as its clock
(CRUCIBLE_NEG_NOW_NS).  Then the change is in the settle period also when the
driver starts after the end of the period.
"""

from __future__ import annotations

import contextlib
import fcntl
import io
import itertools
import json
import os
import re
import shutil
import sys
import tempfile
import time
from collections.abc import Callable
from pathlib import Path
from typing import TextIO
from unittest import mock

from assay.core import ledger as rule_ledger
from assay.core import proc
from assay.core import record as cost_record
from assay.core import registry as rule_registry
from assay.core import scratch as tool_scratch
from assay.core.paths import LOOP
from assay.loop import stamps as plugin_stamps
from assay.loop import teststep as test_launcher
from assay.loop.fixture import store
from assay.readers import cmake, compdb, elf, sarif

# The driver of a fixture as CTest starts it: the master loop with the subcommand fixture.
DRIVER = (str(LOOP), "fixture")
SIZE =("static assertion failed", "the size of A is one")
CONVERT = ("conversion from", "non-scalar type")
PROBE = ("undeclared_name", "was not declared")
MISSING = ("nope/none.h", "compilation terminated")

FILES = {
    "include/a/A.h": "#pragma once\nstruct A { int field; };\n",
    "include/b/B.h": "#pragma once\nstruct B {};\n",
    "include/sub/S.h": "#pragma once\n",
    "neg/neg_size.cpp": '#include <a/A.h>\nstatic_assert(sizeof(A) == 1, "the size of A is one");\n',
    "neg/neg_convert.cpp": "#include <b/B.h>\nB converted = 3;\n",
    "neg/neg_probe.cpp": (
        "#if __has_include(<sub/late/L.h>)\n#error late header found\n#else\nint value = undeclared_name;\n#endif\n"
    ),
    "neg/neg_missing.cpp": "#include <nope/none.h>\n",
    "neg/neg_computed.cpp": "#define HEADER <b/B.h>\n#include HEADER\nB converted = 3;\n",
    "neg/neg_quote.cpp": '#include "b/B.h"\nB converted = 3;\n',
    "neg/neg_parent.cpp": '#include "../b/B.h"\nB converted = 3;\n',
    "neg/neg_two_reasons.cpp": (
        '#include <a/A.h>\nstatic_assert(sizeof(A) == 1, "the size of A is one");\nint value = undeclared_name;\n'
    ),
    "neg/neg_error_directive.cpp": "#error the planted rule\n#include <a/A.h>\n",
    "real/c/C.h": "#pragma once\nstruct C { int field; };\n",
    "real/d/D.h": "#pragma once\nstruct D {};\n",
    "neg/neg_linked.cpp": (
        '#include <c/C.h>\n#include <d/D.h>\nstatic_assert(sizeof(C) == 1, "the size of C is one");\n'
    ),
}
# The header include/a/A.h after an edit that keeps its length in bytes, and that makes sizeof(A) one.
SAME_SIZE_A = "#pragma once\nstruct A { char fiel; };\n"
DIRECTIVE = ("error: #error", "the planted rule")
LINKED = ("static assertion failed", "the size of C is one")
# The search list of each fixture is `-I shadow -I include`.  neg_parent also
# searches include/sub, where its name `../b/B.h` reaches include/b/B.h.
# neg_linked also searches roots, a directory of links as layer-roots/ of a
# build is.  Its c/C.h opens real/c/C.h through a link of a directory, and
# its d/D.h opens real/d/D.h through a link of a file.
EXTRA_SEARCH = {"neg/neg_parent.cpp": "include/sub", "neg/neg_linked.cpp": "roots"}
# Each symbolic link of the tree, and its target relative to the root.
LINKS = {"roots/c": "real/c", "include/d/D.h": "real/d/D.h"}
CONVERTING_B = "#pragma once\nstruct B { B(int) {} };\n"
# The option of the driver of GCC that gives the exit status of cc1plus, and the status of cc1plus for an internal
# compiler error.  GCC 16.2.1 exited with this status when SIGSEGV stopped cc1plus, also after an earlier error.
GCC_PASS_EXIT_CODES = "-pass-exit-codes"
GCC_ICE_EXIT_CODE = 4

# The fixtures of a planted tree that the quarantine plugin of the build checks
# (StoreTest.plant_plugin_tree).  Each one fails for its own reason, the static
# assertion that OWN matches.  The planted rule table quarantines neg/, and its
# enforce row makes each finding there an error, as the mode error does.
OWN = ("static assertion failed", "the fixture fails for its own reason")
OWN_REASON = 'static_assert(sizeof(char) == 2, "the fixture fails for its own reason");\n'
REGION_BODY = ("int read_value() {\n"
               '    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[raw-array]: a raw array inside a region")\n'
               "    int raw_values[2] = {};\n"
               "    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING\n"
               "    return raw_values[0];\n"
               "}\n")
PLUGIN_FIXTURES = {
    # A region whose reason has no class: the plugin refuses each of its two
    # pragmas, at the line of foundation/Quarantine.h that spells _Pragma.
    "neg/neg_region_unclassed.cpp": ("#include <foundation/Quarantine.h>\n"
                                     'CRUCIBLE_I_KNOW_WHAT_IM_DOING("a reason with no class")\n'
                                     "CRUCIBLE_END_I_KNOW_WHAT_IM_DOING\n" + OWN_REASON),
    # An object of a std type in a function body.  The plugin walks the unit
    # after the error of the fixture too.
    "neg/neg_std_object.cpp": ("#include <cstddef>\n"
                               "int read_value() {\n"
                               "    std::byte value{};\n"
                               "    return static_cast<int>(value);\n"
                               "}\n" + OWN_REASON),
    # A raw array inside a region, and the same array with no region.
    "neg/neg_region.cpp": "#include <foundation/Quarantine.h>\n" + REGION_BODY + OWN_REASON,
    "neg/neg_no_region.cpp": ("int read_value() {\n"
                              "    int raw_values[2] = {};\n"
                              "    return raw_values[0];\n"
                              "}\n" + OWN_REASON),
    # The region fixture again, with a planted copy of the header first in the
    # search list (PLANTED_HEADERS).
    "neg/neg_region_empty_header.cpp": "#include <foundation/Quarantine.h>\n" + REGION_BODY + OWN_REASON,
    # The region fixture with no reason to fail: it compiles, and the census
    # comes from the section of its object.
    "neg/neg_region_compiles.cpp": "#include <foundation/Quarantine.h>\n" + REGION_BODY,
}
# A copy of foundation/Quarantine.h whose macros give nothing, also with the
# plugin.  The array in the region of a fixture is then no opted-out finding.
PLANTED_HEADERS = {
    "planted_empty/foundation/Quarantine.h": (
        "#pragma once\n"
        "#define CRUCIBLE_I_KNOW_WHAT_IM_DOING(reason)\n"
        "#define CRUCIBLE_END_I_KNOW_WHAT_IM_DOING\n"
    ),
}
# The directory of the planted header of each fixture that has one.
PLANTED_SEARCH = {
    "neg/neg_region_empty_header.cpp": "planted_empty",
}
PLANTED_RULES = ("# The rule table of a planted tree of the fixture driver test.\n"
                 "layer planted 0 planted_empty/\n"
                 "quarantine neg/\n"
                 "enforce neg/ error\n")
# The prefix of an argument of the quarantine plugin, and the definition that makes the region macros of
# foundation/Quarantine.h give the pragmas of the plugin.
PLUGIN_ARGUMENT = "-fplugin-arg-crucible_quarantine-"
QUARANTINE_MACRO = "CRUCIBLE_QUARANTINE_ACTIVE"
# The key of the plugin argument of the global rows of the rule table, which `loop stamps` writes from PLANTED_RULES.
RULES_KEY = "rules"
# The planted text of each other file that a plugin argument names in the source root, by the key of the argument.  The
# planted list of the headers that cannot compile alone has no row.
PLANTED_ARGUMENT_FILES = {
    "not-standalone": "# The headers of a planted tree that cannot compile alone.\n",
}


def planted_registry(*rules: tuple[str, float | dict[str, float], str]) -> str:
    """Return the text of a planted registry with one measured rule for each (rule, limit of each kind, unit)."""
    return rule_registry.planted(rule_registry.measured_rule(*rule) for rule in rules)


def cost_registry(fixture_limit: float) -> str:
    """Return a planted registry with the rule step-cost, and the limit of its kind fixture."""
    return planted_registry(("step-cost", {"compile": 110, "fixture": fixture_limit, "test": 500}, "G"))


def plant_ledger(path: Path, rule: str, rows: str) -> None:
    """Write a planted ledger of one rule in format 1, with these rows after its three head lines (lines 1 to 3)."""
    path.write_text(f"# a planted ledger\nformat 1\nrule {rule}\n{rows}")


class StoreTest:
    """The checks of the result store, each one in a temporary tree of its own."""

    def __init__(self, root: Path, cxx: str, tree_build: Path) -> None:
        """Make the tree of headers, fixtures, compile database and CMake cache in `root`.

        The tree uses the real path of `root`, because the driver names each
        search directory by its real path.  The store is in the build
        directory: a new directory in `root` changes the time that the store
        reads for each path in `root` that does not exist.  The planted reply
        of the CMake cache names `root` as the source root and the build
        directory as the build root, as CMake does.  `tree_build` is the build directory of the
        source tree, whose compile database gives the plugin flags.
        """
        root.mkdir(parents=True, exist_ok=True)
        self.root = root.resolve()
        self.cxx = cxx
        self.tree_build = tree_build
        self.build = self.root / "build"
        self.caches = self.build / "caches"
        self.store = self.caches / "neg"
        self.failures: list[str] = []
        self.skipped = ""
        for name, text in FILES.items():
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_text(text)
        for name, target in LINKS.items():
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).symlink_to(self.root / target, target_is_directory=(self.root / target).is_dir())
        (self.root / "shadow").mkdir()
        self.build.mkdir()
        cmake.cache_file(self.build).write_text("")
        cmake.plant(self.build, cache={"CMAKE_HOME_DIRECTORY": str(self.root), "CMAKE_CACHEFILE_DIR": str(self.build)})
        rows = []
        for name in FILES:
            if not name.startswith("neg/"):
                continue
            extra = ["-I", str(self.root / EXTRA_SEARCH[name])] if name in EXTRA_SEARCH else []
            rows.append({
                "directory": str(self.build),
                "file": str(self.root / name),
                "arguments": [
                    cxx, "-std=c++20", "-I", str(self.root / "shadow"), "-I", str(self.root / "include"), *extra,
                    "-fdiagnostics-color=never", "-c", str(self.root / name), "-o",
                    str(self.build / f"{Path(name).stem}.o"),
                ],
            })
        compdb.plant(self.build, rows)

    def database_rows(self) -> list[dict[str, list[str] | str]]:
        """Return the rows of the planted compile database as compdb reads them, for a check that changes them."""
        return [{"directory": entry.directory, "file": entry.file, "arguments": list(entry.argv())}
                for entry in compdb.entries(self.build)]

    def run(self, fixture: str, *regexes: str, warnings_dir: Path | None = None,
            **environment: str) -> tuple[int, str, str, list[str]]:
        """Run the driver on one fixture.

        The result is the exit code, the standard output, the standard error and
        the lines about the store.  The environment of the driver holds the
        variable of the test launcher, as in a run of the launcher.  The driver
        then gives the judge of the test and its record to the launcher (The
        test record of the driver).  An empty value of the variable in
        `environment` makes the driver judge the fixture itself.
        """
        # A check that needs a CI runner sets GITHUB_ACTIONS itself, so each
        # verdict is the same on a CI runner and on the build host.
        env = {name: value for name, value in os.environ.items()
               if not name.startswith(("CRUCIBLE_NEG_", "CRUCIBLE_TEST_")) and name != "GITHUB_ACTIONS"}
        env["CRUCIBLE_CACHE_DIR"] = str(self.caches)
        env[test_launcher.LAUNCHED_ENV] = "test_fixture"
        env.update(environment)
        options = ["--warnings-dir", str(warnings_dir)] if warnings_dir is not None else []
        done = proc.run(proc.Command(
            [sys.executable, *DRIVER, *options, str(self.build), str(self.root / "neg" / f"{fixture}.cpp"), fixture,
             *regexes],
            timeout_s=proc.TOOL_S,
            env=env,
        ))
        prefix = f"neg-compile {fixture}: "
        notes = [
            line[len(prefix) :]
            for line in done.err.splitlines()
            if line.startswith(prefix) and "error diagnostic" not in line
        ]
        return done.exit, done.out, done.err, notes

    def expect(self, is_true: bool, what: str) -> None:
        """Record the failure `what` when `is_true` is False."""
        if not is_true:
            self.failures.append(what)

    def skip(self, reason: str) -> None:
        """Record that the host cannot give the condition of the check."""
        self.skipped = reason

    def entry_path(self, notes: list[str], store_dir: Path | None = None) -> Path | None:
        """Return the path of the entry that a note names in `store_dir`, or in the store of the tree, or None."""
        for note in notes:
            found = re.search(r"\(entry ([0-9a-f]{64})\)", note)
            if found:
                return (store_dir or self.store) / "entries" / found.group(1)[:2] / found.group(1)
        return None

    @staticmethod
    def results_of(entry: Path | None) -> list[dict[str, object]]:
        """Return the results of the entry at `entry`, newest first, or no result when it is not a correct entry."""
        decoded = store.decode_entry(entry.read_bytes()) if entry is not None and entry.is_file() else None
        return store.unpack_results(decoded) if decoded is not None else []

    def newest_result(self, entry: Path | None) -> dict[str, object] | None:
        """Return the newest result of the entry at `entry`, or None."""
        results = self.results_of(entry)
        return results[0] if results else None

    def entry_files(self) -> list[Path]:
        """Return each file in the entry directory of the store, in sorted sequence."""
        return sorted(path for path in (self.store / "entries").rglob("*") if path.is_file())

    @staticmethod
    def settle() -> None:
        """Wait until each file of the tree is older than the settle period of the store, with one period of margin."""
        time.sleep(2 * store._SETTLE_NS / 1e9)

    @staticmethod
    def started_at(path: Path) -> dict[str, str]:
        """Return the environment that gives the driver the change time of `path` as its clock.

        The driver then reads the change of `path` as a change in the settle
        period before the compile, however late the run starts.  Each file
        that the step did not change is older than the period, because the
        check waited after it made its tree.
        """
        return {"CRUCIBLE_NEG_NOW_NS": str(path.stat().st_ctime_ns)}

    @staticmethod
    def has(notes: list[str], text: str) -> bool:
        """Return True when a note starts with `text`."""
        return any(note.startswith(text) for note in notes)

    def twin(self) -> StoreTest:
        """Return a second tree beside this one, a work tree of the same commit, with the store of this tree."""
        other = StoreTest(self.root.parent / "twin", self.cxx, self.tree_build)
        other.caches = self.caches
        other.store = self.store
        return other

    def check_hit_and_header_edit(self) -> None:
        """A second run uses the store, and a header edit compiles only the fixtures that read it."""
        first = self.run("neg_size", *SIZE)
        self.expect(first[0] == 0 and self.has(first[3], "compiled (no entry)") and self.has(first[3], "stored"),
                    f"the first run compiles and stores: {first[3]}")
        second = self.run("neg_size", *SIZE)
        self.expect(second[0] == 0 and self.has(second[3], "the result comes from the store"),
                    f"the second run uses the store: {second[3]}")
        self.expect(second[1] == first[1], "the stored output is the output of the compile")
        self.run("neg_convert", *CONVERT)
        header = self.root / "include/a/A.h"
        header.write_text(header.read_text() + "// an edit\n")
        edited = self.run("neg_size", *SIZE, **self.started_at(header))
        self.expect(self.has(edited[3], f"compiled (a dependency changed: {header})"),
                    f"a header edit compiles the fixture that reads it: {edited[3]}")
        self.expect(self.has(edited[3], f"not stored (a dependency changed in the settle period before the compile: "
                                        f"{header})"),
                    f"the store refuses a result while a dependency is new: {edited[3]}")
        other = self.run("neg_convert", *CONVERT)
        self.expect(self.has(other[3], "the result comes from the store"),
                    f"a header edit does not compile a fixture that does not read it: {other[3]}")
        self.settle()
        again = self.run("neg_size", *SIZE)
        self.expect(self.has(again[3], "stored"), f"the store takes the result after the settle period: {again[3]}")
        self.expect(self.has(self.run("neg_size", *SIZE)[3], "the result comes from the store"),
                    "the new entry is used")

    def check_shadow_header(self) -> None:
        """A new header earlier in the search list compiles the fixture again."""
        stored = self.run("neg_size", *SIZE)
        self.expect(stored[0] == 0 and self.has(stored[3], "stored"), f"the size fixture stores: {stored[3]}")
        shadow = self.root / "shadow/a"
        shadow.mkdir()
        (shadow / "A.h").write_text("#pragma once\nstruct A { char field; };\n")
        shadowed = self.run("neg_size", *SIZE)
        self.expect(shadowed[0] == 1 and "compiled successfully" in shadowed[2],
                    f"the shadow header makes the fixture compile: {shadowed[0]}")
        self.expect(self.has(shadowed[3], f"compiled (a search directory changed: {self.root / 'shadow'})"),
                    f"the store sees the new header in the search list: {shadowed[3]}")

    def check_precompiled_header(self) -> None:
        """A new precompiled header beside a found header compiles the fixture again, and the store refuses it."""
        stored = self.run("neg_convert", *CONVERT)
        self.expect(stored[0] == 0 and self.has(stored[3], "stored"), f"the convert fixture stores: {stored[3]}")
        planted = self.root / "include/b/B.h.gch"
        planted.write_text("not a precompiled header\n")
        changed = self.run("neg_convert", *CONVERT)
        self.expect(self.has(changed[3], f"compiled (a search directory changed: {self.root / 'include'})"),
                    f"the store sees the new precompiled header: {changed[3]}")
        self.expect(self.has(changed[3], f"not stored (a precompiled header is in a search directory: {planted})"),
                    f"the store refuses a result with a precompiled header in a search directory: {changed[3]}")
        self.settle()
        settled = self.run("neg_convert", *CONVERT)
        self.expect(self.has(settled[3], f"not stored (a precompiled header is in a search directory: {planted})"),
                    f"the store refuses the result also after the settle period: {settled[3]}")

    def check_unrelated_file(self) -> None:
        """A new file outside each search root changes no stored result, and a new file in a root does."""
        stored = self.run("neg_convert", *CONVERT)
        self.expect(stored[0] == 0 and self.entry_path(stored[3]) is not None,
                    f"the convert fixture has an entry: {stored[3]}")
        unrelated = self.root / "other/Other.h"
        unrelated.parent.mkdir()
        unrelated.write_text("#pragma once\n")
        again = self.run("neg_convert", *CONVERT)
        self.expect(self.has(again[3], "the result comes from the store"),
                    f"a file outside each search root does not compile the fixture again: {again[3]}")
        (self.root / "include/b/Other.h").write_text("#pragma once\n")
        rooted = self.run("neg_convert", *CONVERT)
        self.expect(self.has(rooted[3], f"compiled (a search directory changed: {self.root / 'include'})"),
                    f"a new file in a search directory compiles the fixture again: {rooted[3]}")

    def check_has_include(self) -> None:
        """A new file that a `__has_include` probe names compiles the fixture again, and so does its removal."""
        stored = self.run("neg_probe", *PROBE)
        self.expect(stored[0] == 0 and self.has(stored[3], "stored"), f"the probe fixture stores: {stored[3]}")
        late = self.root / "include/sub/late"
        late.mkdir()
        (late / "L.h").write_text("#pragma once\n")
        include = self.root / "include"
        changed = self.run("neg_probe", *PROBE, **self.started_at(late))
        self.expect(changed[0] == 1 and self.has(changed[3], f"compiled (a search directory changed: {include})"),
                    f"a new probed file compiles the fixture again: {changed[0]} {changed[3]}")
        self.expect(self.has(changed[3], f"not stored (a search directory changed in the settle period before the "
                                         f"compile: {include})"),
                    f"the store refuses a result while a probed file is new: {changed[3]}")
        self.settle()
        found = self.run("neg_probe", *PROBE)
        self.expect(found[0] == 1 and self.has(found[3], "stored"), f"the found probe stores: {found[3]}")
        (late / "L.h").unlink()
        removed = self.run("neg_probe", *PROBE)
        self.expect(removed[0] == 0 and self.has(removed[3], f"compiled (a search directory changed: {include})"),
                    f"a removed probed file compiles the fixture again: {removed[0]} {removed[3]}")

    def check_fatal_error(self) -> None:
        """A fixture that stops with a fatal error stores, and a new file with the missing name compiles it again."""
        missing = self.run("neg_missing", *MISSING)
        self.expect(missing[0] == 0 and self.has(missing[3], "stored"),
                    f"the store takes the result of a fatal error: {missing[3]}")
        self.expect(self.has(self.run("neg_missing", *MISSING)[3], "the result comes from the store"),
                    "the entry of a fatal error is used")
        header = self.root / "include/nope/none.h"
        header.parent.mkdir()
        header.write_text("#pragma once\n")
        found = self.run("neg_missing", *MISSING)
        self.expect(found[0] == 1 and "compiled successfully" in found[2]
                    and self.has(found[3], f"compiled (a search directory changed: {self.root / 'include'})"),
                    f"a new file with the missing name compiles the fixture again: {found[0]} {found[3]}")

    def check_macro_include(self) -> None:
        """A fixture that names its header with a macro stores, and a shadow of that header compiles it again."""
        computed = self.run("neg_computed", *CONVERT)
        self.expect(computed[0] == 0 and self.has(computed[3], "stored"),
                    f"the store takes the result of a macro include: {computed[3]}")
        shadow = self.root / "shadow/b"
        shadow.mkdir()
        (shadow / "B.h").write_text(CONVERTING_B)
        shadowed = self.run("neg_computed", *CONVERT)
        self.expect(shadowed[0] == 1 and "compiled successfully" in shadowed[2]
                    and self.has(shadowed[3], f"compiled (a search directory changed: {self.root / 'shadow'})"),
                    f"a shadow of the header that a macro names compiles the fixture again: "
                    f"{shadowed[0]} {shadowed[3]}")

    def check_quote_directory(self) -> None:
        """A new header in the directory of a fixture shadows its quote include, and compiles it again."""
        stored = self.run("neg_quote", *CONVERT)
        self.expect(stored[0] == 0 and self.has(stored[3], "stored"), f"the quote fixture stores: {stored[3]}")
        local = self.root / "neg/b/B.h"
        local.parent.mkdir()
        local.write_text(CONVERTING_B)
        shadowed = self.run("neg_quote", *CONVERT)
        self.expect(shadowed[0] == 1 and "compiled successfully" in shadowed[2]
                    and self.has(shadowed[3], f"compiled (a search directory changed: {self.root / 'neg'})"),
                    f"a header beside the fixture shadows its quote include: {shadowed[0]} {shadowed[3]}")

    def check_parent_name(self) -> None:
        """A new header at an earlier path of a name with `..` compiles the fixture again.

        The name `../b/B.h` reaches the directory above the tree from each
        directory before include/sub, and no search root holds that path.
        """
        stored = self.run("neg_parent", *CONVERT)
        self.expect(stored[0] == 0 and self.has(stored[3], "stored"), f"the parent fixture stores: {stored[3]}")
        earlier = self.root / "b/B.h"
        earlier.parent.mkdir()
        earlier.write_text(CONVERTING_B)
        shadowed = self.run("neg_parent", *CONVERT)
        self.expect(shadowed[0] == 1 and "compiled successfully" in shadowed[2]
                    and self.has(shadowed[3], f"compiled (a probed path changed: {self.root / 'shadow'}/../b/B.h)"),
                    f"a header at an earlier path of a name with .. compiles the fixture again: {shadowed[0]} "
                    f"{shadowed[3]}")

    def check_loader(self) -> None:
        """A shared object of cc1plus in a directory of LD_LIBRARY_PATH changes the key of the compile."""
        cc1plus = proc.run(proc.Command([self.cxx, "-print-prog-name=cc1plus"], timeout_s=proc.QUICK_S)).out.strip()
        interpreter = elf.interpreter(cc1plus) if os.path.isfile(cc1plus) else None
        if interpreter is None:
            self.skip(f"cc1plus ({cc1plus}) has no program interpreter")
            return
        listed = proc.run(proc.Command([interpreter, "--list", cc1plus], timeout_s=proc.QUICK_S)).out
        parsed = store.parse_loader_list(listed, "", self.root)
        system = [path for path in (parsed[0] if parsed else []) if path.startswith(("/lib", "/usr/lib"))
                  and not os.path.basename(path).startswith("ld-linux")]
        if not system:
            self.skip(f"cc1plus maps no shared object from a system directory: {listed.strip()}")
            return
        chosen = next((path for path in system if os.path.basename(path).startswith("libz")), system[0])
        library = self.root / "lib"
        library.mkdir()
        stored = self.run("neg_convert", *CONVERT, LD_LIBRARY_PATH=str(library))
        self.expect(stored[0] == 0 and self.has(stored[3], "stored"),
                    f"the convert fixture stores with an empty LD_LIBRARY_PATH directory: {stored[3]}")
        shutil.copyfile(os.path.realpath(chosen), library / os.path.basename(chosen))
        self.settle()
        moved = self.run("neg_convert", *CONVERT, LD_LIBRARY_PATH=str(library))
        self.expect(moved[0] == 0 and self.has(moved[3], "compiled (no entry)") and self.has(moved[3], "stored"),
                    f"a copy of {chosen} in LD_LIBRARY_PATH gives a new key: {moved[0]} {moved[3]}")

    def check_message_language(self) -> None:
        """The driver compiles with LC_MESSAGES=C, so a host language with a GCC catalog gives English diagnostics."""
        source = self.root / "neg/neg_convert.cpp"
        base = {name: value for name, value in os.environ.items() if name not in ("LC_ALL", "LC_MESSAGES")}
        chosen = ""
        for candidate in ("en_US.UTF-8", "en_US.utf8", "en_GB.UTF-8", "de_DE.UTF-8"):
            raw = proc.run(proc.Command([self.cxx, "-fsyntax-only", "-I", str(self.root / "include"), str(source)],
                                        timeout_s=proc.TOOL_S, env={**base, "LC_ALL": candidate, "LANGUAGE": "de"}))
            if raw.exit == 1 and CONVERT[0] not in raw.err:
                chosen = candidate
                break
        if not chosen:
            self.skip("no locale of the host makes the compiler translate its diagnostics with LANGUAGE=de")
            return
        stored = self.run("neg_convert", *CONVERT, LC_ALL=chosen, LANGUAGE="de")
        self.expect(stored[0] == 0 and self.has(stored[3], "stored") and CONVERT[0] in stored[1],
                    f"with LC_ALL={chosen} and LANGUAGE=de the diagnostics are English: {stored[0]} {stored[3]}")

    def plant_compiler(self, name: str, text: str) -> None:
        """Write the wrapper compiler `name` with the script `text`, and make it the compiler of each fixture.

        The check then waits for the settle period of the store.  The store
        can then keep the result of a compile with the wrapper.
        """
        wrapper = self.root / name
        wrapper.write_text(text)
        wrapper.chmod(0o755)
        rows = self.database_rows()
        for row in rows:
            row["arguments"] = [str(wrapper), *row["arguments"][1:]]
        compdb.plant(self.build, rows)
        self.settle()

    def check_identity_change(self) -> None:
        """A compiler that changes during the compile stores no result.

        A wrapper compiler adds a comment line to its own script in each compile
        with `-c`.  The script is the compiler driver of the key, and it is no
        dependency, so only the key that the driver computes again after the
        compile sees the change.
        """
        self.plant_compiler("wrapper.sh", f'#!/bin/sh\ncase " $* " in *" -c "*) echo "# a change" >> "$0";; esac\n'
                                          f'exec "{self.cxx}" "$@"\n')
        changed = self.run("neg_convert", *CONVERT)
        self.expect(changed[0] == 0 and self.has(changed[3], "not stored (the compiler identity changed during the "
                                                             "compile"),
                    f"a compiler that changes during the compile stores no result: {changed[0]} {changed[3]}")

    def check_missing_log(self) -> None:
        """A compile that writes no SARIF log fails the fixture, and the store keeps no result of it.

        A wrapper compiler removes the option of the SARIF log from each
        command.  The compile then writes the text output only.
        """
        self.plant_compiler("no_log.sh", "#!/bin/sh\n"
                                         'for argument; do shift; case "$argument" in -fdiagnostics-add-output=*) ;; '
                                         '*) set -- "$@" "$argument" ;; esac; done\n'
                                         f'exec "{self.cxx}" "$@"\n')
        missing = self.run("neg_convert", *CONVERT)
        self.expect(missing[0] == 1 and "wrote no SARIF log" in missing[2] and CONVERT[0] in missing[1],
                    f"a compile with no SARIF log fails, and the driver prints its text output: {missing[0]} "
                    f"{missing[2]}")
        self.expect(self.has(missing[3], "not stored (the compile wrote no SARIF log"),
                    f"the store keeps no result of a compile with no SARIF log: {missing[3]}")

    def check_internal_compiler_error(self) -> None:
        """A compile that ends in an internal compiler error fails its fixture, and the store keeps no result of it.

        A wrapper compiler runs the compiler.  After a compile that fails, it
        exits as the driver of GCC exits after an internal compiler error of
        cc1plus that follows an earlier error.  The status is GCC_ICE_EXIT_CODE
        when the command has the option GCC_PASS_EXIT_CODES, else 1.  The log
        then holds the earlier error only, as GCC writes it after "confused by
        earlier errors, bailing out".
        """
        self.plant_compiler("internal_error.sh",
                            f'#!/bin/sh\n"{self.cxx}" "$@"\nstatus=$?\nif [ "$status" = 1 ]; then\n'
                            f'  for argument; do [ "$argument" = "{GCC_PASS_EXIT_CODES}" ] && exit '
                            f'{GCC_ICE_EXIT_CODE}; done\nfi\nexit "$status"\n')
        first = self.run("neg_convert", *CONVERT)
        self.expect(first[0] == 1 and "ended in an internal compiler error" in first[2] and CONVERT[0] in first[1],
                    f"a compile that ends in an internal compiler error fails its fixture, also when each regex matches "
                    f"its earlier error: {first[0]} {first[2]}")
        self.expect(self.has(first[3], "not stored (the compile ended in an internal compiler error"),
                    f"the store keeps no result of an internal compiler error: {first[3]}")
        second = self.run("neg_convert", *CONVERT)
        self.expect(second[0] == 1 and self.has(second[3], "compiled (no entry)"),
                    f"the next run compiles again, and it does not give the internal compiler error from the store: "
                    f"{second[0]} {second[3]}")

    def check_compiler_heap(self) -> None:
        """The compile of a fixture gets a heap with huge pages, as each compile of the build does.

        The driver also asks the compiler for its search paths, so the wrapper writes only the setting of a compile.
        """
        from assay.core import meter

        written = self.root / "heap.txt"
        self.plant_compiler("heap.sh", f'#!/bin/sh\ncase " $* " in *" -c "*) echo "$GLIBC_TUNABLES" > "{written}";; '
                                       f'esac\nexec "{self.cxx}" "$@"\n')
        compiled = self.run("neg_convert", *CONVERT)
        held = written.read_text().strip() if written.is_file() else ""
        self.expect(compiled[0] == 0 and held == meter.HUGE_HEAP,
                    f"the compile of a fixture has the settings {meter.HUGE_HEAP} of glibc: it has {held!r}, and the "
                    f"fixture gives {compiled[0]}")

    def check_cpu_limit(self) -> None:
        """The compile of a fixture runs with the CPU limit of a compile of the build (COMPILE_CPU_LIMIT_S).

        A wrapper compiler writes its own limit, `ulimit -t`, and then runs the compiler.  The limit judges a compile
        that runs away, so the compile needs no wall limit of its own.  On a GitHub runner the meter sets no limit.
        """
        import resource

        from assay.core import meter
        from assay.loop import step as compile_step

        written = self.root / "cpu-limit.txt"
        self.plant_compiler("cpu_limit.sh", f'#!/bin/sh\nulimit -t > "{written}"\nexec "{self.cxx}" "$@"\n')
        limited = self.run("neg_convert", *CONVERT)
        held = written.read_text().strip() if written.is_file() else ""
        _, hard = resource.getrlimit(resource.RLIMIT_CPU)
        bound = compile_step.COMPILE_CPU_LIMIT_S
        if hard != resource.RLIM_INFINITY:
            bound = min(bound, hard)
        wanted = "unlimited" if meter.is_github_actions() else str(bound)
        self.expect(limited[0] == 0 and held == wanted,
                    f"the compile of a fixture runs with the CPU limit {wanted}: it has {held!r}, and the fixture "
                    f"gives {limited[0]}")

    def check_killed_compiler(self) -> None:
        """A compile whose compiler a signal stopped fails its fixture, and the store keeps no result of it.

        A wrapper compiler runs the compiler, and then exits as the driver of GCC exits when the CPU limit kills
        cc1plus: the status 1, also with GCC_PASS_EXIT_CODES, and the line of a killed program.  The fixture must not
        count that status 1 as the rejection of the fixture.
        """
        self.plant_compiler("killed.sh", f'#!/bin/sh\ncase " $* " in *" -c "*) ;; *) exec "{self.cxx}" "$@";; esac\n'
                                         f'"{self.cxx}" "$@"\n'
                                         'echo "g++: fatal error: Killed signal terminated program cc1plus" >&2\n'
                                         'exit 1\n')
        killed = self.run("neg_convert", *CONVERT)
        self.expect(killed[0] == 1 and "a signal stopped the compiler" in killed[2],
                    f"a compile whose compiler a signal stopped fails its fixture, also when each regex matches: "
                    f"{killed[0]} {killed[2]}")
        self.expect(self.has(killed[3], "not stored (a signal stopped the compiler"),
                    f"the store keeps no result of a compile whose compiler a signal stopped: {killed[3]}")

    def check_store_off(self) -> None:
        """With CRUCIBLE_NEG_CACHE=0 or CRUCIBLE_CACHE_DIR=off, the driver compiles and writes no entry."""
        off = self.run("neg_convert", *CONVERT, CRUCIBLE_NEG_CACHE="0")
        self.expect(off[0] == 0 and off[3] == ["compiled (the store is off)"],
                    f"CRUCIBLE_NEG_CACHE=0 compiles: {off[3]}")
        self.expect(self.entry_files() == [], "a run with the store off writes no entry")
        every = self.run("neg_convert", *CONVERT, CRUCIBLE_CACHE_DIR="off")
        self.expect(every[0] == 0 and every[3] == ["compiled (CRUCIBLE_CACHE_DIR turns every cache off)"],
                    f"CRUCIBLE_CACHE_DIR=off compiles: {every[3]}")
        self.expect(self.entry_files() == [], "a run with every cache off writes no entry")

    def check_stored_output_is_evaluated(self) -> None:
        """A damaged entry is a miss, and a changed entry fails as a fresh compile does."""
        first = self.run("neg_convert", *CONVERT)
        entry = self.entry_path(first[3])
        self.expect(entry is not None and entry.is_file(), f"the convert fixture has an entry: {first[3]}")
        if entry is None or not entry.is_file():
            return
        failing = (*CONVERT, "a text that the compiler does not write")
        stored_run = self.run("neg_convert", *failing)
        fresh_run = self.run("neg_convert", *failing, CRUCIBLE_NEG_CACHE="0")
        self.expect(self.has(stored_run[3], "the result comes from the store"), "the failing run uses the store")
        self.expect(stored_run[0] == fresh_run[0] == 1, "a missing regex fails with and without the store")
        self.expect(stored_run[1] == fresh_run[1], "the two runs print the same output")
        prefix = "neg-compile neg_convert: "

        def messages(text: str) -> list[str]:
            """Return the error lines of a run, without the lines about the store."""
            return [line for line in text.splitlines() if not line.startswith(prefix) or "error diagnostic" in line]

        self.expect(messages(stored_run[2]) == messages(fresh_run[2]), "the two runs print the same messages")
        blob = entry.read_bytes()
        entry.write_bytes(blob[:-1] + bytes([blob[-1] ^ 0xFF]))
        damaged = self.run("neg_convert", *CONVERT)
        self.expect(damaged[0] == 0 and self.has(damaged[3], "compiled (the entry is damaged)"),
                    f"a damaged entry is a miss: {damaged[3]}")
        planted = store.decode_entry(entry.read_bytes())
        self.expect(planted is not None, "the compile after a damaged entry stores a correct entry")
        rows = planted["results"] if planted is not None else None
        if planted is None or not isinstance(rows, list) or not isinstance(rows[0], dict):
            return
        newest = rows[0]
        # The planted output holds the text of each regex, and the planted log does not.
        planted_output = f"planted output: {CONVERT[0]} {CONVERT[1]}\n"
        newest["output"] = planted_output
        planted_log = sarif.Log("cc1plus", (planted_record(sarif.Kind.ERROR, None, str(self.root / "neg/x.cpp"), 1,
                                                           1, "a planted error"),))
        newest["log"] = sarif.to_json(planted_log)
        entry.write_bytes(store.encode_entry(planted))
        replaced = self.run("neg_convert", *CONVERT)
        self.expect(replaced[0] == 1 and "expected diagnostic not found for neg_convert" in replaced[2]
                    and replaced[1] == planted_output,
                    f"the regexes apply to the stored log and not to the stored output: {replaced[0]} {replaced[3]}")
        newest["returncode"] = 0
        entry.write_bytes(store.encode_entry(planted))
        compiled = self.run("neg_convert", *CONVERT)
        self.expect(compiled[0] == 0 and self.has(compiled[3], f"compiled ({store._SUCCEEDED})"),
                    f"a stored exit code 0 is a miss, because the census of a compile that succeeds reads its object: "
                    f"{compiled[0]} {compiled[3]}")

    def check_uncounted_budget(self) -> None:
        """With no instruction count, the driver judges no cost of a compile, and a budget that does not read fails.

        CRUCIBLE_COUNT_INSTRUCTIONS=0 gives each compile no count, as a host
        with no counter does.  The entry keeps the CPU time as a plain fact.
        """
        table = self.root / "registry.txt"
        # The planted ledger does not exist until a case writes one, so it has no row.
        ledger = self.root / "step-cost.txt"
        warnings = self.root / "warnings"
        env = {"CRUCIBLE_NEG_REGISTRY": str(table), "CRUCIBLE_NEG_INSTRUCTIONS_LEDGER": str(ledger),
               "CRUCIBLE_COUNT_INSTRUCTIONS": "0"}
        error_mark = ": error: [step-cost] "
        table.write_text(cost_registry(0))
        quiet = self.run("neg_convert", *CONVERT, warnings_dir=warnings, **env)
        stored = self.newest_result(self.entry_path(quiet[3]))
        times = [] if stored is None else [stored.get("user_s"), stored.get("system_s")]
        cpu_s = sum(value for value in times if isinstance(value, (int, float)))
        self.expect(quiet[0] == 0 and "[step-cost]" not in quiet[1] and stored is not None
                    and stored["instructions"] is None and cpu_s > 0
                    and not (warnings / "step-cost.neg_convert.txt").exists(),
                    f"a compile with no count gives no cost finding at a limit of 0 G, and its entry keeps its CPU "
                    f"time and no count: {quiet[0]} {quiet[3]}")
        plant_ledger(ledger, "step-cost", "neg_convert | fixture | 1 | - | a planted reason\n")
        malformed = self.run("neg_convert", *CONVERT, warnings_dir=None, **env)
        line = next((text for text in malformed[1].splitlines() if error_mark in text), None)
        self.expect(malformed[0] == 1 and line is not None
                    and f"{ledger}:4: a row is `- | fixture | VALUE | FIXTURE" in line,
                    f"a ledger row that does not name a fixture fails at its line: {malformed[0]} {line}")
        plant_ledger(ledger, "step-cost", "- | other | 1 | neg_convert | a planted reason\n")
        malformed = self.run("neg_convert", *CONVERT, warnings_dir=None, **env)
        line = next((text for text in malformed[1].splitlines() if error_mark in text), None)
        self.expect(malformed[0] == 1 and line is not None and f"{ledger}:4: " in line,
                    f"a ledger row of a kind that the rule does not have fails at its line: {malformed[0]} {line}")
        plant_ledger(ledger, "step-cost", "@build/x.o | compile | 1 | - | a row of a different judge\n")
        skipped = self.run("neg_convert", *CONVERT, warnings_dir=None, **env)
        self.expect(skipped[0] == 0 and "[step-cost]" not in skipped[1],
                    f"the driver skips a ledger row of a different kind of the rule: {skipped[0]} {skipped[1]}")
        plant_ledger(ledger, "step-cost", "- | fixture | 1 | neg_convert | -\n")
        malformed = self.run("neg_convert", *CONVERT, warnings_dir=None, **env)
        line = next((text for text in malformed[1].splitlines() if error_mark in text), None)
        self.expect(malformed[0] == 1 and line is not None and f"{ledger}:4: " in line,
                    f"a ledger row with no reason fails at its line: {malformed[0]} {line}")
        ledger.unlink()
        table.write_text(planted_registry(("other-check", 2, "s")))
        missing = self.run("neg_convert", *CONVERT, warnings_dir=None, GITHUB_ACTIONS="true", **env)
        line = next((text for text in missing[1].splitlines() if error_mark in text), None)
        self.expect(missing[0] == 1 and line is not None
                    and "has no limit of the kind fixture of the rule step-cost" in line,
                    f"on a CI runner, a budget that cannot be read still fails, also for a compile with no count: "
                    f"{missing[0]} {line}")

    def check_instruction_budget(self) -> None:
        """With a count, the kind fixture of step-cost judges the compile, and its ledger keeps a fixture."""
        if store._cost_meter_module().open_instruction_counter() is None:
            self.skip("the host gives no exact instruction counter (utils/assay/core/meter.py)")
            return
        table = self.root / "registry.txt"
        # The planted ledger does not exist until a case writes one, so it has no row.
        ledger = self.root / "step-cost.txt"
        warnings = self.root / "warnings"
        env = {"CRUCIBLE_NEG_REGISTRY": str(table), "CRUCIBLE_NEG_INSTRUCTIONS_LEDGER": str(ledger)}

        def budget(limit: float) -> None:
            """Write a registry with the rule step-cost and the limit of its kind fixture."""
            table.write_text(cost_registry(limit))

        def finding(text: str, level: str, check: str) -> str | None:
            """Return the first finding line of the level and the check in a standard output, or None."""
            return next((line for line in text.splitlines() if f": {level}: [{check}] " in line), None)

        budget(2000)
        loaded = self.run("neg_convert", *CONVERT, warnings_dir=warnings, **env)
        entry = self.entry_path(loaded[3])
        stored = self.newest_result(entry)
        self.expect(loaded[0] == 0 and "[step-cost]" not in loaded[1] and stored is not None
                    and isinstance(stored["instructions"], int) and stored["instructions"] > 0,
                    f"a compile under the limit gives no finding, and its entry keeps the count: {loaded[0]} "
                    f"{loaded[3]}")
        budget(0)
        failed = self.run("neg_convert", *CONVERT, warnings_dir=warnings, **env)
        line = finding(failed[1], "error", "step-cost")
        self.expect(failed[0] == 1 and line is not None and "more than the limit of the kind fixture 0 G" in line
                    and self.has(failed[3], "compiled (the stored compile ran more user instructions than the limit")
                    and self.has(failed[3], "not stored (the compile ran more user instructions than the limit"),
                    f"a count above the limit fails, and the driver does not store it: {failed[0]} {failed[3]}")
        ci_run = self.run("neg_convert", *CONVERT, warnings_dir=warnings, GITHUB_ACTIONS="true", **env)
        self.expect(ci_run[0] == 1 and finding(ci_run[1], "error", "step-cost") is not None,
                    f"on a CI runner, a count above the limit still fails: {ci_run[0]}")
        plant_ledger(ledger, "step-cost", "- | fixture | 1000 | neg_convert | a planted reason\n")
        listed = self.run("neg_convert", *CONVERT, warnings_dir=warnings, **env)
        self.expect(listed[0] == 0 and "[step-cost]" not in listed[1],
                    f"a fixture with a ledger row above the limit gives no finding: {listed[0]} {listed[1]}")
        plant_ledger(ledger, "step-cost", "- | test | 1000 | neg_convert | a row of the kind test\n")
        other_kind = self.run("neg_convert", *CONVERT, warnings_dir=warnings, **env)
        self.expect(other_kind[0] == 1 and finding(other_kind[1], "error", "step-cost") is not None,
                    f"a row of the kind test keeps no fixture compile: {other_kind[0]}")
        plant_ledger(ledger, "step-cost", "- | fixture | 0.000001 | neg_convert | a planted reason\n")
        risen = self.run("neg_convert", *CONVERT, warnings_dir=warnings, **env)
        line = finding(risen[1], "error", "step-cost")
        self.expect(risen[0] == 1 and line is not None and "more than the row of" in line,
                    f"a count above the kept value of its row with the noise fails again: {risen[0]} {line}")
        budget(2000)
        stale = self.run("neg_convert", *CONVERT, warnings_dir=warnings, **env)
        self.expect(stale[0] == 0 and "[step-cost]" not in stale[1],
                    f"a ledger row of a fixture at or below the limit gives no finding: {stale[0]} {stale[1]}")
        ledger.unlink()
        table.write_text(planted_registry(("other-check", 2000, "s")))
        missing = self.run("neg_convert", *CONVERT, **env)
        line = finding(missing[1], "error", "step-cost")
        self.expect(missing[0] == 1 and line is not None
                    and "has no limit of the kind fixture of the rule step-cost" in line,
                    f"a registry with no rule step-cost fails: {missing[0]} {line}")

    def check_inputs_record(self) -> None:
        """Each run writes NAME.inputs: its result, its cost and each file that its compile read."""

        def record(fixture: str) -> tuple[dict[str, object], list[str]]:
            """Return the header and the paths of the record of one fixture, or an empty header."""
            path = Path(cost_record.fixture_record_file(self.build, fixture))
            try:
                first, *paths = path.read_text().splitlines()
                return json.loads(first), paths
            except (OSError, ValueError):
                return {}, []

        source = str(self.root / "neg/neg_size.cpp")
        header_file = str(self.root / "include/a/A.h")
        compiled = self.run("neg_size", *SIZE)
        head, paths = record("neg_size")
        self.expect(compiled[0] == 0 and head.get("result") == "compiled" and head.get("has_inputs") is True
                    and head.get("format") == 1 and float(head.get("user_s", -1)) > 0
                    and source in paths and header_file in paths and len(paths) == len(set(paths)),
                    f"a compile writes a record with its cost and its inputs: {head} {paths}")
        stored = self.run("neg_size", *SIZE)
        stored_head, stored_paths = record("neg_size")
        self.expect(self.has(stored[3], "the result comes from the store") and stored_head.get("result") == "stored"
                    and stored_paths == paths and stored_head.get("user_s") == head.get("user_s")
                    and stored_head.get("instructions") == head.get("instructions"),
                    f"a result from the store writes the inputs and the cost of the compile that made it: "
                    f"{stored_head} {stored_paths}")
        missing = self.run("neg_missing", *MISSING, CRUCIBLE_NEG_CACHE="0")
        fatal_head, fatal_paths = record("neg_missing")
        self.expect(missing[0] == 0 and fatal_head.get("has_inputs") is True
                    and str(self.root / "neg/neg_missing.cpp") in fatal_paths,
                    f"a fatal error with the store off writes the inputs of the -M -MG pass: {fatal_head} "
                    f"{fatal_paths}")
        # -Wfatal-errors stops the compile at the #error, and GCC writes no
        # dependency file.  The -M -MG pass must not stop there too.
        stopped = self.run("neg_error_directive", *DIRECTIVE, CRUCIBLE_NEG_CACHE="0",
                           CRUCIBLE_NEG_EXTRA_FLAGS="-Wfatal-errors")
        stopped_head, stopped_paths = record("neg_error_directive")
        stopped_source = str(self.root / "neg/neg_error_directive.cpp")
        self.expect(stopped[0] == 0 and stopped_head.get("has_inputs") is True
                    and stopped_source in stopped_paths and header_file in stopped_paths,
                    f"a compile that -Wfatal-errors stops writes the inputs of the -M -MG pass: {stopped_head} "
                    f"{stopped_paths}")
        linked = self.run("neg_linked", *LINKED)
        linked_head, linked_paths = record("neg_linked")
        links = str(self.root / "roots") + "/"
        self.expect(linked[0] == 0 and linked_head.get("has_inputs") is True
                    and str(self.root / "real/c/C.h") in linked_paths and str(self.root / "real/d/D.h") in linked_paths
                    and not any(path.startswith(links) for path in linked_paths)
                    and str(self.root / "include/d/D.h") not in linked_paths,
                    f"a record names a header that the compile opened through a link by the path of realpath(), and "
                    f"not by the path through the link: {linked_head} {linked_paths}")

    def check_test_record(self) -> None:
        """The driver judges a fixture as the test launcher judges a test, and writes the same record.

        A planted registry of the launcher with the limit 0 GB of the kind test
        of step-memory makes each judge refuse the test.  The check runs the
        fixture through the driver, and then through the launcher, which gives
        the driver the variable of the launcher.  The two records must hold
        the same keys and the same values, apart from the cost.  The two runs
        must give the same status, with one error line of the judge.
        """
        table = self.root / "test-registry.txt"
        table.write_text(planted_registry(("step-memory", {"compile": 4, "link": 1, "test": 0}, "GB")))
        ledgers = self.root / "test-ledgers"
        ledgers.mkdir()
        record_path = Path(cost_record.test_record_file(self.build, "neg_size"))

        def record() -> dict[str, object]:
            """Return the record of the test neg_size, and remove it, or an empty record."""
            try:
                found = json.loads(record_path.read_text())
            except (OSError, ValueError):
                return {}
            record_path.unlink()
            return found if isinstance(found, dict) else {}

        def run_driver(launcher_name: str) -> tuple[int, str]:
            """Run the driver with the planted registry, and with this value of the variable of the launcher.

            The empty value makes the driver judge the fixture itself.
            """
            status, _, said, _ = self.run("neg_size", *SIZE, CRUCIBLE_TEST_REGISTRY=str(table),
                                          CRUCIBLE_TEST_LEDGERS=str(ledgers), CRUCIBLE_TEST_LAUNCHED=launcher_name)
            return status, said

        status, said = run_driver("")
        driver = record()
        self.expect(status == 1 and said.count("error: [step-memory] the test neg_size took") == 1,
                    f"the driver refuses a fixture above the limit of the kind test of step-memory: {status} "
                    f"{said[-400:]}")
        source = str(self.root / "neg" / "neg_size.cpp")
        # The launcher gives the driver the variable of the launcher.  The run has no store and no GITHUB_ACTIONS.
        # Its verdict is then the same on a CI runner.
        environment = proc.environment({test_launcher.REGISTRY_ENV: str(table), test_launcher.LEDGERS_ENV: str(ledgers),
                                        "CRUCIBLE_NEG_CACHE": "0"})
        environment.pop("GITHUB_ACTIONS", None)
        launched = proc.run(proc.Command(
            [sys.executable, "-S", str(LOOP), "test-step", "--build-dir", str(self.build), "--name", "neg_size",
             sys.executable, *DRIVER, str(self.build), source, "neg_size", *SIZE],
            timeout_s=proc.TOOL_S, env=environment))
        launcher = record()
        self.expect(launched.exit == status and launched.err.count("error: [step-memory] the test neg_size took") == 1,
                    f"the launcher refuses the same fixture, and the driver under it does not judge again: "
                    f"{launched.exit} {launched.err[-400:]}")
        # The cost block holds the times of each run, which are not equal.
        same_fields = set(driver) == set(launcher) and {key: driver[key] for key in driver if key != "cost"} == {
            key: launcher[key] for key in launcher if key != "cost"}
        driver_cost, launcher_cost = driver.get("cost"), launcher.get("cost")
        same_costs = isinstance(driver_cost, dict) and isinstance(launcher_cost, dict) and set(driver_cost) == set(
            launcher_cost)
        self.expect(same_fields and same_costs and driver.get("result") == "rejected" and driver.get("step") == "test",
                    f"the record of the driver and the record of the launcher hold the same fields and the same "
                    f"verdict: {driver} {launcher}")
        table.write_text(planted_registry(("step-memory", {"compile": 4, "link": 1, "test": 2000}, "GB")))
        status, said = run_driver("")
        self.expect(status == 0 and "[step-" not in said and record().get("result") == "passed",
                    f"a fixture under the limit passes with no finding, and its record says passed: {status}")
        # A run from the store starts no process.  Its CPU time is then a part of its wall time, from the start of
        # the interpreter on.  The record gives each time with a precision of 1 ms.
        status, said = run_driver("")
        cost = record().get("cost")
        self.expect(status == 0 and isinstance(cost, dict) and cost["wall_s"] >= cost["cpu_s"] - 0.002,
                    f"the wall time of the record of the driver holds the start of its interpreter, and it is no "
                    f"less than its CPU time: {cost}")
        status, _ = run_driver("test_fixture")
        self.expect(status == 0 and not record_path.exists(),
                    "under the test launcher, the driver writes no record of the test")

    def check_stored_peak(self) -> None:
        """A result from the store gets the judge of the peak memory of the compile that made it.

        A run from the store starts no compiler, so the peak of the driver
        alone is far below each limit.  The check plants a peak of 2 GB in the
        stored result, above the planted limit of 1 GB of the kind test of
        step-memory.  The run from the store must then fail in the run that the
        driver judges and in the run that the launcher judges.  A stored result
        with no peak is a miss, and the driver compiles again.
        """
        table = self.root / "test-registry.txt"
        table.write_text(planted_registry(("step-memory", {"compile": 4, "link": 1, "test": 1}, "GB")))
        ledgers = self.root / "test-ledgers"
        ledgers.mkdir()
        limits = {test_launcher.REGISTRY_ENV: str(table), test_launcher.LEDGERS_ENV: str(ledgers)}
        refusal = "error: [step-memory] the test neg_size took"

        def run_judged() -> tuple[int, str, str, list[str]]:
            """Run the driver with the planted limits, and with no launcher, so the driver judges the fixture."""
            return self.run("neg_size", *SIZE, CRUCIBLE_TEST_LAUNCHED="", CRUCIBLE_TEST_REGISTRY=str(table),
                            CRUCIBLE_TEST_LEDGERS=str(ledgers))

        first = run_judged()
        entry = self.entry_path(first[3])
        newest = self.newest_result(entry)
        stored_peak = newest.get("peak_rss_kb") if newest is not None else None
        self.expect(first[0] == 0 and isinstance(stored_peak, int) and 0 < stored_peak < 1 << 20,
                    f"a compile below the limit passes, and the store keeps the peak memory of the compile: "
                    f"{first[0]} {stored_peak} {first[3]}")
        decoded = store.decode_entry(entry.read_bytes()) if entry is not None and entry.is_file() else None
        if entry is None or decoded is None:
            return
        results = store.unpack_results(decoded)
        results[0]["peak_rss_kb"] = 2 << 20
        entry.write_bytes(store.encode_entry(store.pack_entry(results)))
        replay = run_judged()
        self.expect(replay[0] == 1 and self.has(replay[3], "the result comes from the store")
                    and replay[2].count(refusal) == 1,
                    f"the driver refuses a result from the store whose compile was above the limit: {replay[0]} "
                    f"{replay[3]} {replay[2][-400:]}")
        # The launched runs have a store of their own.  The launcher gives the driver its clean environment, which is
        # a part of the key of the compile.  A run of this check under the launcher has that environment too, so a
        # shared store would give the first launched run the entry with the planted peak.
        launched_caches = self.root / "launched-caches"
        launched_store = launched_caches / "neg"
        environment = proc.environment({**limits, "CRUCIBLE_CACHE_DIR": str(launched_caches)})
        environment.pop("GITHUB_ACTIONS", None)

        def launch() -> proc.Completed:
            """Run the fixture through the test launcher, with the planted limits and the store of the check."""
            return proc.run(proc.Command(
                [sys.executable, "-S", str(LOOP), "test-step", "--build-dir", str(self.build), "--name", "neg_size",
                 sys.executable, *DRIVER, str(self.build), str(self.root / "neg" / "neg_size.cpp"), "neg_size",
                 *SIZE],
                timeout_s=proc.TOOL_S, env=environment))

        stored = launch()
        launched_entry = self.entry_path(stored.err.splitlines(), launched_store)
        launched_decoded = (store.decode_entry(launched_entry.read_bytes())
                            if launched_entry is not None and launched_entry.is_file() else None)
        self.expect(stored.exit == 0 and "compiled (no entry)" in stored.err and launched_decoded is not None,
                    f"a launched compile below the limit passes and stores its result: {stored.exit} "
                    f"{stored.err[-400:]}")
        if launched_entry is not None and launched_decoded is not None:
            launched_results = store.unpack_results(launched_decoded)
            launched_results[0]["peak_rss_kb"] = 2 << 20
            launched_entry.write_bytes(store.encode_entry(store.pack_entry(launched_results)))
            launched = launch()
            self.expect(launched.exit == 1 and "the result comes from the store" in launched.err
                        and launched.err.count(refusal) == 1,
                        f"the launcher refuses a result from the store whose compile was above the limit, with the "
                        f"peak of the fixture record of the run: {launched.exit} {launched.err[-400:]}")
        del results[0]["peak_rss_kb"]
        entry.write_bytes(store.encode_entry(store.pack_entry(results)))
        again = run_judged()
        self.expect(again[0] == 0 and self.has(again[3], "compiled (the stored result holds no peak memory"),
                    f"a stored result with no peak memory is a miss: {again[0]} {again[3]}")

    def check_several_results(self) -> None:
        """An entry keeps the result of earlier inputs, so the undo of an edit uses the store."""
        header = self.root / "include/a/A.h"
        original = header.read_text()
        first = self.run("neg_size", *SIZE)
        entry = self.entry_path(first[3])
        self.expect(self.has(first[3], "stored") and len(self.results_of(entry)) == 1,
                    f"the first compile stores one result: {first[3]}")
        header.write_text(original + "// an edit\n")
        self.settle()
        edited = self.run("neg_size", *SIZE)
        self.expect(self.has(edited[3], f"compiled (a dependency changed: {header})") and self.has(edited[3], "stored")
                    and len(self.results_of(entry)) == 2,
                    f"an edit adds a second result to the entry: {edited[3]} {len(self.results_of(entry))}")
        header.write_text(original)
        undone = self.run("neg_size", *SIZE)
        self.expect(undone[0] == 0 and self.has(undone[3], "the result comes from the store") and undone[1] == first[1],
                    f"the undo of the edit uses the earlier result: {undone[3]}")
        self.expect(len(self.results_of(entry)) == 2, "a result from the store writes no result")
        header.write_text(original + "// an edit\n")
        redone = self.run("neg_size", *SIZE)
        self.expect(self.has(redone[3], "the result comes from the store"),
                    f"the edit again uses the newest result: {redone[3]}")

    def check_command_index(self) -> None:
        """The driver keeps each compile of the database in one index, and uses it only while the database is the same.

        The command index of the driver gives the rules.
        """
        database = compdb.database_file(self.build)
        source = str(self.root / "neg" / "neg_size.cpp")
        clock = self.started_at(database)["CRUCIBLE_NEG_NOW_NS"]
        fresh = self.run("neg_size", *SIZE, CRUCIBLE_NEG_NOW_NS=clock)
        index = store.command_index(self.build, store.database_fields(store.database_statuses(self.build)))
        self.expect(fresh[0] == 0 and not index.exists(),
                    f"the driver writes no index while the compile database is new: {fresh[0]} {fresh[3]}")
        first = self.run("neg_size", *SIZE)
        entry = store.indexed_file(index, source)
        try:
            recorded = json.loads(entry.read_text())
        except (OSError, ValueError):
            recorded = {}
        command = recorded.get("command")
        indexed = len(sorted(index.glob("*.json"))) - 1
        self.expect(first[0] == 0 and isinstance(command, list) and indexed >= 2,
                    f"the first fixture writes the index of each compile: {first[0]} {indexed} {recorded}")
        if not isinstance(command, list):
            return
        recorded["command"] = [*command, "-Dint=char"]
        entry.write_text(json.dumps(recorded))
        planted = self.run("neg_size", *SIZE)
        self.expect(planted[0] == 1 and "compiled successfully" in planted[2],
                    f"the driver uses the index while the compile database is the same: {planted[0]} {planted[3]}")
        database.write_text(database.read_text())
        self.settle()
        rewritten = self.run("neg_size", *SIZE)
        renewed = store.command_index(self.build, store.database_fields(store.database_statuses(self.build)))
        self.expect(rewritten[0] == 0 and self.has(rewritten[3], "the result comes from the store")
                    and renewed.is_dir() and not index.exists(),
                    f"a rewritten compile database replaces the index: {rewritten[0]} {rewritten[3]}")
        # A new fixture changes the fixture list and not the compile database, and the index must not hide it.
        listed = compdb.fixture_list(self.build)
        added = self.root / "neg" / "neg_added.cpp"
        added.write_text((self.root / "neg" / "neg_size.cpp").read_text())
        listed.write_text(f"{source}\t{added}\n")
        self.settle()
        found = self.run("neg_added", *SIZE)
        grown = store.command_index(self.build, store.database_fields(store.database_statuses(self.build)))
        self.expect(found[0] == 0 and grown != renewed and grown.is_dir() and not renewed.exists(),
                    f"a change of the fixture list alone replaces the index, and the new fixture has the command of its "
                    f"template: {found[0]} {found[3]}")
        listed.unlink()
        added.unlink()

    def check_index_lock(self) -> None:
        """A fixture that waited for the lock of the index reads the database that stands after the wait, one time."""
        database = compdb.database_file(self.build)
        source = self.root / "neg" / "neg_size.cpp"
        real_lock = fcntl.flock

        def lock_after_configure(lock: TextIO, kind: int) -> None:
            """Take the lock after a configure wrote the database again."""
            database.write_text(database.read_text())
            self.settle()
            real_lock(lock, kind)

        database.write_text(database.read_text())
        self.settle()
        with (
            mock.patch.object(fcntl, "flock", lock_after_configure),
            mock.patch.object(compdb, "entries", wraps=compdb.entries) as entries,
        ):
            found = store.find_compile_command(self.build, source)
        index = store.command_index(self.build, store.database_fields(store.database_statuses(self.build)))
        self.expect(found is not None and entries.call_count == 1 and index.is_dir(),
                    f"a fixture writes the index of a database that a configure wrote while the fixture waited for the "
                    f"lock: {entries.call_count} parses, {index.is_dir()}")
        database.write_text(database.read_text())
        clock = self.started_at(database)
        with (
            mock.patch.dict(os.environ, clock),
            mock.patch.object(compdb, "entries", wraps=compdb.entries) as entries,
        ):
            found = store.find_compile_command(self.build, source)
        self.expect(found is not None and entries.call_count == 1,
                    f"with a new database, a fixture parses it one time and not with the lock: {entries.call_count}")
        self.settle()

    def check_driver_answers(self) -> None:
        """A new assembler on a path that the compiler driver searches gives a new key, also with a memo of answers.

        COMPILER_PATH puts an empty directory first in the program search of
        the driver.  The first run keeps the answers of the driver in a memo,
        and a new program `as` in that directory changes the answer for the
        assembler.
        """
        programs = self.root / "programs"
        programs.mkdir()
        env = {"COMPILER_PATH": str(programs)}
        stored = self.run("neg_convert", *CONVERT, **env)
        memos = sorted((self.store / "memo").glob("answers-*.json"))
        self.expect(stored[0] == 0 and self.has(stored[3], "stored") and len(memos) == 1,
                    f"the first run stores and keeps the answers of the driver: {stored[3]} {memos}")
        again = self.run("neg_convert", *CONVERT, **env)
        self.expect(self.has(again[3], "the result comes from the store"),
                    f"the answers of the memo give the same key: {again[3]}")
        assembler = programs / "as"
        assembler.write_text('#!/bin/sh\nexec as "$@"\n')
        assembler.chmod(0o755)
        planted = self.run("neg_convert", *CONVERT, **env)
        self.expect(planted[0] == 0 and self.has(planted[3], "compiled (no entry)"),
                    f"a new assembler in COMPILER_PATH gives a new key: {planted[3]}")

    def check_digest_memo(self) -> None:
        """The digest memo of a fixture gives a kept hash only while the stat fields of the file are the same.

        An edit that keeps the size of a header changes its change time, so
        the driver reads the header again.
        """
        header = self.root / "include/a/A.h"
        memo = self.build / "neg-compile" / "neg_size" / f"neg_size{store._DIGESTS_SUFFIX}"
        self.run("neg_size", *SIZE)
        second = self.run("neg_size", *SIZE)
        try:
            kept = json.loads(memo.read_text())["files"]
        except (OSError, ValueError, KeyError):
            kept = {}
        self.expect(self.has(second[3], "the result comes from the store") and str(header) in kept,
                    f"a result from the store keeps the hash of each dependency: {second[3]} {sorted(kept)}")
        self.expect(len(SAME_SIZE_A) == len(FILES["include/a/A.h"]), "the edit keeps the size of the header")
        header.write_text(SAME_SIZE_A)
        edited = self.run("neg_size", *SIZE)
        self.expect(edited[0] == 1 and "compiled successfully" in edited[2]
                    and self.has(edited[3], f"compiled (a dependency changed: {header})"),
                    f"an edit of a header that keeps its size compiles the fixture again: {edited[0]} {edited[3]}")

    def check_budget_memo(self) -> None:
        """The budget memo gives the rule only while the registry and the ledger have the same stat fields.

        The ledger does not exist, as in the tree when no fixture has a row.
        The memo keeps the budget all the same, and a new ledger replaces it.
        The new ledger holds a row that does not name a fixture, and its error
        shows the read.  A new registry with no rule step-cost then replaces
        the memo too, and its error shows the read.
        """
        table = self.root / "registry.txt"
        count_ledger = self.root / "step-cost.txt"
        env = {"CRUCIBLE_NEG_REGISTRY": str(table), "CRUCIBLE_NEG_INSTRUCTIONS_LEDGER": str(count_ledger)}
        table.write_text(cost_registry(2000))
        self.settle()
        quiet = self.run("neg_convert", *CONVERT, **env)
        memos = sorted((self.store / "memo").glob("budget-*.json"))
        self.expect(quiet[0] == 0 and "[step-cost]" not in quiet[1] and len(memos) == 1,
                    f"a run under the limit gives no finding and keeps the settled budget: {quiet[0]} {memos}")
        plant_ledger(count_ledger, "step-cost", "neg_convert | fixture | 1 | - | a planted reason\n")
        listed = self.run("neg_convert", *CONVERT, **env)
        self.expect(listed[0] == 1 and f"{count_ledger}:4: a row is `- | fixture | VALUE | FIXTURE" in listed[1],
                    f"a new ledger replaces the kept budget: {listed[0]} {listed[3]}")
        count_ledger.unlink()
        table.write_text(planted_registry(("other-check", 2000, "s")))
        replaced = self.run("neg_convert", *CONVERT, **env)
        self.expect(replaced[0] == 1 and "has no limit of the kind fixture of the rule step-cost" in replaced[1],
                    f"a new registry replaces the kept budget: {replaced[0]} {replaced[3]}")

    def check_cross_root_hit(self) -> None:
        """A second work tree of the same files uses the result of the first, and its output names its own paths."""
        twin = self.twin()
        self.settle()
        first = self.run("neg_size", *SIZE)
        own_source = re.escape(str(twin.root / "neg" / "neg_size.cpp"))
        shared = twin.run("neg_size", *SIZE, own_source)
        self.expect(self.has(first[3], "stored") and self.has(shared[3], "the result comes from the store")
                    and shared[0] == 0 and self.entry_path(first[3]) == twin.entry_path(shared[3]),
                    f"the second tree uses the entry of the first: {first[3]} {shared[0]} {shared[3]}")
        self.expect(str(twin.root / "neg") in shared[1] and f"{self.root}/" not in shared[1],
                    f"the stored output names the paths of the second tree: {shared[1]}")
        foreign = twin.run("neg_size", *SIZE, re.escape(str(self.root / "neg" / "neg_size.cpp")))
        self.expect(foreign[0] == 1 and "expected diagnostic not found" in foreign[2],
                    f"a regex sees the paths of the tree that runs only: {foreign[0]} {foreign[3]}")

    def check_cross_root_text(self) -> None:
        """A dependency that holds the text of the root of the reading tree gives no result from a different root.

        The header A.h of both trees compares its own __FILE__ with its path in
        the second tree.  The first tree stores its result.  In the second tree
        the assertion of the header fails, so the stored output is stale there.
        """
        twin = self.twin()
        header = ("#pragma once\n"
                  "constexpr bool same_text(const char* left, const char* right) {\n"
                  "    while (*left != '\\0' && *left == *right) { ++left; ++right; }\n"
                  "    return *left == *right;\n"
                  "}\n"
                  f'static_assert(!same_text(__FILE__, "{twin.root}/include/a/A.h"),\n'
                  '              "the header is in the second tree");\n'
                  "struct A { int field; };\n")
        for tree in (self, twin):
            (tree.root / "include/a/A.h").write_text(header)
        self.settle()
        first = self.run("neg_size", *SIZE)
        self.expect(first[0] == 0 and self.has(first[3], "stored")
                    and "the header is in the second tree" not in first[1],
                    f"the first tree stores its result: {first[0]} {first[3]}")
        twin_header = twin.root / "include/a/A.h"
        second = twin.run("neg_size", *SIZE, "the header is in the second tree")
        self.expect(second[0] == 0 and twin.has(second[3], f"compiled (a dependency holds the text of a root: "
                                                           f"{twin_header})")
                    and twin.has(second[3], f"not stored (a dependency holds the text of a root: {twin_header})"),
                    f"the second tree compiles, and its header fails: {second[0]} {second[3]}")

    def check_cross_root_edit(self) -> None:
        """A second tree with a different header, or a new name in a search root, takes no result of the first tree."""
        twin = self.twin()
        twin_header = twin.root / "include/a/A.h"
        twin_header.write_text("#pragma once\nstruct A { char field; };\n")
        self.settle()
        self.run("neg_size", *SIZE)
        edited = twin.run("neg_size", *SIZE)
        self.expect(edited[0] == 1 and "compiled successfully" in edited[2]
                    and twin.has(edited[3], f"compiled (a dependency changed: {twin_header})"),
                    f"a different header in the second tree compiles the fixture there: {edited[0]} {edited[3]}")
        self.run("neg_convert", *CONVERT)
        shared = twin.run("neg_convert", *CONVERT)
        self.expect(twin.has(shared[3], "the result comes from the store"),
                    f"the second tree takes the result of a fixture whose inputs are the same: {shared[3]}")
        (twin.root / "include/b/Other.h").write_text("#pragma once\n")
        rooted = twin.run("neg_convert", *CONVERT)
        self.expect(rooted[0] == 0
                    and twin.has(rooted[3], f"compiled (a search directory changed: {twin.root / 'include'})"),
                    f"a new name in a search directory of the second tree compiles the fixture there: {rooted[3]}")

    def check_eviction(self) -> None:
        """A write into a bucket above its share removes the entries of that bucket unused for the longest time.

        With a limit of 4 MB, the entries use 15/16 of it, so each of the 256
        buckets has a share of 15360 bytes on the disk.  The bucket of the entry
        gets four planted entries of 8192 bytes, and a different bucket gets one
        planted entry larger than the full limit.  The write reads only its own
        bucket, so the large entry stays.
        """
        first = self.run("neg_convert", *CONVERT)
        entry = self.entry_path(first[3])
        self.expect(entry is not None and entry.is_file(), f"the convert fixture has an entry: {first[3]}")
        if entry is None or not entry.is_file():
            return
        entry.unlink()
        share = int((4 << 20) * (1 - store._MEMO_PART)) // store._BUCKETS
        unused = []
        for index in range(4):
            path = entry.parent / f"{index:064x}"
            path.write_bytes(bytes(8192))
            moment = time.time() - 86400 + index
            os.utime(path, (moment, moment))
            unused.append(path)
        other = self.store / "entries" / ("01" if entry.parent.name == "00" else "00") / f"{9:064x}"
        other.parent.mkdir(parents=True, exist_ok=True)
        other.write_bytes(bytes(8 << 20))
        moment = time.time() - 2 * 86400
        os.utime(other, (moment, moment))
        stored = self.run("neg_convert", *CONVERT, CRUCIBLE_NEG_CACHE_MAX_MB="4")
        remaining = [path for path in unused if path.exists()]
        bucket_total = sum(path.stat().st_blocks * 512 for path in entry.parent.iterdir())
        self.expect(self.has(stored[3], "stored") and entry.is_file(), f"the new entry stays: {stored[3]}")
        self.expect(len(remaining) <= 1 and remaining == unused[len(unused) - len(remaining):]
                    and (bucket_total <= share or not remaining),
                    f"the entries of the bucket unused for the longest time go: {[path.name[-1] for path in remaining]}")
        self.expect(other.is_file(), "a write does not remove an entry of a different bucket")

    def check_memo_sweep(self) -> None:
        """A write sweeps the memos when they use more than their part of the limit, the oldest write first.

        With a limit of 4 MB, the memos can use 256 KB.  The check plants 64
        memos of 8192 bytes with an old write, 512 KB on the disk, and a sweep
        stamp older than the sweep interval.  A write then removes the oldest
        memos until the memos use at most 90 percent of their part.
        """
        (self.store / "memo").mkdir(parents=True, exist_ok=True)
        planted = []
        for index in range(64):
            path = self.store / "memo" / f"file-{index:032x}.json"
            path.write_bytes(bytes(8192))
            moment = time.time() - 86400 + index
            os.utime(path, (moment, moment))
            planted.append(path)
        stamp = self.store / store._MEMO_SWEEP_STAMP
        stamp.touch()
        moment = time.time() - 2 * store._MEMO_SWEEP_SECONDS
        os.utime(stamp, (moment, moment))
        stored = self.run("neg_convert", *CONVERT, CRUCIBLE_NEG_CACHE_MAX_MB="4")
        part = int((4 << 20) * store._MEMO_PART)
        memo_total = sum(path.stat().st_blocks * 512 for path in (self.store / "memo").iterdir())
        remaining = [path for path in planted if path.exists()]
        self.expect(self.has(stored[3], "stored"), f"the convert fixture stores its result: {stored[3]}")
        self.expect(memo_total <= part and remaining == planted[len(planted) - len(remaining):],
                    f"the memos with the oldest write go until the memos fit their part: {memo_total} bytes on the "
                    f"disk for a part of {part}, {len(remaining)} planted memos remain")

    def check_unmatched_error(self) -> None:
        """An error that no regex matches fails the fixture, unless the ledger names it, also from the store.

        neg_two_reasons fails for two reasons: the static assertion that SIZE
        matches, and a name that is not declared.  A listed fixture gives no
        finding and removes the old warnings file of its fixture, and a listed
        fixture with no such error gives no finding.
        """
        # The planted ledger does not exist until a case writes it, so it has no row.
        ledger = self.root / "fixture-own-reason.txt"
        warnings = self.root / "warnings"
        env = {"CRUCIBLE_NEG_REASON_LEDGER": str(ledger)}
        own_file = warnings / "fixture-own-reason.neg_two_reasons.txt"

        def finding(text: str, level: str) -> str | None:
            """Return the first finding line of the level of the check fixture-own-reason in a standard output."""
            return next((line for line in text.splitlines() if f": {level}: [fixture-own-reason] " in line), None)

        first = self.run("neg_two_reasons", *SIZE, warnings_dir=warnings, **env)
        line = finding(first[1], "error")
        self.expect(first[0] == 1 and line is not None and "was not declared" in line and self.has(first[3], "stored"),
                    f"an error that no regex matches fails the fixture: {first[0]} {line} {first[3]}")
        stored = self.run("neg_two_reasons", *SIZE, warnings_dir=warnings, **env)
        line = finding(stored[1], "error")
        self.expect(stored[0] == 1 and self.has(stored[3], "the result comes from the store") and line is not None
                    and "the stored compile" in line and "was not declared" in line,
                    f"a stored result with an error that no regex matches fails too: {stored[0]} {line}")
        both = self.run("neg_two_reasons", *SIZE, *PROBE, warnings_dir=warnings, **env)
        self.expect(both[0] == 0 and finding(both[1], "error") is None and finding(both[1], "warning") is None,
                    f"a fixture whose errors each have a regex passes: {both[0]} {both[1]}")
        plant_ledger(ledger, "fixture-own-reason", "- | - | admit | neg_two_reasons | a planted reason\n")
        warnings.mkdir(parents=True, exist_ok=True)
        own_file.write_text("test/neg_two_reasons.cpp:0: warning: [fixture-own-reason] an old warning\n")
        listed = self.run("neg_two_reasons", *SIZE, warnings_dir=warnings, **env)
        self.expect(listed[0] == 0 and finding(listed[1], "error") is None and finding(listed[1], "warning") is None
                    and not own_file.exists(),
                    f"a listed fixture gives no finding, and the old warnings file of its fixture goes: {listed[0]} "
                    f"{listed[1]}")
        stale = self.run("neg_two_reasons", *SIZE, *PROBE, warnings_dir=warnings, **env)
        self.expect(stale[0] == 0 and finding(stale[1], "error") is None and finding(stale[1], "warning") is None
                    and not own_file.exists(),
                    f"a listed fixture with no such error gives no finding: {stale[0]} {stale[1]}")
        plant_ledger(ledger, "fixture-own-reason", "neg_two_reasons\n")
        malformed = self.run("neg_size", *SIZE, **env)
        line = finding(malformed[1], "error")
        self.expect(malformed[0] == 1 and line is not None and f"{ledger}:4: " in line,
                    f"a malformed ledger row fails at its line: {malformed[0]} {line}")
        plant_ledger(ledger, "fixture-own-reason", "- | - | 1 | neg_two_reasons | a planted reason\n")
        malformed = self.run("neg_size", *SIZE, **env)
        line = finding(malformed[1], "error")
        self.expect(malformed[0] == 1 and line is not None and f"{ledger}:4: " in line,
                    f"a row whose value is not the word admit fails at its line: {malformed[0]} {line}")
        plant_ledger(ledger, "fixture-own-reason", "- | some-kind | admit | neg_two_reasons | a planted reason\n")
        malformed = self.run("neg_size", *SIZE, **env)
        line = finding(malformed[1], "error")
        self.expect(malformed[0] == 1 and line is not None
                    and f"{ledger}:4: a row is `- | - | admit | FIXTURE | REASON`" in line,
                    f"a row with a kind fails at its line: {malformed[0]} {line}")
        plant_ledger(ledger, "fixture-own-reason", "")
        ledger.chmod(0)
        try:
            unreadable = self.run("neg_size", *SIZE, **env)
        finally:
            ledger.chmod(0o644)
        line = finding(unreadable[1], "error")
        # Root reads each file, so the case holds nothing there.
        is_refused = unreadable[0] == 1 and line is not None and "cannot be read" in line
        self.expect(is_refused or os.geteuid() == 0, f"a ledger that cannot be read fails: {unreadable[0]} {line}")
        ledger.unlink()
        absent = self.run("neg_size", *SIZE, **env)
        self.expect(absent[0] == 0 and finding(absent[1], "error") is None,
                    f"a ledger that does not exist has no row: {absent[0]} {absent[1]}")

    def plugin_flags(self) -> tuple[list[str], str]:
        """Return the plugin flags of the build of the source tree, and the source root of that build.

        The flags are the arguments of the first C++ compile of the compile
        database of that build that load the quarantine plugin or give it an
        argument, and the definition of QUARANTINE_MACRO.  With that macro, the
        region macros give the pragmas.  The test takes the flags from the
        build, and it then follows each change of
        utils/tools/quarantine/Quarantine.cmake.  The source root is
        CMAKE_HOME_DIRECTORY of the cache of the build, or an empty text.
        """
        command = self.tree_command()
        try:
            source_root = cmake.cache_value(self.tree_build, "CMAKE_HOME_DIRECTORY") or ""
        except cmake.CmakeError:
            source_root = ""
        return [arg for arg in command if arg.startswith(("-fplugin=", PLUGIN_ARGUMENT))
                or arg == f"-D{QUARANTINE_MACRO}"], source_root

    def census_of(self, fixture: str) -> tuple[str | None, tuple[cost_record.CensusFinding, ...] | None]:
        """Return the census stamp and the census of the record of one fixture, or None and None with no record."""
        try:
            record = cost_record.read_fixture(Path(cost_record.fixture_record_file(self.build, fixture)))
        except cost_record.RecordError:
            return None, None
        return record.census_stamp, record.census

    def has_census(self, fixture: str, kind: str, line: int, entity: str) -> bool:
        """Return True when the census of the record of one fixture holds a finding of the kind at the line."""
        _, census = self.census_of(fixture)
        return census is not None and any(
            (found_kind, found_line, found_entity) == (kind, line, entity) for found_kind, found_line, _, found_entity
            in census)

    def tree_command(self) -> list[str]:
        """Return the first C++ compile command of the compile database of the build of the source tree."""
        entry = next((entry for entry in compdb.entries(self.tree_build)
                      if entry.file.endswith((".cpp", ".cc", ".cxx"))), None)
        return list(entry.argv()) if entry is not None else []

    def check_plugin_census(self) -> None:
        """The record of a fixture holds the findings of the plugin in its source, from a compile and from the store.

        neg_std_object fails for its own reason.  The planted rule table gives
        neg/ the enforce mode error, and the object of std::byte is then an
        error of the plugin.  That error fails no fixture, and the census of
        the record holds it with the stamp argument of the command.  A result
        from the store gives the same census.  The command of neg_size loads no
        plugin, and its record has no census.
        """
        if not self.plant_plugin_tree():
            return
        self.settle()
        row = next((row for row in self.database_rows() if str(row["file"]).endswith("neg_std_object.cpp")), None)
        stamp = store.census_stamp(list(row["arguments"])) if row is not None else None
        compiled = self.run("neg_std_object", *OWN)
        compiled_census = self.census_of("neg_std_object")
        self.expect(compiled[0] == 0 and self.has(compiled[3], "compiled")
                    and self.has_census("neg_std_object", "std-object", 3, "std::byte")
                    and stamp is not None and compiled_census[0] == stamp,
                    f"a compile writes the finding of the plugin and its stamp {stamp} into the record: {compiled[0]} "
                    f"{compiled_census} {compiled[1]}")
        stored = self.run("neg_std_object", *OWN)
        self.expect(stored[0] == 0 and self.has(stored[3], "the result comes from the store")
                    and self.census_of("neg_std_object") == compiled_census,
                    f"a result from the store gives the same census: {stored[3]} {self.census_of('neg_std_object')}")
        plain = self.run("neg_size", *SIZE)
        self.expect(plain[0] == 0 and self.census_of("neg_size") == (None, None),
                    f"a fixture whose command loads no plugin has no census: {self.census_of('neg_size')}")

    def check_section_census(self) -> None:
        """The census of a fixture that compiles comes from the section of its object, and the store keeps no such run.

        neg_region_compiles holds a raw array in a region and no reason to
        fail.  Its compile succeeds, and the fixture fails.  The census holds
        the opted-out finding and the region, from the section.  A second run
        compiles again, because the store keeps no object, and it gives the
        same census.
        """
        if not self.plant_plugin_tree():
            return
        self.settle()
        expected = {("region", 3), ("opted-out", 4)}
        for attempt in ("first", "second"):
            result = self.run("neg_region_compiles", *OWN)
            stamp, census = self.census_of("neg_region_compiles")
            found = {(kind, line) for kind, line, _, _ in census or ()}
            self.expect(result[0] == 1 and self.has(result[3], "compiled (")
                        and not self.has(result[3], "the result comes from the store")
                        and stamp is not None and found == expected
                        and self.has_census("neg_region_compiles", "opted-out", 4, "c-array-object raw_values"),
                        f"the {attempt} run compiles, fails the fixture, and writes the census of the section: "
                        f"{result[0]} {stamp} {census} {result[3]}")

    def plant_plugin_tree(self) -> bool:
        """Add the plugin fixtures, the planted headers, a rule table and a compile row for each fixture to the tree.

        Each row takes the plugin flags of the build (plugin_flags), with the
        source root of that build changed to the root of this tree in each
        plugin argument that names a path under it.  So the plugin takes this
        tree as its source root.  A directory that such an argument names is
        made in this tree.  Each file that such an argument names gets its text
        of PLANTED_ARGUMENT_FILES.  `loop stamps` writes the rule table and the
        other stamps of the plugin from PLANTED_RULES.  Each row compiles with -Wall -Werror, as
        each compile of the source tree does, and it finds
        foundation/Quarantine.h in the include directory of the source tree,
        outside the root of the plugin.  Returns False, after a recorded
        failure, when the build gives no plugin, no source root or no rule
        table.  It also returns False when an argument names a file with no
        planted text.
        """
        flags, source_root = self.plugin_flags()
        if not source_root or not any(flag.startswith("-fplugin=") for flag in flags):
            self.expect(False, f"the build {self.tree_build} gives the quarantine plugin and its source root: {flags} "
                               f"{source_root!r}")
            return False
        local_flags: list[str] = []
        named_files: dict[str, Path] = {}
        for flag in flags:
            head, equals, value = flag.partition("=")
            if flag.startswith("-fplugin-arg-") and equals and (value == source_root
                                                                or value.startswith(source_root + os.sep)):
                local = Path(f"{self.root}{value[len(source_root):]}")
                if os.path.isdir(value):
                    local.mkdir(parents=True, exist_ok=True)
                elif os.path.isfile(value):
                    named_files[head.removeprefix(PLUGIN_ARGUMENT)] = local
                flag = f"{head}={local}"
            local_flags.append(flag)
        table_file = named_files.pop(RULES_KEY, None)
        if table_file is None or not set(named_files) <= set(PLANTED_ARGUMENT_FILES):
            self.expect(False, f"the plugin arguments of the build name the rule table under its source root, and "
                               f"no file other than those of {sorted(PLANTED_ARGUMENT_FILES)}: {named_files}")
            return False
        for key, local in named_files.items():
            local.parent.mkdir(parents=True, exist_ok=True)
            local.write_text(PLANTED_ARGUMENT_FILES[key])
        for name, text in {**PLUGIN_FIXTURES, **PLANTED_HEADERS}.items():
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_text(text)
        planted_rules = self.root / "planted-rules.txt"
        planted_rules.write_text(PLANTED_RULES)
        plugin_stamps.write_stamps(self.root, planted_rules, table_file.parent, None)
        rows = self.database_rows()
        include = str(store._REPO_ROOT / "include")
        for name in PLUGIN_FIXTURES:
            planted = ["-I", str(self.root / PLANTED_SEARCH[name])] if name in PLANTED_SEARCH else []
            rows.append({
                "directory": str(self.build),
                "file": str(self.root / name),
                "arguments": [self.cxx, "-std=c++20", "-Wall", "-Werror", *planted, "-I", include, *local_flags,
                              "-fdiagnostics-color=never", "-c", str(self.root / name), "-o",
                              str(self.build / f"{Path(name).stem}.o")],
            })
        compdb.plant(self.build, rows)
        return True

    def check_plugin_extra_error(self) -> None:
        """An error of the plugin that is no finding fails a fixture, and an error of a finding does not.

        The plugin refuses a region with a reason that has no class, at the
        line of foundation/Quarantine.h that spells _Pragma.  That error is no
        finding, and the rule of the reason sees it.  It fails the fixture,
        although the error of the fixture matches its regexes.  The error of
        the object of a std type is a finding of the mode error, and the
        driver hides it (sarif.is_plugin_result).
        """
        if not self.plant_plugin_tree():
            return
        refused = self.run("neg_region_unclassed", *OWN, CRUCIBLE_NEG_CACHE="0")
        line = next((text for text in refused[1].splitlines()
                     if ": error: [fixture-own-reason] " in text and "foundation/Quarantine.h:" in text), None)
        self.expect(refused[0] == 1 and line is not None,
                    f"an error of the plugin at foundation/Quarantine.h fails the fixture: {refused[0]} {refused[1]}")
        hidden = self.run("neg_std_object", *OWN, CRUCIBLE_NEG_CACHE="0")
        self.expect(hidden[0] == 0 and ": error: [fixture-own-reason] " not in hidden[1],
                    f"an error of a finding of the plugin fails no fixture: {hidden[0]} {hidden[1]}")

    def check_region_macros(self) -> None:
        """The region macros of foundation/Quarantine.h work through the driver, and the census shows it.

        neg_no_region holds a raw array with no region, and its census holds
        the finding of the array.  neg_region holds the same array inside a
        region, and its census holds the opted-out finding and the region.
        The planted rule table gives neg/ the enforce mode error, and the
        plugin gives a note of an opted-out finding there too.  A planted copy
        of the header with macros that give nothing makes the census of the
        region fixture hold the finding.  No finding fails a fixture.
        """
        if not self.plant_plugin_tree():
            return
        cases = (("neg_region", 4, False), ("neg_no_region", 2, True), ("neg_region_empty_header", 4, True))
        for fixture, line, is_found in cases:
            result = self.run(fixture, *OWN, CRUCIBLE_NEG_CACHE="0")
            stamp, census = self.census_of(fixture)
            self.expect(result[0] == 0 and census is not None
                        and self.has_census(fixture, "c-array-object", line, "raw_values") == is_found,
                        f"the census of {fixture} {'holds' if is_found else 'does not hold'} the array at line {line}: "
                        f"{result[0]} {stamp} {census} {result[1]}")
        _, census = self.census_of("neg_region")
        kinds = sorted(item[0] for item in census or ())
        self.expect(self.has_census("neg_region", "opted-out", 4, "c-array-object raw_values")
                    and kinds == ["opted-out", "region"],
                    f"the census of neg_region holds the opted-out finding and its region: {census}")


CHECKS: tuple[Callable[[StoreTest], None], ...] = (
    StoreTest.check_hit_and_header_edit,
    StoreTest.check_has_include,
    StoreTest.check_shadow_header,
    StoreTest.check_precompiled_header,
    StoreTest.check_unrelated_file,
    StoreTest.check_fatal_error,
    StoreTest.check_macro_include,
    StoreTest.check_quote_directory,
    StoreTest.check_parent_name,
    StoreTest.check_loader,
    StoreTest.check_message_language,
    StoreTest.check_identity_change,
    StoreTest.check_missing_log,
    StoreTest.check_internal_compiler_error,
    StoreTest.check_compiler_heap,
    StoreTest.check_cpu_limit,
    StoreTest.check_killed_compiler,
    StoreTest.check_store_off,
    StoreTest.check_stored_output_is_evaluated,
    StoreTest.check_eviction,
    StoreTest.check_memo_sweep,
    StoreTest.check_uncounted_budget,
    StoreTest.check_instruction_budget,
    StoreTest.check_inputs_record,
    StoreTest.check_test_record,
    StoreTest.check_stored_peak,
    StoreTest.check_command_index,
    StoreTest.check_index_lock,
    StoreTest.check_several_results,
    StoreTest.check_driver_answers,
    StoreTest.check_digest_memo,
    StoreTest.check_budget_memo,
    StoreTest.check_cross_root_hit,
    StoreTest.check_cross_root_text,
    StoreTest.check_cross_root_edit,
    StoreTest.check_unmatched_error,
    StoreTest.check_plugin_extra_error,
    StoreTest.check_region_macros,
    StoreTest.check_plugin_census,
    StoreTest.check_section_census,
)

SEARCH_LIST = """\
ignoring nonexistent directory "/opt/gcc/x86_64/include"
ignoring duplicate directory "/opt/inc/./"
  as it is a non-system directory that duplicates a system directory
#include "..." search starts here:
 /work/quote
#include <...> search starts here:
 /work/include
 /opt/gcc/include/c++
 /Library/Frameworks (framework directory)
End of search list.
"""
LOADER_OUTPUT = """\
\tlinux-vdso.so.1 (0x00007ffd)
\tlibz.so.1 => /lib64/libz.so.1 (0x00007f01)
\t/lib64/ld-linux-x86-64.so.2 (0x00007f02)
"""
LOADER_DEBUG = """\
     1234:\tfind library=libz.so.1 [0]; searching
     1234:\t search path=/opt/lib:glibc-hwcaps/x86-64-v3:\t\t(LD_LIBRARY_PATH)
     1234:\t  trying file=/opt/lib/libz.so.1
     1234:\t  trying file=glibc-hwcaps/x86-64-v3/libz.so.1
     1234:\t search cache=/etc/ld.so.cache
     1234:\t  trying file=/lib64/libz.so.1
"""


def planted_record(kind: sarif.Kind | None, context: sarif.Context | None, path: str, line: int, column: int,
                   message: str, nesting: int = 0, children: tuple[sarif.Diagnostic, ...] = ()) -> sarif.Diagnostic:
    """Return one record of a planted log, a diagnostic or a context line of the result."""
    return sarif.Diagnostic(kind, context, path, line, column, nesting, message, "", 0, False, "", children)


# A planted log of GCC with three errors.  The instantiation line and its step
# come before the first error, a note comes after it, and the function line
# comes before the third error.  UNMATCHED_LINES gives the lines of render().
UNMATCHED_LOG = sarif.Log("cc1plus", (
    planted_record(sarif.Kind.ERROR, None, "/w/include/a/A.h", 3, 5, "static assertion failed: the first reason",
                   children=(
                       planted_record(None, sarif.Context.INSTANTIATION, "/w/include/a/A.h", 0, 0,
                                      "In instantiation of 'struct S<int>':"),
                       planted_record(None, sarif.Context.INSTANTIATION_STEP, "/w/neg/neg_three.cpp", 4, 12,
                                      "required from here"),
                       planted_record(sarif.Kind.NOTE, None, "/w/include/a/A.h", 3, 5, "'false' evaluates to false",
                                      nesting=1),
                   )),
    planted_record(sarif.Kind.ERROR, None, "/w/neg/neg_three.cpp", 6, 13,
                   "'undeclared_name' was not declared in this scope"),
    planted_record(sarif.Kind.ERROR, None, "/w/neg/neg_three.cpp", 9, 3, "expected ';' before '}' token",
                   children=(planted_record(None, sarif.Context.FUNCTION, "/w/neg/neg_three.cpp", 0, 0,
                                            "In function 'int main()':"),)),
))
UNMATCHED_LINES = (
    "/w/include/a/A.h: In instantiation of 'struct S<int>':",
    "/w/neg/neg_three.cpp:4:12:   required from here",
    "/w/include/a/A.h:3:5: error: static assertion failed: the first reason",
    "  • 'false' evaluates to false",
    "/w/neg/neg_three.cpp:6:13: error: 'undeclared_name' was not declared in this scope",
    "/w/neg/neg_three.cpp: In function 'int main()':",
    "/w/neg/neg_three.cpp:9:3: error: expected ';' before '}' token",
)


def check_unmatched_errors(failures: list[str]) -> None:
    """Do a check of the errors of a planted log that each set of regexes reaches."""
    rendering = sarif.render(UNMATCHED_LOG)
    if rendering.lines != UNMATCHED_LINES:
        failures.append(f"the planted log renders as {rendering.lines}")
    first, second, third = UNMATCHED_LINES[2], UNMATCHED_LINES[4], UNMATCHED_LINES[6]
    cases: tuple[tuple[list[str], list[str]], ...] = (
        (["the first reason"], [second, third]),
        # A note after the head is a part of its error, and a step before the
        # head is a part of the error after it.
        (["evaluates to false", "was not declared", "expected .;."], []),
        (["required from here", "was not declared", "expected .;."], []),
        # The function line after the second error is a part of the third error.
        (["the first reason", "In function"], [second]),
        (["the first reason", "was not declared"], [third]),
        # A match that spans two lines reaches the diagnostic of each line.
        (["the first reason", "this scope\n/w/neg/neg_three.cpp: In"], []),
        ([], [first, second, third]),
    )
    for regexes, expected in cases:
        found = store.unmatched_errors(rendering, regexes)
        if found != expected:
            failures.append(f"with the regexes {regexes}, the errors that no regex reaches are {found}")
    notes = sarif.Log("cc1plus", (planted_record(sarif.Kind.NOTE, None, "/w/x.h", 1, 1, "a note"),))
    if store.unmatched_errors(sarif.render(notes), []):
        failures.append("a log with no error has no error that no regex reaches")
    fatal = sarif.Log("cc1plus", (planted_record(sarif.Kind.FATAL, None, "/w/x.cpp", 1, 10,
                                                 "nope/none.h: No such file or directory"),))
    fatal_rendering = sarif.render(fatal)
    if (store.unmatched_errors(fatal_rendering, []) != [fatal_rendering.lines[0]]
            or store.unmatched_errors(fatal_rendering, ["compilation terminated"])):
        failures.append("a fatal error is an error, and the line after its head is a part of it")
    own = store.summarise_errors(rendering, Path("/w/neg/neg_three.cpp"))
    if own != (3, [6, 9]):
        failures.append(f"the errors of the planted log at lines of the fixture are {own}")


def check_parsers(failures: list[str]) -> None:
    """Check the parsers and the pure functions of the store on planted input."""
    launched = f"/tmp/{tool_scratch.TEST_LABEL}-4242-x1y2z3"
    keyed = [store.keyed_value("TMPDIR", launched), store.keyed_value("TMP", launched + "/"),
             store.keyed_value("TMPDIR", "/var/tmp/"), store.keyed_value("PATH", launched)]
    if keyed[0] != keyed[1] or keyed[0] == launched or keyed[2:] != ["/var/tmp/", launched]:
        failures.append(f"a temporary directory of the test launcher is one placeholder in a key, and each other "
                        f"value stays: {keyed}")
    parsed = store.parse_dependency_file("out.o: a\\ b.h c.h \\\n d$$.h\\#e.h\n")
    if parsed != ["a b.h", "c.h", "d$.h#e.h"]:
        failures.append(f"the dependency file parse gives {parsed}")
    # The direct division of a text with no escape gives the words of the read of each character, for each text of at most
    # five characters of a set with each special one.
    texts = ("".join(parts) for length in range(6) for parts in itertools.product("a:\\$# \t\r\n\u00a0", repeat=length))
    different = [text for text in texts if store.dependency_words(text) != store.escaped_words(text)]
    if different:
        failures.append(f"{len(different)} dependency files give different words with no read of each character, such "
                        f"as {different[0]!r}")
    if store.parse_dependency_file("out.o: a.h\nb.h: c.h\n") is not None:
        failures.append("a dependency file with two rules is refused")
    # The shape of -MP and of the dependency file of a link: one phony rule for each prerequisite, also two times.
    phony = store.parse_dependency_file("program: a.o lib.a lib.a\n\na.o:\n\nlib.a:\n\nlib.a:\n")
    if phony != ["a.o", "lib.a", "lib.a"]:
        failures.append(f"a dependency file with a phony rule for each prerequisite gives {phony}")
    if store.parse_dependency_file("program: a.o\n\nother.o:\n") is not None:
        failures.append("a phony rule that names no prerequisite of the first rule is refused")
    named = store.parse_search_list(SEARCH_LIST)
    expected_named = ["/opt/gcc/x86_64/include", "/opt/inc/./", "/work/quote", "/work/include", "/opt/gcc/include/c++",
                      "/Library/Frameworks"]
    if named != expected_named:
        failures.append(f"the search list parse gives {named}")
    if store.parse_search_list(SEARCH_LIST.replace("End of search list.\n", "")) is not None:
        failures.append("a search list with no end line is refused")
    loader = store.parse_loader_list(LOADER_OUTPUT, LOADER_DEBUG, Path("/work"))
    expected_loader = (["/lib64/libz.so.1", "/lib64/ld-linux-x86-64.so.2"],
                       ["/opt/lib/libz.so.1", "/work/glibc-hwcaps/x86-64-v3/libz.so.1", "/lib64/libz.so.1"],
                       ["/etc/ld.so.cache"])
    if loader != expected_loader:
        failures.append(f"the loader list parse gives {loader}")
    if store.parse_loader_list("\tlibq.so.1 => not found\n", "", Path("/work")) is not None:
        failures.append("a loader list with an object that the loader does not find is refused")
    roots, probes = store.search_roots(["/s/sub"], ["/n/x.cpp", "/s/sub/../b/B.h"], ["/abs/m.h", "../m.h", "m.h"])
    expected_probes = [path for reach in ("/s/sub/../b/B.h", "/n/../b/B.h", "/s/sub/../b/../b/B.h", "/s/sub/../m.h",
                                          "/n/../m.h", "/s/sub/../b/../m.h", "/abs/m.h")
                       for path in (reach, reach + ".gch")]
    if roots != ["/s/sub", "/n", "/s/sub/../b"] or probes != expected_probes:
        failures.append(f"the search roots are {roots} and the probes are {probes}")
    env = store.compile_environment({"LC_ALL": "de_DE.UTF-8", "LANG": "en_US.UTF-8", "LANGUAGE": "de"})
    if env != {"LC_CTYPE": "de_DE.UTF-8", "LANG": "en_US.UTF-8", "LANGUAGE": "de", "LC_MESSAGES": "C"}:
        failures.append(f"the compile environment is {env}")
    report = store._report_module()
    if store._FIXTURE_NAME.pattern != report.WRITER_KEY.pattern:
        failures.append(f"the fixture name pattern {store._FIXTURE_NAME.pattern} is not WRITER_KEY of utils/assay/core/report.py")
    ledger_directory = rule_ledger.ledger_path("step-cost").parent
    if store._LEDGER_DIRECTORY != ledger_directory:
        failures.append(f"the directory of the fixture ledgers {store._LEDGER_DIRECTORY} is not the directory "
                        f"{ledger_directory} of utils/assay/core/ledger.py")
    with tempfile.TemporaryDirectory(prefix="neg-warnings-") as scratch:
        warnings_dir = Path(scratch)
        report.write_warnings(warnings_dir, store._REASON_CHECK,
                              [report.Finding("warning", "x.cpp", 0, store._REASON_CHECK, "m")], "neg_one")
        if not store._warnings_file(warnings_dir, store._REASON_CHECK, "neg_one").is_file():
            failures.append("the warnings file of a fixture has the name that check_report.write_warnings gives it")
    check_roots(failures)
    check_entry_format(failures)
    check_unmatched_errors(failures)
    check_census_words(failures)
    check_code_digest(failures)
    check_internal_errors(failures)
    check_refusal(failures)


def check_refusal(failures: list[str]) -> None:
    """Check that a result tells why the store did not keep it, and that a kept result has no such reason."""
    with tempfile.TemporaryDirectory(prefix="neg-refusal-") as scratch:
        base = Path(scratch).resolve()
        (base / "store" / "memo").mkdir(parents=True)
        result_store = store.ResultStore(base / "store", 1 << 20)
        depfile = base / "neg_one.d"

        def compiled(*_: object) -> store.CompileResult:
            """Write the dependency file of a compile that fails, and give its result."""
            depfile.write_text("neg_one.o: a.h\n", encoding="utf-8")
            return store.CompileResult(1, "", 0.1, 0.0, None)

        for kept in ((True, ""), (False, "a search directory changed")):
            with (
                mock.patch.object(store, "compile_key", lambda *_: ("0" * 64, "")),
                mock.patch.object(store, "run_compile", compiled),
                mock.patch.object(store, "read_log", lambda _path: (sarif.Log("cc1plus", ()), "")),
                mock.patch.object(store, "_record_compile", lambda *_, kept=kept: kept),
                contextlib.redirect_stderr(io.StringIO()),
            ):
                result, is_stored = store.obtain_result(
                    "neg_one", ["g++", "-MF", str(depfile)], base, base / "a.cpp", base / "a.o",
                    store.CostBudget({}, {}), result_store, "", store.Roots(str(base), str(base)), base / "a.sarif")
            if is_stored or result.refusal != kept[1]:
                failures.append(f"the refusal of a result that the store keeps ({kept[0]}) is {result.refusal!r}")


def check_code_digest(failures: list[str]) -> None:
    """Check that the hash of the driver changes with its code, and not with a comment, a docstring or an empty line."""
    base = '"""A module."""\nLIMIT = 3\n\n\ndef judge(value):\n    """Judge a value."""\n    return f"{value}" > "3"\n'
    same = {
        "a comment": base.replace("LIMIT = 3\n", "# The limit.\nLIMIT = 3  # three\n"),
        "a docstring": base.replace("A module.", "Another text.").replace("Judge a value.", "Judge."),
        "no docstring": base.replace('"""A module."""\n', "").replace('    """Judge a value."""\n', ""),
        "an empty line": base.replace("LIMIT = 3\n", "\n\nLIMIT = 3\n"),
    }
    other = {
        "a number": base.replace("LIMIT = 3", "LIMIT = 4"),
        "a text": base.replace('> "3"', '> "4"'),
        "a name": base.replace("def judge", "def judged"),
        "a text that is no docstring": base.replace("    return", '    "a text"\n    return'),
        "a mark in a text": base.replace('> "3"', '> "# 3"'),
    }
    with tempfile.TemporaryDirectory(prefix="code-digest-") as scratch:
        path, memo_dir = Path(scratch) / "driver", Path(scratch) / "memo"

        def digest_of(text: str) -> str:
            """Write a text into the file, and return the hash of its code."""
            path.write_text(text, encoding="utf-8")
            return store.code_digest(str(path), memo_dir)

        first = digest_of(base)
        failures += [f"{name} changes the hash of the code of the driver" for name, text in same.items()
                     if digest_of(text) != first]
        failures += [f"{name} does not change the hash of the code of the driver" for name, text in other.items()
                     if digest_of(text) == first]
        if digest_of(base) != first:
            failures.append("the same code gives the same hash again")
    if "__doc__" in Path(store.__file__).read_text(encoding="utf-8") + LOOP.read_text(encoding="utf-8"):
        failures.append("the driver reads a docstring, so code_digest() must hash the docstrings")


def check_internal_errors(failures: list[str]) -> None:
    """Check the signs of an internal compiler error, and the verdict of the fixture on such a compile."""
    argv = store.compile_argv(["g++", "-c", "/w/a.cpp"], Path("/w/a.o"), Path("/w/a.d"), Path("/w/a.sarif"))
    if store.PASS_EXIT_CODES not in argv:
        failures.append(f"each compile gets {store.PASS_EXIT_CODES}: {argv}")
    error = planted_record(sarif.Kind.ERROR, None, "/w/neg/neg_ice.cpp", 2, 3, "an earlier error")
    internal = planted_record(sarif.Kind.ICE, None, "/w/include/a.h", 7, 9, "Segmentation fault")
    cases = (
        (store.CompileResult(1, "", 0.1, 0.0, None, log=sarif.Log("cc1plus", (error, internal))),
         "an internal compiler error at /w/include/a.h:7:9: Segmentation fault"),
        (store.CompileResult(store.ICE_EXIT_CODE, "", 0.1, 0.0, None, log=sarif.Log("cc1plus", (error,))),
         f"the exit status {store.ICE_EXIT_CODE}"),
        (store.CompileResult(-9, "", 0.1, 0.0, None), "the signal 9 stopped the compiler driver"),
        (store.CompileResult(1, "", 0.1, 0.0, None, log=sarif.Log("cc1plus", (error,))), ""),
        (store.CompileResult(1, "a.cpp:1:1: error: x\ng++-16p: fatal error: Killed signal terminated program cc1plus\n",
                             0.1, 0.0, None),
         "a signal stopped the compiler: g++-16p: fatal error: Killed signal terminated program cc1plus"),
    )
    for result, text in cases:
        found = store.internal_error(result)
        if (text and text not in found) or (not text and found):
            failures.append(f"the internal compiler error of exit status {result.returncode} is {found!r}")
    printed = io.StringIO()
    with contextlib.redirect_stdout(printed), contextlib.redirect_stderr(printed):
        verdict = store.evaluate("neg_ice", Path("/w/neg/neg_ice.cpp"), ["an earlier error"], cases[0][0])
    if verdict != (1, None) or "Segmentation fault" not in printed.getvalue():
        failures.append(f"a fixture whose compile ends in an internal compiler error fails, also when each regex "
                        f"matches, and the message names the error: {verdict} {printed.getvalue()!r}")


def check_census_words(failures: list[str]) -> None:
    """Check the mode argument, the stamp argument and the census of a planted log (The quarantine plugin)."""
    from assay.guard.engines.plugin import runner as plugin_runner

    if store.QUARANTINE_ARGUMENT != plugin_runner.PLUGIN_ARGUMENT:
        failures.append(f"the plugin argument {store.QUARANTINE_ARGUMENT} of the driver is not PLUGIN_ARGUMENT "
                        f"{plugin_runner.PLUGIN_ARGUMENT} of the runner of the engine plugin")
    argv = ["g++", f"{PLUGIN_ARGUMENT}mode=error", f"{PLUGIN_ARGUMENT}stamp=0123abcd", "-c", "a.cpp"]
    if store._report_mode(argv) != ["g++", f"{PLUGIN_ARGUMENT}mode=report", *argv[2:]]:
        failures.append(f"the driver sets the mode of the plugin to report: {store._report_mode(argv)}")
    if store.census_stamp(argv) != "0123abcd" or store.census_stamp(["g++", "-c", "a.cpp"]) is not None:
        failures.append("the census stamp is the value of the stamp argument, and a command with none has none")
    source = Path("/w/neg/neg_census.cpp")
    log = sarif.Log("cc1plus", (
        planted_record(sarif.Kind.NOTE, None, str(source), 3, 9, "quarantine: std-object std::byte"),
        planted_record(sarif.Kind.NOTE, None, str(source), 3, 9, "quarantine: std-object std::byte"),
        planted_record(sarif.Kind.ERROR, None, str(source), 4, 5, "quarantine: c-library-call abort; use a type"),
        planted_record(sarif.Kind.NOTE, None, "/w/include/a.h", 2, 1, "quarantine: std-object std::span"),
        planted_record(sarif.Kind.ERROR, None, str(source), 7, 1, "the expected error of the fixture"),
    ))
    failed = store.CompileResult(1, "", 0.1, 0.0, None, log=log)
    directory, output = Path("/w"), Path("/w/no-such-directory/neg_census.o")
    expected = ("0123abcd", (("c-library-call", 4, 5, "abort"), ("std-object", 3, 9, "std::byte")))
    if store.fixture_census(failed, argv, directory, source, output) != expected:
        failures.append(f"the census holds each finding of the plugin in the source one time, with no advice and no "
                        f"other file: {store.fixture_census(failed, argv, directory, source, output)}")
    succeeded = store.CompileResult(0, "", 0.1, 0.0, None, log=log)
    rooted = [*argv, f"{PLUGIN_ARGUMENT}root=/w"]
    if store.fixture_census(succeeded, rooted, directory, source, output) is not None:
        failures.append("a compile that succeeds reads the section of its object and not the log, and no object gives "
                        "no census")
    if store.fixture_census(failed, ["g++", "-c", "a.cpp"], directory, source, output) is not None:
        failures.append("a command that loads no plugin gives no census")
    if store.fixture_census(store.CompileResult(1, "", 0.1, 0.0, None), argv, directory, source, output) is not None:
        failures.append("a compile with no log gives no census")


def check_roots(failures: list[str]) -> None:
    """Check the marks of the roots, the roots of a CMake cache and the refusal of an output with a NUL character."""
    with tempfile.TemporaryDirectory(prefix="neg-roots-") as scratch:
        base = Path(scratch).resolve()
        source, build = f"{base}/src", f"{base}/src/build"
        roots = store.Roots(source, build)
        text = f"{build}/x.o: {source}/include/a.h, {source}x and {base}/other"
        relabeled = roots.relabel(text)
        expected = f"\x00build root\x00/x.o: \x00source root\x00/include/a.h, \x00source root\x00x and {base}/other"
        if relabeled != expected or roots.restore(relabeled) != text:
            failures.append(f"the marks of a build root inside the source root give {relabeled!r}")
        if store.Roots("/", "/tmp").identity():
            failures.append("a root of fewer than two components takes no part in the marks")
        if not roots.holds_root(f"// {source}/x.h\n".encode()) or roots.holds_root(f"// {base}/srd\n".encode()):
            failures.append("a byte search finds the text of a root, and only that text")
        cmake.plant(base, cache={"OTHER": ("STRING", "x"), "CMAKE_HOME_DIRECTORY": source,
                                 "CMAKE_CACHEFILE_DIR": build})
        if store.build_roots(base).identity() != [build, source]:
            failures.append(f"the roots of a CMake cache are {store.build_roots(base).identity()}")
        if store.build_roots(base / "src").identity():
            failures.append("a build directory with no reply of the CMake cache has no root")
        dependency = base / "dependency.h"
        dependency.write_text("int value;\n")
        (base / "store" / "memo").mkdir(parents=True)
        result_store = store.ResultStore(base / "store", 1 << 20)
        settled_ns = time.time_ns() + 2 * store._SETTLE_NS
        empty_log = sarif.Log("cc1plus", ())
        nul_log = sarif.Log("cc1plus", (planted_record(sarif.Kind.ERROR, None, "/w/x.cpp", 1, 1, "a\x00b"),))
        cases = (
            (store.CompileResult(1, "a\x00b\n", 0.1, 0.0, None, log=empty_log), "an output with a NUL character"),
            (store.CompileResult(1, "a\n", 0.1, 0.0, None, log=nul_log), "a log with a NUL character"),
        )
        for result, label in cases:
            is_stored, why = result_store.record("0" * 64, result, [str(dependency)], [], [str(base)], settled_ns,
                                                 roots)
            if is_stored or "NUL" not in why:
                failures.append(f"the store refuses {label}: {is_stored} {why}")
        # A different user of the store, such as the oracle, keeps a result with no log.  The directory of the
        # dependency holds no part of the store, because each record changes the tree of the store.
        search = base / "search"
        search.mkdir()
        searched_dependency = search / "dependency.h"
        searched_dependency.write_text("int value;\n")
        is_stored, why = result_store.record("1" * 64, store.CompileResult(1, "a\n", 0.1, 0.0, None),
                                             [str(searched_dependency)], [], [str(search)], settled_ns, roots)
        found, reason = result_store.lookup("1" * 64, store.DigestMemo(None, roots), roots)
        if not is_stored or found is None or found.log is not None or "no SARIF log" not in found.log_problem:
            failures.append(f"the store keeps a result with no log, and gives it back with no log: {is_stored} {why} "
                            f"{reason}")


def planted_result(digest: str, output: str = "planted output\n") -> dict[str, object]:
    """Return a result whose first dependency has the hash `digest`."""
    return {"dependencies": [["/w/a.h", digest], ["/w/b.h", "b" * 32]], "roots": [["/w", ["dir", "/w"]]],
            "probes": [], "listings": [["/w", "c" * 32]], "output": output,
            "log": sarif.to_json(sarif.Log("cc1plus", ())), "returncode": 1, "user_s": 0.5, "system_s": 0.1,
            "instructions": None}


def check_entry_format(failures: list[str]) -> None:
    """Check the packed entry, its decode and the merge of a new result on planted results."""
    count = store._RESULTS_PER_ENTRY
    results = [planted_result(f"{index:032x}") for index in range(count)]
    entry = store.pack_entry(results)
    if entry["paths"] != ["/w/a.h", "/w/b.h"] or store.unpack_results(entry) != results:
        failures.append(f"an entry keeps each path one time and gives its results back: {entry['paths']}")
    if store.decode_entry(store.encode_entry(entry)) != entry:
        failures.append("a packed entry decodes")
    too_many = store.pack_entry([*results, planted_result("f" * 32)])
    if store.decode_entry(store.encode_entry(too_many)) is not None:
        failures.append(f"an entry with more than {count} results is refused")
    outside = store.pack_entry(results[:1])
    outside["results"][0]["dependencies"][0][0] = 2
    if store.decode_entry(store.encode_entry(outside)) is not None:
        failures.append("a dependency index outside the path list is refused")
    for log, label in ((["cc1plus", [[None]]], "a log with a malformed record"), ("a text", "a log that is a text")):
        malformed = store.pack_entry([{**planted_result("a" * 32), "log": log}])
        if store.decode_entry(store.encode_entry(malformed)) is not None:
            failures.append(f"a result with {label} is refused")
    without_log = store.pack_entry([{**planted_result("a" * 32), "log": None}])
    if store.decode_entry(store.encode_entry(without_log)) is None:
        failures.append("a result with no log, as a different user of the store keeps it, decodes")
    with_peak = store.pack_entry([{**planted_result("a" * 32), "peak_rss_kb": 1_696_000}])
    if store.decode_entry(store.encode_entry(with_peak)) != with_peak:
        failures.append("a result with the peak memory of its compile decodes")
    for peak in (-1, 1.5, True, "1"):
        wrong_peak = store.pack_entry([{**planted_result("a" * 32), "peak_rss_kb": peak}])
        if store.decode_entry(store.encode_entry(wrong_peak)) is not None:
            failures.append(f"a result with the peak memory {peak!r} is refused")
    newest = planted_result("e" * 32, "newest output\n")
    if store.merge_results(newest, results) != [newest, *results[: count - 1]]:
        failures.append("a new result goes first, and the oldest result goes from a full entry")
    same = planted_result(f"{1:032x}", "the same inputs\n")
    if store.merge_results(same, results[:3]) != [same, results[0], results[2]]:
        failures.append("a new result replaces the earlier result with the same inputs")


def main(argv: list[str]) -> int:
    """Run the checks of one part, and return 0 when each check passes.

    Args:
        argv: --cxx COMPILER --build-dir DIR [--part K/N]

    Returns:
        0 when each check passes, 1 on a failed check, 2 on a usage error, 3 when the part cannot run
    """
    usage = "usage: guard selftest tests.loop.test_fixture --cxx COMPILER --build-dir DIR [--part K/N]"
    words = argv
    if len(words) not in (4, 6) or words[0] != "--cxx" or words[2] != "--build-dir" or (
            len(words) == 6 and words[4] != "--part"):
        print(usage, file=sys.stderr)
        return 2
    cxx, tree_build = words[1], Path(words[3]).resolve()
    index, count = 0, 1
    if len(words) == 6:
        text_index, slash, text_count = words[5].partition("/")
        if not (slash and text_index.isdigit() and text_count.isdigit() and int(text_index) < int(text_count)):
            print(f"tests.loop.test_fixture: --part {words[5]} is not K/N with 0 <= K < N", file=sys.stderr)
            return 2
        index, count = int(text_index), int(text_count)
        if count < len(CHECKS):
            print(f"tests.loop.test_fixture: the test has {len(CHECKS)} checks, and --part gives {count} parts.  "
                  f"Set FIXTURE_STORE_SELF_TEST_PARTS in test/CMakeLists.txt to {len(CHECKS)}, so that each part "
                  f"runs one check.", file=sys.stderr)
            return 2
    if not compdb.database_file(tree_build).is_file() or not cmake.is_configured(tree_build):
        print(f"tests.loop.test_fixture --build-dir {tree_build}: the directory is not a configured build of the "
              f"tree with a compile database", file=sys.stderr)
        return 2
    if shutil.which(cxx) is None:
        print("tests.loop.test_fixture --cxx COMPILER: the compiler cannot run", file=sys.stderr)
        return 3
    # GITHUB_ACTIONS=true turns off the CPU limit of a step and adds annotations to the output (assay.core.meter, a CI
    # runner).  The checks in this process expect the build host.  Remove the variable, as run() does for each run.
    os.environ.pop("GITHUB_ACTIONS", None)
    failures: list[str] = []
    skips: list[str] = []
    if index == 0:
        check_parsers(failures)
    checks = CHECKS[index::count]
    for check in checks:
        with tempfile.TemporaryDirectory(prefix="neg-store-") as directory:
            test = StoreTest(Path(directory) / "tree", cxx, tree_build)
            test.settle()
            check(test)
            failures.extend(f"{check.__name__}: {failure}" for failure in test.failures)
            if test.skipped:
                skips.append(f"{check.__name__}: {test.skipped}")
    for failure in failures:
        print(f"FAIL: {failure}", file=sys.stderr)
    for skip in skips:
        print(f"SKIP: {skip}", file=sys.stderr)
    print(f"tests.loop.test_fixture part {index}/{count}: {len(failures)} failures, {len(skips)} skips",
          file=sys.stderr)
    if failures:
        return 1
    return 3 if checks and len(skips) == len(checks) and index != 0 else 0
