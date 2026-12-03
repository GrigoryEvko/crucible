"""The test of `loop gauge --plugin` (assay.loop.gauge_plugin).

`guard selftest tests.loop.test_gauge_plugin` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The cases hold the words of each form of a compile, the choice of a unit in a planted compile database, the medians and
the spreads, the names and the files of the debug information, the read of a planted text of perf script, of addr2line
and of perf report, the attribution with the wrapper of the parse, the tables, a record that goes to JSON and back, and
the rounds and the rank of a planted compiler.  No case runs perf or the real compiler.
"""

import argparse
import json
import re
import tempfile
from collections import Counter
from collections.abc import Callable
from pathlib import Path

from assay.core import testing
from assay.guard.engines.plugin import runner as plugin_runner
from assay.loop import gauge_plugin
from assay.readers import compdb

PLUGIN = "/planted/build/quarantine/crucible_quarantine.so"
ROOT_WORD = f"{gauge_plugin.ROOT_ARGUMENT}/planted"
PLUGIN_WORDS = ("-DCRUCIBLE_QUARANTINE_ACTIVE", f"-fplugin={PLUGIN}", ROOT_WORD)
# A planted compiler: it appends its words to the file words.log beside it, writes the object of -o, and exits with 3
# when its words hold the word "-DFAIL".
COMPILER = """
import pathlib, sys
words = sys.argv[1:]
log = pathlib.Path(__file__).with_name("words.log")
with log.open("a", encoding="utf-8") as handle:
    handle.write(" ".join(words) + "\\n")
if "-o" in words:
    pathlib.Path(words[words.index("-o") + 1]).write_bytes(b"")
sys.exit(3 if "-DFAIL" in words else 0)
"""
# Two samples of the compiler and one of the driver, as perf script --no-inline -F comm,period,ip,dsoff gives them.
SCRIPT = f"""cc1plus        100
\t    7f00000010 (/usr/lib64/libc.so.6+0x10)
\t    7f00000020 ({PLUGIN}+0x200)
\t    7f00000030 ({PLUGIN}+0x300)
\t          400000 (/opt/gcc/cc1plus+0x400)

cc1plus         50
\t    7f00000040 ({PLUGIN}+0x500)
\t          400010 (/opt/gcc/cc1plus+0x410)

g++-16p          7
\t          410000 (/opt/gcc/g++-16p+0x10)
"""
# The inline chains of four addresses, as addr2line -a -i -f -C gives them.
ADDR2LINE = """0x0000000000000100
crucible_plugin::sealed_parent(tree_node*)
././plugin.h:40
crucible_plugin::(anonymous namespace)::is_in_sealed_namespace(tree_node*)
././include.cpp:766
0x0000000000000200
crucible_plugin::(anonymous namespace)::parse_and_walk()
././plugin.cpp:827
0x0000000000000300
std::vector<int, std::allocator<int> >::push_back(int const&)
/opt/gcc/include/c++/16/bits/stl_vector.h:1200
0x0000000000000400
??
??:0
"""
STATS = """Aggregated stats:
           TOTAL events:      37904
            LOST events:          2  ( 0.0%)
          SAMPLE events:      10096  (26.6%)
    LOST_SAMPLES events:          1  ( 0.0%)
cc1plus stats:
            LOST events:          9
    LOST_SAMPLES events:          8
"""
GIGA = 1_000_000_000
# A name of a template instance whose arguments hold a scope and a parameter list.
TEMPLATE_NAME = "visit<crucible_plugin::A::b(tree)::<lambda(tree)> >"


def compile_entry(directory: Path, source: str, words: list[str], output: str) -> dict[str, object]:
    """Return a row of a planted compile database: the compile of `source` in `directory` into `output`."""
    command = " ".join([*words, "-c", source, "-o", output])
    return {
        "directory": str(directory),
        "file": str(directory / source),
        "output": str(directory / output),
        "command": command,
    }


def is_refused(error: type[Exception], action: Callable[..., object], *arguments: object) -> bool:
    """Tell if a call of `action` with `arguments` raises `error`."""
    try:
        action(*arguments)
    except error:
        return True
    return False


def form_cases(expect: testing.Expect) -> None:
    """Hold the words of the full form, of the form with no plugin and of the parse form."""
    words = ("g++", *PLUGIN_WORDS, "-O1", "-MD", "-MT", "unit.o", "-MF", "unit.o.d", "-c", "unit.cpp", "-o", "unit.o")
    full = gauge_plugin.full_words(words, "/scratch/unit.o")
    expect(
        "the full form keeps -c and each flag, drops the dependency options and the object of the build, and writes "
        "the object into the scratch directory",
        full == ["g++", *PLUGIN_WORDS, "-O1", "-c", "unit.cpp", "-o", "/scratch/unit.o"],
    )
    expect(
        "the form with no plugin drops -fplugin=, each plugin argument and CRUCIBLE_QUARANTINE_ACTIVE, and no other word",
        gauge_plugin.without_plugin(full) == ["g++", "-O1", "-c", "unit.cpp", "-o", "/scratch/unit.o"],
    )
    parse = gauge_plugin.Compile("/planted", words, "/planted/unit.o", True)
    with_plugin = gauge_plugin.form_words(parse, gauge_plugin.PLUGIN_FORM, Path("/scratch"))
    bare = gauge_plugin.form_words(parse, gauge_plugin.NONE_FORM, Path("/scratch"))
    expect(
        "the parse form is the parse of loop syntax: no -c, -fsyntax-only, and the report directory of the plugin",
        "-fsyntax-only" in with_plugin
        and "-c" not in with_plugin
        and f"{plugin_runner.PLUGIN_ARGUMENT}out=/scratch" in with_plugin,
    )
    expect(
        "the parse form with no plugin has no plugin word, also no report directory",
        "-fsyntax-only" in bare and not any(gauge_plugin.is_plugin_word(word) for word in bare),
    )
    expect(
        "the plugin and the root of a compile come from its words",
        gauge_plugin.plugin_of(words) == PLUGIN
        and gauge_plugin.root_of(words) == "/planted"
        and gauge_plugin.plugin_of(("g++", "-c")) == "",
    )


def unit_cases(expect: testing.Expect) -> None:
    """Hold the choice of the compile of a unit, and the read of a word of --unit."""
    with tempfile.TemporaryDirectory(prefix="gauge-plugin-") as work:
        build = Path(work)
        rows = [
            compile_entry(build, "a/unit.cpp", ["g++", *PLUGIN_WORDS], "a/unit.cpp.o"),
            compile_entry(build, "b/unit.cpp", ["g++", *PLUGIN_WORDS], "b/unit.cpp.o"),
            compile_entry(build, "c/bare.cpp", ["g++"], "c/bare.cpp.o"),
        ]
        compdb.plant(build, rows)
        found = gauge_plugin.find_compile(build, "a/unit.cpp.o", False)
        expect(
            "an end of an object path that names one compile gives that compile",
            found.object_path == str(build / "a/unit.cpp.o") and not found.is_parse,
        )
        for suffix, reason in (("unit.cpp.o", "two compiles"), ("z.cpp.o", "no compile"), ("bare.cpp.o", "no plugin")):
            expect(
                f"an end of an object path with {reason} is refused",
                is_refused(gauge_plugin.GaugeError, gauge_plugin.find_compile, build, suffix, False),
            )
    unit = gauge_plugin.parsed_unit("build-vessel:crucible_dispatch_register_0.dir/register.cpp.o")
    expect(
        "a word BUILD:OBJECT gives the unit and its key",
        unit.build == "build-vessel" and unit.key == "build-vessel:crucible_dispatch_register_0.dir/register.cpp.o",
    )
    for text in ("register.cpp.o", ":x.o", "build:", "a/b:x.o"):
        expect(
            f"the word {text!r} of --unit is refused",
            is_refused(argparse.ArgumentTypeError, gauge_plugin.parsed_unit, text),
        )


def run_of(form: str, wall_s: float, instructions: int, system_s: float = 0.0) -> gauge_plugin.Run:
    """Return a planted run of a form."""
    return gauge_plugin.Run(form, 0, wall_s, wall_s, instructions, 1.0, system_s)


def statistic_cases(expect: testing.Expect) -> None:
    """Hold the median, the spread and the plugin part of the runs of a unit."""
    spread = gauge_plugin.spread_of([10.0, 12.0, 11.0])
    expect(
        "the median of three values is the middle value, and the spread is the range over the median",
        spread.median == 11.0 and abs(spread.spread - 2.0 / 11.0) < 1e-12,
    )
    expect("no value gives a median and a spread of 0", gauge_plugin.spread_of([]) == gauge_plugin.Spread(0.0, 0.0))
    runs = [
        run_of(gauge_plugin.NONE_FORM, 10.0, 60 * GIGA),
        run_of(gauge_plugin.PLUGIN_FORM, 13.0, 66 * GIGA),
        run_of(gauge_plugin.NONE_FORM, 11.0, 60 * GIGA),
        run_of(gauge_plugin.PLUGIN_FORM, 12.0, 66 * GIGA),
        run_of(gauge_plugin.NONE_FORM, 12.0, 60 * GIGA),
        run_of(gauge_plugin.PLUGIN_FORM, 14.0, 66 * GIGA),
    ]
    summary = gauge_plugin.summary_of(runs)
    expect(
        "the plugin part of the wall time is the median with the plugin less the median with no plugin",
        summary.part_s == 2.0 and summary.plugin_wall.median == 13.0,
    )
    expect("the plugin part of the instructions is in G", abs(summary.part_g - 6.0) < 1e-9)


def name_cases(expect: testing.Expect) -> None:
    """Hold the bare name of a function, the file of the plugin of a debug path, and the names of the wrappers."""
    for name, bare in (
        ("crucible_plugin::(anonymous namespace)::parse_and_walk()", "parse_and_walk"),
        ("parse_and_walk", "parse_and_walk"),
        ("crucible_plugin::qualified_name[abi:cxx11](tree_node*)", "qualified_name[abi:cxx11]"),
        (f"{TEMPLATE_NAME}(tree_node*)", TEMPLATE_NAME),
        ("crucible_plugin::read_bytes(char const*) [clone .constprop.0]", "read_bytes"),
    ):
        expect(f"the bare name of {name!r} is {bare!r}", gauge_plugin.bare_name(name) == bare)
    expect(
        "a relative debug path names a file of the plugin, and an absolute path or ?? names none",
        gauge_plugin.plugin_source("././include.cpp") == "include.cpp"
        and gauge_plugin.plugin_source("./plugin.h") == "plugin.h"
        and gauge_plugin.plugin_source("/opt/gcc/include/tree.h") is None
        and gauge_plugin.plugin_source("??") is None,
    )
    with tempfile.TemporaryDirectory(prefix="gauge-plugin-") as work:
        sources = Path(work)
        hook = "void f() {\n    lang_hooks.parse_file = parse_and_walk;\n}\n"
        (sources / "plugin.cpp").write_text(hook, encoding="utf-8")
        (sources / "include.cpp").write_text("// lang_hooks.parse_file is the hook of the parse\n", encoding="utf-8")
        (sources / "plugin.h").write_text("    lang_hooks.other = not_a_source_file;\n", encoding="utf-8")
        expect(
            "the wrappers are the names of each statement lang_hooks.HOOK = NAME of a .cpp of the plugin",
            gauge_plugin.hook_names(sources) == frozenset({"parse_and_walk"}),
        )


def read_cases(expect: testing.Expect) -> None:
    """Hold the read of the texts of perf script, of addr2line and of perf report --stats."""
    found, count = gauge_plugin.read_samples(SCRIPT.splitlines(keepends=True), PLUGIN)
    expect(
        "a leaf frame of the plugin keeps its offset, a caller frame gets its offset less one, and each sample "
        "keeps its process and its period",
        found == Counter({("cc1plus", (0x1FF, 0x2FF)): 100, ("cc1plus", (0x500,)): 50, ("g++-16p", ()): 7}),
    )
    expect("the read counts each sample, also the last one with no empty line after it", count == 3)
    chains = gauge_plugin.read_chains(ADDR2LINE)
    expect(
        "the chain of an address holds each function from the innermost, with the file of its body",
        chains[0x100]
        == (
            ("crucible_plugin::sealed_parent(tree_node*)", "././plugin.h"),
            ("crucible_plugin::(anonymous namespace)::is_in_sealed_namespace(tree_node*)", "././include.cpp"),
        ),
    )
    expect("an address that addr2line does not know has the chain ??", chains[0x400] == (("??", "??"),))
    expect(
        "the lost records and the lost samples come from the first block of the stats",
        gauge_plugin.read_lost(STATS) == (2, 1),
    )


def wrapper_cases(expect: testing.Expect) -> None:
    """Hold the attribution of the samples, with the rule of the wrapper of the parse."""
    chains = gauge_plugin.read_chains(ADDR2LINE)
    hooks = frozenset({"parse_and_walk"})
    found: Counter[tuple[str, tuple[int, ...]]] = Counter()
    # The parse of GCC under the wrapper: the innermost plugin function is the wrapper.
    found[("cc1plus", (0x200,))] += 1000
    # A plugin function inside the wrapper: the helper of plugin.h inlined into include.cpp.
    found[("cc1plus", (0x100, 0x200))] += 300
    # Library code of the plugin with no plugin file in its chain.
    found[("cc1plus", (0x300,))] += 20
    # The work of the compiler with no plugin frame, and a sample of the driver.
    found[("cc1plus", ())] += 500
    found[("g++-16p", ())] += 7
    profile = gauge_plugin.Profile()
    gauge_plugin.attribute(found, chains, hooks, profile)
    expect(
        "a sample whose innermost plugin function is the wrapper is the work of GCC, apart from the plugin",
        profile.wrapper == 1000,
    )
    expect(
        "a sample with a plugin function inside the wrapper is the work of the plugin",
        profile.plugin == 320 and profile.sources["include.cpp"] == 300,
    )
    expect(
        "the source of a sample is the innermost function in a .cpp, and its function is the innermost plugin "
        "function, plugin.h too",
        profile.functions[("crucible_plugin::sealed_parent(tree_node*)", "plugin.h")] == 300,
    )
    expect(
        "a sample in library code of the plugin with no plugin file goes to the library source",
        profile.sources[gauge_plugin.LIBRARY_SOURCE] == 20,
    )
    expect(
        "the total holds each process, and the compiler holds only cc1plus",
        profile.total == 1827 and profile.compiler == 1820,
    )
    no_hooks = gauge_plugin.Profile()
    gauge_plugin.attribute(found, chains, frozenset(), no_hooks)
    expect(
        "with no wrapper, the parse under parse_and_walk goes to plugin.cpp",
        no_hooks.wrapper == 0 and no_hooks.sources["plugin.cpp"] == 1000,
    )


def planted_results() -> list[gauge_plugin.UnitResult]:
    """Return two planted results: one with runs and a profile, and one with a problem."""
    runs = [
        run_of(gauge_plugin.NONE_FORM, 10.0, 60 * GIGA, 1.25),
        run_of(gauge_plugin.PLUGIN_FORM, 12.0, 66 * GIGA, 1.75),
    ]
    profile = gauge_plugin.Profile(
        records=1,
        samples=40,
        lost_records=1,
        lost_samples=2,
        total=1000,
        compiler=900,
        plugin=250,
        wrapper=400,
        sources=Counter({"include.cpp": 200, "route.cpp": 50}),
        functions=Counter({("is_in_sealed_namespace", "include.cpp"): 200}),
    )
    measured = gauge_plugin.UnitResult(gauge_plugin.Unit("build", "Vigil.cpp.o"), "src/Vigil.cpp.o", runs, profile)
    failed = gauge_plugin.UnitResult(gauge_plugin.Unit("build-vessel", "register.cpp.o"), problem="no build")
    return [measured, failed]


def table_cases(expect: testing.Expect) -> None:
    """Hold the tables of the units, of the sources and of the functions, and the compare."""
    results = planted_results()
    units = gauge_plugin.units_table(results)
    expect(
        "the row of a unit gives the medians, the part in seconds and in G, the part of the system time, the perf part "
        "and the lost samples",
        "2.00" in units[1]
        and "6.00" in units[1]
        and " 0.50 " in units[1]
        and "25.0%" in units[1]
        and "1/2" in units[1]
        and units[1].endswith("build:Vigil.cpp.o"),
    )
    expect("a unit with a problem gives its problem", units[2].endswith("build-vessel:register.cpp.o: no build"))
    expect(
        "the ms of a source are its part of the cycles times the wall p50 with the plugin",
        gauge_plugin.source_ms(results[0]) == {"include.cpp": 2400.0, "route.cpp": 600.0},
    )
    sources = gauge_plugin.sources_table(results)
    expect(
        "the sources table has a row for each source, the largest first, and - for a unit with no profile",
        sources[1].split() == ["include.cpp", "2400", "-"] and sources[2].split() == ["route.cpp", "600", "-"],
    )
    before = {"build:Vigil.cpp.o": {"include.cpp": 3000.0, "linear.cpp": 10.0}}
    change = gauge_plugin.sources_table(results, before)
    expect(
        "a compare gives the change of each source, also of a source that the new run does not have",
        [line.split() for line in change[1:]]
        == [["include.cpp", "-600", "-"], ["route.cpp", "+600", "-"], ["linear.cpp", "-10", "-"]],
    )
    functions = gauge_plugin.functions_table(1, results[0])
    expect(
        "the functions table gives the ms, the part, the file and the function",
        functions[2].split() == ["2400", "20.00%", "include.cpp", "is_in_sealed_namespace"],
    )
    earlier_runs = [run_of(gauge_plugin.NONE_FORM, 10.0, 60 * GIGA), run_of(gauge_plugin.PLUGIN_FORM, 13.0, 67 * GIGA)]
    earlier = gauge_plugin.UnitResult(results[0].unit, "src/Vigil.cpp.o", earlier_runs)
    compared = gauge_plugin.compare_table(results, {earlier.unit.key: earlier})
    expect(
        "the compare of the units gives the part before, after and the change",
        compared[1].split()[:7] == ["1", "3.00", "2.00", "-1.00", "7.00", "6.00", "-1.00"],
    )
    expect("a unit with no numbers on a side gives no compare", "no compare" in compared[2])


def record_cases(expect: testing.Expect) -> None:
    """Hold a record that goes to JSON and back."""
    results = planted_results()
    with tempfile.TemporaryDirectory(prefix="gauge-plugin-") as work:
        path = Path(work) / "record.json"
        path.write_text(json.dumps(gauge_plugin.record_of(Path(work), results, ("1.0", "2.0"))), encoding="utf-8")
        read = gauge_plugin.read_record(path)
        expect(
            "a record gives each unit again, with its runs, its profile and its problem",
            read["build:Vigil.cpp.o"] == results[0] and read["build-vessel:register.cpp.o"] == results[1],
        )
        path.write_text(json.dumps({"format": 99, "units": []}), encoding="utf-8")
        expect(
            "a record of a different format is refused",
            is_refused(gauge_plugin.GaugeError, gauge_plugin.read_record, path),
        )


def compiler_cases(expect: testing.Expect) -> None:
    """Hold the rounds of a unit and the rank with a planted compiler."""
    with tempfile.TemporaryDirectory(prefix="gauge-plugin-") as work:
        tree = Path(work)
        build = tree / "build"
        build.mkdir()
        compiler = testing.planted_program(tree, "cc", COMPILER)
        rows = [
            compile_entry(build, "test/x.cpp", [compiler, *PLUGIN_WORDS, "-MD", "-MF", "x.d"], "x.cpp.o"),
            compile_entry(build, "test/y.cpp", [compiler, *PLUGIN_WORDS, "-DFAIL"], "y.cpp.o"),
        ]
        compdb.plant(build, rows)
        [result] = gauge_plugin.measure_unit([tree], gauge_plugin.Unit("build", "x.cpp.o"), 2, 0)
        logged = (tree / "words.log").read_text(encoding="utf-8").splitlines()
        expect(
            "two rounds give two compiles with no plugin and two with the plugin, in turns, each with the exit 0",
            not result.problem
            and [run.form for run in result.runs] == ["none", "plugin"] * 2
            and all(run.exit_code == 0 for run in result.runs),
        )
        expect(
            "the compile with no plugin has no plugin word, and no compile writes the dependency file of the build",
            "-fplugin=" not in logged[0]
            and f"-fplugin={PLUGIN}" in logged[1]
            and not any("-MD" in line for line in logged),
        )
        [failed] = gauge_plugin.measure_unit([tree], gauge_plugin.Unit("build", "y.cpp.o"), 1, 1)
        expect(
            "a compile that fails gives a problem, and no perf record",
            "not 0" in failed.problem and failed.profile is None,
        )
        tasks = gauge_plugin.rank_tasks(tree, build, re.compile(gauge_plugin.RANK_MATCH))
        expect(
            "the rank takes each matched unit that loads the plugin",
            [task.source for task in tasks] == ["build/test/x.cpp", "build/test/y.cpp"],
        )
        rows_of_rank = [gauge_plugin.rank_one(task) for task in tasks]
        expect(
            "a unit of the rank gives the exit of each form",
            [(row.none_exit, row.plugin_exit) for row in rows_of_rank] == [(0, 0), (3, 3)],
        )
        table = gauge_plugin.rank_table(rows_of_rank, 5)
        expect(
            "the rank names each unit that does not compile",
            table[0].startswith("1 units compile") and table[-1].startswith("FAILED build/test/y.cpp"),
        )
    expect(
        "a negative fixture and a witness fixture are no unit of a rank",
        gauge_plugin.is_fixture("test/fixy/neg/a.cpp")
        and gauge_plugin.is_fixture("test/vigil_neg/a.cpp")
        and gauge_plugin.is_fixture("test/witness/a.cpp")
        and gauge_plugin.is_fixture("test/layer/neg_layer_foundation_names_fixy.cpp")
        and not gauge_plugin.is_fixture("test/fixy/a.cpp"),
    )


def pair_cases(expect: testing.Expect) -> None:
    """Hold the rounds of a unit in two trees, with a planted compiler that logs the plugin of each compile."""
    with tempfile.TemporaryDirectory(prefix="gauge-plugin-") as work:
        root = Path(work)
        compiler = testing.planted_program(root, "cc", COMPILER)
        trees = []
        for name in ("change", "main"):
            tree = root / name
            build = tree / "build"
            build.mkdir(parents=True)
            root_word = f"{gauge_plugin.ROOT_ARGUMENT}{tree}"
            words = [compiler, "-DCRUCIBLE_QUARANTINE_ACTIVE", f"-fplugin=/{name}.so", root_word]
            compdb.plant(build, [compile_entry(build, "test/x.cpp", words, "x.cpp.o")])
            trees.append(tree)
        change, base = gauge_plugin.measure_unit(trees, gauge_plugin.Unit("build", "x.cpp.o"), 2, 0)
        logged = [line.split() for line in (root / "words.log").read_text(encoding="utf-8").splitlines()]
        plugins = [next((word[10:] for word in words if word.startswith("-fplugin=/")), "-") for words in logged]
        expect(
            "each round compiles with no plugin, and then with the plugin of each tree, in an order that changes in "
            "each round",
            plugins == ["-", "change.so", "main.so", "-", "main.so", "change.so"],
        )
        expect(
            "the second tree takes the compile with no plugin of each round as its own, and each tree has its runs",
            [run.form for run in base.runs] == ["none", "plugin"] * 2
            and [base.runs[0], base.runs[2]] == [change.runs[0], change.runs[2]]
            and not change.problem
            and not base.problem,
        )
        expect(
            "the head of a directory that is no git work tree is unknown",
            gauge_plugin.head_of(trees[0]) == "unknown",
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    groups = (
        form_cases,
        unit_cases,
        statistic_cases,
        name_cases,
        read_cases,
        wrapper_cases,
        table_cases,
        record_cases,
        compiler_cases,
        pair_cases,
    )
    return testing.run(__name__.removeprefix("assay."), argv, groups)
