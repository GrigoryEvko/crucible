"""The test of the gate of a landing (assay.loop.gate).

`guard selftest tests.loop.test_gate` runs the test.  Each case writes one
line.  Exit 0 when each case holds, else 1.

The cases hold the selection of the configurations of a change.  They hold
the table of the configurations against the presets of this tree, and the
warm tree on a planted repository.  The plan of a change that Gate.plan_of()
gives a different caller must be the plan that the check runs.  The planted repository
holds a registry with a rule that reads the build, the ledger of a counted
rule, and two planted masters.  The planted master loop writes a JUnit
report that a mode file of the build directory selects.  A planted ctest
lists the test of the rule that reads the build.  It also runs a red test
again alone.  The run of the gate then gives its verdict with no compiler
and no CMake.  A change of a C++ file must run the tests of the changed
inputs in each other configuration of objects.  A red test there must
reject the commit.  A round of default must run each test when a full round
is due, and else only the changed tests, and a hole must never look like a
usual red test.  A change of the module of the rule that reads the build
must run that test in each other configuration of objects.  A landing that
builds each configuration must reduce each counted ledger over the builds,
and a landing that builds only some configurations must write no ledger.
The first run of each configuration of objects must end with the rule
reconfigure-noop, and a failure of that rule must reject the commit.  A
registry that the code of the gate cannot read must give the widest
selection and no reduce.  A candidate that names a built file must get the
write of that file from the build of default before the suite, and the fold
of the write into its commit.  A change that adds a fixture must get that
write too, while the other configurations build, and each configuration
must run its suite after the fold.  A focus with no run of default must get
the write before each configuration, and the run of the base must get no
write.  A red test of the plugin rules must give the rows that the build
gives for each counted plugin rule, with no row of a refused kind, and the
ledgers of the warm tree must keep the bytes of the commit.  A change of a
header that renames a function
that the planted vessel calls must fail the build of the vessel, and the gate
must reject it.  The planted cmake compiles that vessel.
"""

import fcntl
import functools
import json
import os
import shutil
import signal
import sys
import tempfile
import threading
import time
from collections.abc import Callable, Iterator, Mapping, Sequence
from dataclasses import replace
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from assay.core import cells as cell_record
from assay.core import configuration as build_config
from assay.core import git, paths, proc, testing
from assay.core import ledger as rule_ledger
from assay.core import record as cost_record
from assay.core import registry as rule_registry
from assay.guard import counts_file, write
from assay.guard.engines.buildsys.parse_builds import RULE as PARSE_RULE
from assay.loop import affected, database, farm_near, gate, heavy, memory_use, suite, syntax
from assay.loop import cells as cell_command
from assay.loop import history as loop_history
from assay.loop import inputs as guard_inputs
from assay.readers import cmake as cmake_reader
from assay.readers import ninja as ninja_reader
from assay.setup import pins as cmake_pin

# The registry of the planted repository: one measured rule, one counted rule that a parse configuration checks, and a
# rule that reads the build.  It also holds the other rules that a parse configuration checks.  The counted rule home
# is there too, with its kind open-read, and no parse configuration checks it.
REGISTRY = (
    "format 1\n"
    "rule slow-row engine=build scope=builddir ledger=max limit=20 unit=s held-by=loop-gauge doc=XV | a time | "
    "lower the value\n"
    "rule door-unit engine=plugin scope=tracked ledger=count kinds=header-door doc=XXII.R4 | a door | move the door\n"
    "rule plan-check engine=meta scope=builddir ledger=none doc=XIII | a planted rule of the build | change nothing\n"
    "rule quarantine engine=plugin scope=tracked ledger=count kinds=std-object doc=XXII | a finding | remove it\n"
    "rule heavy-include engine=plugin scope=include/ ledger=count kinds=heavy-include doc=XV | a header | remove it\n"
    "rule narrowing-cast engine=plugin scope=tracked ledger=count kinds=width-cut doc=VI | a cast | use a door\n"
    "rule owners engine=plugin scope=tracked ledger=count kinds=door-use,lifetime-start doc=L0 | a use | use a door\n"
    "rule syscalls engine=plugin scope=tracked ledger=count kinds=claim doc=XXII | a call | remove it\n"
    "rule home engine=plugin scope=tracked ledger=count kinds=open-read doc=XVI | a read | close the gate\n"
)
# The planted registry with the scope quarantined for the rule quarantine.  The inputs of the rule then read the rule
# table for each C++ file of the tree.  The registry and the rule table of a commit that adds a row of a kind that the
# code of the gate does not know (the careful selection).
QUARANTINED_REGISTRY = REGISTRY.replace(
    "rule quarantine engine=plugin scope=tracked", "rule quarantine engine=plugin scope=quarantined"
)
UNREADABLE_REGISTRY = QUARANTINED_REGISTRY + "budget a-row-of-a-new-kind\n"
RULE_TABLE = "utils/rule-table.txt"
UNREADABLE_TABLE = "planted-kind a::end_each | a row of a new kind\n"
# The module of the rule that reads the build, its test, and the module of the test launcher of the planted repository.
BUILD_RULE_MODULE = "utils/assay/guard/engines/meta/plan_check.py"
BUILD_RULE_TEST = "guard_plan_check"
LAUNCHER_MODULE = "utils/assay/loop/teststep.py"
# The build directory of each configuration of objects of the gate other than default, with the mode clean.
OTHER_BUILDS = {
    "build-release": "clean",
    "build-release-v3": "clean",
    "build-tsan": "clean",
    "build-ubsan-strict": "clean",
    "build-bench-fuzz": "clean",
}
# The other builds that a change of a test runs with no --all-configurations.  The build of release, for the level of
# the host, runs only on request.
SELECTED_BUILDS = {name: mode for name, mode in OTHER_BUILDS.items() if name != "build-release"}
# The labels of the tests that only the build of bench-fuzz holds, which the gate gives to each of its runs.
BENCH_LABELS = gate.OWN_TEST_LABELS["bench-fuzz"]
# The ledger of the rule door-unit with no row, and with a row of the count 2.
DOOR_LEDGER = "format 1\nrule door-unit\n"
DOOR_PATH = "utils/ledgers/door-unit.txt"
COUNTED_DOORS = f"{DOOR_LEDGER}src/door.cpp | header-door | 2 | door.h | -\n"
# The ledger of the rule home.
HOME_LEDGER = "utils/ledgers/home.txt"
# The mint inventory of the cases of the built files: the copy that a composition keeps, and the copy that the planted
# build gives.
INVENTORY = "misc/mint-inventory.md"
STALE_INVENTORY = "| `mint_a` | HS14: 1 |\n"
BUILT_INVENTORY = "| `mint_a` | HS14: 2 |\n"
# The registry of the counted rules.  It holds two count ledgers with a row, an admit ledger, a count rule with no
# ledger file and a count rule of a different engine.
COUNTED_REGISTRY = (
    "format 1\n"
    "rule door-unit engine=plugin scope=tracked ledger=count kinds=header-door doc=XXII.R4 | a door | move the door\n"
    "rule erased-brand engine=tsast scope=tracked ledger=count doc=XXII | a brand | name the brand\n"
    "rule home engine=plugin scope=tracked ledger=count kinds=open-read doc=XVI | a read | close the gate\n"
    "rule mint engine=plugin scope=include/ ledger=admit kinds=mint doc=XXI | a mint | shape the mint\n"
    "rule padded-list engine=plugin scope=include/ ledger=count kinds=padded-member doc=XV.7 | a list | add a member\n"
)
# The start of each planted program: the operations of pathlib.Path that the programs use, and holders(), which gives the
# file of a name in each directory of a directory.  A group of cases starts some hundred of these programs, and the
# import of pathlib takes as long as the rest of such a start.
PLANTED_START = """import os
import sys


class Path(str):
    def __new__(cls, *parts):
        return super().__new__(cls, os.path.join(*parts))

    def __truediv__(self, name):
        return Path(self, name)

    @property
    def name(self):
        return os.path.basename(self)

    @property
    def parent(self):
        return Path(os.path.dirname(self) or ".")

    def is_file(self):
        return os.path.isfile(self)

    def exists(self):
        return os.path.exists(self)

    def read_text(self):
        with open(self, encoding="utf-8") as handle:
            return handle.read()

    def write_text(self, text):
        with open(self, "w", encoding="utf-8") as handle:
            handle.write(text)

    def mkdir(self, parents=False, exist_ok=False):
        if parents:
            os.makedirs(self, exist_ok=exist_ok)
        elif not exist_ok or not os.path.isdir(self):
            os.mkdir(self)

    def unlink(self, missing_ok=False):
        if not missing_ok or self.exists():
            os.unlink(self)

    def holders(self, name):
        return [Path(entry, name) for entry in os.scandir(self) if os.path.exists(os.path.join(entry, name))]


"""
# The planted cmake on PATH for a configure: `cmake --preset NAME -B BUILD [--fresh]` writes its words to
# configures.txt of the build, and removes stale.txt of the build, as a configure that heals the cache.
CONFIGURE_CMAKE = """words = sys.argv[1:]
build = Path(words[words.index("-B") + 1])
with open(build / "configures.txt", "a", encoding="utf-8") as handle:
    handle.write(" ".join(words) + "\\n")
(build / "stale.txt").unlink(missing_ok=True)
"""
# The planted master loop: `syntax --changed` names no preset, `heal BUILD NAME` finds a stale compiler only in a build
# with stale.txt, and `test
# BUILD` writes the report of the mode of the build directory.  The mode build gives a build that fails, and the mode late gives an error after a green run.  The
# mode compile gives a build that fails with a diagnostic of a compiler in notes.txt, a tracked file, and the mode
# compile-killed also gives the line of a compiler that a kill ended.  The mode compile-generated writes gen/config.h in
# the build directory and gives a diagnostic in it, as a missing dependency of a build can.  The
# master writes MAKEFLAGS to makeflags.txt, the words of the mode to words.txt, the words for ctest after -- to
# ctest-words.txt, and the times of its start and its end to times.txt.  The mode hang runs
# until a stop ends it.  The mode plugin makes the test guard_plugin red.
# `derive TARGET --write --build-dir BUILD` writes inventory.txt of the build into the tree as the
# mint inventory, or writes nothing for a build with no inventory.txt.  In the mode overlap, it first waits for
# cmake.txt of each other planted build of the tree, so each other configuration builds before the write ends.  In the
# mode after-vessel, it first waits for ran.txt of the planted ctest in the build of the vessel.  It exits 3 in the mode
# unwritten, and in the modes overlap and after-vessel when a wait stops.  With inventory.txt in the build, the test
# test_built, the planted test of the rule derived-files, is red when the tree holds a different inventory.  Each call
# writes its first words to calls.txt of its build.
#
# The modes that follow wait for a file of a different run, and not for a time.  Each wait stops after BOUND_S, only as
# a bound for a hang.  The bound is far above the time that a run of the gate on a busy host takes to start a different
# configuration.  A wait that stops makes its case fail: seen.txt then gives fewer runs, tokens.txt gives the word late,
# and deep.pid gives no pid.
#   * meet: write met.txt, and wait until each build of the mode meet holds met.txt.  Then write the count of these
#     builds that hold met.txt to seen.txt.  So each run of the mode meet sees the start of each other one before it
#     ends.
#   * deep: start a child in a process group of its own with assay.core.proc of this tree (UTILS_MARK), and wait for
#     it.  The child writes more bytes to its output than a pipe holds, then its pid to deep.pid.  That write of the
#     output ends only when the master reads it in its wait.  So the stop that deep.pid causes comes in the wait of the
#     master (an interrupt of assay.core.proc).
#   * broken-after-deep: wait for deep.pid of the build of default, and then be the mode broken.
#   * count: write ready.txt, and wait for greedy.held of the build of default.  Then read each idle token of the
#     jobserver of the lease, and write their count to tokens.txt.
#   * greedy: wait for ready.txt of the release build.  Then read each token that the jobserver gives for 1.5 s, and
#     write their count to tokens.txt.  Then write greedy.held, and hold the tokens until the release build writes
#     tokens.txt.
# The mode killed-once ends the first run of `test BUILD` with the exit 137 of a kill for lack of memory, and writes
# killed.txt.  Each later run is clean.  With SUITE-cells.txt in the build, `test BUILD` writes its text as the record of
# the suite, as the test alloc_cells_record does.
LOOP_MASTER = """import time

BOUND_S = 600.0


def is_written(path):
    deadline = time.monotonic() + BOUND_S
    while not path.is_file() and time.monotonic() < deadline:
        time.sleep(0.02)
    return path.is_file()


words = sys.argv[1:]
if words[:2] == ["syntax", "--changed"]:
    sys.exit(0)
if words[0] == "heal":
    if (Path(words[1]) / "stale.txt").is_file():
        print(f"the cache of {words[1]} names a stale compiler")
    sys.exit(0)
if words[0] == "derive":
    build = Path(words[words.index("--build-dir") + 1])
    with open(build / "calls.txt", "a") as handle:
        handle.write(" ".join(words[:3]) + "\\n")
    mode = (build / "mode.txt").read_text().strip()
    if mode == "unwritten":
        sys.exit(3)
    if mode == "overlap":
        peers = [path.parent for path in build.parent.holders("mode.txt") if path.parent != build]
        began = time.monotonic()
        is_seen = all(is_written(peer / "cmake.txt") for peer in peers)
        (build / "waited.txt").write_text(f"{time.monotonic() - began:.1f}")
        if not is_seen:
            sys.exit(3)
    if mode == "after-vessel" and not is_written(build.parent / "build-vessel" / "ran.txt"):
        sys.exit(3)
    inventory = build / "inventory.txt"
    if inventory.is_file():
        Path("misc").mkdir(exist_ok=True)
        Path("misc/mint-inventory.md").write_text(inventory.read_text())
    sys.exit(0)
build = Path(words[1])
with open(build / "calls.txt", "a") as handle:
    handle.write(words[0] + "\\n")
began = time.monotonic()
(build / "base.txt").write_text(os.environ.get("CRUCIBLE_CHANGE_BASE", "-"))
(build / "makeflags.txt").write_text(os.environ.get("MAKEFLAGS", "-"))
split = words.index("--") if "--" in words else len(words)
with open(build / "words.txt", "a") as handle:
    handle.write(" ".join(words[2:split]) + "\\n")
with open(build / "ctest-words.txt", "a") as handle:
    handle.write(" ".join(words[split + 1:]) + "\\n")
mode = (build / "mode.txt").read_text().strip()
if mode == "killed-once" and not (build / "killed.txt").is_file():
    (build / "killed.txt").write_text("1")
    print("Killed")
    sys.exit(137)
if mode == "meet":
    (build / "met.txt").write_text("1")
    peers = [path.parent for path in build.parent.holders("mode.txt") if path.read_text().strip() == "meet"]
    deadline = time.monotonic() + BOUND_S
    while not all((peer / "met.txt").is_file() for peer in peers) and time.monotonic() < deadline:
        time.sleep(0.02)
    (build / "seen.txt").write_text(str(sum((peer / "met.txt").is_file() for peer in peers)))
if mode == "hang":
    time.sleep(600)
if mode == "deep":
    sys.path.insert(0, "@UTILS@")
    from assay.core import proc

    filled = 'head -c 2097152 /dev/zero && echo $$ > "$1" && exec sleep 600'
    running = proc.start(proc.Command(["sh", "-c", filled, "sh", str(build / "deep.pid")], timeout_s=900.0))
    running.wait()
if mode == "broken-after-deep":
    is_written(build.parent / "build" / "deep.pid")
    mode = "broken"
if mode in ("greedy", "count"):
    descriptor = os.open(os.environ["MAKEFLAGS"].split("fifo:", 1)[1], os.O_RDWR | os.O_NONBLOCK)
    held = b""
if mode == "count":
    (build / "ready.txt").write_text("1")
    is_after = is_written(build.parent / "build" / "greedy.held")
    while True:
        try:
            held += os.read(descriptor, 64)
        except BlockingIOError:
            break
    (build / "tokens.txt").write_text(str(len(held)) if is_after else "late")
if mode == "greedy":
    is_after = is_written(build.parent / "build-release-v3" / "ready.txt")
    end = time.monotonic() + 1.5
    while time.monotonic() < end:
        try:
            held += os.read(descriptor, 64)
        except BlockingIOError:
            time.sleep(0.01)
    (build / "tokens.txt").write_text(str(len(held)) if is_after else "late")
    (build / "greedy.held").write_text("1")
    is_written(build.parent / "build-release-v3" / "tokens.txt")
if mode in ("greedy", "count"):
    os.write(descriptor, held)
    os.close(descriptor)
with open(build / "times.txt", "a") as handle:
    handle.write(f"{began} {time.monotonic()}\\n")
if mode == "build":
    print("the build gives an error")
    sys.exit(1)
if mode in ("compile", "compile-killed"):
    print("notes.txt:3:5: error: expected ';' before '}' token")
    if mode == "compile-killed":
        print("c++: fatal error: Killed signal terminated program cc1plus")
    sys.exit(1)
if mode == "compile-generated":
    generated = build / "gen" / "config.h"
    generated.parent.mkdir(exist_ok=True)
    generated.write_text("#define GENERATED 1\\n")
    print(f"{generated}:3:5: error: expected ';' before '}}' token")
    sys.exit(1)
statuses = {"test_passes": "run"}
if mode in ("flaky", "broken"):
    statuses["test_" + mode] = "fail"
if mode == "plugin":
    statuses["guard_plugin"] = "fail"
if mode == "both":
    statuses["test_flaky"] = statuses["test_broken"] = "fail"
if mode == "moves":
    ledger = Path("utils/ledgers/home.txt").read_text()
    statuses["test_ledger"] = "fail" if "include/old.h" in ledger else "run"
if mode in ("budget", "budget-plugin"):
    ledger = Path("utils/ledgers/object-size.txt").read_text()
    statuses["guard_object_size"] = "fail" if "| 3.1 |" in ledger else "run"
if mode == "budget-plugin":
    statuses["guard_plugin"] = "fail"
for suite in ("alloc", "door"):
    if (build / f"{suite}-cells.txt").is_file():
        (build / f"{suite}-cells.json").write_text((build / f"{suite}-cells.txt").read_text())
inventory = build / "inventory.txt"
if inventory.is_file():
    held = Path("misc/mint-inventory.md").read_text()
    statuses["test_built"] = "run" if held == inventory.read_text() else "fail"
with open(build / "checked.txt", "a") as handle:
    handle.write(f"test {(build / 'guard-counts').exists()}\\n")
(build / "guard-counts").mkdir(exist_ok=True)
(build / "guard-counts" / "door-unit.json").write_text("{}")
cases = "".join(f'<testcase name="{name}" time="1.5" status="{status}"/>' for name, status in statuses.items())
cases += '<testcase name="test_skips" status="notrun"><skipped message="SKIP_RETURN_CODE=77"/></testcase>'
report = build / "affected-tests" / "junit.xml"
report.parent.mkdir(parents=True, exist_ok=True)
report.write_text(f'<?xml version="1.0"?><testsuite name="planted">{cases}</testsuite>')
sys.exit(1 if "fail" in statuses.values() or mode == "late" else 0)
"""
# The planted master guard: `warnings` gives 0, and `check` writes its rule and the base of the change, and does not
# apply.  In a build with the mode parse-falls, `check` gives findings when the commit of the warm tree holds the fall
# of the planted ledger, as after the fold of the gate.  In a build with the mode reconfigure, `check` of the rule
# reconfigure-noop gives findings.  In a build with the mode finding, that check also prints a line of a diagnostic of
# the rule, and in the mode finding-crash it then prints the first line of a traceback.  `write` of door-unit lowers
# the count 2 of its ledger to 1, as the reduce of the gate does.  `write --rule object-size --reason TEXT` raises the
# row of include/a.h from 3.1 to 3.3 with that reason, as a raise of a budget does, also in each other row with that
# value.  In a build whose raise.txt holds fails, that write exits 1, and with nothing it changes no row.  `write --row ITEM... --reason TEXT` writes
# that reason into each row of the path ITEM.  `write --lower --row ITEM --reason TEXT` lowers the row of step-cost
# from 123.912 to
# 111.001 with that reason, as a lower of a budget does, and exits 1 for the item of a row that is not there.  `write --admit --reason TEXT` adds a row of door-unit, or two rows of owners, with that
# reason.  Each write writes its rule, the count of its build directories, the count of its --counts files, and the
# word admit and the reason of the mode admit to writes.txt of each of them.  A write with --counts-out DIR writes
# DIR/CONFIGURATION/RULE.json for each of its build directories.  A write with --written-since FILE writes its rule
# and whether FILE is there to written.txt of each build, and with a build of the mode ghost it exits 1, as a refusal
# of a row that the change writes and no build gives.  Each write with a build of the mode dead-name exits 1, as a
# reduce that finds a name of a region with no finding.  Each write with a build of the mode kept-name prints one line
# that starts with NOTE of assay.guard.engines.plugin.runner.  `write` of a rule of the cells, such as alloc-memory, copies the
# file alloc-memory.txt of its build to the ledger, and exits 1 for a file with the word fails.
# A check with --counts-out DIR writes DIR/RULE.json.
# The planted `loop test` writes the checked counts of its build, as guard_plugin does.  It and each `write` of door-unit
# write into checked.txt of the build if the folder of these counts is there, and `write` also if its words name them.
UTILS_MARK = "@UTILS@"
# The mark of the planted guard that planted_repository() replaces with BUILD_NAMES, the name of the configuration of
# each build directory, which names the folder of a counts file of `write --counts-out` (the kept counts).
NAMES_MARK = "@NAMES@"
BUILD_NAMES = {item.build: item.configuration_name for item in gate.CONFIGURATIONS}
GUARD_MASTER = """words = sys.argv[1:]
if words[0] == "check":
    build = Path(words[4])
    with open(build / "checks.txt", "a", encoding="utf-8") as handle:
        handle.write(f"{words[2]} {os.environ.get('CRUCIBLE_CHANGE_BASE', '-')}\\n")
    mode = (build / "mode.txt").read_text().strip() if (build / "mode.txt").is_file() else ""
    if "--counts-out" in words:
        folder = Path(words[words.index("--counts-out") + 1])
        folder.mkdir(parents=True, exist_ok=True)
        (folder / f"{words[2]}.json").write_text("{}")
    if "--target" in words:
        targets = [words[index + 1] for index, word in enumerate(words) if word == "--target"]
        with open(build / "targets.txt", "a", encoding="utf-8") as handle:
            handle.write(f"{words[2]} {' '.join(targets)}\\n")
    if mode == "reconfigure" and words[2] == "reconfigure-noop":
        sys.exit(1)
    if mode in ("finding", "finding-crash") and words[2] == "reconfigure-noop":
        print("notes.txt:12: error: [reconfigure-noop] the second configure compiles again")
        if mode == "finding-crash":
            print("Traceback (most recent call last):")
        sys.exit(1)
    if mode == "vessel-finding" and words[2] == "lifetime-twin":
        sys.exit(1)
    if mode == "vessel-row" and words[2] == "quarantine":
        sys.exit(1)
    if mode == "vessel-skip" and words[2] == "lifetime-twin":
        sys.exit(77)
    if mode == "vessel-import" and words[2] == "artifact-symbols":
        sys.exit(1)
    if mode == "vessel-unread" and words[2] == "static-tls":
        sys.exit(77)
    if mode == "vessel-cost" and words[2] == "step-cost":
        sys.exit(1)
    if "--target" in words:
        sys.exit(0)
    if words[2] == "static-tls":
        print("static-tls: the build has not made each library of all.  The rule does not apply")
        sys.exit(77)
    if mode == "parse-falls":
        import subprocess

        shown = ["git", "show", "HEAD:utils/ledgers/door-unit.txt"]
        if "| 1 |" in subprocess.run(shown, capture_output=True, text=True, check=False).stdout:
            sys.exit(1)
if words[0] == "write" and words[2] in ("alloc-memory", "alloc-work", "door-work"):
    planted = Path(words[words.index("--build-dir") + 1]) / f"{words[2]}.txt"
    text = planted.read_text() if planted.is_file() else ""
    if text == "fails":
        sys.exit(1)
    if text:
        Path("utils/ledgers", planted.name).write_text(text)
    sys.exit(0)
if words[0] == "write":
    builds = [Path(words[index + 1]) for index, word in enumerate(words) if word == "--build-dir"]
    stored = [words[index + 1] for index, word in enumerate(words) if word == "--counts"]
    for build in builds if words[2] == "door-unit" else []:
        with open(build / "checked.txt", "a", encoding="utf-8") as handle:
            handle.write(f"write {'--checked-counts' in words} {(build / 'guard-counts').exists()}\\n")
    if "--written-since" in words:
        base_ledger = Path(words[words.index("--written-since") + 1])
        for build in builds:
            with open(build / "written.txt", "a", encoding="utf-8") as handle:
                handle.write(f"{words[2]} {base_ledger.is_file()}\\n")
        if any((build / "mode.txt").read_text().strip() == "ghost" for build in builds):
            print("guard write: the change writes 1 rows that no build gives", file=sys.stderr)
            sys.exit(1)
    modes = [(build / "mode.txt").read_text().strip() for build in builds if (build / "mode.txt").is_file()]
    if "dead-name" in modes:
        print("the ledger is written, and it has an error: a region names a kind", file=sys.stderr)
        sys.exit(1)
    if "kept-name" in modes:
        print("guard write: note: a planted name stays")
    if "--counts-out" in words:
        out = Path(words[words.index("--counts-out") + 1])
        for build in builds:
            folder = out / @NAMES@[build.name]
            folder.mkdir(parents=True, exist_ok=True)
            (folder / f"{words[2]}.json").write_text(f"{words[2]} {build.name}\\n")
    if "--admit" in words:
        reason = words[words.index("--reason") + 1]
        ledger = Path("utils/ledgers") / f"{words[2]}.txt"
        rows = {
            "door-unit": [f"src/new.cpp | header-door | 1 | new.h | {reason}"],
            "owners": [
                f"src/a.cpp | door-use | 1 | a: b | {reason}",
                f"src/a.cpp | lifetime-start | 1 | a: c | {reason}",
            ],
        }
        ledger.write_text(ledger.read_text() + "".join(f"{row}\\n" for row in rows.get(words[2], [])))
    elif "--lower" in words:
        if words[words.index("--row") + 1] == "CMakeFiles/a.dir/missing.cpp.o":
            print("guard write: --row CMakeFiles/a.dir/missing.cpp.o names no row", file=sys.stderr)
            sys.exit(1)
        ledger = Path("utils/ledgers/step-cost.txt")
        lowered = f"| 111.001 | - | {words[words.index('--reason') + 1]}"
        ledger.write_text(ledger.read_text().replace("| 123.912 | - | a kept cost", lowered))
    elif "--row" in words:
        named = [words[index + 1] for index, word in enumerate(words) if word == "--row"]
        ledger = Path("utils/ledgers") / f"{words[2]}.txt"
        lines = []
        for line in ledger.read_text().splitlines():
            cells = line.split(" | ")
            if len(cells) == 5 and cells[0] in named:
                cells[4] = words[words.index("--reason") + 1]
            lines.append(" | ".join(cells))
        ledger.write_text("".join(f"{line}\\n" for line in lines))
    elif words[2] == "object-size":
        raised = (builds[0] / "raise.txt").read_text().strip() if (builds[0] / "raise.txt").is_file() else ""
        if raised == "fails":
            print("guard write: a record cannot be read", file=sys.stderr)
            sys.exit(1)
        if raised == "nothing":
            sys.exit(0)
        ledger = Path("utils/ledgers/object-size.txt")
        raised = f"| 3.3 | - | {words[words.index('--reason') + 1]}"
        ledger.write_text(ledger.read_text().replace("| 3.1 | - | a kept header", raised))
    elif words[2] == "door-unit":
        ledger = Path("utils/ledgers/door-unit.txt")
        ledger.write_text(ledger.read_text().replace("| 2 |", "| 1 |"))
    for build in builds:
        with open(build / "writes.txt", "a", encoding="utf-8") as handle:
            lower = " lower" if "--lower" in words else ""
            kept = f" counts {len(stored)}" if stored else ""
            admitted = f" admit {reason}" if "--admit" in words else ""
            handle.write(f"{words[2]} {len(builds)}{kept}{admitted}{lower}\\n")
    sys.exit(0)
sys.exit(0 if words[0] == "warnings" else 77)
"""
# The calls of the planted vessel, and the header that declares the functions of the calls.
VESSEL_CALLS = "vessel/torch/calls.txt"
VESSEL_HEADER = "include/record.h"
# The planted cmake: `cmake --build BUILD --target TARGET` writes its target to cmake.txt of the build, and exits 0.
# `cmake --build BUILD` of a build with the mode build gives an error and exits 1.
# A build of the target layer_alone of a build with the mode headers gives an error and exits 1.
# A build of the target crucible_dispatch compiles the planted vessel: each name of VESSEL_CALLS of the tree must be a
# function of VESSEL_HEADER, else the build gives an error and exits 1.
CMAKE = """words = sys.argv[1:]
build = Path(words[words.index("--build") + 1])
with open(build / "cmake.txt", "a", encoding="utf-8") as handle:
    handle.write(" ".join(words[words.index("--build") + 2 :]) + "\\n")
mode = build / "mode.txt"
if words[-1] == str(build) and mode.is_file() and mode.read_text().strip() == "build":
    print("the build gives an error")
    sys.exit(1)
if "layer_alone" in words and mode.is_file() and mode.read_text().strip() == "headers":
    print("include/crucible/Vigil.h: error: the constexpr evaluation operation count exceeds the limit")
    sys.exit(1)
calls, header = Path("@CALLS@"), Path("@HEADER@")
if "crucible_dispatch" in words and calls.is_file():
    declared = header.read_text() if header.is_file() else ""
    for name in calls.read_text().split():
        if f"{name}(" not in declared:
            print(f"{calls}: error: '{name}' was not declared in this scope")
            sys.exit(1)
""".replace("@CALLS@", VESSEL_CALLS).replace("@HEADER@", VESSEL_HEADER)
# The planted ctest: the listing of a build is the file tests.json of the build.  A test that runs alone is green,
# unless it is test_broken, test_ledger before the write of its ledger, or test_built before the write of the inventory.  A fall of door-unit makes no test red,
# because a ledger fails only on a growth (the policies of assay.core.ledger).  Each run of red tests adds one line to
# alone-runs.txt of the build: the value of -j and the names of the tests.  A run of --label-regex runs each test of
# the listing with that label, and writes the label to ran.txt of the build.  Each name in red.txt of the build is red
# too.  The report gives the text of NAME.out of the build as the output of the test NAME.  The value of
# --test-output-size-failed goes to output-size.txt of the build.
CTEST = """words = sys.argv[1:]
tests = Path(words[words.index("--test-dir") + 1])
if "--show-only=json-v1" in words:
    print((tests / "tests.json").read_text())
    sys.exit(0)
if "--label-regex" in words:
    import json

    label = words[words.index("--label-regex") + 1].strip("^$")
    listed = json.loads((tests / "tests.json").read_text())["tests"]
    labelled = [test for test in listed if {"name": "LABELS", "value": [label]} in test["properties"]]
    names = [test["name"] for test in labelled]
    (tests / "ran.txt").write_text(label)
else:
    names = Path(words[words.index("--tests-from-file") + 1]).read_text().split()
    jobs = words[words.index("-j") + 1] if "-j" in words else "-"
    with open(tests / "alone-runs.txt", "a") as handle:
        handle.write(" ".join([jobs, *names]) + "\\n")
report = Path(words[words.index("--output-junit") + 1])
red = {"test_broken"}
red |= set((tests / "red.txt").read_text().split()) if (tests / "red.txt").is_file() else set()
reads = Path("utils/ledgers/home.txt")
red |= {"test_ledger"} if reads.is_file() and "include/old.h" in reads.read_text() else set()
inventory = Path(words[words.index("--test-dir") + 1], "inventory.txt")
held = Path("misc/mint-inventory.md")
red |= {"test_built"} if inventory.is_file() and held.read_text() != inventory.read_text() else set()
if "--test-output-size-failed" in words:
    (tests / "output-size.txt").write_text(words[words.index("--test-output-size-failed") + 1])


def case(name):
    output = tests / f"{name}.out"
    shown = output.read_text() if output.is_file() else ""
    escaped = shown.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
    text = f"<system-out>{escaped}</system-out>" if output.is_file() else ""
    return f'<testcase name="{name}" status="{"fail" if name in red else "run"}">{text}</testcase>'


report.write_text(f'<?xml version="1.0"?><testsuite name="planted">{"".join(case(name) for name in names)}</testsuite>')
"""
PLANTED = {
    ".gitignore": "build/\nbuild-*/\n" + "".join(f"{name}\n" for name in gate.TORCH_VENVS),
    "notes.txt": "notes at head\n",
    "utils/registry.txt": REGISTRY,
    DOOR_PATH: DOOR_LEDGER,
    "utils/bin/loop": PLANTED_START + LOOP_MASTER,
    "utils/bin/guard": PLANTED_START + GUARD_MASTER,
    BUILD_RULE_MODULE: "VALUE = 1\n",
}
# The available memory of the heavy step of a run.  With much memory, the step gets the jobs of the gate.  With a small
# memory, the step of default gets SMALL_MEMORY_JOBS jobs: the memory is RESERVE_GB and two and a half jobs of default
# (the memory of assay.loop.heavy, and KIND_GB_PER_JOB of assay.loop.heavy).  It comes from the constants, so a new
# measure of the memory of a job changes no case.
MUCH_MEMORY_GB = 1e6
SMALL_MEMORY_JOBS = 2
SMALL_MEMORY_GB = heavy.RESERVE_GB + (SMALL_MEMORY_JOBS + 0.5) * heavy.gb_per_job_of("default")
# The slots of the planted pool of a case, and the jobs of a planted gate, which are the slice of each lease (the
# jobserver of assay.loop.gate).
POOL_SLOTS = 64
PLANTED_JOBS = 1
# The idle ticks of the pump in the case of the greedy configuration: more than a case can run.  The idle tokens of a
# lease then stay in its jobserver until its job reads them.  The tokens that go back to the pool after IDLE_TICKS are a
# rule of time, and the test of assay.loop.heavy holds it (the pool of assay.loop.heavy).
NO_IDLE_RETURN_TICKS = 10**9
# The wall guard of a test of the gate of the case of the hang, and the sleep of its test that never ends, in seconds
# (the hang guard of assay.loop.gate).  The verdict reads the status of the test, and not a time.
HANG_GUARD_S = 2
HANG_SLEEP_S = 600


def planted_repository(root: Path, files: Mapping[str, str] | None = None) -> str:
    """Plant the repository in root with one commit, and return the commit.

    `files` replaces or adds some files of PLANTED.
    """
    root.mkdir(parents=True, exist_ok=True)
    git.init(root)
    for name, text in {**PLANTED, **(files or {})}.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        marked = text.replace(UTILS_MARK, str(paths.REPO_ROOT / "utils")).replace(NAMES_MARK, repr(BUILD_NAMES))
        path.write_text(marked, encoding="utf-8")
    return git.commit_all(root, "Add the planted tree")


def commit_change(root: Path, path: str, text: str, message: str = "Change a file") -> str:
    """Write one file of the planted repository, commit it, and return the commit."""
    file = root / path
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text(text, encoding="utf-8")
    return git.commit_all(root, message)


def names_of(configurations: tuple[gate.Configuration, ...]) -> list[str]:
    """Return the names of some configurations."""
    return [configuration.name for configuration in configurations]


def select_cases(expect: testing.Expect) -> None:
    """Hold the selection of the configurations of a change (the selection)."""
    expect(
        "a change of a text file selects the default build only",
        names_of(gate.select(["CLAUDE.md", "utils/assay/loop/land.py"], [], False)) == ["default"],
    )
    expect(
        "a change of a C++ test selects the default build, the release build at x86-64-v3 and ThreadSanitizer",
        names_of(gate.select(["test/test_arena.cpp"], [], False)) == ["default", "release-v3", "tsan"],
    )
    expect(
        "the release build at the level of the host runs only with --v4, and --all-configurations does not add it",
        "release" not in names_of(gate.select(["include/foundation/Platform.h"], [], False))
        and "release" not in names_of(gate.select(["include/foundation/Platform.h"], [], True))
        and "release" in names_of(gate.select(["include/foundation/Platform.h"], [], False, True))
        and names_of(gate.select(["notes.txt"], [], False, True)) == ["default", "release"],
    )
    expect(
        "a change of include/ or of a top build file adds ThreadSanitizer and UBSan-strict",
        names_of(gate.select(["include/foundation/Platform.h"], [], False))
        == names_of(gate.select(["CMakeLists.txt"], [], False))
        == ["default", "release-v3", "tsan", "ubsan-strict"],
    )
    expect(
        "a change of a header of the Simd family or of a body in the inline namespace CRUCIBLE_SIMD_TARGET selects "
        "the release build at x86-64-v3, which runs the AVX2 arms at the width of 256 bits",
        all(
            "release-v3" in names_of(gate.select([path], [], False))
            for path in ("include/foundation/Simd.h", "include/fixy/atoms/Simd.h", "include/foundation/core/Reduce.h")
        ),
    )
    expect(
        "a change of bench/ or test/fuzz/ adds the bench and fuzz build",
        names_of(gate.select(["test/fuzz/CMakeLists.txt"], [], False))
        == ["default", "release-v3", "tsan", "bench-fuzz"],
    )
    expect(
        "a change of the probe of loop fuzz, of the install of AFL++ or of the pins adds the bench and fuzz build, "
        "the one build that holds the test fuzz_afl_probe",
        all(
            names_of(gate.select([path], [], False)) == ["default", "bench-fuzz"]
            for path in ("utils/assay/loop/fuzz.py", "utils/assay/setup/install.py", "utils/pins.txt")
        ),
    )
    expect(
        "the parse presets of an arm join, in the sequence of the table",
        names_of(gate.select(["notes.txt"], ["syntax-aarch64"], False)) == ["syntax-aarch64", "default"],
    )
    every = names_of(gate.CONFIGURATIONS)
    expect(
        "a change of the plugin or of the rule table selects each configuration, release too, so its round lowers the "
        "counted ledgers.  --all-configurations selects each configuration other than those of ON_REQUEST, and --v4 "
        "adds them",
        names_of(gate.select(["utils/tools/quarantine/unit.cpp"], [], False))
        == names_of(gate.select(["utils/rule-table.txt"], [], False))
        == names_of(gate.select(["notes.txt"], [], True, True))
        == every
        and names_of(gate.select(["notes.txt"], [], True)) == [name for name in every if name not in gate.ON_REQUEST],
    )
    others = tuple(item for item in gate.CONFIGURATIONS if not item.is_parse and item.name != gate.ALWAYS)
    changed = gate.other_runs(others, True, ("guard_rule",))
    touched = gate.other_runs(others, False, ("guard_rule",))
    expect(
        "a change that can change each build runs the tests of the changed inputs in each other configuration of "
        "objects with --build-only, and another change runs only the touched tests there, or nothing",
        [(run.mode, run.is_build_only) for run in changed] == [(gate.Mode.CHANGED, True)] * len(others)
        and [(run.mode, run.names) for run in touched] == [(gate.Mode.TOUCHED, ("guard_rule",))] * len(others)
        and gate.other_runs(others, False, ()) == ()
        and len(others) == 5,
    )
    objects = [item.name for item in gate.CONFIGURATIONS if not item.is_parse]
    focused = gate.focused_runs(tuple(gate.Focus(name) for name in objects))
    expect(
        "the run of the base gives --build-only to each configuration of objects other than ALWAYS, as the run of the "
        "batch does, so no test that the batch skips can make the branch red",
        [(run.configuration.name, run.mode, run.is_build_only) for run in focused]
        == [(name, gate.Mode.CHANGED, name != gate.ALWAYS) for name in objects],
    )


def table_cases(expect: testing.Expect) -> None:
    """Hold the table of the configurations against the presets of this tree (the configurations)."""
    names = [configuration.configuration_name for configuration in gate.CONFIGURATIONS]
    expect(
        f"each configuration of the gate names the configuration of its build, and no two name the same: {names}",
        all(names) and len(set(names)) == len(names),
    )
    parse = [configuration.name for configuration in gate.CONFIGURATIONS if configuration.is_parse]
    expect(
        f"the parse configurations of the gate are the parse presets of loop syntax, in their sequence: {parse}",
        parse == list(syntax.PARSE_PRESETS),
    )
    presets_cases(expect)


# The configure presets of a planted presets file: two presets with the tier gate, one of them a parse preset.
PLANTED_BASE: dict[str, object] = {
    "name": "base",
    "binaryDir": "${sourceDir}/build",
    "vendor": {"crucible": {"tier": "gate", "configuration": "x86_64-debug-asan"}},
}
PLANTED_NIGHT: dict[str, object] = {
    "name": "night",
    "binaryDir": "out/night",
    "vendor": {"crucible": {"tier": "nightly"}},
}
PLANTED_PARSE: dict[str, object] = {
    "name": "parse",
    "inherits": "base",
    "binaryDir": "${sourceDir}/build-parse",
    "cacheVariables": {"CRUCIBLE_SYNTAX_ONLY": "ON"},
    "vendor": {"crucible": {"tier": "gate", "configuration": "x86_64-debug-asan-syntax"}},
}


def planted_configurations(configure: list[object]) -> tuple[gate.Configuration, ...] | str:
    """Return the configurations of the gate of a planted presets file, or the text of the refusal of the gate.

    `configure` holds the configure presets of the file, each a JSON object.
    """
    with tempfile.TemporaryDirectory(prefix="gate-presets-") as root_text:
        root = Path(root_text)
        text = json.dumps({"version": 6, "configurePresets": configure})
        (root / "CMakePresets.json").write_text(text, encoding="utf-8")
        try:
            return gate.configurations(root)
        except gate.GateError as problem:
            return str(problem)


def presets_cases(expect: testing.Expect) -> None:
    """Hold the configurations that the gate reads from the tiers of a planted presets file (the configurations)."""
    found = planted_configurations([PLANTED_BASE, PLANTED_NIGHT, PLANTED_PARSE])
    expect(
        f"the presets with the tier gate are the configurations, the parse presets first: {found}",
        found
        == (
            gate.Configuration("parse", "build-parse", "x86_64-debug-asan-syntax", True),
            gate.Configuration("base", "build", "x86_64-debug-asan", False),
        ),
    )
    refusal = planted_configurations([PLANTED_BASE, {"name": "loose", "binaryDir": "out/loose"}])
    expect(
        f"a preset with no tier makes the gate refuse the presets: {refusal}",
        isinstance(refusal, str) and "the configure preset loose gives no tier" in refusal,
    )
    away = {**PLANTED_BASE, "binaryDir": "${sourceParentDir}/away-build"}
    refusal = planted_configurations([away])
    expect(
        f"a gate preset with a build directory outside the tree is a refusal: {refusal}",
        isinstance(refusal, str) and "is not in the tree" in refusal,
    )
    refusal = planted_configurations([PLANTED_NIGHT])
    expect(
        f"presets with no tier gate are a refusal: {refusal}",
        isinstance(refusal, str) and "has the tier gate" in refusal,
    )


def tree_cases(expect: testing.Expect) -> None:
    """Hold the warm tree: its commit, its history, a kept time of change, and a tree in the repository."""
    with tempfile.TemporaryDirectory(prefix="gate-tree-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        tree = work / "warm"
        gate.move_tree(root, tree, head)
        expect(
            "the warm tree holds the commit with its history and a clean status",
            git.head(tree) == head
            and (tree / "notes.txt").read_text(encoding="utf-8") == PLANTED["notes.txt"]
            and git.has_no_change(tree),
        )
        kept = (tree / "utils/registry.txt").stat().st_mtime_ns
        os.utime(tree / "utils/registry.txt", ns=(kept - 10**9, kept - 10**9))
        before = (tree / "utils/registry.txt").stat().st_mtime_ns
        second = commit_change(root, "notes.txt", "notes of the second commit\n")
        gate.move_tree(root, tree, second)
        expect(
            "a move writes only the files that the commit changes, and each other file keeps its time of change",
            git.head(tree) == second
            and (tree / "notes.txt").read_text(encoding="utf-8") == "notes of the second commit\n"
            and (tree / "utils/registry.txt").stat().st_mtime_ns == before,
        )
        # A stop of the host can leave the index with no bytes, and git then gives "index file smaller than expected".
        index = tree / ".git" / "index"
        index.write_bytes(b"")
        third = commit_change(root, "notes.txt", "notes of the third commit\n")
        _, printed = testing.captured(lambda: gate.move_tree(root, tree, third))
        expect(
            "a move on an index that git cannot read, such as an index with no bytes after a stop of the host, makes "
            "the index again from HEAD and gives the tree the commit, and each other file keeps its time of change",
            git.head(tree) == third
            and (tree / "notes.txt").read_text(encoding="utf-8") == "notes of the third commit\n"
            and git.has_no_change(tree)
            and (tree / "utils/registry.txt").stat().st_mtime_ns == before
            and "git cannot read the index of the warm tree" in printed,
        )
        (tree / ".git" / "HEAD").write_bytes(b"")
        index.write_bytes(b"")
        fourth = commit_change(root, "notes.txt", "notes of the fourth commit\n")
        _, printed = testing.captured(lambda: gate.move_tree(root, tree, fourth))
        expect(
            "a move on a HEAD and an index with no bytes, as a stop of the host leaves them, takes HEAD from the "
            "reflog, makes the index from it, and gives the tree the commit with each other time of change kept",
            git.head(tree) == fourth
            and git.has_no_change(tree)
            and (tree / "utils/registry.txt").stat().st_mtime_ns == before
            and "names no commit" in printed,
        )
        (tree / ".git" / "HEAD").write_bytes(b"")
        index.write_bytes(b"")
        (tree / ".git" / "logs" / "HEAD").unlink()
        fifth = commit_change(root, "notes.txt", "notes of the fifth commit\n")
        testing.captured(lambda: gate.move_tree(root, tree, fifth))
        expect(
            "with no reflog, a HEAD with no bytes names a branch with no commit, and the move still gives the tree the "
            "commit",
            git.head(tree) == fifth
            and (tree / "notes.txt").read_text(encoding="utf-8") == "notes of the fifth commit\n"
            and git.has_no_change(tree),
        )
        kept_index = index.read_bytes()
        try:
            gate.move_tree(root, tree, "0" * 40)
            is_refused = False
        except git.GitError:
            is_refused = True
        expect(
            "a read-tree that fails for a different cause, such as a commit that is not there, stays an error, and the "
            "readable index stays as it was",
            is_refused and index.read_bytes() == kept_index and git.head(tree) == fifth,
        )
        stray = tree / "test" / "fixy" / "neg" / "neg_left_by_a_stop.cpp"
        stray.parent.mkdir(parents=True, exist_ok=True)
        stray.write_text("int left = 0;\n", encoding="utf-8")
        (tree / "build").mkdir(exist_ok=True)
        (tree / "build" / "kept.o").write_bytes(b"\x7fELF")
        _, printed = testing.captured(lambda: gate.remove_untracked(tree))
        expect(
            "a file that the commit does not hold and that no ignore rule names goes, such as a fixture that a stop "
            "left, and an ignored build directory stays",
            not stray.exists() and (tree / "build" / "kept.o").is_file() and "neg_left_by_a_stop.cpp" in printed,
        )
        try:
            gate.move_tree(root, root / "inner", head)
            expect("the gate refuses a warm tree in the work tree of the repository", False)
        except gate.GateError:
            expect("the gate refuses a warm tree in the work tree of the repository", True)


# The planted ninja of the repair: `-t query build.ninja` refuses a graph with a build of the rule gone, which no rule
# line names, as the ninja of a damaged lane does, and accepts each other graph.
PLANTED_NINJA = """words = sys.argv[1:]
graph = Path(words[words.index("-C") + 1], "build.ninja").read_text()
if ": gone " in graph:
    print("ninja: error: build.ninja:1: unknown build rule 'gone'", file=sys.stderr)
    sys.exit(1)
"""


def repair_cases(expect: testing.Expect) -> None:
    """Hold repair_builds(): outputs with no bytes and a reply that does not read go, and a whole build stays."""
    with tempfile.TemporaryDirectory(prefix="gate-repair-") as work_text:
        tree = Path(work_text)
        default, release = gate.BY_NAME["default"], gate.BY_NAME["release"]
        cut, whole = tree / default.build, tree / release.build
        for build in (cut, whole):
            (build / "CMakeFiles" / "x.dir").mkdir(parents=True)
            (build / "lib").mkdir()
            (build / "build.ninja").write_text("rule cc\n", encoding="utf-8")
            reply = build.joinpath(*gate.REPLY_DIRECTORY)
            reply.mkdir(parents=True)
            (reply / "index-1.json").write_text('{"objects": []}', encoding="utf-8")
            (build / "CMakeFiles" / "x.dir" / "kept.cpp.o").write_bytes(b"\x7fELF")
            (build / "lib" / "libkept.a").write_bytes(b"!<arch>\n")
        (cut / "CMakeFiles" / "x.dir" / "cut.cpp.o").write_bytes(b"")
        (cut / "lib" / "libcut.so").write_bytes(b"")
        (cut / "lib" / "libcut.so.1").write_bytes(b"")
        (cut / "lib" / "liblink.so").symlink_to("libcut.so.1")
        (cut / "notes.txt").write_bytes(b"")
        (cut.joinpath(*gate.REPLY_DIRECTORY) / "index-2.json").write_text("{", encoding="utf-8")
        _, printed = testing.captured(lambda: gate.repair_builds(tree, (default, release)))
        left = sorted(str(path.relative_to(cut)) for path in cut.rglob("*") if path.is_file() or path.is_symlink())
        expect(
            "the repair removes each object, archive and shared library with no bytes, keeps a link, a text file "
            "and each output with bytes, and removes a reply whose index does not read with the graph build.ninja: "
            f"{left}",
            left == ["CMakeFiles/x.dir/kept.cpp.o", "lib/libkept.a", "lib/liblink.so", "notes.txt"]
            and "removes 3 outputs with no bytes" in printed
            and "configures" in printed,
        )
        expect(
            "a whole build keeps each file and its graph, and gives no line",
            (whole / "build.ninja").is_file()
            and (whole.joinpath(*gate.REPLY_DIRECTORY) / "index-1.json").is_file()
            and f"{release.name}:" not in printed,
        )
        ninja = testing.planted_program(tree, "ninja", PLANTED_START + PLANTED_NINJA)
        tsan, ubsan = gate.BY_NAME["tsan"], gate.BY_NAME["ubsan-strict"]
        broken, loaded = tree / tsan.build, tree / ubsan.build
        for build, graph in ((broken, "build x.o: gone x.cpp\n"), (loaded, "rule cc\nbuild x.o: cc x.cpp\n")):
            build.mkdir(parents=True)
            (build / "build.ninja").write_text(graph, encoding="utf-8")
            cmake_reader.plant(build, cache={gate.NINJA_ENTRY: ninja})
        _, printed = testing.captured(lambda: gate.repair_builds(tree, (tsan, ubsan)))
        expect(
            "a graph that ninja cannot load, such as a graph that names a rule that the rules do not hold, goes, so "
            f"the run configures the build again, and a graph that ninja loads stays: {printed}",
            not (broken / "build.ninja").exists()
            and (loaded / "build.ninja").is_file()
            and f"{tsan.name}: ninja cannot load build.ninja" in printed
            and "unknown build rule 'gone'" in printed
            and f"{ubsan.name}:" not in printed,
        )


def plan_cases(expect: testing.Expect) -> None:
    """Hold configure_plan(): no graph configures as today, and a line of `loop heal` configures with --fresh."""
    with tempfile.TemporaryDirectory(prefix="gate-plan-") as work_text:
        tree = Path(work_text)
        default = gate.BY_NAME["default"]
        build = tree / default.build
        asked: list[Path] = []

        def heal_of(line: str) -> Callable[[Path], str]:
            def heal(asked_build: Path) -> str:
                asked.append(asked_build)
                return line

            return heal

        words = gate.configure_words(tree, default)
        expect(
            "a build directory with no graph of Ninja takes its configure of today, and the gate asks no heal",
            gate.configure_plan(tree, default, heal_of("planted line")) == (words, "") and not asked,
        )
        build.mkdir(parents=True)
        ninja_reader.plant_graph(build, "")
        expect(
            "a build directory with a graph and a cache that agrees takes no configure",
            gate.configure_plan(tree, default, heal_of("")) is None and asked == [build],
        )
        expect(
            "a line of the heal gives the configure with --fresh, and the gate writes the line",
            gate.configure_plan(tree, default, heal_of("planted line")) == ([*words, gate.FRESH_WORD], "planted line"),
        )
        stale_cases(expect, tree, default, words, heal_of)


def stale_cases(
    expect: testing.Expect,
    tree: Path,
    default: gate.Configuration,
    words: list[str],
    heal_of: Callable[[str], Callable[[Path], str]],
) -> None:
    """Hold the stale cache: a cache variable of the preset that the cache lacks configures the build with --fresh.

    The tree holds a build directory of the configuration with a graph of Ninja.  The planted preset inherits one
    variable from a parent, gives a value with the macro ${sourceDir}, and gives a value with a macro that the gate
    does not expand.
    """
    build = tree / default.build
    torch_dir = f"{tree}/.venv-torch-gen/lib/python3.14/site-packages"
    presets = {
        "version": 6,
        "configurePresets": [
            {"name": "base", "hidden": True, "cacheVariables": {"CRUCIBLE_REQUIRE_VESSEL": "ON"}},
            {
                "name": default.name,
                "inherits": "base",
                "binaryDir": f"${{sourceDir}}/{default.build}",
                "cacheVariables": {
                    "TORCH_DIR": "${sourceDir}/.venv-torch-gen/lib/python3.14/site-packages",
                    "CRUCIBLE_HOME": "$env{HOME}",
                    "CRUCIBLE_STRICT": {"type": "BOOL", "value": "ON"},
                    "CRUCIBLE_FLAG": True,
                },
            },
        ],
    }
    (tree / "CMakePresets.json").write_text(json.dumps(presets), encoding="utf-8")
    agreed = {
        "TORCH_DIR": ("PATH", torch_dir),
        "CRUCIBLE_REQUIRE_VESSEL": ("BOOL", "ON"),
        "CRUCIBLE_STRICT": ("BOOL", "ON"),
    }
    cmake_reader.plant(build, cache=agreed)
    expect(
        "a cache that holds each value of the preset, also of its parent, takes no configure.  A value with a "
        "different macro and a value with no text do not count",
        gate.stale_preset_entries(tree, default, build) == ()
        and gate.configure_plan(tree, default, heal_of("")) is None,
    )
    forced = {"CRUCIBLE_REQUIRE_VESSEL": ("BOOL", "TRUE"), "CRUCIBLE_STRICT": ("BOOL", "1")}
    cmake_reader.plant(build, cache={**agreed, **forced})
    expect(
        "a BOOL entry of the cache compares by its truth value: TRUE and 1, which a CACHE BOOL FORCE can write, agree "
        "with the ON of the preset, so the build takes no configure",
        gate.stale_preset_entries(tree, default, build) == ()
        and gate.configure_plan(tree, default, heal_of("")) is None,
    )
    cmake_reader.plant(build, cache={**agreed, "CRUCIBLE_STRICT": ("BOOL", "FALSE")})
    expect(
        "a BOOL entry with the other truth value counts: FALSE against the ON of the preset",
        gate.stale_preset_entries(tree, default, build) == ("CRUCIBLE_STRICT",),
    )
    cmake_reader.plant(build, cache={**agreed, "CRUCIBLE_STRICT": ("STRING", "TRUE")})
    expect(
        "an entry that is not BOOL compares as text: a STRING entry TRUE against the ON of the preset counts",
        gate.stale_preset_entries(tree, default, build) == ("CRUCIBLE_STRICT",),
    )
    old = f"{tree}/.venv-torch/lib/python3.14/site-packages"
    cmake_reader.plant(build, cache={**agreed, "TORCH_DIR": ("PATH", old), "CRUCIBLE_REQUIRE_VESSEL": ("BOOL", "OFF")})
    plan = gate.configure_plan(tree, default, heal_of(""))
    expect(
        f"a cache with an other TORCH_DIR and an other value of a variable of the parent gives the configure with "
        f"--fresh, and the line names both variables: {plan}",
        gate.stale_preset_entries(tree, default, build) == ("CRUCIBLE_REQUIRE_VESSEL", "TORCH_DIR")
        and plan is not None
        and plan[0] == [*words, gate.FRESH_WORD]
        and "CRUCIBLE_REQUIRE_VESSEL, TORCH_DIR" in plan[1]
        and gate.FRESH_WORD in plan[1],
    )
    cmake_reader.plant(build, cache={key: value for key, value in agreed.items() if key != "TORCH_DIR"})
    plan = gate.configure_plan(tree, default, heal_of("planted line"))
    expect(
        f"a cache with no entry of a variable of the preset counts too, and the line of the heal comes first: {plan}",
        plan is not None
        and plan[0] == [*words, gate.FRESH_WORD]
        and plan[1].startswith("planted line\n")
        and plan[1].endswith(f"TORCH_DIR that the preset gives, so the gate configures it with {gate.FRESH_WORD}"),
    )
    (tree / "CMakePresets.json").unlink()
    expect(
        "a tree with no presets file gives no stale variable",
        gate.stale_preset_entries(tree, default, build) == (),
    )


def plan_of_cases(expect: testing.Expect) -> None:
    """Hold Gate.plan_of(): the selection that a different caller reads is the selection that the check runs.

    For each change of a table, the runs of plan_of() must be the first configurations of the verdict of check(), in
    their sequence, and the line of the runs that plan_of() writes must be the line that check() writes.
    """
    with tempfile.TemporaryDirectory(prefix="gate-plan-of-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        previous = planted_repository(root)
        tree = work / "land" / gate.TREE
        changes = (
            ("a C++ file", "src/a.cpp", "int a;\n"),
            ("a file of the benches", "bench/a.cpp", "int bench;\n"),
            ("the module of a rule that reads the build", BUILD_RULE_MODULE, "VALUE = 2\n"),
            ("a module of the test launcher", LAUNCHER_MODULE, "VALUE = 2\n"),
            ("a text file", "notes.txt", "a change of the notes\n"),
        )
        for label, path, text in changes:
            commit = commit_change(root, path, text, f"Change {path}")
            candidate = gate.Candidate(previous, commit, (path,))
            planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
            gate.move_tree(root, tree, commit)
            based = proc.environment({git.CHANGE_BASE_VARIABLE: previous})

            def planned(
                planted: gate.Gate = planted, candidate: gate.Candidate = candidate, based: dict[str, str] = based
            ) -> gate.Plan:
                return planted.plan_of(candidate, based)

            def checked(planted: gate.Gate = planted, candidate: gate.Candidate = candidate) -> gate.Verdict:
                return planted.check(candidate, False)

            plan, plan_printed = testing.captured(planned)
            verdict, printed = testing.captured(checked)
            names = tuple(run.configuration.name for run in plan.runs)
            line = next((item for item in plan_printed.splitlines() if " runs in " in item), "")
            holds = (
                bool(names)
                and verdict.configurations[: len(names)] == names
                and bool(line)
                and line.split(", logs in ")[0] in printed
            )
            text_shown = (
                f"plan_of() gives the runs that check() runs for a change of {label}: plan_of() gives {names} and "
                f"{line!r}, and check() gives {verdict.configurations}"
            )
            expect(text_shown if holds else f"{text_shown}.  The output of the gate:\n{printed}", holds)
            previous = commit


def parse_heal_cases(expect: testing.Expect) -> None:
    """Hold the heal of the parse builds: the gate configures a stale parse build that `loop test` parses (the compiler
    heal).

    A change of a text file runs only default, and `loop test` of default parses each configured parse build.  The
    first parse build has a graph and a stale compiler, and the second has no graph.  The gate must configure the first
    one again with --fresh before the runs, and leave the second one as it is.
    """
    with tempfile.TemporaryDirectory(prefix="gate-parse-heal-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "notes.txt", "a change of the notes\n")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        stale_parse, unconfigured_parse = (item for item in gate.CONFIGURATIONS if item.is_parse)
        planted = planted_gate(work, root, tree, "clean", {stale_parse.build: "clean"})
        stale_build = tree / stale_parse.build
        (stale_build / "stale.txt").write_text("1\n", encoding="utf-8")
        unconfigured = tree / unconfigured_parse.build
        unconfigured.mkdir(parents=True)
        bin_directory = work / "bin"
        bin_directory.mkdir()
        testing.planted_program(bin_directory, "cmake", PLANTED_START + CONFIGURE_CMAKE)

        def run() -> gate.Verdict:
            with testing.environment_variable("PATH", f"{bin_directory}{os.pathsep}{os.environ.get('PATH', '')}"):
                return planted.check(gate.Candidate(head, commit, ("notes.txt",)), False)

        verdict, output = testing.captured(run)
        configures = stale_build / "configures.txt"
        lines = configures.read_text(encoding="utf-8").splitlines() if configures.is_file() else []
        expect(
            f"a run with no parse configuration configures a stale parse build again with --fresh before the runs, "
            f"writes the line of the heal, and leaves a parse build with no graph as it is: {lines}, "
            f"{verdict.configurations}",
            lines == [f"--preset {stale_parse.name} -B {stale_build} {gate.FRESH_WORD}"]
            and f"the cache of {stale_build} names a stale compiler" in output
            and not (unconfigured / "configures.txt").exists()
            and verdict.is_accepted
            and verdict.configurations == ("default",),
        )


def hang_guard_cases(expect: testing.Expect) -> None:
    """Hold the hang guard: ctest stops a test that never ends at the guard, and the gate reads the test as red.

    The gate of the case has a guard of HANG_GUARD_S.  The run of the red tests alone uses the pinned ctest on a planted
    build whose test test_hang sleeps for HANG_SLEEP_S, far past the guard.  The verdict reads the status of the test
    and no time: with no guard, the sleep ends and the test is green.  The case has no test that ends, because the
    start of such a test on a loaded host can take longer than the small guard.  The planted loop master of a full run
    gets the guard after -- too.
    """
    with tempfile.TemporaryDirectory(prefix="gate-hang-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "notes.txt", "a change of the notes\n")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = replace(planted_gate(work, root, tree, "clean"), test_timeout_s=HANG_GUARD_S)
        candidate = gate.Candidate(head, commit, ("notes.txt",))
        verdict, _ = testing.captured(lambda: planted.check(candidate, False))
        build = tree / "build"
        words = (build / "ctest-words.txt").read_text(encoding="utf-8").splitlines()
        expect(
            f"`loop test` of a run gets the guard of the gate after --: {words}",
            verdict.is_accepted and words == [f"--timeout {HANG_GUARD_S}"],
        )
        sleeper = f'"{sys.executable}" "-c" "import time; time.sleep({HANG_SLEEP_S})"'
        (build / "CTestTestfile.cmake").write_text(f"add_test(test_hang {sleeper})\n", encoding="utf-8")
        cmake_reader.plant(build, cache={"CMAKE_CTEST_COMMAND": cmake_pin.pinned_program("ctest")})
        step = gate.Step(planted, candidate, proc.environment())
        always = next(item for item in gate.CONFIGURATIONS if item.name == gate.ALWAYS)

        def alone() -> list[str]:
            with step.leased() as share:
                return step.red_alone(always, ["test_hang"], share)

        red, _ = testing.captured(alone)
        report = planted.logs / gate.log_name(always, "alone.junit.xml", False)
        text = report.read_text(encoding="utf-8") if report.is_file() else ""
        log = planted.logs / gate.log_name(always, "alone.log", False)
        text += log.read_text(encoding="utf-8")[-600:] if log.is_file() and not text else ""
        state = "holds the timeout" if 'message="Timeout"' in text else f"does not hold the timeout: {text[-300:]!r}"
        expect(
            f"a test that never ends stops at the guard of {HANG_GUARD_S} s, ctest reports its timeout, and the gate "
            f"reads it as red: red {red}, and the report {state}",
            red == ["test_hang"] and 'message="Timeout"' in text,
        )


def change_cases(expect: testing.Expect) -> None:
    """Hold the change of a commit as the touch reads it, and the touch of the inputs of a test (the touch)."""
    with tempfile.TemporaryDirectory(prefix="gate-change-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        (root / "notes.txt").unlink()
        (root / rule_registry.REGISTRY_PATH).write_text(REGISTRY.replace("limit=20", "limit=21"), encoding="utf-8")
        commit = git.commit_all(root, "Raise the slow row and remove the notes")
        tree = work / "warm"
        gate.move_tree(root, tree, commit)
        change = guard_inputs.read_change(tree, head, ["notes.txt", rule_registry.REGISTRY_PATH])
        expect(
            "a change holds each changed path, each path that it deletes, and each rule whose row changed",
            change.paths == {str(tree / "notes.txt"), str(tree / rule_registry.REGISTRY_PATH)}
            and change.deleted == {str(tree / "notes.txt")}
            and change.rows == {"slow-row"},
        )
        item, gone, other = (str(tree / "data" / "item.txt"), str(tree / "data" / "gone.txt"), str(tree / "other.txt"))
        read = guard_inputs.Inputs(files=(item,), directories=(str(tree / "data"),), rules=("plan-check",))
        empty: frozenset[str] = frozenset()
        expect(
            "a change of a file of the inputs, a deleted file of a directory of the inputs, and a change of the row "
            "of a rule of the inputs each touch the inputs",
            read.is_touched(guard_inputs.Change(frozenset({item}), empty, empty))
            and read.is_touched(guard_inputs.Change(frozenset({gone}), frozenset({gone}), empty))
            and read.is_touched(guard_inputs.Change(empty, empty, frozenset({"plan-check"}))),
        )
        expect(
            "a change of a different file and of a different row does not touch the inputs, and inputs with a reason "
            "to run on each call are touched by each change",
            not read.is_touched(guard_inputs.Change(frozenset({other}), frozenset({other}), frozenset({"slow-row"})))
            and guard_inputs.Inputs(always="a planted reason").is_touched(guard_inputs.Change(empty, empty, empty)),
        )


def listing(tree: Path, build: Path) -> str:
    """Return the ctest listing of a planted build: the test of the rule that reads the build, behind the launcher."""
    source, built = tree.resolve(), str(build.resolve())
    command = [
        sys.executable,
        "-S",
        str(source / "utils/bin/loop"),
        "test-step",
        "--build-dir",
        built,
        "--name",
        BUILD_RULE_TEST,
        sys.executable,
        str(source / "utils/bin/guard"),
        "check",
        "--rule",
        "plan-check",
        "--build-dir",
        built,
    ]
    return json.dumps({"tests": [{"name": BUILD_RULE_TEST, "command": command, "properties": []}]})


def plant_build(work: Path, tree: Path, name: str, mode: str, variables: Mapping[str, str] | None = None) -> None:
    """Plant one build directory of the warm tree with a mode, a planted ctest, a planted cmake and its test listing.

    `variables` adds entries to the planted cache, such as the cache variables of a planted preset.
    """
    build = tree / name
    build.mkdir(parents=True, exist_ok=True)
    ninja_reader.plant_graph(build, "")
    (build / "mode.txt").write_text(f"{mode}\n", encoding="utf-8")
    (build / "tests.json").write_text(listing(tree, build), encoding="utf-8")
    ctest = testing.planted_program(work, "ctest", PLANTED_START + CTEST)
    cmake = testing.planted_program(work, "cmake", PLANTED_START + CMAKE)
    cmake_reader.cache_file(build).write_text("", encoding="utf-8")
    cache = {
        "CMAKE_CTEST_COMMAND": ctest,
        "CMAKE_COMMAND": cmake,
        "CMAKE_HOME_DIRECTORY": str(tree),
        **(variables or {}),
    }
    cmake_reader.plant(build, cache=cache)


class PlantedGate(gate.Gate):
    """A gate with no farm, so its leases reserve the memory of a compile.  tests.loop.test_farm holds the farm."""

    def check(self, candidate: gate.Candidate, is_retry: bool) -> gate.Verdict:
        """Check a candidate with no variable of the farm."""
        return self.check_with(candidate, is_retry, {})


def planted_gate(work: Path, root: Path, tree: Path, mode: str, others: Mapping[str, str] | None = None) -> gate.Gate:
    """Plant the default build of the warm tree with a mode, and each other build with its mode, and return a gate.

    `others` maps the name of a build directory, such as build-bench-fuzz, to its mode.  The gate has no vessel, and
    vessel_cases() gives one to its gates (the vessel).
    """
    for name, build_mode in {"build": mode, **(others or {})}.items():
        plant_build(work, tree, name, build_mode)
    return PlantedGate(
        root, work / "land", PLANTED_JOBS, False, read=lambda: MUCH_MEMORY_GB, pool=planted_pool(work), vessel=None
    )


def planted_pool(work: Path) -> heavy.Pool:
    """Return the planted slot pool of a case, with POOL_SLOTS slots, so no case takes the slots of the host."""
    return heavy.Pool(work / "slots", POOL_SLOTS)


def every_gate(work: Path, root: Path, tree: Path, modes: Mapping[str, str] | None = None) -> gate.Gate:
    """Plant the build of each configuration of the gate, and return a gate of --all-configurations and --v4.

    Each build has the mode clean, and `modes` maps the name of a build directory to a different mode.
    """
    others = {item.build: "clean" for item in gate.CONFIGURATIONS if item.build != "build"}
    planted = planted_gate(work, root, tree, "clean", {**others, **(modes or {})})
    return replace(planted, is_every=True, is_v4=True)


def fixed_failure_cases(expect: testing.Expect) -> None:
    """Hold is_fixed_failure(): a plain exit and a diagnostic make a fixed failure, and a crash, a kill or a limit not.

    A Step with a planted gate keeps the problem of a command that ran past its limit out of its fixed problems.
    """
    with tempfile.TemporaryDirectory(prefix="gate-fixed-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {"src/a.cpp": "int a\n", "include/a.h": "int b;\n"})
        (root / "build" / "gen").mkdir(parents=True)
        (root / "build" / "gen" / "a.h").write_text("#define A 1\n", encoding="utf-8")
        (root / "src" / "new.cpp").write_text("int c\n", encoding="utf-8")
        diagnostic = "src/a.cpp:3:5: error: expected ';' before '}' token\n"
        texts = {
            "compile": diagnostic,
            "rule": "include/a.h:7: error: [quarantine] a std type outside the base\n",
            "none": "ninja: build stopped: subcommand failed.\n",
            "killed": diagnostic + "c++: fatal error: Killed signal terminated program cc1plus\n",
            "crash": diagnostic + "Traceback (most recent call last):\n",
            "ice": diagnostic + "src/a.cpp:3:5: internal compiler error: Segmentation fault\n",
            "from-build": "../src/a.cpp:3:5: error: expected ';'\n",
            "absolute": f"{root / 'src' / 'a.cpp'}:3:5: error: expected ';'\n",
            "generated": "build/gen/a.h:1:9: error: expected ';'\n",
            "generated-from-build": "gen/a.h:1:9: error: expected ';'\n",
            "untracked": "src/new.cpp:1:6: error: expected ';'\n",
            "no-file": "src/gone.cpp:1:6: error: expected ';'\n",
            "one-generated": diagnostic + "build/gen/a.h:1:9: error: expected ';'\n",
        }
        for name, text in texts.items():
            (work / f"{name}.log").write_text(text, encoding="utf-8")
        judged = {name: gate.is_fixed_failure(work / f"{name}.log", 1, root) for name in texts}
        expected = {"compile": True, "rule": True, "from-build": True, "absolute": True}
        expect(
            f"exit 1 with a diagnostic of a compiler or of a rule in a tracked file of the tree is a fixed failure.  A "
            f"log with no diagnostic, a kill, a traceback, an internal compiler error, and a diagnostic in a file of a "
            f"build directory, in an untracked file or in no file are not: {judged}",
            judged == {name: expected.get(name, False) for name in texts},
        )
        exits = {
            status: gate.is_fixed_failure(work / "compile.log", status, root) for status in (0, 1, 2, 126, 130, -9)
        }
        expect(
            f"only an exit of a program that ended by itself with a failure can be fixed: {exits}",
            exits == {0: False, 1: True, 2: True, 126: False, 130: False, -9: False},
        )
        expect(
            "a log that does not read gives no fixed failure",
            not gate.is_fixed_failure(work / "absent.log", 1, root),
        )
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "clean")
        planted.logs.mkdir(parents=True, exist_ok=True)
        (planted.logs / "a.log").write_text(diagnostic, encoding="utf-8")
        (planted.logs / "b.log").write_text(diagnostic, encoding="utf-8")
        step = gate.Step(planted, gate.Candidate(head, head, ()), {})
        step.timed_out.add("b.log")
        step.fixed_problem("a problem", "a.log", 1)
        step.fixed_problem("b problem", "b.log", 1)
        expect(
            f"a step keeps the problem of a fixed failure, and not the problem of a command past its limit: {step.fixed}",
            step.fixed == {"a problem"},
        )


def run_cases(expect: testing.Expect) -> None:
    """Hold the verdict of a run: a red test that is green alone, a test that is red alone too, and a build error.

    A header that does not compile alone rejects the commit too (ALONE_TARGET), and so does a second configure that
    compiles again (RECONFIGURE_RULE).
    """
    with tempfile.TemporaryDirectory(prefix="gate-run-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "notes.txt", "a change of the notes\n")
        candidate = gate.Candidate(head, commit, ("notes.txt",))
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        verdicts: dict[str, gate.Verdict] = {}
        outputs: dict[str, str] = {}
        suite_reports: dict[str, bool] = {}
        targets: dict[str, list[str]] = {}
        modes = ("clean", "flaky", "broken", "build", "late", "headers", "reconfigure")
        fixed_modes = ("compile", "compile-killed", "compile-generated", "finding", "finding-crash")
        for mode in (*modes, *fixed_modes):
            planted = planted_gate(work, root, tree, mode)
            (tree / "build" / "cmake.txt").unlink(missing_ok=True)
            for name in ("test_passes", "test_flaky", "test_broken"):
                plant_test_record(tree / "build", name)

            def run(planted: gate.Gate = planted) -> gate.Verdict:
                return planted.check(candidate, False)

            verdicts[mode], outputs[mode] = testing.captured(run)
            suite_reports[mode] = (planted.logs / f"{gate.ALWAYS}.{gate.SUITE_REPORT}").is_file()
            targets[mode] = built_targets(tree / "build")
        with database.opened(work / "land") as connection:
            timed = connection.execute("SELECT name, cpu_seconds, result FROM job_times ORDER BY name").fetchall()
        expect(
            f"each red test is a row of the database too, also in a run that the gate rejects, and it has no CPU time, "
            f"because its run alone can have replaced its record: {timed}",
            timed == [("test_broken", None, "fail"), ("test_flaky", None, "fail"), ("test_passes", 2.5, "run")],
        )
        expect(
            "a run with a red test keeps a copy of the report of the suite in its logs, and a run with no red test "
            "keeps none",
            suite_reports["flaky"]
            and suite_reports["broken"]
            and not suite_reports["clean"]
            and gate.SUITE_REPORT not in outputs["clean"]
            and gate.SUITE_REPORT in outputs["flaky"],
        )
        expect(
            "a change of a text file runs the default build, and the gate accepts a run with no red test",
            verdicts["clean"].configurations == ("default",) and verdicts["clean"].is_accepted,
        )
        expect(
            "a test that gives a skip does not reject the commit, and the gate writes its name",
            "default: 1 skipped: test_skips" in outputs["clean"],
        )
        expect(
            "a red test that is green alone does not reject the commit, and the verdict and a line of the gate name it "
            "as a flaky test",
            verdicts["flaky"].is_accepted
            and verdicts["flaky"].flaky == ("default: test_flaky",)
            and "default: FLAKY, red in the suite and green alone: test_flaky" in outputs["flaky"]
            and verdicts["clean"].flaky == (),
        )
        expect(
            "a test that is red alone too rejects the commit, the problem names it, and the focus gives the test",
            not verdicts["broken"].is_accepted
            and "red alone too: test_broken" in verdicts["broken"].problems[0]
            and verdicts["broken"].focus == (gate.Focus("default", ("test_broken",)),),
        )
        expect(
            "a build error rejects the commit, and the focus gives the configuration with no test",
            not verdicts["build"].is_accepted
            and "the build or the test run gives an error" in verdicts["build"].problems[0]
            and verdicts["build"].focus == (gate.Focus("default"),),
        )
        expect("an accepted commit has no focus", verdicts["clean"].focus == ())
        expect(
            "an exit other than 0 after a run with no red test rejects the commit",
            not verdicts["late"].is_accepted and "with no red test" in verdicts["late"].problems[0],
        )
        headers = verdicts["headers"]
        start = f"default: a header does not compile alone (the target {gate.ALONE_TARGET})"
        expect(
            f"a header that does not compile alone rejects the commit, the problem names the log of the build, and the "
            f"focus gives the configuration with no test: {headers.problems}",
            not headers.is_accepted
            and headers.problems == (headers.problems[0],)
            and headers.problems[0].startswith(start)
            and headers.problems[0].endswith("default.headers.log")
            and headers.focus == (gate.Focus("default"),),
        )
        alone = f"--target {gate.ALONE_TARGET}"
        expect(
            f"the default build compiles each header alone one time after its tests, and not after a red test or a build "
            f"error: {targets}",
            targets["clean"][-1:] == [alone]
            and targets["clean"].count(alone) == 1
            and targets["flaky"].count(alone) == 1
            and all(alone not in targets[mode] for mode in ("broken", "build", "late")),
        )
        reconfigured = verdicts["reconfigure"]
        expect(
            f"a second configure that compiles again rejects the commit, and the focus gives the configuration with no "
            f"test: {reconfigured.problems}",
            not reconfigured.is_accepted
            and reconfigured.problems == (reconfigured.problems[0],)
            and reconfigured.problems[0].startswith("default: the rule reconfigure-noop gives findings")
            and reconfigured.focus == (gate.Focus("default"),),
        )
        fixed = {mode: verdicts[mode].fixed for mode in (*modes, *fixed_modes)}
        not_fixed = ("compile-killed", "compile-generated", "finding-crash")
        expect(
            f"a build error with a diagnostic of a compiler and a finding of a rule with a diagnostic in a tracked file "
            f"are fixed problems.  A red test, a build error with no diagnostic, a compiler that a kill ended, a "
            f"diagnostic in a file of the build directory and a rule that crashed are not: {fixed}",
            fixed["compile"] == verdicts["compile"].problems
            and fixed["finding"] == verdicts["finding"].problems
            and not verdicts["compile"].is_accepted
            and not verdicts["finding"].is_accepted
            and all(fixed[mode] == () for mode in (*modes, *not_fixed))
            and all(not verdicts[mode].is_accepted for mode in not_fixed),
        )
        expect("each run leaves the warm tree at the commit", git.head(tree) == commit)
        build = tree / "build"
        checks = (build / "checks.txt").read_text(encoding="utf-8").splitlines()
        expect(
            f"the suite of one commit gets no base of the change.  Only the rule reconfigure-noop runs after it, one "
            f"time in each run with no other problem, and only the rule of the parse builds beside it: {checks}",
            (build / "base.txt").read_text(encoding="utf-8") == "-"
            and checks.count("reconfigure-noop -") == 5
            and set(checks) == {"reconfigure-noop -", f"{PARSE_RULE} -"},
        )
        (build / "checks.txt").unlink()
        commit_change(root, "notes.txt", "the first of two commits\n")
        second = commit_change(root, "notes.txt", "the second of two commits\n")
        stacked = planted_gate(work, root, tree, "clean")

        def run_stacked(planted: gate.Gate = stacked) -> gate.Verdict:
            return planted.check(gate.Candidate(commit, second, ("notes.txt",)), False)

        verdict, _ = testing.captured(run_stacked)
        expect(
            "the suite of two commits gets no base of the change either, and only the same two rules run",
            verdict.is_accepted
            and (build / "base.txt").read_text(encoding="utf-8") == "-"
            and sorted((build / "checks.txt").read_text(encoding="utf-8").splitlines())
            == [f"{PARSE_RULE} -", "reconfigure-noop -"],
        )
        alone_runs = build / "alone-runs.txt"
        alone_runs.unlink(missing_ok=True)
        parallel = replace(planted_gate(work, root, tree, "both"), jobs=4)

        def run_both(planted: gate.Gate = parallel) -> gate.Verdict:
            return planted.check(candidate, False)

        both, _ = testing.captured(run_both)
        runs = alone_runs.read_text(encoding="utf-8").splitlines() if alone_runs.is_file() else []
        expect(
            f"two red tests run again at the same time, in one run of ctest with the jobs of the step, and each keeps "
            f"its own verdict: {runs}",
            runs == [f"{POOL_SLOTS} test_broken test_flaky"]
            and not both.is_accepted
            and "red alone too: test_broken," in both.problems[0]
            and both.focus == (gate.Focus("default", ("test_broken",)),)
            and both.flaky == ("default: test_flaky",),
        )


def reduce_cases(expect: testing.Expect) -> None:
    """Hold the reduce: a landing that builds each configuration lowers a counted ledger over the builds, and folds it."""
    with tempfile.TemporaryDirectory(prefix="gate-reduce-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {DOOR_PATH: COUNTED_DOORS})
        commit = commit_change(root, "notes.txt", "a change that removes one door\n", "Remove a door\n\nThe body.")
        candidate = gate.Candidate(head, commit, ("notes.txt",))
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = every_gate(work, root, tree)
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        every = tuple(item.name for item in gate.CONFIGURATIONS)
        checkers = sum(1 for item in gate.CONFIGURATIONS if gate.is_checked(item, "door-unit"))
        writes = tree / "build" / "writes.txt"
        written = writes.read_text(encoding="utf-8").splitlines() if writes.is_file() else []
        holds = verdict.is_accepted and verdict.configurations == every + every and written == [f"door-unit {checkers}"]
        label = (
            f"a landing that builds each configuration with no problem runs one write of each counted rule, with the "
            f"build of each configuration that checks it: the gate runs {verdict.configurations} and writes {written}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        expect(
            "the gate folds the lowered ledger into a new commit with the parents and the message of the commit, and "
            "the warm tree holds that commit",
            verdict.final not in ("", commit)
            and verdict.ledgers == (DOOR_PATH,)
            and git.show(root, verdict.final, DOOR_PATH) == COUNTED_DOORS.replace("| 2 |", "| 1 |").encode()
            and git.show(root, verdict.final, "notes.txt") == b"a change that removes one door\n"
            and git.parent(root, verdict.final) == head
            and git.message_of(root, verdict.final) == git.message_of(root, commit)
            and git.head(tree) == verdict.final,
        )
        expect(
            "after the fold, the tests run again on the new commit",
            "folded into the commit" in printed and "each configuration of the run runs again" in printed,
        )
        logs = planted.logs
        rounds = sorted(path.name for path in logs.glob(f"{gate.ALWAYS}*.test.log"))
        expect(
            f"the round after the fold writes its own logs, and the logs of the first round stay: {rounds}",
            rounds == [f"{gate.ALWAYS}{gate.AGAIN_MARK}.test.log", f"{gate.ALWAYS}.test.log"],
        )
        checks = (tree / "build" / "checks.txt").read_text(encoding="utf-8").splitlines()
        expect(
            f"the rule reconfigure-noop and the rule of the parse builds run with the first build of the run, and not "
            f"again after the fold: {checks}",
            sorted(checks) == [f"{PARSE_RULE} -", "reconfigure-noop -"],
        )


def child_commit(root: Path, parent: str, path: str, text: str) -> str:
    """Return a new commit of the planted repository with one parent and one changed file, and move no branch."""
    tree = git.run(root, "rev-parse", f"{parent}^{{tree}}").decode().strip()
    plain = git.commit_tree(root, tree, [parent], "Change the notes")
    return git.replaced_commit(root, plain, {path: text.encode("utf-8")})


def kept_vessel_cases(expect: testing.Expect) -> None:
    """Hold the vessel in the kept counts: a rule of the vessel in a round with no vessel build reads the kept counts
    of the vessel, and with no such file it gets no reduce, so a row that only a vessel unit gives keeps its value."""
    vessel = gate.VESSEL_CONFIGURATION
    if vessel is None:
        expect("the presets of the tree give the vessel configuration", False)
        return
    with tempfile.TemporaryDirectory(prefix="gate-kept-vessel-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        tree = work / "land" / gate.TREE
        store = work / "land"
        for configuration in [*gate.CONFIGURATIONS, vessel]:
            if configuration.name == gate.ALWAYS:
                continue
            folder = store / gate.KEPT_COUNTS / configuration.configuration_name
            folder.mkdir(parents=True)
            for rule in ("quarantine", "home"):
                (folder / f"{rule}.json").write_text("{}\n", encoding="utf-8")
            if configuration is not vessel:
                (folder / gate.COUNTS_COMMIT).write_text(f"{head}\n", encoding="utf-8")
        built = {gate.ALWAYS}
        words, reason = gate.kept_reduce_words(root, tree, store, "quarantine", built, head, None, vessel)
        expect(
            f"with no kept counts of the vessel of a landed commit, a rule of the vessel gets no reduce in a round that "
            f"did not build the vessel, so a row that only a vessel unit gives keeps its value: {reason}",
            words == [] and "did not build the vessel" in reason,
        )
        vessel_folder = store / gate.KEPT_COUNTS / vessel.configuration_name
        (vessel_folder / gate.COUNTS_COMMIT).write_text(f"{head}\n", encoding="utf-8")
        words, reason = gate.kept_reduce_words(root, tree, store, "quarantine", built, head, None, vessel)
        expect(
            "with kept counts of the vessel, the reduce of a rule of the vessel reads them",
            reason == "" and str(vessel_folder / "quarantine.json") in words,
        )
        words, _ = gate.kept_reduce_words(root, tree, store, "quarantine", built, head, vessel, vessel)
        expect(
            "a round that built the vessel reads the vessel targets in its build, and not the kept counts",
            str(gate.build_directory(tree, vessel)) in words
            and "--target" in words
            and str(vessel_folder / "quarantine.json") not in words,
        )
        words, reason = gate.kept_reduce_words(root, tree, store, "home", built, head, None, vessel)
        expect(
            "a rule that the vessel step does not check reads no counts of the vessel",
            reason == "" and str(vessel_folder / "home.json") not in words,
        )


def kept_cases(expect: testing.Expect) -> None:
    """Hold the kept counts: a landing keeps the counts of the reduce, and a later round of one configuration reads
    them in place of the builds that it did not build."""
    with tempfile.TemporaryDirectory(prefix="gate-kept-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {DOOR_PATH: COUNTED_DOORS})
        commit = commit_change(root, "notes.txt", "a change that removes one door\n", "Remove a door\n\nThe body.")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = every_gate(work, root, tree)
        checkers = [item for item in gate.CONFIGURATIONS if gate.is_checked(item, "door-unit")]
        tested = [tree / item.build for item in checkers if not item.is_parse]
        for build in tested:
            (build / counts_file.CHECKED_FOLDER).mkdir()
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, ("notes.txt",)), False))
        checked = [(build / "checked.txt").read_text(encoding="utf-8").splitlines() for build in tested]
        expect(
            f"the gate removes the counts of an earlier check before the tests of each build, and the reduce takes the "
            f"counts that these tests wrote: {checked}",
            len(tested) > 1 and all(lines[:2] == ["test False", "write True True"] for lines in checked),
        )
        staged = sorted(path.parent.name for path in (planted.logs / gate.RUN_COUNTS).glob("*/door-unit.json"))
        holds = verdict.is_accepted and staged == sorted(item.configuration_name for item in checkers)
        label = (
            f"the reduce of a round that builds each configuration writes the counts of each build into the logs of "
            f"the run: {staged}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        final = verdict.final
        gate.keep_counts(root, planted.work, planted.logs, final)
        kept = planted.work / gate.KEPT_COUNTS
        commits = {gate.kept_commit(kept / item.configuration_name) for item in checkers}
        expect(
            f"a landing keeps the folder of each configuration with the landed commit: {sorted(commits)}",
            commits == {final}
            and all((kept / item.configuration_name / "door-unit.json").is_file() for item in checkers),
        )
        folded = {f"{gate.LEDGER_PREFIX}door-unit.txt": b"a new row\n", "test/metrics/2026-12/01/run.sqlite": b"times"}
        landed = git.replaced_commit(root, final, {**folded, next(iter(gate.BUILT_FILES)): b"a new list\n"})
        stranger = git.replaced_commit(root, final, {**folded, "notes.txt": b"other notes\n"})
        expect(
            "the commit that a bench measured has the code of the landed one when only files of the gate changed",
            landed != final and gate.has_same_code(root, final, landed) and gate.has_same_code(root, final, final),
        )
        expect(
            "a commit with a different file, and one that the repository lacks, have other code",
            not gate.has_same_code(root, stranger, landed) and not gate.has_same_code(root, "0" * 40, landed),
        )
        gate.keep_counts(root, planted.work, planted.logs, head)
        expect(
            "a landing of a commit that is not in the history of the kept commit keeps no folder: a different lane "
            "landed after it",
            {gate.kept_commit(kept / item.configuration_name) for item in checkers} == {final},
        )

        second = child_commit(root, final, "notes.txt", "a second change of the notes\n")
        planted = planted_gate(work, root, tree, "clean")
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(final, second, ("notes.txt",)), False))
        writes = (tree / "build" / "writes.txt").read_text(encoding="utf-8").splitlines()
        holds = (
            verdict.is_accepted
            and verdict.configurations == ("default",)
            and writes[-1:] == [f"door-unit 1 counts {len(checkers) - 1}"]
        )
        label = (
            f"a round that builds one configuration reduces over its build and the kept counts of each other "
            f"configuration: the last write is {writes[-1:]}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)

        rerun = child_commit(root, final, "notes.txt", "a change with a flaky test\n")
        planted = planted_gate(work, root, tree, "flaky")
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(final, rerun, ("notes.txt",)), False))
        lines = (tree / "build" / "checked.txt").read_text(encoding="utf-8").splitlines()
        holds = verdict.is_accepted and bool(verdict.flaky) and lines[-1:] == ["write True False"]
        label = (
            f"after a test that ran again alone, the reduce finds no checked counts and reads the build: {lines[-1:]}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        writes = (tree / "build" / "writes.txt").read_text(encoding="utf-8").splitlines()

        other = next(item for item in checkers if item.name != "default")
        (kept / other.configuration_name / gate.COUNTS_COMMIT).write_text(f"{second}\n", encoding="ascii")
        third = child_commit(root, final, "notes.txt", "a third change of the notes\n")
        planted = planted_gate(work, root, tree, "clean")
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(final, third, ("notes.txt",)), False))
        after = (tree / "build" / "writes.txt").read_text(encoding="utf-8").splitlines()
        holds = (
            verdict.is_accepted
            and after == writes
            and f"lowers no row of door-unit: the round did not build {other.name}" in printed
        )
        label = (
            "a kept folder of a commit that is not in the history of the base gives no reduce of the rule, and the "
            "gate says so"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def written_cases(expect: testing.Expect) -> None:
    """Hold the written rows and the failed reduce: the write of a ledger that the change writes gets the base
    ledger, and each write that exits with an error rejects the commit with no fold."""
    with tempfile.TemporaryDirectory(prefix="gate-written-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {DOOR_PATH: COUNTED_DOORS})
        ghost_row = "src/ghost.cpp | header-door | 1 | ghost.h | a planted row\n"
        commit = commit_change(root, DOOR_PATH, COUNTED_DOORS + ghost_row, "Add a door row\n\nThe body.")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = every_gate(work, root, tree)
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, (DOOR_PATH,)), False))
        written_file = tree / "build" / "written.txt"
        written = written_file.read_text(encoding="utf-8").splitlines() if written_file.is_file() else []
        holds = verdict.is_accepted and written == ["door-unit True"]
        label = (
            f"the write of a ledger that the change writes gets the ledger of the base with --written-since: {written}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)

        planted = every_gate(work, root, tree, {"build": "ghost"})
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, (DOOR_PATH,)), False))
        holds = (
            not verdict.is_accepted
            and any("the reduce of door-unit refuses a row that the change writes" in item for item in verdict.problems)
            and not verdict.ledgers
            and verdict.final in ("", commit)
        )
        label = f"a refusal of the write rejects the commit, and the gate folds no ledger: {verdict.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)

        noted = commit_change(root, "notes.txt", "a change of no ledger\n", "Correct a region\n\nThe body.")
        planted = every_gate(work, root, tree, {"build": "dead-name"})
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(commit, noted, ("notes.txt",)), False))
        holds = (
            not verdict.is_accepted
            and any(
                "the reduce of door-unit fails" in item and "a region names a kind" in item for item in verdict.problems
            )
            and "the reduce of door-unit exits 1" in printed
            and not verdict.ledgers
        )
        label = (
            f"a reduce that exits with an error rejects the commit, writes a line into the log and gives the last line "
            f"of its output, also when the change does not write the ledger: {verdict.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)

        planted = every_gate(work, root, tree, {"build": "kept-name"})
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(commit, noted, ("notes.txt",)), False))
        holds = verdict.is_accepted and "loop land: a planted name stays" in printed
        label = "the gate prints each line of a reduce that starts with the word of a note, and it accepts the commit"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def partial_cases(expect: testing.Expect) -> None:
    """Hold the reduce of a landing that builds only some configurations: the gate and its legs write no ledger."""
    with tempfile.TemporaryDirectory(prefix="gate-partial-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {DOOR_PATH: COUNTED_DOORS})
        commit = commit_change(root, "notes.txt", "a change that removes one door\n", "Remove a door\n\nThe body.")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "clean")
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, ("notes.txt",)), False))
        holds = (
            verdict.is_accepted
            and verdict.configurations == ("default",)
            and verdict.final == commit
            and not verdict.ledgers
            and not (tree / "build" / "writes.txt").is_file()
            and "lowers no row" in printed
        )
        label = (
            f"a landing that builds only some configurations lowers no row, and the gate keeps the commit: the gate "
            f"runs {verdict.configurations} and folds {verdict.ledgers}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        reads = "format 1\nrule home\ninclude/old.h | open-read | 2 | a::trait_v | -\n"
        moved = commit_change(root, HOME_LEDGER, reads, "Count two open reads")
        divided = commit_change(root, "notes.txt", "a change that divides include/old.h\n", "Divide a header")
        planted = every_gate(work, root, tree, {"build": "moves"})
        verdict, printed = testing.captured(
            lambda: planted.check(gate.Candidate(moved, divided, ("notes.txt",)), False)
        )
        holds = (
            not verdict.is_accepted
            and any("red alone too: test_ledger" in problem for problem in verdict.problems)
            and not verdict.ledgers
            and not (tree / "build" / "writes.txt").is_file()
        )
        label = (
            f"a commit whose suite is red on a moved row is a refusal, because a leg writes no ledger: the change "
            f"writes the raise before the landing.  The gate gives {verdict.problems[:1]} and folds {verdict.ledgers}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def counted_cases(expect: testing.Expect) -> None:
    """Hold the counted rules, the words of the reduce of a counted rule, and is_each_built() (the reduce)."""
    with tempfile.TemporaryDirectory(prefix="gate-counted-") as work_text:
        root = Path(work_text)
        files = {
            rule_registry.REGISTRY_PATH: COUNTED_REGISTRY,
            DOOR_PATH: COUNTED_DOORS,
            HOME_LEDGER: "format 1\nrule home\ninclude/old.h | open-read | 2 | a::trait_v | -\n",
            "utils/ledgers/mint.txt": "format 1\nrule mint\ninclude/a.h | mint | admit | a::mint_a | a hatch\n",
            "utils/ledgers/padded-list.txt": "format 1\nrule padded-list\n",
            "utils/ledgers/erased-brand.txt": "format 1\nrule erased-brand\nc.h | - | 1 | z | -\n",
        }
        for name, text in files.items():
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text(text, encoding="utf-8")
        counted = gate.counted_rules(root)
        expect(
            f"a rule of the engine plugin or elf with the policy count or admit and a ledger with a row is counted, and "
            f"a ledger with no row and a rule of a different engine are not: {counted}",
            counted == ("door-unit", "home", "mint"),
        )
    tree = Path("/planted/tree")
    every = [str(gate.build_directory(tree, item)) for item in gate.CONFIGURATIONS]
    objects = [str(gate.build_directory(tree, item)) for item in gate.CONFIGURATIONS if not item.is_parse]
    expect(
        "the reduce of a rule that a parse configuration checks gets the build of each configuration, and the reduce "
        "of a different rule gets the build of each configuration of objects",
        gate.reduce_words(tree, "door-unit")
        == ["write", "--rule", "door-unit", *(word for build in every for word in ("--build-dir", build))]
        and gate.reduce_words(tree, "home")
        == ["write", "--rule", "home", *(word for build in objects for word in ("--build-dir", build))]
        and len(objects) < len(every),
    )
    read_names = {
        gate.build_directory(tree, item): SimpleNamespace(name=item.configuration_name) for item in gate.CONFIGURATIONS
    }
    with mock.patch.object(build_config, "read_configuration", side_effect=read_names.__getitem__):
        alone = [Path(build) for build in objects]
        taken = {rule: not write.reduce_refusal(rule, paths.REPO_ROOT, alone) for rule in ("owners", "quarantine")}
        short = write.reduce_refusal("owners", paths.REPO_ROOT, alone[1:])
        whole = write.reduce_refusal("owners", paths.REPO_ROOT, [Path(build) for build in every])
    expect(
        f"a write of a rule of LATE_PARSE_RULES takes the builds of objects alone or each build, but no smaller set, "
        f"and a write of a different rule of a parse build takes only each build: {taken}, {short[:60]!r}, {whole!r}",
        taken == {"owners": True, "quarantine": False} and short != "" and whole == "",
    )
    vessel = gate.VESSEL_CONFIGURATION
    if vessel is None:
        expect("this tree gives the preset vessel", False)
    else:
        vessel_words = ["--build-dir", str(gate.build_directory(tree, vessel)), "--target", "crucible_vessel"]
        vessel_words += ["--target", "crucible_dispatch", "--target", "crucible_vessel_tests"]
        vessel_words += ["--target", "crucible_vessel_modules"]
        plain = gate.reduce_words(tree, "quarantine")
        expect(
            "the reduce of a rule of the vessel reads the objects of the vessel targets in the vessel build when the "
            "round built the vessel, and a different rule and a round with no vessel build add no word",
            gate.reduce_words(tree, "quarantine", vessel) == [*plain, *vessel_words]
            and gate.reduce_words(tree, "home", vessel) == gate.reduce_words(tree, "home")
            and not any(word == "--target" for word in plain),
        )
        clean = gate.Outcome(vessel.name, (), (), 1.0, False)
        red = gate.Outcome(vessel.name, ("vessel: a red test",), (), 1.0, False)
        stopped = gate.Outcome(vessel.name, (), (), 1.0, True)
        expect(
            "the reduce takes the vessel build only after a run of the vessel with no problem and no stop",
            gate.built_vessel(vessel, [clean]) == vessel
            and gate.built_vessel(vessel, [red]) is None
            and gate.built_vessel(vessel, [stopped]) is None
            and gate.built_vessel(vessel, []) is None
            and gate.built_vessel(None, [clean]) is None,
        )
    built = [gate.Outcome(item.name, (), (), 1.0, False) for item in gate.CONFIGURATIONS]
    first = built[0].name
    expect(
        "a round builds each configuration when each configuration ends with no problem, and not when one "
        "configuration is missing, stopped or red",
        gate.is_each_built(built)
        and not gate.is_each_built(built[1:])
        and not gate.is_each_built([*built[1:], gate.Outcome(first, (), (), 1.0, True)])
        and not gate.is_each_built([*built[1:], gate.Outcome(first, ("a problem",), (), 1.0, False)]),
    )


def reduce_parse_cases(expect: testing.Expect) -> None:
    """Hold the reduce with the parse configurations: a folded ledger that makes their check red rejects the commit."""
    with tempfile.TemporaryDirectory(prefix="gate-reduce-parse-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {DOOR_PATH: COUNTED_DOORS})
        commit = commit_change(root, "notes.txt", "a change that removes one door\n", "Remove a door")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        names = tuple(item.name for item in gate.CONFIGURATIONS if item.is_parse)
        every = tuple(item.name for item in gate.CONFIGURATIONS)
        planted = every_gate(work, root, tree, {gate.BY_NAME[names[0]].build: "parse-falls"})
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, ("notes.txt",)), False))
        holds = (
            not verdict.is_accepted
            and verdict.configurations[: len(every)] == every
            and names[0] in verdict.configurations[len(every) :]
            and all(problem.startswith(f"{names[0]}: the rule ") for problem in verdict.problems)
            and verdict.focus == (gate.Focus(names[0]),)
        )
        label = (
            f"after the fold, a parse configuration checks again, and a folded ledger that makes its check red rejects "
            f"the commit, with the focus of that configuration: the gate runs {verdict.configurations} and gives "
            f"{verdict.problems[:1]}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def plant_test_record(build: Path, name: str) -> None:
    """Write the record of a test with 2.5 s of CPU time and 3 MB, as the launcher of the test does."""
    cost = {"cpu_s": 2.5, "user_s": 2, "system_s": 0.5, "wall_s": 1.4, "peak_rss_kb": 3072, "load": 1, "end": 1}
    record = Path(cost_record.test_record_file(build, name))
    record.parent.mkdir(parents=True, exist_ok=True)
    ended = {"format": 1, "step": "test", "result": "passed", "test": name, "command": "a", "exit": 0}
    record.write_text(json.dumps({**ended, "cost": cost}), encoding="utf-8")


def calls_of(build: Path) -> list[str]:
    """Return the first words of each call of the planted master loop in a build, from calls.txt, and remove the file."""
    calls = build / "calls.txt"
    found = calls.read_text(encoding="utf-8").splitlines() if calls.is_file() else []
    calls.unlink(missing_ok=True)
    return found


def bound_cases(expect: testing.Expect) -> None:
    """Hold the bound of the leases: the run of default writes the built files while each place of the bound is held.

    Each other run waits for the built files inside its lease, so the run of default takes no place of the bound.  The
    case holds each place, as the runs that wait hold them, until the run of default wrote the built files.  Then it
    frees one place, and the other runs end.  A run of default that waits for a place writes no file, and the case fails
    at the bound for a hang of the wait (assay.core.testing).  It then frees each place, so that no run stays.
    """
    import contextlib
    import io
    import threading

    with tempfile.TemporaryDirectory(prefix="gate-bound-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {INVENTORY: STALE_INVENTORY})
        commit = commit_change(root, "notes.txt", "a change with a merged inventory\n", "Add a fixture\n\nThe body.")
        candidate = gate.Candidate(head, commit, (INVENTORY, "notes.txt"), built=(INVENTORY,))
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        places = len(gate.CONFIGURATIONS)
        bound = threading.BoundedSemaphore(places)
        planted = replace(every_gate(work, root, tree), parallel=bound, is_gate_lease=False)
        (tree / "build" / "inventory.txt").write_text(BUILT_INVENTORY, encoding="utf-8")
        verdicts: list[gate.Verdict] = []
        for _ in range(places):
            bound.acquire()
        checking = threading.Thread(target=lambda: verdicts.append(planted.check(candidate, False)), daemon=True)
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            checking.start()
            calls = tree / "build" / "calls.txt"
            is_written = testing.wait_for_step(
                lambda: calls.is_file() and "derive mint-inventory" in calls.read_text(encoding="utf-8"),
                checking.is_alive,
            )
            bound.release(1 if is_written else places)
            checking.join(testing.HANG_LIMIT_S)
        state = (
            f"written {is_written}, ended {not checking.is_alive()}, verdicts "
            f"{[verdict.is_accepted for verdict in verdicts]}"
        )
        expect(
            "with each place of the bound held, the run of default writes the built files, and after the place is free "
            f"each other run ends and the gate accepts the commit: {state}",
            is_written and not checking.is_alive() and len(verdicts) == 1 and verdicts[0].is_accepted,
        )


def built_targets(build: Path) -> list[str]:
    """Return the targets of each call of the planted cmake in a build, from cmake.txt, or no target with no call.

    A stop can end the run of a configuration before its build, so a build with no cmake.txt makes its case fail with the
    output of the gate, and not with an error of the test.
    """
    record = build / "cmake.txt"
    return record.read_text(encoding="utf-8").splitlines() if record.is_file() else []


def built_cases(expect: testing.Expect) -> None:
    """Hold the built files: the gate writes a merged generated file from the build of default before the suite."""
    with tempfile.TemporaryDirectory(prefix="gate-built-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {INVENTORY: STALE_INVENTORY, DOOR_PATH: COUNTED_DOORS})
        commit = commit_change(root, "notes.txt", "a change with a merged inventory\n", "Add a fixture\n\nThe body.")
        folds: list[str] = []
        candidate = gate.Candidate(head, commit, (INVENTORY, "notes.txt"), built=(INVENTORY,), on_fold=folds.append)
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "clean")
        build = tree / "build"
        (build / "inventory.txt").write_text(BUILT_INVENTORY, encoding="utf-8")
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        expect(
            f"the gate gives the commit of the fold of the built files to the candidate before the tests: {folds}",
            folds == [verdict.final],
        )
        calls = calls_of(build)
        builds = built_targets(build)
        holds = (
            verdict.is_accepted
            and verdict.built == (INVENTORY,)
            and calls == ["derive mint-inventory --write", "test"]
            and builds
            == [
                "--target build.ninja",
                f"--target {gate.STAMPS_TARGET}",
                f"--target all {gate.ALONE_TARGET}",
                f"--target {gate.ALONE_TARGET}",
            ]
        )
        label = (
            f"the run of default builds build.ninja for the touched tests, then the fact files alone and the target "
            f"all with no -j, writes the merged inventory, and then runs the suite, which judges the written "
            f"inventory: the calls {calls} and the builds {builds}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        note = f"The gate wrote {INVENTORY} from the build of the composed tree."
        expect(
            "the gate folds the written inventory into a new commit with the parents of the commit, the message of the "
            "commit tells that the gate wrote the inventory, the warm tree holds that commit, and a line tells it",
            verdict.final not in ("", commit)
            and git.show(root, verdict.final, INVENTORY) == BUILT_INVENTORY.encode()
            and git.show(root, verdict.final, "notes.txt") == b"a change with a merged inventory\n"
            and git.parent(root, verdict.final) == head
            and git.message_of(root, verdict.final) == f"{git.message_of(root, commit).rstrip()}\n\n{note}\n"
            and git.head(tree) == verdict.final
            and f"the gate wrote {INVENTORY} from the build of default" in printed,
        )
        every = every_gate(work, root, tree)
        verdict, printed = testing.captured(lambda: every.check(candidate, False))
        calls_of(build)
        holds = (
            verdict.is_accepted
            and verdict.built == (INVENTORY,)
            and verdict.ledgers == (DOOR_PATH,)
            and git.show(root, verdict.final, INVENTORY) == BUILT_INVENTORY.encode()
            and git.show(root, verdict.final, DOOR_PATH) == COUNTED_DOORS.replace("| 2 |", "| 1 |").encode()
            and git.message_of(root, verdict.final).count(note) == 1
        )
        label = (
            f"with the reduce, the last commit holds the written inventory and the lowered ledger, and its message "
            f"names the write one time: the gate writes {verdict.built} and folds {verdict.ledgers}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        unwritten = planted_gate(work, root, tree, "unwritten")
        verdict, printed = testing.captured(lambda: unwritten.check(candidate, False))
        calls = calls_of(build)
        holds = (
            not verdict.is_accepted
            and verdict.problems[:1] != ()
            and verdict.problems[0].startswith(f"default: the gate cannot write {INVENTORY}")
            and verdict.focus == (gate.Focus("default"),)
            and not verdict.built
            and calls == ["derive mint-inventory --write"]
        )
        label = (
            f"a write that gives an error rejects the commit with the focus of default, and the suite does not run: "
            f"the gate gives {verdict.problems} after the calls {calls}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        lonely = planted_gate(work, root, tree, "headers")
        verdict, printed = testing.captured(lambda: lonely.check(candidate, False))
        calls, builds = calls_of(build), built_targets(build)
        holds = (
            not verdict.is_accepted
            and len(verdict.problems) == 1
            and verdict.problems[0].startswith("default: a header does not compile alone")
            and calls == []
            and builds[-3:] == [f"--target all {gate.ALONE_TARGET}", "", f"--target {gate.ALONE_TARGET}"]
        )
        label = (
            f"a header that does not compile alone rejects the commit before the write and the suite, and its problem "
            f"names the header target and not the build: the gate gives {verdict.problems} after the builds {builds}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        stale = commit_change(root, INVENTORY, "| mint_a | HS14: 3 |\n", "Change the inventory by hand")
        clean = planted_gate(work, root, tree, "clean")
        verdict, printed = testing.captured(lambda: clean.check(gate.Candidate(commit, stale, (INVENTORY,)), False))
        calls = calls_of(build)
        holds = (
            verdict.is_accepted
            and verdict.built == (INVENTORY,)
            and git.show(root, verdict.final, INVENTORY) == BUILT_INVENTORY.encode()
            and calls == ["derive mint-inventory --write", "test"]
        )
        label = (
            f"a hand change of the inventory is a change that can change it, so the gate writes the bytes of the build "
            f"in its place: the calls {calls} and the gate writes {verdict.built}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        notes = commit_change(root, "notes.txt", "a change that no built file reads\n", "Change the notes")
        verdict, printed = testing.captured(lambda: clean.check(gate.Candidate(stale, notes, ("notes.txt",)), False))
        calls = calls_of(build)
        holds = (
            not verdict.is_accepted
            and any("red alone too: test_built" in problem for problem in verdict.problems)
            and not verdict.built
            and calls == ["test"]
        )
        label = (
            f"a change that can change no built file gets no write, and the suite rejects an inventory that the build "
            f"does not give: the calls {calls} and the problems {verdict.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (build / "inventory.txt").write_text(STALE_INVENTORY, encoding="utf-8")
        verdict, printed = testing.captured(lambda: clean.check(candidate, False))
        holds = verdict.is_accepted and verdict.final == commit and not verdict.built
        label = (
            f"when the build gives the bytes of the commit, the gate folds nothing and keeps the commit: the gate "
            f"writes {verdict.built}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        try:
            clean.check(replace(candidate, built=("misc/other.md",)), False)
            refusal = ""
        except gate.GateError as problem:
            refusal = str(problem)
        expect(
            f"a candidate that names a file that no row of BUILT_FILES gives is an error of the gate: {refusal}",
            "misc/other.md" in refusal,
        )


def built_fixture_cases(expect: testing.Expect) -> None:
    """Hold the built files for a change that adds a fixture and holds no inventory: the selection and the wait.

    The run of default writes the inventory after its build, and the planted derive waits for the build of each other
    configuration.
    Each configuration of objects runs the planted test of the rule derived-files after the fold.
    """
    expect(
        "a change of a header, of a fixture, of the ledger of the rule mint or of a module of the deriver can change "
        "the inventory, and a change of a source file, of a different test or of the notes cannot",
        gate.built_selection(paths.REPO_ROOT, ["include/fixy/Core.h"]) == (INVENTORY,)
        and gate.built_selection(paths.REPO_ROOT, ["test/foundation/neg/mint_refused.cpp"]) == (INVENTORY,)
        and gate.built_selection(paths.REPO_ROOT, ["utils/ledgers/mint.txt"]) == (INVENTORY,)
        and gate.built_selection(paths.REPO_ROOT, ["utils/assay/guard/engines/plugin/declarations.py"]) == (INVENTORY,)
        and gate.built_selection(paths.REPO_ROOT, ["src/fixy/Arena.cpp", "test/test_arena.cpp", "notes.txt"]) == (),
    )
    with tempfile.TemporaryDirectory(prefix="gate-fixture-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {INVENTORY: STALE_INVENTORY})
        fixture = "test/fixy/neg/mint_a_refused.cpp"
        commit = commit_change(root, fixture, "int refused = mint_a();\n", "Add a fixture of mint_a")
        candidate = gate.Candidate(head, commit, (fixture,))
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "overlap", SELECTED_BUILDS)
        objects = ["build", *SELECTED_BUILDS]
        for name in objects:
            (tree / name / "inventory.txt").write_text(BUILT_INVENTORY, encoding="utf-8")
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        calls = {name: calls_of(tree / name) for name in objects}
        builds = {name: built_targets(tree / name) for name in objects}
        waited = tree / "build" / "waited.txt"
        waited_s = waited.read_text(encoding="utf-8") if waited.is_file() else "-"
        holds = (
            verdict.is_accepted
            and verdict.built == (INVENTORY,)
            and git.show(root, verdict.final, INVENTORY) == BUILT_INVENTORY.encode()
            and git.parent(root, verdict.final) == head
            and calls["build"] == ["derive mint-inventory --write", "test"]
            and all(calls[name] == ["test"] for name in SELECTED_BUILDS)
            and builds["build"]
            == [
                f"--target {gate.STAMPS_TARGET}",
                f"--target all {gate.ALONE_TARGET}",
                f"--target {gate.ALONE_TARGET}",
            ]
            and all(builds[name] == [f"--target {gate.STAMPS_TARGET}", ""] for name in SELECTED_BUILDS)
        )
        label = (
            f"a change that adds a fixture and holds no inventory gets the inventory from the build of default.  Each "
            f"other configuration builds while default builds and writes, and it runs its suite after the fold, so the "
            f"planted test of the rule derived-files is green in each one: the gate writes {verdict.built}, with the "
            f"calls {calls} and the builds {builds}"
        )
        failed = f"{label}.  The write waited {waited_s} s for the other builds.  The output of the gate:\n{printed}"
        expect(label if holds else failed, holds)
        focused = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
        alone = replace(candidate, focus=(gate.Focus("release", ("test_built",)),))
        verdict, printed = testing.captured(lambda: focused.check(alone, False))
        calls = {name: calls_of(tree / name) for name in ("build", "build-release")}
        holds = (
            verdict.is_accepted
            and verdict.built == (INVENTORY,)
            and verdict.configurations == ("release",)
            and calls == {"build": ["derive mint-inventory --write"], "build-release": ["test"]}
        )
        label = (
            f"a focus with no run of default writes the inventory before each configuration, so the request that runs "
            f"alone gets the inventory too: the gate runs {verdict.configurations}, writes {verdict.built} and calls "
            f"{calls}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        base = gate.Candidate(commit, commit, (fixture,), focus=(gate.Focus("release", ("test_passes",)),))
        verdict, printed = testing.captured(lambda: focused.check(base, False))
        calls = {name: calls_of(tree / name) for name in ("build", "build-release")}
        holds = verdict.final == commit and not verdict.built and calls == {"build": [], "build-release": ["test"]}
        label = f"the run of the base writes no built file: the gate writes {verdict.built} and calls {calls}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        broken = planted_gate(work, root, tree, "build", OTHER_BUILDS)
        verdict, printed = testing.captured(lambda: broken.check(candidate, False))
        base = gate.Candidate(head, head, (fixture,), focus=verdict.focus)
        base_verdict, base_printed = testing.captured(lambda: broken.check(base, True))
        calls_of(tree / "build")

        def shown(item: gate.Verdict) -> set[str]:
            """Return the problems of a verdict with a mark in place of the directory of its logs."""
            return {problem.replace(item.logs, "LOGS") for problem in item.problems}

        holds = (
            not verdict.is_accepted
            and verdict.focus == (gate.Focus(gate.ALWAYS),)
            and not base_verdict.is_accepted
            and shown(verdict) == shown(base_verdict)
        )
        label = (
            f"a build error of default before the write of a built file gives the problem of a build error of `loop "
            f"test`, so the run of the base, which writes no built file, gives the same problem: {verdict.problems} "
            f"and {base_verdict.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}\n{base_printed}", holds)
    built_touch_cases(expect)


def built_touch_cases(expect: testing.Expect) -> None:
    """Hold the touched tests of a change with no compiled file that can change a built file (the built files).

    The planted rule plan-check has the inventory in its scope, as the rule derived-files has.  A change of the ledger
    of the rule mint touches no input of it, but the written inventory does.
    """
    with tempfile.TemporaryDirectory(prefix="gate-touch-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        registry = REGISTRY.replace(
            "plan-check engine=meta scope=builddir", f"plan-check engine=meta scope=builddir,{INVENTORY}"
        )
        head = planted_repository(root, {INVENTORY: STALE_INVENTORY, rule_registry.REGISTRY_PATH: registry})
        ledger = "utils/ledgers/mint.txt"
        commit = commit_change(root, ledger, "format 1\nrule mint\n", "Change the ledger of the rule mint")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
        (tree / "build" / "inventory.txt").write_text(BUILT_INVENTORY, encoding="utf-8")
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, (ledger,)), False))
        only = planted.logs / gate.log_name(gate.BY_NAME["release-v3"], "only.txt")
        named = only.read_text(encoding="utf-8").split() if only.is_file() else []
        holds = verdict.is_accepted and verdict.built == (INVENTORY,) and named == [BUILD_RULE_TEST]
        label = (
            f"a change of the ledger of the rule mint writes the inventory, and each other configuration runs the "
            f"tests that read the written inventory: the gate writes {verdict.built}, and release-v3 runs {named}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


# The ledger and the path of the ledger of the rule owners of the cases of the ratchet rows.  The module of the rule
# owners of this tree gives its refused kinds, such as lifetime-start.
OWNERS_PATH = "utils/ledgers/owners.txt"
OWNERS_LEDGER = "format 1\nrule owners\nsrc/old.cpp | door-use | 1 | a: z | a reviewed use\n"


def ratchet_cases(expect: testing.Expect) -> None:
    """Hold the ratchet rows: a red test of the plugin rules gives the rows of the build, and a different one gives none."""
    with tempfile.TemporaryDirectory(prefix="gate-ratchet-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        ledgers = {DOOR_PATH: COUNTED_DOORS, OWNERS_PATH: OWNERS_LEDGER}
        head = planted_repository(root, ledgers)
        commit = commit_change(root, "src/a.cpp", "int a;\n", "Add a use of a door")
        candidate = gate.Candidate(head, commit, ("src/a.cpp",))
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "plugin", OTHER_BUILDS)
        (tree / "build" / "red.txt").write_text(f"{gate.PLUGIN_TEST}\n", encoding="utf-8")
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        writes = tree / "build" / "writes.txt"
        written = sorted(writes.read_text(encoding="utf-8").splitlines()) if writes.is_file() else []
        reason = gate.ROW_REASON
        head_line = (
            "loop land: default: the build gives these rows of {path}.  Put each row in the ledger of the change, and "
            f"write the reason of a new row in place of {reason}.  The rows come from one build, and a different "
            "configuration can give a higher count:"
        )
        rows = (
            head_line.format(path=DOOR_PATH),
            f"  src/new.cpp | header-door | 1 | new.h | {reason}",
            head_line.format(path=OWNERS_PATH),
            f"  src/a.cpp | door-use | 1 | a: b | {reason}",
            (
                f"loop land: default: no row of {OWNERS_PATH} admits a finding of the kind lifetime-start, so correct "
                f"the code: src/a.cpp | lifetime-start | 1 | a: c | {reason}"
            ),
        )
        held = {path: (tree / path).read_text(encoding="utf-8") for path in ledgers}
        holds = (
            not verdict.is_accepted
            and any(f"red alone too: {gate.PLUGIN_TEST}" in problem for problem in verdict.problems)
            and verdict.rows == rows
            and written == [f"door-unit 1 admit {reason}", f"owners 1 admit {reason}"]
            and held == ledgers
            and not any((tree / name / "writes.txt").is_file() for name in OTHER_BUILDS)
        )
        label = (
            f"a red test of the plugin rules gives the rows that the build of its configuration gives for each counted "
            f"plugin rule, with no row of a refused kind, and the ledgers of the warm tree keep the bytes of the commit: "
            f"the writes {written} and the rows {verdict.rows}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        planted_error = RuntimeError("a planted error of the rows")
        with mock.patch.object(gate.Step, "ratchet_rows", side_effect=planted_error):
            verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        holds = (
            not verdict.is_accepted
            and any(f"red alone too: {gate.PLUGIN_TEST}" in problem for problem in verdict.problems)
            and verdict.rows == ()
            and f"the gate cannot give the rows of the ratchet ledgers: {planted_error}" in printed
        )
        label = f"an error of the rows gives one line and no row, and the problems stay: {verdict.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (tree / "build" / "red.txt").unlink()
        writes.unlink(missing_ok=True)
        broken = planted_gate(work, root, tree, "broken", OTHER_BUILDS)
        verdict, printed = testing.captured(lambda: broken.check(candidate, False))
        holds = not verdict.is_accepted and verdict.rows == () and not writes.is_file()
        label = f"a different red test gives no row and no write: the rows {verdict.rows}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


BUDGET_PATH = "utils/ledgers/object-size.txt"
BUDGET_LEDGER = "format 1\nrule object-size\ninclude/a.h | - | 3.1 | - | a kept header\n"
BUDGET_REASON = "the owner decision of 2026-11-15: the header grows with a new door"


def budget_cases(expect: testing.Expect) -> None:
    """Hold the raise of a budget: a crossed row of object-size rises with the reason, and a different problem stays.

    With no budget reason, the crossed row refuses the commit.  With a budget reason, the gate writes the row with the
    reason, folds it into the commit, runs the round again with the checks of the red configuration, and gives the line
    of the raise.  A run of a focus accepts the crossed row of a commit with a reason and writes nothing.  A red test of a
    rule of correctness next to the crossed row refuses the commit with the reason too.
    """
    with tempfile.TemporaryDirectory(prefix="gate-budget-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {BUDGET_PATH: BUDGET_LEDGER})
        commit = commit_change(root, "src/a.cpp", "int a;\n", "Grow a header")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "budget", OTHER_BUILDS)
        build = tree / "build"
        (build / "red.txt").write_text("guard_object_size\n", encoding="utf-8")
        finding = f"{tree}/include/a.h:0: error: [object-size] include/a.h includes 3.3 MB, above its row\n"
        (build / "guard_object_size.out").write_text(finding, encoding="utf-8")
        plain = gate.Candidate(head, commit, ("src/a.cpp",))
        verdict, printed = testing.captured(lambda: planted.check(plain, False))
        holds = (
            not verdict.is_accepted
            and any("red alone too: guard_object_size" in problem for problem in verdict.problems)
            and verdict.raised == ()
            and git.show(root, verdict.final, BUDGET_PATH) == BUDGET_LEDGER.encode()
        )
        label = f"with no budget reason, a crossed row of object-size refuses the commit: {verdict.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        reasoned = replace(plain, budget_reason=BUDGET_REASON)
        focus = (gate.Focus("default", ("guard_object_size",)),)
        for each, is_accepted in ((plain, False), (reasoned, True)):
            focused = replace(each, focus=focus)
            verdict, printed = testing.captured(functools.partial(planted.check, focused, True))
            holds = (
                verdict.is_accepted == is_accepted
                and verdict.raised == ()
                and verdict.ledgers == ()
                and ("the full run of the accepted part raises the row of" in printed) == is_accepted
                and (tree / BUDGET_PATH).read_text(encoding="utf-8") == BUDGET_LEDGER
            )
            label = (
                f"a run of a focus writes no ledger, and a crossed row is a problem only with no budget reason: "
                f"{verdict.problems}"
            )
            expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        checks = build / "checks.txt"
        checks.unlink(missing_ok=True)
        verdict, printed = testing.captured(lambda: planted.check(reasoned, False))
        line = f"{BUDGET_PATH}: include/a.h from 3.1 to 3.3"
        landed_ledger = git.show(root, verdict.final, BUDGET_PATH) if verdict.final else None
        holds = (
            verdict.is_accepted
            and verdict.raised == (line,)
            and verdict.final not in ("", commit)
            and git.parent(root, verdict.final) == head
            and verdict.ledgers == (BUDGET_PATH,)
            and landed_ledger
            == BUDGET_LEDGER.replace("| 3.1 | - | a kept header", f"| 3.3 | - | {BUDGET_REASON}").encode()
            and f"loop land: the gate raised the row {line}" in printed
            and "reconfigure-noop" in (checks.read_text(encoding="utf-8") if checks.is_file() else "")
        )
        label = (
            f"with a budget reason, the gate raises the crossed row with the reason, folds it into the commit, runs the "
            f"checks of the red configuration in the round again, and gives the line of the raise: {verdict.raised}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (build / "mode.txt").write_text("budget-plugin\n", encoding="utf-8")
        (build / "red.txt").write_text("guard_object_size guard_plugin\n", encoding="utf-8")
        (build / "guard_plugin.out").write_text(f"{tree}/src/a.cpp:1: error: [quarantine] a raw pointer\n")
        verdict, printed = testing.captured(lambda: planted.check(reasoned, False))
        holds = (
            not verdict.is_accepted
            and any("guard_plugin" in problem for problem in verdict.problems)
            and verdict.raised == ()
            and git.show(root, verdict.final, BUDGET_PATH) == BUDGET_LEDGER.encode()
            and (tree / BUDGET_PATH).read_text(encoding="utf-8") == BUDGET_LEDGER
        )
        label = (
            f"a count of a rule of correctness next to a crossed row refuses the commit with the reason too: {verdict}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (build / "mode.txt").write_text("budget\n", encoding="utf-8")
        (build / "red.txt").write_text("guard_object_size\n", encoding="utf-8")
        failures = {
            "fails": ("a raise that exits with an error", "default: the raise of object-size exits 1, see "),
            "nothing": ("a raise that changes no row", "the raise of object-size writes no row"),
        }
        for raise_text, (name, line) in failures.items():
            (build / "raise.txt").write_text(f"{raise_text}\n", encoding="utf-8")
            verdict, printed = testing.captured(functools.partial(planted.check, reasoned, False))
            causes = [problem for problem in verdict.problems if problem.startswith(line)]
            holds = (
                not verdict.is_accepted
                and any("red alone too: guard_object_size" in problem for problem in verdict.problems)
                and len(causes) == 1
                and (raise_text != "fails" or Path(causes[0].partition(", see ")[2]).is_file())
                and verdict.flaky == ()
                and verdict.raised == ()
                and (tree / BUDGET_PATH).read_text(encoding="utf-8") == BUDGET_LEDGER
            )
            label = (
                f"{name} refuses the commit with its cause as a problem of the verdict, no test is flaky, and the "
                f"ledger keeps its bytes: {verdict.problems}"
            )
            expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        outcome = gate.Outcome(
            "default", ("default: red alone too: guard_step_cost",), ("guard_step_cost",), 1.0, False
        )
        items = ("default: guard_step_cost: test/a.cpp:0 [step-cost]",)
        expect(
            "an outcome of a budget needs a finding line of a budget rule for each item of each test of BUDGET_TESTS",
            gate.is_budget_outcome(replace(outcome, items=items))
            and not gate.is_budget_outcome(replace(outcome, items=("default: guard_step_cost",)))
            and not gate.is_budget_outcome(
                replace(outcome, items=(*items, "default: guard_step_cost: b:0 [quarantine]"))
            )
            and not gate.is_budget_outcome(replace(outcome, red=("test_vigil",), items=items))
            and not gate.is_budget_round([replace(outcome, items=items), replace(outcome, is_stopped=True)]),
        )


BUDGET_ROWS_LEDGER = (
    "format 1\nrule object-size\ninclude/a.h | - | 3.1 | - | a kept header\ninclude/b.h | - | 3.1 | - | a kept header\n"
)
OWN_REASON = "the owner decision of 2026-11-15: a.h reads a new door"


def budget_row_cases(expect: testing.Expect) -> None:
    """Hold the text of one row in the raise of a budget: --budget-reason ITEM=TEXT next to the plain text.

    Two rows of object-size cross.  The row of an item gets its own text, and the other row gets the plain text.  With
    no plain text, the row with no own text refuses the commit.  An item that names no crossed row refuses it too.
    """
    with tempfile.TemporaryDirectory(prefix="gate-budget-row-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {BUDGET_PATH: BUDGET_ROWS_LEDGER})
        commit = commit_change(root, "src/a.cpp", "int a;\n", "Grow two headers")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "budget", OTHER_BUILDS)
        build = tree / "build"
        (build / "red.txt").write_text("guard_object_size\n", encoding="utf-8")
        finding = f"{tree}/include/a.h:0: error: [object-size] include/a.h includes 3.3 MB, above its row\n"
        (build / "guard_object_size.out").write_text(finding, encoding="utf-8")
        plain = gate.Candidate(head, commit, ("src/a.cpp",))
        both = replace(plain, budget_reason=BUDGET_REASON, budget_rows=(("include/a.h", OWN_REASON),))
        verdict, printed = testing.captured(lambda: planted.check(both, False))
        landed = git.show(root, verdict.final, BUDGET_PATH) if verdict.final else None
        wanted = (
            f"format 1\nrule object-size\ninclude/a.h | - | 3.3 | - | {OWN_REASON}\n"
            f"include/b.h | - | 3.3 | - | {BUDGET_REASON}\n"
        )
        raised = (f"{BUDGET_PATH}: include/a.h from 3.1 to 3.3", f"{BUDGET_PATH}: include/b.h from 3.1 to 3.3")
        holds = verdict.is_accepted and verdict.raised == raised and landed == wanted.encode()
        label = f"the row of an item gets its own text, and the other crossed row gets the plain text: {landed!r}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        refusals = {
            "a crossed row with no own text and no plain text": (
                replace(plain, budget_rows=(("include/a.h", OWN_REASON),)),
                "the crossed row include/b.h of utils/ledgers/object-size.txt gets no text",
            ),
            "an item that names no crossed row": (
                replace(both, budget_rows=(("include/c.h", OWN_REASON),)),
                "--budget-reason include/c.h=TEXT names no crossed row of a budget",
            ),
        }
        for name, (candidate, line) in refusals.items():
            verdict, printed = testing.captured(functools.partial(planted.check, candidate, False))
            holds = (
                not verdict.is_accepted
                and any("red alone too: guard_object_size" in problem for problem in verdict.problems)
                and any(problem.startswith(line) for problem in verdict.problems)
                and verdict.items == ("default: guard_object_size: include/a.h:0 [object-size]",)
                and verdict.raised == ()
                and (tree / BUDGET_PATH).read_text(encoding="utf-8") == BUDGET_ROWS_LEDGER
            )
            label = (
                f"{name} refuses the commit with a problem of the verdict that names it, each requester reads it, the "
                f"failing items stay, and the ledger keeps its bytes: {verdict.problems} {verdict.items}"
            )
            expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def row_name_cases(expect: testing.Expect) -> None:
    """Name a crossed row of a budget by an item, and give the item of `guard write --row` that names the one row."""
    each = ("@build/CMakeFiles/a.dir/a.cpp.o", "compile", "-")
    own = ("@x86_64-debug-analyzer-v3/CMakeFiles/a.dir/a.cpp.o", "compile", "-")
    test_row = ("@x86_64-debug-analyzer-v3", "test", "test_heavy")
    plain_test = ("-", "test", "test_heavy")
    expect(
        "an item names the row of each build and the row of one configuration of an output by its path with no "
        "mark, and the row of one configuration also by its full path",
        all(gate.is_named_row("CMakeFiles/a.dir/a.cpp.o", key) for key in (each, own))
        and gate.is_named_row(own[0], own)
        and not gate.is_named_row("a.cpp.o", own),
    )
    expect(
        "an item names the row of a test of one configuration by its entity",
        gate.is_named_row("test_heavy", test_row) and gate.is_named_row("test_heavy", plain_test),
    )
    expect(
        "row_target() gives the path of an output row, the entity of a test row of each build, and 'PATH | ENTITY' "
        "of a test row of one configuration, whose path alone names each test row of that configuration",
        gate.row_target(own) == own[0]
        and gate.row_target(plain_test) == "test_heavy"
        and gate.row_target(test_row) == "@x86_64-debug-analyzer-v3 | test_heavy",
    )


LOWER_PATH = "utils/ledgers/step-cost.txt"
LOWER_LEDGER = "format 1\nrule step-cost\n@build/CMakeFiles/a.dir/scan.cpp.o | compile | 123.912 | - | a kept cost\n"
LOWER_REASON = "a cut of the door cost, measured at 111.0 G"


def lower_cases(expect: testing.Expect) -> None:
    """Hold the lower of a budget: a candidate with a lower runs each configuration and folds the lowered row.

    The write gets the build of each configuration of objects.  A write that fails gives its line and the ledger of the
    commit, and the candidate lands.
    """
    with tempfile.TemporaryDirectory(prefix="gate-lower-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {LOWER_PATH: LOWER_LEDGER})
        commit = commit_change(root, "src/a.cpp", "int a;\n", "Cut a cost")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        others = {item.build: "clean" for item in gate.CONFIGURATIONS if item.build != "build"}
        planted = planted_gate(work, root, tree, "clean", others)
        lowers = (("step-cost", "CMakeFiles/a.dir/scan.cpp.o", LOWER_REASON),)
        candidate = gate.Candidate(head, commit, ("src/a.cpp",), lowers=lowers)
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        objects = [item for item in gate.CONFIGURATIONS if not item.is_parse]
        writes = [gate.build_directory(tree, item) / "writes.txt" for item in objects]
        line = f"{LOWER_PATH}: @build/CMakeFiles/a.dir/scan.cpp.o compile from 123.912 to 111.001"
        lowered_ledger = git.show(root, verdict.final, LOWER_PATH) if verdict.final else None
        holds = (
            verdict.is_accepted
            and set(verdict.configurations) >= {item.name for item in gate.CONFIGURATIONS}
            and verdict.lowered == (line,)
            and verdict.ledgers == (LOWER_PATH,)
            and git.parent(root, verdict.final) == head
            and lowered_ledger
            == LOWER_LEDGER.replace("| 123.912 | - | a kept cost", f"| 111.001 | - | {LOWER_REASON}").encode()
            and all(
                path.is_file() and f"step-cost {len(objects)} lower" in path.read_text(encoding="utf-8")
                for path in writes
            )
            and f"loop land: the lower of a budget: {line}" in printed
        )
        label = (
            f"a candidate with a lower runs each configuration, writes the named row on the build of each configuration "
            f"of objects with the reason of the cut, folds it into the commit, and gives the line of the lower: "
            f"{verdict.lowered}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        for path in writes:
            path.unlink(missing_ok=True)
        missing = gate.Candidate(
            head, commit, ("src/a.cpp",), lowers=(("step-cost", "CMakeFiles/a.dir/missing.cpp.o", "r"),)
        )
        verdict, printed = testing.captured(lambda: planted.check(missing, False))
        holds = (
            verdict.is_accepted
            and len(verdict.lowered) == 1
            and "the lower of step-cost exits 1 and writes no row" in verdict.lowered[0]
            and git.show(root, verdict.final, LOWER_PATH) == LOWER_LEDGER.encode()
            and (tree / LOWER_PATH).read_text(encoding="utf-8") == LOWER_LEDGER
        )
        label = f"a lower that fails gives its line and keeps the ledger, and it refuses nothing: {verdict.lowered}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def cell_write_cases(expect: testing.Expect) -> None:
    """Hold the write of the cells: a green round folds the new and the lower rows, and a failure refuses nothing."""
    paths_of = {rule: rule_ledger.shown_path(rule) for rule in ("alloc-memory", "alloc-work")}
    reason = "the measure of the landing gate"
    head_rows = "format 1\nrule alloc-memory\n"
    base = f"{head_rows}- | memory.peak | 8192 | a/1t | {reason}\n- | memory.peak | 4096 | b/1t | {reason}\n"
    better = f"{base.replace('| 8192 |', '| 4096 |')}- | memory.peak | 64 | c/1t | {reason}\n"
    first = f"format 1\nrule alloc-work\n- | work.faults | 10 | a/1t | {reason}\n"
    with tempfile.TemporaryDirectory(prefix="gate-cells-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {paths_of["alloc-memory"]: base})
        commit = commit_change(root, "src/a.cpp", "int a;\n", "Make a cell better")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = every_gate(work, root, tree)
        candidate = gate.Candidate(head, commit, ("src/a.cpp",))
        build = tree / "build-release-v3"
        faults: dict[str, cell_record.Kinds] = {
            "a/1t": {cell_record.FAULTS: (9, 9, 9), cell_record.COMPACTED: (0, 0, 0)},
            "b/1t": {cell_record.FAULTS: (1200, 1190, 1190), cell_record.COMPACTED: (32, 0, 0)},
        }
        alloc, door = cell_record.SUITES
        cell_record.write_record(build, cell_record.Cells("0" * 64, 3, faults), alloc)
        cell_record.record_path(build, alloc).rename(build / "alloc-cells.txt")
        (build / "alloc-memory.txt").write_text(better, encoding="utf-8")
        (build / "alloc-work.txt").write_text(first, encoding="utf-8")
        with mock.patch.object(cell_command, "keep_record", return_value="the kept record leaves out a cell") as keep:
            verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        expect(
            "a green round keeps the record of the build of the cells, and prints what the record leaves out",
            keep.call_args_list == [mock.call(build, tree, alloc)]
            and "loop land: the suite alloc: the kept record leaves out a cell" in printed,
        )
        lines = ("alloc-memory: 1 new rows and 1 lower rows", "alloc-work: 1 new rows and 0 lower rows")
        landed = [git.show(root, verdict.final, path) for path in paths_of.values()] if verdict.final else []
        holds = (
            verdict.is_accepted
            and verdict.lowered == lines
            and verdict.ledgers == tuple(paths_of.values())
            and landed == [better.encode(), first.encode()]
            and git.parent(root, verdict.final) == head
            and all(f"loop land: the lower of a budget: {line}" in printed for line in lines)
        )
        label = f"a green round folds the rows of the cells into the commit and counts them: {verdict.lowered}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        expect(
            "the round names only the cell whose page faults do not stand, with its counts",
            printed.count("the page faults of 1 cells do not stand") == 1
            and "loop land:   b/1t: 2 of its 2 runs with no compaction beside them give the smallest count of 1,190"
            in printed
            and "a/1t: 3" not in printed,
        )
        (build / "alloc-memory.txt").write_text(base, encoding="utf-8")
        (build / "alloc-work.txt").write_text("fails", encoding="utf-8")
        with mock.patch.object(cell_command, "keep_record", return_value="") as keep:
            verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        expect(
            "a round whose write fails keeps no record, and a line tells it",
            not keep.called and "is kept, because a write of their rows failed" in printed,
        )
        holds = (
            verdict.is_accepted
            and len(verdict.lowered) == 1
            and "the write of alloc-work exits 1 and writes no row" in verdict.lowered[0]
            and verdict.ledgers == ()
        )
        label = f"a write with no change gives no line, and a write that fails gives its log: {verdict.lowered}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        step = gate.Step(planted, candidate, proc.environment())
        expect("a round with no build of the cells writes nothing", step.write_cells({"default", "tsan"}) == ())
        (build / "alloc-work.txt").write_text(first, encoding="utf-8")
        door_rows = f"format 1\nrule door-work\n- | code.instructions | 300 | channel-caller | {reason}\n"
        (build / "door-work.txt").write_text(door_rows, encoding="utf-8")
        cell_record.write_record(build, cell_record.Cells("0" * 64, 3, {}), door)
        cell_record.record_path(build, door).rename(build / "door-cells.txt")
        with mock.patch.object(cell_command, "keep_record", return_value="") as keep:
            verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        holds = (
            verdict.is_accepted
            and verdict.lowered == (lines[1], "door-work: 1 new rows and 0 lower rows")
            and keep.call_args_list == [mock.call(build, tree, alloc), mock.call(build, tree, door)]
        )
        label = f"a round with two records writes the rules of each suite, and it keeps each record: {verdict.lowered}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (build / "alloc-memory.txt").write_text(better, encoding="utf-8")
        for suite in cell_record.SUITES:
            (build / f"{suite.name}-cells.txt").unlink()
        is_old_there = all(cell_record.record_path(build, suite).is_file() for suite in cell_record.SUITES)
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        holds = is_old_there and verdict.is_accepted and verdict.lowered == () and verdict.ledgers == ()
        label = f"a round that does not measure writes nothing from the record of an earlier round: {verdict.lowered}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def fresh_ledger_cases(expect: testing.Expect) -> None:
    """Hold the fold of a ledger that the commit does not hold: the new commit holds it, and no other new file."""
    path, text = rule_ledger.shown_path("alloc-work"), "format 1\nrule alloc-work\n"
    with tempfile.TemporaryDirectory(prefix="gate-fresh-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "src/a.cpp", "int a;\n", "Add a file")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, commit)
        step = gate.Step(planted_gate(work, root, tree, "clean"), gate.Candidate(head, commit, ("src/a.cpp",)), {})
        for name in (path, "notes-of-a-tool.txt"):
            (tree / name).write_text(text, encoding="utf-8")
        final, ledgers = step.fold()
        expect(
            "the fold takes a ledger file that the commit does not hold, and it takes no other new file",
            ledgers == (path,)
            and git.show(root, final, path) == text.encode()
            and git.show(root, final, "notes-of-a-tool.txt") is None
            and git.parent(root, final) == head,
        )


def host_use_cases(expect: testing.Expect) -> None:
    """Hold the use of the host: the reads of the CPU times, the busy share between two reads, and the verdict."""
    with tempfile.TemporaryDirectory(prefix="gate-host-") as work_text:
        stat = Path(work_text) / "stat"
        stat.write_text("cpu  100 0 100 700 100 0 0 0 40 0\ncpu0 50 0 50 350 50 0 0 0 20 0\n", encoding="ascii")
        before = gate.host_jiffies(stat)
        stat.write_text("cpu  300 0 300 900 100 0 0 0 240 0\n", encoding="ascii")
        after = gate.host_jiffies(stat)
        stat.write_text("intr 1 2 3\n", encoding="ascii")
        other = gate.host_jiffies(stat)
        missing = gate.host_jiffies(Path(work_text) / "absent")
    expect(
        f"the read of the CPU times gives the total through steal, with no guest time that user holds already, and the "
        f"idle and iowait jiffies.  A line that is not the CPU line or a missing file gives no read: {before}, "
        f"{after}, {other}, {missing}",
        before == (1000, 800) and after == (1600, 1000) and other is None and missing is None,
    )
    expect(
        "the busy share between two reads is the part of the new jiffies that is not idle, and a missing read gives 0",
        gate.busy_percent(before, after) == 66.7
        and gate.busy_percent(None, after) == 0.0
        and gate.busy_percent(after, before) == 0.0,
    )


def compile_job_cases(expect: testing.Expect) -> None:
    """Hold the jobs of the database that the compiles of a round give."""
    unit = "test/CMakeFiles/test_a.dir/a.cpp.o"
    compiles = [
        farm_near.Compile(f"/work/tree/build/{unit}", False, True, 1, 2.0, 1.5, 300),
        farm_near.Compile(f"/work/tree/build/{unit}", False, False, 0, 4.0, 3.5, 400),
        farm_near.Compile(f"/work/tree/build-tsan/{unit}", False, True, 0, 6.0, 5.5, 500),
        farm_near.Compile("/work/tree/build/neg-compile/neg_a/neg_a.o", True, False, 1, 1.0, 0.5, 200),
    ]
    jobs = gate.compile_jobs(Path("/work/tree"), compiles, "near", "far")
    expect(
        f"each compile gives a job of its configuration with its host and its costs, and a second run its attempt: "
        f"{jobs}",
        jobs
        == {
            "default": [
                database.Job(database.COMPILE, unit, "far", 2.0, "exit 1", 1.5, 300, 0),
                database.Job(database.COMPILE, unit, "near", 4.0, "exit 0", 3.5, 400, 1),
                database.Job(database.FIXTURE, "neg-compile/neg_a/neg_a.o", "near", 1.0, "exit 1", 0.5, 200, 0),
            ],
            "tsan": [database.Job(database.COMPILE, unit, "far", 6.0, "exit 0", 5.5, 500, 0)],
        },
    )
    here = "/work/tree/build/test-records/test_a.test.cost"
    there = "/work/tree/build-tsan/test-records/test_b.test.cost"
    moved = gate.far_tests(Path("/work/tree"), [(here, False), (there, True), (here, True)])
    expect(
        f"each run of a test on the far host gives its configuration, its name and its attempt: {moved}",
        moved == {"tsan": [("test_b", 0)], "default": [("test_a", 1)]},
    )


def parse_builds_cases(expect: testing.Expect) -> None:
    """Hold the step of the parse builds: who parses them, the rule that judges them, and a unit that does not parse."""
    parse_name = "build-syntax-x86-64"

    def lines_of(file: Path) -> list[str]:
        """Return the lines of a file, or no line for a file that is not there."""
        return file.read_text(encoding="utf-8").splitlines() if file.is_file() else []

    with tempfile.TemporaryDirectory(prefix="gate-parse-") as work_text:
        for name, mode in (("apart", "clean"), ("refused", "build"), ("round", "clean"), ("bounded", "clean")):
            work = Path(work_text) / name
            root = work / "repo"
            head = planted_repository(root)
            commit = commit_change(root, "test/a.cpp", "int a;\n", "Change a test")
            tree = work / "land" / gate.TREE
            gate.move_tree(root, tree, head)
            if name in ("round", "bounded"):
                planted = every_gate(work, root, tree)
            else:
                planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
            if name == "bounded":
                planted = replace(planted, parallel=threading.BoundedSemaphore(1), is_gate_lease=False)
            plant_build(work, tree, parse_name, mode, {build_config.SYNTAX_OPTION: "ON"})
            candidate = gate.Candidate(head, commit, ("test/a.cpp",))

            def run(planted: gate.Gate = planted, candidate: gate.Candidate = candidate) -> gate.Verdict:
                return planted.check(candidate, False)

            verdict, _ = testing.captured(run)
            parses = lines_of(tree / parse_name / "calls.txt").count("syntax")
            judged = [line.split()[0] for line in lines_of(tree / "build" / "checks.txt")]
            words = lines_of(tree / "build" / "words.txt")
            if name == "refused":
                expect(
                    f"a unit that does not parse rejects the commit, and the rule then judges nothing: {verdict.problems}",
                    any("syntax-x86-64: a unit does not parse" in problem for problem in verdict.problems)
                    and PARSE_RULE not in judged,
                )
                continue
            if name == "bounded":
                expect(
                    f"with one place for all configurations, the suite of default keeps the parse builds, and no run "
                    f"waits for a run with no place: {words} {verdict.problems}",
                    verdict.is_accepted and PARSE_RULE not in judged and "--parse-apart" not in words[0].split(),
                )
                continue
            expect(
                f"in the case {name}, one run parses the parse build, the gate runs the rule of the parse builds one "
                f"time, and the suite of default leaves them out: {parses} {judged} {words} {verdict.problems}",
                verdict.is_accepted
                and parses == 1
                and judged.count(PARSE_RULE) == 1
                and "--parse-apart" in words[0].split(),
            )


def changed_tests_cases(expect: testing.Expect) -> None:
    """Hold a configuration of the tests of the changed inputs: no --all, and a red test rejects."""
    with tempfile.TemporaryDirectory(prefix="gate-changed-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "test/a.cpp", "int a;\n", "Change a test")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        verdicts: dict[str, gate.Verdict] = {}
        words: dict[str, list[str]] = {}
        for mode in ("clean", "broken"):
            others = {**OTHER_BUILDS, "build-bench-fuzz": mode}
            planted = planted_gate(work, root, tree, "clean", others)
            candidate = gate.Candidate(head, commit, ("test/a.cpp",))

            def run(planted: gate.Gate = planted, candidate: gate.Candidate = candidate) -> gate.Verdict:
                return planted.check(candidate, False)

            verdicts[mode], _ = testing.captured(run)
            if mode == "clean":
                for name in ("build", "build-tsan", "build-release-v3", "build-bench-fuzz"):
                    words[name] = (tree / name / "words.txt").read_text(encoding="utf-8").splitlines()
        expect(
            "a change of a C++ test runs the suite of its configurations with --all, and the tests of the changed "
            "inputs in UBSan-strict and in the bench and fuzz build with no --all",
            verdicts["clean"].is_accepted
            and verdicts["clean"].configurations == ("default", "release-v3", "tsan", "ubsan-strict", "bench-fuzz")
            and words["build"][0].endswith("--all")
            and not any("--all" in line.split() for line in words["build-bench-fuzz"]),
        )
        expect(
            f"for a change of a C++ file, tsan and release-v3 run each executable test with --all in each first round, so "
            f"a rare race keeps its chances there: {words['build-tsan']}",
            all("--all" in words[name][0].split() for name in ("build-tsan", "build-release-v3")),
        )
        expect(
            "default runs each test of the master guard that reads no build, and each other configuration gets "
            "--build-only",
            not any("--build-only" in line.split() for line in words["build"])
            and bool(words["build-bench-fuzz"])
            and all("--build-only" in line.split() for line in words["build-bench-fuzz"]),
        )
        expect(
            f"bench-fuzz runs only the tests of its own labels, and default runs each test: {words}",
            all(line.endswith(f"--labels {BENCH_LABELS}") for line in words["build-bench-fuzz"])
            and not any("--labels" in line.split() for line in words["build"]),
        )
        broken = verdicts["broken"]
        expect(
            f"a test that is red alone too in that configuration rejects the commit, with the focus of its test, and "
            f"the stop ends no run with a problem of its own: {broken.problems}",
            not broken.is_accepted
            and broken.problems == (broken.problems[0],)
            and broken.problems[0].startswith("bench-fuzz: red alone too: test_broken")
            and broken.focus == (gate.Focus("bench-fuzz", ("test_broken",)),)
            and "bench-fuzz" in broken.configurations,
        )


def plant_plan(build: Path, planned: Sequence[affected.PlannedTest]) -> None:
    """Write the plan of the last `loop test` of a planted build."""
    entries = [
        {
            "name": item.name,
            "kind": item.kind,
            "reason": item.reason,
            "shared": item.shared,
            "skipped": item.is_skipped,
            "unchanged": item.is_unchanged,
        }
        for item in planned
    ]
    path = build / affected.STATE_DIRECTORY / affected.PLAN_FILE
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps({"format": affected.PLAN_FORMAT, "tests": entries}), encoding="utf-8")


def round_cases(expect: testing.Expect) -> None:
    """Hold the rounds of default: when a round is full, what each kind writes and says, and a hole (assay.loop.suite)."""
    with tempfile.TemporaryDirectory(prefix="gate-round-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "notes.txt", "a change of the notes\n")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        candidate = gate.Candidate(head, commit, ("notes.txt",))
        planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
        build = tree / "build"
        ran = affected.PlannedTest("test_passes", affected.KIND_EXECUTABLE, affected.REASON_CHANGED, "", False)
        left = affected.PlannedTest("test_left", affected.KIND_EXECUTABLE, affected.REASON_SAME, "", True, True)
        apart = affected.PlannedTest("test_apart", affected.KIND_SCRIPT, affected.REASON_PARSE_APART, "", True)
        landing = suite.Landing("c" * 40, "Change a probe", ("include/probed.h",))

        def checked(is_retry: bool = False, checker: gate.Gate = planted) -> tuple[gate.Verdict, str, list[str]]:
            """Check the candidate, and return the verdict, the output and the words of the round of default."""
            (build / "words.txt").unlink(missing_ok=True)
            verdict, printed = testing.captured(lambda: checker.check(candidate, is_retry))
            return verdict, printed, (build / "words.txt").read_text(encoding="utf-8").splitlines()[0].split()

        def noted() -> str:
            """Note the landing of the last check."""
            return suite.note_landing(
                planted.work, planted.logs, (landing,), loop_history.iso_now(), suite.host_facts()
            )

        plant_plan(build, (ran, replace(left, is_skipped=False), apart))
        verdict, printed, words = checked()
        expect(
            f"with no record of a full round, the round of default runs each test and says why, and the test of the "
            f"parse builds counts as no test that it left out: {words}",
            "--all" in words
            and (verdict.round_kind, verdict.left_out) == ("full", 0)
            and "a full round of default is due, because the gate holds no record" in printed
            and "a full round, which ran each of 2 tests" in printed,
        )
        plant_plan(build, (ran, left))
        verdict, printed, words = checked(is_retry=True)
        expect(
            f"a round again runs the changed tests also when a full round is due, and it is no full round: {words}",
            "--all" not in words
            and "--own-passes" in words
            and verdict.round_kind == "changed"
            and "a round again of the batch runs only the changed tests" in printed
            and noted() == ""
            and suite.read_state(planted.work) is None,
        )
        suite.write_round(planted.logs, suite.Round(True, ()))
        noted()
        verdict, printed, words = checked()
        expect(
            f"after a full round, default runs the changed tests with --own-passes and no --all, and the verdict, the "
            f"output and the file of the round tell what it left out: {words}",
            "--all" not in words
            and "--own-passes" in words
            and (verdict.round_kind, verdict.left_out) == ("changed", 1)
            and "a changed round, which left out 1 of 2 tests" in printed
            and "a full round of default is due" not in printed
            and suite.read_round(planted.logs) == suite.Round(False, ("test_left",)),
        )
        noted()
        for label, checker, part in (
            ("--all-configurations", replace(every_gate(work, root, tree), is_v4=False), "each configuration"),
            ("--v4", replace(planted, is_v4=True), "release"),
        ):
            verdict, printed, words = checked(checker=checker)
            expect(
                f"{label} makes the round of default full: {words}",
                "--all" in words and verdict.round_kind == "full" and f"the round builds {part}" in printed,
            )
        broken = affected.PlannedTest("test_broken", affected.KIND_EXECUTABLE, affected.REASON_ALL, "", False)
        state = suite.read_state(planted.work)
        held = suite.Landing("d" * 40, "Change a tool", ("utils/tool.py",), loop_history.iso_now(), ("test_broken",))
        many = (*(state.landings if state is not None else ()), *(held,) * suite.FULL_LANDINGS)
        if state is not None:
            put_state(planted.work, replace(state, landings=many))
        plant_build(work, tree, "build", "both")
        for is_unchanged in (False, True):
            plant_plan(build, (ran, replace(broken, is_unchanged=is_unchanged)))
            verdict, printed, words = checked()
            shown = " ".join(verdict.problems)
            is_named = f"{held.commit[:9]} left test_broken out ({held.subject}), and it changed" in printed
            expect(
                f"after {suite.FULL_LANDINGS} landings the round is full, and a red test of it is "
                f"{'a hole with its landings' if is_unchanged else 'a usual red test'}: {shown}",
                "--all" in words
                and f"{len(many)} requests landed" in printed
                and ("a hole, red alone too" in shown) == is_unchanged
                and ("default: red alone too: test_broken" in shown) == (not is_unchanged)
                and verdict.holes == (("default: test_broken",) if is_unchanged else ())
                and is_named == is_unchanged
                and verdict.focus == (gate.Focus("default", ("test_broken",)),),
            )
        put_state(planted.work, suite.State(loop_history.iso_now(), head, suite.host_facts()))
        selected = gate.select(["notes.txt"], [], False)
        decider = "utils/assay/loop/affected.py"
        expect(
            "a change of a file that decides the skip makes the round full, because its defect can skip its own test, "
            "and so does a run in a tree of its own.  Another change does not",
            planted.full_reason(selected, ("notes.txt",)) == ""
            and decider in planted.full_reason(selected, ("notes.txt", decider))
            and replace(planted, own_tree=tree).full_reason(selected, ("notes.txt",)) != "",
        )


def put_state(work: Path, state: suite.State) -> None:
    """Replace the state of the full rounds of a work directory."""
    with database.writing(work) as connection:
        suite.write_state(connection, state)


def kept_rule_cases(expect: testing.Expect) -> None:
    """Hold the kept pass of the rule reconfigure-noop: when the gate leaves the rule out, and when it runs again.

    test_reconfigure_key holds the key of the real tree.
    """
    with tempfile.TemporaryDirectory(prefix="gate-kept-rule-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "notes.txt", "a change of the notes\n")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
        build = tree / "build"
        log, kept = ninja_reader.log_file(build), build / gate.RECONFIGURE_PASS
        focus = (gate.Focus("default"),)

        def runs_rule(is_full: bool = False, focus: tuple[gate.Focus, ...] = (), key: str = "a key") -> bool:
            """Check a round, and tell if the rule ran in the build of default."""
            facts = "a different host" if is_full else suite.host_facts()
            put_state(planted.work, suite.State(loop_history.iso_now(), head, facts))
            (build / "checks.txt").unlink(missing_ok=True)
            candidate = gate.Candidate(head, commit, ("notes.txt",), focus)
            with mock.patch.object(gate, "reconfigure_key", return_value=key):
                _, printed = testing.captured(lambda: planted.check(candidate, bool(focus)))
            did_run = (build / "checks.txt").is_file()
            return did_run and "leaves the rule reconfigure-noop out" not in printed

        expect("with no kept pass, the rule runs and its pass is kept", runs_rule() and kept.is_file())
        expect("in the same build, the kept pass leaves the rule out", not runs_rule())
        expect(
            "a full round and the run of the base run the rule also with a kept pass",
            runs_rule(is_full=True) and runs_rule(focus=focus),
        )
        expect("after a full round, the pass is kept again", not runs_rule())
        expect("a change of an input of the rule runs it", runs_rule(key="later") and not runs_rule(key="later"))
        log.write_text(f"{ninja_reader.LOG_HEAD}7\n1\t2\t3\ta.o\tabc\n", encoding="utf-8")
        expect("a record of an edge that ran runs the rule", runs_rule() and not runs_rule())
        log.write_text(f"{ninja_reader.LOG_HEAD}7\n1\t2\t4\ta.o\tabc\n", encoding="utf-8")
        (build / "mode.txt").write_text("reconfigure\n", encoding="utf-8")
        expect("a finding of the rule keeps no pass", runs_rule() and not kept.is_file() and runs_rule())
        (build / "mode.txt").write_text("clean\n", encoding="utf-8")
        log.write_text("no log of Ninja\n", encoding="utf-8")
        expect("a log that does not read runs the rule in each round", runs_rule() and runs_rule())


def touched_cases(expect: testing.Expect) -> None:
    """Hold the runs with no full suite of a change with no C++ file: the touched tests, nothing, or each test."""
    with tempfile.TemporaryDirectory(prefix="gate-touched-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        previous = planted_repository(root)
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, previous)
        objects = ("default", "release-v3", "tsan", "ubsan-strict", "bench-fuzz")
        cases = (
            ("the module of a rule that reads the build", BUILD_RULE_MODULE, objects, f"--only {BUILD_RULE_TEST}"),
            ("a self-test module that reads no build", "utils/assay/tests/sample/test_one.py", ("default",), ""),
            (
                "a module of the test launcher",
                LAUNCHER_MODULE,
                objects,
                f"-j {POOL_SLOTS} --build-only --labels {BENCH_LABELS}",
            ),
        )
        for label, path, expected, shown in cases:
            commit = commit_change(root, path, "VALUE = 2\n", f"Change {path}")
            planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
            candidate = gate.Candidate(previous, commit, (path,))

            def run(planted: gate.Gate = planted, candidate: gate.Candidate = candidate) -> gate.Verdict:
                return planted.check(candidate, False)

            verdict, printed = testing.captured(run)
            words = tree / "build-bench-fuzz" / "words.txt"
            lines = words.read_text(encoding="utf-8").splitlines() if words.is_file() else []
            words.unlink(missing_ok=True)
            checked = tree / "build-bench-fuzz" / "checks.txt"
            checks = checked.read_text(encoding="utf-8").splitlines() if checked.is_file() else []
            checked.unlink(missing_ok=True)
            only = planted.logs / "bench-fuzz.only.txt"
            last = lines[-1] if lines else ""
            if last.startswith(f"-j {POOL_SLOTS} --only ") and only.is_file():
                last = f"--only {only.read_text(encoding='utf-8').strip()}"
            leases = printed.count("memory: ")
            reconfigured = ["reconfigure-noop -"] if lines else []
            holds = (
                verdict.is_accepted
                and verdict.configurations == expected
                and last == shown
                and leases == len(expected)
                and checks == reconfigured
            )
            label_text = (
                f"a change of {label} runs in {expected} with the words {shown!r} in the bench and fuzz build, and the "
                f"rule reconfigure-noop after each run in that build, each configuration with a lease.  The gate gives "
                f"{verdict.configurations}, {last!r} and the checks {checks} with {leases} leases"
            )
            expect(label_text if holds else f"{label_text}.  The output of the gate:\n{printed}", holds)
            previous = commit


def times_of(build: Path) -> list[tuple[float, float]]:
    """Return the start and the end of each run of the planted master loop in a build, from times.txt."""
    path = build / "times.txt"
    if not path.is_file():
        return []
    return [(float(first), float(last)) for first, last in (line.split() for line in path.read_text().splitlines())]


def seen_of(tree: Path, builds: tuple[str, ...]) -> list[str]:
    """Return seen.txt of each build of the tree: the count of the runs of the mode meet that its run saw, or "-"."""
    return [
        (tree / name / "seen.txt").read_text(encoding="utf-8") if (tree / name / "seen.txt").is_file() else "-"
        for name in builds
    ]


def thread_cases(expect: testing.Expect) -> None:
    """Hold the jobserver and the threads: each configuration gets MAKEFLAGS, and the configurations overlap.

    Each run of a planted master waits for a file of a different run, and not for a time (LOOP_MASTER).
    """
    with tempfile.TemporaryDirectory(prefix="gate-threads-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "test/a.cpp", "int a;\n", "Change a test")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        builds = ("build", "build-release-v3", "build-tsan", "build-ubsan-strict", "build-bench-fuzz")
        planted = planted_gate(work, root, tree, "meet", dict.fromkeys(builds[1:], "meet"))
        wide = replace(planted, jobs=8)
        verdict, printed = testing.captured(lambda: wide.check(gate.Candidate(head, commit, ("test/a.cpp",)), False))
        flags = [(tree / name / "makeflags.txt").read_text(encoding="utf-8") for name in builds]
        fifos = [Path(text.split("fifo:", 1)[1]) for text in flags if "fifo:" in text]
        spans = [span for name in builds for span in times_of(tree / name)]
        seen = seen_of(tree, builds)
        expect(
            f"each configuration gets MAKEFLAGS of the jobserver of a lease of its own with the slice of the gate, "
            f"and each FIFO goes at the end of the check: {flags[0]}",
            verdict.is_accepted
            and all(text.startswith(f"-j{POOL_SLOTS} --jobserver-auth=fifo:") for text in flags)
            and len(set(fifos)) == len(builds)
            and not any(fifo.exists() for fifo in fifos)
            and len(verdict.wait_seconds) == len(verdict.slot_seconds) == len(builds),
        )
        timed = dict(verdict.step_times)
        expect(
            f"the verdict gives the wall time of each step, with the preparation first and the test step of each "
            f"configuration: {verdict.step_times}",
            verdict.step_times[0][0] == "prepare"
            and all(f"{name}.test" in timed for name in verdict.configurations)
            and all(seconds >= 0.0 for seconds in timed.values()),
        )
        expect(
            f"the configurations of the full suite and the other configurations run at the same time, each with a "
            f"lease: each of {len(spans)} runs sees the start of each run before it ends {seen}, and "
            f"{printed.count('memory: ')} reads of the memory",
            len(spans) == len(builds)
            and seen == [str(len(builds))] * len(builds)
            and printed.count("memory: ") == len(builds),
        )
        modes = {"build-release-v3": "count", **dict.fromkeys(builds[2:], "clean")}
        with mock.patch.object(heavy, "IDLE_TICKS", NO_IDLE_RETURN_TICKS):
            greedy = replace(planted_gate(work, root, tree, "greedy", modes), jobs=8)
            verdict, printed = testing.captured(
                lambda: greedy.check(gate.Candidate(head, commit, ("test/a.cpp",)), False)
            )
        taken = [(tree / name / "tokens.txt").read_text(encoding="utf-8") for name in ("build", "build-release-v3")]
        holds = (
            verdict.is_accepted
            and all(text.isdigit() for text in taken)
            and int(taken[0]) < POOL_SLOTS
            and int(taken[1]) >= heavy.START_SLOTS - 1
        )
        label = (
            f"a configuration that takes each token that it can does not take the tokens of a different "
            f"configuration: the greedy one holds {taken[0]}, and the other one then gets {taken[1]}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        rule_commit = commit_change(root, BUILD_RULE_MODULE, "VALUE = 3\n", "Change the rule")
        modes = {**dict.fromkeys(builds[1:], "clean"), "build-bench-fuzz": "meet"}
        early = replace(planted_gate(work, root, tree, "meet", modes), jobs=8)
        for name in builds:
            for mark in ("times.txt", "met.txt", "seen.txt"):
                (tree / name / mark).unlink(missing_ok=True)
        verdict, printed = testing.captured(
            lambda: early.check(gate.Candidate(commit, rule_commit, (BUILD_RULE_MODULE,)), False)
        )
        always = times_of(tree / "build")
        bench = times_of(tree / "build-bench-fuzz")
        seen = seen_of(tree, ("build", "build-bench-fuzz"))
        regenerated = built_targets(tree / "build")
        holds = (
            verdict.is_accepted
            and regenerated[-2:] == ["--target build.ninja", f"--target {gate.ALONE_TARGET}"]
            and len(always) == 1
            and len(bench) == 1
            and seen == ["2", "2"]
        )
        label = (
            "the touched tests of the other configurations start when the build of ALWAYS holds its configure, before "
            f"the run of ALWAYS ends: the targets {regenerated}, and the runs of default and of bench-fuzz each see the "
            f"start of the other before they end {seen}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def oom_cases(expect: testing.Expect) -> None:
    """Hold the kill for memory: a red run with a rise of the kill count runs one time again, and a red run with no
    rise stays red."""
    with tempfile.TemporaryDirectory(prefix="gate-oom-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "notes.txt", "a change of the notes\n")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        build = tree / "build"

        def kills() -> int:
            """Give 1 after the planted kill of the first run, as the kernel counts it, and 0 before it."""
            return int((build / "killed.txt").is_file())

        candidate = gate.Candidate(head, commit, ("notes.txt",))
        killed = replace(planted_gate(work, root, tree, "killed-once"), oom_kills=kills)
        plant_test_record(build, "test_passes")
        verdict, printed = testing.captured(lambda: killed.check(candidate, False))
        calls = calls_of(build)
        with database.opened(work / "land") as connection:
            logged = connection.execute("SELECT configuration, gb_per_job, problem FROM kills").fetchall()
            timed = connection.execute(
                "SELECT configuration, name, kind, host, seconds, cpu_seconds, peak_mb, result FROM job_times"
            ).fetchall()
        expect(
            f"each test that ran is a row of the database with its host, the time of the report and the cost of its "
            f"record, and a skipped test is none: {timed}",
            timed == [(gate.ALWAYS, "test_passes", database.TEST, os.uname().nodename, 1.5, 2.5, 3.0, "run")],
        )
        holds = (
            verdict.is_accepted
            and calls.count("test") == 2
            and "for lack of memory during the run" in printed
            and [kill[:2] for kill in logged] == [(gate.ALWAYS, heavy.gb_per_job_of(gate.ALWAYS))]
            and logged[0][2].startswith(f"{gate.ALWAYS}: ")
        )
        label = (
            f"a run that the kernel ends for lack of memory, with exit 137 and a rise of the kill count, runs one time "
            f"again and gives the verdict of the second run, with a line of the kill and one row of the table kills "
            f"with its configuration and the memory of a job of its lease: the calls {calls}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (build / "killed.txt").unlink()
        flat = replace(planted_gate(work, root, tree, "killed-once"), oom_kills=lambda: 0)
        flat_verdict, printed = testing.captured(lambda: flat.check(candidate, False))
        flat_calls = calls_of(build)
        holds = not flat_verdict.is_accepted and flat_calls.count("test") == 1 and "lack of memory" not in printed
        label = (
            f"the same red run with no rise of the kill count does not run again, and the commit is red: the calls "
            f"{flat_calls} and the problems {flat_verdict.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (build / "killed.txt").unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(prefix="gate-oom-count-") as work_text:
        work = Path(work_text)
        groups = work / "cgroup"
        parent = groups / "user.slice"
        gate_group = parent / "gate.scope"
        gate_group.mkdir(parents=True)
        vmstat = work / "vmstat"
        own = work / "self-cgroup"
        own.write_text("0::/user.slice/gate.scope\n", encoding="ascii")

        def write_kills(own_kills: int, box_kills: int) -> None:
            """Write the counts as the kernel gives them after kills in the group of the gate and in a box beside it."""
            all_kills = own_kills + box_kills
            for group, kills in ((gate_group, own_kills), (parent, all_kills)):
                (group / "memory.max").write_text("max\n", encoding="ascii")
                (group / "memory.events").write_text(f"low 0\nmax 4\noom 2\noom_kill {kills}\n", encoding="ascii")
            vmstat.write_text(f"pgfault 10\noom_kill {all_kills}\n", encoding="ascii")

        counts: list[int] = []
        for own_kills, box_kills in ((2, 0), (2, 33), (3, 33)):
            write_kills(own_kills, box_kills)
            counts.append(heavy.oom_kills(vmstat, own, groups))
        expect(
            f"the kill count is the count of the group of the gate: a kill in a group beside it does not raise the "
            f"count, and a kill in the group does: {counts}",
            counts == [2, 2, 3],
        )
        missing = work / "missing"
        counts = [heavy.oom_kills(vmstat, missing, groups), heavy.oom_kills(missing, missing, groups)]
        expect(
            f"with no control group the kill count is the count of the host, and missing files give 0: {counts}",
            counts == [36, 0],
        )


def kind_cases(expect: testing.Expect) -> None:
    """Hold the memory of a job of each lease of the gate: the largest kind of its step, rounded up to GB_STEP."""
    values = {
        "default": heavy.gb_per_job_of("default"),
        "release": heavy.gb_per_job_of("release"),
        "release-v3": heavy.gb_per_job_of("release-v3"),
        "tsan": heavy.gb_per_job_of("tsan"),
        "ubsan-strict": heavy.gb_per_job_of("ubsan-strict"),
        "bench-fuzz": heavy.gb_per_job_of("bench-fuzz"),
        "vessel build": heavy.gb_per_job_of(gate.VESSEL, heavy.BUILD_KINDS),
        "vessel tests": heavy.gb_per_job_of(gate.VESSEL, heavy.TEST_KINDS),
        "parse": heavy.gb_per_job_of("syntax-x86-64"),
    }
    largest = {
        "vessel build": max(heavy.KIND_GB_PER_JOB[gate.VESSEL][kind] for kind in heavy.BUILD_KINDS),
        "vessel tests": max(heavy.KIND_GB_PER_JOB[gate.VESSEL][kind] for kind in heavy.TEST_KINDS),
    }
    for name in ("default", "release", "release-v3", "tsan", "ubsan-strict", "bench-fuzz"):
        largest[name] = max(heavy.KIND_GB_PER_JOB[name][kind] for kind in heavy.EACH_KIND)

    def rounds_up(value: float, kind_gb: float) -> bool:
        """Say whether `value` is the multiple of GB_STEP at or above `kind_gb`, and below one step above it."""
        steps = value / heavy.GB_STEP
        return abs(steps - round(steps)) < 1e-6 and kind_gb <= value + 1e-9 and value < kind_gb + heavy.GB_STEP - 1e-9

    expect(
        f"a lease of `loop test` reserves the largest kind of its configuration, the vessel reserves a shard to build "
        f"and a vessel test to test, and a configuration with no row reserves GB_PER_JOB: {values}",
        all(rounds_up(values[name], kind_gb) for name, kind_gb in largest.items())
        and values["vessel build"] > values["vessel tests"]
        and values["parse"] == heavy.GB_PER_JOB,
    )
    after_build = {
        name: gate.tests_gb_per_job(name)
        for name in ("default", "release", "release-v3", "tsan", "ubsan-strict", "bench-fuzz", "syntax-x86-64")
    }
    tested_rows = ("default", "release", "release-v3", "tsan", "ubsan-strict", "bench-fuzz")
    expect(
        f"after its build of all, a configuration of objects reserves its test kind, at most its largest kind, and a "
        f"configuration with no row keeps its memory: {after_build}",
        after_build["syntax-x86-64"] is None
        and all(
            (value := after_build[name]) is not None
            and rounds_up(value, heavy.KIND_GB_PER_JOB[name]["test"])
            and value <= values[name]
            for name in tested_rows
        ),
    )


def memory_cases(expect: testing.Expect) -> None:
    """Hold the jobserver with a small memory: the lease gets the jobs that the memory holds.

    The lease of ALWAYS asks for the 8 jobs of the gate times ALWAYS_WEIGHT.  Its cap comes from the memory of a
    compile.  Its most slots, which the jobserver and each -j get, come from the memory of a test.
    """
    asked_jobs = 8 * gate.ALWAYS_WEIGHT
    test_gb = heavy.gb_per_job_of(gate.ALWAYS, heavy.TEST_KINDS)
    most_jobs = heavy.jobs_for_memory(asked_jobs, lambda: SMALL_MEMORY_GB, test_gb)
    with tempfile.TemporaryDirectory(prefix="gate-memory-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "notes.txt", "a change of the notes\n")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = replace(planted_gate(work, root, tree, "clean"), jobs=8, read=lambda: SMALL_MEMORY_GB)
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, ("notes.txt",)), False))
        build = tree / "build"
        flags = (build / "makeflags.txt").read_text(encoding="utf-8")
        words = (build / "words.txt").read_text(encoding="utf-8").splitlines()
        holds = (
            verdict.is_accepted
            and most_jobs > SMALL_MEMORY_JOBS
            and flags.startswith(f"-j{most_jobs} --jobserver-auth=fifo:")
            and words[-1:] == [f"-j {most_jobs} --parse-apart --all"]
            and f"GB, {SMALL_MEMORY_JOBS} of {asked_jobs} jobs, {most_jobs} at most" in printed
        )
        label = (
            f"with {SMALL_MEMORY_GB} GB of available memory and 8 jobs of the gate, the lease of ALWAYS asks for "
            f"{asked_jobs} jobs and gets {SMALL_MEMORY_JOBS} compiles, and the jobserver and `loop test` get the "
            f"{most_jobs} tests that the memory holds: MAKEFLAGS {flags!r} and the words {words[-1:]}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def stop_cases(expect: testing.Expect) -> None:
    """Hold the stop: the first problem stops each configuration that runs, and only its problem is in the verdict."""
    with tempfile.TemporaryDirectory(prefix="gate-stop-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "test/a.cpp", "int a;\n", "Change a test")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        others = {**dict.fromkeys(OTHER_BUILDS, "hang"), "build-bench-fuzz": "broken-after-deep"}
        planted = replace(planted_gate(work, root, tree, "deep", others), jobs=8)
        started = time.monotonic()
        verdict, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, ("test/a.cpp",)), False))
        elapsed_s = time.monotonic() - started
        hung = [
            name
            for name in ("build", "build-release", "build-release-v3", "build-tsan", "build-ubsan-strict")
            if times_of(tree / name)
        ]
        pid_file = tree / "build" / "deep.pid"
        grandchild = int(pid_file.read_text(encoding="utf-8")) if pid_file.is_file() else -1
        holds = (
            not verdict.is_accepted
            and verdict.configurations == ("bench-fuzz",)
            and verdict.problems == (verdict.problems[0],)
            and verdict.problems[0].startswith("bench-fuzz: red alone too: test_broken")
            and elapsed_s < 60.0
            and not hung
            and "the stop ends the run" in printed
            and grandchild > 0
            and testing.is_gone(grandchild)
        )
        label = (
            f"a red test stops each configuration that runs at that time, also the child of a master in a process "
            f"group of its own, and the verdict gives only its problem: the gate gives {verdict.configurations} and "
            f"{verdict.problems[:1]} after {elapsed_s:.1f} s"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def masked_error_cases(expect: testing.Expect) -> None:
    """Hold the stop: a thread that an error stopped does not hide the error, and a stop with no problem is an error.

    A stop also ends the wait of a configuration for its first slot (the jobserver).
    """
    with tempfile.TemporaryDirectory(prefix="gate-masked-") as work_text:
        work = Path(work_text)
        pool = heavy.Pool(work / "slots", 1)
        planted = gate.Gate(work, work / "land", 2, False, pool=pool)
        step = gate.Step(planted, gate.Candidate("a" * 40, "b" * 40, ()), {})

        def work_of(index: int) -> int:
            """Wait for the stop in the first item and give Stopped, and give an error in the second item."""
            if index == 0:
                while not step.stop.is_set():
                    time.sleep(0.01)
                raise gate.Stopped
            raise gate.GateError("a planted error of a step")

        try:
            step.concurrently([0, 1], work_of)
            raised = ""
        except gate.Stopped:
            raised = "Stopped"
        except gate.GateError as problem:
            raised = str(problem)
        expect(
            f"the error of a thread goes to the caller, also when an earlier item gives Stopped: {raised!r}",
            raised == "a planted error of a step" and step.stop.is_set(),
        )
        together = threading.Barrier(3)

        def meets_the_others(_: int) -> bool:
            """Wait for the two other items, and tell if they came."""
            try:
                together.wait(5.0)
            except threading.BrokenBarrierError:
                return False
            return True

        with mock.patch.object(proc, "DEFAULT_JOBS", 1):
            met = gate.Step(planted, step.candidate, {}).concurrently([0, 1, 2], meets_the_others)
        expect("on a host with one CPU, items that wait for each other run at the same time", met == [True] * 3)
        try:
            step.require_problem([gate.Outcome("default", (), (), 1.0, True)])
            refused = ""
        except gate.GateError as problem:
            refused = str(problem)
        expect(
            f"a check that the stop ended with no problem of a configuration is an error: {refused!r}",
            "stopped with no problem" in refused,
        )
        outcomes = [gate.Outcome("default", ("default: a problem",), (), 1.0, False)]
        step.require_problem(outcomes)
        expect("a stop with a problem of a configuration is no error", True)
        interrupted = gate.Step(planted, gate.Candidate("a" * 40, "b" * 40, ()), {})

        class InterruptedItems(list[int]):
            """The items of a call whose caller gets an interrupt after the start of the first thread."""

            def __iter__(self) -> Iterator[int]:
                """Give the first item, and then raise the interrupt."""
                yield self[0]
                raise KeyboardInterrupt

        stops: list[bool] = []
        try:
            interrupted.concurrently(InterruptedItems([0, 1]), lambda _: stops.append(interrupted.stop.wait(5.0)))
            raised = ""
        except KeyboardInterrupt:
            raised = "KeyboardInterrupt"
        expect(
            f"an interrupt while the threads start stops the thread that runs, and it goes to the caller: {raised!r}, "
            f"the stop event of the thread {stops}",
            raised == "KeyboardInterrupt" and stops == [True],
        )
        missed = gate.Step(planted, gate.Candidate("a" * 40, "b" * 40, ()), {})
        stops_of_missed: list[bool] = []

        def signalled(_: int) -> None:
            """Take a signal on this thread, which does not wake the caller in its wait, and wait for the stop."""
            time.sleep(0.2)
            signal.pthread_kill(threading.get_ident(), signal.SIGUSR1)
            stops_of_missed.append(missed.stop.wait(5.0))

        handler = signal.signal(signal.SIGUSR1, signal.default_int_handler)
        try:
            missed.concurrently([0], signalled)
            raised = ""
        except KeyboardInterrupt:
            raised = "KeyboardInterrupt"
        finally:
            signal.signal(signal.SIGUSR1, handler)
        expect(
            f"a signal that does not wake the caller in its wait stops the threads too: {raised!r}, the stop event of the "
            f"thread {stops_of_missed}",
            raised == "KeyboardInterrupt" and stops_of_missed == [True],
        )

        def stopped_wait() -> str:
            """Hold the one slot of the pool, and wait for a lease of the step with its stop event set."""
            with heavy.leased(work, 1, pool, lambda: MUCH_MEMORY_GB) as busy:
                if busy is None:
                    return "no slot for the holder"
                try:
                    with step.leased():
                        return "a slot"
                except gate.Stopped:
                    return "Stopped"

        waited, _ = testing.captured(stopped_wait)
        expect(
            f"with each slot of the pool held, a set stop event ends the wait for the first slot: {waited}",
            waited == "Stopped",
        )


def base_run_cases(expect: testing.Expect) -> None:
    """Hold the run of the base: the gate runs only the focus, with the words of the problems of the batch."""
    with tempfile.TemporaryDirectory(prefix="gate-base-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        planted_repository(root)
        head = git.head(root)
        commit = commit_change(root, "test/a.cpp", "int a;\n", "Change a test")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        others = {**OTHER_BUILDS, "build-release-v3": "broken"}
        batch = planted_gate(work, root, tree, "clean", others)
        batch_verdict, _ = testing.captured(lambda: batch.check(gate.Candidate(head, commit, ("test/a.cpp",)), False))
        for name in ("build", *OTHER_BUILDS):
            (tree / name / "words.txt").unlink(missing_ok=True)
        focus = batch_verdict.focus + (gate.Focus("bench-fuzz"),)
        base = planted_gate(work, root, tree, "clean", others)
        base_verdict, printed = testing.captured(
            lambda: base.check(gate.Candidate(head, head, ("test/a.cpp",), focus), True)
        )
        ran = {
            name: (tree / name / "words.txt").read_text(encoding="utf-8").splitlines()
            for name in ("build", *OTHER_BUILDS)
            if (tree / name / "words.txt").is_file()
        }
        holds = (
            batch_verdict.focus == (gate.Focus("release-v3", ("test_broken",)),)
            and set(ran) == {"build-release-v3", "build-bench-fuzz"}
            and ran["build-release-v3"][-1].startswith(f"-j {POOL_SLOTS} --only ")
            and ran["build-release-v3"][-1].endswith(" --all")
            and ran["build-bench-fuzz"] == [f"-j {POOL_SLOTS} --build-only --labels {BENCH_LABELS}"]
            and base_verdict.configurations == ("release-v3", "bench-fuzz")
            and base_verdict.problems == batch_verdict.problems
            and base_verdict.final == head
            and not base_verdict.ledgers
            and printed.count("memory: ") == len(base_verdict.configurations)
        )
        label = (
            f"the run of the base runs the red tests of the focus with --only and --all, a configuration with no red "
            f"test in the mode of the changed inputs, and no other configuration.  Its problems are those of the batch: "
            f"the batch gives {batch_verdict.focus}, and the base runs {sorted(ran)} with {base_verdict.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        notes = commit_change(root, "notes.txt", "a change of the notes\n")
        reconfigured = planted_gate(work, root, tree, "reconfigure", OTHER_BUILDS)
        batch_verdict, _ = testing.captured(
            lambda: reconfigured.check(gate.Candidate(commit, notes, ("notes.txt",)), False)
        )
        base_verdict, printed = testing.captured(
            lambda: reconfigured.check(gate.Candidate(commit, commit, ("notes.txt",), batch_verdict.focus), True)
        )
        holds = (
            batch_verdict.focus == (gate.Focus("default"),)
            and base_verdict.configurations == ("default",)
            and base_verdict.problems == batch_verdict.problems
            and base_verdict.problems[0].startswith("default: the rule reconfigure-noop gives findings")
        )
        label = (
            f"a problem of the rule reconfigure-noop gives the focus of its configuration, and the run of the base "
            f"runs the rule again with the words of the batch: the batch gives {batch_verdict.problems}, and the base "
            f"gives {base_verdict.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def item_cases(expect: testing.Expect) -> None:
    """Hold the failing items: a red test gives the items of its output, and a run of the base can give other items."""
    with tempfile.TemporaryDirectory(prefix="gate-items-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root)
        commit = commit_change(root, "src/a.cpp", "int a;\n", "Change a source")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        build = tree / "build"
        planted = planted_gate(work, root, tree, "plugin", OTHER_BUILDS)
        (build / "red.txt").write_text(f"{gate.PLUGIN_TEST}\n", encoding="utf-8")
        output = build / f"{gate.PLUGIN_TEST}.out"
        output.write_text(
            "door-unit: 0 error(s), 0 warning(s)\n"
            "include/a.h:3: error: [must-consume] the first finding, and the path has 201 findings\n"
            f"{tree}/src/b.cpp:7: error: [owners] a finding with the path of the warm tree\n"
            "include/a.h:3: error: [must-consume] a second finding on the same line\n"
            "src/c.cpp:9: warning: [owners] a warning, which fails nothing\n",
            encoding="utf-8",
        )
        batch, printed = testing.captured(lambda: planted.check(gate.Candidate(head, commit, ("src/a.cpp",)), False))
        output.write_text("include/c.h:5: error: [must-consume] a finding of the base\n", encoding="utf-8")
        title = f"the run of the base at {head[:9]}"
        base, base_printed = testing.captured(
            lambda: planted.check(gate.Candidate(head, head, ("src/a.cpp",), batch.focus, title=title), True)
        )
        heads = (
            f"loop land: the commit {commit[:9]} runs in ",
            f"loop land: {title} runs only default {gate.PLUGIN_TEST}, logs in ",
        )
        holds = heads[0] in printed and heads[1] in base_printed
        label = (
            f"the first line of a check names the run with the title of the candidate, else with its commit: {heads}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}\n{base_printed}", holds)
        size = build / "output-size.txt"
        test = f"default: {gate.PLUGIN_TEST}"
        holds = (
            batch.items == (f"{test}: include/a.h:3 [must-consume]", f"{test}: src/b.cpp:7 [owners]")
            and base.items == (f"{test}: include/c.h:5 [must-consume]",)
            and base.problems == batch.problems
            and batch.problems[0].startswith(f"default: red alone too: {gate.PLUGIN_TEST}, see ")
            and size.is_file()
            and size.read_text(encoding="utf-8") == str(gate.ALONE_OUTPUT_BYTES)
        )
        label = (
            f"a test that is red alone too gives one item for each error line of its output, with the path of the tree "
            f"cut and no message, and the run alone keeps {gate.ALONE_OUTPUT_BYTES} bytes of the output.  A run of the "
            f"base with a finding on a different file gives the same problems and different items: the batch gives "
            f"{batch.items}, and the base gives {base.items}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}\n{base_printed}", holds)
        output.unlink()
        broken = planted_gate(work, root, tree, "broken", OTHER_BUILDS)
        verdict, printed = testing.captured(lambda: broken.check(gate.Candidate(head, commit, ("src/a.cpp",)), False))
        holds = verdict.items == ("default: test_broken",) and verdict.problems[0].startswith(
            "default: red alone too: test_broken, see "
        )
        label = f"a red test with no error line in its output gives the item of its name: {verdict.items}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        (build / "red.txt").unlink()
        failed = planted_gate(work, root, tree, "build", OTHER_BUILDS)
        verdict, printed = testing.captured(lambda: failed.check(gate.Candidate(head, commit, ("src/a.cpp",)), False))
        holds = bool(verdict.problems) and verdict.items == verdict.problems
        label = f"a problem that is not a red test is its own item: {verdict.items}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
    outputs = {"test_cut": f"src/a.cpp:1: error: [owners] text\n[This part of the {gate.CUT_MARK} of 307200 bytes.]"}
    items = gate.failing_items("debug", ("test_cut", "test_lost"), outputs, Path("/tree"), "c" * 40)
    expect(
        f"a test with an output that ctest cut, and a test with no output in the report, give an item with the commit "
        f"of the run, so the items of two commits do not compare equal: {items}",
        items
        == (
            f"debug: test_cut: the items are not known in the run of the commit {'c' * 40}",
            f"debug: test_lost: the items are not known in the run of the commit {'c' * 40}",
        ),
    )


def vessel_select_cases(expect: testing.Expect) -> None:
    """Hold the selection of the vessel, its configuration in this tree, and the focus of its run of the base."""
    expect(
        "the vessel runs for a change that can change each build and for a change under vessel/, and not for a "
        "different change",
        gate.reaches_vessel(["include/record.h"], True)
        and gate.reaches_vessel(["vessel/torch/crucible_mode.py"], False)
        and not gate.reaches_vessel(["notes.txt", "utils/assay/loop/land.py"], False),
    )
    vessel = gate.VESSEL_CONFIGURATION
    expect(
        f"the vessel of this tree is the preset vessel in build-vessel, and no configuration of the gate: {vessel}",
        vessel is not None
        and vessel.name == gate.VESSEL
        and vessel.build == "build-vessel"
        and not vessel.is_parse
        and gate.VESSEL not in gate.BY_NAME,
    )
    libraries = (paths.REPO_ROOT / "vessel/torch/CMakeLists.txt").read_text(encoding="utf-8")
    tests = (paths.REPO_ROOT / "test/CMakeLists.txt").read_text(encoding="utf-8")
    expect(
        "each target of VESSEL_TARGETS is a library or a custom target of vessel/torch/CMakeLists.txt, and "
        "test/CMakeLists.txt gives the vessel tests the label VESSEL_LABEL",
        all(
            f"add_library({target} " in libraries or f"add_custom_target({target})" in libraries
            for target in gate.VESSEL_TARGETS
        )
        and f"LABELS {gate.VESSEL_LABEL} " in tests,
    )
    if vessel is not None:
        focus = (gate.Focus(gate.VESSEL, ("vessel_test_mlp",)), gate.Focus(gate.VESSEL))
        expect(
            "the run of the base runs the vessel in its mode, with the red tests of its focus",
            gate.focused_runs(focus, vessel)
            == (gate.Run(vessel, gate.Mode.VESSEL, ("vessel_test_mlp",)), gate.Run(vessel, gate.Mode.VESSEL)),
        )


def vessel_listing(labelled: Sequence[str]) -> str:
    """Return the ctest listing of the planted build of the vessel: each name with the vessel label, and one other test."""
    label = [{"name": "LABELS", "value": [gate.VESSEL_LABEL]}]
    tests = [{"name": name, "command": ["true"], "properties": label} for name in labelled]
    tests.append({"name": "test_unlabelled", "command": ["true"], "properties": []})
    return json.dumps({"tests": tests})


def vessel_presets(venv: str, build: str, through_parent: bool = False) -> str:
    """Return a presets file whose preset VESSEL names the PyTorch of one virtual environment in TORCH_DIR.

    With `through_parent`, the preset gets TORCH_DIR from a parent preset.
    """
    variables = {gate.TORCH_DIR: f"{gate.SOURCE_DIR_PREFIX}{venv}/lib/python3.14/site-packages"}
    vessel: dict[str, object] = {"name": gate.VESSEL, "binaryDir": f"{gate.SOURCE_DIR_PREFIX}{build}"}
    configure: list[dict[str, object]] = [vessel]
    if through_parent:
        configure.insert(0, {"name": "torch", "hidden": True, "cacheVariables": variables})
        vessel["inherits"] = "torch"
    else:
        vessel["cacheVariables"] = variables
    return json.dumps({"version": 6, "configurePresets": configure})


def torch_venv_cases(expect: testing.Expect) -> None:
    """Hold the name of the virtual environment that the preset VESSEL of a tree names (the vessel)."""
    with tempfile.TemporaryDirectory(prefix="gate-torch-venv-") as root_text:
        root = Path(root_text)
        expect("a tree with no presets file names no virtual environment", gate.torch_venv_of(root) is None)
        presets = root / "CMakePresets.json"
        for venv in gate.TORCH_VENVS:
            for through_parent in (False, True):
                presets.write_text(vessel_presets(venv, "build-vessel", through_parent), encoding="utf-8")
                expect(
                    f"a preset {gate.VESSEL} with TORCH_DIR in {venv} names {venv}, also through a parent: "
                    f"{through_parent}",
                    gate.torch_venv_of(root) == venv,
                )
        presets.write_text(vessel_presets("elsewhere", "build-vessel"), encoding="utf-8")
        expect("a TORCH_DIR out of each name of TORCH_VENVS names none", gate.torch_venv_of(root) is None)


def vessel_run_cases(expect: testing.Expect) -> None:
    """Hold the run of the vessel (the vessel).

    A change of a header that renames a function that the vessel calls fails the build of the vessel, and the gate
    rejects it.  A gate with no vessel accepts the same commit.  A red vessel test, a build with no vessel test, and a
    main work tree with no patched PyTorch of the name that the preset names reject a commit too.  The gate links each
    name of TORCH_VENVS that the main work tree holds, and a name that it lacks and the preset does not name gives no
    problem.
    """
    vessel = gate.VESSEL_CONFIGURATION
    if vessel is None:
        expect("this tree gives the preset vessel", False)
        return
    named, other, *rest = gate.TORCH_VENVS
    with tempfile.TemporaryDirectory(prefix="gate-vessel-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(
            root,
            {
                VESSEL_HEADER: "int lanes();\n",
                VESSEL_CALLS: "lanes\n",
                "CMakePresets.json": vessel_presets(named, vessel.build),
            },
        )
        torch = root / named
        torch.mkdir()
        for name in (other, *rest):
            (root / name).mkdir()
        notes = commit_change(root, "notes.txt", "a change of the notes\n")
        script = "vessel/torch/crucible_mode.py"
        moded = commit_change(root, script, "MODE = 1\n", "Change a script of the vessel")
        renamed = commit_change(root, VESSEL_HEADER, "int lanes_of();\n", "Rename a function that the vessel calls")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        build = tree / vessel.build
        listing_of = [vessel_listing(("vessel_test_mlp", "vessel_test_red"))]
        # The cache of the planted build holds the TORCH_DIR of the planted preset, so no run configures it again.
        cached = {gate.TORCH_DIR: f"{tree}/{named}/lib/python3.14/site-packages"}

        def checked(candidate: gate.Candidate, has_vessel: bool = True) -> tuple[gate.Verdict, str]:
            """Plant each build, the build of the vessel with its listing, and check a candidate."""
            planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
            plant_build(work, tree, vessel.build, "clean", cached)
            (build / "tests.json").write_text(listing_of[0], encoding="utf-8")
            chosen = replace(planted, vessel=vessel) if has_vessel else planted
            return testing.captured(lambda: chosen.check(candidate, False))

        rename = gate.Candidate(moded, renamed, (VESSEL_HEADER,))
        verdict, printed = checked(rename)
        holds = (
            not verdict.is_accepted
            and any(
                problem.startswith(f"vessel: the build of {' and '.join(gate.VESSEL_TARGETS)} gives an error")
                for problem in verdict.problems
            )
            and gate.Focus(gate.VESSEL) in verdict.focus
            and all(
                (tree / name).is_symlink() and (tree / name).resolve() == (root / name).resolve()
                for name in gate.TORCH_VENVS
            )
        )
        label = (
            f"a change of a header that renames a function that the vessel calls fails the build of the vessel, and "
            f"the gate rejects the commit with the focus of the vessel.  The warm tree has a link for each name of "
            f"TORCH_VENVS: {verdict.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        blind, _ = checked(rename, has_vessel=False)
        expect(
            "a gate with no vessel accepts the same commit, because no configuration of the gate builds the vessel",
            blind.is_accepted and gate.VESSEL not in blind.configurations,
        )
        (build / "cmake.txt").unlink(missing_ok=True)
        text_verdict, _ = checked(gate.Candidate(head, notes, ("notes.txt",)))
        expect(
            "a change of a text file runs no vessel",
            text_verdict.is_accepted
            and text_verdict.configurations == (gate.ALWAYS,)
            and not (build / "cmake.txt").is_file(),
        )
        script_verdict, printed = checked(gate.Candidate(notes, moded, (script,)))
        built = (build / "cmake.txt").read_text(encoding="utf-8") if (build / "cmake.txt").is_file() else ""
        holds = (
            script_verdict.is_accepted
            and script_verdict.configurations == (gate.ALWAYS, gate.VESSEL)
            and built == f"--target {' '.join(gate.VESSEL_TARGETS)}\n"
        )
        label = f"a change of a script of the vessel builds the vessel targets and runs the vessel tests: {built!r}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        widened = commit_change(root, VESSEL_HEADER, "int lanes();\nint widths();\n", "Declare one more function")
        (build / "ran.txt").unlink(missing_ok=True)
        ordered = replace(planted_gate(work, root, tree, "after-vessel", OTHER_BUILDS), vessel=vessel)
        plant_build(work, tree, vessel.build, "clean", cached)
        (build / "tests.json").write_text(listing_of[0], encoding="utf-8")
        header = gate.Candidate(renamed, widened, (VESSEL_HEADER,))
        header_verdict, printed = testing.captured(lambda: ordered.check(header, False))
        holds = (
            header_verdict.is_accepted
            and f"the change can change {INVENTORY}" in printed
            and gate.VESSEL in header_verdict.configurations
            and (build / "ran.txt").is_file()
        )
        label = (
            "the vessel reads no file that the gate writes, so its tests run before the write of the inventory ends: "
            "the planted derive of default waits for the vessel tests, and the gate accepts the change"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        rows = {
            **gate.BUILT_FILES,
            "vessel/torch/table.py": gate.BuiltFile("table", "assay.loop.derive.mint_inventory", is_vessel_input=True),
        }
        expect(
            "the tests of the vessel wait for the write only when a written file is an input of the vessel",
            not gate.is_read_by_vessel((INVENTORY,))
            and not gate.is_read_by_vessel(())
            and gate.is_read_by_vessel((INVENTORY, "vessel/torch/table.py"), rows),
        )
        (build / "red.txt").write_text("vessel_test_red\n", encoding="utf-8")
        red_verdict, _ = checked(gate.Candidate(notes, moded, (script,)))
        base_verdict, _ = testing.captured(
            lambda: replace(planted_gate(work, root, tree, "clean"), vessel=vessel).check(
                gate.Candidate(notes, notes, (script,), red_verdict.focus), True
            )
        )
        alone = (build / "alone-runs.txt").read_text(encoding="utf-8").splitlines()
        expect(
            f"a vessel test that is red alone too rejects the commit with its name, and the run of the base runs only "
            f"that test.  The capped lease of the vessel gives ctest the jobs of the slice of the gate times "
            f"VESSEL_WEIGHT, and not the {POOL_SLOTS} slots of the pool: {red_verdict.problems}, {alone}",
            not red_verdict.is_accepted
            and red_verdict.problems[0].startswith("vessel: red alone too: vessel_test_red, see ")
            and red_verdict.focus == (gate.Focus(gate.VESSEL, ("vessel_test_red",)),)
            and base_verdict.configurations == (gate.VESSEL,)
            and base_verdict.problems == red_verdict.problems
            and alone == [f"{PLANTED_JOBS * gate.VESSEL_WEIGHT} vessel_test_red"] * len(alone)
            and PLANTED_JOBS * gate.VESSEL_WEIGHT < POOL_SLOTS,
        )
        (build / "red.txt").unlink()
        listing_of[0] = vessel_listing(())
        empty_verdict, _ = checked(gate.Candidate(notes, moded, (script,)))
        expect(
            f"a build with no vessel test rejects the commit: {empty_verdict.problems}",
            not empty_verdict.is_accepted
            and empty_verdict.problems[0].startswith(f"vessel: no test with the label {gate.VESSEL_LABEL} runs"),
        )
        listing_of[0] = vessel_listing(("vessel_test_mlp",))
        (root / other).rmdir()
        silent_verdict, printed = checked(gate.Candidate(notes, moded, (script,)))
        label = (
            f"a main work tree with no {other}, which the preset does not name, gives no problem, and the gate "
            f"accepts the commit: {silent_verdict.problems}"
        )
        holds = silent_verdict.is_accepted
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        torch.rmdir()
        bare_verdict, _ = checked(gate.Candidate(notes, moded, (script,)))
        expect(
            f"a main work tree with no patched PyTorch of the name that the preset names rejects the commit, and the "
            f"problem names the directory: {bare_verdict.problems}",
            not bare_verdict.is_accepted
            and bare_verdict.problems[0].startswith("vessel: the main work tree ")
            and f"has no directory {named}" in bare_verdict.problems[0]
            and "refuses the commit" in bare_verdict.problems[0],
        )


# The planted registry with one plugin rule with no ledger, which the vessel step checks (the vessel).
VESSEL_REGISTRY = REGISTRY + (
    "rule lifetime-twin engine=plugin scope=tracked ledger=none kinds=missing-mark doc=XVI | a borrow | mark it\n"
    "rule artifact-symbols engine=elf scope=builddir ledger=count doc=XII | an import | call a door\n"
    "rule static-tls engine=elf scope=builddir ledger=max limit=256 unit=bytes doc=XXII.R19 | a TLS block | cut it\n"
)
# The planted registry with a counted plugin rule of the vessel and a counted plugin rule that needs the target all.
VESSEL_COUNTED_REGISTRY = VESSEL_REGISTRY + (
    "rule process-wide-state engine=plugin scope=tracked ledger=admit kinds=unmarked-static doc=XVI | a static | "
    "mark it\n"
    "rule definition-home engine=plugin scope=base ledger=count kinds=elsewhere doc=XXII | a definition | move it\n"
)
# The words of a scope that hold the paths of the vessel (the vessel).
VESSEL_SCOPE_WORDS = frozenset({"quarantined", "tracked"})


def is_scope_of_vessel(scope: tuple[str, ...]) -> bool:
    """Tell if a scope of a rule reaches a path of the vessel.  Complexity: linear in the items of the scope."""
    return any(
        item in VESSEL_SCOPE_WORDS or item.startswith(gate.VESSEL_PREFIX) or gate.VESSEL_PREFIX.startswith(item)
        for item in scope
    )


def vessel_rule_cases(expect: testing.Expect) -> None:
    """Hold the choice of the counted plugin rules of the vessel step against the registry of this tree (the vessel).

    A counted plugin rule whose scope reaches the vessel is in VESSEL_COUNTED_RULES, or in VESSEL_WHOLE_RULES with
    the reason that it judges the whole target all.  So a rule that a commit adds cannot leave the vessel unread with
    no decision.  Complexity: linear in the rules of the registry.
    """
    root = Path(__file__).resolve().parents[4]
    registry = rule_registry.load(root / rule_registry.REGISTRY_PATH)
    counted = {
        rule_id: rule
        for rule_id, rule in registry.rules.items()
        if rule.engine == rule_registry.Engine.PLUGIN and rule.policy != rule_registry.Policy.NONE
    }
    read, whole = frozenset(gate.VESSEL_COUNTED_RULES), frozenset(gate.VESSEL_WHOLE_RULES)
    undecided = sorted(
        rule_id
        for rule_id, rule in counted.items()
        if is_scope_of_vessel(rule.scope) and rule_id not in read and rule_id not in whole
    )
    expect(f"each counted plugin rule whose scope reaches the vessel has a decision: {undecided}", not undecided)
    expect(f"no rule is in both tuples of the vessel: {sorted(read & whole)}", not read & whole)
    unknown = sorted((read | whole) - counted.keys())
    expect(f"each rule of the two tuples of the vessel is a counted plugin rule: {unknown}", not unknown)
    linked = {rule_id for rule_id, rule in registry.rules.items() if rule.engine == rule_registry.Engine.ELF}
    decided = [*gate.VESSEL_LIBRARY_RULES, *gate.VESSEL_UNREAD_LIBRARY_RULES]
    expect(
        f"each rule of the engine elf has one decision for the vessel: {sorted(linked)} against {sorted(decided)}",
        sorted(linked) == sorted(decided),
    )


def vessel_check_cases(expect: testing.Expect) -> None:
    """Hold the check of the vessel build (the vessel).

    The vessel step runs `guard check` of each plugin rule with no ledger over the objects of the vessel targets.  A
    finding rejects the commit, and so does the exit 77 of a rule that reads no object of the targets.  A counted rule
    is not a rule of the step.
    """
    vessel = gate.VESSEL_CONFIGURATION
    if vessel is None:
        expect("this tree gives the preset vessel", False)
        return
    with tempfile.TemporaryDirectory(prefix="gate-vessel-check-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {rule_registry.REGISTRY_PATH: VESSEL_REGISTRY})
        (root / gate.TORCH_VENVS[0]).mkdir()
        script = "vessel/torch/crucible_mode.py"
        moded = commit_change(root, script, "MODE = 1\n", "Change a script of the vessel")
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        build = tree / vessel.build
        expect(
            "the vessel step checks each plugin rule with no ledger, and no counted rule out of VESSEL_COUNTED_RULES",
            gate.vessel_rules(root) == ("door-unit", "lifetime-twin", "narrowing-cast", "owners", "quarantine"),
        )
        counted_root = work / "counted"
        planted_repository(counted_root, {rule_registry.REGISTRY_PATH: VESSEL_COUNTED_REGISTRY})
        expect(
            "the vessel step also checks a counted rule of VESSEL_COUNTED_RULES, and not a counted rule that needs "
            f"the target all: {gate.vessel_rules(counted_root)}",
            gate.vessel_rules(counted_root)
            == ("door-unit", "lifetime-twin", "narrowing-cast", "owners", "process-wide-state", "quarantine"),
        )

        def checked(mode: str) -> tuple[gate.Verdict, str]:
            """Plant each build, the build of the vessel in a mode with its listing, and check the change."""
            planted = planted_gate(work, root, tree, "clean", OTHER_BUILDS)
            plant_build(work, tree, vessel.build, mode)
            (build / "tests.json").write_text(vessel_listing(("vessel_test_mlp",)), encoding="utf-8")
            (build / "targets.txt").unlink(missing_ok=True)
            candidate = gate.Candidate(head, moded, (script,))
            return testing.captured(lambda: replace(planted, vessel=vessel).check(candidate, False))

        counts = build / counts_file.CHECKED_FOLDER
        counts.mkdir(parents=True, exist_ok=True)
        (counts / "of-an-earlier-round.json").write_text("{}", encoding="utf-8")
        clean, printed = checked("clean")
        kept = sorted(path.stem for path in counts.iterdir())
        expect(
            f"each check of the vessel writes the counts of its rule for the reduce, and none of an earlier round stays: "
            f"{kept}",
            "quarantine" in kept and "of-an-earlier-round" not in kept,
        )
        read = (build / "targets.txt").read_text(encoding="utf-8") if (build / "targets.txt").is_file() else ""
        targets = " ".join(gate.VESSEL_TARGETS)
        checked_lines = sorted(read.splitlines())
        holds = clean.is_accepted and checked_lines == [
            f"artifact-symbols {targets}",
            f"door-unit {targets}",
            f"lifetime-twin {targets}",
            f"narrowing-cast {targets}",
            f"owners {targets}",
            f"quarantine {targets}",
            f"static-tls {targets}",
        ]
        label = (
            f"a clean vessel build, which makes no other library of all, passes the check of lifetime-twin, of the "
            f"counted rules door-unit, narrowing-cast, owners and quarantine, and of the two rules of the libraries, "
            f"each over the vessel targets: {read!r}, {clean.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        found, printed = checked("vessel-finding")
        holds = not found.is_accepted and any(
            problem.startswith("vessel: the rule lifetime-twin gives findings, see ") for problem in found.problems
        )
        label = f"a finding of lifetime-twin in the vessel build rejects the commit: {found.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        risen, printed = checked("vessel-row")
        holds = not risen.is_accepted and any(
            problem.startswith("vessel: the rule quarantine gives findings, see ") for problem in risen.problems
        )
        label = (
            f"a count of the counted rule quarantine above its row in the vessel build rejects the commit: "
            f"{risen.problems}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        skipped, printed = checked("vessel-skip")
        holds = not skipped.is_accepted and any(
            problem.startswith(
                "vessel: the rule lifetime-twin reads no object of crucible_vessel and crucible_dispatch"
            )
            for problem in skipped.problems
        )
        label = f"a rule that reads no object of the vessel targets rejects the commit: {skipped.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        imported, printed = checked("vessel-import")
        holds = not imported.is_accepted and any(
            problem.startswith("vessel: the rule artifact-symbols gives findings, see ")
            for problem in imported.problems
        )
        label = f"an import of a vessel library with no row rejects the commit: {imported.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        unread, printed = checked("vessel-unread")
        holds = not unread.is_accepted and any(
            problem.startswith("vessel: the rule static-tls reads no object of crucible_vessel and crucible_dispatch")
            for problem in unread.problems
        )
        label = f"a rule that reads no library of the vessel targets rejects the commit: {unread.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        costly, printed = checked("vessel-cost")
        holds = not costly.is_accepted and any(
            problem.startswith("vessel: the rule step-cost gives findings, see ") for problem in costly.problems
        )
        label = f"a compile of the vessel above its row rejects the commit: {costly.problems}"
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def careful_cases(expect: testing.Expect) -> None:
    """Hold the careful selection: a file that the code of the gate cannot read gives the widest result of its read."""
    with tempfile.TemporaryDirectory(prefix="gate-careful-") as work_text:
        work = Path(work_text)
        root = work / "repo"
        head = planted_repository(root, {rule_registry.REGISTRY_PATH: QUARANTINED_REGISTRY, "src/unit.cpp": "int a;\n"})
        tree = work / "land" / gate.TREE
        gate.move_tree(root, tree, head)
        planted = replace(every_gate(work, root, tree), is_every=False)
        table = commit_change(root, RULE_TABLE, UNREADABLE_TABLE, "Add a row of a new kind to the rule table")
        candidate = gate.Candidate(head, table, (RULE_TABLE,))
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        every = {item.name for item in gate.CONFIGURATIONS}
        holds = (
            verdict.is_accepted
            and set(verdict.configurations) == every
            and "the code of the gate cannot read the inputs of the rules of the parse builds" in printed
        )
        label = (
            f"a rule table with a row that the code of the gate cannot read gives each parse configuration, and the "
            f"commit gets its verdict: the gate runs {verdict.configurations}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)
        commit = commit_change(root, rule_registry.REGISTRY_PATH, UNREADABLE_REGISTRY, "Add a row of a new kind")
        candidate = gate.Candidate(table, commit, (rule_registry.REGISTRY_PATH,))
        verdict, printed = testing.captured(lambda: planted.check(candidate, False))
        writes = [tree / item.build / "writes.txt" for item in gate.CONFIGURATIONS]
        holds = (
            verdict.is_accepted
            and "the code of the gate cannot read the counted ledgers" in printed
            and not any(path.is_file() for path in writes)
            and verdict.final == commit
        )
        label = (
            f"a registry with a row that the code of the gate cannot read gives no reduce, and the commit gets its "
            f"verdict: the gate runs {verdict.configurations}"
        )
        expect(label if holds else f"{label}.  The output of the gate:\n{printed}", holds)


def lock_cases(expect: testing.Expect) -> None:
    """Hold the lock of the warm tree: a second session waits for the first."""
    with tempfile.TemporaryDirectory(prefix="gate-lock-") as work_text:
        work = Path(work_text)
        with gate.session(work, work / "land", 2, True) as first:
            expect(
                "a session gives the gate of its work directory, and holds the lock file",
                first.work == work / "land" and first.jobs == 2 and (work / "land" / gate.LOCK).is_file(),
            )
        with gate.session(work, work / "land", 1, False):
            expect("the lock is free after the first session", True)
            with gate.tree_lock(work / "land", wait=False) as is_held:
                expect("with no wait, the lock tells at once that a different holder holds it", not is_held)
        with gate.tree_lock(work / "land", wait=False) as is_held:
            expect("with no wait, a free lock is held for the block", is_held)
        lanes: list[int | None] = []
        with gate.free_lane(work / "land", 3) as first_lane:
            lanes.append(first_lane)
            with gate.free_lane(work / "land", 3) as second_lane:
                lanes.append(second_lane)
                with gate.free_lane(work / "land", 3) as third_lane, gate.free_lane(work / "land", 3) as no_lane:
                    lanes += [third_lane, no_lane]
        with open(work / "land" / gate.LOCK, "a", encoding="ascii") as earlier:
            fcntl.flock(earlier, fcntl.LOCK_EX)
            with gate.free_lane(work / "land", 3) as beside_earlier:
                lanes.append(beside_earlier)
        expect(
            f"each landing takes the first free lane, the lanes end at their count, and a holder of the first lane with "
            f"no lock of PRIMARY, such as an earlier copy, leaves no lane free: {lanes}",
            lanes == [0, 1, 2, None, None]
            and gate.Gate(work, work / "land", 1, False, lane=2).tree == work / "land" / "tree-3"
            and gate.LANES == min(gate.MOST_LANES, max(1, proc.DEFAULT_JOBS // heavy.SLICE))
            and gate.LANES <= 5,
        )
        lane_gate = gate.Gate(work, work / "base-trees", 1, False, lane=1, free_gb=lambda _path: 500.0)
        full_gate = replace(lane_gate, free_gb=lambda _path: gate.BASE_TREE_FLOOR_GB - 1.0)
        trees: list[Path] = []

        def tree_of_check(checked: gate.Gate, _candidate: gate.Candidate, _is_retry: bool) -> gate.Verdict:
            """Keep the tree of the gate that the run checks with, and accept."""
            trees.append(checked.tree)
            return gate.Verdict((), (), 0.0)

        base_candidate = gate.Candidate("a" * 40, "a" * 40, (), is_base=True)
        with mock.patch.object(gate.Gate, "check", tree_of_check):
            lane_gate.check_in_run(gate.Candidate("a" * 40, "b" * 40, ()), False)
            lane_gate.check_in_run(base_candidate, True)
            _, printed = testing.captured(lambda: full_gate.check_in_run(base_candidate, True))
        expect(
            f"a candidate of the run of the base runs in the warm tree of the base of its lane, and each other candidate "
            f"in the warm tree of the lane: {trees[:2]}",
            trees[:2] == [work / "base-trees" / "tree-2", work / "base-trees" / "tree-2-base"]
            and gate.Gate(work, work / "land", 1, False, is_base=True).tree == work / "land" / "tree-base",
        )
        expect(
            f"with less free space than the floor, the run of the base runs in the warm tree of the lane, and a line "
            f"says so: {trees[2:]}, {printed.strip()!r}",
            trees[2:] == [work / "base-trees" / "tree-2"]
            and "below the floor of 150 GiB, so the run of the base runs in the warm tree of the lane" in printed,
        )

        def told_by_run(free_gb: float) -> str:
            """Run a check on a disk with some free space, and give the problems of its verdict and its output."""
            noted_gate = replace(lane_gate, free_gb=lambda _path: free_gb)
            verdict, output = testing.captured(
                lambda: noted_gate.check_in_run(gate.Candidate("a" * 40, "b" * 40, ()), False)
            )
            return f"{verdict.problems} {output.strip()}"

        with mock.patch.object(gate.Gate, "check", tree_of_check):
            told = [told_by_run(free_gb) for free_gb in (gate.FREE_SPACE_NOTE_GB, gate.FREE_SPACE_NOTE_GB - 1.0)]
        expect(
            f"a run names the free space of the disk when it is less than 200 GiB, and it refuses nothing for it: {told}",
            told[0] == "() "
            and told[1].startswith("() loop land: the disk has 199 GiB free, less than 200 GiB.")
            and "\n" not in told[1],
        )
        names: list[str] = []
        for _ in range(gate.RUNS_KEPT + 2):
            with gate.hold_run(work / "land") as name:
                names.append(name)
        kept = [path.name for path in sorted((work / "land" / gate.LOGS).iterdir())]
        expect(
            "each run gets a new directory of logs one above the highest, and only the newest run and the last ended "
            "runs of the rule before it stay",
            names[0] == f"{gate.RUN_MARK}{1:0{gate.RUN_WIDTH}d}"
            and len(set(names)) == len(names)
            and kept == names[-(gate.RUNS_KEPT + 1) :],
        )
        planted = gate.Gate(work, work / "land", 1, False, run=names[-1])
        expect(
            "a gate of a run writes its logs into the directory of the run",
            planted.logs == work / "land" / gate.LOGS / names[-1]
            and gate.Gate(work, work / "land", 1, False).logs == work / "land" / gate.LOGS,
        )


def cited_run_cases(expect: testing.Expect) -> None:
    """Hold the ended runs that a verdict cites: they stay past RUNS_KEPT in the bounds of age and bytes (the logs)."""

    def ended_runs(land: Path, count: int, size: int) -> list[str]:
        """Make `count` ended runs from run 1, each with one log of `size` bytes, and give their names."""
        names = [f"{gate.RUN_MARK}{number:0{gate.RUN_WIDTH}d}" for number in range(1, count + 1)]
        for name in names:
            (land / gate.LOGS / name).mkdir(parents=True)
            (land / gate.LOGS / name / "default.test.log").write_bytes(b"x" * size)
        return names

    def kept(land: Path) -> set[str]:
        """Give the name of each run directory that stays."""
        return {path.name for path in paths.listing(land / gate.LOGS, f"{gate.RUN_MARK}*")}

    with tempfile.TemporaryDirectory(prefix="gate-cited-") as work_text:
        land = Path(work_text) / "land"
        names = ended_runs(land, gate.RUNS_KEPT + 2, 10)
        with gate.hold_run(land, frozenset({names[0]})):
            stays = kept(land)
        expect(
            "an ended run that a verdict cites stays past the last RUNS_KEPT ended runs, and the run after it goes",
            names[0] in stays and names[1] not in stays,
        )
        with gate.hold_run(land, frozenset()):
            stays = kept(land)
        expect("after the read of the verdict, the next sweep removes the run", names[0] not in stays)
    with tempfile.TemporaryDirectory(prefix="gate-cited-age-") as work_text:
        land = Path(work_text) / "land"
        names = ended_runs(land, gate.RUNS_KEPT + 1, 10)
        past = time.time() - gate.CITED_RUN_AGE_S - 3600.0
        os.utime(land / gate.LOGS / names[0], (past, past))
        with gate.hold_run(land, frozenset({names[0]})):
            stays = kept(land)
        expect("a cited run older than CITED_RUN_AGE_S goes", names[0] not in stays)
    with tempfile.TemporaryDirectory(prefix="gate-cited-bytes-") as work_text:
        land = Path(work_text) / "land"
        names = ended_runs(land, gate.RUNS_KEPT + 2, 1000)
        with gate.hold_run(land, frozenset(names[:2]), max_bytes=1500):
            stays = kept(land)
        expect(
            "over the byte bound of the cited runs, the oldest cited run goes first, and the next one stays",
            names[0] not in stays and names[1] in stays,
        )


def live_run_cases(expect: testing.Expect) -> None:
    """Hold a run live through a burst of short runs: its logs stay, and they go as an ended run after it (the logs)."""
    with tempfile.TemporaryDirectory(prefix="gate-live-") as work_text:
        land = Path(work_text) / "land"
        logs = land / gate.LOGS
        counts: list[int] = []
        with gate.hold_run(land) as live:
            is_live = heavy.is_held(logs / live / gate.LIVE)
            for _ in range(gate.RUNS_KEPT + 2):
                with gate.hold_run(land):
                    counts.append(len(paths.listing(logs, f"{gate.RUN_MARK}*")))
            is_kept = (logs / live).is_dir()
        expect(
            f"a run holds the lock of its directory, a burst of {gate.RUNS_KEPT + 2} short runs keeps the directory of "
            f"the live run, and the bound counts only the ended runs: {counts}",
            is_live and is_kept and counts[-1] == gate.RUNS_KEPT + 2 and max(counts) == gate.RUNS_KEPT + 2,
        )
        is_ended = not heavy.is_held(logs / live / gate.LIVE)
        with gate.hold_run(land):
            is_gone = not (logs / live).exists()
        expect(
            "after the holder ends, its lock is free, and the next run removes the directory as the oldest ended run",
            is_ended and is_gone,
        )

    with tempfile.TemporaryDirectory(prefix="gate-earlier-") as work_text:
        land = Path(work_text) / "land"
        count = gate.RUNS_KEPT + 2
        earlier = [land / gate.LOGS / f"{gate.RUN_MARK}{number:0{gate.RUN_WIDTH}d}" for number in range(1, count + 1)]
        for path in earlier:
            path.mkdir(parents=True)
        with gate.hold_run(land) as name:
            kept = [path.name for path in paths.listing(land / gate.LOGS, f"{gate.RUN_MARK}*")]
        expect(
            "a directory of a run with no file of the lock, such as a run of an earlier copy of the module, is an ended "
            f"run: {name}, {kept[0]}",
            name == f"{gate.RUN_MARK}{count + 1:0{gate.RUN_WIDTH}d}"
            and kept == [path.name for path in earlier[-gate.RUNS_KEPT :]] + [name],
        )

    with tempfile.TemporaryDirectory(prefix="gate-numbers-") as work_text:
        land = Path(work_text) / "land"
        with gate.hold_run(land) as name:
            suite.write_round(land / gate.LOGS / name, suite.Round(True, ()))
        shutil.rmtree(land / gate.LOGS)
        with gate.hold_run(land) as name:
            found = suite.read_round(land / gate.LOGS / name)
        expect(
            f"after a removal of the logs, a new run gets a new number and not the round of an earlier run: {name}",
            name == f"{gate.RUN_MARK}{2:0{gate.RUN_WIDTH}d}" and found is None,
        )

    with tempfile.TemporaryDirectory(prefix="gate-check-") as work_text:
        planted = gate.Gate(Path(work_text), Path(work_text) / "land", 1, False)
        seen: list[tuple[str, bool]] = []

        def probed(self: gate.Gate, candidate: gate.Candidate, is_retry: bool) -> gate.Verdict:
            """Record the run of the check and if its directory is live, and give an accepted verdict."""
            seen.append((self.run, heavy.is_held(self.logs / gate.LIVE)))
            if is_retry:
                raise gate.GateError("a planted error of the check")
            return gate.Verdict(("debug",), (), 1.0, logs=str(self.logs))

        candidate = gate.Candidate("a" * 40, "b" * 40, ())
        limited = Path(work_text) / "group"
        limited.mkdir()
        (limited / "memory.max").write_text(str(heavy.BYTES_PER_GB), encoding="ascii")
        with (
            mock.patch.object(gate.Gate, "check", probed),
            mock.patch.object(heavy, "cgroup_chain", return_value=[limited]),
        ):
            verdict = planted.check_in_run(candidate, False)
            try:
                planted.check_in_run(candidate, True)
                is_raised = False
            except gate.GateError:
                is_raised = True
        runs = [run for run, _ in seen]
        expect(
            "each check of a landing runs in a new run that is live for the whole check, and free after it, also "
            f"after an error: {seen}",
            [is_live for _, is_live in seen] == [True, True]
            and len(set(runs)) == 2
            and verdict.logs == str(planted.work / gate.LOGS / runs[0])
            and is_raised
            and not any(heavy.is_held(planted.work / gate.LOGS / run / gate.LIVE) for run in runs),
        )
        _, number = database.place_of(Path(verdict.logs))
        with database.opened(planted.work) as connection:
            query = f"SELECT count(*) FROM {memory_use.TABLE} WHERE run = ?"
            samples = connection.execute(query, (number,)).fetchone()[0]
        expect(
            f"the verdict of a check holds the memory of its run, and the database its samples: {verdict.memory}",
            verdict.memory is not None
            and verdict.memory.limit_gb == 1.0
            and verdict.memory.samples == samples
            and samples > 0,
        )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        # Part K of N runs each group whose position modulo N is K.  The longest groups come first, one for each of the
        # 16 parts of ctest, and a short group follows a long one.  So no part runs much longer than the others.
        (
            written_cases,
            cell_write_cases,
            vessel_run_cases,
            hang_guard_cases,
            plan_of_cases,
            run_cases,
            kept_cases,
            built_cases,
            vessel_check_cases,
            lower_cases,
            careful_cases,
            built_fixture_cases,
            parse_builds_cases,
            budget_cases,
            reduce_cases,
            thread_cases,
            row_name_cases,
            fixed_failure_cases,
            change_cases,
            parse_heal_cases,
            memory_cases,
            touched_cases,
            ratchet_cases,
            partial_cases,
            bound_cases,
            base_run_cases,
            lock_cases,
            item_cases,
            budget_row_cases,
            round_cases,
            kept_rule_cases,
            reduce_parse_cases,
            host_use_cases,
            counted_cases,
            vessel_select_cases,
            kept_vessel_cases,
            live_run_cases,
            cited_run_cases,
            table_cases,
            vessel_rule_cases,
            masked_error_cases,
            plan_cases,
            tree_cases,
            select_cases,
            oom_cases,
            stop_cases,
            changed_tests_cases,
            repair_cases,
            compile_job_cases,
            fresh_ledger_cases,
            kind_cases,
            torch_venv_cases,
        ),
        is_lock_test=True,
    )
