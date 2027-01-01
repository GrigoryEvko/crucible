"""The test of the memo of the plan of `loop test` (assay.loop.plan_memo).

`guard selftest tests.loop.test_plan_memo` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The cases plant a git work tree with a master guard, rules, a program and a
script test, and change one input after the other.  After each change, two
planners decide each test.  One has the memo of the last call, and one reads
everything from the disk.  Their decisions must be the same.  A memo that
misses a fact gives the older decision, and the two then differ.
"""

import json
import os
import random
import shutil
import tempfile
from collections.abc import Callable, Iterator
from contextlib import contextmanager
from dataclasses import replace
from pathlib import Path
from unittest import mock

from assay.core import digests, git, registry, testing
from assay.loop import affected, plan_memo, readset
from assay.readers import ctest as ctest_reader

# The steps of the random changes, and the seed of their sequence.
STEPS = 24
SEED = 20270101


class Plant:
    """A planted tree with its tests, and the memo of its last call as the file holds it."""

    def __init__(self, root: Path) -> None:
        """Plant the tree of the guard tests of assay.loop.affected, a program and a script test with their read sets."""
        self.fake = affected.GuardFake(root, "/no/ctest")
        self.source, self.build = self.fake.source_dir, self.fake.build_dir
        self.trees = affected.Trees(str(self.source), str(self.build))
        self.memo = ""
        self.deep = self.source / "data" / "alpha" / "deep" / "deeper" / "part.h"
        self.opened = self.source / "data" / "opened.txt"
        self.listed = self.source / "data" / "listed"
        self.link = self.source / "data" / "link"
        self.program = self.build / "program"
        for path, text in ((self.deep, "int a;\n"), (self.opened, "one\n"), (self.listed / "first.txt", "")):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
        self.link.symlink_to("opened.txt")
        self.program.write_bytes(affected.synthetic_elf(allocated=b"\0text\0"))
        # The program of the test "linked" stands behind a link of a folder, and its command names a folder too.
        self.way, self.named = self.build / "way", self.build / "named"
        for folder in ("one", "two"):
            (self.build / folder).mkdir()
            (self.build / folder / "program").write_bytes(affected.synthetic_elf(allocated=folder.encode()))
        self.way.symlink_to("one")
        self.named.mkdir()
        prefix = ("/usr/bin/python3", "-S", str(self.fake.launcher), affected.LAUNCHER_SUBCOMMAND)
        guard = str(self.source / "utils" / "bin" / affected.GUARD_MASTER)
        self.tests = [
            ctest_reader.TestEntry(
                name,
                (
                    *prefix,
                    "--name",
                    name,
                    "/usr/bin/python3",
                    guard,
                    *(word.format(build=self.build) for word in words),
                ),
            )
            for name, words in affected.GUARD_TESTS
        ]
        for name, words in (("program", (str(self.program), "x")), ("script", ("/bin/sh", str(self.source / "a.sh")))):
            self.tests.append(ctest_reader.TestEntry(name, (*prefix, "--name", name, *words)))
            self.trace(name, words)
        linked = (str(self.way / "program"), str(self.named))
        self.tests += [
            ctest_reader.TestEntry("linked", (*prefix, "--name", "linked", *linked)),
            ctest_reader.TestEntry("plain", ("/bin/true",)),
        ]

    def replace_named(self) -> None:
        """Put a file at the place of the folder that the test "linked" names."""
        self.named.rmdir()
        self.named.write_text("a file\n", encoding="utf-8")

    def add_row(self) -> None:
        """Add the row of a rule of the launcher to the registry."""
        row = registry.measured_rule("step-memory", {"compile": 4, "link": 1, "test": 9}, "GB")
        self.fake.write("utils/registry.txt", registry.planted([*affected.GUARD_RULES, row]))

    def trace(self, name: str, command: tuple[str, ...]) -> None:
        """Write the read set of a test, as a traced run of now gives it."""
        parts = ((readset.READ, self.opened), (readset.LIST, self.listed), (readset.LINK, self.link))
        states = [(kind, readset.state_of(kind, str(path)), str(path)) for kind, path in parts]
        entries = [readset.Entry(kind, readset.KEY, state, state, path) for kind, state, path in states]
        path = Path(readset.read_set_file(self.build, name))
        path.parent.mkdir(parents=True, exist_ok=True)
        readset.write(str(path), readset.ReadSet("1", 0, True, command, entries))

    def planner(self, memo: str) -> affected.Planner:
        """Return a planner of a new call, with the document of a memo file or with none for ""."""
        kept = json.loads(memo) if memo else None
        return affected.Planner(self.trees, affected.empty_state(self.trees), affected.ResultStore(), kept)

    def decide(self) -> tuple[list[affected.Decision], list[affected.Decision], list[str]]:
        """Return the decisions with the memo and with none, and the names of the tests that the memo did not hold.

        The memo of the call then takes the place of the last one.
        """
        planner, plain = self.planner(self.memo), self.planner("")
        kept = [planner.kept_decision(test) for test in self.tests]
        missing = [test.name for test, decision in zip(self.tests, kept, strict=True) if decision is None]
        found = [decision or planner.classify(test) for test, decision in zip(self.tests, kept, strict=True)]
        self.memo = json.dumps(planner.memo_document())
        return (
            [replace(item, reads=None) for item in found],
            [replace(plain.classify(test), reads=None) for test in self.tests],
            missing,
        )


@contextmanager
def planted() -> Iterator[Plant]:
    """Give a planted tree with the memo of a first call."""
    with tempfile.TemporaryDirectory(prefix="plan-memo-") as folder:
        plant = Plant(Path(folder).resolve())
        plant.decide()
        yield plant


def replace_link(path: Path, target: str) -> None:
    """Give a symbolic link a different target."""
    path.unlink()
    path.symlink_to(target)


def rewrite_at_one_time(path: Path, text: str) -> None:
    """Write a file with a text of the same length, and give the file its earlier times again."""
    before = path.stat()
    assert before.st_size == len(text.encode())
    path.write_text(text, encoding="utf-8")
    os.utime(path, ns=(before.st_atime_ns, before.st_mtime_ns))


def change_cases(expect: testing.Expect) -> None:
    """Hold each kind of a change: the tests of the changed input get a new decision, and each other one keeps its own."""
    with planted() as plant:
        found, plain, missing = plant.decide()
        kinds = {decision.test.name: decision.kind for decision in found}
        expect(
            f"with no change, the memo holds each decision, and it is the one from the disk: {missing}",
            missing == [] and found == plain and (kinds["program"], kinds["script"]) == ("executable", "traced"),
        )
        alpha, read = {"guard_alpha"}, {"program", "script"}
        place = next(index for index, test in enumerate(plant.tests) if test.name == "program")
        longer = replace(plant.tests[place], command=(*plant.tests[place].command, "y"))
        cases: tuple[tuple[str, Callable[[], object], set[str]], ...] = (
            ("a touched file that a test opens", lambda: os.utime(plant.opened, ns=(1, 1)), read),
            ("a new target of a link that a test follows", lambda: replace_link(plant.link, "listed"), read),
            ("a new target of a folder on the way to a program", lambda: replace_link(plant.way, "two"), {"linked"}),
            ("a file in place of a folder that a command names", plant.replace_named, {"linked"}),
            ("a new row of the launcher", plant.add_row, read | {"linked"}),
            ("a header two folders deep", lambda: plant.deep.write_text("int b;\nint c;\n"), alpha),
            ("the same length and the same time", lambda: rewrite_at_one_time(plant.deep, "int c;\nint b;\n"), alpha),
            (
                "the same length and time of a file that a test opens",
                lambda: rewrite_at_one_time(plant.opened, "two\n"),
                read,
            ),
            ("a new file in a folder that a test lists", (plant.listed / "second.txt").touch, read | {"guard_beta"}),
            ("a removed file of a scope", plant.deep.unlink, alpha | {"guard_beta"}),
            ("a removed file that a test opens", plant.opened.unlink, read | {"guard_beta"}),
            ("a new program", lambda: plant.program.write_bytes(affected.synthetic_elf(b"\0other\0")), {"program"}),
            ("a changed command line", lambda: plant.tests.__setitem__(place, longer), {"program"}),
            ("a commit", lambda: git.commit_all(plant.source, "a second commit"), {"guard_delta"}),
        )
        for label, change, names in cases:
            change()
            found, plain, missing = plant.decide()
            expect(
                f"{label}: the memo drops the decisions of its tests {sorted(missing)}, and each decision is the one from "
                "the disk",
                names <= set(missing) and found == plain and len(missing) < len(plant.tests),
            )
        with testing.environment_variable("WINDOW_OF_A_SHELL", "7"):
            found, plain, missing = plant.decide()
        expect(
            f"a variable that the launcher drops changes only the test with no launcher: {missing}",
            missing == ["plain"] and found == plain,
        )
        with testing.environment_variable("PATH", "/usr/bin"):
            found, plain, missing = plant.decide()
        expect(
            f"a different environment drops the decisions of the tests that get it: {sorted(missing)}",
            {"plain", "program", "linked"} <= set(missing) and found == plain,
        )


def random_cases(expect: testing.Expect) -> None:
    """Hold a fixed random sequence of changes: after each one, each decision is the one from the disk."""
    numbers = random.Random(SEED)
    with planted() as plant:
        files = [path for path in sorted(plant.source.rglob("*")) if path.is_file() and ".git" not in path.parts]
        files = [path for path in files if path.suffix in (".txt", ".h", ".py") and plant.build not in path.parents]
        different = []
        for step in range(STEPS):
            path = numbers.choice(files)
            kind = numbers.choice(("write", "same", "remove", "touch", "mode", "folder", "link", "trace", "commit"))
            if kind == "same" and path.is_file():
                rewrite_at_one_time(path, path.read_text(encoding="utf-8")[::-1])
            elif kind == "remove":
                path.unlink(missing_ok=True)
            elif kind == "touch" and path.exists():
                os.utime(path)
            elif kind == "mode" and path.exists():
                path.chmod(path.stat().st_mode ^ 0o100)
            elif kind == "folder":
                (plant.listed / f"{step}.txt").touch()
            elif kind == "link":
                plant.link.unlink(missing_ok=True)
                plant.link.symlink_to(numbers.choice(("opened.txt", "listed", "absent")))
            elif kind == "trace":
                plant.trace("program", (str(plant.program), "x"))
            elif kind == "commit":
                (plant.source / "counter.txt").write_text(str(step), encoding="utf-8")
                git.commit_all(plant.source, f"commit {step}")
            else:
                path.write_text(f"VALUE = {step}\n", encoding="utf-8")
            found, plain, _ = plant.decide()
            if found != plain:
                different.append(f"{step}: {kind} {path.name}")
        expect(
            f"after each of {STEPS} random changes, each decision is the one from the disk: {different}", not different
        )


def owner_cases(expect: testing.Expect) -> None:
    """Hold the memo of a different tree, of different code and of a damaged file: none of them gives a decision."""
    with planted() as plant:
        held = len(plant.planner(plant.memo).memo.document()["tests"])  # type: ignore[arg-type]
        document = json.loads(plant.memo)
        other = plant.source.with_name("other")
        shutil.copytree(plant.source, other, symlinks=True)
        trees = affected.Trees(str(other), str(other / "build"))
        moved = affected.Planner(trees, affected.empty_state(trees), affected.ResultStore(), document)
        code = next(iter(document["code"]))
        cases = {
            "a different tree": moved,
            "different code": plant.planner(json.dumps({**document, "code": {**document["code"], code: "x"}})),
            "a different Python": plant.planner(json.dumps({**document, "owner": ["3", *document["owner"][1:]]})),
            "a document of a different shape": plant.planner(json.dumps({**document, "facts": [["digest"]]})),
        }
        given = {name: len(planner.memo.document()["tests"]) for name, planner in cases.items()}  # type: ignore[arg-type]
        expect(
            f"only the memo of the same tree, code and Python counts: {held} and {given}",
            held > 0 and not any(given.values()),
        )
        path = plant.build / plan_memo.MEMO_FILE
        path.write_text("{damaged", encoding="utf-8")
        expect("a damaged file counts as no memo", plan_memo.read_file(path) == {})
        plan_memo.write_file(path, document)
        expect("a written memo reads back", plan_memo.read_file(path)["tests"] == document["tests"])
        plan_memo.write_file(path / "no-folder", document)
        expect("a write that fails gives no error", path.is_file())


def refused_cases(expect: testing.Expect) -> None:
    """Hold a decision that reads something that is no fact: the memo does not keep it."""
    value = ["one"]
    facts = plan_memo.Facts({"word": lambda _path: value[0]})
    memo = plan_memo.PlanMemo(facts)
    facts.begin()
    facts.value("word", "a")
    memo.keep("whole", "entry", facts.end(), ["answer"])
    facts.begin()
    facts.refuse()
    facts.value("word", "a")
    memo.keep("refused", "entry", facts.end(), ["answer"])
    expect(
        "the memo keeps no refused decision",
        (memo.find("whole", "entry"), memo.find("refused", "entry")) == (["answer"], None),
    )
    expect("a different record of the test gives no decision", memo.find("whole", "other") is None)
    value[0] = "two"
    expect("a fact stays the same in one call", memo.find("whole", "entry") == ["answer"])
    memo.forget()
    expect("after forget(), a changed fact drops the decision", memo.find("whole", "entry") is None)
    memo.keep("gone", "entry", set(), ["answer"])
    memo.retain({"other"})
    expect("a test that is not registered any more loses its decision", memo.find("gone", "entry") is None)


def part_cases(expect: testing.Expect) -> None:
    """Hold two children that read one fact with two values, because a person saved the file between the two reads."""
    disk = ["one"]
    readers = {"word": lambda _path: disk[0]}
    parts = []
    for name, value in (("first", "one"), ("second", "two")):
        disk[0] = value
        facts = plan_memo.Facts(readers)
        child = plan_memo.PlanMemo(facts)
        facts.begin()
        facts.value("word", "shared")
        child.keep(name, "entry", facts.end(), [name])
        parts.append(child.part([name]))
    memo = plan_memo.PlanMemo(plan_memo.Facts(readers))
    for part in parts:
        memo.adopt(part)
    expect(
        "the memo keeps the decision of the first value, and not the one of the second value",
        (memo.find("first", "entry"), memo.find("second", "entry")) == (["first"], None),
    )
    memo.forget()
    expect("the second value on the disk drops the decision of the first one", memo.find("first", "entry") is None)


def warm_cases(expect: testing.Expect) -> None:
    """Hold a change of the source tree between the warm start and the decision: the memo keeps the inputs of now."""
    rows = [affected.GUARD_RULES[0].replace("scope=data/alpha/", "scope=data/"), *affected.GUARD_RULES[1:]]
    later = "utils/assay/fake/later.py"
    for label, name, text, touched in (
        ("a changed scope row", "utils/registry.txt", registry.planted(rows), "data/later/item.txt"),
        ("a module with one more import", "utils/assay/fake/shared.py", "from assay.fake import later\n", later),
    ):
        with planted() as plant:
            plant.fake.write(touched, "VALUE = 1\n")
            planner = plant.planner("")
            planner.warm()
            plant.fake.write(name, text)
            planner.forget()
            plain = plant.planner("")
            found = [replace(planner.classify(test), reads=None) for test in plant.tests]
            wanted = [replace(plain.classify(test), reads=None) for test in plant.tests]
            plant.memo = json.dumps(planner.memo_document())
            plant.fake.write(touched, "VALUE = 2\n")
            after, from_disk, missing = plant.decide()
            expect(
                f"{label} after the warm start gives the decisions of the new tree, and a later change of a new input "
                f"drops its decision: {sorted(missing)}",
                found == wanted and "guard_alpha" in missing and after == from_disk,
            )


def secret_cases(expect: testing.Expect) -> None:
    """Hold the environment of a test with no launcher: the memo holds no name and no value of a variable."""
    with planted() as plant, testing.environment_variable("TOKEN_OF_A_PERSON", "planted-secret"):
        _found, _plain, missing = plant.decide()
        expect(
            f"a variable of the shell changes the test with no launcher, and the memo does not show it: {missing}",
            missing == ["plain"] and "TOKEN_OF_A_PERSON" not in plant.memo and "planted-secret" not in plant.memo,
        )


def code_cases(expect: testing.Expect) -> None:
    """Hold the code of the memo: the modules of the earlier call, of this call and of a child, as each one loaded them."""
    with planted() as plant:
        early, child, late = (plant.source.with_name(f"{name}.py") for name in ("early", "child", "late"))
        for path in (early, child, late):
            path.write_text("VALUE = 1\n", encoding="utf-8")
        process = os.getpid()
        # Two batches of tests with no decision in the memo, so children decide them.
        many = [
            ctest_reader.TestEntry(f"many_{index}", ("/bin/true", str(index)))
            for index in range(affected.CLASSIFY_BATCH + 1)
        ]

        def kept_after(files: Callable[[], list[str]], tests: list[ctest_reader.TestEntry]) -> set[str]:
            """Return the code of the memo after a call whose process loaded `files`, and keep that memo."""
            with mock.patch.object(plan_memo, "code_files", files):
                planner = plant.planner(plant.memo)
                planner.classify_ahead(tests)
                plant.memo = json.dumps(planner.memo_document())
            return set(json.loads(plant.memo)["code"])

        def holds_decisions() -> bool:
            """Tell if a new call takes the memo."""
            return plant.planner(plant.memo).kept_decision(plant.tests[0]) is not None

        kept_after(lambda: [str(early)], [])
        code = kept_after(lambda: [str(late)] if os.getpid() == process else [str(late), str(child)], many)
        expect(
            "the code of the memo holds the modules of the earlier call, of this call and of its children",
            {str(early), str(child), str(late)} <= code and holds_decisions(),
        )
        whole = plant.memo
        for path in (early, child, late):
            path.write_text("VALUE = 2\n", encoding="utf-8")
            expect(f"a change of the module {path.stem} gives no memo", not holds_decisions())
            path.write_text("VALUE = 1\n", encoding="utf-8")
        plant.memo = whole
        with mock.patch.object(plan_memo, "code_files", lambda: [str(late)]):
            planner = plant.planner(plant.memo)
            late.write_text("VALUE = 2\n", encoding="utf-8")
            planner.forget()
            plant.memo = json.dumps(planner.memo_document())
        expect("a module that changed after its load gives no memo", not holds_decisions())


def list_cases(expect: testing.Expect) -> None:
    """Hold the kept list of the tests: ctest runs again only when a test file changes or holds a different call."""
    with tempfile.TemporaryDirectory(prefix="plan-memo-list-") as folder:
        build = Path(folder).resolve()
        path, program, inner = build / plan_memo.TESTS_FILE, build / "ctest", build / "inner" / plan_memo.TEST_FILE
        program.write_text("program", encoding="utf-8")
        for name in ("inner", "later"):
            (build / name).mkdir()
        outer = build / plan_memo.TEST_FILE
        outer.write_text('add_test([=[a]=] "x")\nsubdirs("inner")\nsubdirs("later")\n', encoding="utf-8")
        inner.write_text('add_test([=[b]=] "y")\n', encoding="utf-8")
        entries = (ctest_reader.TestEntry("a", ("x", "1"), {"LABELS": ("one", "two")}, "f", 3),)
        reads = mock.Mock(return_value=entries)

        def listed() -> tuple[bool, int]:
            """Return True for the right tests of a new call, and the count of the runs of ctest in it."""
            before = reads.call_count
            found = plan_memo.kept_tests(build, path, str(program), digests.DigestMemo(), reads)
            return found == entries, reads.call_count - before

        expect("the first call asks ctest, and the second one does not", (listed(), listed()) == ((True, 1), (True, 0)))
        for label, change in (
            (
                "a changed test file of a subdirectory",
                lambda: inner.write_text('add_test([=[c]=] "y")\n', encoding="utf-8"),
            ),
            ("the same length and time", lambda: rewrite_at_one_time(inner, 'add_test([=[d]=] "y")\n')),
            ("a new test file", (build / "later" / plan_memo.TEST_FILE).touch),
            ("a different ctest", lambda: program.write_text("another", encoding="utf-8")),
            ("a removed test file", inner.unlink),
        ):
            change()
            expect(f"{label} asks ctest one time", (listed(), listed()) == ((True, 1), (True, 0)))
        for label, text in (
            ("a call of include()", 'include("x.cmake")\n'),
            ("a variable", 'add_test([=[a]=] "$ENV{HOME}")\n'),
        ):
            outer.write_text(text, encoding="utf-8")
            expect(f"a test file with {label} gives no kept list", (listed(), listed()) == ((True, 1), (True, 1)))
        outer.write_text('add_test([=[a]=] "x")\n', encoding="utf-8")
        expect("a plain test file gives a kept list again", (listed(), listed()) == ((True, 1), (True, 0)))
        for name in plan_memo.CUSTOM_FILES:
            (build / name).write_text("", encoding="utf-8")
            expect(f"a new {name} gives no kept list", (listed(), listed()) == ((True, 1), (True, 1)))
            (build / name).unlink()
            expect(f"a build with no {name} gives one again", (listed(), listed()) == ((True, 1), (True, 0)))


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    cases = (
        random_cases,
        change_cases,
        owner_cases,
        list_cases,
        refused_cases,
        part_cases,
        warm_cases,
        secret_cases,
        code_cases,
    )
    return testing.run(__name__.removeprefix("assay."), argv, cases)
