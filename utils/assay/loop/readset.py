"""readset — the files that one test reads, from a trace of the system calls of the test.

`loop test-step` (assay.loop.teststep) traces a test with a program in the build
directory, and it writes the read set of the run in the directory of the record
of the test.  `loop test` (assay.loop.affected) puts the files of the read set
into the key of the test.  A test that opens a file by a path that it makes at
run time then runs again when that file changes.  assay.loop.tracer holds the
trace: the seccomp filter, the calls that it stops and the supervisor that
answers them.  This module holds the read set: the classes of a read, the
signatures, the record and the decision to trace.

Classes of a read
    The read set holds each path with its kind (read, exec, list, probe or
    link) and its role: a key part of the test, or a fact of the run.
      * A path in a runtime root is a fact.  The runtime roots are /proc,
        /sys, /dev, /run, /tmp, /var/tmp, the TMPDIR of the test, the root
        of the caches (assay.core.cache_root) and the directory of ccache.
        The directory of ccache is CCACHE_DIR, else the directory ccache in
        the caches of the user, where ccache 4 keeps its files.  The kernel
        and the processes write the files of these roots at run time.  The files then change
        from run to run, also with no change of the tree.  The launcher does
        not stat such a path, because /proc/self of the launcher is not
        /proc/self of the test.  A path in a runtime root can lead out of it
        through a link, such as a link in the TMPDIR or /proc/self/fd/3.  The
        real path then counts too, with each link and each folder on the way
        that stands in no runtime root.  The tracer finds them at the stop.
      * A path with a device, a socket or a pipe at the end of the run is a
        fact.  Such a file is not a regular file and not a directory.
      * A path with no file at its first stop and a file at the end of the run
        is a fact: the test made it.  A path with a file at its first stop and
        no file at the end is a fact too: the test removed a scratch file.
      * An open of a directory reads no name in it.  It gives a key part of the
        kind probe, for which only the presence of the directory counts.  A
        key part below the directory shows its presence too, and the directory
        then has no entry.  A listing gives a key part of the kind list.  On
        the far host of the farm, a stat, an access and a readlink give a probe
        too (assay.loop.far_guard).  For a probe of a file, its length and its
        executable bit count.
      * Each other path is a key part.  It is a file of the tree, of the build
        directory, of the toolchain, or a stable file of the host.  A stable
        file is a file in no runtime root, such as a library of the system or
        a file of /etc.  Only an install changes such a file, and an install
        can change the result of a test.  A path with no file at its first stop
        and at the end of the run is a key part too.  A file there can change
        the result of the next run.
      * Each symbolic link on the way to a path is a key part of the kind
        link, with its target (follow()).  The entry of a file holds the
        real path.  So without its links, a link that gets a different target
        would change no key part.  This holds also for a directory that the
        test opens or enters, and for a link with a target that is not there.
        A link in a runtime root is no key part.
      * Each folder that a path leaves through ".." is a key part of the kind
        probe.  The real path does not hold it, and the kernel does not find
        the path without it.
      * The exec of a script gives an entry for its interpreter too, because
        the kernel opens that file itself (interpreter_of()).

Signature
    signature() gives the state of a path in one word.  A regular file gives
    its length, its modification time, its inode and its executable bit.  A
    link gives its target (link_signature()).  A directory gives a
    digest of the sorted names in it, with no name PYTHON_CACHE: Python makes
    such a folder at the first import of a module beside it, so the folder
    says nothing about an input of a test.  A key part of the kind probe has no
    digest, no time and no inode.  Each other file gives its type.  A path
    with no file gives ABSENT.  The tracer takes the signature of each path at
    its first stop, before the kernel does the call.  The launcher takes it
    again at the end of the run.  When the two signatures of a key part are not
    equal, the file changed while the test ran.  The read set is then not
    settled, and `loop test` records no result of the run.  The read set of a
    trace that missed a path is not settled either (assay.loop.tracer, the end).

Record
    The read set of the test NAME is BUILD_DIR/test-records/NAME.test.reads.
    The cost record of the test (assay.core.record) is in the same directory.
    The read set is text in UTF-8 with surrogate escapes.  Its lines are, in
    this sequence:
        crucible-read-set 4
        version HEX
        status INTEGER
        settled yes|no
        command<TAB>WORD<TAB>WORD...
        KIND<TAB>ROLE<TAB>FIRST<TAB>END<TAB>PATH
    The version is the version of the traced run (the retrace).  The status is
    the exit status of the program, or minus its signal.  Each word and each
    path escapes a backslash, a tab and a line break with a backslash.  The
    entries are sorted by kind and path.  read() refuses a record of a
    different shape, and the launcher then traces the test again.

Retrace
    plan() gives the plan of a traced run, or no plan.  The launcher traces a
    run in these conditions:
      * The test has no read set.
      * The read set came from a run with a status that is not 0, or it is not
        settled.
      * The version or the command of the read set is not the version or the
        command of the run.
      * A key part has a different signature at this time.
    The version holds the words of the command and the clean environment.  It
    also holds the length, the time and the inode of each file that the
    command names (assay.loop.teststep, the version).  A new build of the
    program then makes the next run a traced run.  A change of a file that the
    test read has the same effect.  On 2026-10-14, three traced runs of each
    of 349 tests of the build directory gave the same key parts.  A host with
    no trace (assay.loop.tracer, the trace) gets no plan.  The launcher then
    removes the read set of an earlier run, because that read set can be
    stale.

`guard selftest tests.loop.test_readset` does a test of the module.
"""

import os
import stat

from assay.core import cache_root
from assay.core import record as cost_record
from assay.core.value import Value

# The names are only for the types, and a test that the launcher does not trace pays no import of them.
TYPE_CHECKING = False
if TYPE_CHECKING:
    from collections.abc import Iterable, Mapping, Sequence

    from assay.loop.tracer import Tracer

# The suffix and the first line of a read set (the record).
SUFFIX = ".test.reads"
FORMAT = "crucible-read-set 4"
# The kinds of an entry.
READ = "read"
EXEC = "exec"
LIST = "list"
PROBE = "probe"
LINK = "link"
KINDS = frozenset({READ, EXEC, LIST, PROBE, LINK})
# The roles of an entry (the classes of a read).
KEY = "key"
FACT = "fact"
ROLES = frozenset({KEY, FACT})
# The variable of the directory of ccache (the classes of a read).
CCACHE_DIR = "CCACHE_DIR"
# The signature of a path with no file, and of a path that the launcher cannot stat (the signature).
ABSENT = "-"
UNKNOWN = "?"
# The signature of a path in a runtime root.  The launcher does not stat such a path.
NOT_MEASURED = "."
# The starts of the signature of a regular file, of a directory, of a symbolic link and of each other file, and the end of
# the signature of a file with the executable bit.
FILE_SIGNATURE = "f:"
DIRECTORY_SIGNATURE = "d:"
LINK_SIGNATURE = "l:"
OTHER_SIGNATURE = "o:"
EXECUTABLE_SIGNATURE = ":x"
# The most links on the way to one path, as in the kernel (follow()).
LINK_LIMIT = 40
# The first bytes of a script, the length of the part that the kernel reads, and the most interpreters that it opens for
# one exec, because an interpreter can be a script too (interpreter_of()).
SCRIPT_MARK = b"#!"
SCRIPT_HEAD = 256
SCRIPT_LIMIT = 5
# The runtime roots of each host (the classes of a read).
RUNTIME_ROOTS = ("/proc", "/sys", "/dev", "/run", "/tmp", "/var/tmp")
TMPDIR = "TMPDIR"
# The escape of each character that a word or a path of a read set escapes (the record).
ESCAPES = {"\\": "\\", "t": "\t", "n": "\n"}


class Entry(Value):
    """One path of a read set: its kind, its role, its signatures at the first stop and at the end, and the path."""

    __match_args__ = ("kind", "role", "first", "end", "path")
    kind: str
    role: str
    first: str
    end: str
    path: str

    def __init__(self, kind: str, role: str, first: str, end: str, path: str) -> None:
        """Hold the fields of one entry."""
        super().__init__(kind, role, first, end, path)


class ReadSet(Value):
    """The read set of one traced run of a test (the record)."""

    __match_args__ = ("version", "status", "is_settled", "command", "entries")
    version: str
    status: int
    is_settled: bool
    command: tuple[str, ...]
    entries: tuple[Entry, ...]

    def __init__(
        self, version: str, status: int, is_settled: bool, command: Sequence[str], entries: Iterable[Entry]
    ) -> None:
        """Hold the version and the status of the run, the settled flag, the command and the entries."""
        super().__init__(version, status, is_settled, tuple(command), tuple(entries))

    def key_parts(self) -> tuple[Entry, ...]:
        """Return each key part of the read set."""
        return tuple(entry for entry in self.entries if entry.role == KEY)

    def is_current(self) -> bool:
        """Return True when each key part has the signature that it had at the end of the run.

        Complexity: one stat of each key part, and one listing of each directory.
        """
        return all(state_of(entry.kind, entry.path) == entry.end for entry in self.key_parts())


def read_set_file(build_dir: str | os.PathLike[str], name: str) -> str:
    """Return the read set of one test of a build directory: BUILD_DIR/test-records/NAME.test.reads."""
    return os.path.join(build_dir, cost_record.TEST_DIRECTORY, name + SUFFIX)


# The name of the folder in which Python keeps the compiled modules of a folder (the signature).
PYTHON_CACHE = "__pycache__"


def listing_digest(path: str) -> str:
    """Return a digest of the sorted names in a directory: the CRC-32 of the text and of the text in reverse.

    The two find a change, and the launcher then pays no import of hashlib.  The text has no name PYTHON_CACHE (the
    signature).  Complexity: O(n log n) for n names.

    Raises:
        OSError: If the directory cannot be listed
    """
    import binascii

    text = "\0".join(sorted(name for name in os.listdir(path) if name != PYTHON_CACHE)).encode(errors="surrogateescape")
    return f"{binascii.crc32(text):08x}{binascii.crc32(text[::-1]):08x}"


def signature(path: str, is_probe: bool = False) -> str:
    """Return the state of a path in one word (the signature), or the part of it that counts for a probe.

    Complexity: one stat, and one listing for a directory that is no probe.
    """
    try:
        found = os.stat(path)
    except FileNotFoundError, NotADirectoryError:
        return ABSENT
    except OSError, ValueError:
        return UNKNOWN
    if stat.S_ISREG(found.st_mode):
        mode = EXECUTABLE_SIGNATURE if found.st_mode & stat.S_IXUSR else ""
        times = "" if is_probe else f":{found.st_mtime_ns}:{found.st_ino}"
        return f"{FILE_SIGNATURE}{found.st_size}{times}{mode}"
    if stat.S_ISDIR(found.st_mode):
        try:
            return DIRECTORY_SIGNATURE + ("" if is_probe else listing_digest(path))
        except OSError:
            return UNKNOWN
    return f"{OTHER_SIGNATURE}{stat.S_IFMT(found.st_mode):o}"


def opened_files(entries: Iterable[Entry]) -> set[str]:
    """Return each file that a process of a test opened, also through a link such as /proc/PID/exe.

    The kernel maps a program itself, so a program that only runs gives an entry of the kind exec, and it is not here.
    """
    return {entry.path for entry in entries if entry.kind == READ}


def file_size(state: str) -> int:
    """Return the length in bytes that the signature of a regular file holds, or 0 for each other signature."""
    size = state.removeprefix(FILE_SIGNATURE).partition(":")[0]
    return int(size) if state.startswith(FILE_SIGNATURE) and size.isdecimal() else 0


def link_signature(path: str) -> str:
    """Return the target of a symbolic link in one word, or ABSENT for a path that is no link (the signature)."""
    try:
        return LINK_SIGNATURE + escaped(os.readlink(path))
    except OSError, ValueError:
        return ABSENT


def state_of(kind: str, path: str) -> str:
    """Return the state of a key part of a kind: the signature of its path, or the part of it that counts.

    Complexity: that of signature().
    """
    return link_signature(path) if kind == LINK else signature(path, kind == PROBE)


def follow(path: str, known: dict[str, str]) -> tuple[list[str], str, list[str]]:
    """Return each symbolic link that the kernel follows on the way to an absolute path, the real path and the folders.

    The path of a link holds no other link.  The function follows the links as the kernel does, also when the last
    target is not there.  The folders are the ones that the way leaves through "..".  The real path does not hold such
    a folder, and the kernel fails when it is not there.

    Args:
        path: The absolute path
        known: The link_signature() of each path of an earlier call, which the function reads and fills

    Complexity: one readlink of each part of the path that `known` does not hold.
    """
    links: list[str] = []
    crossed: list[str] = []
    current = "/"
    pending = list(reversed(path.split("/")))
    while pending and len(links) < LINK_LIMIT:
        name = pending.pop()
        if name in ("", "."):
            continue
        if name == "..":
            crossed.append(current)
            current = os.path.dirname(current)
            continue
        here = os.path.join(current, name)
        if here not in known:
            known[here] = link_signature(here)
        if known[here] == ABSENT:
            current = here
            continue
        links.append(here)
        target = unescaped(known[here].removeprefix(LINK_SIGNATURE)) or ""
        if target.startswith("/"):
            current = "/"
        pending += reversed(target.split("/"))
    return links, os.path.join(current, *reversed(pending)), crossed


def interpreter_of(path: str) -> str | None:
    """Return the interpreter that the first line of a script names, or None for each other file.

    The kernel opens the interpreter itself, in the exec of the script.  Complexity: one stat, and one read of a file.
    """
    try:
        if not stat.S_ISREG(os.stat(path).st_mode):
            return None
        with open(path, "rb") as handle:
            head = handle.read(SCRIPT_HEAD)
    except OSError, ValueError:
        return None
    words = head.partition(b"\n")[0].removeprefix(SCRIPT_MARK).split(None, 1) if head.startswith(SCRIPT_MARK) else []
    return os.fsdecode(words[0]) if words else None


def is_runtime(path: str, roots: Sequence[str]) -> bool:
    """Return True when a path is a runtime root, or a path in one (the classes of a read)."""
    return path in roots or path.startswith(tuple(f"{root}/" for root in roots))


def runtime_roots(environment: Mapping[str, str]) -> tuple[str, ...]:
    """Return the runtime roots of a test: RUNTIME_ROOTS, its TMPDIR, the root of the caches and the directory of ccache.

    Args:
        environment: The environment of the test
    """
    roots = list(RUNTIME_ROOTS)
    scratch = environment.get(TMPDIR, "")
    if os.path.isabs(scratch):
        roots.append(os.path.realpath(scratch).rstrip("/") or "/")
    caches = cache_root.base_root(environment)
    if caches is not None:
        roots.append(os.path.realpath(caches).rstrip("/") or "/")
    named = environment.get(CCACHE_DIR, "")
    compiler_cache = named if os.path.isabs(named) else os.path.join(cache_root.user_cache_home(environment), "ccache")
    roots.append(os.path.realpath(compiler_cache).rstrip("/") or "/")
    return tuple(roots)


def classify(events: Mapping[tuple[str, str], str], roots: Sequence[str]) -> tuple[tuple[Entry, ...], bool]:
    """Return the entries of the paths of a trace, and True when each key part is settled (the classes of a read).

    Args:
        events: The signature at its first stop of each kind and path of the trace
        roots: The runtime roots of the test

    Returns:
        The entries, sorted by kind and path, and True when no key part changed while the test ran.  An entry with a
        path in no runtime root holds the real path, and each link on the way has an entry of its own.  Complexity:
        one follow() and one signature of each path, O(n log n) for n paths because of the sort
    """
    found: dict[tuple[str, str], Entry] = {}
    known: dict[str, str] = {}
    is_settled = True
    for (stopped, path), first in sorted(events.items()):
        kind = stopped
        if is_runtime(path, roots):
            entry = Entry(kind, FACT, first, NOT_MEASURED, path)
        elif kind == LINK:
            end = link_signature(path)
            entry = Entry(LINK, FACT if (first == ABSENT) != (end == ABSENT) else KEY, first, end, path)
            is_settled = is_settled and (entry.role == FACT or first == end)
        else:
            links, resolved, crossed = follow(path, known)
            for link in links:
                if not is_runtime(link, roots):
                    found.setdefault((LINK, link), Entry(LINK, KEY, known[link], known[link], link))
            for folder in crossed:
                if (PROBE, folder) not in found and not is_runtime(folder, roots):
                    state = signature(folder, is_probe=True)
                    found[PROBE, folder] = Entry(PROBE, KEY, state, state, folder)
            end = state_of(kind, resolved)
            is_directory = end.startswith(DIRECTORY_SIGNATURE)
            if kind == READ and is_directory:
                kind, end = PROBE, DIRECTORY_SIGNATURE
                first = DIRECTORY_SIGNATURE if first.startswith(DIRECTORY_SIGNATURE) else first
            is_fact = (
                is_runtime(resolved, roots)
                or end.startswith(OTHER_SIGNATURE)
                or (kind == LIST and not is_directory)
                or (first == ABSENT) != (end == ABSENT)
            )
            entry = Entry(kind, FACT if is_fact else KEY, first, end, resolved)
            is_settled = is_settled and (is_fact or first == end)
        found.setdefault((entry.kind, entry.path), entry)
    shown = shown_paths(found.values())
    return tuple(found[key] for key in sorted(found) if key[0] != PROBE or key[1] not in shown), is_settled


def shown_paths(entries: Iterable[Entry]) -> set[str]:
    """Return each path for which a probe tells nothing more: a file that is a key part, and each directory above one.

    Complexity: linear in the parts of the paths.
    """
    shown: set[str] = set()
    for entry in entries:
        if entry.role != KEY or entry.end in (ABSENT, UNKNOWN):
            continue
        path = os.path.dirname(entry.path) if entry.kind in (PROBE, LINK) else entry.path
        while path not in shown:
            shown.add(path)
            path = os.path.dirname(path)
    return shown


def escaped(text: str) -> str:
    """Return a word or a path of a read set with each backslash, tab and line break escaped (the record)."""
    return text.replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n")


def unescaped(text: str) -> str | None:
    """Return the text of an escaped word or path, or None when an escape is not one of ESCAPES.

    A text with no backslash has no escape, and the function returns it with no loop.  Complexity: linear in the length
    of the text.
    """
    if "\\" not in text:
        return text
    parts: list[str] = []
    index = 0
    while index < len(text):
        char = text[index]
        if char != "\\":
            parts.append(char)
            index += 1
            continue
        meaning = ESCAPES.get(text[index + 1 : index + 2])
        if meaning is None:
            return None
        parts.append(meaning)
        index += 2
    return "".join(parts)


def record_text(read_set: ReadSet) -> str:
    """Return the text of a read set (the record)."""
    lines = [
        FORMAT,
        f"version {read_set.version}",
        f"status {read_set.status}",
        f"settled {'yes' if read_set.is_settled else 'no'}",
        "\t".join(["command", *(escaped(word) for word in read_set.command)]),
    ]
    lines += [
        "\t".join((entry.kind, entry.role, entry.first, entry.end, escaped(entry.path))) for entry in read_set.entries
    ]
    return "\n".join(lines) + "\n"


def write(path: str, read_set: ReadSet) -> None:
    """Write a read set at a path, through a scratch file and a rename (assay.core.record, the write).

    Raises:
        OSError: If the read set cannot be written
    """
    cost_record.write_text(path, record_text(read_set))


def head_value(line: str, word: str) -> str | None:
    """Return the value of a head line `WORD VALUE` of a read set, or None for a line of a different word."""
    found, separator, value = line.partition(" ")
    return value if separator and found == word else None


def entry_of(line: str) -> Entry | None:
    """Return the entry of one line of a read set, or None for a line that is not an entry (the record)."""
    cells = line.split("\t")
    if len(cells) != 5 or cells[0] not in KINDS or cells[1] not in ROLES:
        return None
    path = unescaped(cells[4])
    return Entry(cells[0], cells[1], cells[2], cells[3], path) if path else None


def read(path: str, known: dict[str, Entry | None] | None = None) -> ReadSet | None:
    """Return the read set at a path, or None when the file is not there or does not have the shape of the record.

    Args:
        path: The path of the read set
        known: The entry_of() of each line of an earlier call, which the function reads and fills, or None.  A caller
            that reads the sets of many tests gives one, because most lines stand in more than one set

    Complexity: linear in the length of the file.
    """
    try:
        with open(path, encoding="utf-8", errors="surrogateescape") as handle:
            return parse(handle.read(), known)
    except OSError:
        return None


def parse(text: str, known: dict[str, Entry | None] | None = None) -> ReadSet | None:
    """Return the read set of the text of a record, or None for a text of a different shape.  read() gives `known`.

    Complexity: linear in the length of the text.
    """
    parsed = {} if known is None else known
    lines = text.splitlines()
    if len(lines) < 5 or lines[0] != FORMAT:
        return None
    version = head_value(lines[1], "version")
    status = head_value(lines[2], "status")
    settled = head_value(lines[3], "settled")
    command_cells = lines[4].split("\t")
    words = [unescaped(cell) for cell in command_cells[1:]]
    for line in lines[5:]:
        if line not in parsed:
            parsed[line] = entry_of(line)
    entries = [parsed[line] for line in lines[5:]]
    has_heads = version is not None and settled in ("yes", "no") and command_cells[0] == "command"
    if not has_heads or status is None or not status.removeprefix("-").isdigit():
        return None
    kept_words = [word for word in words if word is not None]
    kept_entries = [entry for entry in entries if entry is not None]
    if len(kept_words) != len(words) or len(kept_entries) != len(entries):
        return None
    return ReadSet(version or "", int(status), settled == "yes", kept_words, kept_entries)


def remove(path: str) -> None:
    """Remove a read set, when the file is there."""
    try:
        os.unlink(path)
    except FileNotFoundError:
        pass


class Plan:
    """One traced run of a test: the tracer of the run, and the read set that the launcher writes after it."""

    __slots__ = ("command", "path", "tracer", "version")

    def __init__(self, path: str, tracer: Tracer, version: str, command: Sequence[str]) -> None:
        """Hold the path of the read set, the tracer, the version of the run and its command."""
        self.path = path
        self.tracer = tracer
        self.version = version
        self.command = tuple(command)

    def save(self, status: int) -> None:
        """Write the read set of the run, or remove the read set when the host gave no trace.

        The read set of a trace that is not complete is not settled, so `loop test` runs the test each time.
        assay.loop.tracer gives the conditions of such a trace (the end).

        Raises:
            OSError: If the read set cannot be written
        """
        if not self.tracer.has_trace:
            remove(self.path)
            return
        entries, is_settled = classify(self.tracer.events, self.tracer.roots)
        is_whole = is_settled and self.tracer.is_complete
        write(self.path, ReadSet(self.version, status, is_whole, self.command, entries))


def plan(build_dir: str, name: str, command: Sequence[str], version: str, is_far: bool = False) -> Plan | None:
    """Return the plan of a traced run of a test, or None when its read set is current (the retrace).

    Args:
        build_dir: The build directory of the test
        name: The name of the test
        command: The command of the test, after the options of the launcher
        version: The version of the run: the command, the clean environment and the files of the command
        is_far: True for a run on the far host of the farm (assay.loop.far_guard)

    Complexity: one read of the read set, and one signature of each of its key parts.
    """
    path = read_set_file(build_dir, name)
    earlier = read(path)
    is_current = (
        earlier is not None
        and earlier.version == version
        and earlier.command == tuple(command)
        and earlier.status == 0
        and earlier.is_settled
        and earlier.is_current()
    )
    if is_current:
        return None
    from assay.loop import tracer as call_tracer

    tracer = call_tracer.make_tracer(runtime_roots(os.environ), is_far)
    if tracer is None:
        remove(path)
        return None
    return Plan(path, tracer, version, command)
