"""The test of the counted rules of the engine plugin (assay.guard.engines.plugin.counted) and of their two rules.

`guard selftest tests.guard.engines.plugin.test_counted` runs the test.  The
rule heavy-include is the counted rule of most cases: a planted census and a
planted ledger in a throwaway directory.  The write of one planted build and
the reduce over two planted builds are cases too.  The seal rows of the rule
detsafe-ledger and the cost rows of the rule heavy-include are cases too.
Exit 0 when each case holds, else 1.
"""

import dataclasses
import functools
import sys
import tempfile
from collections.abc import Mapping, Sequence
from pathlib import Path

from assay.core import ledger as rule_ledger
from assay.core import registry as rule_registry
from assay.core import report as check_report
from assay.core import testing
from assay.guard.engines.plugin import counted, detsafe_ledger, heavy_include, runner
from assay.guard.engines.plugin.quarantine import directory_of
from assay.loop.derive import header_costs
from assay.readers import cmake, compdb, sections

RULE = heavy_include.RULE
KIND = heavy_include.HEAVY
LEDGER_HEAD = "# A planted ledger.\nformat 1\nrule heavy-include\n"
# The fake ninja prints the planted inputs of the target of `-t inputs TARGET`.
FAKE_NINJA = """\
import sys
from pathlib import Path
build = Path(sys.argv[sys.argv.index("-C") + 1])
sys.stdout.write((build / f"inputs-{sys.argv[-1]}.txt").read_text())
"""
COST_ROWS = (
    "\n" + header_costs.MARKER + "\n"
    "heavy <chrono> | 1.120 G, 70628 lines\n"
    "light <cstdint> | 0.020 G, 178 lines\n"
    "light <meta> | 0.370 G, 34799 lines\n"
)


def finding(path: str, line: int, kind: str, header: str) -> sections.Finding:
    """Return one finding line of the rule heavy-include."""
    return sections.Finding(path, line, 0, RULE, kind, header)


def plant_tree(root: Path, ledger_rows: str, table_rows: str = COST_ROWS) -> None:
    """Write the ledger of the rule, a rule table with cost rows and a registry with the threshold of the rule."""
    path = rule_ledger.ledger_path(RULE, root)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(LEDGER_HEAD + ledger_rows, encoding="utf-8")
    (root / header_costs.TABLE).write_text("quarantine src/\n" + table_rows, encoding="utf-8")
    (root / rule_registry.REGISTRY_PATH).write_text(
        rule_registry.planted([rule_registry.measured_rule(RULE, 1.25, "x", "the planted threshold")]),
        encoding="utf-8",
    )


def plant_inputs(build: Path, targets: Mapping[str, Sequence[str]]) -> None:
    """Give a planted build a ninja that lists the planted inputs of each target, and a CMake cache that names it."""
    for target, inputs in targets.items():
        (build / f"inputs-{target}.txt").write_text("".join(f"{name}\n" for name in inputs), encoding="utf-8")
    tool = build / "ninja.py"
    tool.write_text(f"#!{sys.executable}\n{FAKE_NINJA}", encoding="utf-8")
    tool.chmod(0o755)
    cmake.plant(build, cache={"CMAKE_GENERATOR": "Ninja", "CMAKE_MAKE_PROGRAM": ("FILEPATH", str(tool))})


def object_name(unit: str) -> str:
    """Return the name of the planted object of a unit."""
    return f"{unit.replace('/', '_')}.o"


def context_of(root: Path, found: list[sections.Finding]) -> runner.PluginContext:
    """Return a planted context: a census of the finding lines."""
    return runner.PluginContext(root, None, runner.Census(1, frozenset(found)))


def key_cases(expect: testing.Expect) -> None:
    """Check the counts and the problems of the findings, and the words of a key."""
    found = [
        check_report.Finding("error", "a.h", 1, RULE, "x", KIND, "<chrono>"),
        check_report.Finding("error", "a.h", 2, RULE, "x", KIND, "<chrono>"),
        check_report.Finding("error", "obj.o", 0, RULE, "a problem"),
    ]
    counts = counted.counts_of(found)
    expect(
        "counts_of counts each path, kind and entity, with no problem",
        counts == {rule_ledger.Key("a.h", KIND, "<chrono>"): 2},
    )
    expect(
        "problems_of gives each finding with no kind", [item.path for item in counted.problems_of(found)] == ["obj.o"]
    )
    expect(
        "described names the entity when the row has one",
        counted.described(KIND, "<chrono>") == "the kind heavy-include and the entity <chrono>"
        and counted.described(KIND, "") == "the kind heavy-include",
    )


def verdict_cases(expect: testing.Expect) -> None:
    """Check the verdict of the rule heavy-include: each count against its row, with no output for a row."""
    with tempfile.TemporaryDirectory(prefix="counted-") as work:
        root = Path(work)
        plant_tree(root, "a.h | heavy-include | 2 | <chrono> | -\nb.h | heavy-include | 1 | <thread> | a door\n")
        rule = rule_ledger.rule_of(RULE)
        base_found = [
            finding("a.h", 2, KIND, "<chrono>"),
            finding("a.h", 9, KIND, "<chrono>"),
            finding("b.h", 3, KIND, "<thread>"),
        ]
        status, text = testing.captured(lambda: heavy_include.run(rule, context_of(root, base_found), None))
        expect(
            "a count equal to its row passes, and a row gives no finding, with a reason or with none",
            status == 0 and "a.h includes" not in text and "b.h includes" not in text and ": warning:" not in text,
        )
        more = [*base_found, finding("c.h", 4, KIND, "<chrono>")]
        status, text = testing.captured(lambda: heavy_include.run(rule, context_of(root, more), None))
        expect("a new include of a heavy header is an error", status == 1 and "c.h includes <chrono> 1 times" in text)
        risen = [*base_found, finding("a.h", 11, KIND, "<chrono>")]
        status, text = testing.captured(lambda: heavy_include.run(rule, context_of(root, risen), None))
        expect("a count above its row is an error", status == 1 and "a.h includes <chrono> 3 times" in text)
        status, text = testing.captured(lambda: heavy_include.run(rule, context_of(root, base_found[1:]), None))
        expect(
            "a count less than its row passes, because a build of a different configuration can give the row",
            status == 0,
        )
        unmeasured = [*base_found, finding("d.h", 5, heavy_include.UNMEASURED, "<cstdio>")]
        status, text = testing.captured(lambda: heavy_include.run(rule, context_of(root, unmeasured), None))
        expect(
            "an include of an unmeasured header is an error that names the measure",
            status == 1 and "derive header-costs --measure BUILD_DIR cstdio" in text,
        )
        judged = heavy_include.judge(rule, context_of(root, more))
        expect(
            "judge gives the errors of the verdict",
            any(item.level == "error" and "c.h" in item.message for item in judged),
        )
        plant_tree(
            root, "a.h | heavy-include | 1 | <chrono> | -\n", COST_ROWS.replace("heavy <chrono>", "light <chrono>")
        )
        status, text = testing.captured(lambda: heavy_include.run(rule, context_of(root, base_found[:1]), None))
        expect(
            "a cost row with a kind that does not agree with its measure is an error",
            status == 1 and "the row of <chrono> is light" in text,
        )
        plant_tree(root, "a.h | heavy-include | 1 | <chrono> | -\n", "\n" + header_costs.MARKER + "\n")
        expect(
            "a rule table with no cost row is an error",
            any("no heavy row and no light row" in item.message for item in heavy_include.cost_problems(root)),
        )
        plant_tree(root, "a.h | heavy-include | 1 | <chrono> | -\n", "")
        expect(
            "a rule table with no marker line is an error",
            any("marker line 0 times" in item.message for item in heavy_include.cost_problems(root)),
        )


def write_cases(expect: testing.Expect) -> None:
    """Check the increases that a mode of a write permits."""
    ledger = rule_ledger.parse(
        LEDGER_HEAD + "a.h | heavy-include | 1 | <chrono> | -\n", "planted", RULE, rule_registry.Policy.COUNT
    )
    counts = {rule_ledger.Key("a.h", KIND, "<chrono>"): 2}
    permitted = functools.partial(counted.increases_permitted, heavy_include.SPEC, ledger)
    for mode, wanted in (
        (rule_ledger.WriteMode.LOWER, None),
        (rule_ledger.WriteMode.RAISE, True),
        (rule_ledger.WriteMode.ADMIT, True),
    ):
        result, _text = testing.captured(functools.partial(permitted, counts, mode))
        expect(f"the mode {mode} {'refuses' if wanted is None else 'permits'} a count above its row", result == wanted)
    unmeasured = {rule_ledger.Key("d.h", heavy_include.UNMEASURED, "<cstdio>"): 1}
    result, _text = testing.captured(functools.partial(permitted, unmeasured, rule_ledger.WriteMode.ADMIT))
    expect("--admit permits no increase of a kind that is not an admitted kind", result is None)
    result, _text = testing.captured(functools.partial(permitted, {}, rule_ledger.WriteMode.LOWER))
    expect("a write with no increase permits the write in each mode", result is False)
    split = {rule_ledger.Key("b.h", KIND, "<chrono>"): 1}
    result, text = testing.captured(functools.partial(permitted, split, rule_ledger.WriteMode.LOWER))
    expect(
        "the write reads no move: the mode lower refuses the row of a new path, also when a different path falls",
        result is None and "a path that the ledger does not hold" in text,
    )


def build_cases(expect: testing.Expect) -> None:
    """Check the write of one planted build, which lowers no row, and the reduce over two planted builds.

    The rows of gone.h and missing.h name an include that the tree does not hold: gone.h includes a different header,
    and missing.h is not in the tree.  Each write removes them, also the write of one build and a row with a reason.
    """
    with tempfile.TemporaryDirectory(prefix="counted-") as work:
        root = Path(work)
        rows = (
            "a.h | heavy-include | 2 | <chrono> | -\narm.h | heavy-include | 1 | <chrono> | -\n"
            "gone.h | heavy-include | 1 | <chrono> | -\nmissing.h | heavy-include | 1 | <chrono> | a door of the clock\n"
        )
        plant_tree(root, rows)
        (root / "a.h").write_text("#include <chrono>\n#include <chrono>\n", encoding="utf-8")
        (root / "arm.h").write_text("#if defined(__aarch64__)\n#include <chrono>\n#endif\n", encoding="utf-8")
        (root / "gone.h").write_text("#include <cstdint>\n", encoding="utf-8")
        first, second, broken = root / "first", root / "second", root / "broken"
        planted = {
            first: [finding("a.h", 2, KIND, "<chrono>")],
            second: [finding("a.h", 2, KIND, "<chrono>"), finding("arm.h", 3, KIND, "<chrono>")],
        }

        def planted_context(context_root: Path, build: Path | None) -> runner.PluginContext:
            """Return the planted census of a build, or a census with a problem for the build `broken`."""
            if build == broken:
                return runner.PluginContext(
                    context_root, None, runner.Census(1, problems=(runner.Problem("x.o", "a planted problem"),))
                )
            return context_of(context_root, planted[build] if build is not None else [])

        spec = dataclasses.replace(heavy_include.SPEC, context_of=planted_context)
        rule = rule_ledger.rule_of(RULE)
        held = {rule_ledger.Key("a.h", KIND, "<chrono>"): 2, rule_ledger.Key("arm.h", KIND, "<chrono>"): 1}
        status, text = testing.captured(lambda: counted.write(spec, rule, runner.WriteRequest(root, first)))
        after = rule_ledger.read(rule, root).expected()
        expect(
            f"the write of one build lowers no row of an include that the tree holds, also a row that the build does "
            f"not give, and it removes each row of an include that the tree does not hold: {after}",
            status == 0
            and after == held
            and "the row of gone.h with the kind heavy-include and the entity <chrono> goes" in text
            and "the row of missing.h" in text,
        )
        before = after
        status, _text = testing.captured(
            lambda: counted.write(spec, rule, runner.WriteRequest(root, first, more_builds=(second, broken)))
        )
        expect(
            "a reduce with a build that has a problem writes nothing",
            status == 1 and rule_ledger.read(rule, root).expected() == before,
        )
        status, _text = testing.captured(
            lambda: counted.write(spec, rule, runner.WriteRequest(root, first, more_builds=(second,)))
        )
        expect(
            "the reduce takes the largest count of each key over two builds, and it lowers each row to that count",
            status == 0
            and rule_ledger.read(rule, root).expected()
            == {rule_ledger.Key("a.h", KIND, "<chrono>"): 1, rule_ledger.Key("arm.h", KIND, "<chrono>"): 1},
        )


def unread_unit_cases(expect: testing.Expect) -> None:
    """Check that a reduce keeps the row of a unit that no build of the reduce lists (the unread units of the runner).

    The three planted builds are the known builds of the tree.  The default builds list src/unit.cpp only, and the
    vessel build lists vessel/torch/fallback.cpp too, as the vessel build of the landing gate does.  On the old code a
    reduce with no vessel build removed the row of the vessel unit, and the next check of the vessel build refused it.
    A vessel build of named targets that compile the unit reads each of its findings, so its row falls there.  The row
    of the header beside it stays until a vessel build of the target all.
    """
    with tempfile.TemporaryDirectory(prefix="counted-unread-") as work:
        root = Path(work)
        rows = (
            "src/unit.cpp | heavy-include | 1 | <chrono> | -\nvessel/torch/fallback.cpp | heavy-include | 1 | <chrono> | -\n"
            "vessel/torch/fallback.h | heavy-include | 1 | <chrono> | -\n"
        )
        plant_tree(root, rows)
        for name in ("src/unit.cpp", "vessel/torch/fallback.cpp", "vessel/torch/fallback.h"):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text("#include <chrono>\n", encoding="utf-8")
        builds = {name: root / f"build-{name}" for name in ("default", "release", "vessel")}
        for name, build in builds.items():
            build.mkdir()
            units = ("src/unit.cpp", "vessel/torch/fallback.cpp") if name == "vessel" else ("src/unit.cpp",)
            compdb.plant(
                build,
                [
                    {
                        "directory": str(build),
                        "file": str(root / unit),
                        "command": f"c++ -c {unit}",
                        "output": object_name(unit),
                    }
                    for unit in units
                ],
            )
        vessel_inputs = {"crucible_vessel": (), "crucible_dispatch": (object_name("vessel/torch/fallback.cpp"),)}
        plant_inputs(builds["vessel"], vessel_inputs)
        found = [finding("src/unit.cpp", 1, KIND, "<chrono>")]

        def planted_context(context_root: Path, build: Path | None) -> runner.PluginContext:
            """Return the planted census of a build: the finding of the default unit, and none of the vessel unit."""
            return context_of(context_root, found if build is not None else [])

        spec = dataclasses.replace(heavy_include.SPEC, context_of=planted_context)
        rule = rule_ledger.rule_of(RULE)
        vessel_key = rule_ledger.Key("vessel/torch/fallback.cpp", KIND, "<chrono>")
        header_key = rule_ledger.Key("vessel/torch/fallback.h", KIND, "<chrono>")
        known = tuple(builds.values())
        request = runner.WriteRequest(root, builds["default"], more_builds=(builds["release"],), known_builds=known)
        status, text = testing.captured(lambda: counted.write(spec, rule, request))
        kept = rule_ledger.read(rule, root).expected()
        expect(
            f"a reduce with no vessel build keeps the row of the unit that only the vessel build lists, and the row of "
            f"a header beside it: {kept} {text}",
            status == 0 and kept.get(vessel_key) == 1 and kept.get(header_key) == 1,
        )
        with_vessel = runner.WriteRequest(
            root,
            builds["default"],
            more_builds=(builds["release"], builds["vessel"]),
            build_targets=((builds["vessel"], ("crucible_vessel", "crucible_dispatch")),),
            known_builds=known,
        )
        status, text = testing.captured(lambda: counted.write(spec, rule, with_vessel))
        targeted = rule_ledger.read(rule, root).expected()
        expect(
            f"a reduce with a vessel build of named targets reads each finding of the vessel unit, so its row goes, and "
            f"it keeps the row of the header beside it: {targeted} {text}",
            status == 0 and vessel_key not in targeted and targeted.get(header_key) == 1,
        )
        with_full_vessel = runner.WriteRequest(
            root, builds["default"], more_builds=(builds["release"], builds["vessel"]), known_builds=known
        )
        status, text = testing.captured(lambda: counted.write(spec, rule, with_full_vessel))
        lowered = rule_ledger.read(rule, root).expected()
        expect(
            f"a reduce with a vessel build of the target all reads the vessel unit, and it lowers its row when the "
            f"count falls: {lowered} {text}",
            status == 0
            and vessel_key not in lowered
            and header_key not in lowered
            and lowered.get(rule_ledger.Key("src/unit.cpp", KIND, "<chrono>")) == 1,
        )
        expect(
            "a build of named targets reads those targets, and each other build reads the target all",
            with_vessel.targets_of(builds["vessel"]) == ("crucible_vessel", "crucible_dispatch")
            and with_vessel.targets_of(builds["default"]) == runner.ALL_TARGETS,
        )


def read_unit_cases(expect: testing.Expect) -> None:
    """Check that a reduce lowers the row of a unit that it read, also when the folder holds an unread unit.

    The default build lists src/unit.cpp and test/unit.cpp, and the vessel build lists test/vessel_unit.cpp and
    vessel/torch/fallback.cpp too.  Each unit of the default build gives one finding, and its row holds five.  The
    write of the reduce lowers the two rows to one.  The rows of the unread units, of a header beside one, and of the
    folder of one keep their value.
    """
    with tempfile.TemporaryDirectory(prefix="counted-read-") as work:
        root = Path(work)
        read = ("src/unit.cpp", "test/unit.cpp")
        kept = ("test/shared.h", "test/vessel_unit.cpp", "vessel/torch/fallback.cpp", "vessel/torch/record.h")
        plant_tree(root, "".join(f"{name} | heavy-include | 5 | <chrono> | -\n" for name in sorted((*read, *kept))))
        for name in (*read, *kept):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text("#include <chrono>\n", encoding="utf-8")
        builds = {name: root / f"build-{name}" for name in ("default", "release", "vessel")}
        for name, build in builds.items():
            build.mkdir()
            units = (*read, "test/vessel_unit.cpp", "vessel/torch/fallback.cpp") if name == "vessel" else read
            compdb.plant(
                build,
                [
                    {"directory": str(build), "file": str(root / unit), "command": f"c++ -c {unit}", "output": "u.o"}
                    for unit in units
                ],
            )
        found = [finding(name, 1, KIND, "<chrono>") for name in read]

        def planted_context(context_root: Path, build: Path | None) -> runner.PluginContext:
            """Return the planted census of a build: one finding of each unit that the default build lists."""
            return context_of(context_root, found if build is not None else [])

        spec = dataclasses.replace(heavy_include.SPEC, context_of=planted_context)
        rule = rule_ledger.rule_of(RULE)
        request = runner.WriteRequest(
            root, builds["default"], more_builds=(builds["release"],), known_builds=tuple(builds.values())
        )
        status, text = testing.captured(lambda: counted.write(spec, rule, request))
        after = {key.path: count for key, count in rule_ledger.read(rule, root).expected().items()}
        expect(
            f"a reduce lowers the row of a unit that it read, in a folder with no unread unit and in a folder with "
            f"one: {after} {text}",
            status == 0 and all(after.get(name) == 1 for name in read),
        )
        expect(
            f"a reduce keeps the row of an unread unit and the row of a header beside one: {after}",
            all(after.get(name) == 5 for name in kept),
        )
        is_kept = runner.kept_test(request)
        expect(
            "a reduce keeps the row of a folder that holds an unread unit, and it lowers the row of each other folder",
            is_kept is not None and is_kept("test/") and is_kept("vessel/torch/") and not is_kept("src/"),
        )


def targeted_unit_cases(expect: testing.Expect) -> None:
    """Check that a reduce lowers the row of a unit that only the named targets of the vessel build compile.

    The vessel build of the landing gate makes the target vessel, which compiles vessel/torch/fallback.cpp.  The
    unit vessel/torch/twice.cpp has a second compile in the same build, for a target outside the vessel target, so
    the reduce does not read each of its findings.  The rows of the two units, of the header held.h beside them and of
    their folder hold five, and the header splits as in split_row_cases.  After a round that built the vessel, the row
    of fallback.cpp falls to its count, and each other row keeps its value.  After a round with no vessel build, each
    row keeps its value.
    """
    with tempfile.TemporaryDirectory(prefix="counted-targeted-") as work:
        root = Path(work)
        fallback, twice, header = "vessel/torch/fallback.cpp", "vessel/torch/twice.cpp", "vessel/torch/held.h"
        rows = (
            f"{fallback} | heavy-include | 5 | <chrono> | -\n{header} | heavy-include | 3 | <chrono> | -\n"
            f"{twice} | heavy-include | 5 | <chrono> | -\nvessel/torch/ | heavy-include | 9 | <chrono> | -\n"
        )
        plant_tree(root, rows)
        for name in ("src/unit.cpp", fallback, twice, header):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text("#include <chrono>\n", encoding="utf-8")
        builds = {name: root / f"build-{name}" for name in ("default", "release", "vessel")}
        compiles = {
            "default": (("src/unit.cpp", "unit.o"),),
            "release": (("src/unit.cpp", "unit.o"),),
            "vessel": (
                ("src/unit.cpp", "unit.o"),
                (fallback, "fallback.o"),
                (twice, "twice.o"),
                (twice, "twice_tool.o"),
            ),
        }
        for name, build in builds.items():
            build.mkdir()
            compdb.plant(
                build,
                [
                    {
                        "directory": str(build),
                        "file": str(root / unit),
                        "command": f"c++ -c {unit}",
                        "output": str(build / out),
                    }
                    for unit, out in compiles[name]
                ],
            )
        plant_inputs(builds["vessel"], {"vessel": ("fallback.o", "twice.o")})
        found = {
            builds["default"]: [finding(header, 1, KIND, "<chrono>")],
            builds["vessel"]: [
                finding(fallback, 1, KIND, "<chrono>"),
                finding(fallback, 2, KIND, "<chrono>"),
                finding(twice, 1, KIND, "<chrono>"),
                finding(header, 2, KIND, "<chrono>"),
                finding(header, 3, KIND, "<chrono>"),
            ],
        }

        def planted_context(context_root: Path, build: Path | None) -> runner.PluginContext:
            """Return the planted census of a build: one header finding in the default build, five in the vessel."""
            return context_of(context_root, found.get(build, []) if build is not None else [])

        spec = dataclasses.replace(heavy_include.SPEC, context_of=planted_context)
        rule = rule_ledger.rule_of(RULE)
        known = tuple(builds.values())
        without = runner.WriteRequest(root, builds["default"], more_builds=(builds["release"],), known_builds=known)
        status, text = testing.captured(lambda: counted.write(spec, rule, without))
        idle = {key.path: count for key, count in rule_ledger.read(rule, root).expected().items()}
        expect(
            f"a reduce of a round with no vessel build keeps each row of the vessel units: {idle} {text}",
            status == 0 and idle.get(fallback) == 5 and idle.get(twice) == 5 and idle.get(header) == 3,
        )
        with_vessel = runner.WriteRequest(
            root,
            builds["default"],
            more_builds=(builds["release"], builds["vessel"]),
            build_targets=((builds["vessel"], ("vessel",)),),
            known_builds=known,
        )
        status, text = testing.captured(lambda: counted.write(spec, rule, with_vessel))
        after = {key.path: count for key, count in rule_ledger.read(rule, root).expected().items()}
        expect(
            f"a reduce of a round with the vessel build lowers the row of a unit that only the vessel targets compile: "
            f"{after} {text}",
            status == 0 and after.get(fallback) == 2,
        )
        expect(
            f"it keeps the row of a unit with a second compile outside the targets, of the split header and of the "
            f"folder: {after}",
            after.get(twice) == 5 and after.get(header) == 3 and after.get("vessel/torch/") == 9,
        )


def split_row_cases(expect: testing.Expect) -> None:
    """Check that a reduce keeps a row whose findings split between a full build and a build of named targets.

    The row of the header vessel/torch/held.h holds three findings in a full vessel build.  The default build counts
    one of them through a test unit that includes the header.  The vessel build of named targets counts the two that
    the vessel unit gives.  No build of the reduce counts three, so the largest count is two.  On the old code the
    reduce lowered the row to two, and the next full vessel build refused it.
    """
    with tempfile.TemporaryDirectory(prefix="counted-split-") as work:
        root = Path(work)
        header = "vessel/torch/held.h"
        plant_tree(root, f"{header} | heavy-include | 3 | <chrono> | -\n")
        for name in ("test/held_test.cpp", "vessel/torch/fallback.cpp", header):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text("#include <chrono>\n", encoding="utf-8")
        builds = {name: root / f"build-{name}" for name in ("default", "vessel")}
        listed = {"default": ("test/held_test.cpp",), "vessel": ("test/held_test.cpp", "vessel/torch/fallback.cpp")}
        for name, build in builds.items():
            build.mkdir()
            compdb.plant(
                build,
                [
                    {
                        "directory": str(build),
                        "file": str(root / unit),
                        "command": f"c++ -c {unit}",
                        "output": object_name(unit),
                    }
                    for unit in listed[name]
                ],
            )
        vessel_inputs = {"crucible_vessel": (), "crucible_dispatch": (object_name("vessel/torch/fallback.cpp"),)}
        plant_inputs(builds["vessel"], vessel_inputs)
        found = {
            builds["default"]: [finding(header, 1, KIND, "<chrono>")],
            builds["vessel"]: [finding(header, 2, KIND, "<chrono>"), finding(header, 3, KIND, "<chrono>")],
        }

        def planted_context(context_root: Path, build: Path | None) -> runner.PluginContext:
            """Return the planted census of a build: one header finding in the default build, two in the vessel."""
            return context_of(context_root, found.get(build, []) if build is not None else [])

        spec = dataclasses.replace(heavy_include.SPEC, context_of=planted_context)
        rule = rule_ledger.rule_of(RULE)
        key = rule_ledger.Key(header, KIND, "<chrono>")
        request = runner.WriteRequest(
            root,
            builds["default"],
            more_builds=(builds["vessel"],),
            build_targets=((builds["vessel"], ("crucible_vessel", "crucible_dispatch")),),
            known_builds=tuple(builds.values()),
        )
        status, text = testing.captured(lambda: counted.write(spec, rule, request))
        kept = rule_ledger.read(rule, root).expected()
        expect(
            f"a reduce keeps a row of three findings that split as one in the default build and two in the vessel "
            f"build of named targets: {kept} {text}",
            status == 0 and kept.get(key) == 3,
        )


def by_folder(context: runner.PluginContext) -> list[check_report.Finding]:
    """Return the findings of the rule heavy-include with the folder of each file as its path, as a rule with folder
    rows gives them."""
    return [dataclasses.replace(item, path=directory_of(item.path)) for item in heavy_include.findings(context)]


def shared_folder_cases(expect: testing.Expect) -> None:
    """Check the row of a folder with a unit that only the named targets of the vessel build read (the shared folders).

    The default build reads test/plain.cpp, and the vessel targets read vessel/torch/fallback.cpp and
    test/vessel_unit.cpp.  Both read the header vessel/torch/held.h.  The default build counts one finding in it, and
    the vessel targets count two different ones, so a build of the whole vessel counts three.  No build of the reduce
    reads the fixture test/vessel_neg/fixture.cpp.
    """
    with tempfile.TemporaryDirectory(prefix="counted-shared-") as work:
        root = Path(work)
        plain, fallback, header = "test/plain.cpp", "vessel/torch/fallback.cpp", "vessel/torch/held.h"
        targeted, unread = (fallback, "test/vessel_unit.cpp"), "test/vessel_neg/fixture.cpp"
        rows = (
            "test/ | heavy-include | 5 | <chrono> | -\ntest/vessel_neg/ | heavy-include | 4 | <chrono> | -\n"
            "vessel/torch/ | heavy-include | 5 | <chrono> | -\nvessel/torch/ | heavy-include | 2 | <regex> | -\n"
        )
        plant_tree(root, rows)
        for name in (plain, header, *targeted, unread):
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text("#include <chrono>\n", encoding="utf-8")
        builds = {name: root / f"build-{name}" for name in ("default", "vessel")}
        listed = {"default": (plain,), "vessel": (plain, *targeted, unread)}
        for name, build in builds.items():
            build.mkdir()
            compdb.plant(
                build,
                [
                    {
                        "directory": str(build),
                        "file": str(root / unit),
                        "command": f"c++ -c {unit}",
                        "output": object_name(unit),
                    }
                    for unit in listed[name]
                ],
            )
        plant_inputs(builds["vessel"], {"vessel": tuple(map(object_name, targeted))})
        found = {
            builds["default"]: [finding(plain, 1, KIND, "<chrono>"), finding(header, 1, KIND, "<chrono>")],
            builds["vessel"]: [finding(header, 2, KIND, "<chrono>"), finding(header, 3, KIND, "<chrono>")],
        }

        def planted_context(context_root: Path, build: Path | None) -> runner.PluginContext:
            """Return the planted census of a build."""
            return context_of(context_root, found.get(build, []) if build is not None else [])

        spec = dataclasses.replace(heavy_include.SPEC, context_of=planted_context, findings=by_folder)
        rule = rule_ledger.rule_of(RULE)
        request = runner.WriteRequest(
            root,
            builds["default"],
            more_builds=(builds["vessel"],),
            build_targets=((builds["vessel"], ("vessel",)),),
            known_builds=tuple(builds.values()),
        )

        def reduced() -> tuple[int, str, dict[tuple[str, str], int]]:
            """Run the reduce, and return its status, its text and the count of each row."""
            status, text = testing.captured(lambda: counted.write(spec, rule, request))
            counts = rule_ledger.read(rule, root).expected()
            return status, text, {(key.path, key.entity): count for key, count in counts.items()}

        status, text, after = reduced()
        expect(
            f"the row of a folder falls to the sum of a full build and of the named targets, which both read one header "
            f"with different findings, and not to the largest count: {after} {text}",
            status == 0 and after.get(("vessel/torch/", "<chrono>")) == 3,
        )
        expect(
            f"the row of a folder with a unit that no build reads keeps its value: {after}",
            after.get(("test/vessel_neg/", "<chrono>")) == 4,
        )
        expect(
            f"an unread unit of a subfolder does not keep the row of a folder whose units are all read: {after}",
            after.get(("test/", "<chrono>")) == 1,
        )
        expect(
            f"a row that no configuration counts goes, and one line names it: {text}",
            ("vessel/torch/", "<regex>") not in after
            and text.count(runner.NOTE) == 1
            and f"{runner.NOTE}heavy-include: the row of vessel/torch/ with heavy-include <regex> goes" in text,
        )
        status, text, again = reduced()
        expect(
            f"a second reduce changes no row and writes no line of a gone row: {again}",
            status == 0 and again == after and runner.NOTE not in text,
        )
        found[builds["vessel"]] += [finding(header, line, KIND, "<chrono>") for line in (4, 5)]
        status, text, risen = reduced()
        expect(
            f"a count of one build above the row of a shared folder is still an error: {status} {text}",
            status == 1 and risen == after,
        )


def seal_cases(expect: testing.Expect) -> None:
    """Check the seal rows of the rule detsafe-ledger: a missing root, a ledger directory that a row does not seal."""
    with tempfile.TemporaryDirectory(prefix="counted-") as work:
        root = Path(work)
        (root / "include" / "crucible" / "ledger").mkdir(parents=True)
        (root / "include" / "fixy" / "deep" / "ledger").mkdir(parents=True)
        (root / "include" / "crucible" / "Root.h").write_text("#pragma once\n", encoding="utf-8")
        table = root / detsafe_ledger.TABLE
        table.parent.mkdir(parents=True)
        prefixes = "include/crucible/ledger/ include/fixy/ledger/ include/fixy/deep/ledger/"
        table.write_text(f"seal include/crucible/Root.h {prefixes}\n", encoding="utf-8")
        expect(
            "a seal row of each ledger directory and of each project root has no problem",
            detsafe_ledger.seal_problems(root) == [],
        )
        table.write_text(
            "seal include/crucible/Root.h include/crucible/ledger/ include/fixy/ledger/\n"
            f"seal include/crucible/Gone.h {prefixes}\n",
            encoding="utf-8",
        )
        problems = [item.message for item in detsafe_ledger.seal_problems(root)]
        expect(
            "a row that does not seal a ledger directory of the tree is a problem",
            any("does not seal include/fixy/deep/ledger/" in text for text in problems),
        )
        expect(
            "a row with a root that the tree does not hold is a problem",
            any("the tree does not hold it" in text for text in problems),
        )
        table.write_text("quarantine include/crucible/\n", encoding="utf-8")
        expect(
            "a table with no seal row is a problem",
            any("no seal row" in item.message for item in detsafe_ledger.seal_problems(root)),
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            key_cases,
            verdict_cases,
            write_cases,
            build_cases,
            unread_unit_cases,
            read_unit_cases,
            targeted_unit_cases,
            split_row_cases,
            shared_folder_cases,
            seal_cases,
        ),
    )
