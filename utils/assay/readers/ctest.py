"""The reader of ctest: the tests that a build directory registers, the results of a run, and the record of each test.

Inputs
    * The test list.  `ctest --show-only=json-v1` prints the registered tests
      of a configured build directory as JSON.  CMake has evaluated each
      function, loop, subdirectory and property call, so the command and the
      properties of each test are the values that ctest uses.  The reader runs
      the ctest that the CMake cache of the build directory names
      (CMAKE_CTEST_COMMAND, assay.readers.cmake), and no ctest of PATH.
    * The results of a run.  `ctest --output-junit FILE` writes one element
      testcase for each test that the run selected, with the name of the test
      and its status: run, fail, notrun or disabled.  ctest writes notrun for
      two different cases, and the message of the child element skipped tells
      them apart (the status of a test).
    * The record of each test.  `loop test-step` and `loop fixture` write
      BUILD_DIR/test-records/NAME.test.cost after each run of a test, and
      assay.core.record reads it (the records of that module).  It holds the
      result, the status, the program and the cost of the last run.

Status of a test
    results() gives each test of a JUnit report one status of TestStatus:
      RUN       the test ran, and it ended with the status 0
      FAIL      the test ran and gave a failure, or it ran longer than its
                timeout
      SKIPPED   the test ran and gave a skip: it ended with its
                SKIP_RETURN_CODE, or its output agreed with its
                SKIP_REGULAR_EXPRESSION.  ctest writes the status notrun and
                the message SKIP_RETURN_CODE=N or SKIP_REGULAR_EXPRESSION_MATCHED
      NOTRUN    ctest did not start the test.  For example, a test of its
                fixture gave a failure, or its program is not there.  ctest
                writes the status notrun and a message that gives the cause
      DISABLED  the test has the property DISABLED
    A skip is the verdict of the test itself.  A test that did not run has no
    verdict, and ctest gives a status that is not 0 for its run.

Call of a test
    The backtrace of a test in the JSON gives the stack of CMake calls that
    registered it, from the add_test.  A test of the tree comes from add_test,
    or from a function of cmake/TestLauncher.cmake that puts the test launcher
    in front of its command: crucible_script_test() for a script test, and
    crucible_part_test() for one of the tests that run the same program.  The
    reader gives the outermost call of that run of registration calls at the
    top of the stack.  For a script test, that call is its call of
    crucible_script_test(), in the CMake file that registers the test.  The
    add_test in the function is not that call.

Test directory of a run
    A caller can run the tests of one build directory in more than one ctest
    run at the same time (the shards of assay.loop.affected).  Two such runs
    must not write the same files of Testing/, such as LastTest.log and the
    cost data.  mirror_tests() makes a different directory in which ctest
    reads the tests of the build directory.  Its CTestTestfile.cmake holds one
    call subdirs() with the absolute path of the build directory.  A run in
    that directory writes the files of Testing/ there.  ctest starts the tests
    with the longest time in its cost data first.  A directory with no cost
    data then gets a copy of the cost data of the build directory.

Merge of reports
    A caller can run the tests of one selection in more than one ctest run.
    For example, assay.loop.affected runs the layers of the property DEPENDS
    one after the other (the layers).  Each run writes its own JUnit report.  merge_reports() writes
    one report with each test case of the reports, in their sequence.  The
    root of the first report is the root of the merged report.  The counts
    of SUITE_COUNTS and the time of the root are the sums of the reports.  A
    reader of the merged report then sees one run.

What the reader gives
    tests() gives each registered test as a TestEntry: its name, its command,
    its properties, and the CMake file and the line of its call.  With a
    label, it gives only the tests with that label.  parse() reads the JSON of
    a listing.  results() gives the status of each test of a JUnit report
    (the status of a test).  merge_reports() writes one report from the
    reports of more than one run (the merge of reports).  mirror_tests() makes
    a test directory of a run (the test directory of a run).  costs() gives the
    last record of each test by its name, as a TestRecord of
    assay.core.record, and each record that it cannot read (TestCosts).

    A file of the build directory that the reader cannot read gives a
    CtestError, which names the file and the command that writes it.  A record
    of a test is different: a host that dies can leave one record empty, and
    that record then counts as no record of its test.  Its test writes it again
    at its next run.

Complexity: linear in the size of the JSON, of the report and of the records.
"""

import enum
import json
import os
import shutil
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field
from pathlib import Path

from assay.core import paths, proc
from assay.core import record as cost_record
from assay.readers import cmake

TYPE_CHECKING = False
if TYPE_CHECKING:
    from xml.etree import ElementTree

TIMEOUT_S = 300.0
# The calls that register a test, from the innermost frame of a backtrace (the call of a test).
REGISTRATION_COMMANDS = frozenset({"add_test", "crucible_part_test", "crucible_script_test"})
LABELS = "LABELS"
# The command of ctest that writes each input, for the message of an error.
LISTING_COMMAND = "ctest --show-only=json-v1"
RECORD_COMMAND = "`loop test-step` or `loop fixture`"


class CtestError(RuntimeError):
    """An input of ctest cannot be read: the test list or a JUnit report."""


@dataclass(frozen=True, slots=True)
class UnreadRecord:
    """A record of a test that the reader cannot read: its file, and the cause with the command that writes it."""

    path: Path
    cause: str


@dataclass(frozen=True, slots=True)
class TestCosts:
    """The records of the tests of a build directory.

    `records` holds the record of the last run of each test by its name, and `unread` each record that cannot be read.
    A test of a record of `unread` has no record.
    """

    records: Mapping[str, cost_record.TestRecord]
    unread: tuple[UnreadRecord, ...] = ()


class TestStatus(enum.StrEnum):
    """The status of one test of a JUnit report of ctest (the status of a test)."""

    RUN = "run"
    FAIL = "fail"
    SKIPPED = "skipped"
    NOTRUN = "notrun"
    DISABLED = "disabled"


# The status of each value of the attribute status that ctest writes in a JUnit report.  SKIPPED has no value of its
# own: ctest writes notrun, and the message of the element skipped gives the skip (the status of a test).
JUNIT_STATUSES = {
    "run": TestStatus.RUN,
    "fail": TestStatus.FAIL,
    "notrun": TestStatus.NOTRUN,
    "disabled": TestStatus.DISABLED,
}
# The start of the message of the element skipped when a test ends with its skip code.
SKIP_CODE_MESSAGE = "SKIP_RETURN_CODE="
# The message of the element skipped when the output of a test agrees with its skip expression.
SKIP_OUTPUT_MESSAGE = "SKIP_REGULAR_EXPRESSION_MATCHED"
# The integer counts and the time of the root element testsuite of a JUnit report.  A merge adds them (the merge of
# reports).
SUITE_COUNTS = ("tests", "failures", "disabled", "skipped")
SUITE_TIME = "time"
# The test file that ctest reads in a test directory, and the cost data that it writes there (the test directory of a
# run).
TEST_FILE = "CTestTestfile.cmake"
COST_DATA = Path("Testing") / "Temporary" / "CTestCostData.txt"


@dataclass(frozen=True, slots=True)
class TestEntry:
    """One registered test: its name, its command, its properties, and the CMake file and line of its registration."""

    name: str
    command: tuple[str, ...]
    properties: Mapping[str, tuple[str, ...]] = field(default_factory=dict)
    file: str = ""
    line: int = 0

    def words_of(self, name: str) -> tuple[str, ...]:
        """Return the value of one property as words, empty when the test has no such property."""
        return self.properties.get(name, ())


def _frames(record: Mapping[str, object], graph: Mapping[str, object]) -> list[tuple[str, int, str]]:
    """Return the file, the line and the command of each frame of the backtrace of one test, innermost first."""
    nodes, files, commands = graph.get("nodes", []), graph.get("files", []), graph.get("commands", [])
    if not (isinstance(nodes, list) and isinstance(files, list) and isinstance(commands, list)):
        return []
    frames: list[tuple[str, int, str]] = []
    index = record.get("backtrace")
    seen: set[int] = set()
    while isinstance(index, int) and 0 <= index < len(nodes) and index not in seen:
        seen.add(index)
        node = nodes[index]
        if not isinstance(node, dict):
            break
        file_index, line, command_index = node.get("file"), node.get("line"), node.get("command")
        if isinstance(file_index, int) and 0 <= file_index < len(files) and isinstance(line, int):
            command = (
                commands[command_index] if isinstance(command_index, int) and 0 <= command_index < len(commands) else ""
            )
            frames.append((str(files[file_index]), line, str(command)))
        index = node.get("parent")
    return frames


def call_of(record: Mapping[str, object], graph: Mapping[str, object]) -> tuple[str, int]:
    """Return the CMake file and the line of the call that registers one test (the call of a test), or "" and 0."""
    call = ("", 0)
    for file, line, command in _frames(record, graph):
        if command not in REGISTRATION_COMMANDS:
            break
        call = (file, line)
    return call


def properties_of(record: Mapping[str, object]) -> dict[str, tuple[str, ...]]:
    """Return each property of one test record as a tuple of words."""
    found: dict[str, tuple[str, ...]] = {}
    items = record.get("properties")
    for item in items if isinstance(items, list) else []:
        if isinstance(item, dict) and isinstance(item.get("name"), str):
            value = item.get("value", [])
            found[item["name"]] = tuple(str(word) for word in value) if isinstance(value, list) else (str(value),)
    return found


def parse(text: str) -> tuple[TestEntry, ...]:
    """Read the JSON of `ctest --show-only=json-v1`.

    Raises:
        CtestError: If the text is not JSON, or holds no array tests
    """
    try:
        listing = json.loads(text)
    except json.JSONDecodeError as problem:
        raise CtestError(f"ctest gave output that is not JSON: {problem}") from None
    records = listing.get("tests") if isinstance(listing, dict) else None
    if not isinstance(records, list):
        raise CtestError("the ctest JSON holds no array tests")
    graph = listing.get("backtraceGraph", {})
    graph = graph if isinstance(graph, dict) else {}
    tests: list[TestEntry] = []
    for record in records:
        if not isinstance(record, dict):
            continue
        command = record.get("command", []) or []
        file, line = call_of(record, graph)
        tests.append(
            TestEntry(
                str(record.get("name", "<unnamed>")),
                tuple(str(word) for word in command) if isinstance(command, list) else (),
                properties_of(record),
                file,
                line,
            )
        )
    return tuple(tests)


def _ctest_program(build_dir: Path) -> str:
    """Return the ctest of the CMake cache of a build directory.

    Raises:
        CtestError: If the cache cannot be read, or it names no ctest file
    """
    try:
        program = cmake.cache_value(build_dir, "CMAKE_CTEST_COMMAND")
    except cmake.CmakeError as problem:
        raise CtestError(
            f"the reader does not know the ctest of {build_dir}, because its cache cannot be read: {problem}"
        ) from None
    if not program:
        raise CtestError(f"the cache of {build_dir} has no entry CMAKE_CTEST_COMMAND.  {cmake.AGAIN}")
    if not Path(program).is_file():
        raise CtestError(f"the cache of {build_dir} names the ctest {program}, which does not exist.  {cmake.AGAIN}")
    return program


def tests(build_dir: Path, label: str | None = None, test_dir: Path | None = None) -> tuple[TestEntry, ...]:
    """Return each test that a build directory registers, or with a label each test that has the label.

    The ctest of the cache of the build directory reads the tests of test_dir, or of the build directory when the
    caller gives no test_dir.  A test directory of mirror_tests() holds no cache (the test directory of a run).

    Raises:
        CtestError: If ctest cannot run or fails, or its output is not the JSON of the listing
    """
    directory = build_dir if test_dir is None else test_dir
    command = proc.Command(
        [_ctest_program(build_dir), "--show-only=json-v1", "--test-dir", str(directory)], timeout_s=TIMEOUT_S
    )
    try:
        completed = proc.require(proc.run(command))
    except proc.CannotStart as problem:
        raise CtestError(f"the ctest of {build_dir} cannot start: {problem.error}") from None
    except proc.ToolFailed as problem:
        raise CtestError(f"`{LISTING_COMMAND}` failed for {directory}: {problem}") from None
    found = parse(completed.out)
    return found if label is None else tuple(test for test in found if label in test.words_of(LABELS))


def is_skip(message: str) -> bool:
    """Tell if the message of the element skipped of a test case gives a skip of the test (the status of a test)."""
    return message.startswith(SKIP_CODE_MESSAGE) or message == SKIP_OUTPUT_MESSAGE


def outputs(report: Path) -> dict[str, str]:
    """Return the output of each test of a JUnit report that `ctest --output-junit` wrote: the text of its system-out
    and of its failure, or an empty text.

    Raises:
        CtestError: If the report cannot be read or is not XML
    """
    found: dict[str, str] = {}
    for case in report_root(report).iter("testcase"):
        name = case.get("name")
        if name is None:
            continue
        parts = [part.text or "" for tag in ("system-out", "failure") for part in case.iter(tag)]
        found[name] = "\n".join(text for text in parts if text)
    return found


def durations(report: Path) -> dict[str, float]:
    """Return the wall seconds of each test of a JUnit report that `ctest --output-junit` wrote.

    Raises:
        CtestError: If the report cannot be read, is not XML, or gives a time that is not a number
    """
    found: dict[str, float] = {}
    for case in report_root(report).iter("testcase"):
        name, written = case.get("name"), case.get("time", "0")
        if name is None:
            continue
        try:
            found[name] = float(written)
        except ValueError:
            raise CtestError(f"the JUnit report {report} gives the test {name} the time {written!r}") from None
    return found


def results(report: Path) -> dict[str, TestStatus]:
    """Return the status of each test of a JUnit report that `ctest --output-junit` wrote (the status of a test).

    A test case with no status and a child failure has the status fail.  A test case with no status and no child
    failure has the status run.

    Raises:
        CtestError: If the report cannot be read, is not XML, or names a status that ctest does not write
    """
    statuses: dict[str, TestStatus] = {}
    for case in report_root(report).iter("testcase"):
        name = case.get("name")
        if name is None:
            continue
        written = case.get("status")
        if written is None:
            statuses[name] = TestStatus.FAIL if case.find("failure") is not None else TestStatus.RUN
            continue
        status = JUNIT_STATUSES.get(written)
        if status is None:
            raise CtestError(
                f"the JUnit report {report} gives the test {name} the status {written!r}, which ctest does not write"
            )
        skipped = case.find("skipped")
        if status is TestStatus.NOTRUN and skipped is not None and is_skip(skipped.get("message", "")):
            status = TestStatus.SKIPPED
        statuses[name] = status
    return statuses


def report_root(report: Path) -> ElementTree.Element:
    """Return the root element of a JUnit report that `ctest --output-junit` wrote.

    Raises:
        CtestError: If the report cannot be read or is not XML
    """
    from xml.etree import ElementTree

    try:
        return ElementTree.parse(report).getroot()
    except (OSError, ElementTree.ParseError) as problem:
        raise CtestError(
            f"the JUnit report {report} cannot be read ({problem}).  `ctest --output-junit FILE` writes it"
        ) from None


def merge_reports(reports: Sequence[Path], target: Path) -> None:
    """Write one JUnit report with each test case of the reports, in their sequence (the merge of reports).

    The write goes through a temporary file and a rename.  A reader then sees no half of the report.  Complexity:
    linear in the bytes of the reports.

    Raises:
        CtestError: If the list of reports is empty, a report or a count of its root does not read, or the write gives
            an error
    """
    from xml.etree import ElementTree

    if not reports:
        raise CtestError(f"the merge into {target} has no report: give one report or more")
    roots = [report_root(report) for report in reports]
    merged = roots[0]
    for root in roots[1:]:
        merged.extend(list(root.iter("testcase")))
    try:
        for name in SUITE_COUNTS:
            merged.set(name, str(sum(int(root.get(name, "0")) for root in roots)))
        merged.set(SUITE_TIME, f"{sum(float(root.get(SUITE_TIME, '0')) for root in roots):g}")
    except ValueError as problem:
        raise CtestError(
            f"a count of the root of a report of {', '.join(str(report) for report in reports)} is not a number "
            f"({problem}).  `ctest --output-junit FILE` writes each report"
        ) from None
    temporary = target.with_name(f".{target.name}.{os.getpid()}")
    try:
        ElementTree.ElementTree(merged).write(temporary, encoding="UTF-8", xml_declaration=True)
        os.replace(temporary, target)
    except OSError as problem:
        temporary.unlink(missing_ok=True)
        raise CtestError(f"the merged JUnit report {target} cannot be written: {problem}") from None


def mirror_tests(build_dir: Path, directory: Path) -> None:
    """Make a directory in which a ctest run reads the tests of a build directory (the test directory of a run).

    The function writes the test file only when its text changes.  It copies the cost data of the build directory
    only into a directory with no cost data.  The runs in a directory keep their own cost data.

    Raises:
        CtestError: If the directory, the test file or the cost data cannot be written
    """
    testfile = directory / TEST_FILE
    text = f"subdirs([=[{build_dir.resolve()}]=])\n"
    costs = directory / COST_DATA
    try:
        directory.mkdir(parents=True, exist_ok=True)
        if not testfile.is_file() or testfile.read_text(encoding="utf-8") != text:
            testfile.write_text(text, encoding="utf-8")
        if not costs.is_file() and (build_dir / COST_DATA).is_file():
            costs.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(build_dir / COST_DATA, costs)
    except OSError as problem:
        raise CtestError(f"the test directory {directory} cannot be written: {problem}") from None


def costs(build_dir: Path) -> TestCosts:
    """Return the record of the last run of each test of a build directory, and each record that cannot be read.

    A test that did not run in the build directory has no record.  The record of a test that the build does not
    register at this time stays until a person removes it.

    Complexity: linear in the records of the build directory.
    """
    directory = build_dir / cost_record.TEST_DIRECTORY
    records: dict[str, cost_record.TestRecord] = {}
    unread: list[UnreadRecord] = []
    for path in paths.listing(directory, f"*{cost_record.TEST_SUFFIX}"):
        try:
            record = cost_record.read_test(path)
        except cost_record.RecordError as problem:
            unread.append(UnreadRecord(path, f"{problem}.  {RECORD_COMMAND} writes it"))
            continue
        records[record.name] = record
    return TestCosts(records, tuple(unread))
