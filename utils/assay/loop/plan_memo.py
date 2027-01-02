"""plan_memo — the decisions of the last call of `loop test`, each with the facts of the disk that it read.

Reason
    The plan of `loop test` decides for about 1,800 tests if an input changed.
    The tests read the same 50,000 facts again and again: a tracked file is an
    input of about 50 rules, and a test of a tool lists 100 folders that each
    other one lists too.  With no memo, a plan with no change took 13 s of
    CPU time, and 30 s to 60 s beside a landing.

Facts
    A fact is a kind and a path, such as the digest of a file, and its value
    is a text.  Facts.value() reads each fact one time between two calls of
    forget().  While the planner decides one test, the Facts note each fact
    that it gives.  A decision reads the disk only through them, so the notes
    hold all that it depends on.  A decision that reads anything else calls
    refuse(), and the memo does not keep it.

Decisions
    PlanMemo keeps the decision of each test with its facts and with the
    digest of its ctest record.  The next call reads each fact one time.  It
    drops each decision with a fact that has a different value, and the
    planner decides only these tests again.  The memo never decides that a
    test can stay out.  It gives back the fingerprint, and the planner
    compares it with the passes on record as it does for each fingerprint.

    The digest of a file comes from assay.core.digests.  A change of a file
    with the same length and the same time still gets a new change time of its
    inode, so the memo reads the file again.

    Two forked children can read one fact with two values, when a person saves
    a file while the plan runs.  The first value stays, and the memo keeps no
    decision that read the second one (PlanMemo.adopt()).

    A memo of different code of the planner, of a different Python or of
    different trees counts as no memo.  The code is each module of the package
    that a process loaded for one of the kept decisions: a process of this
    call, a forked child, or a process of an earlier call.

List of the tests
    ctest reads the test files of a build in 2.4 s.  kept_tests() keeps the
    list with the digest of the ctest program and of each test file.  A test
    file of CMake holds only the calls of STATIC_COMMANDS, and the list then
    depends on nothing else.  A file with a different call or with a variable
    gives no kept list, and a build with a file of CUSTOM_FILES gives none.

Files
    The memo is BUILD_DIR/affected-tests/plan-memo.json, and the list is
    tests.json beside it.  They stay on their host, because the digests hold
    the inodes of its files.  A file that does not read counts as no memo.
    `loop test` writes the memo before the tests run, so a call that stops in
    its tests leaves it too.

`guard selftest tests.loop.test_plan_memo` does a test of the module.
"""

import contextlib
import json
import os
import re
import sys
from collections.abc import Callable, Collection, Iterable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path

from assay.core import digests as digest_memo
from assay.readers import ctest as ctest_reader

# The format of the two files, and their names in the state directory of `loop test`.
FORMAT = "crucible-plan-memo 1"
MEMO_FILE = "plan-memo.json"
TESTS_FILE = "tests.json"
# The package whose modules are the code of the planner.
PACKAGE = "assay"
# The file of the tests of one directory of a build, and the calls of CMake in it that depend on no other file.
TEST_FILE = "CTestTestfile.cmake"
# The two files of the build directory that ctest reads before the test files.  Each can hold any call of CMake.
CUSTOM_FILES = ("CTestCustom.cmake", "CTestCustom.ctest")
SUBDIRECTORIES = "subdirs"
STATIC_COMMANDS = frozenset({"add_test", "set_tests_properties", SUBDIRECTORIES})
# A call of CMake, which starts a line, and a variable that ctest would expand.
CALL = re.compile(r"^[ \t]*([A-Za-z_]\w*)[ \t]*\(([^\n]*)", re.MULTILINE)
VARIABLE = re.compile(r"(?<!\\)\$(?:ENV|CACHE)?\{")
QUOTED = re.compile(r'"([^"]*)"')

# The kind and the path of a fact.
type Fact = tuple[str, str]
# The fields of a decision, as JSON holds them.
type Answer = list[object]


class Facts:
    """The facts of the disk of one call, each one read one time, and the notes of the decision that reads them."""

    __slots__ = ("_noted", "_readers", "_values")

    def __init__(self, readers: Mapping[str, Callable[[str], str]]) -> None:
        """Keep the reader of each kind of fact.  A reader takes the path of the fact and returns its value."""
        self._readers = dict(readers)
        self._values: dict[Fact, str] = {}
        self._noted: set[Fact] | None = None

    def value(self, kind: str, path: str) -> str:
        """Return the value of a fact, and note the fact.  Complexity: one read for each fact between two forget()."""
        found = self.known(kind, path)
        if self._noted is not None:
            self._noted.add((kind, path))
        return found

    def known(self, kind: str, path: str) -> str:
        """Return the value of a fact with no note, for a question that is no part of the decision."""
        fact = (kind, path)
        found = self._values.get(fact)
        if found is None:
            # A reader can ask for other facts.  They are parts of this one, so they get no note.
            held, self._noted = self._noted, None
            try:
                found = self._values[fact] = self._readers[kind](path)
            finally:
                self._noted = held
        return found

    def begin(self) -> None:
        """Start the notes of one decision."""
        self._noted = set()

    def refuse(self) -> None:
        """Tell that the decision reads something that is no fact.  end() then gives None."""
        self._noted = None

    def end(self) -> set[Fact] | None:
        """Return the facts that the decision read, or None after refuse(), and stop the notes."""
        noted, self._noted = self._noted, None
        return noted

    def adopt(self, values: Mapping[Fact, str]) -> None:
        """Take the values that a forked child read.  A fact that has a value keeps it."""
        for fact, value in values.items():
            self._values.setdefault(fact, value)

    def forget(self) -> None:
        """Drop each value.  The next question for a fact reads the disk again."""
        self._values.clear()


@dataclass(slots=True)
class Kept:
    """The kept decision of one test: the digest of its ctest record, the numbers of its facts, and its fields."""

    entry: str
    facts: list[int]
    answer: Answer


@dataclass(frozen=True, slots=True)
class Part:
    """The decisions of some tests that a forked child made, with their own table of facts."""

    facts: list[Fact]
    values: list[str]
    tests: dict[str, Kept]


class PlanMemo:
    """The kept decisions of the tests of one build directory (the decisions)."""

    __slots__ = ("_facts", "_is_compared", "_numbers", "_table", "_tests", "_values")

    def __init__(self, facts: Facts) -> None:
        """Start with no decision.  `facts` gives the value of each fact."""
        self._facts = facts
        self._table: list[Fact] = []
        self._values: list[str] = []
        self._numbers: dict[Fact, int] = {}
        self._tests: dict[str, Kept] = {}
        self._is_compared = True

    def load(self, document: Mapping[str, object]) -> None:
        """Take the decisions of a document of document().  A part with a different shape gives no decision."""
        facts, values, tests = document.get("facts"), document.get("values"), document.get("tests")
        if not (isinstance(facts, list) and isinstance(values, list) and isinstance(tests, dict)):
            return
        with contextlib.suppress(ValueError, TypeError):
            table = [(str(kind), str(path)) for kind, path in facts]
            kept = {str(name): Kept(entry, numbers, answer) for name, (entry, numbers, answer) in tests.items()}
            if len(table) == len(values):
                self._table, self._values, self._tests = table, values, kept
                self._numbers = {fact: number for number, fact in enumerate(table)}
                self._is_compared = False

    def document(self) -> dict[str, object]:
        """Return the decisions as JSON objects, with only the facts that one of them read.

        Complexity: linear in the facts of each decision.
        """
        used = sorted({number for kept in self._tests.values() for number in kept.facts})
        places = {number: place for place, number in enumerate(used)}
        return {
            "facts": [self._table[number] for number in used],
            "values": [self._values[number] for number in used],
            "tests": {
                name: [kept.entry, [places[number] for number in kept.facts], kept.answer]
                for name, kept in self._tests.items()
            },
        }

    def compare(self) -> bool:
        """Read each fact of the kept decisions, drop each decision with a different one, and tell if no one went.

        Complexity: one read of each fact, and after a change one look at each fact of each decision.
        """
        value = self._facts.value
        changed = {number for number, fact in enumerate(self._table) if value(*fact) != self._values[number]}
        self._is_compared = True
        if changed:
            self._tests = {name: kept for name, kept in self._tests.items() if changed.isdisjoint(kept.facts)}
        return not changed

    def holds_outside(self, folder: str) -> bool:
        """Tell if the memo has a decision, and each fact of a path outside of a folder has its kept value.

        `folder` ends with "/".  Complexity: one read of each such fact, up to the first different one.
        """
        value = self._facts.value
        rows = zip(self._table, self._values, strict=True)
        return bool(self._tests) and all(value(*fact) == kept for fact, kept in rows if not fact[1].startswith(folder))

    def find(self, name: str, entry: str) -> Answer | None:
        """Return the kept decision of a test with the same ctest record and the same facts, or None."""
        if not self._is_compared:
            self.compare()
        kept = self._tests.get(name)
        return kept.answer if kept is not None and kept.entry == entry else None

    def keep(self, name: str, entry: str, facts: Collection[Fact] | None, answer: Answer) -> None:
        """Keep the decision of a test with its facts, or drop the kept one when `facts` is None."""
        if not self._is_compared:
            self.compare()
        if facts is None:
            self._tests.pop(name, None)
            return
        self._tests[name] = Kept(entry, [self._number(fact) for fact in facts], answer)

    def paths(self, kind: str) -> list[str]:
        """Return the path of each fact of a kind that a kept decision read.  Complexity: linear in their facts."""
        used = {number for kept in self._tests.values() for number in kept.facts}
        return [path for number, (found, path) in enumerate(self._table) if found == kind and number in used]

    def retain(self, names: Collection[str]) -> None:
        """Drop the decision of each test that the build does not register any more."""
        self._tests = {name: kept for name, kept in self._tests.items() if name in names}

    def _number(self, fact: Fact) -> int:
        """Return the number of a fact in the table, with its value of now.

        No kept decision has the older value, because compare() dropped each one.
        """
        number = self._numbers.get(fact)
        if number is None:
            number = self._numbers[fact] = len(self._table)
            self._table.append(fact)
            self._values.append("")
        self._values[number] = self._facts.value(*fact)
        return number

    def part(self, names: Iterable[str]) -> Part:
        """Return the kept decisions of some tests, for the process that forked this one."""
        tests = {name: self._tests[name] for name in names if name in self._tests}
        used = sorted({number for kept in tests.values() for number in kept.facts})
        places = {number: place for place, number in enumerate(used)}
        moved = {
            name: Kept(kept.entry, [places[number] for number in kept.facts], kept.answer)
            for name, kept in tests.items()
        }
        return Part([self._table[number] for number in used], [self._values[number] for number in used], moved)

    def adopt(self, part: Part) -> None:
        """Take the decisions of a forked child, with the values of its facts.

        A file can change between the reads of two children.  The first value of a fact then stays, and the memo does
        not keep a decision that read a different one.
        """
        if not self._is_compared:
            self.compare()
        self._facts.adopt(dict(zip(part.facts, part.values, strict=True)))
        same = {
            place: self._number(fact)
            for place, (fact, value) in enumerate(zip(part.facts, part.values, strict=True))
            if self._facts.value(*fact) == value
        }
        for name, kept in part.tests.items():
            if same.keys() >= set(kept.facts):
                self._tests[name] = Kept(kept.entry, [same[place] for place in kept.facts], kept.answer)
            else:
                self._tests.pop(name, None)

    def forget(self) -> None:
        """Compare each fact again before the next decision, because the disk can change."""
        self._facts.forget()
        self._is_compared = False


def code_files() -> list[str]:
    """Return the file of each module of the package that this process loaded, sorted (the decisions)."""
    found = (
        getattr(module, "__file__", None) for name, module in list(sys.modules.items()) if name.startswith(PACKAGE)
    )
    return sorted({os.path.realpath(file) for file in found if file})


def read_file(path: Path) -> dict[str, object]:
    """Return the document of a file of this module, or an empty one for a file that is not there or does not read."""
    try:
        document = json.loads(path.read_bytes())
    except OSError, ValueError:
        return {}
    return document if isinstance(document, dict) and document.get("format") == FORMAT else {}


def write_file(path: Path, document: Mapping[str, object]) -> None:
    """Write a document through a temporary file and a rename.

    A write that fails leaves the earlier file.  The next call compares each fact of it, as of each memo.
    """
    temporary = path.with_name(f".{path.name}.{os.getpid()}")
    text = json.dumps({"format": FORMAT, **document}, separators=(",", ":"))
    try:
        temporary.write_text(text, encoding="utf-8", errors="surrogateescape")
        os.replace(temporary, path)
    except OSError:
        with contextlib.suppress(OSError):
            temporary.unlink()


def are_same(digests: digest_memo.DigestMemo, files: object) -> bool:
    """Tell if each file of a mapping has the digest that stands beside it."""
    if not isinstance(files, dict) or not files:
        return False
    return all(digests.digest(path) == answer for path, answer in files.items())


def test_files(build_dir: Path) -> list[str] | None:
    """Return each test file that ctest reads for a build, or None when the list of the tests depends on more.

    The absent files of CUSTOM_FILES are in the list, so a new one gets a different digest.  Complexity: linear in the
    length of the files.
    """
    found = [str(build_dir / name) for name in CUSTOM_FILES]
    if any(os.path.lexists(path) for path in found):
        return None
    pending = [build_dir]
    while pending:
        directory = pending.pop()
        path = directory / TEST_FILE
        if str(path) in found:
            continue
        # ctest reads no test of a directory with no test file.  A new file there then gets a different digest.
        found.append(str(path))
        try:
            text = path.read_text(encoding="utf-8", errors="surrogateescape")
        except FileNotFoundError:
            continue
        except OSError:
            return None
        calls = CALL.findall(text)
        if not STATIC_COMMANDS.issuperset(name.lower() for name, _ in calls) or VARIABLE.search(text):
            return None
        for name, words in calls:
            if name.lower() == SUBDIRECTORIES:
                named = QUOTED.findall(words)
                if not named:
                    return None
                pending += [directory / word for word in named]
    return found


def entries_of(rows: object) -> tuple[ctest_reader.TestEntry, ...] | None:
    """Return the tests of the rows of a kept list, or None for rows with a different shape."""
    try:
        return tuple(
            ctest_reader.TestEntry(
                name, tuple(command), {key: tuple(words) for key, words in properties.items()}, file, line
            )
            for name, command, properties, file, line in rows  # type: ignore[attr-defined]
        )
    except TypeError, ValueError, AttributeError:
        return None


def kept_tests(
    build_dir: Path,
    path: Path,
    program: str,
    digests: digest_memo.DigestMemo,
    read: Callable[[], Sequence[ctest_reader.TestEntry]],
) -> tuple[ctest_reader.TestEntry, ...]:
    """Return the tests of a build from the kept list, or from `read`, and then keep them (the list of the tests).

    Args:
        build_dir: The build directory
        path: The file of the kept list
        program: The ctest program of the build
        digests: The digest memo of the call
        read: The function that asks ctest

    Complexity: one digest of each test file, and one read of the list.
    """
    document = read_file(path)
    if are_same(digests, document.get("files")):
        kept = entries_of(document.get("tests"))
        if kept is not None:
            return kept
    # The files get their digests before ctest reads them.  A change after that gives the list a different digest.
    files = test_files(build_dir)
    answers = {name: digests.digest(name) for name in [*files, os.path.realpath(program)]} if files is not None else {}
    found = tuple(read())
    if answers:
        rows = [[test.name, test.command, dict(test.properties), test.file, test.line] for test in found]
        write_file(path, {"files": answers, "tests": rows})
    else:
        path.unlink(missing_ok=True)
    return found
