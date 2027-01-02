"""The frame of the random programs: it asks the plugin about each program, runs it, and compares both with the model.

Programs
    A Program is the code of some functions and the answer of its model.  The code names the program itself program_@,
    and each @ stands for the number of the program in its file.  A program that the model calls right can still be a
    price of the plugin (may_refuse).  A stale program that the plugin accepts today names its known gap (gap).

Files
    A Batch is one source file: a prelude, the helpers that its programs share, and the programs.  The code `far` stands
    in the file only for the run, so the plugin does not see these bodies.

Answers
    The compile with the plugin tells which programs the plugin refuses: an error with one of the texts `refusals` of
    the batch, on a line of the program, or in a template that this line asks for.  An error with one of the texts
    `others` is right and tells nothing.  Each different error is a failure of the batch.
    A second compile with no plugin gives one process for all programs of the file.  Each program runs in a child of
    its own, so it starts with fresh static storage and ends at its first report of the sanitizer: AddressSanitizer for
    a read of an object that ended, and ThreadSanitizer for a race.
    These answers are a failure of a program:
      * the run is stale and the model tells that it is right, or the opposite
      * the plugin refuses a right program that may not be refused
      * the plugin accepts a stale program with no known gap
      * the plugin refuses a stale program with a known gap, because the gap has closed and its row must go

Shrinker
    The frame makes the first failures of each kind small.  The table of the programs gives the smaller forms of a
    program, one compile judges SHRINK_BATCH of them, and the frame goes on with the smallest one that fails in the same
    way.

Root
    The plugin trusts an annotation of the base, such as empties_holder of clear(), only in a base file under its root.
    So the root holds the headers of the repository, and the rule table names them as layers, as in each build.  The
    programs stand in a folder of the build for the time of the test.

The compile flags come from the compile of FLAGS_SOURCE in the build.  The compile for the run adds RUN_FLAGS.

Complexity: two compiles and one process for each file, one child for each program, and SHRINK_ROUNDS files at the most
for each failure that gets small.
"""

import itertools
import os
import re
import shlex
import subprocess
import tempfile
from collections import Counter
from collections.abc import Callable, Iterable, Sequence
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field, replace
from pathlib import Path

from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.guard.engines.plugin import runner
from assay.readers import compdb
from assay.tests.guard.engines.plugin.programs.draws import Draw

FLAGS_SOURCE = "/test/fixy/test_completion.cpp"
RUN_LIMIT_S = 120
STALE_TEXT = "reads a borrow of"
# The arguments of the plugin that the frame takes from the build, by their names.  The frame gives the root and the
# rules itself.
KEPT_ARGUMENTS = ("padded-list-limit=", "must-consume=")
# The flags of the compile for the run, after the ones of the build.  Each program runs one time, and no report has a
# name, so the compile makes no optimized code and no debug data.
RUN_FLAGS = ("-O0", "-g0")
# The static libraries of the build that the programs use, in the order of the link.
LIBRARIES = ("libfixy.a", "libfoundation.a")
WHOLE_LIBRARY = "libfoundation_memory.a"
HEAP_DOOR = "-Wl,--require-defined=_ZN10foundation4core6detail27heap_door_of_the_c_library_Ev"
# The rule table of the random programs (the root).  Each path is relative to the root of the plugin.
RULE_TABLE = """# The rule table of the random programs.
layer low 0 {foundation}/
layer high 1 {fixy}/

quarantine {programs}/
"""
RULES_NAME = "rules.txt"
# The process of the run.  It writes the number and the status of each child after its end, so a report of the
# sanitizer belongs to the next such line.
MAIN = """
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>

int main() {
    std::uint32_t (*const programs[])() noexcept = {%s};
    int number = 0;
    for (auto const program : programs) {
        pid_t const child = ::fork();
        if (child == 0) {
            static_cast<void>(program());
            ::_exit(0);
        }
        int status = 0;
        static_cast<void>(::waitpid(child, &status, 0));
        static_cast<void>(::dprintf(2, "program %%d ends with %%d\\n", number++, status));
    }
    return 0;
}
"""
PROGRAM_END = re.compile(r"program (\d+) ends with (\d+)")
# The first line of the context of an error inside a template.  Its last line names the place in the program that asked
# for the template.
CONTEXT_START = re.compile(r": In (instantiation|substitution|member function|function|lambda function)|: At ")
SHRINK_BATCH = 120
SHRINK_ROUNDS = 25
# The failures of one kind that the frame makes small, and the ones that it shows.
SHRUNK_OF_KIND = 2
SHOWN_OF_KIND = 8


@dataclass(frozen=True)
class Sanitizer:
    """One sanitizer that finds the fault of a stale program in its run.

    `flag` is the flag of a build with it, and `link` the one of the link.  `library` is its library, `report` the text
    of its report, and `options` holds its variable of the environment.  A report holds no name, because the search of
    the names in the debug data takes most of the time of a run.
    """

    name: str
    flag: str
    link: str
    library: str
    report: str
    options: tuple[str, str]


ADDRESS = Sanitizer(
    "AddressSanitizer",
    "-fsanitize=address",
    "-fsanitize=address,undefined",
    "libasan.so",
    "AddressSanitizer: heap-use-after-free",
    ("ASAN_OPTIONS", "detect_leaks=0:detect_stack_use_after_return=1:symbolize=0"),
)
THREAD = Sanitizer(
    "ThreadSanitizer",
    "-fsanitize=thread",
    "-fsanitize=thread",
    "libtsan.so",
    "WARNING: ThreadSanitizer: ",
    ("TSAN_OPTIONS", "halt_on_error=1:symbolize=0"),
)


@dataclass(frozen=True)
class Program:
    """One program: its code with @ for its number, and the answers of its model.

    A program with is_stale=True has the fault that its table looks for, such as a read of an object that ended or a race.
    One with is_silent=True has a fault that its run does not report.
    `steps` names its steps in their order, for the report.  `faults` names the kinds of its faults, when its model tells
    them.  `writer` names the function that wrote it, and `draws` holds the choices of this function, for the shrinker.
    """

    code: str
    is_stale: bool
    may_refuse: bool = False
    is_silent: bool = False
    gap: str = ""
    steps: tuple[str, ...] = ()
    faults: tuple[str, ...] = ()
    helpers: tuple[str, ...] = ()
    writer: str = ""
    draws: tuple[Draw, ...] = ()

    def size(self) -> tuple[int, int, str]:
        """Return the key that orders the programs by their size: the lines, the characters and the text."""
        return self.code.count("\n"), len(self.code), self.code


@dataclass(frozen=True)
class Batch:
    """One source file of programs.  The plugin judges a file with is_judged=True, and one with has_runs=True runs.

    `report` is the text that the run of a stale program gives, such as the one of an oracle of the base.  An empty one
    stands for the report of the sanitizer.
    """

    name: str
    prelude: str
    programs: tuple[Program, ...]
    far: str = ""
    refusals: tuple[str, ...] = (STALE_TEXT,)
    others: tuple[str, ...] = ()
    has_runs: bool = True
    is_judged: bool = True
    report: str = ""

    def source(self) -> tuple[str, list[tuple[int, int]]]:
        """Return the text of the file, and the first and the last line of each program."""
        helpers = dict.fromkeys(text for program in self.programs for text in program.helpers)
        pieces = [self.prelude, *(f"{text}\n" for text in helpers)]
        line = sum(piece.count("\n") for piece in pieces) + 1
        spans = []
        for number, program in enumerate(self.programs):
            code = program.code.replace("@", str(number)) + "\n"
            spans.append((line, line + code.count("\n") - 1))
            line += code.count("\n")
            pieces.append(code)
        return "".join(pieces), spans


@dataclass(frozen=True)
class Answers:
    """The numbers of the programs that the plugin refuses, and of the ones whose run is stale.

    Each one is None when the frame did not ask it.
    """

    refused: frozenset[int] | None
    stale: frozenset[int] | None

    def failures(self, number: int, program: Program) -> tuple[str, ...]:
        """Return each way in which the answers disagree with the model of the program."""
        found = []
        is_reported = program.is_stale and not program.is_silent
        if self.stale is not None and (number in self.stale) != is_reported:
            found.append("the model tells stale, and the run is right")
            if not is_reported:
                found[-1] = "the model tells right, and the run is stale"
        if self.refused is None:
            return tuple(found)
        if number in self.refused:
            if program.is_stale and program.gap:
                found.append(f"the known gap has closed, so its row must go: {program.gap}")
            elif not program.is_stale and not program.may_refuse:
                found.append("the plugin refuses a right program")
        elif program.is_stale and not program.gap:
            found.append("the plugin accepts a stale program")
        return tuple(found)


class BatchError(Exception):
    """A compile, a link or a run of a file that gives no answers."""


@dataclass(frozen=True)
class Tools:
    """What the frame needs of a build.

    `words` is a compile with no plugin, and `arguments` holds the arguments of the plugin.  `directory` is the folder
    of the compile, `place` the one of the programs, and `source` the one of the repository.  `runtime` is the folder of
    the library of `sanitizer` that the compiler has.  A program loads the library from there, because the host can have
    no such library, or the one of a different compiler.
    """

    words: tuple[str, ...]
    arguments: tuple[str, ...]
    directory: str
    plugin: Path
    build: Path
    place: Path
    source: Path
    runtime: Path
    sanitizer: Sanitizer = ADDRESS

    def root(self) -> Path:
        """Return the root for the plugin: the lowest folder that holds the repository and the programs."""
        return Path(os.path.commonpath((self.source, self.place)))

    def write_rules(self) -> None:
        """Write the rule table, which names the headers as layers and the programs as judged files."""
        paths = {
            "foundation": self.source / "include/foundation",
            "fixy": self.source / "include/fixy",
            "programs": self.place,
        }
        rows = {name: path.relative_to(self.root()).as_posix() for name, path in paths.items()}
        (self.place / RULES_NAME).write_text(RULE_TABLE.format(**rows), encoding="utf-8")


def read_tools(build: Path, plugin: Path | None, place: Path, sanitizer: Sanitizer = ADDRESS) -> Tools | None:
    """Return the tools for the folder `place`, or None for a build with no such sanitizer or no plugin."""
    entry = next((entry for entry in compdb.entries(build) if entry.file.endswith(FLAGS_SOURCE)), None)
    if entry is None:
        return None
    given = list(entry.arguments) if entry.arguments else shlex.split(entry.command)
    loaded = next((word.removeprefix("-fplugin=") for word in given if word.startswith("-fplugin=")), None)
    root_option = f"{runner.PLUGIN_ARGUMENT}root="
    source = next((word.removeprefix(root_option) for word in given if word.startswith(root_option)), None)
    if loaded is None or source is None or sanitizer.flag not in given:
        return None
    words: list[str] = []
    is_value = False
    for word in given:
        if is_value:
            is_value = False
        elif word in ("-o", "-MF", "-MT", "-MQ"):
            is_value = True
        elif not (
            word in ("-c", "-MD", "-MMD", "-DCRUCIBLE_QUARANTINE_ACTIVE", "-fdiagnostics-color=always")
            or word.startswith(("-fplugin", "-Werror"))
            or word.endswith(FLAGS_SOURCE)
        ):
            words.append(word)
    kept = tuple(word for word in given if word.removeprefix(runner.PLUGIN_ARGUMENT).startswith(KEPT_ARGUMENTS))
    library = Path(run([words[0], f"-print-file-name={sanitizer.library}"], entry.directory).stdout.strip())
    return Tools(
        (*words, "-w", "-fdiagnostics-color=never"),
        kept,
        entry.directory,
        plugin or Path(loaded),
        build,
        place.resolve(),
        Path(source).resolve(),
        library.parent.resolve(),
        sanitizer,
    )


def run(words: list[str], directory: str) -> subprocess.CompletedProcess[str]:
    """Run one command and return its result."""
    return subprocess.run(words, cwd=directory, capture_output=True, text=True, check=False, errors="replace")


def is_refusal(error: str, text: str) -> bool:
    """Tell if an error is a refusal with `text`.  A finding of a counted rule is one only when `text` names its kind."""
    return text in error and ("quarantine: " not in error or text.startswith("quarantine: "))


def programs_of_errors(
    lines: Iterable[str], batch: Batch, source: str, spans: Sequence[tuple[int, int]]
) -> frozenset[int]:
    """Return the number of each program that an error of the compile names.

    `lines` is the output of the compile, and `source` the name of the file.  An error inside a template belongs to the
    program whose line asked for the template, which the output names in front of the error.  Two errors with one such
    context name it one time.

    Raises:
        BatchError: If an error is no answer, or if it belongs to no program
    """
    refused: set[int] = set()
    caller: int | None = None
    for line in lines:
        asked = re.search(rf"{re.escape(source)}:(\d+):\d+:\s+required from here", line)
        if asked:
            caller = int(asked[1])
        elif CONTEXT_START.search(line):
            caller = None
        match = re.search(r":(\d+):\d+: error: (.*)", line)
        if match and any(is_refusal(match[2], text) for text in batch.refusals):
            places = [int(match[1])] if f"{source}:{match[1]}:" in line else []
            places += [caller] if caller is not None else []
            judged = [
                number for place in places for number, (first, last) in enumerate(spans) if first <= place <= last
            ]
            if not judged:
                raise BatchError(f"the compile refuses a line of no program: {line[-400:]}")
            refused.add(judged[0])
        elif (
            "internal compiler error" in line
            or "fatal error" in line
            or (" error: " in line and "quarantine: " not in line and not any(text in line for text in batch.others))
        ):
            raise BatchError(f"the compile with the plugin fails: {line[-400:]}")
    return frozenset(refused)


def refused_programs(tools: Tools, batch: Batch, source: Path, spans: Sequence[tuple[int, int]]) -> frozenset[int]:
    """Return the number of each program that the plugin refuses.

    Raises:
        BatchError: If the compile gives an error that is no answer
    """
    argument = runner.PLUGIN_ARGUMENT
    words = [
        *tools.words,
        "-DCRUCIBLE_QUARANTINE_ACTIVE",
        f"-fplugin={tools.plugin}",
        *tools.arguments,
        f"{argument}root={tools.root()}",
        f"{argument}rules={tools.place / RULES_NAME}",
        f"{argument}mode=error",
        "-fsyntax-only",
        str(source),
    ]
    return programs_of_errors(run(words, tools.directory).stderr.splitlines(), batch, source.name, spans)


def stale_programs(tools: Tools, batch: Batch, text: str, folder: Path) -> frozenset[int]:
    """Return the number of each program whose run gives a report of the sanitizer.

    Raises:
        BatchError: If the file does not compile, does not link, or has a program that ends in a different way
    """
    source, unit, program = folder / "run.cpp", folder / "run.o", folder / "run"
    names = ", ".join(f"&program_{number}" for number in range(len(batch.programs)))
    source.write_text(text + batch.far + MAIN % names, encoding="utf-8")
    made = run([*tools.words, *RUN_FLAGS, "-c", "-o", str(unit), str(source)], tools.directory)
    if made.returncode != 0:
        errors = [line for line in made.stderr.splitlines() if "error" in line]
        raise BatchError("the compile for the run fails: " + "\n".join(errors)[:1500])
    linked = run(
        [
            tools.words[0],
            tools.sanitizer.link,
            "-pie",
            f"-Wl,-rpath,{tools.runtime}",
            "-o",
            str(program),
            HEAP_DOOR,
            str(unit),
            "-Wl,--push-state,--whole-archive",
            str(tools.build / WHOLE_LIBRARY),
            "-Wl,--pop-state",
            "-Wl,--start-group",
            *(str(tools.build / name) for name in LIBRARIES),
            "-Wl,--end-group",
        ],
        tools.directory,
    )
    if linked.returncode != 0:
        raise BatchError(f"the link for the run fails: {linked.stderr[-1500:]}")
    ran = subprocess.run(
        [str(program)],
        capture_output=True,
        text=True,
        check=False,
        errors="replace",
        timeout=RUN_LIMIT_S,
        env=dict((tools.sanitizer.options,)),
    )
    stale: set[int] = set()
    seen = 0
    before: list[str] = []
    for line in ran.stderr.splitlines():
        end = PROGRAM_END.fullmatch(line)
        if end is None:
            before.append(line)
            continue
        seen += 1
        if any((batch.report or tools.sanitizer.report) in one for one in before):
            stale.add(int(end[1]))
        elif end[2] != "0":
            raise BatchError(f"program_{end[1]} ends with the status {end[2]}: " + "\n".join(before)[:400])
        before = []
    if seen != len(batch.programs):
        raise BatchError(f"the run ends after {seen} of {len(batch.programs)} programs: {ran.stderr[-400:]}")
    return frozenset(stale)


def ask(tools: Tools, batch: Batch) -> Answers:
    """Return the answers of the plugin and of the run for one file.

    Raises:
        BatchError: If one of the two gives no answers
    """
    text, spans = batch.source()
    with tempfile.TemporaryDirectory(prefix="file-", dir=tools.place) as name, ThreadPoolExecutor(1) as pool:
        folder = Path(name)
        source = folder / "programs.cpp"
        source.write_text(text, encoding="utf-8")
        running = pool.submit(stale_programs, tools, batch, text, folder) if batch.has_runs else None
        refused = refused_programs(tools, batch, source, spans) if batch.is_judged else None
        return Answers(refused, running.result() if running is not None else None)


def shrink(
    program: Program,
    smaller: Callable[[Program], Iterable[Program]],
    fails: Callable[[Sequence[Program]], Sequence[bool]],
) -> Program:
    """Return a small program that still fails.

    `smaller` gives the smaller forms of a program, and `fails` judges some programs at the same time.  Complexity:
    SHRINK_ROUNDS calls of `fails` at the most, each with SHRINK_BATCH programs at the most.
    """
    best = program
    asked = {program.code}
    for _ in range(SHRINK_ROUNDS):
        forms = {one.code: one for one in smaller(best) if one.code not in asked and one.size() < best.size()}
        candidates = sorted(forms.values(), key=Program.size)[:SHRINK_BATCH]
        if not candidates:
            break
        asked.update(one.code for one in candidates)
        failing = [one for one, is_failing in zip(candidates, fails(candidates), strict=True) if is_failing]
        best = min(failing, key=Program.size, default=best)
    return best


@dataclass
class Report:
    """What the files of one test give: the failures of each kind, the files with no answers, and the counts.

    `used` counts the programs of each step, `used_stale` the stale ones of them, and `pairs` each step with the one
    after it.
    """

    failures: dict[str, list[tuple[str, Batch, Program]]] = field(default_factory=dict)
    errors: list[str] = field(default_factory=list)
    counts: Counter[str] = field(default_factory=Counter)
    gaps: Counter[str] = field(default_factory=Counter)
    used: Counter[str] = field(default_factory=Counter)
    used_stale: Counter[str] = field(default_factory=Counter)
    pairs: Counter[tuple[str, str]] = field(default_factory=Counter)

    def add(self, batch: Batch, answers: Answers) -> None:
        """Add the answers for one file."""
        for number, program in enumerate(batch.programs):
            self.counts["programs"] += 1
            self.counts["stale"] += program.is_stale
            self.used.update(set(program.steps))
            self.used_stale.update(set(program.steps) if program.is_stale else ())
            self.pairs.update(itertools.pairwise(program.steps))
            is_refused = answers.refused is not None and number in answers.refused
            self.counts["right and refused"] += is_refused and not program.is_stale
            if program.gap and program.is_stale and answers.refused is not None and not is_refused:
                self.gaps[program.gap] += 1
            for kind in answers.failures(number, program):
                self.failures.setdefault(kind, []).append((f"{batch.name}, program_{number}", batch, program))

    def count_of_failures(self) -> int:
        """Return the count of all failures."""
        return len(self.errors) + sum(len(found) for found in self.failures.values())


def shown(program: Program) -> str:
    """Return the code of a program for a report, with its helpers and with the number 0."""
    return "\n".join((*program.helpers, program.code)).replace("@", "0").replace("\n", "\n        ")


def write_failures(
    voice: str, report: Report, tools: Tools, smaller: Callable[[Program], Iterable[Program]] | None
) -> None:
    """Write each kind of failure, its first programs, and a small form of the first ones of them."""
    for text in report.errors:
        check_report.write_line(f"{voice}: {text}", is_error=True)
    for kind, found in report.failures.items():
        check_report.write_line(f"{voice}: {len(found)} programs: {kind}", is_error=True)
        for place, (title, batch, program) in enumerate(found[:SHOWN_OF_KIND]):
            check_report.write_line(f"    {title}\n        {shown(program)}", is_error=True)
            if smaller is None or place >= SHRUNK_OF_KIND:
                continue

            def fails(candidates: Sequence[Program], batch: Batch = batch, kind: str = kind) -> list[bool]:
                """Tell which candidates fail in the same way.  A file with no answers fails in a different way."""
                asked = replace(batch, name="small", programs=tuple(candidates))
                try:
                    answers = ask(tools, asked)
                except BatchError:
                    return [False] * len(candidates)
                return [kind in answers.failures(number, one) for number, one in enumerate(candidates)]

            small = shrink(program, smaller, fails)
            if small != program:
                text = f"    the same failure in a small program\n        {shown(small)}"
                check_report.write_line(text, is_error=True)


def judge(
    voice: str,
    build: Path,
    plugin: Path | None,
    jobs: int,
    makers: Sequence[Callable[[], Batch]],
    smaller: Callable[[Program], Iterable[Program]] | None = None,
    sanitizer: Sanitizer = ADDRESS,
) -> tuple[int, Report]:
    """Judge the files that `makers` give, write the failures, and return the exit code with the report.

    A maker writes its file in the thread that judges it, so a large table never stands whole in the memory.
    """
    report = Report()
    with tempfile.TemporaryDirectory(prefix="random-programs-", dir=build) as name:
        tools = read_tools(build, plugin, Path(name), sanitizer)
        if tools is None:
            check_report.write_line(f"{voice}: {build} has no {sanitizer.name} or no plugin, so no program runs")
            return ExitCode.SKIPPED, report
        tools.write_rules()

        def answers_of(maker: Callable[[], Batch]) -> tuple[Batch, Answers | str]:
            """Return the file of one maker with its answers, or with the text of an error."""
            batch = maker()
            try:
                return batch, ask(tools, batch)
            except BatchError as error:
                return batch, f"{batch.name}: {error}"

        with ThreadPoolExecutor(jobs) as pool:
            for batch, answers in pool.map(answers_of, makers):
                if isinstance(answers, str):
                    report.errors.append(answers)
                else:
                    report.add(batch, answers)
        write_failures(voice, report, tools, smaller)
    return ExitCode.FINDINGS if report.count_of_failures() else ExitCode.OK, report
