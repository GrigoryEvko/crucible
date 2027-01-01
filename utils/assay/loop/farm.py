"""farm — run single compiles and tests on this host or on a second host: the rules, one compile, and the far host.

usage: loop farm --tree TREE --socket SOCKET --lock LOCK [--host HOST] [--builds BUILDS]  (assay.loop.farm_near)
       python3 farm.py far TREE LOCK    (on the far host, the far process)
       python3 -S farm.py one TREE      (on the far host, one compile)
       python3 -S farm.py changes TREE SCOPE    (on the far host, the changed files of one build)

The farm moves one compile or one test at a time.  The build and its rules stay on the near host.  Each compile of
the build asks the near process of the farm for a place through a socket.  The answer is "here", or the far host runs
the same command in the same directory, and the near process writes the output files of the command into the build.
With no far host, each compile gets its place here.

Equal hosts
    The far host has the tree of the near host at the same path, the same compilers at the same paths and the same
    system headers.  So the command gives the same bytes on each host.  The far process compares a digest of the
    system headers (HEADERS) with that of the near process.  The near process also sends the digest of each program
    of the compiler before the first compile that uses it (compiler_paths()), and the digest of the library that the
    environment of a compile preloads, such as its allocator.  When a digest is different, the far host gets no
    compile.

Code pages
    Before its first compile with a compiler, each host puts the cached pages of the programs of that compiler into
    huge pages (hold_compiler()).  All compiles share these pages.  cc1plus has 30 MB of code, and with small pages it
    fills the TLB of its core many times.  On 2026-12-27, 290 compiles at a time then took 2 % less time, and one
    compile alone took 2 to 3.5 % less CPU time.

Equal inputs
    The near process holds the size and the change times of each file that it sent (Inputs.sent), and the number of
    the message that held it (Inputs.sent_at).  These rules keep a result of the far host from an old input:
      * The first compile of a build directory, and a compile with no dependency file, wait for a scan of the inputs
        that starts after the compile asks.  The start of a session also scans each build directory of the last
        session, so most inputs go over early.  But the gate puts the change into its tree after that start.  Only the
        scan of the first compile finds a new header that hides an older one of the same name, because the dependency
        file of a compile without it names just the older one.  No step of a build writes a header, so no such file
        comes later.
      * No dependency file names the plugin and its rows.  A compile that finds a new file at the top of the plugin
        folder of its build waits for such a scan too.  Each refresh of the rows writes a stamp there.
      * A compile that gives a dependency file (-MF) is taken only when each file of that list below the tree still
        has the state that the near process sent, and when that file went over before the compile.  The same holds for
        each file that an option of the plugin names, which no dependency file has (plugin_files()).
      * Each include folder outside the tree is compared one time, as the compiler is.  A compile that reads a
        different file outside the tree runs again here.
      * A compile with an error runs again here, but a compile that must fail, such as a fixture, does not.  The
        compiler writes its dependency file also after an error, so the rule above holds for it.  After a fatal error,
        such as a missing file, the compiler writes none, and the compile runs again here.
    So a missing file on the far host costs time, and it gives no wrong verdict.

    Between two sessions, the near host keeps the state of each sent file with a token, and the far host keeps the
    token (TOKEN_FILE).  A session removes both at its start and writes both at its end.  When the tokens are equal,
    only a changed file goes over again.  After a session that did not end well, each input goes over again, and the
    far host removes each other input file of its tree (Near.leftovers()).  Else an include of such a rest would work
    only there.  The function removes only files that a scan reads, so a build directory keeps its objects.
    A scan holds the state of a file before the message with that file goes out.  So the end of a session waits for the
    scan, and it keeps the states only when each message went out.  A file that does not read ends the use of the far
    host, because the states would name a file that the far host does not have.

    The far host can use its tree for work of its own.  It has the same work directory, so its own gate has its warm
    tree at the same path.  Two rules keep a file of such a use out of each compile:
      * The far process holds a share of the lock file of the tree, and a gate there holds all of it (take_lock()).
        While a gate runs there, each compile of this session runs here.  A gate there waits for the end of a session.
      * The token stands with the state of each file that the far host stored.  At the start of a session, a file with a
        different state goes over again, and the far host removes each input that no session stored (taken_token()).

    A compile of an ended session would write its object into the build of the next one, and an old far process could
    write an old input.  So the far process ends each other process of its tree at its start, and each compile of its
    own at its end (end_marked()).  The variables FAR_ENV and SESSION_ENV mark these processes.  A process of a test can
    clear its environment, so the far process also ends each process below it at its end (end_children()).

    A far process can also end with no end of its own, such as after a signal.  Each compile holds the share of the
    lock too, so a gate there still waits for the last one.  A near host that stops, and a line that drops each byte,
    give no end of the connection.  The near process asks for the load each second (assay.loop.balance), so the far
    process ends itself after SILENT_S with no message.

Tests
    The farm also moves a test, which is a program of the build or a script.  The launcher of the test
    (assay.loop.teststep) asks for a place, and the far host runs the same launcher with the same words on its tree.
    These rules hold for a far test:
      * The desk picks the host with less work at once, and no test waits for a place (Desk.takes_test()).
      * Before the test, the near process sends its program and each other file of the tree that its last run read
        (Near.send_file()).  The program goes over with no debug information (lean_bytes()).  On 2026-12-26, that took
        the 3,247 programs of the gate from 36.9 GB to 3.8 GB.  The kernel maps no debug information, so the run is the
        same as long as no process opens the program.  A test that opens its program, or a lean program of a different
        test, runs here (readset.opened_files()).
      * The far launcher traces the test and gives the list of the files that it read (assay.loop.readset).  The near
        process takes a pass only when each file of the list has the same content on the two hosts, and when a file
        that is not there is on neither of them (Near.same_reads()).  It then writes that list with the states of the
        files here, so the next run of the test here has a correct key.
      * The list also holds each path that the test only asked for, with a stat or an access.  Its type and its length
        must be the same on the two hosts.  The times of a file are different there, and the list does not tell them.
        So a test that compares the times of the files of a build must have --far never.
      * Each host writes two kinds of files of a build for itself: the level of its processor with its boot id, and the
        host profiles of one launch.  They do not go over, and the hosts do not compare them (is_host_file()).  The two
        hosts have equal processors, so their levels are equal.
      * The far tree has each file of the source folders, and only some files of a build.  So a test that lists a folder
        of a build, or the top of the tree, runs here (is_source_folder()).
      * No test changes the tree there: the launcher refuses such a call, and the test runs here (assay.loop.far_guard).
        So a file that a test makes is always on this host, where the next test looks for it.  A test can pass the
        launcher on purpose.  So the far process also compares each file of the list with the state in which a message
        put it there (changed_input()).  After a difference, the test runs here, and the file goes over again.
      * A file outside the tree is compared by its digest, one time for each pair of its states on the two hosts.  The
        near process keeps the equal pairs for the next sessions (Inputs.equal).  The libraries of PyTorch have 6 GB,
        and a digest of them for each round would take longer than their tests.
      * The test has the limit of open files that its launcher here has.
      * A tree in a runtime root, such as /tmp, moves no test, because a list does not tell the state of such a path.
      * Each other end, such as an error, a skip or a test with no list, makes the test run again here.  So each red
        test is a red test of the near host, with its whole program.  Both runs count as time of the test, so such a
        test then stays here until its program changes, or for a script a file of the tree that it read
        (Inputs.kept).  The launcher also keeps a test here whose last
        run gave no pass or no list (far_words() of assay.loop.teststep), and a test whose registration says so with
        --far never, such as a test with a limit of some seconds, or one that starts many short processes (NEAR of
        cmake/TestLauncher.cmake).
      * When the launcher of a test here ends, for example at the limit of ctest, the far process ends the test there.
    A build makes many programs again, and a test waits only a short time for its files (PREPARE_S of farm_near).  So
    the near process sends each program of a test soon after its link, while the builds still run (Near.send_early()).
    `loop test` also tells the end of its build to the near process before it plans the tests (announce_build()).  The
    near process then sends the inputs of that build, and each changed file that a test there read before.  On
    2026-12-28, with that last send alone, 2,887 tests of a round with 12,853 compiles found no program there, and
    they ran here.

    The first run of a test is here, because nobody knows its files yet.  The far host lacks a file that a new version
    of the test reads for the first time.  The list then has that file as missing, and the test runs again here.

Inputs of many compiles
    A compile reads about 500 files, and the compiles of a build read mostly the same ones.  So one check reads the
    state of each input of all compiles that ended before it (Rounds, Inputs.newest()).  On 2026-12-26, with one check
    for each compile, the near process used one full CPU, and more than half of the far host stayed idle.

Places
    The desk of the near process gives each compile its place, by the memory and the time that the compile had the last
    time (assay.loop.desk).  When the connection ends, each compile that runs there runs again here, and each later
    one runs here.

    When the near process itself ends, more than 1,000 compiles can wait for it, and none of them gets a place.  Each
    one then takes one of a few lock files beside the socket before it runs (alone_place()).

    A commit can change this module, and the near process then has the module of main.  A compile with a different text
    of the module (version()) gets its place on this host, because the two can give a different meaning to a message.

Priority
    The desk gives each compile its nice value (assay.loop.desk), and the compile runs with it on each host.  The value
    belongs to the calling thread and its children, and it stays.  A caller that has a larger value keeps its own.
    A test keeps its priority for each answer, because a test can read it.  A near process with an earlier text of this
    module takes a test for a compile, and it gives a nice value.

Load
    The slot pool of the near host gives a build more slots only while few tasks of the host can run (assay.loop.heavy).
    The desk bounds the compiles by itself, and most of them have a low priority.  So the near process writes the count
    of the compiles on its host to a file each LOAD_S, and other_tasks() takes them off the load.  On 2026-12-26, the
    tests of a round got few slots while the compiles filled the host, and 5,920 stored fixtures took 110 s.

    The far host has a slot pool of its own, and the builds and the tests of other work trees run in it.  The jobs of
    the farm take no slot there.  So while a job of the session runs there, the far process holds the marker of a
    hungry lease of the gate in that pool (GateMark).  Each other lease of the far host then uses only the quiet part of
    it, as beside a gate on its own host (the priority of the gate of assay.loop.heavy).  The marker goes MARK_REST_S after
    the last job.  The kernel frees the lock of the marker when the far process ends, also after a signal, and a
    marker with no lock counts for nobody.  So no end of a session leaves a marker that stops the other work.

Balance
    The near process samples the load of each host each second (host_load()), also when no compile runs.  The samples
    go to a file, and the last line of the session gives their sums: the idle time of each host, and the CPU seconds
    that one host was idle while work of the other one waited (assay.loop.balance).

Slots
    Each compile of a build holds one slot of the slot pool of the near host (assay.loop.heavy).  While the compile
    waits for a place, and while the far host runs it, the compile keeps its slot and marks it as lent (lent_slot()).
    The pool then gives the build one more slot, so the build starts one more compile, and the memory budget of the
    pool counts only the work of the near host.

Messages
    A message is a head of eight bytes with two lengths, a JSON object and a body of bytes.  The near process starts
    the far process through one ssh connection, sends it the text of this module, and speaks with it through the
    standard streams.  The messages keep their order, so a compile sees each file that the near process sent before
    it.  The far host runs the text that it got and not the module of its tree, so the two processes always have one
    version.  A start file of the shell there can write a line before the first message.  Its first bytes then read as
    two lengths above the bounds of a message, and this error ends the use of the far host (lengths()).

Imports
    This module imports only the standard library at its top, because its text runs on the far host before the tree is
    there.  The far process then takes the meter of the compiles and the marker of a lease from the tree.

    Each compile that waits for its place imports this module too (placed()).  So the top has only the imports that
    such a compile needs, and each other function imports its modules itself.  On 2026-12-26, a waiting compile held
    14.4 MB with each import at the top, and 1,300 of them held the memory of 30 compilers.
"""

import contextlib
import functools
import json
import marshal
import os
import socket
import struct
import sys
import time

TYPE_CHECKING = False
if TYPE_CHECKING:
    import subprocess
    from collections.abc import Callable, Iterable, Iterator, Mapping, Sequence
    from typing import IO, Any

    from assay.loop import heavy

# The JSON object of a message.  Its values have the types of JSON, and each reader gives a value its type.
type Head = dict[str, Any]
# The state of a file, which changes with each write of the file (signature()).
type State = tuple[int, int, int, int]

HEAD = struct.Struct("!II")
# The most bytes of the JSON object and of the body of one message.
MOST_TEXT_BYTES = 64 << 20
MOST_BODY_BYTES = 1 << 30
# The variable that names the socket of the near process for each compile of the build.
SOCKET_ENV = "CRUCIBLE_FARM"
# The variable that names the tree for the far process and each of its compiles, and the one that names the number of
# the far process for each of its compiles.
FAR_ENV = "CRUCIBLE_FARM_TREE"
SESSION_ENV = "CRUCIBLE_FARM_SESSION"
# The CPUs of this host for each compile that runs with no near process, and the seconds between two looks at the lock
# files of these compiles (the places).
CPUS_PER_ALONE = 8
ALONE_S = 0.25
ALONE_SUFFIX = ".alone"
# The names of the values of a Measurement of the meter that a far compile gives.
COST_NAMES = ("user_s", "system_s", "wall_s", "peak_rss_kb", "load", "end", "cpu_limit_s", "instructions")
# The directory of the system headers that the two hosts compare.
HEADERS = "/usr/include"
# The bytes of a huge page, and the advice of madvise(2) that puts the cached pages of a file into huge pages (Linux 6.1).
HUGE_PAGE_BYTES = 2 << 20
MADV_COLLAPSE = 25
# The directories of a tree that hold sources, and the files at its top.
SOURCES = ("include", "src", "test", "bench", "fuzz", "examples", "vessel", "cmake", "utils")
# A build directory of a tree starts with this name.  Of its files, the inputs are those below INPUT_FOLDERS and those
# with a suffix of INPUT_SUFFIXES.
BUILD_MARK = "build"
PLUGIN_FOLDER = "quarantine"
INPUT_FOLDERS = (PLUGIN_FOLDER, "layer-roots")
# The folder of a build with the reports of its parses, which no compile reads.
REPORT_FOLDER = os.path.join(PLUGIN_FOLDER, "syntax")
INPUT_SUFFIXES = (".h", ".hpp", ".inc", ".def", ".cpp", ".cc", ".c", ".ipp", ".bpf.o")
# The file of a build with the level of its host (assay.core.x86level), and the folder of a build with the host profiles
# of each launch (assay.loop.teststep).
LEVEL_FILE = "x86-host-level.txt"
HOST_PROFILES_FOLDER = "test-host-profiles"
SKIPPED_FOLDERS = frozenset({"__pycache__", ".git", ".cmake", "affected-tests", "Testing", "metrics"})
# The bytes of the files of one message.  A larger set goes in some messages.
FILES_PER_MESSAGE_BYTES = 32 << 20
# The threads that write the files of one message on the far host (store_files()).
STORE_THREADS = 8
# The words of a command before the name of an output file.
OUTPUT_WORDS = ("-o", "-MF")
# The word of a compile that writes no object.
SYNTAX_WORD = "-fsyntax-only"
SARIF_WORD = "sarif:file="
# The word of a parse before the folder of its plugin report.  The plugin picks the name of the report file there, with
# this suffix.
REPORT_WORD = "-fplugin-arg-crucible_quarantine-out="
REPORT_SUFFIX = ".quarantine"
# The start of each word that gives an option to a plugin.
PLUGIN_WORD = "-fplugin-arg-"
# The words of a command before the name of an include folder, and the lines around the list of a compiler for its own.
INCLUDE_WORDS = ("-I", "-isystem", "-iquote", "-idirafter")
SEARCH_START, SEARCH_END = "#include <...> search starts here:", "End of search list."
# The message number of a changed file that no message holds yet.
PENDING = sys.maxsize
# The answers to a compile that lends its slot: it waits for a place, or the far host runs it (the slots).
WAIT, FAR = "wait", "far"
LENDING = (WAIT, FAR)
# The kinds of a job, the message that a build ended (announce_build()), and the first bytes of a program.
COMPILE, TEST = "compile", "test"
BUILT = "built"
# The most seconds that announce_build() waits for the near process to take the message.
ANNOUNCE_S = 1.0
ELF_MAGIC = b"\x7fELF"
# The most seconds that a far process waits for the end of its children (end_children()).
CHILDREN_S = 30.0
# The most equal files outside the tree that a session keeps for the next one (Inputs.equal).
MOST_EQUAL = 50_000
# The name of the reason in the message of a far process that serves nobody.  The near process can ask some questions at
# the same time, so this message answers none of them.
CLOSED = "closed"
# The file of the far tree that holds the token of the last session (the inputs between two sessions).
TOKEN_FILE = ".crucible-farm-token"
# The end of the path of this module on the far host, after the path of the tree.  Each session replaces the file.
FAR_SUFFIX = ".farm.py"
# The seconds with no message after which the far process ends itself (the equal inputs).  The near process waits less
# than this for an answer, and it sends a message each second.
SILENT_S = 180
# The seconds with no job after which the far process gives the marker in the slot pool of its host back (the load).
MARK_REST_S = 10.0


class FarmError(Exception):
    """The farm cannot start or cannot go on.  The message tells the cause."""


# ── Messages ───────────────────────────────────────────────────────


def encoded(head: Head, body: bytes = b"") -> bytes:
    """Return the bytes of one message (the messages)."""
    text = json.dumps(head).encode()
    return HEAD.pack(len(text), len(body)) + text + body


def read_exactly(stream: IO[bytes], count: int) -> bytes:
    """Read `count` bytes of a blocking stream, or raise EOFError when the stream ends before them."""
    parts: list[bytes] = []
    while count:
        part = stream.read(min(count, 1 << 20))
        if not part:
            raise EOFError("the connection of the farm ended")
        parts.append(part)
        count -= len(part)
    return b"".join(parts)


def lengths(head: bytes) -> tuple[int, int]:
    """Return the two lengths of a message from its first bytes.

    Raises:
        ValueError: If a length is above its bound, so the bytes are no start of a message
    """
    text, body = HEAD.unpack(head)
    if text > MOST_TEXT_BYTES or body > MOST_BODY_BYTES:
        raise ValueError(f"the bytes {head!r} do not start a message of the farm")
    return text, body


def read_message(stream: IO[bytes]) -> tuple[Head, bytes]:
    """Read one message of a blocking stream."""
    text, body = lengths(read_exactly(stream, HEAD.size))
    return json.loads(read_exactly(stream, text)), read_exactly(stream, body)


def version() -> str:
    """Return a short name of the text of this module, which gives each message its meaning (the places)."""
    import zlib

    text = read_file(__file__)
    return f"{len(text)}-{zlib.crc32(text):08x}"


# ── Inputs ─────────────────────────────────────────────────────────


def read_file(path: str) -> bytes:
    """Return the bytes of a file."""
    with open(path, "rb") as handle:
        return handle.read()


def tree_digest(top: str) -> str:
    """Return a digest of the paths, the sizes and the change times of the files below a directory.

    Complexity: one stat of each file.
    """
    import hashlib

    lines: list[str] = []
    for folder, folders, files in os.walk(top):
        folders.sort()
        for name in files:
            path = os.path.join(folder, name)
            with contextlib.suppress(OSError):
                state = os.stat(path)
                lines.append(f"{path} {state.st_size} {state.st_mtime_ns}\n")
    return hashlib.sha256("".join(sorted(lines)).encode()).hexdigest()


def file_digest(path: str) -> str:
    """Return the digest of the bytes of a file, or "" when the file does not read."""
    import hashlib

    try:
        with open(path, "rb") as handle:
            return hashlib.file_digest(handle, "sha256").hexdigest()
    except OSError:
        return ""


def path_digest(path: str) -> str:
    """Return the digest of a file or of a directory."""
    return tree_digest(path) if os.path.isdir(path) else file_digest(path)


def is_header(path: str) -> bool:
    """Tell if a path is HEADERS or below it, so the start of the session compared it."""
    return path == HEADERS or path.startswith(HEADERS + os.sep)


def compiler_paths(driver: str) -> list[str]:
    """Return the paths of a compiler that decide its objects: its programs and its own include folders.

    The programs are the driver, cc1plus, cc1 and as.  The driver gives the include folders with -v.
    """
    import subprocess

    words = [driver, "-E", "-v", "-x", "c++", os.devnull]
    with contextlib.suppress(OSError, subprocess.SubprocessError):
        listed = subprocess.run(words, capture_output=True, text=True, timeout=30, check=False).stderr
        folders = listed.partition(SEARCH_START)[2].partition(SEARCH_END)[0].splitlines()
        own = {os.path.realpath(line.strip()) for line in folders if line.strip()}
        return compiler_programs(driver) + sorted(path for path in own if not is_header(path))
    return compiler_programs(driver)


def compiler_programs(driver: str) -> list[str]:
    """Return the driver of a compiler and each program that it runs for a compile: cc1plus, cc1 and as.

    Raises:
        FarmError: If the driver does not name one of them, because nobody can then compare it on the two hosts
    """
    import shutil
    import subprocess

    found = [os.path.realpath(driver)]
    for name in ("cc1plus", "cc1", "as"):
        try:
            words = [driver, f"-print-prog-name={name}"]
            done = subprocess.run(words, capture_output=True, text=True, timeout=30, check=False)
        except (OSError, subprocess.SubprocessError) as problem:
            raise FarmError(f"{driver} does not name its program {name}: {problem}") from problem
        path = done.stdout.strip()
        if done.returncode != 0 or not path:
            raise FarmError(f"{driver} does not name its program {name}: it exits {done.returncode}")
        found.append(os.path.realpath(shutil.which(path) or path))
    return found


def hold_code(path: str) -> int:
    """Put the cached pages of a program into huge pages, and return the count of these pages.

    The pages stay until the kernel drops the file from its cache.  A kernel or a file system with no huge pages for
    files, a file that a process writes, and a file that does not read keep their small pages.  Complexity: one call
    of the kernel for each huge page, 5 ms for a cc1plus that is in the cache.
    """
    import mmap

    held = 0
    with contextlib.suppress(OSError, ValueError), open(path, "rb") as handle:
        # The kernel takes only a mapping of code.  It gives a large mapping an address that fits huge pages.
        code = mmap.PROT_READ | mmap.PROT_EXEC
        with mmap.mmap(handle.fileno(), 0, flags=mmap.MAP_PRIVATE, prot=code) as mapped:
            for start in range(0, len(mapped) - HUGE_PAGE_BYTES + 1, HUGE_PAGE_BYTES):
                mapped.madvise(MADV_COLLAPSE, start, HUGE_PAGE_BYTES)
                held += 1
    return held


@functools.cache
def hold_compiler(driver: str) -> int:
    """Put the code of each program of a compiler into huge pages one time in this process (the code pages)."""
    try:
        return sum(map(hold_code, compiler_programs(driver)))
    except FarmError:
        return 0


def processor() -> str:
    """Return the model and the features of the first CPU of this host, which decide the code of -march=native."""
    with open("/proc/cpuinfo", encoding="ascii", errors="replace") as handle:
        first = handle.read().partition("\n\n")[0]
    lines = [line.partition(":") for line in first.splitlines()]
    return "".join(value for name, _, value in lines if name.strip() in ("model name", "flags", "Features"))


def is_input(folder: str, name: str) -> bool:
    """Tell if a file of a build directory is an input of a compile.  `folder` is its path below that directory."""
    return folder.split(os.sep, 1)[0] in INPUT_FOLDERS or name.endswith(INPUT_SUFFIXES)


def is_host_file(path: str) -> bool:
    """Tell if each host writes a file of a build for itself, so the hosts do not compare it (Tests)."""
    return os.path.basename(path) == LEVEL_FILE or f"{os.sep}{HOST_PROFILES_FOLDER}{os.sep}" in path


def is_source_folder(tree: str, path: str) -> bool:
    """Tell if a folder stands in a source folder of the tree, so the far tree has each file in it (Inputs.walk())."""
    names = os.path.relpath(path, tree).split(os.sep)
    return names[0] in SOURCES and SKIPPED_FOLDERS.isdisjoint(names)


def signature(state: os.stat_result) -> tuple[int, int, int, int]:
    """Return the size, the times and the inode of a file, which change with each write of the file."""
    return state.st_size, state.st_mtime_ns, state.st_ctime_ns, state.st_ino


class Inputs:
    """The input files of a tree: the state of each file that the near process sent to the far host (the inputs)."""

    def __init__(self, tree: str) -> None:
        """Hold the tree and no sent file."""
        self.tree = tree
        self.sent: dict[str, tuple[int, int, int, int]] = {}
        # The number of the message that held each file that changed in this session, or PENDING before that message.
        self.sent_at: dict[str, int] = {}
        # The start of each path outside the tree that is equal on the two hosts.
        self.equal_folders: tuple[str, ...] = (HEADERS + os.sep,)
        # The builds, and "" for the sources, whose other input files the far host removed (the equal inputs).
        self.listed: set[str] = set()
        # The sent files that no scan finds, such as the program of a test, with True for a lean one (the tests).
        self.extra: dict[str, bool] = {}
        # The state of each test that the far host could not run, by the record of the test (the tests).
        self.kept: dict[str, object] = {}
        # The files outside the tree with the same content on the two hosts: the path, its state here and its state there.
        self.equal: dict[tuple[str, str, str], None] = {}

    def walk(self, builds: Sequence[str], has_sources: bool = True) -> Iterator[tuple[str, os.stat_result]]:
        """Yield each source of the tree and each input of the named build directories, with its state.

        With no `has_sources`, the function yields only the inputs of the build directories.
        """
        if has_sources:
            with os.scandir(self.tree) as entries:
                for entry in entries:
                    if entry.is_file(follow_symlinks=False):
                        yield entry.path, entry.stat(follow_symlinks=False)
        for top in [os.path.join(self.tree, name) for name in (*(SOURCES if has_sources else ()), *builds)]:
            build = top if os.path.basename(top).startswith(BUILD_MARK) else ""
            stack = [top]
            while stack:
                folder = stack.pop()
                try:
                    entries = os.scandir(folder)
                except OSError:
                    continue
                inside = os.path.relpath(folder, build) if build else ""
                with entries:
                    for entry in entries:
                        if entry.is_dir(follow_symlinks=False):
                            is_report = os.path.join(inside, entry.name) == REPORT_FOLDER
                            if entry.name not in SKIPPED_FOLDERS and not is_report:
                                stack.append(entry.path)
                        elif not build or is_input(inside, entry.name):
                            with contextlib.suppress(OSError):
                                yield entry.path, entry.stat(follow_symlinks=False)

    def changes(self, builds: Sequence[str]) -> tuple[list[str], list[str]]:
        """Return the files that changed since the last scan, and the files that are gone, and hold the new states.

        No scan sends a changed file of `extra`: it goes over after the next build (Near.send_ahead()) or before the next
        test that reads it.  The event loop can add a file to
        the states while a thread runs this function, so the function reads a copy of them.  The copy of `sent` comes
        first, because hold() adds a file to `extra` first.  So each such file of the one copy is also in the other.

        Complexity: one stat of each file of the sources and of the inputs of the builds, and of each extra file.
        """
        scope = tuple(os.path.join(self.tree, name) + os.sep for name in (*SOURCES, *builds))
        seen: set[str] = set()
        changed: list[str] = []
        for path, state in self.walk(builds):
            seen.add(path)
            now = signature(state)
            if self.sent.get(path) != now:
                self.sent_at[path] = PENDING
                self.sent[path] = now
                changed.append(path)
        sent = list(self.sent)
        extra = [path for path in list(self.extra) if path.startswith(scope)]
        seen.update(path for path in extra if os.path.lexists(path))
        gone = [path for path in sent if path not in seen and path.startswith(scope)]
        for path in gone:
            del self.sent[path]
            self.extra.pop(path, None)
        return changed, gone

    def is_scanned(self, path: str) -> bool:
        """Tell if a scan finds a file of the tree: a source, or an input of a build (walk())."""
        top, _, rest = os.path.relpath(path, self.tree).partition(os.sep)
        if top.startswith(BUILD_MARK) and rest:
            return is_input(*os.path.split(rest))
        return top in SOURCES or not rest

    def has(self, path: str, state: tuple[int, int, int, int], is_lean: bool) -> bool:
        """Tell if the far host has a state of a file, or is about to get it.  A lean file counts only with `is_lean`."""
        is_whole = not self.extra.get(path, False)
        return self.sent.get(path) == state and self.sent_at.get(path) != PENDING and (is_lean or is_whole)

    def hold(self, path: str, state: tuple[int, int, int, int], number: int, is_lean: bool) -> None:
        """Hold the state of a file that the message `number` gave to the far host, and that no scan finds (changes())."""
        self.extra[path] = is_lean
        self.sent_at[path] = number
        self.sent[path] = state

    def changed_programs(self, age_s: float) -> list[str]:
        """Return the programs of the tests whose state here is not the one of the far host, oldest first.

        The function leaves out a program whose last write is not `age_s` seconds old, because its link can still run.
        The event loop can add a file while a thread runs this function, so the function reads a copy of the names.

        Complexity: one stat of each program that the far host got before.
        """
        newest_ns = time.time_ns() - int(age_s * 1e9)
        found: list[tuple[int, str]] = []
        for path in [path for path, is_lean in list(self.extra.items()) if is_lean]:
            with contextlib.suppress(OSError):
                state = os.lstat(path)
                if self.sent.get(path) != signature(state) and state.st_mtime_ns < newest_ns:
                    found.append((state.st_mtime_ns, path))
        return [path for _, path in sorted(found)]

    def forget(self, names: Iterable[str]) -> None:
        """Forget the state of some files, each one a path below the tree, so the next scan or test sends each again."""
        for path in (os.path.join(self.tree, name) for name in names):
            for states in (self.sent, self.sent_at, self.extra):
                states.pop(path, None)

    def newest(self, paths: Iterable[str]) -> dict[str, int]:
        """Return the message that a far compile must follow to have the state that each input now has on the disk.

        The result holds only the inputs that changed in this session.  PENDING names an input whose state no message
        holds: a file with a different state, a file that is gone, and a file outside the tree that is not below a
        compared folder (`equal_folders`).  A path can go through a link to a directory, such as a root below
        layer-roots, so the function resolves the directory of each path first.

        Complexity: one stat of each path, and one resolution of each directory.
        """
        real: dict[str, str] = {}
        found: dict[str, int] = {}
        for path in paths:
            folder, name = os.path.split(path)
            if folder not in real:
                real[folder] = os.path.realpath(folder)
            full = os.path.join(real[folder], name)
            if full.startswith(self.equal_folders):
                continue
            number = PENDING
            with contextlib.suppress(OSError):
                if self.sent.get(full) == signature(os.lstat(full)):
                    number = self.sent_at.get(full, 0)
            if number:
                found[path] = number
        return found

    def is_behind(self, build: str) -> bool:
        """Tell if a file at the top of the plugin folder of a build is newer than the last scan (the plugin).

        Complexity: one stat of each file at the top of that folder, and no stat of the rows below it.
        """
        try:
            with os.scandir(os.path.join(self.tree, build, PLUGIN_FOLDER)) as entries:
                files = [entry for entry in entries if entry.is_file(follow_symlinks=False)]
                return any(
                    self.sent.get(entry.path) != signature(entry.stat(follow_symlinks=False))
                    or self.sent_at.get(entry.path, 0) == PENDING
                    for entry in files
                )
        except FileNotFoundError:
            return False

    def is_sent(self) -> bool:
        """Tell if a message held each file whose state this object has.  Complexity: linear in the changed files."""
        return PENDING not in self.sent_at.values()

    def load(self, path: str, token: str) -> bool:
        """Take the states of the last session from a file, and remove the file.  Tell if the file has the token.

        The near process writes the file at the end of a session, and the far host holds the same token.  A session
        that did not end well leaves no file, and the next one then sends each input again.
        """
        try:
            with open(path, "rb") as handle:
                held, tree, sent, listed, extra, kept, equal = marshal.load(handle)
            os.unlink(path)
        except OSError, ValueError, EOFError, TypeError:
            return False
        self.kept, self.equal = kept if tree == self.tree else {}, equal
        if not token or (held, tree) != (token, self.tree):
            return False
        self.sent, self.listed, self.extra = sent, listed, extra
        return True

    def save(self, path: str, token: str) -> None:
        """Write the states of this session to a file, for the next session, with the last MOST_EQUAL equal files."""
        from assay.loop import desk

        equal = dict.fromkeys(list(self.equal)[-MOST_EQUAL:])
        desk.write_marshalled(path, (token, self.tree, self.sent, self.listed, self.extra, self.kept, equal))


def lean_bytes(path: str) -> bytes:
    """Return the bytes of the program of a test for the far host, with no debug information.

    The symbols of the program stay, because a sanitizer finds its exceptions by the names of functions.  A script and
    a program that `strip` refuses go over as they are.

    Raises:
        OSError: If the file does not read
    """
    import subprocess

    with open(path, "rb") as handle:
        if handle.read(len(ELF_MAGIC)) != ELF_MAGIC:
            return read_file(path)
    # The kernel frees a file with no name when this process ends, also after a signal.
    with open(os.memfd_create("crucible-farm-lean"), "rb") as lean:
        own = lean.fileno()
        words = ["strip", "--strip-debug", "-o", f"/proc/self/fd/{own}", path]
        done = subprocess.run(words, stdin=subprocess.DEVNULL, capture_output=True, pass_fds=(own,), check=False)
        return lean.read() if done.returncode == 0 else read_file(path)


def packed(paths: Sequence[str], tree: str) -> Iterator[tuple[list[list[object]], bytes]]:
    """Yield the entries and the bytes of some messages that hold the files of `paths`.

    An entry holds the path below the tree, the mode, the length of the bytes, and the target of a symbolic link or
    None.  A file that is gone makes no entry.

    Raises:
        OSError: If a file is there and does not read, for example because the process has no free descriptor
    """
    entries: list[list[object]] = []
    parts: list[bytes] = []
    size = 0
    for path in paths:
        try:
            state = os.lstat(path)
            link = os.readlink(path) if os.path.islink(path) else None
            data = b"" if link is not None else read_file(path)
        except FileNotFoundError:
            continue
        entries.append([os.path.relpath(path, tree), state.st_mode & 0o777, len(data), link])
        parts.append(data)
        size += len(data)
        if size >= FILES_PER_MESSAGE_BYTES:
            yield entries, b"".join(parts)
            entries, parts, size = [], [], 0
    if entries:
        yield entries, b"".join(parts)


def dependencies(text: str, directory: str) -> list[str]:
    """Return the absolute path of each input that a dependency file names.  `directory` is that of the compile."""
    _, _, tail = text.replace("\\\n", " ").partition(": ")
    words = tail.replace("\\ ", "\0").split()
    return [os.path.normpath(os.path.join(directory, word.replace("\0", " "))) for word in words]


# ── The client: one compile ────────────────────────────────────────


class Reply:
    """The result of a compile on the far host: its exit, its two texts and its cost."""

    __slots__ = ("cost", "err", "exit_code", "out")

    def __init__(self, exit_code: int, out: bytes, err: bytes, cost: Head) -> None:
        """Hold the values of the far compile."""
        self.exit_code = exit_code
        self.out = out
        self.err = err
        self.cost = cost


class Place:
    """The place of one compile: the reply of the far host, or None for a compile here.

    The caller of a compile here gives its cost, so the desk knows it for the next compile of the unit.
    """

    __slots__ = ("cost", "reply")

    def __init__(self) -> None:
        """Hold a compile here with no known cost."""
        self.reply: Reply | None = None
        self.cost: Head = {}

    def note(self, exit_code: int, peak_kb: int, cpu_s: float) -> None:
        """Hold the exit, the peak memory and the CPU time of a compile here."""
        self.cost = {"exit": exit_code, "peak_rss_kb": peak_kb, "cpu_s": cpu_s}


def outputs_of(command: Sequence[str]) -> list[str]:
    """Return each output file that a compile command names."""
    found = [command[at + 1] for at, word in enumerate(command[:-1]) if word in OUTPUT_WORDS]
    found += [word.partition(SARIF_WORD)[2] for word in command if SARIF_WORD in word]
    return [path for path in found if path != os.devnull]


def reports_of(command: Sequence[str], directory: str) -> list[str]:
    """Return each plugin report that the report folder of a command holds, or no file for a command with no folder."""
    folder = next((word.partition(REPORT_WORD)[2] for word in command if word.startswith(REPORT_WORD)), "")
    try:
        names = sorted(os.listdir(os.path.join(directory, folder))) if folder else []
    except FileNotFoundError:
        return []
    return [os.path.join(folder, name) for name in names if name.endswith(REPORT_SUFFIX)]


def is_output(job: Head, path: str) -> bool:
    """Tell if a compile can write a file: its command names it, or it is a report in the report folder of the command."""
    folder = next((str(word).partition(REPORT_WORD)[2] for word in job["command"] if REPORT_WORD in str(word)), None)
    return path in job["outputs"] or (path.endswith(REPORT_SUFFIX) and os.path.dirname(path) == folder)


def word_after(command: Sequence[str], name: str) -> str:
    """Return the word of a command that follows a named word, or ""."""
    return next((command[at + 1] for at, word in enumerate(command[:-1]) if word == name), "")


def include_folders(command: Sequence[str], directory: str) -> list[str]:
    """Return the absolute path of each include folder that a compile command names."""
    found = [command[at + 1] for at, word in enumerate(command[:-1]) if word in INCLUDE_WORDS]
    found += [word[2:] for word in command if word.startswith("-I") and len(word) > 2]
    return [os.path.normpath(os.path.join(directory, path)) for path in found]


def plugin_files(command: Sequence[str]) -> list[str]:
    """Return each file that an option of the plugin names.  The plugin reads it, and no dependency file names it."""
    values = [word.partition("=")[2] for word in command if word.startswith(PLUGIN_WORD)]
    return [os.path.normpath(value) for value in values if value.startswith(os.sep) and os.path.isfile(value)]


def job_name(job: Head) -> str:
    """Return the name of a compile for its peak memory: its directory with its first output, or with its source."""
    named = job["outputs"] or [word for word in job["command"] if str(word).endswith(INPUT_SUFFIXES)] or [""]
    # The first output of a compile of a build is its dependency file, such as a.cpp.o.d.
    return os.path.join(str(job["directory"]), str(named[0])).removesuffix(".d")


def announce_build(directory: str) -> None:
    """Tell the near process that a build directory has its new files, so they go over before its tests start (Tests).

    The message has no answer, and the caller does not wait for the files.  With no farm, and after an error, each test
    sends its own files.
    """
    path = os.environ.get(SOCKET_ENV, "")
    if not path:
        return
    with contextlib.suppress(OSError), socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as line:
        line.settimeout(ANNOUNCE_S)
        line.connect(path)
        line.sendall(encoded({"kind": BUILT, "directory": os.path.abspath(directory), "version": version()}))


def lent_slot() -> contextlib.AbstractContextManager[None]:
    """Return a block in which the slot of this process counts as lent, because its compile runs there (the slots)."""
    from assay.core import lending
    from assay.core import meter as cost_meter

    flags = (os.environ.get(name, "") for name in (cost_meter.MAKEFLAGS_ENV, cost_meter.TEST_JOBSERVER_ENV))
    return lending.lent_slot(next(filter(None, map(lending.fifo_of, flags)), ""))


def lower_priority(nice: int) -> None:
    """Give this thread and its later children a nice value, when it is larger than the value now (the priority)."""
    if nice > os.getpriority(os.PRIO_PROCESS, 0):
        os.setpriority(os.PRIO_PROCESS, 0, nice)


@contextlib.contextmanager
def alone_place(path: str) -> Iterator[None]:
    """Hold one of the few places for the compiles whose near process ended, for the block (the places).

    `path` is the socket of that process.  The lock of a place ends with the process that holds it.  With no directory
    for the lock files, the block runs at once.
    """
    import fcntl

    count = max(1, len(os.sched_getaffinity(0)) // CPUS_PER_ALONE)
    held = -1
    while held < 0 and os.path.isdir(os.path.dirname(path)):
        for number in range(count):
            descriptor = os.open(f"{path}{ALONE_SUFFIX}{number}", os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o600)
            try:
                fcntl.flock(descriptor, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                os.close(descriptor)
                continue
            held = descriptor
            break
        else:
            time.sleep(ALONE_S)
    try:
        yield
    finally:
        if held >= 0:
            os.close(held)


@contextlib.contextmanager
def placed(
    command: Sequence[str],
    directory: str,
    environment: dict[str, str],
    cpu_limit_s: int | None,
    expects_error: bool = False,
    test: Head | None = None,
) -> Iterator[Place]:
    """Ask the farm for the place of one compile, and give the place with the reply of the far host, if any.

    With `test`, the job is a test and not a compile.  `test` then has the output files of the job, its program, the
    other files that the far host needs before the test (`needs`), and the command and the version of the list of its
    files, with "" for no new list (`reads_command`, `reads_version`).

    While the compile waits for a place, and while the far host runs it, this process lends its slot (the slots).  The
    caller of a compile here holds its place until the block ends.  With no farm, the compile runs here at once.  With
    an error of the socket, it waits for one of a few places first (alone_place()).  `expects_error` names a compile
    that must fail, such as a fixture, so its error comes back and does not run again here (the equal inputs).  A
    compile here runs with a low priority (the priority).
    """
    place = Place()
    path = environment.get(SOCKET_ENV) or os.environ.get(SOCKET_ENV, "")
    if not path:
        yield place
        return
    line = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        try:
            line.connect(path)
            stream = line.makefile("rb")
            job: Head = {
                "kind": COMPILE,
                "command": list(command),
                "directory": os.path.abspath(directory),
                "environment": environment,
                "outputs": outputs_of(command),
                "cpu_limit_s": cpu_limit_s,
                "expects_error": expects_error,
                "version": version(),
            }
            if test is not None:
                job |= {"kind": TEST, **test}
            line.sendall(encoded(job))
            head, body = read_message(stream)
            if head["place"] in LENDING:
                with lent_slot():
                    while head["place"] in LENDING:
                        head, body = read_message(stream)
            if head["place"] == "there":
                cut = int(head["out"])
                place.reply = Reply(int(head["exit"]), body[:cut], body[cut:], dict(head["cost"]))
        except OSError, EOFError, ValueError, KeyError:
            place.reply = None
            head = {}
        if not head:
            # The limit of the places is for the compiles.  ctest already bounds the tests that run at one time.
            with alone_place(path) if test is None else contextlib.nullcontext():
                yield place
            return
        if place.reply is None and test is None:
            lower_priority(int(head.get("nice", 0)))
        yield place
        if place.reply is None and place.cost:
            with contextlib.suppress(OSError):
                line.sendall(encoded(place.cost))
    finally:
        line.close()


# ── The far host ───────────────────────────────────────────────────


def store_file(path: str, mode: int, link: str | None, data: memoryview, length: int | None) -> State:
    """Write one file or symbolic link of a message, and return its state (store_files())."""
    import shutil

    os.makedirs(os.path.dirname(path), exist_ok=True)
    staging = f"{path}.farm"
    with contextlib.suppress(FileNotFoundError):
        os.unlink(staging)
    if link is not None:
        os.symlink(link, staging)
    else:
        with open(staging, "wb") as handle:
            handle.write(data)
            handle.truncate(max(len(data), length or 0))
        os.chmod(staging, mode)
        if length is not None:
            os.utime(staging, (0, 0))
    if os.path.isdir(path) and not os.path.islink(path):
        shutil.rmtree(path)
    os.replace(staging, path)
    return signature(os.lstat(path))


def store_files(
    tree: str,
    entries: Sequence[tuple[str, int, int, str | None]],
    body: bytes,
    stored: dict[str, State],
    length: int | None = None,
) -> None:
    """Write the files of one message below the tree.  Each file gets a new inode, so a running compile keeps its own.

    `stored` gets the state of each file by its path below the tree.  A folder that stands at the path of a file is a
    rest of an earlier tree, and it goes first.

    With a `length`, the message holds one file that a test reads, such as its program, and not an input of a compile.
    The file grows to that length with a hole at its end.  A lean program then has the length of the whole one, also
    for a test that asks for it.  The time of such a file is zero.  A build of the far host itself then makes the file
    again, because it is older than each of its inputs.

    STORE_THREADS threads write the files, and the function ends when each file stands at its path.  So the next
    message finds the files, and no compile waits long for them.  On 2026-12-27, one thread took 7.9 s for 18,600 files
    of 4 KB, which is one build, and eight threads took 2.5 s.  A session that sent the files of nine builds left the
    far host with almost no work for its first 120 s.

    Raises:
        OSError: If a file cannot be written.  `stored` then gets no file of the message
    """
    from concurrent.futures import ThreadPoolExecutor
    from itertools import accumulate

    view = memoryview(body)

    def store(entry: tuple[str, int, int, str | None], end: int) -> State:
        """Write the file of one entry, whose bytes end at `end` of the body."""
        name, mode, size, link = entry
        return store_file(os.path.join(tree, name), mode, link, view[end - size : end], length)

    with ThreadPoolExecutor(min(STORE_THREADS, max(1, len(entries)))) as pool:
        states = list(pool.map(store, entries, accumulate(size for _, _, size, _ in entries)))
    stored.update(zip((name for name, *_ in entries), states, strict=True))


def own_group() -> str:
    """Return the folder of the control group of this process."""
    return "/sys/fs/cgroup" + read_file("/proc/self/cgroup").decode("utf-8").rpartition("::")[2].strip()


def own_memory_mb() -> int:
    """Return the memory in MB that the control group of this process holds, with no file page.

    The server of ssh gives each connection a group of its own.  So on the far host, the number is that of the compiles
    and the tests of this session.  A host that does not give it gives 0.
    """
    with contextlib.suppress(OSError, ValueError, KeyError):
        stat = dict(line.split() for line in read_file(f"{own_group()}/memory.stat").decode("ascii").splitlines())
        return int(stat["anon"]) >> 20
    return 0


def free_memory_mb() -> int:
    """Return the memory in MB that this host can give to new processes of this one.

    A control group above this process can have a limit below the memory of the host.  The file pages of the group
    count as free, because the kernel takes them back first.
    """
    with open("/proc/meminfo", encoding="ascii") as handle:
        free = next(int(line.split()[1]) >> 10 for line in handle if line.startswith("MemAvailable:"))
    group = own_group()
    while len(group) > len("/sys/fs/cgroup"):
        with contextlib.suppress(OSError, ValueError):
            limit = int(read_file(f"{group}/memory.high"))
            stat = dict(line.split() for line in read_file(f"{group}/memory.stat").decode("ascii").splitlines())
            files = int(stat["inactive_file"]) + int(stat["active_file"])
            free = min(free, (limit - int(read_file(f"{group}/memory.current")) + files) >> 20)
        group = os.path.dirname(group)
    return max(0, free)


def boot_name() -> str:
    """Return the name that the kernel gives to this start of the host.

    A host that stops can lose the bytes of a file and keep the token of the session.  So the token holds this name,
    and it counts only until the next start.
    """
    return read_file("/proc/sys/kernel/random/boot_id").decode("ascii").strip()


def take_lock(path: str) -> int | None:
    """Take a share of a lock file for the life of this process, or give None while another process holds all of it."""
    import fcntl

    os.makedirs(os.path.dirname(path), exist_ok=True)
    descriptor = os.open(path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
    try:
        fcntl.flock(descriptor, fcntl.LOCK_SH | fcntl.LOCK_NB)
    except BlockingIOError:
        os.close(descriptor)
        return None
    return descriptor


def scope_of(name: str) -> str:
    """Return the build that holds a file, or "" for each other file.  `name` is the path of the file below the tree."""
    top, _, rest = name.partition(os.sep)
    return top if rest and top.startswith(BUILD_MARK) else ""


def scope_changes(tree: str, scope: str) -> tuple[list[str], list[str]]:
    """Return the stored files of one build that have a different state now, and each input there that nobody stored.

    `scope` is the name of the build, or "" for the sources.  The file of the token holds the stored states.
    Complexity: one stat of each input and of each stored file of the build.
    """
    with open(os.path.join(tree, TOKEN_FILE), "rb") as handle:
        stored = {name: state for name, state in marshal.load(handle)["stored"].items() if scope_of(name) == scope}
    found = {name: signature(os.lstat(path)) for name in stored if os.path.lexists(path := os.path.join(tree, name))}
    walked = Inputs(tree).walk([scope] if scope else [], has_sources=not scope)
    strange = [name for path, _ in walked if (name := path[len(tree) + 1 :]) not in stored]
    return [name for name, state in stored.items() if found.get(name) != state], strange


def tree_changes(tree: str, builds: Iterable[str]) -> tuple[list[str], list[str]]:
    """Return scope_changes() of the sources and of each named build, each one from a process of its own.

    On 2026-12-26, one process took 3.1 s for the 187,000 inputs of ten builds.

    Raises:
        OSError: If a process does not start or gives an error
    """
    import subprocess

    words = [sys.executable, "-S", os.path.abspath(__file__), "changes", tree]
    running = [subprocess.Popen([*words, scope], stdout=subprocess.PIPE) for scope in sorted({"", *builds})]
    texts = [one.communicate()[0] for one in running]
    if any(one.returncode != 0 for one in running):
        raise OSError(f"the state of the inputs of {tree} does not read")
    found = [json.loads(text) for text in texts]
    return [name for changed, _ in found for name in changed], [name for _, strange in found for name in strange]


def keep_token(tree: str, token: str, builds: Sequence[str], stored: dict[str, State]) -> None:
    """Write the token of a session into the far tree, with the start of the host and the state of each stored file.

    An error, such as a full disk, leaves no token that counts, and the next session then sends each input again.
    """
    with contextlib.suppress(OSError):
        facts = {"token": token, "boot": boot_name(), "builds": list(builds), "stored": stored}
        with open(os.path.join(tree, TOKEN_FILE), "wb") as handle:
            marshal.dump(facts, handle)


def taken_token(tree: str) -> tuple[str, dict[str, State], list[str]]:
    """Remove the token of the last session from the far tree, and give it with the files of that session.

    The files are the state of each stored file, and the names of the stored files that changed since the session wrote
    them.  The near process sends those again.  The function removes each input that no session stored, as
    Near.leftovers() does.  With no token that counts, it gives "" and no file.
    """
    path = os.path.join(tree, TOKEN_FILE)
    try:
        with open(path, "rb") as handle:
            facts = marshal.load(handle)
        stored: dict[str, State] = facts["stored"]
        if facts["boot"] != boot_name():
            return "", {}, []
        changed, strange = tree_changes(tree, {*facts["builds"], *map(scope_of, stored)})
        for name in strange:
            os.unlink(os.path.join(tree, name))
        for name in changed:
            del stored[name]
        return str(facts["token"]), stored, changed
    except OSError, ValueError, EOFError, KeyError, TypeError:
        return "", {}, []
    finally:
        with contextlib.suppress(OSError):
            os.unlink(path)


def end_marked(name: str, value: str) -> None:
    """End each other process of this host whose environment has a variable with a value, and wait until none is there.

    A process that ends keeps no environment.  Complexity: one read for each process of the host, some times.
    """
    import signal

    mark = f"{name}={value}".encode()
    is_found = True
    while is_found:
        is_found = False
        for number in os.listdir("/proc"):
            if number.isdigit() and int(number) != os.getpid():
                with contextlib.suppress(OSError):
                    if mark in read_file(f"/proc/{number}/environ").split(b"\0"):
                        os.kill(int(number), signal.SIGKILL)
                        is_found = True
        if is_found:
            time.sleep(0.02)


def adopt_orphans() -> None:
    """Make this process the parent of each process whose own parent ends, below this one (end_children())."""
    import ctypes

    # PR_SET_CHILD_SUBREAPER.  An error leaves the orphans to the first process of the host, as before.
    ctypes.CDLL(None).prctl(36, 1, 0, 0, 0)


def end_children() -> None:
    """End each process below this one, also one with a session of its own and with no variable of this process.

    The children of a process that ends come to this one (adopt_orphans()).  So the function ends the direct children
    until none runs.  A process that ended and that nobody waited for does not count.  A process that waits for a disk
    does not end, so the function stops after CHILDREN_S.
    """
    import signal

    end = time.monotonic() + CHILDREN_S
    is_found = True
    while is_found and time.monotonic() < end:
        is_found = False
        for number in filter(str.isdigit, os.listdir("/proc")):
            with contextlib.suppress(OSError):
                state, parent = read_file(f"/proc/{number}/stat").rpartition(b")")[2].split()[:2]
                if int(parent) == os.getpid() and state not in (b"Z", b"X"):
                    os.kill(int(number), signal.SIGKILL)
                    is_found = True
        if is_found:
            time.sleep(0.02)


def host_load() -> tuple[float, float, int, int]:
    """Return the load of this host: a clock, the idle seconds of its CPUs so far, its tasks, and its CPUs (the balance).

    The CPUs are the ones that this process can use.  The tasks are the ones that run or wait for a CPU.
    """
    usable = {f"cpu{number}" for number in os.sched_getaffinity(0)}
    idle, tasks = 0, 0
    with open("/proc/stat", encoding="ascii") as handle:
        for line in handle:
            name, _, rest = line.partition(" ")
            if name in usable:
                # The fields 4 and 5 are the idle time and the time that an idle CPU waited for a disk.
                idle += sum(map(int, rest.split()[3:5]))
            elif name == "procs_running":
                tasks = int(rest)
    return time.monotonic(), idle / os.sysconf("SC_CLK_TCK"), tasks, len(usable)


def scratch_folder(tree: str) -> str:
    """Return the folder of the temporary files of the compiles of a tree, in the TMPDIR of the far process or in /tmp.

    A compiler that a signal ends keeps its temporary files, so the far process removes the folder at its start and at
    its end.  A far process that a signal ends leaves the folder for the next one of the tree.  The tree of a test has
    no next one, and the launcher of the test removes its TMPDIR.
    """
    import hashlib

    base = os.environ.get("TMPDIR") or "/tmp"
    return os.path.join(base, f"crucible-farm-{hashlib.sha256(tree.encode()).hexdigest()[:16]}")


class FarTests:
    """The tests that run on the far host, by the number of their message.  Each one has a process group of its own."""

    def __init__(self) -> None:
        """Hold no test."""
        self.running: dict[int, subprocess.Popen[bytes]] = {}
        self.stopped: set[int] = set()

    def run(self, number: int, start: Callable[[], subprocess.Popen[bytes]]) -> tuple[bytes, bytes, int]:
        """Start a test, wait for its end, and return its two texts and its exit.

        stop() marks the number first and looks for the process next, and this function does the two in the other
        sequence.  So one of them ends a test whose stop comes at its start.
        """
        test = self.running[number] = start()
        try:
            if number in self.stopped:
                self.end(test)
            out, err = test.communicate()
            return out, err, test.returncode
        finally:
            del self.running[number]

    def stop(self, number: int) -> None:
        """End each process of a test, also when the test did not start yet."""
        self.stopped.add(number)
        test = self.running.get(number)
        if test is not None:
            self.end(test)

    def stop_all(self) -> None:
        """End each process of each test."""
        for test in list(self.running.values()):
            self.end(test)

    @staticmethod
    def end(test: subprocess.Popen[bytes]) -> None:
        """Send the signal of the end to the process group of a test."""
        import signal

        with contextlib.suppress(ProcessLookupError):
            os.killpg(test.pid, signal.SIGKILL)


class GateMark:
    """The marker of a hungry lease of the gate in the slot pool of this host, while a job of the session runs (the load).

    The lease holds no slot.  Its marker comes from the module heavy of the tree, so each lease of the host reads it.  A
    tree whose module does not load gives no marker, and the jobs then share the host with the other work.
    """

    def __init__(self, tree: str) -> None:
        """Hold the tree and no marker."""
        import threading

        self.tree = tree
        self.turn = threading.Lock()
        self.running = 0
        # The count of the jobs that started, so rest() sees a job that came and went.
        self.started = 0
        self.lease: heavy.Lease | None = None
        self.can_mark = True

    def take(self) -> None:
        """Put the marker into the pool."""
        try:
            sys.path.append(os.path.join(self.tree, "utils"))
            from assay.loop import heavy

            lease = heavy.Lease(heavy.host_pool(), 1, True, gb_per_job=heavy.PLACED_GB_PER_JOB)
            lease.register()
            self.lease = lease
        except Exception:  # noqa: BLE001
            self.can_mark = False
        finally:
            sys.path.pop()

    def drop(self) -> None:
        """Remove the marker, if there is one."""
        if self.lease is not None:
            self.lease.close()
            self.lease = None

    @contextlib.contextmanager
    def job(self) -> Iterator[None]:
        """Hold the marker for one job."""
        with self.turn:
            self.running += 1
            self.started += 1
            if self.lease is None and self.can_mark:
                self.take()
        try:
            yield
        finally:
            with self.turn:
                self.running -= 1

    def rest(self) -> None:
        """Remove the marker when no job runs and none starts in MARK_REST_S.  The thread of a job that ended calls it."""
        with self.turn:
            started = self.started
            if self.running:
                return
        time.sleep(MARK_REST_S)
        with self.turn:
            if self.started == started:
                self.drop()

    def end(self) -> None:
        """Remove the marker, and give none to a later job."""
        with self.turn:
            self.can_mark = False
            self.drop()


def changed_input(tree: str, listed: bytes, stored: Mapping[str, State]) -> str:
    """Return the first file of the list of a test that has no longer the state in which a message put it, or "".

    `listed` has one file in each line, after its last tab (assay.loop.readset, the record).  A file that no message put
    there is not in `stored`, and the near process compares it.

    Complexity: one stat of each line with a stored file.
    """
    top = os.fsencode(tree) + b"/"
    for line in listed.splitlines():
        path = line.rpartition(b"\t")[2]
        name = os.fsdecode(path.removeprefix(top)) if path.startswith(top) else ""
        state = stored.get(name)
        if state is None or is_host_file(name):
            continue
        try:
            is_same = signature(os.lstat(path)) == state
        except OSError:
            is_same = False
        if not is_same:
            return name
    return ""


def far_job(tree: str, head: Head, lock: int, tests: FarTests, stored: Mapping[str, State]) -> tuple[Head, bytes]:
    """Run one compile or one test on the far host, and return the head and the body of its reply.

    The body holds the output files and the plugin reports that the compile wrote, then its two texts.  The function
    removes the files after it reads them, so the far tree holds only inputs.  It also removes each old output and each
    old report first, so each file of the reply comes from this compile.  The compile holds `lock`, the descriptor of
    the lock file of the tree, until its end (the equal inputs).

    The command of a test is its launcher, which measures the test itself.  So a test needs no helper, and its cost is
    in its record, an output file.  `tests` holds the test while it runs.  The test gets the limit of open files that
    it has on the near host, because this process has a higher one.  The reply names the first file of its list that
    changed on this host (changed_input()).

    Raises:
        FarmError: If the compile ends well and wrote no object
    """
    import subprocess

    directory, outputs = str(head["directory"]), [str(path) for path in head["outputs"]]
    command = [str(word) for word in head["command"]]
    for path in outputs:
        os.makedirs(os.path.dirname(os.path.join(directory, path)) or ".", exist_ok=True)
    for path in [*outputs, *reports_of(command, directory)]:
        with contextlib.suppress(FileNotFoundError):
            os.unlink(os.path.join(directory, path))
    is_test = head["kind"] == TEST
    environment = {str(name): str(value) for name, value in dict(head["environment"]).items()}
    environment.pop(SOCKET_ENV, None)
    environment |= {"TMPDIR": scratch_folder(tree), FAR_ENV: tree, SESSION_ENV: str(os.getpid())}
    os.makedirs(directory, exist_ok=True)
    held: dict[str, Any] = {"cwd": directory, "env": environment, "pass_fds": (lock,)}
    pipe = subprocess.PIPE
    if is_test:
        held |= {"stdin": subprocess.DEVNULL, "stdout": pipe, "stderr": pipe, "start_new_session": True}
        limited = ["prlimit", f"--nofile={int(head['open_files'])}:", *command]
        texts, err, status = tests.run(int(head["id"]), lambda: subprocess.Popen(limited, **held))
    else:
        hold_compiler(command[0])
        helper = [sys.executable, "-S", os.path.abspath(__file__), "one", tree]
        job = json.dumps({name: head[name] for name in ("command", "cpu_limit_s", "nice")}).encode()
        one = subprocess.run(helper, input=job, capture_output=True, check=False, **held)
        texts, err, status = one.stdout, one.stderr, one.returncode
    files: list[tuple[str, int]] = []
    parts: list[bytes] = []
    for path in [*outputs, *reports_of(command, directory)]:
        full = os.path.join(directory, path)
        with contextlib.suppress(FileNotFoundError):
            data = read_file(full)
            os.unlink(full)
            files.append((path, len(data)))
            parts.append(data)
    if is_test:
        out, result = texts, {"exit": status, "cost": {}, "changed": changed_input(tree, b"\n".join(parts), stored)}
    else:
        # The helper writes its result as the last line of its standard output, after the output of the compiler.
        out, _, last = texts.rstrip(b"\n").rpartition(b"\n")
        result = json.loads(last)
    named = word_after(command, "-o")
    is_written = named == os.devnull or SYNTAX_WORD in command or any(path == named for path, _ in files)
    if not is_test and result["exit"] == 0 and named and not is_written:
        raise FarmError(f"the compile exits 0 and writes no {named}")
    reply = {"id": head["id"], "exit": result["exit"], "cost": result["cost"], "files": files, "out": len(out)}
    reply |= {"changed": result["changed"]} if is_test else {}
    return reply | {"free_mb": free_memory_mb()}, b"".join([*parts, out, err])


def run_far(tree: str, lock_path: str) -> int:
    """Serve the near process on the standard streams, until its end of the connection closes or stays silent.

    The first message gives the digest of the system headers.  Each file message changes the tree before the next
    message is read.  Each compile runs in a thread of its own, because the near process holds the count of them.
    While another process holds the lock file of the tree, the function gives that reason in a message of its own, and
    it ends.
    """
    import resource
    import shutil
    import signal
    import threading

    source, target = sys.stdin.buffer, sys.stdout.buffer
    turn = threading.Lock()
    scratch = scratch_folder(tree)
    tests = FarTests()
    mark = GateMark(tree)
    # The state of each file that a message of this session or of the last ones held, by its path below the tree.
    stored: dict[str, State] = {}

    def end_silent(_number: int, _frame: object) -> None:
        """End the read of a message that does not come, as the end of the connection does."""
        raise EOFError(f"no message came in {SILENT_S} s")

    def end_compiles() -> None:
        """End each compile and each test of this process, and remove its marker and their temporary files."""
        mark.end()
        tests.stop_all()
        end_marked(SESSION_ENV, str(os.getpid()))
        end_children()
        shutil.rmtree(scratch, ignore_errors=True)

    def answer(head: Head, body: bytes = b"") -> None:
        """Write one message, one at a time."""
        with turn, contextlib.suppress(OSError):
            target.write(encoded(head, body))
            target.flush()

    def work(head: Head) -> None:
        """Run one compile and answer it.  An error of the farm gives an answer with no exit."""
        with mark.job():
            try:
                answer(*far_job(tree, head, lock, tests, stored))
            except Exception as problem:  # noqa: BLE001
                answer({"id": head["id"], "problem": f"{type(problem).__name__}: {problem}"})
        mark.rest()

    def compare(head: Head) -> None:
        """Answer with the digest of each named path.  A large file takes seconds, and the next message does not wait."""
        answer({"id": head["id"], "digests": [path_digest(str(path)) for path in head["paths"]]})

    adopt_orphans()
    end_marked(FAR_ENV, tree)
    taken = take_lock(lock_path)
    if taken is None:
        answer({CLOSED: f"another process there holds the lock {lock_path} of the tree"})
        return 1
    lock = taken
    # Each compile holds three pipes here.  A host with 224 CPUs runs 268 of them, and the usual limit is 1,024 files.
    _, most = resource.getrlimit(resource.RLIMIT_NOFILE)
    resource.setrlimit(resource.RLIMIT_NOFILE, (most, most))
    os.makedirs(tree, exist_ok=True)
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)
    signal.signal(signal.SIGALRM, end_silent)
    while True:
        try:
            signal.alarm(SILENT_S)
            head, body = read_message(source)
            signal.alarm(0)
        except EOFError:
            signal.alarm(0)
            end_compiles()
            return 0
        kind = head["kind"]
        if kind == "files":
            try:
                store_files(tree, head["entries"], body, stored, head.get("length"))
            except OSError as problem:
                # A tree without one of its files gives no compile, for example after a full disk.
                end_compiles()
                answer({CLOSED: f"{type(problem).__name__}: {problem}"})
                return 1
        elif kind == "gone":
            for name in head["names"]:
                stored.pop(str(name), None)
                with contextlib.suppress(OSError):
                    os.unlink(os.path.join(tree, str(name)))
        elif kind == "stop":
            tests.stop(int(head["number"]))
        elif kind == "list":
            found = Inputs(tree).walk([str(name) for name in head["builds"]])
            answer({"id": head["id"], "names": [path[len(tree) + 1 :] for path, _ in found]})
        elif kind == "take-token":
            facts = {"free_mb": free_memory_mb(), "cpus": len(os.sched_getaffinity(0)), "processor": processor()}
            token, stored, changed = taken_token(tree)
            answer({"id": head["id"], "token": token, "changed": changed, **facts})
        elif kind == "keep-token":
            keep_token(tree, str(head["token"]), [str(name) for name in head["builds"]], stored)
            answer({"id": head["id"]})
        elif kind == "load":
            memory = {"free_mb": free_memory_mb(), "own_mb": own_memory_mb()}
            answer({"id": head["id"], "load": host_load(), **memory})
        elif kind == "digest":
            threading.Thread(target=compare, args=(head,), daemon=True).start()
        else:
            threading.Thread(target=work, args=(head,), daemon=True).start()


def run_one(tree: str) -> int:
    """Run one compile with the meter of the build launcher, and write its exit and its cost as the last line.

    The standard input holds the command, its CPU limit and its nice value.  The compiler writes to the streams of this
    process.  `tree` gives the meter.
    """
    sys.path.insert(0, os.path.join(tree, "utils"))
    from assay.core import meter

    job = json.load(sys.stdin)
    lower_priority(int(job["nice"]))
    meter.fit_pages()
    run = meter.measure(job["command"], None, job["cpu_limit_s"], count_instructions=True)
    cost = {name: getattr(run, name) for name in COST_NAMES}
    sys.stdout.write("\n" + json.dumps({"exit": run.exit_code, "cost": cost}) + "\n")
    return 0


if __name__ == "__main__":
    # The far host runs the text of this module as a program.
    if sys.argv[1] == "changes":
        print(json.dumps(scope_changes(sys.argv[2], sys.argv[3])))
        sys.exit(0)
    sys.exit(run_far(sys.argv[2], sys.argv[3]) if sys.argv[1] == "far" else run_one(sys.argv[2]))
