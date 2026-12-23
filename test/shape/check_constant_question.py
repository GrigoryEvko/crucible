"""Check how the compiler answers a question about a known count, in its plain form and through a byte swap.

usage: check_constant_question.py BUILD_DIR SOURCE_ROOT

This test checks the compiler.  A failure is a change of GCC, and no defect of a header.

Question
    A door that takes a short known count in line asks GCC if it knows the
    count.  With a plain __builtin_constant_p(count), the inliner marks the arm
    for each other count "not constant".  GCC 16 without the patch 0019 of
    utils/toolchain/gcc/patches turns the calls in that arm into unreachable
    code, and a later pass can still select it.  With the patch, the mark
    serves an estimate only, and each call stays.  is_known_count_ of
    foundation/core/MemoryCalls.h asks about a byte swap of the count, which the
    inliner does not look through, so it needs no patch.

Probe
    cmake/probes/constant_question.cpp asks in each form in the same shape.
    The program exits with 0 when each form gives the right answer, and it adds
    1 for a wrong answer of the plain form and 2 for a wrong answer through the
    byte swap.  The probe includes no header of the project, and it stands with
    the other probes of the compiler, so no target builds it.

Compile
    The check compiles the probe with the command of COMMAND_SOURCE in the
    compile database of the build, with no sanitizer and no plugin, and it lets
    GCC write the summary of each function that the inliner reads
    (-fdump-ipa-fnsummary).  It refuses a build at a level below -O2, because
    GCC puts the functions of the probe in line only from -O2 on.  So only a
    release build registers the check.

Verdict
    mark      No function that asks through the byte swap has the mark "not
              constant" in its summary.  With the mark, is_known_count_ depends
              on the patch, although each program can still pass.
    answer    The answer through the byte swap is right.
    control   A function that asks in the plain form has the mark.  Without the
              control, the first claim would hold for a dump that the check
              does not read.
    plain     The answer of the plain form is right.  When it is wrong, the
              patch 0019 is missing or has no effect, and other code with the
              plain question, such as the open of glibc with _FORTIFY_SOURCE,
              can lose a call.  The configure refuses a compiler that lacks the
              patch (cmake/probes/removed_call.cpp).
    Exit 0 when each claim holds.  Exit 1 when one does not hold, the probe
    does not compile or the build is below -O2, and 2 on a usage error.
    Complexity: one compile, one link, one run, and a walk linear in the dump.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

PROBE = "cmake/probes/constant_question.cpp"
# The source whose command compiles the probe: a unit of this directory with the code flags of the foundation library.
COMMAND_SOURCE = "test/shape/text_equal.cpp"
STEADY_LEVELS = ("-O2", "-O3")
# The words of the command that the compile drops, as in check_alloc_loops.py.
DROPPED_PREFIXES = ("-fplugin", "-fsanitize", "-fno-sanitize", "-DCRUCIBLE_QUARANTINE_ACTIVE")
# The first line of the part of one function in the dump.  Its analysis follows, and then its summary, so the title of
# the summary stands in the middle of the part.
FUNCTION_LINE = re.compile(r"^Analyzing function: (?P<name>.*)$", re.MULTILINE)
MARK = "not constant"
PLAIN_FORM = "Question::plain"
SWAPPED_FORM = "Question::through_byte_swap"
# The bits of the exit of the probe.
PLAIN_IS_WRONG = 1
SWAPPED_IS_WRONG = 2
READ_AGAIN = "Read set_cond_stmt_execution_predicate in gcc/ipa-fnsummary.cc of this compiler"


def run_probe(build: Path, root: Path, scratch: Path) -> tuple[str, int]:
    """Compile, link and run the probe in the scratch directory, and return the dump and the exit of the program.

    Raises:
        RuntimeError: If the database holds no command of COMMAND_SOURCE, the build compiles at a level below -O2, or
            the probe does not compile, link or end by itself
    """
    from assay.readers import compdb

    entry = next((item for item in compdb.entries(build) if item.file.endswith("/" + COMMAND_SOURCE)), None)
    if entry is None:
        raise RuntimeError(f"the compile database of {build} holds no {COMMAND_SOURCE}")
    arguments = entry.argv()
    levels = [word for word in arguments if word.startswith("-O")]
    if not levels or levels[-1] not in STEADY_LEVELS:
        found = levels[-1] if levels else "no level"
        raise RuntimeError(f"the build compiles at {found}, and the defect shows at -O2 and -O3 only")
    unit, program = scratch / "unit.o", scratch / "program"
    output = arguments.index("-o") + 1
    changed = {output: str(unit)} | {
        index: str(root / PROBE) for index, word in enumerate(arguments) if word.endswith("/" + COMMAND_SOURCE)
    }
    words = [changed.get(index, word) for index, word in enumerate(arguments) if not word.startswith(DROPPED_PREFIXES)]
    dump_words = ["-fdump-ipa-fnsummary-details", "-dumpdir", f"{scratch}/"]
    driver = next(word for word in arguments if re.search(r"g\+\+[^/]*$", word))
    for step, command in (("compile", [*words, *dump_words]), ("link", [driver, str(unit), "-o", str(program)])):
        done = subprocess.run(command, cwd=entry.directory, capture_output=True, text=True, check=False)
        if done.returncode != 0:
            raise RuntimeError(f"{PROBE} does not {step}:\n{done.stderr[-6000:]}")
    dumps = sorted(scratch.glob("*.fnsummary"))
    if len(dumps) != 1:
        raise RuntimeError(f"the compiler wrote {len(dumps)} dumps of the function summary, and the check reads one")
    answer = subprocess.run([str(program)], capture_output=True, check=False).returncode
    if answer < 0:
        raise RuntimeError(f"the probe ends with the signal {-answer}")
    return dumps[0].read_text(encoding="utf-8", errors="replace"), answer


def marked_forms(dump: str) -> dict[str, bool]:
    """Return for each form of the question if the part of one of its functions in the dump holds the mark.

    A form with no function in the dump has no entry.
    """
    starts = list(FUNCTION_LINE.finditer(dump))
    forms: dict[str, bool] = {}
    for index, start in enumerate(starts):
        end = starts[index + 1].start() if index + 1 < len(starts) else len(dump)
        for form in (PLAIN_FORM, SWAPPED_FORM):
            if form in start["name"]:
                forms[form] = forms.get(form, False) or MARK in dump[start.end() : end]
    return forms


def verdict(dump: str, answer: int) -> list[str]:
    """Return the claims about the compiler that do not hold (the verdict)."""
    forms = marked_forms(dump)
    problems: list[str] = []
    if forms.get(SWAPPED_FORM) is None:
        problems.append(f"mark: the dump holds no function of {SWAPPED_FORM}, so the check cannot read its summary")
    elif forms[SWAPPED_FORM]:
        problems.append(
            "mark: this GCC looks through the byte swap, so is_known_count_ of foundation/core/MemoryCalls.h is safe "
            f"only while the patch 0019 has its effect.  {READ_AGAIN}, and give is_known_count_ a form with no mark"
        )
    if answer & SWAPPED_IS_WRONG:
        problems.append("answer: the question through the byte swap gives a wrong answer with this GCC (see mark)")
    if not forms.get(PLAIN_FORM):
        problems.append(
            f"control: the summary of the plain question holds no mark '{MARK}'.  The inliner or its dump changed, so "
            f"the claim about the byte swap has no control.  {READ_AGAIN}"
        )
    if answer & PLAIN_IS_WRONG:
        problems.append(
            "plain: the plain question gives a wrong answer with this GCC, so the patch 0019 of "
            "utils/toolchain/gcc/patches is missing or has no effect.  Do not use this compiler for a release.  "
            f"{READ_AGAIN}"
        )
    return problems


def main(arguments: list[str]) -> int:
    """Compile and run the probe, compare the compiler with the claims, and print the verdict."""
    parser = argparse.ArgumentParser(prog="check_constant_question.py")
    parser.add_argument("build", type=Path)
    parser.add_argument("root", type=Path)
    try:
        options = parser.parse_args(arguments)
    except SystemExit:
        return 2
    sys.path.insert(0, str(options.root.resolve() / "utils"))
    with tempfile.TemporaryDirectory(prefix="constant-question-") as scratch:
        try:
            dump, answer = run_probe(options.build.resolve(), options.root.resolve(), Path(scratch))
        except RuntimeError as problem:
            print(f"check_constant_question: {problem}")
            return 1
    problems = verdict(dump, answer)
    for problem in problems:
        print(f"check_constant_question: the compiler changed.  {problem}")
    if problems:
        return 1
    print(
        "check_constant_question: this GCC gives the right answer for the plain question and through the byte swap, "
        "and only the functions of the plain question have the mark."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
