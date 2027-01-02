"""The test of the frame of the random programs (programs/), with no compile: the draws, the shrinker, the answers and
the table of the later calls.

`guard selftest tests.guard.engines.plugin.test_program_frame` runs the test.  Exit 0 when each case holds, else 1.
"""

import itertools
import random
from collections import Counter
from collections.abc import Iterator, Sequence

from assay.core import testing
from assay.tests.guard.engines.plugin import test_borrow_programs as borrow_programs
from assay.tests.guard.engines.plugin.programs import draws, frame, later_calls


def words_of(source: draws.Draws) -> tuple[str, ...]:
    """Return some words that a small writer picks with each kind of draw."""
    words = []
    for _ in range(source.randint(1, 9)):
        word = source.choice(("leaf", "branch", "root"))
        words.append(f"{word}s" if source.random() < 0.3 else word)
    return tuple(words)


def program_of_words(source: draws.Draws) -> frame.Program:
    """Return a program whose code is one line for each word."""
    return frame.Program("\n".join(words_of(source)), is_stale=True, draws=source.made)


def draw_cases(expect: testing.Expect) -> None:
    """Check that the draws give the choices of random.Random, and that a list of draws runs again."""
    plain, recorded = random.Random(7), random.Random(7)
    items = ("one", "two", "three")
    wanted = [(plain.choice(items), plain.randint(2, 11), plain.random()) for _ in range(200)]
    source = draws.Draws(recorded)
    found = [(source.choice(items), source.randint(2, 11), source.random()) for _ in range(200)]
    expect("a source gives the choices of random.Random, in the same order", found == wanted)
    again = draws.Draws(given=source.made)
    found = [(again.choice(items), again.randint(2, 11), again.random()) for _ in range(200)]
    expect("the list of the draws gives the same choices again", found == wanted and again.made == source.made)
    ended = draws.Draws()
    expect(
        "after the end of the list each choice is the first one",
        (ended.choice(items), ended.randint(2, 11), ended.random()) == ("one", 2, 0.0),
    )
    large = draws.Draws(given=(9, 99, 5.0))
    expect(
        "a draw that is too large counts as the last item",
        (large.choice(items), large.randint(2, 11)) == ("three", 11) and large.random() < 1.0,
    )
    whole = (3, 0.5, 1)
    smaller = list(draws.smaller_lists(whole))
    expect(
        "each smaller list leaves out a run or lowers one draw, and the list itself is none of them",
        whole not in smaller and all(len(one) < 3 or sum(a != b for a, b in zip(one, whole)) == 1 for one in smaller),
    )


def shrinker_cases(expect: testing.Expect) -> None:
    """Check that the shrinker ends at a smallest program that fails, and that it asks for no program two times."""
    asked: Counter[str] = Counter()
    largest = 0

    def smaller(program: frame.Program) -> Iterator[frame.Program]:
        """Give the program of each smaller list of draws."""
        return (program_of_words(draws.Draws(given=one)) for one in draws.smaller_lists(program.draws))

    def fails(candidates: Sequence[frame.Program]) -> list[bool]:
        """Tell that a program fails when it holds one root and one leaf."""
        nonlocal largest
        largest = max(largest, len(candidates))
        asked.update(one.code for one in candidates)
        return ["roots" in one.code.split("\n") and "leaf" in one.code.split("\n") for one in candidates]

    results = set()
    for seed in range(60):
        program = program_of_words(draws.Draws(random.Random(seed)))
        if fails([program])[0]:
            asked.clear()
            small = frame.shrink(program, smaller, fails)
            results.add(tuple(sorted(small.code.split("\n"))))
            expect(f"seed {seed}: the shrinker asks for each program one time", max(asked.values(), default=1) == 1)
    expect("each failing program ends at the two words that make it fail", results == {("leaf", "roots")})
    expect("one call of the judge gets a batch at the most", largest <= frame.SHRINK_BATCH)


def answer_cases(expect: testing.Expect) -> None:
    """Check which answers are a failure of a program."""
    right, stale = frame.Program("right", is_stale=False), frame.Program("stale", is_stale=True)
    price = frame.Program("price", is_stale=False, may_refuse=True)
    gap = frame.Program("gap", is_stale=True, gap="a gap")
    both, none = frame.Answers(frozenset({0}), frozenset({0})), frame.Answers(frozenset(), frozenset())
    refused, ran = frame.Answers(frozenset({0}), frozenset()), frame.Answers(frozenset(), frozenset({0}))
    table = (
        ("a right program with no answer", none.failures(0, right), 0),
        ("a right program that the plugin refuses", refused.failures(0, right), 1),
        ("a right program that the plugin may refuse", refused.failures(0, price), 0),
        ("a right program with a stale run", ran.failures(0, right), 1),
        ("a stale program that both see", both.failures(0, stale), 0),
        ("a stale program that the plugin accepts", ran.failures(0, stale), 1),
        ("a stale program with a right run", refused.failures(0, stale), 1),
        ("a known gap that the plugin accepts", ran.failures(0, gap), 0),
        ("a known gap that the plugin refuses", both.failures(0, gap), 1),
        ("a stale program with no run", frame.Answers(frozenset({0}), None).failures(0, stale), 0),
    )
    for name, found, count in table:
        expect(f"{name} gives {count} failures", len(found) == count)


def file_cases(expect: testing.Expect) -> None:
    """Check the text of a file and the lines of its programs."""
    helper = "int shared() noexcept;"
    programs = tuple(
        frame.Program(code, is_stale=False, helpers=(helper,))
        for code in ("int program_@() {\n    return @;\n}", "int program_@();")
    )
    text, spans = frame.Batch("file", "// prelude\n", programs).source()
    lines = text.split("\n")
    expect("a helper of two programs stands one time", text.count(helper) == 1)
    expect(
        "each program stands on its lines with its number",
        [lines[first - 1 : last] for first, last in spans]
        == [["int program_0() {", "    return 0;", "}"], ["int program_1();"]],
    )


def table_cases(expect: testing.Expect) -> None:
    """Check the table of the later calls: its share, its known gaps and its smaller forms."""
    share = later_calls.share_of_cases()
    expect("no program stands two times in the share", len(set(share)) == len(share))
    for rows, part in zip(later_calls.TABLES, ("way", "wrapper", "place", "store", "end", "form"), strict=True):
        names = [row.name for row in rows]
        expect(f"each name of a {part} stands one time in its table", len(set(names)) == len(names))
        missing = [row.name for row in rows if all(getattr(case, part) != row for case in share)]
        expect(f"each {part} stands in the share: {missing}", missing == [])
    programs = [case.program() for case in share]
    whole = Counter(
        case.gap() for case in later_calls.all_cases() if case.gap() and case.way.takes and case.form.is_late
    )
    for gap in later_calls.GAPS:
        counts = (sum(program.gap == gap.name for program in programs), whole[gap.name])
        expect(f"the row of the gap {gap.name} tells its counts {counts}", counts == (gap.in_share, gap.in_table))
    last = next(iter(later_calls.all_cases(later_calls.count_of_cases() - 1)))
    expect("the last case of the table has the last row of each part", last.way == later_calls.WAYS[-1])
    expect("the steps of a program name its case", later_calls.case_of(last.program().steps) == last)
    forms = [later_calls.case_of(one.steps) for one in later_calls.smaller_forms(last.program())]
    expect(
        "the smaller forms of a case change one or more parts to the plainest row, and keep the form",
        len(set(forms)) == 31 and last not in forms and all(one.form == last.form for one in forms),
    )


def writer_cases(expect: testing.Expect) -> None:
    """Check that the draws of a program write this program again, for each writer of the programs with owners."""
    makers = (borrow_programs.file_with_owners, borrow_programs.file_with_regions)
    for seed, maker in itertools.product(range(3), makers):
        batch = maker(seed)
        written = [program for program in batch.programs if program.writer]
        again = [borrow_programs.written_again(program.writer, draws.Draws(given=program.draws)) for program in written]
        expect(f"{batch.name}: the draws write each program again", again == written)


def main(argv: Sequence[str]) -> int:
    """Run the test and return its exit code."""
    cases = (draw_cases, shrinker_cases, answer_cases, file_cases, table_cases, writer_cases)
    return testing.run(__name__.removeprefix("assay."), argv, cases)
