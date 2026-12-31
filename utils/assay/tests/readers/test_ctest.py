"""The test of the reader of ctest: the test list, the results and the merge of reports, and the records (assay.readers.ctest).

`guard selftest tests.readers.test_ctest` runs the test.  The planted cases
use no program, or a planted ctest that writes a planted listing.  The last
case configures a scratch project that includes cmake/TestLauncher.cmake.  It
uses the cmake and the ctest that ASSAY_TEST_CMAKE and ASSAY_TEST_CTEST name,
and the registration of the test sets them.  With no variable, the case uses the
cmake and the ctest of PATH at the pin.  Then it runs the tests of the project
and reads the list, the JUnit report and the records that ctest and the test
launcher write.  Each case writes one line.  Exit 0 when each case holds,
else 1.
"""

import json
import os
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

from assay.core import meter as cost_meter
from assay.core import proc, testing
from assay.core import record as cost_record
from assay.core.paths import REPO_ROOT
from assay.readers import cmake, ctest

# A listing of three tests.  The backtrace of each test is the stack of its registration, innermost first.  The
# script test comes from crucible_script_test() in the file of its directory.  Its call is the line of that call.
LISTING = {
    "kind": "ctestInfo",
    "backtraceGraph": {
        "commands": ["add_test", "crucible_script_test", "crucible_test"],
        "files": ["/s/test/CMakeLists.txt", "/s/cmake/TestLauncher.cmake"],
        "nodes": [
            {"file": 0},
            {"command": 0, "file": 0, "line": 164, "parent": 0},
            {"command": 1, "file": 0, "line": 337, "parent": 0},
            {"command": 0, "file": 1, "line": 58, "parent": 2},
            {"command": 2, "file": 0, "line": 237, "parent": 0},
            {"command": 0, "file": 0, "line": 134, "parent": 4},
        ],
    },
    "tests": [
        {
            "name": "direct",
            "command": ["/usr/bin/python3", "/s/check.py"],
            "backtrace": 1,
            "properties": [{"name": "LABELS", "value": ["ci_guard", "meta"]}, {"name": "TIMEOUT", "value": 30}],
        },
        {
            "name": "wrapped",
            "command": [
                "/usr/bin/python3",
                "-S",
                "/s/utils/bin/loop",
                "test-step",
                "--name",
                "wrapped",
                "/usr/bin/python3",
                "/s/check.py",
            ],
            "backtrace": 3,
            "properties": [{"name": "LABELS", "value": ["ci_guard"]}],
        },
        {"name": "test_arena", "command": ["/b/test/test_arena"], "backtrace": 5},
    ],
}

# A planted ctest: it writes the file listing.txt of the directory of --test-dir, and it exits with the status of
# status.txt.
PLANTED_CTEST = """\
import sys
from pathlib import Path
build = Path(sys.argv[sys.argv.index("--test-dir") + 1])
sys.stdout.write((build / "listing.txt").read_text())
status = build / "status.txt"
sys.exit(int(status.read_text()) if status.is_file() else 0)
"""


def refused(read: Callable[[], object]) -> str:
    """Return the message of the CtestError that a call raises, or an empty text when the call raises none."""
    try:
        read()
    except ctest.CtestError as problem:
        return str(problem)
    return ""


def listing_cases(expect: testing.Expect) -> None:
    """Check the read of a listing: the command, the properties as words and the call of each test."""
    tests = {test.name: test for test in ctest.parse(json.dumps(LISTING))}
    expect(
        "parse gives each test of the listing with its command",
        set(tests) == {"direct", "wrapped", "test_arena"} and tests["test_arena"].command == ("/b/test/test_arena",),
    )
    expect(
        "a property gives its words, also a property with one value that is not a list",
        tests["direct"].words_of("LABELS") == ("ci_guard", "meta")
        and tests["direct"].words_of("TIMEOUT") == ("30",)
        and tests["direct"].words_of("ENVIRONMENT") == (),
    )
    expect(
        "the place of a test of add_test is its add_test",
        (tests["direct"].file, tests["direct"].line) == ("/s/test/CMakeLists.txt", 164),
    )
    expect(
        "the place of a script test is its call of crucible_script_test(), and not the add_test inside it",
        (tests["wrapped"].file, tests["wrapped"].line) == ("/s/test/CMakeLists.txt", 337),
    )
    expect(
        "the place of a test of another function is its add_test",
        (tests["test_arena"].file, tests["test_arena"].line) == ("/s/test/CMakeLists.txt", 134),
    )
    expect("parse refuses a text that is not JSON", "not JSON" in refused(lambda: ctest.parse("{")))
    expect("parse refuses a JSON text with no array tests", "no array tests" in refused(lambda: ctest.parse("{}")))


def planted_ctest(build: Path, listing: str, status: int = 0) -> None:
    """Make the planted ctest the ctest of a build directory, and give it its listing and its exit status."""
    program = build / "planted-ctest.py"
    program.write_text(f"#!{sys.executable}\n{PLANTED_CTEST}", encoding="utf-8")
    program.chmod(0o755)
    cmake.plant(build, cache={"CMAKE_CTEST_COMMAND": ("FILEPATH", str(program))})
    (build / "listing.txt").write_text(listing, encoding="utf-8")
    (build / "status.txt").write_text(f"{status}\n", encoding="utf-8")


def tool_cases(expect: testing.Expect) -> None:
    """Check the run of the ctest of the CMake cache, with a planted ctest."""
    with tempfile.TemporaryDirectory(prefix="assay-ctest-") as scratch:
        build = Path(scratch)
        expect(
            "tests refuses a build directory with no reply of the cache, and names the cache",
            "cache" in refused(lambda: ctest.tests(build)),
        )
        cmake.plant(build, cache={"CMAKE_GENERATOR": "Ninja"})
        expect(
            "tests refuses a cache that names no ctest",
            "has no entry CMAKE_CTEST_COMMAND" in refused(lambda: ctest.tests(build)),
        )
        cmake.plant(build, cache={"CMAKE_CTEST_COMMAND": ("FILEPATH", str(build / "no-such-ctest"))})
        expect("tests refuses a ctest that does not exist", "does not exist" in refused(lambda: ctest.tests(build)))
        planted_ctest(build, json.dumps(LISTING))
        expect(
            "tests runs the ctest of the cache and reads its listing",
            [test.name for test in ctest.tests(build)] == ["direct", "wrapped", "test_arena"],
        )
        expect(
            "tests with a label gives only the tests with that label",
            [test.name for test in ctest.tests(build, "meta")] == ["direct"],
        )
        planted_ctest(build, json.dumps(LISTING), status=8)
        expect("tests checks the exit status of ctest", "exits with 8" in refused(lambda: ctest.tests(build)))


# A report with each case that the pinned ctest 4.4.2 writes.  A skip and a test that ctest did not start each have the
# status notrun, and the message of the element skipped tells them apart.
JUNIT = """<?xml version="1.0" encoding="UTF-8"?>
<testsuite tests="9">
  <testcase name="passed" time="0.125" status="run"/>
  <testcase name="failed" status="fail"><failure message="Failed"/></testcase>
  <testcase name="failed_with_no_status"><failure message="Failed"/></testcase>
  <testcase name="skip_code" status="notrun"><skipped message="SKIP_RETURN_CODE=77"/></testcase>
  <testcase name="skip_output" status="notrun"><skipped message="SKIP_REGULAR_EXPRESSION_MATCHED"/></testcase>
  <testcase name="after_failed_fixture" status="notrun"><skipped message="Fixture dependency failed"/></testcase>
  <testcase name="no_program" status="notrun"><skipped message="Unable to find executable"/></testcase>
  <testcase name="no_message" status="notrun"/>
  <testcase name="off" status="disabled"/>
</testsuite>
"""


def results_cases(expect: testing.Expect) -> None:
    """Check the read of a JUnit report: each status, a case with no status, and each refusal."""
    with tempfile.TemporaryDirectory(prefix="assay-ctest-") as scratch:
        report = Path(scratch) / "junit.xml"
        report.write_text(JUNIT, encoding="utf-8")
        statuses = ctest.results(report)
        expect(
            "results gives the status of each test case, and a failure child with no status is a failure",
            {name: statuses.get(name) for name in ("passed", "failed", "failed_with_no_status", "off")}
            == {
                "passed": ctest.TestStatus.RUN,
                "failed": ctest.TestStatus.FAIL,
                "failed_with_no_status": ctest.TestStatus.FAIL,
                "off": ctest.TestStatus.DISABLED,
            },
        )
        expect(
            "results gives SKIPPED to a test that ended with its skip code or gave its skip output",
            statuses.get("skip_code") is ctest.TestStatus.SKIPPED
            and statuses.get("skip_output") is ctest.TestStatus.SKIPPED,
        )
        expect(
            "results gives NOTRUN to a test that ctest did not start: a failed fixture, no program, no message",
            [statuses.get(name) for name in ("after_failed_fixture", "no_program", "no_message")]
            == [ctest.TestStatus.NOTRUN] * 3,
        )
        seconds = ctest.durations(report)
        expect(
            "durations gives the seconds of each test case, and zero for a case with no time",
            seconds.keys() == statuses.keys() and (seconds["passed"], seconds["failed"]) == (0.125, 0.0),
        )
        report.write_text('<testsuite><testcase name="a" time="long"/></testsuite>', encoding="utf-8")
        expect(
            "durations refuses a time that is not a number, and names the test",
            "the test a the time 'long'" in refused(lambda: ctest.durations(report)),
        )
        report.write_text('<testsuite><testcase name="a" status="skipped"/></testsuite>', encoding="utf-8")
        expect(
            "results refuses the status skipped, which ctest does not write as a status",
            "does not write" in refused(lambda: ctest.results(report)),
        )
        report.write_text('<testsuite><testcase name="a" status="lost"/></testsuite>', encoding="utf-8")
        expect(
            "results refuses a status that ctest does not write",
            "does not write" in refused(lambda: ctest.results(report)),
        )
        report.write_text("<testsuite>", encoding="utf-8")
        expect(
            "results refuses a report that is not XML, and names the command that writes it",
            "--output-junit" in refused(lambda: ctest.results(report)),
        )
        expect(
            "results refuses a report that does not exist",
            "cannot be read" in refused(lambda: ctest.results(Path(scratch) / "missing.xml")),
        )


def outputs_cases(expect: testing.Expect) -> None:
    """Check the read of the output of each test of a JUnit report, and its refusal of a report that is not XML."""
    with tempfile.TemporaryDirectory(prefix="assay-ctest-") as scratch:
        report = Path(scratch) / "junit.xml"
        report.write_text(
            '<testsuite><testcase name="red" status="fail"><failure message="Failed"/>'
            "<system-out>a.cpp:3: error: [rule] text &amp; more\n</system-out></testcase>"
            '<testcase name="quiet" status="fail"><failure message="Failed">the failure text</failure></testcase>'
            '<testcase name="green" status="run"/><testcase status="run"/></testsuite>',
            encoding="utf-8",
        )
        found = ctest.outputs(report)
        expect(
            f"outputs gives the system-out and the failure text of each named test case, and an empty text for a test "
            f"with no output: {found}",
            found == {"red": "a.cpp:3: error: [rule] text & more\n", "quiet": "the failure text", "green": ""},
        )
        report.write_text("<testsuite>", encoding="utf-8")
        expect(
            "outputs refuses a report that is not XML, and names the command that writes it",
            "--output-junit" in refused(lambda: ctest.outputs(report)),
        )


def suite(timestamp: str, cases: str, counts: str) -> str:
    """Return a planted JUnit report of ctest with the given test cases and counts of the root."""
    return (
        f'<?xml version="1.0" encoding="UTF-8"?>\n<testsuite name="(empty)" {counts} hostname="" time="1.5" '
        f'timestamp="{timestamp}">{cases}</testsuite>\n'
    )


def merge_cases(expect: testing.Expect) -> None:
    """Check the merge of the reports of two runs: the test cases, the counts of the root, and each refusal."""
    with tempfile.TemporaryDirectory(prefix="assay-ctest-") as scratch:
        first, second, merged = (Path(scratch) / name for name in ("first.xml", "second.xml", "junit.xml"))
        first.write_text(
            suite(
                "2026-10-17T12:00:00",
                '<testcase name="fixture" status="run"/>'
                '<testcase name="broken" status="fail"><failure message="Failed"/></testcase>',
                'tests="2" failures="1" disabled="0" skipped="0"',
            ),
            encoding="utf-8",
        )
        second.write_text(
            suite(
                "2026-10-17T12:00:09",
                '<testcase name="census" status="run"/>',
                'tests="1" failures="0" disabled="0" skipped="0"',
            ),
            encoding="utf-8",
        )
        ctest.merge_reports([first, second], merged)
        root = ctest.report_root(merged)
        expect(
            "merge_reports keeps each test case of each report and its status",
            ctest.results(merged)
            == {"fixture": ctest.TestStatus.RUN, "broken": ctest.TestStatus.FAIL, "census": ctest.TestStatus.RUN},
        )
        expect(
            "merge_reports adds the counts and the time of the roots, and keeps the timestamp of the first report",
            [root.get(name) for name in (*ctest.SUITE_COUNTS, ctest.SUITE_TIME, "timestamp")]
            == ["3", "1", "0", "0", "3", "2026-10-17T12:00:00"],
        )
        expect(
            "merge_reports leaves no temporary file",
            sorted(path.name for path in Path(scratch).iterdir()) == ["first.xml", "junit.xml", "second.xml"],
        )
        second.write_text(suite("2026-10-17T12:00:09", "", 'tests="many"'), encoding="utf-8")
        expect(
            "merge_reports refuses a count of a root that is not a number",
            "not a number" in refused(lambda: ctest.merge_reports([first, second], merged)),
        )
        expect(
            "merge_reports refuses a report that does not exist, and a merge with no report",
            "cannot be read" in refused(lambda: ctest.merge_reports([first, Path(scratch) / "missing.xml"], merged))
            and "no report" in refused(lambda: ctest.merge_reports([], merged)),
        )


def record_cases(expect: testing.Expect) -> None:
    """Check the read of the records of the tests that assay.core.meter writes."""
    with tempfile.TemporaryDirectory(prefix="assay-ctest-") as scratch:
        build = Path(scratch)
        expect("a build directory with no record gives no record", ctest.costs(build) == ctest.TestCosts({}))
        run = cost_meter.Measurement(3, 1.5, 0.25, 2.0, 2048, 0.5, 100.0, None)
        record = Path(cost_record.test_record_file(build, "planted_test"))
        written = cost_record.TestRecord("planted_test", "failed", "/b/test/planted_test", 3, cost_record.measured(run))
        cost_record.write(record, written)
        expect(
            "costs gives the record of each test by its name, with its result, its status and its cost",
            ctest.costs(build) == ctest.TestCosts({"planted_test": written}) and written.cost.cpu_s == 1.75,
        )
        whole = Path(cost_record.test_record_file(build, "whole_test"))
        kept = cost_record.TestRecord("whole_test", "passed", "/b/test/whole_test", 0, cost_record.measured(run))
        cost_record.write(whole, kept)
        damages = {
            "whose file has the name of another test": (
                record.read_text().replace('"test": "planted_test"', '"test": "another_test"'),
                "another name",
            ),
            "that is not a record of a test": (
                '{"format": 1, "step": "compile", "cost": {}}',
                "loop test-step",
            ),
            "that is not JSON": ("{", "cannot be read"),
            "of no byte, as a host that died left it": ("", "cannot be read"),
        }
        for name, (text, cause) in damages.items():
            record.write_text(text)
            found = ctest.costs(build)
            expect(
                f"costs gives each other record and names the one {name}, with its file and the cause: {found.unread}",
                found.records == {"whole_test": kept}
                and [item.path for item in found.unread] == [record]
                and cause in found.unread[0].cause
                and "loop test-step" in found.unread[0].cause,
            )


def mirror_cases(expect: testing.Expect) -> None:
    """Check the test directory of a run: its test file, the copy of the cost data, and its errors."""
    with tempfile.TemporaryDirectory(prefix="assay-ctest-") as scratch:
        build, mirror = Path(scratch) / "build", Path(scratch) / "mirror"
        build.mkdir()
        ctest.mirror_tests(build, mirror)
        expect(
            "mirror_tests writes a test file with one call subdirs() and the absolute path of the build directory",
            (mirror / ctest.TEST_FILE).read_text(encoding="utf-8") == f"subdirs([=[{build.resolve()}]=])\n",
        )
        expect(
            "mirror_tests copies no cost data when the build directory has none",
            not (mirror / ctest.COST_DATA).exists(),
        )
        (build / ctest.COST_DATA).parent.mkdir(parents=True)
        (build / ctest.COST_DATA).write_text("planted_test 1 2.5\n", encoding="utf-8")
        ctest.mirror_tests(build, mirror)
        expect(
            "mirror_tests copies the cost data of the build directory into a directory with no cost data",
            (mirror / ctest.COST_DATA).read_text(encoding="utf-8") == "planted_test 1 2.5\n",
        )
        (mirror / ctest.COST_DATA).write_text("planted_test 4 9.0\n", encoding="utf-8")
        ctest.mirror_tests(build, mirror)
        expect(
            "mirror_tests keeps the cost data of the runs in the directory",
            (mirror / ctest.COST_DATA).read_text(encoding="utf-8") == "planted_test 4 9.0\n",
        )
        blocked = Path(scratch) / "blocked"
        blocked.write_text("", encoding="utf-8")
        expect(
            "mirror_tests refuses a directory that it cannot make, and names it",
            "cannot be written" in refused(lambda: ctest.mirror_tests(build, blocked / "mirror")),
        )


def program(name: str) -> str:
    """Return the program of the last case: the variable ASSAY_TEST_NAME, or the pinned program of PATH, or ""."""
    given = os.environ.get(f"ASSAY_TEST_{name.upper()}")
    if given:
        return given
    from assay.setup import pins

    try:
        return pins.pinned_program(name)
    except pins.PinError:
        return ""


def tmpdir_project_cases(expect: testing.Expect) -> None:
    """Configure scratch projects whose script tests set TMPDIR, and read the option --tmpdir of their launcher."""
    cmake_program = program("cmake")
    expect("the cmake of the TMPDIR case is given", bool(cmake_program))
    if not cmake_program:
        return
    head = (
        "cmake_minimum_required(VERSION 3.29)\nproject(planted NONE)\nenable_testing()\n"
        f'set(CRUCIBLE_PYTHON3 "{sys.executable}")\ninclude("{REPO_ROOT / "cmake" / "TestLauncher.cmake"}")\n'
    )
    projects = {
        "kept": (
            f'crucible_script_test(NAME planted_kept COMMAND "{sys.executable}" -c "" KEEP_TMPDIR)\n'
            'set_tests_properties(planted_kept PROPERTIES ENVIRONMENT_MODIFICATION "TMPDIR=set:/planted")\n'
            f'crucible_script_test(NAME planted_plain COMMAND "{sys.executable}" -c "")\n'
            f'crucible_script_test(NAME planted_heap COMMAND "{sys.executable}" -c "" KEPT_HEAP)\n'
            f'crucible_script_test(NAME planted_near NEAR COMMAND "{sys.executable}" -c "")\n'
            f'crucible_script_test(NAME planted_uncounted UNCOUNTED COMMAND "{sys.executable}" -c "")\n'
        ),
        "unflagged": (
            f'crucible_script_test(NAME planted_unflagged COMMAND "{sys.executable}" -c "")\n'
            'set_tests_properties(planted_unflagged PROPERTIES ENVIRONMENT "TMPDIR=/planted")\n'
        ),
        "unset": f'crucible_script_test(NAME planted_no_property COMMAND "{sys.executable}" -c "" KEEP_TMPDIR)\n',
    }
    with tempfile.TemporaryDirectory(prefix="assay-ctest-tmpdir-") as scratch:
        outcomes = {}
        for name, body in projects.items():
            source, build = Path(scratch) / name / "source", Path(scratch) / name / "build"
            source.mkdir(parents=True)
            (source / "CMakeLists.txt").write_text(head + body, encoding="utf-8")
            cmake.request(build)
            outcomes[name] = (
                proc.run(proc.Command([cmake_program, "-S", str(source), "-B", str(build)], timeout_s=proc.TOOL_S)),
                build,
            )
        kept, kept_build = outcomes["kept"]
        tests = {test.name: test for test in ctest.tests(kept_build)} if kept.exit == 0 else {}
        expect(
            "a script test with KEEP_TMPDIR and a TMPDIR of its property gets --tmpdir keep, and a test with neither "
            "gets no --tmpdir",
            set(tests) == {"planted_kept", "planted_plain", "planted_heap", "planted_near", "planted_uncounted"}
            and "--tmpdir" in tests["planted_kept"].command
            and "--tmpdir" not in tests["planted_plain"].command,
        )
        expect(
            "only a script test with KEPT_HEAP gets --heap kept",
            {name for name, test in tests.items() if "--heap" in test.command} == {"planted_heap"},
        )
        near = {
            name: test.command[test.command.index("--far") + 1]
            for name, test in tests.items()
            if "--far" in test.command
        }
        expect(f"only a script test with NEAR gets --far never: {near}", near == {"planted_near": "never"})
        uncounted = {
            name: test.command[test.command.index("--count") + 1]
            for name, test in tests.items()
            if "--count" in test.command
        }
        expect(
            f"only a script test with UNCOUNTED gets --count never: {uncounted}",
            uncounted == {"planted_uncounted": "never"},
        )
        expect(
            "the configure stops at a script test whose property sets TMPDIR with no KEEP_TMPDIR, and names the test",
            outcomes["unflagged"][0].exit != 0
            and "The test planted_unflagged sets TMPDIR in its property" in outcomes["unflagged"][0].err,
        )
        expect(
            "the configure stops at a script test with KEEP_TMPDIR whose property names no TMPDIR",
            outcomes["unset"][0].exit != 0 and "planted_no_property takes KEEP_TMPDIR" in outcomes["unset"][0].err,
        )


def project_cases(expect: testing.Expect) -> None:
    """Configure and test a scratch project with the test launcher, and read what ctest and the launcher write."""
    cmake_program, ctest_program = program("cmake"), program("ctest")
    expect("the cmake and the ctest of the project case are given", bool(cmake_program and ctest_program))
    if not (cmake_program and ctest_program):
        return
    with tempfile.TemporaryDirectory(prefix="assay-ctest-") as scratch:
        source, build = Path(scratch) / "source", Path(scratch) / "build"
        source.mkdir()
        (source / "exit.py").write_text("import sys\nsys.exit(int(sys.argv[1]))\n", encoding="utf-8")
        (source / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.29)\nproject(planted NONE)\nenable_testing()\n"
            # The emulator of a cross build gives the launcher of an executable target the count of its words.  The
            # toolchain file of a cross build sets the two variables.
            "set(CMAKE_CROSSCOMPILING TRUE)\n"
            'set(CMAKE_CROSSCOMPILING_EMULATOR "/planted/qemu-aarch64-static;-L;/planted/sysroot")\n'
            f'set(CRUCIBLE_PYTHON3 "{sys.executable}")\ninclude("{REPO_ROOT / "cmake" / "TestLauncher.cmake"}")\n'
            'file(WRITE "${CMAKE_BINARY_DIR}/launcher.txt" "${CMAKE_TEST_LAUNCHER}")\n'
            f'crucible_script_test(NAME planted_pass COMMAND "{sys.executable}" "{source / "exit.py"}" 0)\n'
            f'crucible_script_test(NAME planted_fail COMMAND "{sys.executable}" "{source / "exit.py"}" 1)\n'
            'set_tests_properties(planted_pass PROPERTIES LABELS "ci_guard")\n'
            f'crucible_script_test(NAME planted_skip COMMAND "{sys.executable}" "{source / "exit.py"}" 77)\n'
            "set_tests_properties(planted_skip PROPERTIES SKIP_RETURN_CODE 77)\n"
            "set_tests_properties(planted_fail PROPERTIES FIXTURES_SETUP planted_fixture)\n"
            f'crucible_script_test(NAME planted_after COMMAND "{sys.executable}" "{source / "exit.py"}" 0)\n'
            "set_tests_properties(planted_after PROPERTIES FIXTURES_REQUIRED planted_fixture)\n",
            encoding="utf-8",
        )
        cmake.request(build)
        configured = proc.run(proc.Command([cmake_program, "-S", str(source), "-B", str(build)], timeout_s=proc.TOOL_S))
        expect(
            "the scratch project configures" + (f": {configured.err.strip()[-300:]}" if configured.exit else ""),
            configured.exit == 0,
        )
        if configured.exit != 0:
            return
        tests = {test.name: test for test in ctest.tests(build)}
        expect(
            "tests reads the listing of ctest, with the launcher in front of each command and the line of each "
            "call of crucible_script_test()",
            set(tests) == {"planted_pass", "planted_fail", "planted_skip", "planted_after"}
            and "test-step" in tests["planted_pass"].command
            and (Path(tests["planted_fail"].file).name, tests["planted_fail"].line) == ("CMakeLists.txt", 10),
        )
        launcher = (build / "launcher.txt").read_text(encoding="utf-8").split(";")
        expect(
            "the launcher of an executable target gets --emulator-words with the count of the words of the emulator, "
            "and a script test does not",
            launcher[-2:] == ["--emulator-words", "3"] and "--emulator-words" not in tests["planted_pass"].command,
        )
        expect(
            "tests with a label reads the labels of ctest",
            [test.name for test in ctest.tests(build, "ci_guard")] == ["planted_pass"],
        )
        report = build / "junit.xml"
        environment = proc.environment({})
        environment.pop("CRUCIBLE_TEST_LAUNCHED", None)
        proc.run(
            proc.Command(
                [ctest_program, "--test-dir", str(build), "--output-junit", str(report)],
                timeout_s=proc.TOOL_S,
                env=environment,
            )
        )
        expect(
            "results reads the JUnit report of ctest: a pass, a failure, a skip code, and a test after a failed fixture",
            ctest.results(report)
            == {
                "planted_pass": ctest.TestStatus.RUN,
                "planted_fail": ctest.TestStatus.FAIL,
                "planted_skip": ctest.TestStatus.SKIPPED,
                "planted_after": ctest.TestStatus.NOTRUN,
            },
        )
        records = ctest.costs(build).records
        expect(
            "costs reads the record that the launcher writes for each script test that ran, and no other",
            {name: (record.result, record.exit) for name, record in records.items()}
            == {"planted_pass": ("passed", 0), "planted_fail": ("failed", 1), "planted_skip": ("failed", 77)}
            and records["planted_pass"].program == sys.executable,
        )
        mirror = Path(scratch) / "mirror"
        ctest.mirror_tests(build, mirror)
        expect(
            "a ctest run in the directory of mirror_tests reads the tests of the build directory, and the directory "
            "holds the cost data of the run in the build directory",
            {test.name for test in ctest.tests(build, test_dir=mirror)} == set(tests)
            and (mirror / ctest.COST_DATA).read_bytes() == (build / ctest.COST_DATA).read_bytes(),
        )


def part_project_cases(expect: testing.Expect) -> None:
    """Run two tests of one program from crucible_part_test(), and read the record that each one keeps."""
    cmake_program, ctest_program = program("cmake"), program("ctest")
    expect("the cmake and the ctest of the part case are given", bool(cmake_program and ctest_program))
    if not (cmake_program and ctest_program):
        return
    emulator = '"/planted/qemu-aarch64-static;-L;/planted/sysroot"'
    heads = {
        "host": "",
        "cross": f"set(CMAKE_CROSSCOMPILING TRUE)\nset(CMAKE_CROSSCOMPILING_EMULATOR {emulator})\n",
    }
    with tempfile.TemporaryDirectory(prefix="assay-ctest-part-") as scratch:
        planted = Path(scratch) / "planted"
        planted.write_text('#!/bin/sh\nexit "$1"\n', encoding="utf-8")
        planted.chmod(0o755)
        tests: dict[str, dict[str, ctest.TestEntry]] = {}
        for name, head in heads.items():
            source, build = Path(scratch) / name / "source", Path(scratch) / name / "build"
            source.mkdir(parents=True)
            (source / "CMakeLists.txt").write_text(
                f"cmake_minimum_required(VERSION 3.29)\nproject(planted NONE)\nenable_testing()\n{head}"
                f'set(CRUCIBLE_PYTHON3 "{sys.executable}")\ninclude("{REPO_ROOT / "cmake" / "TestLauncher.cmake"}")\n'
                "add_executable(planted IMPORTED)\n"
                f'set_target_properties(planted PROPERTIES IMPORTED_LOCATION "{planted}")\n'
                "crucible_part_test(planted_0 planted 0)\ncrucible_part_test(planted_1 planted 1)\n",
                encoding="utf-8",
            )
            cmake.request(build)
            configured = proc.run(
                proc.Command([cmake_program, "-S", str(source), "-B", str(build)], timeout_s=proc.TOOL_S)
            )
            expect(f"the {name} project of the parts configures: {configured.err.strip()[-300:]}", configured.exit == 0)
            if configured.exit != 0:
                return
            tests[name] = {test.name: test for test in ctest.tests(build)}
        first = tests["host"]["planted_0"]
        expect(
            "a part gets the launcher with its own name, and its place is its call of crucible_part_test()",
            "test-step" in first.command
            and first.command[first.command.index("--name") + 1] == "planted_0"
            and first.command[-2:] == (str(planted), "0")
            and (Path(first.file).name, first.line) == ("CMakeLists.txt", 8),
        )
        crossed = tests["cross"]["planted_1"].command
        expect(
            "in a cross build a part runs through the emulator",
            "--emulator-words" in crossed
            and crossed[-5:-2] == ("/planted/qemu-aarch64-static", "-L", "/planted/sysroot"),
        )
        build = Path(scratch) / "host" / "build"
        environment = proc.environment({})
        environment.pop("CRUCIBLE_TEST_LAUNCHED", None)
        proc.run(proc.Command([ctest_program, "--test-dir", str(build)], timeout_s=proc.TOOL_S, env=environment))
        expect(
            "two parts of one program keep two records, and no record has the name of the program",
            {name: (record.result, record.exit) for name, record in ctest.costs(build).records.items()}
            == {"planted_0": ("passed", 0), "planted_1": ("failed", 1)},
        )


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (
            listing_cases,
            tool_cases,
            results_cases,
            outputs_cases,
            merge_cases,
            record_cases,
            mirror_cases,
            project_cases,
            tmpdir_project_cases,
            part_project_cases,
        ),
    )
