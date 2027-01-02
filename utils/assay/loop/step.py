"""loop step — run one compile or one link of the build, record its cost, and hold its budget.

cmake/BuildLauncher.cmake puts this subcommand in front of each C and C++
compile, in front of ccache when ccache is the compiler launcher, and in
front of each link of an executable or a shared library:

    python3 -S utils/bin/loop step [ccache [KEY=VALUE]...] COMPILER ARGS... -o OBJECT -c SOURCE
    python3 -S utils/bin/loop step --link LINKER ARGS... -o OUTPUT

What the subcommand does
    It runs the command through utils/assay/core/meter.py, with the same
    standard input and output.  The standard error of the command goes
    into a memory file, and the subcommand writes it to its own standard
    error when the command ends (the death of a child).  So the output of
    the step is the output of the command.  It writes the record OUTPUT.cost with assay.core.record, and it
    exits with the status of the command.  The record of a compile
    also holds the user instructions of the compiler run when the host gives
    an exact count (meter.py, the instruction count), which costs
    approximately 1 ms.  When the command ends on a signal, the subcommand
    ends on the same signal.  A failure to measure or to write the record
    never changes the status and prints nothing.  The rules that read the
    record, such as step-cost, find a missing record, and they fail.  A command with no -o, or a compile with no -c, runs in its own
    place, and the subcommand records nothing.

Measured rules
    A compile reads the limit of the kind compile of the measured rule
    step-memory of utils/registry.txt, a compile with -fanalyzer the one of
    the kind analyzer, and a link the one of the kind link
    (assay.core.budget, the step rules).
      * The CPU time.  Each process of the step gets RLIMIT_CPU.  The limit
        of a compile is COMPILE_CPU_LIMIT_S, 600 s, and the limit of a link
        is LINK_CPU_LIMIT_S, 150 s.  Each limit is a hard stop for a step
        that does not end, and not a budget.  No rule judges the CPU time of
        a step, because it changes with the load of the host.  The kind
        compile of the rule step-cost judges the cost of a compile after the
        build.
        A process that reaches the limit ends on SIGKILL.  A failed step
        gets an error line that says only what its status, its text and
        its CPU time prove (failure_line()).  The CPU time is the sum of
        each process of the step, and the limit L is of each process.
        SIGKILL of the limit leaves that sum between L less LIMIT_SKEW_PART
        of L and L plus LIMIT_OVERRUN_S (utils/assay/core/meter.py, the
        CPU limit).  A SIGKILL in those bounds was the limit.  A SIGKILL out
        of them was a different killer or a stay in the kernel, and the
        line says so.  The line names any other signal.  A failed step with
        no signal and a sum of at least the lower bound gets a line with
        its status and its sum.  The line names the check loop-step,
        because no rule holds the limit.  The limit counts the
        user time and the system time.  When the host is short of memory, a
        process can stay in the kernel for a long time, and that time is
        system time.  On 2026-10-12, a compile of 6.6 s of CPU time used
        69.2 s of system time and no user time.  Then a limit of 60 s stopped
        it.  A link of 0.4 s used 16.1 s before a limit of 15 s stopped it.
        So the line gives the user and the system CPU time of the step, the
        load average of one minute at its start and at its end, and the
        memory pressure of the host at its end when the host gives it
        (MEMORY_PRESSURE_FILE, the some and full averages of 10 s).  A high
        system time with memory pressure tells a host short of memory.  A
        high user time tells a compiler that ran long.  The subcommand reads
        the host only for such a line.
        The limit is only for a step that does not end, and it is far above
        such times.
        On a GitHub runner, the step gets no limit, and a step past its
        limit gives a warning line that says that the time error was demoted
        (utils/assay/core/meter.py, A CI RUNNER).
        Off a CI runner, a step past that limit with no limit on it (the
        operating system refused the limit) fails after the step, as the
        limit would stop it.
      * The death of a child.  A signal that ends the command shows in its
        status.  The command of a real step is a GCC driver, and the program
        that a signal ends is its child: ld.mold under collect2, or cc1plus.
        Then collect2 and the driver end with status 1, and their text
        names the signal.  The subcommand reads the end of the standard
        error of the step for the two messages of GCC 16 (child_death()):
        "collect2: fatal error: ld terminated with signal 9 [Killed]" and
        "DRIVER: fatal error: Killed signal terminated program cc1plus".
        collect2 calls the linker ld, so the line names ld.mold for a
        command with -fuse-ld=mold.
      * The peak memory, which is almost the same on each run of one step.
        Above the limit, the subcommand removes the output, prints an error
        line and exits with status 1, unless a row of the ledger
        utils/ledgers/step-memory.txt admits the output, with a reason:
        '@build/OUTPUT | STEP | GB | - | REASON', with OUTPUT relative to the
        build directory and step compile or link (meter.py, the registry and
        the ledgers).  The subcommand reads that ledger only for a step above the
        limit.  A step that a row admits prints no line.  The subcommand does
        not judge the memory of an output in the directory bench of the build
        (assay.core.budget, the scope).
    A ccache hit gets the same judge, with the cost of the compile that made
    its object (a ccache hit).  The subcommand prints at most one line, after
    the output of the command, in the format of utils/assay/core/report.py.
    A GB is 2^30 bytes.

Ccache hit
    A compile sets CCACHE_STATSLOG to OBJECT.ccache-stats, and
    assay.readers.ccache reads that log.  A hit counter in the log means that
    ccache gave a stored object and the compiler did not run.  The record of
    a hit holds no time of its own.  The subcommand judges a hit with the
    cost of the compile that made its object, from the cost store (the cost
    store).  It judges the peak memory of that cost as the measured rules
    judge a compile.  It judges no CPU time, because the cost holds the CPU
    time of each process of the step together, and the hard stop applies to
    each process alone.  A hit that the judge accepts gets the
    record "hit".  A hit above a limit with no row that admits it gets the
    verdict of that compile: the subcommand removes the output, prints the
    error line and exits with status 1, with the record "rejected".  The
    record of a hit keeps the cost of the compile as "last_cost".  A hit with
    no such cost has nothing to judge (a hit with no cost).

Cost store
    After each compile through ccache that ran the compiler, the subcommand
    writes the cost block of the step into the cost store
    (assay.core.cost_store), also for a step that it rejects.  The key of the
    entry holds the object and the command.  A hit reads the block of its
    key, and the subcommand judges the hit with it (a ccache hit).  The
    compile that made the object can be in a different build directory or
    work tree.  The compiler meter of the miss writes an entry before ccache
    stores the object, and the subcommand gives the meter the inputs of the
    key (the order of assay.core.cost_store).

Hit with no cost
    The store can hold no block of the key of a hit, or a block that does
    not read.  An example is an entry that the bound of the store dropped,
    while ccache keeps the object.  The subcommand then runs the step again
    with CCACHE_RECACHE=1, so ccache runs the compiler and stores the object
    again.  The record and the cost store get the cost of that second call,
    and the subcommand judges it as each other compile.  The rule
    instruction-total then gets a count of each object.  The second call
    runs only when the cost store is on and the host gives an exact counter
    (meter.py, the instruction count).  Else the hit has no last cost and no
    judge.  A host with no counter, such as a CI runner, gives no count to a
    compile.  The second call there would compile each hit of an empty store
    again, and ccache would then save nothing.

Hit with no count
    The store can also hold a block of the key of a hit with no compiler
    count.  A compiler run with no exact count writes such a block.
    The hit then repeats the missing count in each build, and the rule
    instruction-total refuses each of them until a change compiles the
    object again.  On 2026-11-12, nine such blocks refused three runs of the
    landing gate.  So the subcommand runs such a hit again with
    CCACHE_RECACHE=1 too, with the same conditions as a hit with no cost.
    The new block replaces the old one only when it holds a count
    (assay.core.cost_store, the count of an entry).  A second call with no
    count leaves the record with no count, and instruction-total still
    refuses it.

    The subcommand imports the store and hashlib only for a compile through
    ccache.  On 2026-10-11 the store added a median of 15 ms to a step of
    the largest object of the Debug build, 10.74 MB.  The host was busy, and
    the 21 runs of a hit and of a miss each added 9 ms at the minimum.

Compile through ccache
    A compile whose command starts with a program named ccache runs with the
    environment of meter.compiler_meter_environment(), so the meter of `loop
    meter-compiler` counts the compiler run of a miss alone and writes the
    count to OBJECT.compiler-count.PID, with the process id of the launcher.
    The launcher reads and removes that file after the step (meter.py, a
    compile through ccache).  Before the step, it removes each file of the
    counts of the output.  A meter of a step that a stop of the build left
    running then writes into the file of its own step, and no later step
    reads it.  The record gives the count of the last compiler run of the
    step that ended with the status 0 as compiler_instructions, and the rest
    of the step as ccache_instructions.
    For a compile with no ccache, the count of the step is the count of the
    compiler run.

The variables CRUCIBLE_BUILD_REGISTRY and CRUCIBLE_BUILD_LEDGERS name another
registry and another directory of ledgers, which holds RULE.txt for each
planted ledger.  utils/assay/tests/loop/test_step.py uses them.
"""

import os
import signal
import sys

from assay.core import budget as cost_budget
from assay.core import meter as cost_meter
from assay.core import record as cost_record
from assay.readers import ccache

# The measured rule of the peak memory of a step.  The kind of a step is its name, compile or link (the measured rules).
MEMORY_RULE = cost_budget.STEP_MEMORY
ANALYZER_OPTION = "-fanalyzer"
# The CPU limit of each process of a compile, in seconds.  This limit is a hard stop for a compile that does not end,
# and not a budget (the measured rules).  On 2026-11-11, the compile of bench/bench_cipher.cpp took 31.5 s of CPU time
# at 224 jobs and 17.5 s alone.
COMPILE_CPU_LIMIT_S = 600
# The CPU limit of each process of a link, in seconds: a hard stop for a link that does not end (the measured rules).
LINK_CPU_LIMIT_S = 150
CPU_LIMITS_S = {"compile": COMPILE_CPU_LIMIT_S, "link": LINK_CPU_LIMIT_S}
# The check that the line of a step at its CPU limit names.  The step meter gives the line, and no rule holds it.
LIMIT_CHECK = "loop-step"
# The two messages of GCC 16 that name the signal that ended a child of the driver (the death of a child).  collect2
# writes "collect2: fatal error: ld terminated with signal 9 [Killed]".  The driver writes
# "g++: fatal error: Killed signal terminated program cc1plus", or "internal compiler error:" in place of "fatal error:"
# for a signal other than SIGKILL.
COLLECT2_HEAD = "collect2: fatal error: "
COLLECT2_WORDS = " terminated with signal "
DRIVER_LEVELS = (": fatal error: ", ": internal compiler error: ")
DRIVER_WORDS = " signal terminated program "
# The bytes of the end of the standard error of a step that the judge reads for those messages.
STDERR_TAIL_BYTES = 65536
# The memory pressure of the host (the pressure stall information of Linux), which the line of a step at its CPU limit
# gives (the measured rules).
MEMORY_PRESSURE_FILE = "/proc/pressure/memory"
# The name of the program of a compile command that runs ccache (cmake/Ccache.cmake uses the same rule).
CCACHE_NAME = "ccache"
# The variable that makes ccache run the compiler and store its object again, for a hit with no cost (a hit with no
# cost).
RECACHE_ENV = "CCACHE_RECACHE"
REGISTRY_ENV = "CRUCIBLE_BUILD_REGISTRY"
LEDGERS_ENV = "CRUCIBLE_BUILD_LEDGERS"
# The directory utils.  This module is utils/assay/loop/step.py.  It calculates the paths with os.path and not with
# assay.core.paths, because each compile and each link imports it.
UTILS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# The registry of the measured rules, utils/registry.txt.
REGISTRY_FILE = os.path.join(UTILS, "registry.txt")
# The source root of the build, which CMake gives the launcher as the directory above utils (the cost store).
SOURCE_ROOT = os.path.dirname(UTILS)


def step_paths(step: str, command: list[str]) -> tuple[str, str | None] | None:
    """Find the output and the source of one compile or link command.

    Args:
        step: "compile" or "link"
        command: The command, from the first word of the launcher chain

    Returns:
        The absolute output and the absolute source (None for a link), or None when the command does not
        make one output
    """
    output = source = None
    index = 1
    while index < len(command):
        word = command[index]
        if word == "-o" and index + 1 < len(command):
            output = command[index + 1]
            index += 1
        elif word.startswith("-o") and len(word) > 2:
            output = word[2:]
        elif word == "-c" and index + 1 < len(command) and not command[index + 1].startswith("-"):
            source = command[index + 1]
            index += 1
        index += 1
    if output is None or (step == "compile" and source is None):
        return None
    return os.path.abspath(output), None if source is None else os.path.abspath(source)


def build_item(output: str) -> str:
    """Return an output relative to the build directory that holds it, or the output when no build directory holds it.

    Args:
        output: The absolute output path
    """
    build_dir = cost_meter.build_dir_of(output)
    return output if build_dir is None else os.path.relpath(output, build_dir)


def admission(step: str, output: str, peak_gb: float) -> tuple[bool, str]:
    """Look for the ledger row of the kind of the step that keeps an output above the limit of that kind.

    A row keeps the output up to its kept value with the noise of the unit GB (assay.core.budget, the noise).  The row
    of the configuration of the build comes first, then the row of each build (assay.core.meter, the configuration of
    a row).

    Args:
        step: "compile" or "link", the kind of the row
        output: The absolute output path
        peak_gb: The peak memory of the step, in GB

    Returns:
        Whether a row keeps the output, and the words that tell which row or why none does.  A problem of the
        ledger keeps nothing, and the words give its line
    """
    ledger = cost_meter.ledger_file(MEMORY_RULE, os.environ.get(LEDGERS_ENV))
    shown = cost_meter.shown_ledger(ledger)
    build_dir = cost_meter.build_dir_of(output)
    if build_dir is None:
        return False, (f"no build directory holds the output (no directory above it holds {cost_meter.KIND_FILE}), so "
                       f"no row of {shown} can admit it")
    item = os.path.relpath(output, build_dir)
    configuration = cost_meter.read_configuration(build_dir) or ""
    row, shown, problem = cost_budget.row_of(MEMORY_RULE, step, cost_meter.ITEM_OUTPUT, ledger, item, configuration)
    if row is None:
        of_build = f" for the configuration {configuration}" if configuration else ""
        words = f"no row of the kind {step} of {shown} keeps {item}{of_build}"
        if problem:
            words += f", and the ledger has a problem at {shown}:{problem}"
        return False, words
    noise = cost_budget.noise_of("GB")
    if peak_gb > row.value * (1.0 + noise):
        return False, (f"the row {shown}:{row.line} keeps it only up to {row.value:g} GB with the noise {noise:.0%}: "
                       f"{row.reason}")
    return True, f"the row {shown}:{row.line} keeps it up to {row.value:g} GB with the noise {noise:.0%}: {row.reason}"


def cpu_limit(step: str) -> tuple[int, str]:
    """Return the CPU limit of each process of one step in seconds, and the words that tell the limit.

    Args:
        step: "compile" or "link"

    Returns:
        COMPILE_CPU_LIMIT_S or LINK_CPU_LIMIT_S, the hard stop of the step (the measured rules)
    """
    return CPU_LIMITS_S[step], f"the hard stop for a {step} that does not end"


def parse_memory_pressure(text: str) -> tuple[float, float] | None:
    """Return the some and the full average of 10 s of a memory pressure file, in percent, or None.

    A line of the file is `some avg10=A avg60=B avg300=C total=D`, and the
    second line starts with `full`.  A text with no such two lines gives None.

    Args:
        text: The text of MEMORY_PRESSURE_FILE
    """
    found: dict[str, float] = {}
    for line in text.splitlines():
        kind, _, rest = line.partition(" ")
        for word in rest.split():
            key, _, value = word.partition("=")
            if key == "avg10":
                try:
                    found[kind] = float(value)
                except ValueError:
                    return None
    if "some" not in found or "full" not in found:
        return None
    return found["some"], found["full"]


def read_host() -> tuple[float | None, tuple[float, float] | None]:
    """Return the load average of one minute and the memory pressure of the host at this time, each None when unread.

    The cost is one read of /proc/loadavg and one of MEMORY_PRESSURE_FILE.  Only the line of a step at its CPU limit
    reads them.
    """
    try:
        load: float | None = os.getloadavg()[0]
    except OSError:
        load = None
    try:
        with open(MEMORY_PRESSURE_FILE, encoding="ascii") as stream:
            pressure = parse_memory_pressure(stream.read())
    except (OSError, ValueError):
        pressure = None
    return load, pressure


def host_words(run: cost_meter.Measurement, load_at_end: float | None, pressure: tuple[float, float] | None) -> str:
    """Return the sentences of the line of a step at its CPU limit about its CPU time and the host (the measured rules).

    Args:
        run: The measurement of the step, with the load average at its start, or -1 when the meter read none
        load_at_end: The load average of one minute at the end of the step, or None
        pressure: The some and the full memory pressure of 10 s at the end of the step in percent, or None
    """
    start = f"{run.load:.1f}" if run.load >= 0 else "unknown"
    end = f"{load_at_end:.1f}" if load_at_end is not None else "unknown"
    sentences = [
        f"It used {run.user_s:.1f} s of user CPU and {run.system_s:.1f} s of system CPU",
        f"The load average of one minute was {start} at its start and {end} at its end, on {os.cpu_count()} CPUs",
        f"The host gives no memory pressure ({MEMORY_PRESSURE_FILE})"
        if pressure is None
        else f"The memory pressure of the last 10 s was {pressure[0]:.2f} % some and {pressure[1]:.2f} % full",
    ]
    return ".  ".join(sentences)


def linker_name(program: str, arguments: list[str]) -> str:
    """Return the name of the linker that collect2 calls `program`: ld.NAME for a command with -fuse-ld=NAME.

    Args:
        program: The program that the message of collect2 names, such as ld
        arguments: The command of the step
    """
    for word in arguments:
        if word.startswith("-fuse-ld="):
            return f"{program}.{word.removeprefix('-fuse-ld=')}"
    return program


def child_death(text: str, arguments: list[str]) -> tuple[int, str] | None:
    """Return the signal and the program of the last child of a GCC driver that a signal ended, or None.

    The text is the standard error of the step.  The function matches only the two messages of GCC (the death of a
    child): the line of collect2 for the linker, and the line of the driver for a program such as cc1plus.

    Args:
        text: The end of the standard error of the step
        arguments: The command of the step
    """
    names = {signal.strsignal(number): int(number) for number in signal.valid_signals() if signal.strsignal(number)}
    for line in reversed(text.splitlines()):
        if line.startswith(COLLECT2_HEAD) and COLLECT2_WORDS in line and line.endswith("]"):
            program, _, rest = line.removeprefix(COLLECT2_HEAD).partition(COLLECT2_WORDS)
            number = rest.split(" ", 1)[0]
            if program and " " not in program and number.isdigit():
                return int(number), linker_name(program, arguments)
        for level in DRIVER_LEVELS:
            _, found, rest = line.partition(level)
            if not found or DRIVER_WORDS not in rest:
                continue
            name, _, program = rest.partition(DRIVER_WORDS)
            if name in names and program and " " not in program:
                return names[name], os.path.basename(program)
    return None


def death_of(run: cost_meter.Measurement, arguments: list[str], text: str) -> tuple[int, str] | None:
    """Return the signal that ended the command or a child of its driver, with the name of that program, or None.

    The status of the command names a signal that ended the command itself.  A GCC driver ends with a status when a
    signal ends its child, and its text names the signal (child_death()).

    Args:
        run: The measurement of the command
        arguments: The command of the step
        text: The end of the standard error of the step
    """
    if run.exit_code < 0:
        return -run.exit_code, os.path.basename(arguments[0])
    if run.exit_code == 0:
        return None
    return child_death(text, arguments)


def signal_name(number: int) -> str:
    """Return the name of a signal, such as SIGKILL, or "signal N" for a number that Python does not name."""
    try:
        return signal.Signals(number).name
    except ValueError:
        return f"signal {number}"


def failure_line(shown: str, run: cost_meter.Measurement, death: tuple[int, str] | None,
                 limit_words: str) -> tuple[str, str, str] | None:
    """Return the line of a failed step, which says only what its status, its text and its CPU time prove, or None.

    The CPU time is the sum of each process of the step, and the hard limit L is of each process.  SIGKILL of the
    limit leaves the sum between L less LIMIT_SKEW_PART of L and L plus LIMIT_OVERRUN_S (the CPU limit of
    assay.core.meter).  So:
      * SIGKILL with a sum in those bounds: the CPU limit stopped the program
      * SIGKILL with a sum out of those bounds: the limit cannot explain the sum, and a different killer or a stay in
        the kernel ended the program
      * another signal: the line names the signal
      * no signal in the status or in the text, and a sum of at least the lower bound: the line gives the status and
        the sum, and says when the sum passes the upper bound
    A failed step with no limit, or with no signal and a lower sum, gets no line.

    Args:
        shown: The words that name the step
        run: The measurement of the step
        death: The signal and the program from death_of(), or None
        limit_words: The words that tell the limit of the step
    """
    limit = run.cpu_limit_s
    if limit is None:
        return None
    cpu = run.cpu_s
    lowest = limit * (1 - cost_meter.LIMIT_SKEW_PART)
    highest = limit + cost_meter.LIMIT_OVERRUN_S
    bounds = (f"The hard limit of {limit} s of each of its processes, {limit_words}, stops a step between "
              f"{lowest:.1f} s and {highest:.1f} s of CPU time")
    if death is not None:
        number, program = death
        if number == signal.SIGKILL and lowest <= cpu <= highest:
            message = f"{program} of {shown} died by SIGKILL at {cpu:.1f} s CPU.  {bounds}, so the CPU limit stopped it"
        elif number == signal.SIGKILL:
            message = (f"{program} of {shown} died by SIGKILL at {cpu:.1f} s CPU.  {bounds}, so the limit cannot "
                       f"explain {cpu:.1f} s: a different killer, such as the OOM killer, or a stay in the kernel "
                       f"ended it")
        else:
            message = f"{program} of {shown} died by {signal_name(number)} after {cpu:.1f} s CPU"
        return "error", LIMIT_CHECK, f"{message}.  {host_words(run, *read_host())}"
    if cpu < lowest:
        return None
    message = (f"{shown} failed with status {run.exit_code} after {cpu:.1f} s CPU, and neither its status nor the "
               f"text of its driver names a signal")
    if cpu > highest:
        message += (f".  {bounds}, so no single process at the limit gives {cpu:.1f} s: several processes used it "
                    f"together, or a process ran past the limit")
    return "error", LIMIT_CHECK, f"{message}.  {host_words(run, *read_host())}"


def judge(step: str, output: str, run: cost_meter.Measurement, budget: dict[str, float],
          subject: str = "", death: tuple[int, str] | None = None) -> tuple[str, tuple[str, str, str] | None]:
    """Decide the result of one step and the one line to print.

    Args:
        step: "compile" or "link"
        output: The absolute output path
        run: The measurement of the command
        budget: The limit of each kind of the rule step-memory that the registry gives
        subject: The words that name the measured run in the line, or "" for "the STEP job"
        death: The signal that ended the command or a child of its driver, and that program, from death_of(), or None

    Returns:
        The result ("built", "failed" or "rejected"), and the level, the check and the message of the line, or None
    """
    shown = subject or f"the {step} job"
    limit, limit_words = cpu_limit(step)
    if run.exit_code != 0:
        return "failed", failure_line(shown, run, death, limit_words)
    is_over = step in budget and cost_budget.verdict(run.peak_gb, budget[step], None) == cost_budget.ERROR
    if is_over and cost_budget.is_judged(build_item(output)):
        is_admitted, words = admission(step, output, run.peak_gb)
        if is_admitted:
            return "built", None
        message = (f"{shown} took {run.peak_gb:.2f} GB of peak memory, above the limit of the kind {step} "
                   f"{budget[step]:g} GB, and {words}")
        return "rejected", ("error", MEMORY_RULE, f"{message}.  The launcher removed the output.  Make the step "
                                                  f"smaller, or add a row with a reason")
    if run.cpu_limit_s is None and run.cpu_s > limit:
        # On a GitHub runner, limit_cpu() of meter.py sets no limit, and the step runs to its end (a CI runner).
        message = (f"{shown} used {run.cpu_s:.1f} s CPU, more than the hard limit of {limit} s, "
                   f"{limit_words}, and no CPU limit stopped it")
        if cost_meter.is_github_actions():
            # A runner is slower than the build host, so the error of the hard stop is a warning there.
            return "built", ("warning", LIMIT_CHECK, f"{message}.  {cost_meter.CI_DEMOTION}.")
        return "rejected", ("error", LIMIT_CHECK, f"{message}.  The launcher removed the output")
    return "built", None


def judge_hit(step: str, output: str, last_cost: cost_record.Cost | None,
              budget: dict[str, float]) -> tuple[str, tuple[str, str, str] | None]:
    """Decide the result of one ccache hit and the one line to print, with the cost of the compile of its object.

    A ccache hit gives the rules.  The judge reads the peak memory of the
    cost.  The cost holds the CPU time of each process of the step together,
    and the hard stop applies to each process alone.  So the judge gives the
    compile the CPU limit of its step, and it judges no CPU time.

    Args:
        step: "compile"
        output: The absolute output path
        last_cost: The cost of the compile that made the object, from stored_cost(), or None
        budget: The limit of each kind of the rule step-memory that the registry gives

    Returns:
        The result ("hit" or "rejected"), and the level, the check and the message of the line, or None
    """
    if last_cost is None:
        return cost_record.HIT, None
    made = cost_meter.Measurement(0, last_cost.user_s, last_cost.system_s, last_cost.wall_s, last_cost.peak_rss_kb,
                                  last_cost.load, last_cost.end, CPU_LIMITS_S[step])
    result, line = judge(step, output, made, budget, f"the {step} that made this ccache hit")
    return (cost_record.HIT if result == "built" else result), line


def compile_counts(run: cost_meter.Measurement, is_ccache: bool,
                   count_path: str | None) -> tuple[tuple[str, int], ...]:
    """Return the instruction counts of the cost block of one compile (a compile through ccache).

    Args:
        run: The measurement of the command
        is_ccache: Whether the command runs ccache
        count_path: The file of the counts of the meter, or None when the call had no meter

    Returns:
        The key and the value of each exact count: the compiler run, and for a ccache miss the rest of the step.
        No count when the compiler run has no exact count
    """
    if not is_ccache:
        return () if run.instructions is None else ((cost_record.COMPILER_COUNT_KEY, run.instructions),)
    if count_path is None:
        return ()
    has_run, compiler = cost_meter.read_compiler_count(count_path)
    if not has_run or compiler is None:
        return ()
    counts = [(cost_record.COMPILER_COUNT_KEY, compiler)]
    if run.instructions is not None and run.instructions >= compiler:
        counts.append((cost_record.CCACHE_COUNT_KEY, run.instructions - compiler))
    return tuple(counts)


def is_ccache_hit(stats_path: str, outer_log: str | None) -> bool:
    """Return True when ccache gave a stored object, from the stats log of one call, and remove the log (a ccache hit).

    Args:
        stats_path: The stats log of the call
        outer_log: The stats log that the environment of the build named, or None.  The
            counters of the call go to it too, and that log then holds each call of the build

    Returns:
        True when assay.readers.ccache reads a hit counter in the log
    """
    try:
        with open(stats_path, encoding="utf-8", errors="replace") as handle:
            text = handle.read()
    except OSError:
        return False
    try:
        os.unlink(stats_path)
    except OSError:
        pass
    if outer_log:
        with open(outer_log, "a", encoding="utf-8", errors="replace") as handle:
            handle.write(text)
    return ccache.parse_stats_log(text).is_hit


def store_cost(output: str, command: list[str], run: cost_meter.Measurement,
               counts: tuple[tuple[str, int], ...]) -> None:
    """Write the cost of a compile through ccache that ran the compiler into the cost store (the cost store).

    The key holds the object and the command.  The cost of a rejected compile goes into the store too, so a hit of
    its object gets the same verdict (a ccache hit).

    Args:
        output: The absolute output path
        command: The command of the step, from the first word after the launcher
        run: The measurement of the command
        counts: The instruction counts of the cost block, from compile_counts()

    Raises:
        OSError: If the object cannot be read, or the store cannot be written
    """
    from assay.core import cost_store

    key = cost_store.key_of(output, command, cost_meter.build_dir_of(output), SOURCE_ROOT)
    if key is not None:
        cost_store.put(key, cost_record.cost_text(cost_record.measured(run, counts)))


def stored_cost(output: str, command: list[str], used_at: float) -> cost_record.Cost | None:
    """Return the cost of the compile that made the object of a hit, from the cost store (the cost store).

    Args:
        output: The absolute output path
        command: The command of the step, from the first word after the launcher
        used_at: The time of the hit, in seconds since the epoch

    Returns:
        The cost, or None when the store holds no cost of the key that reads

    Raises:
        OSError: If the object cannot be read
    """
    from assay.core import cost_store

    key = cost_store.key_of(output, command, cost_meter.build_dir_of(output), SOURCE_ROOT)
    if key is None:
        return None
    block = cost_store.get(key, used_at)
    return None if block is None else cost_record.cost_from_text(block)


def cost_variables(output: str, command: list[str]) -> dict[str, str]:
    """Return the variable that gives the compiler meter the inputs of the key of a compile (the cost store).

    Args:
        output: The absolute output path
        command: The command of the step, from the first word after the launcher
    """
    from assay.core import cost_store

    text = cost_store.key_inputs(output, command, cost_meter.build_dir_of(output), SOURCE_ROOT)
    return {cost_store.KEY_ENV: text}


def compiles_again(is_ccache: bool, is_hit: bool, last_cost: cost_record.Cost | None) -> bool:
    """Tell if a compile through ccache is a hit with no cost or no count that a second call can measure.

    A hit with no cost and a hit with no count give the rules.

    Args:
        is_ccache: Whether the command runs ccache
        is_hit: Whether ccache gave the output
        last_cost: The cost of the hit from stored_cost(), or None
    """
    if not is_ccache or not is_hit:
        return False
    if last_cost is not None and last_cost.compiler_instructions is not None:
        return False
    from assay.core import cost_store

    return cost_store.store_directory() is not None and cost_meter.host_gives_counter()


class Call:
    """One run of the command of a step and its verdict (a hit with no cost).

    `stats_path`, `outer_log` and `count_path` are the stats log of the call, the stats log of the build and the file
    of the counts of the meter, or None.  `death` is the signal that ended the command or a child of its driver, and
    that program, or None (death_of()).  judged() gives the result, the line, the counts, the hit and the last cost.
    """

    __slots__ = ("count_path", "counts", "death", "is_hit", "last_cost", "line", "outer_log", "result", "run",
                 "stats_path")

    def __init__(self, run: cost_meter.Measurement, stats_path: str | None, outer_log: str | None,
                 count_path: str | None, death: tuple[int, str] | None = None) -> None:
        """Hold the measurement and its files, with the result of its status and no line, count, hit or last cost."""
        self.run = run
        self.stats_path = stats_path
        self.outer_log = outer_log
        self.count_path = count_path
        self.death = death
        self.result = "built" if run.exit_code == 0 else "failed"
        self.line: tuple[str, str, str] | None = None
        self.counts: tuple[tuple[str, int], ...] = ()
        self.is_hit = False
        self.last_cost: cost_record.Cost | None = None


def called(step: cost_record.Step, arguments: list[str], output: str, is_ccache: bool,
           extra: dict[str, str]) -> Call:
    """Run the command of a step one time, with the stats log of the call and the meter of a compile through ccache.

    Args:
        step: COMPILE or LINK of assay.core.record
        arguments: The command, from the first word after the launcher
        output: The absolute output path
        is_ccache: Whether the command runs ccache
        extra: More variables of the environment of a compile, such as RECACHE_ENV

    Raises:
        OSError: If the command cannot start
    """
    environment = None
    stats_path = outer_log = count_path = None
    if step == "compile":
        stats_path = output + ".ccache-stats"
        try:
            os.unlink(stats_path)
        except OSError:
            pass
        outer_log = os.environ.get("CCACHE_STATSLOG")
        environment = dict(os.environ, CCACHE_STATSLOG=stats_path, **extra)
        if not is_ccache:
            environment = cost_meter.compiler_environment(environment)
            cost_meter.fit_pages()
    if is_ccache and environment is not None:
        removed_count_files(output)
        count_path = f"{output}{cost_meter.COMPILER_COUNT_SUFFIX}.{os.getpid()}"
        metered = cost_meter.compiler_meter_environment(environment, count_path)
        if metered is None:
            count_path = None
        else:
            environment = {**metered, **cost_variables(output, arguments)}
    try:
        held = os.memfd_create("loop-step-stderr", os.MFD_CLOEXEC)
    except OSError:
        held = None
    try:
        run = cost_meter.measure(arguments, environment, CPU_LIMITS_S[step], count_instructions=step == "compile",
                                 stderr_fd=held)
        text = forward_stderr(held) if held is not None else ""
    finally:
        if held is not None:
            os.close(held)
    return Call(run, stats_path, outer_log, count_path, death_of(run, arguments, text))


def removed_count_files(output: str) -> None:
    """Remove each file of the counts of an output, of this step or of an earlier one (a compile through ccache).

    Complexity: one listing of the folder of the output.
    """
    folder, name = os.path.split(output)
    prefix = f"{name}{cost_meter.COMPILER_COUNT_SUFFIX}"
    try:
        names = os.listdir(folder or ".")
    except OSError:
        return
    for found in names:
        if found.startswith(prefix):
            try:
                os.unlink(os.path.join(folder, found))
            except OSError:
                pass


def forward_stderr(held: int) -> str:
    """Write the standard error that a step wrote into `held` to the standard error of this process, and return its end.

    The step writes its standard error into a memory file (the death of a child), so the launcher can read the
    messages of GCC that name a signal.  The launcher writes the bytes after the step ends.  The build tool prints
    the output of a step after the step ends, so a reader sees the same text, with the standard error after the
    standard output.  A failure to write loses no status.  Complexity: linear in the bytes of the standard error.

    Args:
        held: The descriptor of the memory file

    Returns:
        The last STDERR_TAIL_BYTES bytes, decoded with replacement
    """
    os.lseek(held, 0, os.SEEK_SET)
    tail = b""
    while chunk := os.read(held, 1 << 20):
        tail = (tail + chunk)[-STDERR_TAIL_BYTES:]
        view = memoryview(chunk)
        while view:
            try:
                written = os.write(2, view)
            except OSError:
                break
            view = view[written:]
    return tail.decode("utf-8", "replace")


def judged(call: Call, step: cost_record.Step, arguments: list[str], output: str, budget: dict[str, float],
           is_ccache: bool) -> None:
    """Give a call its result, its line, its counts, its hit and its last cost, and store the cost of a compile.

    A hit gets the judge of the compile that made its object (a ccache hit).  A compile through ccache that ran the
    compiler writes its cost into the cost store, also when the judge rejects it (the cost store).

    Raises:
        OSError: If a file of the call, the object or the cost store cannot be read or written
    """
    if step == "compile":
        call.counts = compile_counts(call.run, is_ccache, call.count_path)
    call.is_hit = call.stats_path is not None and is_ccache_hit(call.stats_path, call.outer_log)
    if call.is_hit:
        call.last_cost = stored_cost(output, arguments, call.run.end) if is_ccache else None
        call.result, call.line = judge_hit(step, output, call.last_cost, budget)
        return
    call.result, call.line = judge(step, output, call.run, budget, death=call.death)
    if is_ccache and call.result in ("built", "rejected"):
        store_cost(output, arguments, call.run, call.counts)


def step_record(step: cost_record.Step, output: str, source: str | None, run: cost_meter.Measurement, result: str,
                counts: tuple[tuple[str, int], ...] = (), last_cost: cost_record.Cost | None = None,
                is_hit: bool = False) -> cost_record.CostRecord:
    """Return the record of one step: its fields, the bytes of its output, and its cost block when it is not a hit.

    Args:
        step: COMPILE or LINK of assay.core.record
        output: The absolute output path
        source: The absolute source of a compile, or None
        run: The measurement of the command
        result: The result of judge() or of judge_hit()
        counts: The instruction counts of the cost block, from compile_counts()
        last_cost: For a hit, the cost of the compile that made the object, from stored_cost(), or None
        is_hit: Whether ccache gave the output.  The result "hit" is always a hit
    """
    try:
        size: int | None = os.stat(output).st_size
    except OSError:
        size = None
    is_hit = is_hit or result == cost_record.HIT
    cost = None if is_hit else cost_record.measured(run, counts)
    return cost_record.CostRecord(step, result, source, output, size, run.exit_code, cost,
                                  last_cost if is_hit else None)


def main(argv: list[str]) -> int:
    """Run the step of the command line, and end as it ended.

    Args:
        argv: [--link] COMMAND [ARG]...

    Returns:
        2 on a usage error.  Else the function ends the process as the command ended
    """
    arguments = argv
    step: cost_record.Step = cost_record.COMPILE
    if arguments[:1] == ["--link"]:
        step, arguments = cost_record.LINK, arguments[1:]
    if not arguments:
        print("usage: loop step [--link] COMMAND [ARG]...", file=sys.stderr)
        return 2
    paths = step_paths(step, arguments)
    if paths is None:
        try:
            os.execvp(arguments[0], arguments)
        except OSError as error:
            print(f"loop step: the command {arguments[0]} cannot start: {error}", file=sys.stderr)
            sys.exit(127)
    output, source = paths
    try:
        limits = cost_meter.budget_rows(os.environ.get(REGISTRY_ENV) or REGISTRY_FILE, (MEMORY_RULE,)).get(MEMORY_RULE, {})
        budget = cost_budget.limits_of_build(limits, ANALYZER_OPTION in arguments)
    except (OSError, ValueError):
        budget = {}
    is_ccache = step == "compile" and os.path.basename(arguments[0]) == CCACHE_NAME
    # A hit with no cost runs the command a second time with RECACHE_ENV (a hit with no cost).
    extra: dict[str, str] = {}
    while True:
        try:
            call = called(step, arguments, output, is_ccache, extra)
        except OSError as error:
            print(f"loop step: the command {arguments[0]} cannot start: {error}", file=sys.stderr)
            sys.exit(127)
        # A failure inside the measurement keeps the status of the command: a
        # measurement never fails a step.  Only a decided rejection changes it.
        is_again = False
        try:
            judged(call, step, arguments, output, budget, is_ccache)
            is_again = not extra and compiles_again(is_ccache, call.is_hit, call.last_cost)
        except BaseException:  # noqa: BLE001
            pass
        if not is_again:
            break
        extra = {RECACHE_ENV: "1"}
    status = call.run.exit_code
    if call.result == "rejected":
        status = 1
        try:
            os.unlink(output)
        except OSError:
            pass
    try:
        if call.line is not None:
            level, check, message = call.line
            print(cost_meter.finding_text(level, source or output, check, message), file=sys.stderr)
    except BaseException:  # noqa: BLE001
        pass
    try:
        # The record of an output is OUTPUT.cost.  record_file() gives it as a Path, and pathlib costs an import.
        cost_record.write(output + cost_record.SUFFIX,
                          step_record(step, output, source, call.run, call.result, call.counts, call.last_cost,
                                      call.is_hit))
    except BaseException:  # noqa: BLE001
        pass
    cost_meter.end_like(status)
    return status
