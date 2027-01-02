"""The test of the frame of the random programs (programs/), with no compile: the draws, the shrinker, the answers, the
tables of the later calls and of the thread bodies, and the walk of the linear values.

`guard selftest tests.guard.engines.plugin.test_program_frame` runs the test.  Exit 0 when each case holds, else 1.
"""

import itertools
import random
from collections import Counter
from collections.abc import Iterator, Sequence

from assay.core import testing
from assay.tests.guard.engines.plugin import test_borrow_programs as borrow_programs
from assay.tests.guard.engines.plugin.programs import draws, frame, later_calls, linear_steps, thread_bodies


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


def error_cases(expect: testing.Expect) -> None:
    """Check which program an error of the compile names."""
    batch = frame.Batch("errors", "", (), refusals=("race",))
    spans = [(10, 12), (20, 25)]
    header = "door.h:74:38: error: static assertion failed: a race"
    context = ("door.h: In instantiation of ‘void door()’:", "programs.cpp:5:9:   required from ‘void helper()’")
    asked = (*context, "programs.cpp:21:5:   required from here")
    table: tuple[tuple[str, list[str], list[int]], ...] = (
        ("an error on a line of a program", ["programs.cpp:11:3: error: a race"], [0]),
        ("an error in a template", [*asked, header], [1]),
        ("two errors with one context", [*asked, header, header], [1]),
        ("an error in a helper", [*asked, "programs.cpp:5:9: error: a race"], [1]),
        ("a finding of a different rule", [*asked, "door.h:1:1: error: quarantine: std-entity"], []),
    )
    for name, lines, programs in table:
        found = frame.programs_of_errors(lines, batch, "programs.cpp", spans)
        expect(f"{name} names the programs {programs}", sorted(found) == programs)
    counted = frame.Batch("errors", "", (), refusals=("quarantine: unconsumed",))
    lines = ["programs.cpp:11:3: error: quarantine: unconsumed v0"]
    found = frame.programs_of_errors(lines, counted, "programs.cpp", spans)
    expect("a finding of a counted rule is a refusal when the file names its kind", sorted(found) == [0])
    refused = (
        ("an error in a header with no context", [header]),
        ("an error after the context of a different one", [*asked, header, context[0], header]),
        ("an error of a different cause", ["programs.cpp:11:3: error: no such name"]),
        ("an error of the compiler itself", ["programs.cpp:11:3: internal compiler error: a race"]),
    )
    for name, lines in refused:
        try:
            frame.programs_of_errors(lines, batch, "programs.cpp", spans)
        except frame.BatchError:
            is_failure = True
        else:
            is_failure = False
        expect(f"{name} is a failure of the file", is_failure)


def step_cases(expect: testing.Expect) -> None:
    """Check the walk of the linear values: the faults of small programs, for the model and for the two other readers."""
    step = linear_steps.Step
    use, close = step(linear_steps.USE, ("v0",)), step(linear_steps.CONSUME, ("v0",))
    move, last = step(linear_steps.MOVE, ("v0", "v1")), step(linear_steps.CONSUME, ("v1",))
    refill, opened = step(linear_steps.REFILL, ("v0",)), step(linear_steps.OPEN, ("v1",))

    def path(*blocks: tuple[linear_steps.Step, ...], form: str = linear_steps.IF) -> linear_steps.Step:
        """Return a path with the blocks."""
        return step(linear_steps.PATH, text=form, blocks=blocks)

    def loop(*steps: linear_steps.Step, form: str = linear_steps.WHILE) -> linear_steps.Step:
        """Return a loop over the steps."""
        return step(linear_steps.LOOP, text=form, blocks=(steps,))

    def leave(kind: str, *steps: linear_steps.Step) -> linear_steps.Step:
        """Return a way out with the steps."""
        return step(kind, blocks=(steps,))

    fall, endless = linear_steps.FALL, linear_steps.ENDLESS
    table: tuple[tuple[str, tuple[linear_steps.Step, ...], tuple[str, ...]], ...] = (
        ("one consume", (use, close), ()),
        ("no consume", (use,), ("end of a value that is live",)),
        ("two consumes", (close, close), ("consume of a value that is gone",)),
        ("a use after the consume", (close, use), ("use of a value that is gone",)),
        ("a consume of the new name", (move, last), ()),
        ("a consume of the old name", (move, last, close), ("consume of a value that is gone",)),
        ("a new value after the consume", (close, refill, close), ()),
        ("a new value over a live one", (refill, close), ("new value of a value that is live",)),
        ("a consume on each path", (path((close,), (move, last)),), ()),
        ("a consume on one path", (path((close,), ()),), ("end of a value that is live or gone",)),
        ("a consume in the second case", (path((use,), (close,), form=fall),), ()),
        ("two cases", (path((close,), (close,), form=fall),), ("consume of a value that is live or gone",)),
        ("a return with a consume", (leave(linear_steps.RETURN, close), close), ()),
        ("a return with a live value", (leave(linear_steps.RETURN), close), ("early return of a value that is live",)),
        ("a consume in a loop", (loop(close, form=linear_steps.DO),), ("consume of a value that is live or gone",)),
        ("a consume at a break", (loop(leave(linear_steps.BREAK, close)),), ("end of a value that is live or gone",)),
        ("a consume at the only way out", (loop(leave(linear_steps.BREAK, close), form=endless),), ()),
        ("a break", (loop(opened, leave(linear_steps.BREAK), last), close), ("break of a value that is live",)),
        ("a next turn", (loop(opened, leave("continue"), last), close), ("continue of a value that is live",)),
        ("a wrong step", (step(linear_steps.WRONG, ("v0",)),), ("wrong step",)),
    )
    for name, steps, faults in table:
        found = linear_steps.faults_of(steps, frozenset(), linear_steps.MODEL)
        expect(f"{name}: the faults are {faults}, and the walk finds {found}", found == faults)
    views = (linear_steps.MODEL, linear_steps.View(hidden=(linear_steps.MOVE,)), linear_steps.RULE)
    answers = [bool(linear_steps.faults_of((close, move), frozenset({"v1"}), view)) for view in views]
    expect("a reader that hides the moves does not tell a move of a value that is gone", answers == [True, False, True])
    answers = [bool(linear_steps.faults_of((close, close), frozenset({"v0"}), view)) for view in views]
    expect("the rule does not see a free value", answers == [True, True, False])
    expect("a free value can end live", not linear_steps.faults_of((), frozenset({"v0"}), linear_steps.MODEL))
    for count in (0, 2):
        changed = linear_steps.with_count((loop(close, move), last), close, count)
        kinds_left = [one.kind for one in linear_steps.each_step(changed)]
        expect(f"a slip leaves {count} of a consume", kinds_left.count("consume") == count + 1)
    share = linear_steps.file_of_share(10, 2).programs
    expect("each program of the share has at most one kind of a fault", all(len(one.faults) < 2 for one in share))
    kinds = {(one.writer, one.faults) for one in share if one.faults}
    expect(f"the share has {len(kinds)} kinds of a fault", len(kinds) > 40)
    for family in linear_steps.FAMILIES:
        batch = linear_steps.file_of(1, family, 30)
        again = [linear_steps.write_program(draws.Draws(given=one.draws), family) for one in batch.programs]
        expect(f"{family.name}: the draws write each program again", list(batch.programs) == again)
        count = sum(one.is_stale for one in batch.programs)
        expect(f"{family.name}: the programs are right and faulty, {count} of 30", 0 < count < 30)


def body_cases(expect: testing.Expect) -> None:
    """Check the table of the thread bodies: its names, its share, its known gaps and its model."""
    share = thread_bodies.share_of_cases()
    whole = list(thread_bodies.all_cases())
    expect("no program stands two times in the share", len(set(share)) == len(share))
    names = [way.name for way in thread_bodies.WAYS]
    expect("each name of a way stands one time in its table", len(set(names)) == len(names))
    missing = {way.name for way in thread_bodies.WAYS} - {case.left.way.name for case in share if case.is_race()}
    writing = {way.name for way in thread_bodies.WAYS if way.write and not way.kind.is_cell}
    expect(f"each way that writes has a race in the share: {missing & writing}", not missing & writing)
    doors = {door.name for door in thread_bodies.DOORS}
    expect("each door stands in the share", {case.door.name for case in share} == doors)
    for gap in thread_bodies.GAPS:
        counts = tuple(sum(case.program().gap == gap.name for case in cases) for cases in (share, whole))
        expect(f"the row of the gap {gap.name} tells its counts {counts}", counts == (gap.in_share, gap.in_table))
    expect("the count of the table is right", len(whole) == thread_bodies.count_of_cases() == len(set(whole)))
    expect("the steps of a program name its case", thread_bodies.case_of(whole[-1].program().steps) == whole[-1])
    in_order = [case for case in whole if not case.door.is_parallel]
    expect("no program of the first door is a race", not any(case.is_race() for case in in_order))
    late = [case for case in in_order if case.is_late_read()]
    priced = [case for case in in_order if not case.must_pass() and not case.is_late_read()]
    counts = (len(late), len(priced))
    expect(f"the first door has 4 late reads, and 12 programs that it can refuse: {counts}", counts == (4, 12))
    faulty = [case for case in whole if case.program().is_stale]
    expect("no faulty program is one that its door must accept", not any(case.must_pass() for case in faulty))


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
    frames = (draw_cases, shrinker_cases, answer_cases, file_cases, error_cases)
    cases = (*frames, table_cases, body_cases, step_cases, writer_cases)
    return testing.run(__name__.removeprefix("assay."), argv, cases)
