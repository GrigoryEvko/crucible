"""The test of the witness of the engine plugin (assay.guard.engines.plugin.witness), with no compiler.

The cases plant manifests, outcomes of a compile and plant directories in
throwaway trees.  They do a test of the reader of the manifest and of the
functions that compare the rows with the findings and the diagnostics.  They
also do a test of the judgement of one compile and of the tables of the white
space.  The last cases do a test of the copy of a plant, of its links and of
the status with no compiler.  A case does a test of the environment of the run of the plants.
A case does a test of the parts of the plants of a rule.

`guard selftest tests.guard.engines.plugin.test_witness` runs the test.  Each
case writes one line.  Exit 0 when each case holds, else 1.
"""

import contextlib
import io
import json
import os
import tempfile
from pathlib import Path

from assay.core import registry as rule_registry
from assay.core import rows as rows_grammar
from assay.core import ruletable, testing
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT
from assay.guard import witness as guard_witness
from assay.guard.engines.meta import runner as meta_runner
from assay.guard.engines.plugin import witness
from assay.readers import sections

# The variable that a CI runner sets, which the witness removes for the run of its plants (the environment).
CI_VARIABLE = meta_runner.PLANTED_VARIABLES[0]
MANIFEST = """# a planted manifest
compile report unit.cpp
exit report pass
finding report quarantine std-object unit.cpp:3:7 | std::vector (std::vector<int>)
finding report quarantine region unit.cpp:5:1 | PROBE: a reason
finding report quarantine opted-out unit.cpp:6:9 | raw-pointer-object int*
finding report contract-specifier contract-specifier unit.cpp:8:20 | pre

compile error unit.cpp mode=error out=no errors=report
flag error -fcontracts -I ../outside
exit error fail
error error - | failed to initialize plugin {plugin}
text error | CRUCIBLE_PRE(condition)

compile object unit.cpp stage=c stamp=00ab findings=report notes=report root=src rules=- build=build
exit object pass
missing object report
note object other.cpp:2 | quarantine: c-library-call memset

table-unit unit.cpp
table tables/bad.txt refused 2 | the layer has a second row
table tables/good.txt accepted
white-space refused
reads {repo}/utils/rule-table.txt
procedure dependencies-named
"""


def refuses(text: str) -> int | None:
    """Return the line at which parse_manifest() refuses TEXT, or None when it reads the text."""
    try:
        witness.parse_manifest(text, "witness.txt")
    except rows_grammar.RowsError as problem:
        return problem.line
    return None


def manifest_cases(expect: testing.Expect) -> None:
    """Do a test of the reader of the manifest: each row kind, the keys, the defaults and each refusal."""
    manifest = witness.parse_manifest(MANIFEST, "witness.txt")
    report, error, planted = manifest.compiles["report"], manifest.compiles["error"], manifest.compiles["object"]
    expect(
        "a compile has the default root, rules, mode and threshold of padded-list, a report and the stage S",
        report.arguments
        == (("root", "."), ("rules", "rules.txt"), ("mode", "report"), ("padded-list-limit", witness.padded_limit()))
        and report.stage == "S"
        and report.has_report
        and not report.has_object,
    )
    threshold = rule_registry.load().rules["padded-list"].threshold
    expect(
        "the default threshold of padded-list is the limit of its row of the registry",
        threshold is not None and witness.padded_limit() == f"{threshold.limit:g}",
    )
    expect(
        "a compile of a procedure gets the default threshold, and keeps a threshold that it names",
        witness.with_limit((("root", "."),)) == (("root", "."), ("padded-list-limit", witness.padded_limit()))
        and witness.with_limit((("padded-list-limit", "5"),)) == (("padded-list-limit", "5"),),
    )
    expect(
        "the flag rows of a compile keep their words in sequence",
        error.flags == ("-fcontracts", "-I", "../outside") and not error.has_report and error.errors_of == "report",
    )
    expect(
        "the value - gives no argument, and the keys stamp, build and stage c are kept",
        planted.argument("rules") == witness.NO_VALUE
        and planted.argument("root") == "src"
        and planted.argument("stamp") == "00ab"
        and planted.argument("build") == "build"
        and planted.has_object,
    )
    expect(
        "findings=OTHER adds the finding rows of OTHER to the compile",
        manifest.expected["object"].findings == manifest.expected["report"].findings
        and len(manifest.expected["report"].findings) == 4,
    )
    expect(
        "a finding row gives its rule, its kind, its place and its entity",
        manifest.expected["report"].findings[0]
        == sections.Finding("unit.cpp", 3, 7, "quarantine", "std-object", "std::vector (std::vector<int>)"),
    )
    expect(
        "the error, note, text and missing rows belong to their compiles",
        manifest.expected["error"].errors == (("-", "failed to initialize plugin {plugin}"),)
        and manifest.expected["error"].texts == ("CRUCIBLE_PRE(condition)",)
        and manifest.expected["object"].notes == (("other.cpp:2", "quarantine: c-library-call memset"),)
        and manifest.expected["object"].missing == frozenset({"report"}),
    )
    expect(
        "the table rows, the white-space row, the reads row and the procedure row",
        manifest.table_unit == "unit.cpp"
        and [(case.path, case.line, case.message) for case in manifest.tables]
        == [("tables/bad.txt", 2, "the layer has a second row"), ("tables/good.txt", 0, "")]
        and manifest.white_space == ("refused",)
        and manifest.reads == ("{repo}/utils/rule-table.txt",)
        and manifest.procedures == ("dependencies-named",),
    )
    expect(
        "a manifest with a failed compile, a refused table and a procedure states a plant",
        manifest.is_refused and manifest.has_errors,
    )
    control = witness.parse_manifest("compile a unit.cpp\nexit a pass\n", "witness.txt")
    expect(
        "a manifest with no failure, no error row and no refused table states a control",
        not control.is_refused and not control.has_errors,
    )
    judged = witness.parse_manifest("compile a unit.cpp\nexit a pass\njudge a\n", "witness.txt")
    expect(
        "a judge row names a compile whose lines the module judges, and it states a plant with no error row",
        judged.judged == ("a",) and judged.is_refused and not judged.has_errors,
    )
    with_fixtures = witness.parse_manifest("fixtures ./planted/../fixtures.txt\n", "witness.txt")
    expect(
        "a fixtures row names a file of planted fixtures in the tree, and it states a plant with no error row",
        with_fixtures.fixtures == "fixtures.txt" and with_fixtures.is_refused and not with_fixtures.has_errors,
    )
    expect(
        "each malformed manifest is refused at its line",
        [
            refuses("bogus a\n"),
            refuses("compile a unit.cpp\n"),
            refuses("compile a unit.cpp\nexit a maybe\n"),
            refuses("compile a unit.cpp\ncompile a other.cpp\nexit a pass\n"),
            refuses("exit b pass\n"),
            refuses("compile a unit.cpp out=no\nexit a pass\nfinding a quarantine std-object unit.cpp:1:1 | x\n"),
            refuses("compile a unit.cpp\nexit a pass\nfinding a quarantine std-object unit.cpp:1 | x\n"),
            refuses("compile a unit.cpp stage=Q\nexit a pass\n"),
            refuses("compile a unit.cpp color=red\nexit a pass\n"),
            refuses("compile a unit.cpp timeout=0\nexit a pass\n"),
            refuses("compile a unit.cpp root=src\nexit a pass\ncompile b unit.cpp errors=a\nexit b fail\n"),
            refuses("compile a unit.cpp findings=b\nexit a pass\ncompile b unit.cpp findings=a\nexit b pass\n"),
            refuses("compile a unit.cpp\nexit a pass\nerror a unit.cpp:x | text\n"),
            refuses("table-unit u.cpp\ntable t.txt refused 0 | text\n"),
            refuses("table t.txt accepted\n"),
            refuses("white-space refused\nwhite-space refused\ntable-unit u.cpp\n"),
            refuses("procedure no-such-procedure\n"),
            refuses("compile a unit.cpp\nexit a pass\njudge b\n"),
            refuses("compile a unit.cpp\nexit a pass\njudge a\njudge a\n"),
            refuses("compile a unit.cpp\nexit a pass\nconfiguration x86_64-release\n"),
            refuses("fixtures a.txt\nfixtures b.txt\n"),
            refuses("fixtures ../a.txt\n"),
            refuses("fixtures a.txt b.txt\n"),
        ]
        == [1, 1, 2, 2, 1, 1, 3, 1, 1, 1, 3, 1, 3, 2, 0, 2, 1, 3, 4, 3, 2, 1, 1],
    )
    expect(
        "a place FILE:* and the place - are diagnostic places",
        refuses("compile a u.cpp\nexit a fail\nerror a u.cpp:* | x\nerror a - | y\n") is None,
    )
    linked = witness.parse_manifest("link roots/b include/b\nlink roots/a/ ./include/a\n", "witness.txt")
    expect(
        "a link row gives a path and a target of the tree in their normal form, in sorted sequence",
        linked.links == (("roots/a", "include/a"), ("roots/b", "include/b")),
    )
    expect(
        "each malformed link row is refused at its line",
        [
            refuses("link roots\n"),
            refuses("link /roots include\n"),
            refuses("link roots ../outside\n"),
            refuses("link . include\n"),
            refuses("link roots include\nlink roots/ other\n"),
            refuses("link roots roots/\n"),
        ]
        == [1, 1, 1, 1, 2, 1],
    )


def finding(line: int, kind: str = "std-object", entity: str = "std::vector") -> sections.Finding:
    """Return a planted finding of unit.cpp at LINE."""
    return sections.Finding("unit.cpp", line, 1, "quarantine", kind, entity)


def comparison_cases(expect: testing.Expect) -> None:
    """Do a test of the functions that compare, of the derived diagnostics and of the paths of a text."""
    missing, unexpected = witness.finding_difference([finding(1), finding(1), finding(2)], [finding(1), finding(3)])
    expect(
        "finding_difference() counts each line and each row one time",
        missing == [finding(1), finding(2)] and unexpected == [finding(3)],
    )
    expect("equal findings give no difference", witness.finding_difference([finding(1)], [finding(1)]) == ([], []))
    given = [
        ("a.cpp:3", "quarantine: raw-pointer-object const char*; use a type"),
        ("a.cpp:3", "quarantine: raw-pointer-object char*; use a type"),
        ("b.h:9", "this region has no end"),
    ]
    rows = [
        ("a.cpp:3", "raw-pointer-object char*"),
        ("a.cpp:3", "raw-pointer-object const char*"),
        ("b.h:*", "region has no"),
    ]
    expect(
        "diagnostic_difference() pairs each row with one diagnostic, the longest text first",
        witness.diagnostic_difference(rows, given) == ([], []),
    )
    expect(
        "a row with no diagnostic is missing, and a diagnostic with no row is unexpected",
        witness.diagnostic_difference([("a.cpp:4", "x")], [("a.cpp:3", "x")])
        == ([("a.cpp:4", "x")], [("a.cpp:3", "x")]),
    )
    expect(
        "a place FILE:* holds each line of FILE and no other file",
        witness.holds_place("b.h:*", "b.h:12")
        and not witness.holds_place("b.h:*", "c.h:12")
        and witness.holds_place("-", "-")
        and not witness.holds_place("a.cpp:3", "a.cpp:4"),
    )
    contract = sections.Finding("unit.cpp", 8, 20, "contract-specifier", "contract-specifier", "pre")
    region = finding(5, "region", "PROBE: a reason")
    opted = finding(6, "opted-out", "raw-pointer-object int*")
    expect(
        "derived_errors() gives an error for each finding outside a region in the mode error, of the rule of the finding",
        witness.derived_errors([finding(3), contract, region, opted], True)
        == [
            ("unit.cpp:3", "quarantine: std-object std::vector;"),
            ("unit.cpp:8", "the 'pre' contract specifier is not permitted in this tree"),
        ],
    )
    expect(
        "derived_errors() gives an error only for a finding of a rule of each mode in the mode report",
        witness.derived_errors([finding(3), contract, region, opted], False)
        == [("unit.cpp:8", "the 'pre' contract specifier is not permitted in this tree")],
    )
    expect(
        "derived_notes() gives a note for each finding of the rule quarantine, also an opted-out one and a region",
        witness.derived_notes([finding(3), contract, region, opted])
        == [
            ("unit.cpp:3", "quarantine: std-object std::vector"),
            ("unit.cpp:5", "quarantine: region PROBE: a reason"),
            ("unit.cpp:6", "quarantine: opted-out raw-pointer-object int*"),
        ],
    )
    forged = sections.Finding("unit.cpp", 9, 8, "specialization-home", "specialization", "fixy::is_trait")
    forward = sections.Finding("unit.cpp", 11, 19, "specialization-home", "forward-declaration", "fixy::flag_v")
    expect(
        "derived_errors() gives the error of each kind of the rule specialization-home in the mode report",
        witness.derived_errors([forged, forward], False)
        == [
            ("unit.cpp:9", "this file specializes the template 'fixy::is_trait' outside its home"),
            (
                "unit.cpp:11",
                "this file declares the variable template 'fixy::flag_v' with 'extern' before its definition",
            ),
        ],
    )
    expect(
        "derived_notes() gives no note for a kind of the rule specialization-home that is an error in each mode",
        witness.derived_notes([forged, forward]) == [],
    )
    planted = sections.Finding("unit.cpp", 10, 8, "base-namespace", "declaration", "fixy::own")
    directive = sections.Finding("unit.cpp", 12, 17, "base-namespace", "using-directive", "evil")
    expect(
        "derived_errors() gives the error of each kind of the rule base-namespace in the mode report",
        witness.derived_errors([planted, directive], False)
        == [
            ("unit.cpp:10", "this file declares 'fixy::own' in a namespace of the base, outside the base"),
            ("unit.cpp:12", "this using-directive of the namespace 'evil' can change a lookup of the base"),
        ],
    )
    expect(
        "derived_notes() gives no note for a kind of the rule base-namespace",
        witness.derived_notes([planted, directive]) == [],
    )
    ended = sections.Finding("unit.cpp", 14, 19, "must-consume", "option-unconsumed", "planted::ends: held")
    discarded = sections.Finding("unit.cpp", 16, 40, "must-consume", "option-discarded", "planted::drops: temporary")
    counted = sections.Finding("unit.cpp", 18, 10, "must-consume", "unconsumed", "planted::keeps: token")
    expect(
        "derived_errors() gives the error of each sum kind of the rule must-consume in the mode report, and no error "
        "for a kind of its ledger",
        witness.derived_errors([ended, discarded, counted], False)
        == [
            ("unit.cpp:14", "a linear sum can end with a payload that no consumer took: planted::ends: held"),
            (
                "unit.cpp:16",
                "the code discards a temporary linear sum, so its payload can drop: planted::drops: temporary",
            ),
        ],
    )
    expect(
        "derived_notes() gives no note for a sum kind of the rule must-consume, and a note for a kind of its ledger",
        witness.derived_notes([ended, discarded, counted])
        == [("unit.cpp:18", "quarantine: unconsumed planted::keeps: token")],
    )
    mode_cases(expect)


def mode_cases(expect: testing.Expect) -> None:
    """Do a test of the derived diagnostics of each mode of a kind of kinds.def: each_mode, record and join_record."""
    moved = sections.Finding("unit.cpp", 20, 5, "view-escape", "moved-use", "'planted::Token' after its move")
    hidden = sections.Finding("unit.cpp", 22, 6, "view-escape", "hidden-move", "planted::take: token")
    self_move = sections.Finding("unit.cpp", 24, 9, "must-consume", "self-move", "planted::loop: token")
    try:
        errors = witness.derived_errors([moved, hidden, self_move], False)
    except KeyError as failure:
        errors = [("-", f"KeyError {failure}")]
    expect(
        "derived_errors() gives the start of the error of each kind of the rule view-escape and of the kind self-move "
        "in the mode report",
        errors
        == [
            ("unit.cpp:20", "this use reads 'planted::Token' after its move"),
            (
                "unit.cpp:22",
                (
                    "this body moves or unbinds an object of the caller that it gets through a parameter, by a "
                    "reference, a pointer or a member, and a caller in a different unit cannot see the move: "
                    "planted::take: token"
                ),
            ),
            (
                "unit.cpp:24",
                (
                    "a move assignment moves an object into itself, so the move keeps nothing that the target owes: "
                    "planted::loop: token"
                ),
            ),
        ],
    )
    forged = finding(26, "forged-tag", "foundation::core::OneOf<int, bool>")
    expect(
        "derived_notes() gives no note for the kind forged-tag of the rule quarantine, which is an error in each mode",
        witness.derived_notes([forged, moved, self_move]) == [],
    )
    compared = sections.Finding("unit.cpp", 28, 1, "syscalls", "compared", "planted::clone")
    mint = sections.Finding("a.h", 30, 1, "mint", "mint", "planted::mint_token")
    homed = sections.Finding("a.h", 32, 1, "definition-home", "homed", "planted::Token home a.h")
    expect(
        "derived_errors() gives no error for a record in the mode error",
        witness.derived_errors([compared, mint, homed], True) == [],
    )
    expect("derived_notes() gives no note for a record", witness.derived_notes([compared, mint, homed]) == [])
    work, plugin, repo = Path("/w/one"), Path("/r/build/p.so"), Path("/r")
    expect(
        "normalized() writes the paths of the work directory, the plugin and the repository as marks",
        witness.normalized(
            "/w/one/tree/a.cpp /w/one/tree /w/one/outside/b.h /r/build/p.so /r/include/x.h ‘q’", work, plugin, repo
        )
        == "a.cpp . ../outside/b.h {plugin} {repo}/include/x.h 'q'",
    )


def judgement_cases(expect: testing.Expect) -> None:
    """Do a test of judge() on planted outcomes of one compile."""
    manifest = witness.parse_manifest(MANIFEST, "witness.txt")
    report = manifest.compiles["report"]
    findings = tuple(manifest.expected["report"].findings)
    good = witness.Outcome(0, reports=(Path("r.quarantine"),), report=findings)
    expect(
        "an outcome with the exit and the lines of its rows holds",
        witness.judge(report, manifest.expected["report"], good, manifest) == [],
    )
    swapped = witness.Outcome(0, reports=(Path("r.quarantine"),), report=findings[::-1])
    expect(
        "two finding lines that are not in the sequence of their places fail, and no line is missing",
        len(findings) > 1
        and witness.judge(report, manifest.expected["report"], swapped, manifest)
        == ["report: the lines of the report are not in the sequence of their places"],
    )
    extra = witness.Outcome(0, reports=(Path("r.quarantine"),), report=(*findings, finding(9)))
    expect(
        "an extra finding line fails",
        any(
            "a finding line with no row" in item
            for item in witness.judge(report, manifest.expected["report"], extra, manifest)
        ),
    )
    short = witness.Outcome(1, reports=(Path("r.quarantine"),), report=findings[1:])
    failures = witness.judge(report, manifest.expected["report"], short, manifest)
    expect(
        "a missing finding line and a different exit fail",
        any("no finding line" in item for item in failures) and any("the exit is 1" in item for item in failures),
    )
    absent = witness.Outcome(0)
    expect(
        "a compile with a report and no report file fails",
        any("report" in item for item in witness.judge(report, manifest.expected["report"], absent, manifest)),
    )
    error = manifest.compiles["error"]
    derived = (
        ("unit.cpp:3", "quarantine: std-object std::vector (std::vector<int>); use a type"),
        ("unit.cpp:8", "the 'pre' contract specifier is not permitted in this tree: write it"),
        ("-", "failed to initialize plugin {plugin}"),
    )
    held = witness.Outcome(1, errors=derived, texts=("write 'CRUCIBLE_PRE(condition)' of",))
    expect(
        "the derived errors and the error rows hold the errors of the log",
        witness.judge(error, manifest.expected["error"], held, manifest) == [],
    )
    without_text = witness.Outcome(1, errors=derived)
    expect(
        "a text that no diagnostic holds fails",
        any(
            "no diagnostic holds" in item
            for item in witness.judge(error, manifest.expected["error"], without_text, manifest)
        ),
    )
    planted = manifest.compiles["object"]
    section = sections.Section("00ab", findings)
    notes = (
        ("unit.cpp:3", "quarantine: std-object std::vector (std::vector<int>)"),
        ("unit.cpp:5", "quarantine: region PROBE: a reason"),
        ("unit.cpp:6", "quarantine: opted-out raw-pointer-object int*"),
        ("other.cpp:2", "quarantine: c-library-call memset"),
    )
    object_outcome = witness.Outcome(0, notes=notes, section=section, has_object=True)
    expect(
        "a section with the stamp and the lines, and the derived notes, hold",
        witness.judge(planted, manifest.expected["object"], object_outcome, manifest) == [],
    )
    stale = witness.Outcome(0, notes=notes, section=sections.Section("ffff", findings), has_object=True)
    expect(
        "a section with a different stamp fails",
        any("stamp" in item for item in witness.judge(planted, manifest.expected["object"], stale, manifest)),
    )


def table_cases(expect: testing.Expect) -> None:
    """Do a test of the tables of the white space."""
    refused = witness.white_space_cases("refused")
    accepted = witness.white_space_cases("accepted")
    spaces = [chr(code) for code in range(0x110000) if chr(code).isspace() and chr(code) not in " \t\n"]
    expect(
        "each white-space character gives two refused tables and one accepted table, and the carriage return "
        "three refused tables",
        len(refused) == 2 * len(spaces) + 2 and len(accepted) == len(spaces) - 1,
    )
    by_name = {case.name: case for case in refused}
    expect(
        "a carriage return is refused with the message of the rows grammar, also in a comment",
        by_name["U+000D in a comment"].line == 1
        and by_name["U+000D in a comment"].message == witness.CARRIAGE_RETURN
        and by_name["the line ends \\r\\n"].message == witness.CARRIAGE_RETURN,
    )
    expect(
        "each other character is refused with the message of the schema at the line of the row",
        by_name["U+000B between two words"].line == 2
        and by_name["U+000B in a reason"].message == ruletable.white_space_message("\x0b"),
    )
    expect(
        "each white-space table has a path of its own",
        len({case.path for case in [*refused, *accepted]}) == len(refused) + len(accepted),
    )


def plant_cases(expect: testing.Expect) -> None:
    """Do a test of the copy of a plant and of the status of the witness with no compiler."""
    with tempfile.TemporaryDirectory(prefix="test-witness-") as scratch:
        root = Path(scratch)
        plant = root / "plant"
        (plant / "tree" / "include").mkdir(parents=True)
        (plant / "outside").mkdir()
        (plant / witness.MANIFEST).write_text("compile a unit.cpp\nexit a pass\n", encoding="utf-8")
        (plant / "tree" / "unit.cpp.planted").write_text("int unit = 1;\n", encoding="utf-8")
        (plant / "tree" / "include" / "Head.h.planted").write_text("#pragma once\n", encoding="utf-8")
        (plant / "outside" / "Outside.h.planted").write_text("#pragma once\n", encoding="utf-8")
        work = root / "work"
        work.mkdir()
        witness.copy_plant(plant, work)
        copied = sorted(path.relative_to(work).as_posix() for path in work.rglob("*") if path.is_file())
        expect(
            "copy_plant() copies each entry but the manifest, and removes the suffix .planted",
            copied == ["outside/Outside.h", "tree/include/Head.h", "tree/unit.cpp"],
        )
        link_cases(expect, work.resolve())
        with contextlib.redirect_stdout(io.StringIO()):
            no_compiler = witness.witness("quarantine", root, None, None)
            no_plugin = witness.witness("quarantine", root, "sh", root / "missing.so")
        expect(
            "the witness cannot run with no compiler or no plugin file, and gives the status 77",
            no_compiler == no_plugin == ExitCode.SKIPPED,
        )


def part_cases(expect: testing.Expect) -> None:
    """Do a test of the parts of the plants of a rule, and of the refusals of the option --part."""
    plants = meta_runner.plants_of("view-escape", REPO_ROOT)
    counts = (1, 2, 3, len(plants))
    is_whole = True
    for count in counts:
        parts = [witness.plants_of_part(plants, (index, count)) for index in range(1, count + 1)]
        flat = [plant for part in parts for plant in part]
        is_whole = is_whole and sorted(flat) == sorted(plants) and all(part == sorted(part) for part in parts)
    expect(
        f"the parts of each count of {counts} are disjoint, and together they hold each plant of view-escape",
        is_whole and witness.plants_of_part(plants, None) == plants,
    )
    halves = [witness.plants_of_part(plants, (index, 2)) for index in (1, 2)]
    expect(
        "the two plants of view-escape with the most files are in different halves",
        [sum(plant.name in {"plant-stale-borrows", "control-live-borrows"} for plant in half) for half in halves]
        == [1, 1],
    )
    with tempfile.TemporaryDirectory(prefix="test-witness-") as scratch:
        root = Path(scratch)
        (root / meta_runner.PLANTS / "view-escape" / "plant-alone").mkdir(parents=True)
        plugin = root / "plugin.so"
        plugin.touch()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            status = witness.witness("view-escape", root, "sh", plugin, part=(2, 2))
    expect("a part with no plant gives the status 1", status == ExitCode.FINDINGS)

    def refused(words: list[str]) -> bool:
        """Return True when guard witness refuses the words with the status 2."""
        with contextlib.redirect_stderr(io.StringIO()):
            try:
                return guard_witness.main(words) == ExitCode.USAGE
            except SystemExit as end:
                return end.code == ExitCode.USAGE

    expect(
        "guard witness refuses a bad part, a part with no rule, of two rules, of an engine and of another engine",
        refused(["--rule", "view-escape", "--part", "3/2"])
        and refused(["--rule", "view-escape", "--part", "half"])
        and refused(["--part", "1/2"])
        and refused(["--rule", "view-escape", "--rule", "quarantine", "--part", "1/2"])
        and refused(["--engine", "plugin", "--part", "1/2"])
        and refused(["--rule", "prose-bans", "--part", "1/2"]),
    )


def _planted_log(tree: Path, path: str) -> dict[str, object]:
    """Return a SARIF log of a compile in TREE: a note of the plugin and an error of GCC, each at the relative PATH."""

    def result(kind: str, text: str) -> dict[str, object]:
        """Return one result at PATH, line 6, with the text location of the text output."""
        artifact = {"uri": path, "uriBaseId": "PWD"}
        return {
            "ruleId": kind,
            "level": kind,
            "message": {"text": text},
            "locations": [{"physicalLocation": {"artifactLocation": artifact, "region": {"startLine": 6}}}],
            "properties": {"gcc/textLocation": {"file": path, "line": 6, "column": 13}},
        }

    return {
        "version": "2.1.0",
        "runs": [
            {
                "originalUriBaseIds": {"PWD": {"uri": f"file://{tree}/"}},
                "invocations": [{"arguments": ["cc1plus"]}],
                "results": [
                    result("note", "quarantine: raw-pointer-object bed_pointer"),
                    result("error", "a planted error of the compiler"),
                ],
            }
        ],
    }


def link_cases(expect: testing.Expect, work: Path) -> None:
    """Do a test of the links: make_links(), and the location of a result of the plugin through a link."""
    tree = work / witness.TREE
    (tree / "include" / "garden").mkdir(parents=True)
    (tree / "include" / "garden" / "Bed.h").write_text("#pragma once\n", encoding="utf-8")
    witness.make_links(work, (("roots/garden", "include/garden"),))
    link = tree / "roots" / "garden"
    expect(
        "make_links() makes each link with a relative target in the tree",
        link.is_symlink()
        and os.readlink(link) == "../include/garden"
        and (link / "Bed.h").resolve() == tree / "include" / "garden" / "Bed.h",
    )
    try:
        witness.make_links(work, (("roots/missing", "include/missing"),))
        refused = False
    except FileNotFoundError:
        refused = True
    expect("make_links() refuses a target that is not in the tree", refused and not (tree / "roots/missing").exists())
    logs = work / "logs"
    logs.mkdir(exist_ok=True)
    (logs / "linked.sarif").write_text(json.dumps(_planted_log(tree, "roots/garden/Bed.h")), encoding="utf-8")
    compiler = witness.Compiler("g++", work / "plugin.so", work / "repo", None, 1)
    log = compiler.read_log(logs / "linked.sarif", work)
    expect(
        "a result of the plugin through a link has the place of the file of the tree, and an error of GCC keeps the "
        "path that the compile opened",
        log.notes == (("include/garden/Bed.h:6", "quarantine: raw-pointer-object bed_pointer"),)
        and log.errors == (("roots/garden/Bed.h:6", "a planted error of the compiler"),),
    )


def environment_cases(expect: testing.Expect) -> None:
    """Do a test of the environment: the run of the plants has no planted variable, and a plant sets none."""
    with tempfile.TemporaryDirectory(prefix="test-witness-") as scratch:
        root = Path(scratch)
        plants = root / meta_runner.PLANTS / "quarantine"
        (plants / "control-plain").mkdir(parents=True)
        (plants / "control-variable").mkdir()
        (plants / "control-variable" / meta_runner.ENVIRONMENT_FILE).write_text(
            "GITHUB_ACTIONS | true\n", encoding="utf-8"
        )
        plugin = root / "plugin.so"
        plugin.write_bytes(b"")
        seen: list[str | None] = []
        earlier_run = witness.run_plant
        earlier_value = os.environ.get(CI_VARIABLE)
        os.environ[CI_VARIABLE] = "true"

        def recorded(
            compiler: witness.Compiler, plant: Path, rule_id: str = witness.QUARANTINE_RULE
        ) -> tuple[list[str], int, bool]:
            """Record the planted variable of the run, and then run the plant."""
            seen.append(os.environ.get(CI_VARIABLE))
            return earlier_run(compiler, plant, rule_id)

        witness.run_plant = recorded
        try:
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as said:
                status = witness.witness("quarantine", root, "sh", plugin)
            after = os.environ.get(CI_VARIABLE)
        finally:
            witness.run_plant = earlier_run
            if earlier_value is None:
                os.environ.pop(CI_VARIABLE, None)
            else:
                os.environ[CI_VARIABLE] = earlier_value
    expect("each plant runs with no GITHUB_ACTIONS", seen == [None, None])
    expect("the run puts GITHUB_ACTIONS back", after == "true")
    expect(
        "a plant with environment.txt fails, and the witness gives the status 1",
        status == ExitCode.FINDINGS and witness.ENVIRONMENT_REFUSAL in said.getvalue(),
    )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            manifest_cases,
            comparison_cases,
            judgement_cases,
            table_cases,
            plant_cases,
            part_cases,
            environment_cases,
        ),
    )
