"""compdb — the compile database of a build directory: one entry for each compile.

Input
    CMake writes BUILD_DIR/compile_commands.json at each configure, because
    the root CMakeLists.txt sets CMAKE_EXPORT_COMPILE_COMMANDS.  The file is
    a JSON array.  Each object names one compile: "directory" (the working
    directory of the compile), "file" (the source), "output" (the object,
    relative to the directory) and "command" (one line with shell quotes) or
    "arguments" (a list of words).  CMake 3.20 or a subsequent version writes
    "output", and CMake writes "command" and no "arguments".

What the reader gives
    entries(build_dir) gives each compile as a CompileEntry, in the order of
    the file.  The file and the output are absolute: a relative path joins
    the directory of its compile, and the output is normalized.  The output
    is None when the object names none.  argv() of an entry splits the
    command with shlex only when the caller asks, because a split of each of
    thousands of commands costs most of the time of a read.
    database_file(build_dir) gives the path of the file, for a check of its
    stat fields.  root_archives() gives the archives of the libraries of the
    root CMakeLists.txt, with no listing of the build.  plant() writes a
    planted database for a test, as rows or as text.

Kept read
    A read of the database of this tree costs approximately 0.15 s, and a
    check of the census needs it at nine places.  In a block of kept_read(),
    entries() keeps its last result with the stat fields of the two files,
    and it reads them again only after a change.  Outside such a block it
    keeps nothing, because the result holds tens of megabytes and a server
    of `loop ahead` lives for a full round.

Compiles of the fixtures
    CMake has no target for a negative fixture, so the file has no object for
    it (cmake/NegativeFixtures.cmake).  The configure writes the fixture list,
    BUILD_DIR/fixture-list.txt.  Each line holds the source of a compile
    template, a tab and the source of a fixture.  entries() gives one more
    CompileEntry for each line, after the compiles of the file: the entry of
    the template, with the source and the object of the fixture in place of
    those of the template.  No build makes that object.  A build directory
    with no fixture list has no such compile.  fixture_list(build_dir) gives
    the path of the list, for a check of its stat fields.

Errors
    CompdbError names the file and the command that writes it.  A line of the
    fixture list whose template has no compile is such an error, because a
    fixture with no compile would leave each census in silence.
    MissingDatabase, a subclass, says that the file does not exist.

Complexity: linear in the size of the file.
"""

import _thread
import json
import os

TYPE_CHECKING = False
if TYPE_CHECKING:
    from collections.abc import Container, Iterable, Mapping
    from pathlib import Path

DATABASE_NAME = "compile_commands.json"
FIXTURE_LIST_NAME = "fixture-list.txt"
# The marks that stand for the source and the object in the command of a compile template.  No path of the tree and no
# option of a compile holds a control character.
SOURCE_MARK = "\x01"
OUTPUT_MARK = "\x02"
WRITER = "CMake writes it at each configure of the build directory, for example `cmake --preset default`"


# The stat fields of the two files of a read: a change of a file changes one of them.  None stands for no file.
type ReadKey = tuple[str, *tuple[tuple[int, int, int] | None, ...]]


class CompdbError(Exception):
    """The compile database of a build directory cannot be read, or an object of it is not a compile."""


class MissingDatabase(CompdbError):
    """The build directory holds no compile database."""


class CompileEntry:
    """One compile of the database.

    `command` is the line of the compile, and `arguments` holds the words
    when the database gives a list.  `file` and `output` are absolute paths
    as texts, because a Path for each of thousands of entries costs more
    than the JSON parse of the file.  The class has __slots__ and is no
    dataclass, because `loop fixture` reads the database and the import of
    dataclasses costs approximately 6 ms (-X importtime on the build host).
    """

    __slots__ = ("arguments", "command", "directory", "file", "output")

    def __init__(self, file: str, directory: str, output: str | None, command: str,
                 arguments: tuple[str, ...] | None = None) -> None:
        """Hold the parts of one compile."""
        self.file = file
        self.directory = directory
        self.output = output
        self.command = command
        self.arguments = arguments

    def __eq__(self, other: object) -> bool:
        """Two entries are equal when each part is equal."""
        if not isinstance(other, CompileEntry):
            return NotImplemented
        return (self.file, self.directory, self.output, self.command, self.arguments) == (
            other.file, other.directory, other.output, other.command, other.arguments)

    def __hash__(self) -> int:
        """Hash each part."""
        return hash((self.file, self.directory, self.output, self.command, self.arguments))

    def __repr__(self) -> str:
        """Return the entry for a message."""
        return f"CompileEntry(file={self.file!r}, output={self.output!r})"

    def argv(self) -> tuple[str, ...]:
        """Return the words of the compile command, as a POSIX shell splits the line.

        A line with no quote and no backslash splits at white space, which
        is what shlex.split gives for it, at a small part of the cost.  Most
        lines of the tree have no quote.

        Raises:
            ValueError: If the command line does not obey the shell quoting rules
        """
        if self.arguments is not None:
            return self.arguments
        if "'" not in self.command and '"' not in self.command and "\\" not in self.command:
            return tuple(self.command.split())
        import shlex

        return tuple(shlex.split(self.command))

    def words_with(self, prefix: str) -> tuple[str, ...]:
        """Return each word of the compile command that starts with a prefix, as argv() splits the command.

        A command with no quote needs no split: the word starts after a white space and ends at the next one.
        Complexity: linear in the length of the command.

        Raises:
            ValueError: If the command line does not obey the shell quoting rules
        """
        if prefix not in self.command:
            return ()
        if self.arguments is not None or any(mark in self.command for mark in "'\"\\"):
            return tuple(word for word in self.argv() if word.startswith(prefix))
        found: list[str] = []
        start = self.command.find(prefix)
        while start >= 0:
            if start == 0 or self.command[start - 1].isspace():
                found.append(self.command[start:].split(None, 1)[0])
            start = self.command.find(prefix, start + 1)
        return tuple(found)


def database_file(build_dir: Path) -> Path:
    """Return the path of the compile database of a build directory, which can be absent."""
    return build_dir / DATABASE_NAME


def fixture_list(build_dir: Path) -> Path:
    """Return the path of the fixture list of a build directory, which can be absent (the compiles of the fixtures)."""
    return build_dir / FIXTURE_LIST_NAME


class FixtureTemplate:
    """The compile of one family of fixtures, with a mark in place of its source and of its object.

    A build has thousands of fixtures and some tens of templates.  The constructor splits the command of the template
    one time, and entry() only puts two texts into it.
    """

    __slots__ = ("directory", "objects", "text")

    def __init__(self, compile_entry: CompileEntry) -> None:
        """Keep the directory of a compile, the directory of its object, and its command with the two marks.

        Complexity: linear in the length of the command.

        Raises:
            CompdbError: If a word of the command holds the source and more text, or a mark, or no word is the source
            ValueError: If the command line does not obey the shell quoting rules
        """
        import shlex

        file, output = compile_entry.file, compile_entry.output
        words: list[str] = []
        is_output = False
        for word in compile_entry.argv():
            if is_output and output is not None:
                words.append(OUTPUT_MARK)
            elif word == file:
                words.append(SOURCE_MARK)
            elif file in word:
                raise CompdbError(f"the compile template {file} has its source inside the word {word!r}")
            elif SOURCE_MARK in word or OUTPUT_MARK in word:
                raise CompdbError(f"the compile template {file} has a control character in the word {word!r}")
            else:
                words.append(shlex.quote(word))
            is_output = word == "-o"
        if SOURCE_MARK not in words:
            raise CompdbError(f"no word of the compile template {file} is its source")
        self.directory = compile_entry.directory
        self.objects = None if output is None else os.path.dirname(output)
        self.text = " ".join(words)

    def entry(self, source: str) -> CompileEntry:
        """Return the compile of the fixture `source`: the compile of the template, with its own source and object.

        The object stands beside the object of the template, with the name of the fixture.  argv() of the entry splits
        the command when a caller asks, as for each compile of the file.
        """
        import shlex

        name = os.path.splitext(os.path.basename(source))[0]
        output = None if self.objects is None else os.path.join(self.objects, f"{name}.o")
        text = self.text.replace(SOURCE_MARK, shlex.quote(source))
        if output is not None:
            text = text.replace(OUTPUT_MARK, shlex.quote(output))
        return CompileEntry(source, self.directory, output, text)


def listed_fixtures(build_dir: Path, files: Container[str]) -> list[tuple[str, str]]:
    """Return the template and the source of each line of the fixture list, in the order of the list.

    `files` holds the source of each compile of the database.  Complexity: linear in the lines of the list.

    Raises:
        CompdbError: If the list cannot be read, or a line has no template with a compile
    """
    path = fixture_list(build_dir)
    try:
        lines = path.read_text(encoding="utf-8", errors="surrogateescape").splitlines()
    except FileNotFoundError:
        return []
    except OSError as problem:
        raise CompdbError(f"{path} cannot be read: {problem}") from None
    found: list[tuple[str, str]] = []
    for number, line in enumerate(lines, 1):
        template, separator, source = line.partition("\t")
        if not separator or not source or template not in files:
            raise CompdbError(f"{path}:{number}: the line names no compile template with a compile.  Configure again")
        found.append((template, source))
    return found


def fixture_entries(build_dir: Path, compiles: Iterable[CompileEntry]) -> list[CompileEntry]:
    """Return the compile of each fixture of the fixture list, in the order of the list (the compiles of the fixtures).

    Complexity: linear in the compiles and in the lines of the list.

    Raises:
        CompdbError: As listed_fixtures()
    """
    by_file = {entry.file: entry for entry in compiles}
    templates: dict[str, FixtureTemplate] = {}
    found: list[CompileEntry] = []
    for template, source in listed_fixtures(build_dir, by_file):
        if template not in templates:
            templates[template] = FixtureTemplate(by_file[template])
        found.append(templates[template].entry(source))
    return found


def absolute(directory: str, path: str, normalize: bool) -> str:
    """Return a path of the database as an absolute path: a relative path joins the directory of its compile."""
    joined = path if path.startswith("/") else os.path.join(directory, path)
    return os.path.normpath(joined) if normalize else joined


def entry_of(row: object, index: int, shown: str) -> CompileEntry:
    """Return the entry of one object of the database.

    Raises:
        CompdbError: If the object has no text directory or file, or neither a command nor a list of arguments
    """
    if not isinstance(row, dict):
        raise CompdbError(f"{shown}: the item {index} is not an object.  {WRITER}")
    directory, file, output = row.get("directory"), row.get("file"), row.get("output")
    command, arguments = row.get("command"), row.get("arguments")
    if not isinstance(directory, str) or not isinstance(file, str):
        raise CompdbError(f"{shown}: the item {index} has no text directory and file.  {WRITER}")
    if output is not None and not isinstance(output, str):
        raise CompdbError(f"{shown}: the output of the item {index} is not a text.  {WRITER}")
    words: tuple[str, ...] | None = None
    if isinstance(arguments, list) and all(isinstance(word, str) for word in arguments):
        words = tuple(arguments)
        if not isinstance(command, str):
            import shlex

            command = shlex.join(words)
    if not isinstance(command, str):
        raise CompdbError(f"{shown}: the item {index} has no command and no list of arguments.  {WRITER}")
    return CompileEntry(absolute(directory, file, normalize=False), directory,
                        None if output is None else absolute(directory, output, normalize=True), command, words)


class KeptRead:
    """The block in which entries() keeps its last result (the kept read).  A block can stand in another one.

    The lock lets a second thread wait for the read of the first one, in place of a read of its own.
    """

    __slots__ = ("depth", "last", "lock")

    def __init__(self) -> None:
        """Start with no open block and no result."""
        self.lock = _thread.allocate_lock()
        self.depth = 0
        self.last: tuple[ReadKey, tuple[CompileEntry, ...]] | None = None

    def __enter__(self) -> None:
        """Open a block."""
        with self.lock:
            self.depth += 1

    def __exit__(self, *_: object) -> None:
        """Close a block, and drop the result at the end of the outer one."""
        with self.lock:
            self.depth -= 1
            if self.depth == 0:
                self.last = None


_KEPT = KeptRead()


def kept_read() -> KeptRead:
    """Return the context manager of a block in which entries() keeps its last result (the kept read)."""
    return _KEPT


def read_key(build_dir: Path) -> ReadKey:
    """Return the build directory with the inode, the size and the time of change of each of the two files."""
    fields: list[tuple[int, int, int] | None] = []
    for path in (database_file(build_dir), fixture_list(build_dir)):
        try:
            info = os.stat(path)
        except OSError:
            fields.append(None)
        else:
            fields.append((info.st_ino, info.st_size, info.st_ctime_ns))
    return (os.fspath(build_dir), *fields)


def entries(build_dir: Path) -> tuple[CompileEntry, ...]:
    """Return each compile of the database of a build directory in the order of the file, and then of each fixture.

    In a block of kept_read(), a second call for the same files gives the result of the first one.  Complexity: the
    cost of read_entries(), or two stats for a kept result.

    Raises:
        MissingDatabase: As read_entries()
        CompdbError: As read_entries()
    """
    with _KEPT.lock:
        if _KEPT.depth > 0:
            # The key comes before the read, so a change during the read gives a new read at the next call.
            key = read_key(build_dir)
            if _KEPT.last is None or _KEPT.last[0] != key:
                _KEPT.last = (key, read_entries(build_dir))
            return _KEPT.last[1]
    return read_entries(build_dir)


def sources(build_dir: Path) -> frozenset[str]:
    """Return the source of each compile and of each fixture of a build directory: the `file` of each entry.

    The function makes no command for a fixture, which is most of the cost of entries() for a build of this tree.
    Complexity: linear in the size of the file and of the fixture list.

    Raises:
        MissingDatabase: As read_entries()
        CompdbError: As read_entries()
    """
    files = {entry.file for entry in read_compiles(build_dir)}
    return frozenset(files.union(source for _, source in listed_fixtures(build_dir, files)))


def read_entries(build_dir: Path) -> tuple[CompileEntry, ...]:
    """Read each compile of the database of a build directory in the order of the file, and then of each fixture.

    Complexity: linear in the size of the file and of the fixture list.

    Raises:
        MissingDatabase: As read_compiles()
        CompdbError: As read_compiles() and listed_fixtures()
    """
    compiles = read_compiles(build_dir)
    return (*compiles, *fixture_entries(build_dir, compiles))


def read_compiles(build_dir: Path) -> list[CompileEntry]:
    """Read each compile of the database of a build directory in the order of the file, with no fixture.

    Complexity: linear in the size of the file.

    Raises:
        MissingDatabase: If the build directory holds no compile database
        CompdbError: If the database cannot be read, is not a JSON array, or holds an object that is not a compile
    """
    path = database_file(build_dir)
    try:
        text = path.read_text(encoding="utf-8", errors="surrogateescape")
    except FileNotFoundError:
        raise MissingDatabase(f"{path} does not exist.  {WRITER}") from None
    except OSError as problem:
        raise CompdbError(f"{path} cannot be read: {problem}") from None
    try:
        rows = json.loads(text)
    except ValueError as problem:
        raise CompdbError(f"{path} cannot be read: it is not JSON ({problem}).  {WRITER}") from None
    if not isinstance(rows, list):
        raise CompdbError(f"{path} cannot be read: the top level is not an array of compiles.  {WRITER}")
    return [entry_of(row, index, str(path)) for index, row in enumerate(rows)]


def root_archives(build_dir: Path, compiles: Iterable[CompileEntry]) -> list[Path]:
    """Return the archive of each library of the root CMakeLists.txt that the build made, sorted by its name.

    The objects of such a library are in CMakeFiles/TARGET.dir of the build, and its archive is libTARGET.a.  The
    function does not list the build directory.  Other tests make and remove files there at the same time, so the read
    set of a test that lists it does not settle (assay.loop.readset), and `loop test` runs that test on each call.
    Complexity: linear in the compiles.
    """
    start = f"{build_dir}/CMakeFiles/"
    objects = (item.output.removeprefix(start) for item in compiles if item.output and item.output.startswith(start))
    targets = {path.partition("/")[0].removesuffix(".dir") for path in objects}
    return [path for target in sorted(targets) if (path := build_dir / f"lib{target}.a").is_file()]


def plant(build_dir: Path, rows: Iterable[Mapping[str, object]] | str) -> Path:
    """Write a planted compile database into a directory, for a test, and return its path.

    Args:
        build_dir: The directory
        rows: The objects of the array, or the text of the whole file
    """
    path = database_file(build_dir)
    path.write_text(rows if isinstance(rows, str) else json.dumps([dict(row) for row in rows]), encoding="utf-8")
    return path
