"""loop test-step — run one test, record its cost, and hold its budget.

cmake/TestLauncher.cmake puts this subcommand in front of each test of the
tree, apart from a negative fixture.  CMAKE_TEST_LAUNCHER puts it in front of
a test of an executable target:

    python3 -S utils/bin/loop test-step --build-dir BUILD EXECUTABLE ARG...

The function crucible_script_test() puts it in front of each script test,
with the name of the test:

    python3 -S utils/bin/loop test-step --build-dir BUILD --name NAME PROGRAM ARG...

CMake gives a launcher no test name, and each executable test of the tree has
the name of its target.  The name of a test with no --name is the file name
of its program.  In a cross build, CMake puts an emulator in front of the
program, and cmake/TestLauncher.cmake gives the option --emulator-words
(the emulator).  The driver of a negative fixture, `loop fixture`, writes the
same record with the same judge.  A fixture then pays no second start of
Python.

What the subcommand does
    It runs the command through utils/assay/core/meter.py, with the same
    standard streams.  It counts the user instructions of the command and of
    each process that the command starts (meter.py, the instruction count).
    The command gets the clean environment of the environment, and
    CRUCIBLE_TEST_LAUNCHED with the name of the test.  A fixture driver in the
    command then gives the record and the judge to this subcommand.  It
    writes the record BUILD/test-records/NAME.test.cost (assay.core.record,
    the records), and it ends as the command ended: with its status, or on its
    signal.  With no --build-dir, the build directory is the nearest
    directory above the program with a build-kind.txt.  With no such
    directory, the subcommand writes no record.  A failure to measure, to
    read the registry or to write the record does not change the status.

Emulator
    A cross build runs each executable test through the emulator of
    CMAKE_CROSSCOMPILING_EMULATOR, such as qemu-aarch64-static with its
    options.  CMake puts the emulator after the launcher and before the
    program of the test:

        ... test-step --build-dir BUILD --emulator-words 3 /usr/bin/qemu-aarch64-static -L SYSROOT BUILD/test/T

    cmake/TestLauncher.cmake gives the launcher --emulator-words N, the
    number of the words of the emulator.  The launcher runs the full
    command, with the emulator.  The program of the test is the word after
    the emulator.  The name, the record, the read set and the findings of
    the test belong to that program.  Each test then has a record of its
    own.  program_index() gives the index of the program in the command.
    launched_program() gives the program of the command of a test to a
    reader of the tests of a build, such as assay.loop.affected.

    The instruction count of a run behind an emulator holds the instructions
    of the emulator: its translator and the host code that it makes from the
    program.  That count does not measure the test, and a native build of the
    same test runs a different count.  On 2026-11-19, each of the 256 parts of
    test_core_storage_float_exhaustive ran 732 G to 744 G under qemu-aarch64,
    above the limit of that day, 600 G of the kind test.  Thus the launcher does not
    judge the instruction count of a test behind an emulator, and the record
    of the test keeps no count (emulated_run()).  So `guard write` of a cross
    build reads no such count.  The launcher prints one line with the count
    and the reason.  The peak memory of the run stays judged.

Level
    The configure gives a test of x86_64 the option --x86-level with the
    x86-64 level that its program needs, such as v3 for each test of the
    build of the preset default, or v4 for a test with a unit of x86-64-v4
    (the need of a test of cmake/TestLevel.cmake).  The value is a list of
    levels with commas, and the need is the highest one.  Before the program
    starts, the subcommand reads the level of the host through the level
    probe of the build (the level of a host of assay.core.x86level).  A host
    below the need ends the subcommand with the skip code SKIP_CODE of that
    module, and the test does not start, because a check in the program can
    run after code of its level.  The line of the skip names the level of the
    host and the need.  The skip writes no record.  CRUCIBLE_ISA_LEVEL asks
    for a lower level of the host, so a run on this host plants a host of a
    lower level.  A need of v1 and a host other than x86_64 have no check.

Environment
    The subcommand runs the test in a clean environment
    (canonical_environment()).  The result of a test then does not change
    with a variable of the shell, such as LD_LIBRARY_PATH or a variable of a
    git hook.  These are the rules:
      * The subcommand keeps a variable of its environment when KEPT_NAMES
        names it, or when its name starts with a word of KEPT_PREFIXES.  It
        drops each other variable.
      * It sets each variable of FIXED_VALUES to its value: the locale
        C.UTF-8, the time zone UTC, and the spin time of the threads of
        OpenBLAS.  The OpenBLAS of numpy starts a pool of up to 64 threads at
        its import, and each thread spins for 2 to the power of the value,
        in ticks of the time stamp counter, before it sleeps.  The preset of
        OpenBLAS costs 9 G instructions for each interpreter that imports
        numpy.  A short spin keeps the threads and the bits of each result.
      * It puts ASAN_FIXED_OPTIONS at the end of ASAN_OPTIONS
        (asan_options()).  A build with AddressSanitizer compiles each unit
        with -fsanitize=pointer-compare,pointer-subtract (CMakeLists.txt, the
        pointer pair checks), and the runtime does those checks only with
        the option detect_invalid_pointer_pairs.  The value 2 also judges a
        pair with one null address.  The runtime reads the options from
        left to right, and the last value of an option wins.  So no option
        of the shell or of a property of a test turns the checks off.  A
        program of a build with no AddressSanitizer does not read the
        variable.
      * It sets PYCACHE_PREFIX_ENV to the cache of the compiled modules in
        the cache root, the directory that each master names in
        sys.pycache_prefix.  A Python process of the test then reads and
        writes no __pycache__ directory of the tree.  A compiled module is
        then in no read set, and the cache root is a runtime root of the
        read set (assay.loop.readset).  With the caches off, the launcher
        sets NO_BYTECODE_ENV, as the masters do.
      * It sets SAFE_PATH_ENV.  A Python process of the test then keeps the
        working directory and the directory of its script off sys.path.  Its
        import system then lists no such directory, and the listing is in no
        read set.  Each master puts the directory utils on sys.path itself.
      * It keeps each absolute directory of PATH one time, in the same
        sequence.  It drops an empty item and a relative item, because the
        two name a directory that changes with the directory of the test.
      * It drops MAKEFLAGS, the jobserver that ctest gives each test.  It
        gives the value of MAKEFLAGS to the test as TEST_JOBSERVER_ENV of
        assay.core.meter (the jobserver of a test there).  The groups of a
        test module then run at the same time on the free jobs.  ninja or
        make in a test does not obey the jobserver.  The clean environment
        holds no such variable, because a jobserver changes no result.
      * It gives CALL_PROFILE_ENV and LINES_ENV of assay.core.meter to the
        test with no change, and the clean environment does not hold them
        (the cost of assay.core.calls).
      * It reads HEAP_PAD_ENV, and the test gets neither the variable nor the
        clean environment with it.  The runner of repetitions sets it to a
        new value for each round, and the launcher gives the value to the
        test as the reserved argument --crucible-heap-pad (the reserved
        arguments).  A test with a digest line then takes some blocks of each
        size class from the heap at its start (the heap pad of
        src/fixy/check/Digest.cpp).  The pad moves the addresses of the heap,
        and it changes no result of a correct test, so each round of a test
        keeps one key (assay.loop.evidence.repetition, the digests).
    `loop test` puts the same environment into the key of each test behind
    the launcher (assay.loop.affected).  A variable that the launcher drops
    then changes no result and no key.  A variable that a test gets from its
    property ENVIRONMENT goes through the same rules.  The rule registry
    refuses such a variable when the launcher drops it.

The scratch of a test
    Each test runs with TMPDIR set to a new directory
    crucible-test-PID-NAMESPACE-RANDOM in the temporary directory of the
    launcher, and the launcher removes its tree after the test, on each end of
    the test.  A test that the timeout or a signal ended then leaves no file
    in the temporary directory.  The key of the test holds the TMPDIR of the
    launcher, not this directory, so the key does not change from run to run.
    A launcher that a signal ended leaves its directory, and the next launcher
    of its PID namespace removes it, when no process has the PID of its name
    (the sweep of assay.core.scratch).
    With the option --tmpdir keep, the test keeps the TMPDIR of the
    launcher, and the launcher makes no directory for it.  The configure
    gives the option to each test whose property ENVIRONMENT or
    ENVIRONMENT_MODIFICATION names TMPDIR (cmake/TestLauncher.cmake), and to
    no other test.  The base reads no environment, so a C++ test gets the
    TMPDIR of its run as the reserved argument --crucible-temporary-directory
    too (the reserved arguments).

The heap of a test
    With the option --heap kept, the test gets KEPT_HEAP as the settings of
    glibc.  Its heap then has huge pages, and glibc keeps the large blocks
    that the test frees.  PyTorch takes each tensor from glibc.  With the
    preset settings, a block of more than 128 KiB can be a mapping of its
    own, and each tensor then costs a mapping, a page fault for each 4 KiB
    and an unmap.  The configure gives the option to the tests of the PyTorch
    vessel (KEPT_HEAP of cmake/TestLauncher.cmake).  The settings change no
    result.  A program with the allocator of Crucible or of a sanitizer takes
    nothing from the heap of glibc, so the option does not help it.  Each
    other test runs with no settings of glibc, because the clean environment
    holds none.
    The option names the tests that load PyTorch, and PyTorch loads an OpenMP
    runtime.  So the launcher also removes the registrations that ended
    processes left in /dev/shm, directly before the start of such a test.  An
    empty one would end a process of the test that gets the same PID (the
    registrations of OpenMP of assay.core.scratch).

The reserved arguments
    The launcher puts the reserved arguments of include/fixy/os/Args.h at the
    end of the command of a test whose program is an ELF file that the build
    made, after the arguments of the test: --crucible-temporary-directory
    with the TMPDIR of the run, when the run has one, and --crucible-heap-pad
    with the value of HEAP_PAD_ENV, when the launcher has one.  The argument
    door of the base hides them from the arguments that a test reads, and it
    gives them to the root set of a test and to the heap pad.  A Python test,
    a script and a compiler of a fixture get no reserved argument.  A test
    that a person runs by hand gets none either, and it then takes the
    default of each: /tmp as its temporary directory and no heap pad.  The
    version and the key of a test come from the command with no reserved
    argument.

The host profiles of a test
    The load of the host facts of a C++ process reads the profile of its
    host only from a directory that its caller gives, and the base computes
    no path of the cache of a user (include/fixy/os/HostProfile.h).  The
    vessel gives each Vigil the directory of the environment of Python:
    CRUCIBLE_HOST_PROFILE_DIR, else the cache of the user (host_profiles_of of
    vessel/torch/crucible_native.py).  A profile changes the count of the
    threads of a pool, so it changes the instructions and the timing of a
    test, but no result bit.  So the launcher sets CRUCIBLE_HOST_PROFILE_DIR,
    which comes before the cache of the user, to a new empty directory of
    the launch: BUILD/test-host-profiles/crucible-test-PID-NAMESPACE-RANDOM/NAME
    (host_profiles_of()).  The launcher removes that directory after the
    test, and the next launch sweeps the directory of a launcher that a
    signal ended (assay.core.scratch).  Two launches of one test at the same
    time thus never remove the directory of the other.  A test reads the
    profile that it writes itself, or none, and never the profile of the
    user.  The variable of the shell does not reach the test and is in no
    key.  A test with no build directory gets the same directory in the
    temporary directory of the launcher.  The launcher does not move
    XDG_CACHE_HOME: the root of the caches of the tools, the pinned tools
    and the cache of ccache stay where they are.

Core dumps
    A death test forks a child that aborts, and the parent waits for the
    child.  The kernel writes the core dump of the child before the wait
    ends.  On the build host, kernel.core_pattern sends each core dump to
    systemd-coredump, and the kernel then ignores a core limit of 0.  One
    dump costs approximately 0.2 s of wall time in the test and 0.25 s of
    CPU time in the handler, and it leaves a core in the store of the
    handler.  At a soft core limit of exactly 1 byte, the kernel writes no
    core dump, to a handler or to a file, and a debugger can still attach.
    The sanitizer runtimes set the same limit.
      * Before the subcommand starts the test, it sets its own soft
        RLIMIT_CORE to 1 byte, so the test and each child of the test get
        that limit.  The hard limit does not change.  At a hard limit of 0,
        the limit stays 0, and a handler still gets each core.
      * CRUCIBLE_TEST_CORES=keep keeps the core limit of the environment, for
        a developer who wants the core of a crash.  For each other value of
        the variable, the subcommand stops the core dumps and prints a note.
      * The subcommand ends on the signal of the test with a soft limit of 1
        byte also when the test keeps its cores.  The core of the launcher
        itself has no use.

Measured rules
    The launcher judges the kind test of two measured rules of
    utils/registry.txt (assay.core.budget, the step rules).  The kind test of
    step-memory is the peak resident memory of the largest process of the
    test.  The kind test of step-cost is the user instructions of the test
    and of each process that it starts.
      * The two measures are almost the same on each run of a test, so each
        rule reads the run alone.  The user instructions do not change with
        the load of the host (utils/assay/core/meter.py, the instruction
        count).  The record keeps the count (key test_instructions,
        assay.core.record).  A host with no accurate counter gives no count,
        and the run then has no judge of its instructions.
      * A test that waits for a different thread in a loop runs more
        instructions when the host is in use.  On 2026-10-12, with two tests
        for each CPU, the counts of such tests increased up to 21 times, to
        at most 12.1 G.  That count is much less than the limit of the kind
        test of step-cost, and such a test has no row.
      * With the option --count never, the launcher counts no instructions,
        so the run has no judge of them.  A test that runs benches takes it.
        A bench runs for a fixed time, and a compare of benches runs them
        again until the noise lets it decide.  Its count then tells the noise
        of the host and not the size of the test.
      * The record keeps the wall time of the run as a plain fact, and no
        rule judges it.  The wall time increases with the load of the host.
        ccache_wrapper_self_test ran 43.4 s of user time in 7.4 s of wall
        time on a quiet host.  On 2026-10-12, the same test took 56 s to 166 s
        of wall time, when the host was short of memory.  The timeout of the
        test preset is the hard stop of a test.
      * Above the limit of a rule, the subcommand prints an error line in the
        format of utils/assay/core/report.py, and a test that passed fails
        with status 1.  The line names the program when the program is a
        file of the build directory, and the record of the test for a script
        test.  At or below the limit, it prints no line.  A test whose program
        is in the directory bench of the build has no judge (assay.core.budget,
        the scope).
      * A row of the ledger utils/ledgers/RULE.txt keeps a test above the
        limit in each build: '- | test | VALUE | TEST | REASON'.  VALUE is
        the kept value, in the unit of the rule (meter.py, the registry and
        the ledgers).  A kept test gives no line, up to VALUE with the noise of
        the unit (assay.core.budget, the noise).  A test above that value
        gives an error that names the row.  The
        subcommand reads the ledger only for a measure above the limit.  A
        ledger that does not exist has no row, and the subcommand then
        imports no ledger module.
    Memory and the instruction count are almost the same on each run, so
    their limits sit above the largest measure.  An error of the two rules
    is an error also on a GitHub runner.
    A test that failed keeps its status, so a failure, a skip code and a
    WILL_FAIL test keep the meaning that ctest gives them.  A WILL_FAIL test
    over its budget therefore does not fail.  No test of the tree has
    WILL_FAIL at this time.
    A fixture driver that takes its result from the store starts no
    compiler, so the peak of the run is the peak of the driver.  The fixture
    record of the run holds the peak of the compile that made the result
    (assay.loop.fixture.store, the cost of a compile).  The launcher judges
    and records the larger of the two peaks (fixture_peak_kb()).  The
    driver judges a run with no launcher in the same way.

Second host
    In a round of the gate with a far host, the launcher asks the farm for the host of a test whose program the build
    made (far_words(), the tests of assay.loop.farm).  When the far host ran the test and the test passed, the farm
    already wrote the record and the read set.  The launcher then writes the two texts of the test and ends with
    status 0.  In each other case the test runs here, as with no farm.  These tests always run here: a test with no
    trace, with an emulator, with a TMPDIR of its own, with a heap pad or with a call profile, and a test whose last
    run listed a folder of the tree outside the source folders.

    With the option --far never, the test also runs here.  A test whose limit of ctest is some seconds takes it,
    because a run there that does not count and the run here share that limit.

CPU limit of a test
    A test whose program is no file of the build, such as a script test,
    gets TEST_CPU_LIMIT_S for each of its processes (RLIMIT_CPU, the CPU
    limit of assay.core.meter).  Such a test starts compilers and tools,
    and the limit judges one that runs away, as COMPILE_CPU_LIMIT_S of
    assay.loop.step judges a compile of the build.  On 2026-11-19 the
    heaviest such test used 297 s of CPU in all of its processes together.
    A process at the limit ends on SIGKILL, and the test is red.  The
    launcher writes a line when a failed test used at least LIMIT_CLOCK_PART
    of the limit of one process in all of its processes together
    (limit_line()).  The sum does not tell if one process came to the limit,
    and the line says so.  So a command in such a test needs no wall limit
    of its own: a loaded host makes it slower, but not red, and the guard of
    ctest bounds a hang (the hang guard of assay.loop.gate).  A program of
    the build gets no limit, because a test that waits for a different
    thread in a loop runs more instructions on a busy host (the measured
    rules).  The option --cpu-limit SECONDS gives one to a program that
    waits for no other thread, such as a test of the model checker.  On a
    GitHub runner the meter sets no limit.

Version
    The version of a test is a digest of the words of its command and of the
    files of the test (version_of()).  The trace of the read set uses it
    (the read set).  For each file, the digest holds its length in bytes, its
    change time and its inode.  The files of a command are these files:
      * each word of the command that names a file, and the VALUE of each word
        NAME=VALUE that names a file
      * for a word that names a master of utils/bin/, each module of the
        package assay, because the master runs them.  The launcher reads
        the normal form of the word (os.path.normpath), so the word
        /ROOT/utils//bin/guard also names the master guard.
    The version holds no other input of a test, such as a data file that the
    test opens.  The read set holds such a file (the read set).

Read set
    The launcher can trace the system calls of each test with a build
    directory (assay.loop.tracer).  A rule test and a group test of the
    master guard get no trace (has_derived_inputs()).  The launcher reads
    the normal form of the path of the master, as for the version.  `loop test` gives
    such a test the inputs of its rule or its group, and it reads no read
    set of it.  The test of one module, `guard selftest MODULE`, gets the
    trace.  A module can import a module by name from a listing, and it can
    read a ledger, a plant or a file of the tree.  On 2026-10-18, the traces
    of 105 such tests read 227 modules and 66 ledgers that their import
    closures do not hold.  The trace gives the read set of the
    run: each file that the test and its children open for read, run or list.
    The launcher writes it to BUILD/test-records/NAME.test.reads
    (assay.loop.readset).  `loop test` puts its key parts into the key of
    the test (assay.loop.affected, the read set).
    The launcher traces a run when the test has no current read set
    (assay.loop.readset, the retrace).  The version of a trace is the version
    of the run (the version) with the clean environment.  Each other run has
    no trace and costs no import of the tracer.  A failure of the trace or of
    the write of the read set does not change the status of the test.

    The kernel admits one listener of seccomp in the chain of a task.  A
    traced test cannot trace a test of its own, because its listener then
    gets EBUSY.  The option `--trace never` keeps such a test untraced, and
    crucible_script_test() of cmake/TestLauncher.cmake gives it.  A test with
    the option runs on each call of `loop test`.  The launcher sets TRACED_ENV
    for a traced run.  A test that must hold a listener reads the variable.
    It fails when the variable is set, because its cases of the trace cannot
    hold.  The clean environment does not hold the variable.  A launcher in
    the test then drops it for the tests that it starts.

The variables CRUCIBLE_TEST_REGISTRY and CRUCIBLE_TEST_LEDGERS name another
registry and another directory of ledgers, which holds RULE.txt for each
planted ledger, for its test.
CRUCIBLE_TEST_CORES is the variable of core dumps above.

This module holds no self-test, because each test pays the import of the
module.  `guard selftest tests.loop.test_teststep` runs its test.
"""

import contextlib
import os
import sys
import time

# assay.core.scratch imports pathlib itself, so the launcher pays no import for the name.
from pathlib import Path

from assay.core import budget as cost_budget
from assay.core import cache_root, scratch
from assay.core import meter as cost_meter
from assay.core import record as cost_record

# The name Callable is only for the types, and a test does not pay the import of collections.abc.
TYPE_CHECKING = False
if TYPE_CHECKING:
    from collections.abc import Callable, Iterable, Mapping, Sequence

    from assay.loop.farm import Head, Reply
    from assay.loop.readset import Plan

# The two measured rules of the launcher, and the kind of their items that it judges (the measured rules).
ROWS = (cost_budget.STEP_MEMORY, cost_budget.STEP_COST)
TEST_KIND = cost_budget.TEST_KIND
# The instructions in one G.
GIGA = 1e9
# The CPU limit of each process of a test whose program is no file of the build, in seconds (the CPU limit of a test).
TEST_CPU_LIMIT_S = 600
REGISTRY_ENV = "CRUCIBLE_TEST_REGISTRY"
LEDGERS_ENV = "CRUCIBLE_TEST_LEDGERS"
CORES_ENV = "CRUCIBLE_TEST_CORES"
CORES_KEEP = "keep"
# The variable that tells a fixture driver in the command that this subcommand records and judges the test.
LAUNCHED_ENV = "CRUCIBLE_TEST_LAUNCHED"
# The variable that tells a test that this subcommand traces its run (the read set).
TRACED_ENV = "CRUCIBLE_TEST_TRACED"
# The variable of the temporary directory of a test (the scratch of a test).  The label of that directory is
# TEST_LABEL of assay.core.scratch.
TMPDIR_ENV = "TMPDIR"
# The variable of the directory of the host profiles of a test (HOST_PROFILES_VARIABLE of
# vessel/torch/crucible_native.py), and the directory of the build directory that holds the directory of each test (the
# host profiles of a test).
HOST_PROFILES_ENV = "CRUCIBLE_HOST_PROFILE_DIR"
HOST_PROFILES_DIR = "test-host-profiles"
# The variables that the test gets from the environment of the launcher (the environment).  The sanitizer options and
# GITHUB_ACTIONS change a result.  HOME, TMPDIR and XDG_CACHE_HOME give the caches and the scratch directories.
KEPT_NAMES = frozenset(
    {
        "ASAN_OPTIONS",
        "GITHUB_ACTIONS",
        "HOME",
        "LOGNAME",
        "LSAN_OPTIONS",
        "PATH",
        "TMPDIR",
        "TSAN_OPTIONS",
        "UBSAN_OPTIONS",
        "USER",
        cache_root.HOME_VARIABLE,
    }
)
# The starts of the names of the other variables that the test gets.  They are the variables of the tree, of its tests,
# of ccache and of the session oracle.
KEPT_PREFIXES = ("ASSAY_", "CCACHE_", "CRUCIBLE_", "SESSION_ORACLE_")
# The variables that the launcher gives each test, with their values.
FIXED_VALUES = (("LANG", "C.UTF-8"), ("LC_ALL", "C.UTF-8"), ("OPENBLAS_THREAD_TIMEOUT", "8"), ("TZ", "UTC"))
# The variable of the options of AddressSanitizer, and the options that the launcher puts at its end (the environment).
ASAN_ENV = "ASAN_OPTIONS"
ASAN_FIXED_OPTIONS = "detect_invalid_pointer_pairs=2"
# The variable of the directory of the compiled modules of Python, and the variable that stops their writes (the
# environment).
PYCACHE_PREFIX_ENV = "PYTHONPYCACHEPREFIX"
NO_BYTECODE_ENV = "PYTHONDONTWRITEBYTECODE"
# The variable that keeps the working directory and the directory of the script off sys.path (the environment).
SAFE_PATH_ENV = "PYTHONSAFEPATH"
# The variable of the heap pad of a test process, which the runner of repetitions sets for each round, and which the
# launcher gives to the test as the reserved argument HEAP_PAD_ARGUMENT (the reserved arguments).
HEAP_PAD_ENV = "CRUCIBLE_TEST_HEAP_PAD"
# The variables of the launcher that the clean environment does not hold.  The launcher gives the profile variables to
# the test with no change (the environment).
PROFILE_NAMES = (cost_meter.CALL_PROFILE_ENV, cost_meter.LINES_ENV)
HANDED_NAMES = PROFILE_NAMES
PASSED_THROUGH = frozenset(
    {
        LAUNCHED_ENV,
        TRACED_ENV,
        cost_meter.TEST_JOBSERVER_ENV,
        cost_meter.FARM_ENV,
        HOST_PROFILES_ENV,
        HEAP_PAD_ENV,
        *HANDED_NAMES,
    }
)
# The reserved arguments of include/fixy/os/Args.h that the launcher gives a test of the build (the reserved
# arguments), and the first bytes of an ELF file.
TEMPORARY_DIRECTORY_ARGUMENT = "--crucible-temporary-directory="
HEAP_PAD_ARGUMENT = "--crucible-heap-pad="
ELF_MAGIC = b"\x7fELF"
SEARCH_PATH = "PATH"
# The options before the command, each with one value, the one value of --trace (the read set), the one value of
# --tmpdir (the scratch of a test), the one value of --heap (the heap of a test), the one value of --far (the second
# host), and the one value of --count (the measured rules).
OPTIONS = (
    "--build-dir",
    "--count",
    "--cpu-limit",
    "--name",
    "--emulator-words",
    "--far",
    "--heap",
    "--tmpdir",
    "--trace",
    "--x86-level",
)
TRACE_NEVER = "never"
TMPDIR_KEEP = "keep"
HEAP_KEPT = "kept"
FAR_NEVER = "never"
COUNT_NEVER = "never"
ONLY_VALUES = {
    "--trace": TRACE_NEVER,
    "--tmpdir": TMPDIR_KEEP,
    "--heap": HEAP_KEPT,
    "--far": FAR_NEVER,
    "--count": COUNT_NEVER,
}
# The settings of glibc for a test with --heap kept: huge pages, no mapping of its own for a block of less than 1 GiB,
# and a top of the heap that grows by 64 MiB and goes back to the kernel only from 4 GiB (the heap of a test).
KEPT_HEAP = (
    f"{cost_meter.HUGE_HEAP}:glibc.malloc.mmap_threshold=1073741824:glibc.malloc.trim_threshold=4294967296:"
    "glibc.malloc.top_pad=67108864"
)
# The directory of the test groups of the subcommand selftest of the master guard, relative to the root (the read set).
TEST_GROUPS = "utils/assay/tests"
# The end of the path of the master, and the subcommand that this module is.  A test command can name the master of
# an export of the tree.  A reader then finds the master by the end of its path.
MASTER = "utils/bin/loop"
SUBCOMMAND = "test-step"
# The ends of the paths of the three masters, which run the modules of the package (the version).
GUARD_MASTER = "utils/bin/guard"
MASTERS = (GUARD_MASTER, MASTER, "utils/bin/setup")
PACKAGE = "assay"
USAGE = (
    "usage: loop test-step [--build-dir BUILD] [--count never] [--cpu-limit SECONDS] [--name NAME] [--emulator-words N] "
    "[--far never] [--heap kept] [--tmpdir keep] [--trace never] [--x86-level LEVEL[,LEVEL]...] [EMULATOR [EMULATOR_ARG]...] "
    "PROGRAM [ARG]... | "
    "guard selftest tests.loop.test_teststep"
)
# The characters of a test name: the characters of a writer key of utils/assay/core/report.py, which the test of this
# module holds equal to WRITER_KEY.  A name does not start with '-' or '.'.
NAME_CHARACTERS = frozenset("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")
# The kernel writes no core dump at this soft limit, also when
# kernel.core_pattern names a handler (fs/coredump.c).
NO_CORE_LIMIT_BYTES = 1
# The directory utils.  This module is utils/assay/loop/teststep.py.  It calculates the paths with os.path and not
# with assay.core.paths, because each test imports it.
UTILS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# The registry of the measured rules, utils/registry.txt.
REGISTRY_FILE = os.path.join(UTILS, "registry.txt")


def stop_core_dumps() -> None:
    """Set the soft core limit of this process, and of each process that it starts after the call, to 1 byte.

    The hard limit does not change.  A hard limit of 0 is lower than 1 byte,
    so the call then changes nothing.  A failure of the call changes nothing
    either, because a core dump costs time and does not change a result.
    """
    import resource

    try:
        _, hard = resource.getrlimit(resource.RLIMIT_CORE)
        if hard == resource.RLIM_INFINITY or hard >= NO_CORE_LIMIT_BYTES:
            resource.setrlimit(resource.RLIMIT_CORE, (NO_CORE_LIMIT_BYTES, hard))
    except OSError, ValueError:
        pass


def keeps_cores() -> bool:
    """Tell whether the environment keeps the core dumps of the test, and print a note for a value that is not known.

    Returns:
        True when CRUCIBLE_TEST_CORES is "keep"
    """
    value = os.environ.get(CORES_ENV)
    if value is None or value == CORES_KEEP:
        return value == CORES_KEEP
    print(
        f"loop test-step: {CORES_ENV} is {value!r}, and only {CORES_KEEP!r} keeps the core dumps of the test",
        file=sys.stderr,
    )
    return False


def is_kept(name: str) -> bool:
    """Return True for a variable that the test gets from the environment of the launcher (the environment)."""
    return name in KEPT_NAMES or name.startswith(KEPT_PREFIXES)


def search_path(value: str) -> str:
    """Return each absolute directory of a search path one time, in the same sequence (the environment).

    Complexity: linear in the length of the value.
    """
    directories: list[str] = []
    for item in value.split(os.pathsep):
        if os.path.isabs(item) and item not in directories:
            directories.append(item)
    return os.pathsep.join(directories)


def asan_options(value: str | None) -> str:
    """Return the options of AddressSanitizer of a test: the options of the environment, then ASAN_FIXED_OPTIONS.

    A value that ends with the fixed options stays as it is, so the clean
    environment of a clean environment is the same environment.

    Args:
        value: The value of ASAN_OPTIONS in the environment of the launcher, or None
    """
    if not value:
        return ASAN_FIXED_OPTIONS
    if value == ASAN_FIXED_OPTIONS or value.endswith(":" + ASAN_FIXED_OPTIONS):
        return value
    return f"{value}:{ASAN_FIXED_OPTIONS}"


def canonical_environment(environment: Mapping[str, str]) -> tuple[tuple[str, str], ...]:
    """Return the clean environment of a test from the environment of the launcher, sorted by name (the environment).

    The result holds no CRUCIBLE_TEST_LAUNCHED, because the launcher sets it
    for each test.  Complexity: O(n log n) for n variables.
    """
    kept = {name: value for name, value in environment.items() if is_kept(name) and name not in PASSED_THROUGH}
    if SEARCH_PATH in kept:
        directories = search_path(kept[SEARCH_PATH])
        if directories:
            kept[SEARCH_PATH] = directories
        else:
            del kept[SEARCH_PATH]
    kept.update(FIXED_VALUES)
    kept[ASAN_ENV] = asan_options(kept.get(ASAN_ENV))
    kept[SAFE_PATH_ENV] = "1"
    caches = cache_root.base_root(environment)
    if caches is None:
        kept[NO_BYTECODE_ENV] = "1"
    else:
        kept[PYCACHE_PREFIX_ENV] = os.path.join(caches, cache_root.COMPILED_CACHE)
    return tuple(sorted(kept.items()))


def ledger_row(
    row: str, name: str, ledgers: str | None = None, configuration: str = ""
) -> tuple[str, str, float] | None:
    """Return the place, the reason and the kept value of the ledger row of the kind test that names a test.

    The row of the configuration of the build comes first, then the row of each build (assay.core.meter, the
    configuration of a row).

    Args:
        row: A rule of ROWS
        name: The name of the test
        ledgers: The directory of the ledgers, or None for the directory of CRUCIBLE_TEST_LEDGERS, else of the tree
        configuration: The configuration of the build of the test, or "" for a build with none

    Returns:
        The place of the row (path:line), its reason and its kept value, or None
    """
    directory = ledgers if ledgers is not None else os.environ.get(LEDGERS_ENV)
    ledger = cost_meter.ledger_file(row, directory)
    found, shown, _ = cost_budget.row_of(row, TEST_KIND, cost_meter.ITEM_NAME, ledger, name, configuration)
    return None if found is None else (f"{shown}:{found.line}", found.reason, found.value)


def program_item(program: str, build_dir: str | None) -> str:
    """Return the program of a test relative to its build directory, or the program when the build does not hold it.

    Args:
        program: The program of the test: an absolute path, or a name that PATH resolves
        build_dir: The absolute build directory, or None
    """
    if build_dir is None or not program.startswith(build_dir + os.sep):
        return program
    return os.path.relpath(program, build_dir)


def judge(
    name: str,
    program: str,
    run: cost_meter.Measurement,
    budget: dict[str, float],
    ledgers: str | None = None,
    build_dir: str | None = None,
) -> list[tuple[str, str]]:
    """Compare the measures of one test with the limits of the kind test of its measured rules (the measured rules).

    The witness of step-memory and step-cost judges the planted record of a
    test with this function, and with the ledgers of the copy of a plant
    (assay.guard.engines.buildsys.held).  A test of the directory bench of
    the build has no judge (assay.core.budget, the scope).

    Args:
        name: The name of the test
        program: The program of the test relative to the build directory (program_item())
        run: The measurement of the command, with its accurate instruction count or None
        budget: The limit of the kind test of each rule of ROWS that the registry gives
        ledgers: The directory of the ledgers (ledger_row()), or None
        build_dir: The build directory of the test, or None.  Only a test above a limit reads the configuration of
            the build (ledger_row())

    Returns:
        One (rule, message) for each rule with an error
    """
    findings: list[tuple[str, str]] = []
    if not cost_budget.is_judged(program):
        return findings
    measures = [(cost_budget.STEP_MEMORY, run.peak_gb, "GB", f"took {run.peak_gb:.3f} GB of peak memory")]
    if run.instructions is not None:
        giga = run.instructions / GIGA
        measures.append((cost_budget.STEP_COST, giga, "G", f"ran {giga:.2f} G user instructions"))
    for row, measure, unit, text in measures:
        if row not in budget or measure <= budget[row]:
            continue
        limit = budget[row]
        configuration = (cost_meter.read_configuration(build_dir) or "") if build_dir is not None else ""
        admitted = ledger_row(row, name, ledgers, configuration)
        kept = None if admitted is None else admitted[2]
        above = f"the test {name} {text}, above the limit of the kind test {limit:g} {unit}"
        noise = cost_budget.noise_of(unit)
        found = cost_budget.verdict(measure, limit, kept, noise)
        if admitted is not None and found == cost_budget.RISEN:
            message = (
                f"{above}, and more than the row {admitted[0]} keeps: {admitted[2]:g} {unit} with the noise "
                f"{noise:.0%}.  Make the test smaller.  When the growth is wanted, write the measured value "
                f"into the row with a reason"
            )
        elif found == cost_budget.ERROR:
            message = (
                f"{above}, and no row of the kind test of utils/ledgers/{row}.txt keeps it.  Make the test "
                f"smaller, or split it into tests over disjoint cases"
            )
        else:
            continue
        findings.append((row, message))
    return findings


def package_modules(utils: str) -> list[str]:
    """Return the path of each module of the package assay in the directory `utils`, as a sorted list.

    A directory __pycache__ holds no module.  Complexity: one read of each directory of the package.
    """
    found: list[str] = []
    pending = [os.path.join(utils, PACKAGE)]
    while pending:
        try:
            entries = sorted(os.scandir(pending.pop()), key=lambda entry: entry.name)
        except OSError:
            continue
        for entry in entries:
            if entry.is_dir(follow_symlinks=False) and entry.name != "__pycache__":
                pending.append(entry.path)
            elif entry.name.endswith(".py"):
                found.append(entry.path)
    return sorted(found)


def command_files(command: Sequence[str]) -> list[str]:
    """Return each path that the words of a command name, for the version of the test (the version).

    Complexity: linear in the words, and one walk of the package for a word that names a master.
    """
    paths: list[str] = []
    for word in command:
        paths.append(word)
        _, equals, value = word.partition("=")
        if equals and value:
            paths.append(value)
        script = os.path.normpath(word)
        if script.endswith(MASTERS):
            paths.extend(package_modules(os.path.dirname(os.path.dirname(script))))
    return paths


def has_derived_inputs(command: Sequence[str]) -> bool:
    """Tell if a command runs the master guard with words that `loop test` gives the inputs of (the read set).

    The script is the first word after the options of the interpreter, in its normal form.  The words are a rule
    test, `guard check` or `guard witness`, or a group test, `guard selftest GROUP` (assay.loop.inputs, the tests).
    GROUP names a group as the subcommand selftest reads it: a name with no dot, and a directory of TEST_GROUPS in the
    root of the master.  The test of one module, `guard selftest MODULE`, gets no such inputs.  Complexity: linear in
    the options, and one stat for a group test.
    """
    if not command or not os.path.basename(command[0]).startswith("python"):
        return False
    index = 1
    while index < len(command) and command[index].startswith("-"):
        index += 1
    if index >= len(command) or not os.path.normpath(command[index]).endswith(GUARD_MASTER):
        return False
    words = command[index + 1 :]
    if words[:1] in (["check"], ["witness"]):
        return True
    if words[:1] != ["selftest"] or len(words) < 2 or "." in words[1]:
        return False
    root = os.path.abspath(command[index]).removesuffix(GUARD_MASTER)
    return os.path.isdir(os.path.join(root, TEST_GROUPS, words[1]))


def version_of(words: Sequence[str], files: Iterable[str]) -> str:
    """Return the version of a test: a digest of the words of its command and of its files (the version).

    A path that names no regular file adds nothing.  The digest is the CRC-32 of the text and the CRC-32 of the text
    in reverse.  The two detect a change, and the launcher then pays no import of hashlib.

    Args:
        words: The words of the command of the test
        files: The paths of the files of the test

    Returns:
        16 lowercase hexadecimal digits.  Complexity: one stat of each path, and linear in the length of the words
    """
    import binascii
    import stat

    parts = list(words)
    for path in files:
        try:
            found = os.stat(path)
        except OSError, ValueError:
            continue
        if stat.S_ISREG(found.st_mode):
            parts.append(f"{path}\0{found.st_size}\0{found.st_mtime_ns}\0{found.st_ino}")
    text = "\n".join(parts).encode(errors="surrogateescape")
    return f"{binascii.crc32(text):08x}{binascii.crc32(text[::-1]):08x}"


def report(place: str, findings: list[tuple[str, str]]) -> None:
    """Print each error of judge() in the format of utils/assay/core/report.py.

    That module is imported only when a finding needs it, because each test pays for the import.

    Args:
        place: The path that a finding names
        findings: The findings of judge()
    """
    if not findings:
        return
    from assay.core import report as check_report

    for row, message in findings:
        print(check_report.Finding("error", place, 0, row, message).text(), file=sys.stderr)


def is_test_name(name: str) -> bool:
    """Return True when a text can name a test: a writer key of utils/assay/core/report.py, which is also a file name."""
    return bool(name) and not name.startswith(("-", ".")) and set(name) <= NAME_CHARACTERS


class Options:
    """The options of the command line: each one is None when the command line does not give it."""

    __slots__ = (
        "build_dir",
        "count",
        "cpu_limit",
        "emulator_words",
        "far",
        "heap",
        "name",
        "tmpdir",
        "trace",
        "x86_level",
    )

    def __init__(self) -> None:
        """Start with no option."""
        self.build_dir: str | None = None
        self.count: str | None = None
        self.cpu_limit: str | None = None
        self.name: str | None = None
        self.emulator_words: str | None = None
        self.far: str | None = None
        self.heap: str | None = None
        self.tmpdir: str | None = None
        self.trace: str | None = None
        self.x86_level: str | None = None


def option_field(option: str) -> str:
    """Return the field of Options that holds the value of an option of OPTIONS, such as build_dir for --build-dir."""
    return option.removeprefix("--").replace("-", "_")


def read_options(argv: list[str]) -> tuple[Options, list[str]] | None:
    """Divide the words of the command line into the options and the command.

    Args:
        argv: [OPTION VALUE]... PROGRAM [ARG]...

    Returns:
        The options, and the command.  None when an option has no value, an option comes two times, or no command
        follows the options
    """
    options = Options()
    index = 0
    while index < len(argv) and argv[index] in OPTIONS:
        field = option_field(argv[index])
        if index + 1 >= len(argv) or getattr(options, field) is not None:
            return None
        setattr(options, field, argv[index + 1])
        index += 2
    return (options, argv[index:]) if index < len(argv) else None


def launched(command: list[str]) -> list[str]:
    """Return the command that a test runs behind this launcher, or the command itself when no launcher runs it.

    A test command of the tree is `python3 -S SRC/utils/bin/loop test-step [OPTION VALUE]... PROGRAM [ARG]...`.
    Complexity: linear in the words of the command.
    """
    for index, word in enumerate(command[:-1]):
        if word.endswith(MASTER) and command[index + 1] == SUBCOMMAND:
            read = read_options(command[index + 2 :])
            return read[1] if read is not None else command
    return command


def program_index(options: Options, command: Sequence[str]) -> int | None:
    """Return the index in `command` of the program of the test, after the words of its emulator (the emulator).

    Args:
        options: The options of the launcher
        command: The command after the options

    Returns:
        0 with no --emulator-words.  None when the value of --emulator-words is not a count of words before the
        program
    """
    count = options.emulator_words
    if count is None:
        return 0
    if not (count.isascii() and count.isdigit()) or int(count) >= len(command):
        return None
    return int(count)


def cpu_limit_of(options: Options, is_built: bool) -> int | None:
    """Return the CPU limit of each process of a test in seconds, or None for a test with no limit (the CPU limit of a test).

    Args:
        options: The options of the launcher.  The value of --cpu-limit is a count (is_cpu_limit())
        is_built: True when the program of the test is a file of the build
    """
    if options.cpu_limit is not None:
        return int(options.cpu_limit)
    return None if is_built else TEST_CPU_LIMIT_S


def is_cpu_limit(value: str | None) -> bool:
    """Tell if a value of --cpu-limit is a positive count of seconds, or if the command line gives none."""
    return value is None or (value.isascii() and value.isdigit() and int(value) > 0)


def launched_program(command: list[str]) -> str | None:
    """Return the program of a test command behind this launcher, after the words of an emulator (the emulator).

    A command with no launcher gives its first word.  The result is None for an empty command.  It is None for a
    launcher with no program, or with a value of --emulator-words that is not a count.  Complexity: linear in the
    words.
    """
    for index, word in enumerate(command[:-1]):
        if word.endswith(MASTER) and command[index + 1] == SUBCOMMAND:
            read = read_options(command[index + 2 :])
            if read is None:
                return None
            options, launched_command = read
            place = program_index(options, launched_command)
            return None if place is None else launched_command[place]
    return command[0] if command else None


def read_budget() -> dict[str, float]:
    """Read the limit of the kind test of each rule of the launcher from the registry, or none when it does not read."""
    try:
        limits = cost_meter.budget_rows(os.environ.get(REGISTRY_ENV) or REGISTRY_FILE, ROWS)
    except OSError, ValueError:
        return {}
    return test_limits(limits)


def test_limits(limits: Mapping[str, Mapping[str, float]]) -> dict[str, float]:
    """Return the limit of the kind test of each rule of ROWS, from the limits of each kind (budget_rows())."""
    return {rule: kinds[TEST_KIND] for rule, kinds in limits.items() if rule in ROWS and TEST_KIND in kinds}


def safely[T](action: Callable[[], T], fallback: T) -> T:
    """Return the value of one step of the judge, or the fallback when the step fails.

    A failure to read a ledger, to report a finding or to write the record
    does not change the status of a test (judge_and_record()).
    """
    try:
        return action()
    except BaseException:  # noqa: BLE001
        return fallback


def emulated_run(name: str, emulator: str, run: cost_meter.Measurement) -> cost_meter.Measurement:
    """Return the measurement of a test behind an emulator with no count, and print the reason (the emulator).

    The count of such a run holds the instructions of the emulator, so the judge and the record get no count.  The
    other measures do not change.

    Args:
        name: The name of the test
        emulator: The program of the emulator, the first word of the command
        run: The measurement of the run, with its count or None
    """
    if run.instructions is None:
        return run
    print(
        f"loop test-step: the test {name} ran behind the emulator {os.path.basename(emulator)}, so its "
        f"{run.instructions / GIGA:.2f} G user instructions are instructions of the emulator.  The judge of "
        f"{cost_budget.STEP_COST} reads no count of a test behind an emulator, and the record keeps none",
        file=sys.stderr,
    )
    return cost_meter.Measurement(
        run.exit_code, run.user_s, run.system_s, run.wall_s, run.peak_rss_kb, run.load, run.end, run.cpu_limit_s, None
    )


def with_peak_at_least(run: cost_meter.Measurement, peak_rss_kb: int | None) -> cost_meter.Measurement:
    """Return `run` with the peak memory `peak_rss_kb` when that peak is larger, else `run` (the measured rules).

    Args:
        run: The measurement of the run
        peak_rss_kb: A peak in KB of a process that the run did not start, such as the stored compile of a fixture,
            or None
    """
    if peak_rss_kb is None or peak_rss_kb <= run.peak_rss_kb:
        return run
    return cost_meter.Measurement(
        run.exit_code,
        run.user_s,
        run.system_s,
        run.wall_s,
        peak_rss_kb,
        run.load,
        run.end,
        run.cpu_limit_s,
        run.instructions,
    )


def fixture_peak_kb(build_dir: str | None, name: str, started_ns: int) -> int | None:
    """Return the peak memory in KB of the compile in the fixture record of the test `name`, or None.

    A fixture driver writes the record in its run, after the start of the
    measure at `started_ns`.  The driver writes it after the start of Python
    and after the compile or the lookup of the store, which is much longer
    than one tick of the clock that sets file times (the settle period of
    assay.loop.fixture.store).  A record of an earlier run, a test with no
    fixture record and a record that cannot be read give None.  The cost is
    one stat() for a test with no record.

    Args:
        build_dir: The build directory of the test, or None
        name: The name of the test, which is the name of its fixture
        started_ns: The wall clock in nanoseconds before the start of the test
    """
    if build_dir is None:
        return None
    path = cost_record.fixture_record_file(build_dir, name)
    try:
        if os.stat(path).st_mtime_ns < started_ns:
            return None
    except OSError:
        return None
    from pathlib import Path

    try:
        return cost_record.read_fixture(Path(path)).peak_rss_kb
    except cost_record.RecordError:
        return None


def judge_and_record(
    name: str,
    program: str,
    finding_path: str,
    build_dir: str | None,
    run: cost_meter.Measurement,
    budget: dict[str, float] | None = None,
    emulator: str | None = None,
) -> int:
    """Judge one test, report each finding, write its record, and return the status that the test ends with.

    `loop test-step` and `loop fixture` call this function.  The two then
    give the same record and the same verdict.  A failure to read the
    registry, to report or to write the record does not change the status.

    Args:
        name: The name of the test
        program: The program of the test, for the record
        finding_path: The path that a finding names
        build_dir: The build directory, or None for no record
        run: The measurement of the test, with its status
        budget: The limit of each rule, or None to read them from the registry (read_budget())
        emulator: The program of the emulator in front of the program of the test, or None for a run with no
            emulator (the emulator)

    Returns:
        The status of the test, or 1 when the judge rejects a test with the status 0
    """
    if emulator is not None:
        run = emulated_run(name, emulator, run)
    status = run.exit_code
    result = "passed" if status == 0 else "failed"
    thresholds = read_budget() if budget is None else budget
    no_findings: list[tuple[str, str]] = []
    item = program_item(program, build_dir)
    findings = safely(lambda: judge(name, item, run, thresholds, build_dir=build_dir), no_findings)
    if status == 0 and findings:
        status, result = 1, "rejected"
    safely(lambda: report(finding_path, findings), None)
    if build_dir is not None:
        record_path = cost_record.test_record_file(build_dir, name)
        counts = () if run.instructions is None else ((cost_record.TEST_COUNT_KEY, run.instructions),)
        record = cost_record.TestRecord(name, result, program, run.exit_code, cost_record.measured(run, counts))
        safely(lambda: cost_record.write(record_path, record), None)
    return status


def traced_run(
    build_dir: str, name: str, command: Sequence[str], version: str, clean: Iterable[tuple[str, str]], is_far: bool
) -> Plan | None:
    """Return the plan of a traced run of a test, or None when its read set is current (the read set).

    With `is_far`, the launcher runs on the far host of the farm, and the trace lets no test change the tree
    (assay.loop.far_guard).

    Args:
        build_dir: The build directory of the test
        name: The name of the test
        command: The command of the test
        version: The version of the run (the version)
        clean: The clean environment of the test
    """
    from assay.loop import readset

    words = [version, *(f"{key}={value}" for key, value in clean)]
    return readset.plan(build_dir, name, command, version_of(words, ()), is_far)


def far_words(
    build_dir: str, name: str, program: str, command: Sequence[str], plan: Plan | None, has_level: bool = False
) -> Head | None:
    """Return the words of a test for the farm, or None for a test that must run here (the second host).

    The far host needs the program and each file of the tree that the last run read.  It has each file of the source
    folders, but only some files of a build.  So a test that lists a different folder of the tree runs here.  A test
    whose last run opened its program, gave no pass or gave no settled read set runs here too, because the farm would
    take no pass of it.  The first run of a test is here, because nobody knows its files yet.

    The program of a script test, such as Python, is no file of the build.  The farm then gets no program, and the
    state of the test is a digest of the files of the tree that it read.

    With a plan, the test has no current read set, and the farm writes the one of the far run with the version of the
    plan.  With `has_level`, the launcher there reads the level of its host through the probe of the build, so the far
    host needs that file too.
    """
    import resource

    from assay.core import x86level
    from assay.loop import farm, readset

    root = str(Path(__file__).resolve().parents[3]) + os.sep
    record, reads = cost_record.test_record_file(build_dir, name), readset.read_set_file(build_dir, name)
    earlier = readset.read(reads)
    is_whole = earlier is not None and earlier.status == 0 and earlier.is_settled
    is_built = program.startswith(os.path.abspath(build_dir) + os.sep)
    if earlier is None or not is_whole or (is_built and program in readset.opened_files(earlier.entries)):
        return None
    inside = [part for part in earlier.key_parts() if (part.path + os.sep).startswith(root)]
    if any(part.kind == readset.LIST and not farm.is_source_folder(root, part.path) for part in inside):
        return None
    files = [part.path for part in inside if part.end.startswith(readset.FILE_SIGNATURE) and os.path.isfile(part.path)]
    files = [path for path in files if not farm.is_host_file(path)]
    if has_level:
        files.append(x86level.probe_file(build_dir))
    state = farm.signature(os.lstat(program)) if is_built else version_of([part.end + part.path for part in inside], ())
    return {
        "outputs": [record, reads],
        "open_files": resource.getrlimit(resource.RLIMIT_NOFILE)[0],
        "program": program if is_built else "",
        "build_dir": os.path.abspath(build_dir),
        "state": state,
        "needs": sorted({*files} - {program}),
        "reads_version": "" if plan is None else plan.version,
        "reads_command": list(command),
    }


def limit_line(name: str, run: cost_meter.Measurement) -> str | None:
    """Return the line of a failed test that the CPU limit of its processes can have stopped, or None (the CPU limit).

    The CPU time of a measurement is the sum of each process of the test, and the limit is of each process.  So a test
    that starts many compilers comes to the limit with no process that the kernel stopped, and the line says only that
    the limit can have stopped one.

    Args:
        name: The name of the test
        run: The measurement of the test
    """
    if not run.reached_cpu_limit:
        return None
    return (
        f"loop test-step: the test {name} failed after {run.cpu_s:.0f} s of CPU time in all of its processes together.  "
        f"Each process has a limit of {run.cpu_limit_s} s, so the limit can have stopped one of them (the CPU limit of a "
        f"test)"
    )


def level_verdict(level_text: str, build_dir: str | None, name: str) -> int | None:
    """Return the exit of a test whose host is below its need, or None when the test runs (the level).

    The subcommand imports assay.core.x86level only for a test with --x86-level, because each test pays the import of
    this module.

    Args:
        level_text: The value of --x86-level
        build_dir: The absolute build directory, which holds the level probe, or None
        name: The name of the test

    Returns:
        The skip code of assay.core.x86level for a host below the need, 1 when the level of the host cannot be read,
        2 for a value that is no list of levels, and None when the test runs
    """
    from assay.core import x86level

    try:
        need = x86level.parse_need(level_text)
    except x86level.LevelError as problem:
        print(f"loop test-step: --x86-level: {problem}.  {USAGE}", file=sys.stderr)
        return 2
    if need <= 1 or not x86level.is_x86_64():
        return None
    if build_dir is None:
        print(
            f"loop test-step: the test {name} needs the x86-64 level v{need}, and the launcher has no build "
            f"directory with the level probe.  Give it --build-dir",
            file=sys.stderr,
        )
        return 1
    try:
        host = x86level.host_level(build_dir)
    except x86level.LevelError as problem:
        print(f"loop test-step: the level of the host cannot be read for the test {name}: {problem}", file=sys.stderr)
        return 1
    text = x86level.refusal(need, host, os.environ.get(x86level.REQUEST_VARIABLE, ""), f"the test {name}")
    if text is None:
        return None
    print(f"loop test-step: {text}", file=sys.stderr)
    return x86level.SKIP_CODE


def host_profiles_of(build_dir: str | None, name: str, stack: contextlib.ExitStack) -> str:
    """Return the empty directory of the host profiles of one launch of a test (the host profiles of a test).

    Each launch owns its directory, so two launches of one test at the same time never remove the directory of the
    other.  The stack removes the directory at the end of the launch, and the next launch sweeps the directory of a
    launch that a signal ended (assay.core.scratch).

    Args:
        build_dir: The absolute build directory of the test, or None
        name: The name of the test, a word with no separator of a path
        stack: The stack of the launch, which removes its directory at its end

    Returns:
        BUILD/test-host-profiles/crucible-test-PID-NAMESPACE-RANDOM/NAME, or the same directory NAME in an owned
        directory of the temporary directory of the launcher for a test with no build directory
    """
    root = None
    if build_dir is not None:
        root = Path(build_dir) / HOST_PROFILES_DIR
        root.mkdir(parents=True, exist_ok=True)
    owned = stack.enter_context(scratch.owned_directory(scratch.TEST_LABEL, root))
    directory = owned / name
    directory.mkdir()
    return str(directory)


def is_built_elf(program: str, build_dir: str | None) -> bool:
    """Return True when program is an ELF file beneath build_dir, a program that the build made (the reserved arguments).

    A file that does not read is no ELF file.
    """
    if build_dir is None or not program.startswith(build_dir + os.sep):
        return False
    try:
        with open(program, "rb") as file:
            return file.read(len(ELF_MAGIC)) == ELF_MAGIC
    except OSError:
        return False


def reserved_arguments(program: str, build_dir: str | None, temporary: str | None, heap_pad: str | None) -> list[str]:
    """Return the reserved arguments that the launcher puts at the end of the command of a test (the reserved arguments).

    A program that the build made gets the temporary directory of its run, when the run has one, and the heap pad of
    the runner of repetitions, when the launcher has one.  Each other program gets none.  The argument door of the base
    checks each value, so the launcher gives each value with no change.
    """
    if not is_built_elf(program, build_dir):
        return []
    words = []
    if temporary:
        words.append(TEMPORARY_DIRECTORY_ARGUMENT + temporary)
    if heap_pad:
        words.append(HEAP_PAD_ARGUMENT + heap_pad)
    return words


def main(argv: list[str]) -> int:
    """Run the test of the command line, and end as it ended.

    Args:
        argv: [--build-dir BUILD] [--count never] [--cpu-limit SECONDS] [--name NAME] [--emulator-words N] [--far never]
            [--heap kept] [--tmpdir keep] [--trace never] [--x86-level LEVELS] [EMULATOR...] PROGRAM [ARG]...

    Returns:
        2 on a usage error.  Else the function ends the process as the test ended
    """
    parsed = read_options(argv)
    program_at = None if parsed is None else program_index(*parsed)
    program_word = "" if parsed is None or program_at is None else parsed[1][program_at]
    name = "" if parsed is None else parsed[0].name or os.path.basename(program_word)
    given = {} if parsed is None else {option: getattr(parsed[0], option_field(option)) for option in ONLY_VALUES}
    wrong = next((option for option, value in given.items() if value not in (None, ONLY_VALUES[option])), "")
    # The condition stays in the if, so the checker of the types reads parsed and program_at as set after it.
    if parsed is None or program_at is None or not is_test_name(name) or wrong or not is_cpu_limit(parsed[0].cpu_limit):
        if parsed is None:
            problem = ""
        elif not is_cpu_limit(parsed[0].cpu_limit):
            problem = f"--cpu-limit {parsed[0].cpu_limit!r} is not a positive count of seconds.  "
        elif program_at is None:
            problem = (
                f"--emulator-words {parsed[0].emulator_words!r} is not a count of the words of the emulator "
                f"before the program.  "
            )
        elif wrong:
            problem = f"{wrong} takes the value {ONLY_VALUES[wrong]}, and it got {given[wrong]!r}.  "
        else:
            problem = (
                f"the test name {name!r} is not a word of letters, digits, '_', '.' and '-' that starts with a "
                f"letter, a digit or '_'.  "
            )
        print(f"loop test-step: {problem}{USAGE}", file=sys.stderr)
        return 2
    options, command = parsed
    # The program of the test is the word after its emulator (the emulator).  The full command runs.
    program = os.path.abspath(program_word) if os.sep in program_word else program_word
    build_dir = options.build_dir
    if build_dir is None and os.path.isabs(program):
        build_dir = cost_meter.build_dir_of(program)
    if build_dir is not None:
        build_dir = os.path.abspath(build_dir)
    if options.x86_level is not None:
        verdict = level_verdict(options.x86_level, build_dir, name)
        if verdict is not None:
            return verdict
    is_built = build_dir is not None and program.startswith(build_dir + os.sep)
    place = program if is_built or build_dir is None else cost_record.test_record_file(build_dir, name)
    # The launcher reads the registry before the test runs.  The parse then frees its memory before the start of the
    # test, and the start uses that memory again, with fewer page faults.
    budget = read_budget()
    # The version names the files as they are when the test starts.
    version = safely(lambda: version_of(command, command_files(command)), "")
    if not keeps_cores():
        stop_core_dumps()
    # The launcher puts the clean environment and the variable in its own environment, which the test gets.  A copy of
    # the environment for the child costs more.
    clean = canonical_environment(os.environ)
    makeflags = os.environ.get(cost_meter.MAKEFLAGS_ENV)
    handed = {variable: os.environ[variable] for variable in HANDED_NAMES if os.environ.get(variable)}
    heap_pad = os.environ.get(HEAP_PAD_ENV)
    farm_socket = os.environ.get(cost_meter.FARM_ENV)
    is_far = cost_meter.FAR_TREE_ENV in os.environ
    os.environ.clear()
    os.environ.update(clean)
    os.environ[LAUNCHED_ENV] = name
    if options.heap == HEAP_KEPT:
        os.environ[cost_meter.TUNABLES_ENV] = KEPT_HEAP
    if makeflags:
        os.environ[cost_meter.TEST_JOBSERVER_ENV] = makeflags
    os.environ.update(handed)
    traced_dir = None if options.trace == TRACE_NEVER or has_derived_inputs(command) else build_dir
    plan = None
    if traced_dir is not None:
        plan = safely(lambda: traced_run(traced_dir, name, command, version, clean, is_far), None)
    is_kept_tmpdir = options.tmpdir == TMPDIR_KEEP
    # The farm counts a test of this host until its launcher ends, so the launcher holds the place to its own end.
    held = contextlib.ExitStack()
    stays_here = is_kept_tmpdir or heap_pad or handed or options.far == FAR_NEVER
    if farm_socket and program_at == 0 and traced_dir and not stays_here:

        def ask_farm() -> Reply | None:
            """Ask the farm for the host of the test, and return the reply of the far host or None for a run here."""
            from assay.loop import farm

            words = far_words(traced_dir, name, program, command, plan, options.x86_level is not None)
            if words is None:
                return None
            launcher = [sys.executable, "-S", os.path.abspath(sys.argv[0]), SUBCOMMAND, *argv]
            environment = {**dict(clean), cost_meter.FARM_ENV: farm_socket}
            return held.enter_context(farm.placed(launcher, os.getcwd(), environment, None, test=words)).reply

        reply = safely(ask_farm, None)
        if reply is not None:
            sys.stdout.buffer.write(reply.out)
            sys.stderr.buffer.write(reply.err)
            cost_meter.end_like(reply.exit_code)
    if plan is not None:
        os.environ[TRACED_ENV] = "1"
    cpu_limit_s = cpu_limit_of(options, is_built)
    started_ns = time.time_ns()
    # The test gets a temporary directory of its own as TMPDIR, and the launcher removes its tree after the test, so a
    # test that a signal or the timeout ended leaves nothing.  A launcher that a signal ended leaves its directory, and
    # the next launcher sweeps it (assay.core.scratch).  With --tmpdir keep, the TMPDIR of the property of the test stays
    # (the scratch of a test).
    # The test also gets an empty directory of host profiles of its own (the host profiles of a test).
    with contextlib.ExitStack() as stack:
        if not is_kept_tmpdir:
            os.environ[TMPDIR_ENV] = str(stack.enter_context(scratch.owned_directory(scratch.TEST_LABEL)))
        profiles = os.environ[HOST_PROFILES_ENV] = host_profiles_of(build_dir, name, stack)
        if plan is not None:
            # Only this launch has the folder, so a file in it is a fact of the run, as a file of the TMPDIR is.
            plan.tracer.roots += (os.path.realpath(profiles),)
        reserved = reserved_arguments(program, build_dir, os.environ.get(TMPDIR_ENV), heap_pad)
        if options.heap == HEAP_KEPT:
            scratch.sweep_registrations()
        try:
            run = cost_meter.measure(
                [*command, *reserved],
                cpu_limit_s=cpu_limit_s,
                count_instructions=options.count != COUNT_NEVER,
                supervisor=None if plan is None else plan.tracer,
            )
        except OSError as error:
            print(f"loop test-step: the test {command[0]} cannot start: {error}", file=sys.stderr)
            sys.exit(127)
    if plan is not None:
        safely(lambda: plan.save(run.exit_code), None)
    run = with_peak_at_least(run, fixture_peak_kb(build_dir, name, started_ns))
    said = limit_line(name, run)
    if said is not None:
        print(said, file=sys.stderr)
    emulator = command[0] if program_at > 0 else None
    status = judge_and_record(name, program, place, build_dir, run, budget, emulator)
    stop_core_dumps()
    cost_meter.end_like(status)
    return status
