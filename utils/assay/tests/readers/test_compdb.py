"""The test of the reader of the compile database (assay.readers.compdb).

`guard selftest tests.readers.test_compdb` runs the test.  Each case prints
one line.  Exit 0 when each case holds, else 1.
"""

import shlex
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

from assay.readers import compdb


def refused(build_dir: Path, error: type[compdb.CompdbError], read: Callable[[Path], object] = compdb.entries) -> str:
    """Return the message of the error that a read raises, or an empty text when the read raises no such error."""
    try:
        read(build_dir)
    except error as problem:
        return str(problem)
    return ""


def read_cases(expect: Callable[[str, bool], None], build: Path) -> None:
    """Check the entries of a planted database: the paths, the command, the arguments and the output."""
    compdb.plant(build, [
        {"directory": "/b", "file": "/r/src/a.cpp", "output": "src/CMakeFiles/a.dir/a.cpp.o",
         "command": "g++ -DNAME=\"a b\" -o src/CMakeFiles/a.dir/a.cpp.o -c /r/src/a.cpp"},
        {"directory": "/b/sub", "file": "b.cpp", "arguments": ["g++", "-c", "b.cpp"]},
        {"directory": "/b", "file": "/r/c.cpp", "output": "x/../c.o", "command": "g++ -c /r/c.cpp"}])
    first, second, third = compdb.entries(build)
    expect("an entry gives its file, its directory and its absolute output",
           first.file == "/r/src/a.cpp" and first.directory == "/b"
           and first.output == "/b/src/CMakeFiles/a.dir/a.cpp.o")
    expect("argv() splits the command line with its shell quotes",
           first.argv() == ("g++", "-DNAME=a b", "-o", "src/CMakeFiles/a.dir/a.cpp.o", "-c", "/r/src/a.cpp"))
    expect("a list of arguments gives argv() and a command line, and a relative file joins its directory",
           second.argv() == ("g++", "-c", "b.cpp") and second.command == "g++ -c b.cpp"
           and second.file == "/b/sub/b.cpp" and second.output is None)
    expect("the output is normalized", third.output == "/b/c.o")
    expect("two reads give equal entries", compdb.entries(build) == (first, second, third))
    expect("database_file() names the file of the reader", compdb.database_file(build).is_file())
    samples = ["g++ -I/a  -DX=1\t-c a.cpp -o a.o", 'g++ -DP=\\"/x y\\" -c a.cpp', "g++ '-Dq=a b' -c a.cpp",
               "g++ -DE=a\\ b -c a.cpp"]
    expect("argv() splits each command line as shlex.split does, also on the path with no quote",
           all(compdb.CompileEntry("/a.cpp", "/", None, sample).argv() == tuple(shlex.split(sample))
               for sample in samples))


def word_cases(expect: Callable[[str, bool], None]) -> None:
    """Check words_with(): the words of argv() that start with a prefix, on each path of the split."""
    samples = ["g++ -Dx=1 -c a.cpp -Dx=2", "-Dx=3\tg++ -DDx=4 --Dx=5", "g++ '-Dx=a b' -c a.cpp", "g++ -c a.cpp",
               "g++ -Dx=a\\ b -Dx="]
    entries = [compdb.CompileEntry("/a.cpp", "/", None, sample) for sample in samples]
    entries.append(compdb.CompileEntry("/a.cpp", "/", None, "g++ '-Dx=a b'", ("g++", "-Dx=a b")))
    found = [entry.words_with("-Dx=") for entry in entries]
    expect("words_with() gives the words of argv() with the prefix, and no word that holds it at a later place",
           found == [tuple(word for word in entry.argv() if word.startswith("-Dx=")) for entry in entries]
           and found[0] == ("-Dx=1", "-Dx=2") and found[1] == ("-Dx=3",) and found[2] == ("-Dx=a b",))


def kept_cases(expect: Callable[[str, bool], None], build: Path) -> None:
    """Check kept_read(): one read in a block, a new read after a change of each file, and no result after the block."""
    template, output = "/b/fixture-templates/family.cpp", "family.o"
    row = {"directory": "/b", "file": template, "output": output, "command": f"g++ -o {output} -c {template}"}
    listed = compdb.fixture_list(build)
    listed.unlink(missing_ok=True)
    compdb.plant(build, [row])
    expect("two reads outside a block are two results", compdb.entries(build) is not compdb.entries(build))
    with compdb.kept_read():
        first = compdb.entries(build)
        with compdb.kept_read():
            inner = compdb.entries(build)
        expect("two reads in a block give one result, also after an inner block",
               inner is first and compdb.entries(build) is first)
        listed.write_text(f"{template}\t/r/neg/neg_one.cpp\n", encoding="utf-8")
        with_list = compdb.entries(build)
        compdb.plant(build, [row, {**row, "file": "/r/b.cpp"}])
        with_row = compdb.entries(build)
        expect("a change of the fixture list and a change of the database each give a new read in the block",
               (len(first), len(with_list), len(with_row)) == (1, 2, 3))
        compdb.database_file(build).unlink()
        expect("a database that goes away in the block is an error",
               "does not exist" in refused(build, compdb.MissingDatabase))
        compdb.plant(build, [row])
        last = compdb.entries(build)
    expect("the end of the block drops the result", compdb.entries(build) is not last and compdb.entries(build) == last)
    listed.unlink()


def archive_cases(expect: Callable[[str, bool], None], build: Path) -> None:
    """Check root_archives(): the libraries of the root CMakeLists.txt with an archive, and no other file."""
    outputs = ("CMakeFiles/base.dir/src/a.cpp.o", "CMakeFiles/base.dir/src/b.cpp.o", "CMakeFiles/program.dir/c.cpp.o",
               "test/CMakeFiles/inner.dir/d.cpp.o", "CMakeFiles/also.dir/e.cpp.o")
    compdb.plant(build, [{"directory": str(build), "file": f"/r/{index}.cpp", "output": output, "command": "g++ -c x"}
                         for index, output in enumerate(outputs)])
    for name in ("libbase.a", "libalso.a", "libinner.a", "libstale.a"):
        (build / name).touch()
    expect("root_archives() names the archive of each library of the root, and no archive of an old or inner target",
           compdb.root_archives(build, compdb.entries(build)) == [build / "libalso.a", build / "libbase.a"])


def fixture_cases(expect: Callable[[str, bool], None], build: Path) -> None:
    """Check the compile of each fixture: the command of its template, and the refusal of a list with no template."""
    template = "/b/fixture-templates/family.cpp"
    output = "test/CMakeFiles/family.dir/__/fixture-templates/family.cpp.o"
    compdb.plant(build, [
        {"directory": "/b", "file": "/r/a.cpp", "output": "a.o", "command": "g++ -o a.o -c /r/a.cpp"},
        {"directory": "/b", "file": template, "output": output,
         "command": f"g++ '-DNAME=a b' -O1 -o {output} -c {template}"}])
    plain = compdb.entries(build)
    expect("a build with no fixture list gives the compiles of the file only", len(plain) == 2)
    listed = compdb.fixture_list(build)
    listed.write_text(f"{template}\t/r/neg/neg_one.cpp\n{template}\t/r/neg/neg_two.cpp\n", encoding="utf-8")
    found = compdb.entries(build)
    first = found[2] if len(found) == 4 else None
    expect("the list gives one compile for each fixture, after the compiles of the file", found[:2] == plain
           and [entry.file for entry in found[2:]] == ["/r/neg/neg_one.cpp", "/r/neg/neg_two.cpp"])
    expect("a fixture has the command and the directory of its template, with its own source and object",
           first is not None and first.directory == "/b" and first.output is not None
           and first.output.endswith("/neg_one.o") and first.output != found[3].output
           and first.argv() == ("g++", "-DNAME=a b", "-O1", "-o", first.output, "-c", "/r/neg/neg_one.cpp")
           and tuple(shlex.split(first.command)) == first.argv())
    expect("the reader splits the command of no fixture before a caller asks for its words",
           all(entry.arguments is None for entry in found[2:]))
    expect("sources() gives the file of each entry, of the compiles and of the fixtures",
           compdb.sources(build) == {entry.file for entry in found} and len(found) == 4)
    listed.write_text(f"{template}\t/r/neg/neg one's.cpp\n", encoding="utf-8")
    quoted = compdb.entries(build)[2]
    expect("a fixture whose name needs quotes stays one word of its command, and so does its object",
           quoted.argv()[-1] == "/r/neg/neg one's.cpp" and quoted.output in quoted.argv()
           and len(quoted.argv()) == 7)
    for text, label in (("/b/other.cpp\t/r/neg/neg_one.cpp\n", "a template with no compile"),
                        (f"{template} /r/neg/neg_one.cpp\n", "a line with no tab"),
                        (f"{template}\t\n", "a line with no fixture")):
        listed.write_text(text, encoding="utf-8")
        message = refused(build, compdb.CompdbError)
        expect(f"the reader refuses {label}, and names the line, also when it reads only the sources",
               f"{listed}:1:" in message and message == refused(build, compdb.CompdbError, compdb.sources))
    compdb.plant(build, [{"directory": "/b", "file": template, "output": output,
                          "command": f"g++ -include{template} -o {output} -c {template}"}])
    listed.write_text(f"{template}\t/r/neg/neg_one.cpp\n", encoding="utf-8")
    expect("the reader refuses a template with its source inside a different word",
           "inside the word" in refused(build, compdb.CompdbError))
    listed.unlink()


def error_cases(expect: Callable[[str, bool], None], build: Path) -> None:
    """Check each refusal: a missing file, a file that is not JSON, the wrong top level and a malformed compile."""
    compdb.database_file(build).unlink(missing_ok=True)
    message = refused(build, compdb.MissingDatabase)
    expect("a missing database is MissingDatabase, which names the file and the command that writes it",
           "does not exist" in message and str(build) in message and "cmake --preset" in message)
    for text, label in (("[{]", "a file that is not JSON"), ('{"a": 1}', "a top level that is no array"),
                        ('[{"directory": "/b"}]', "a compile with no file"),
                        ('[{"directory": "/b", "file": "a.cpp"}]', "a compile with no command"),
                        ('[{"directory": "/b", "file": "a.cpp", "command": "g++", "output": 3}]',
                         "an output that is not a text"),
                        ("[7]", "an item that is not an object")):
        compdb.plant(build, text)
        message = refused(build, compdb.CompdbError)
        expect(f"the reader refuses {label}, and names the file", bool(message) and str(build) in message
               and not isinstance(refused_error(build), compdb.MissingDatabase))
    compdb.plant(build, '[{"directory": "/b", "file": "a.cpp", "command": "g++ \'open"}]')
    entry = compdb.entries(build)[0]
    try:
        entry.argv()
        expect("argv() refuses a command line with an open quote", False)
    except ValueError:
        expect("argv() refuses a command line with an open quote", True)


def refused_error(build_dir: Path) -> compdb.CompdbError | None:
    """Return the error that a read raises, or None."""
    try:
        compdb.entries(build_dir)
    except compdb.CompdbError as problem:
        return problem
    return None


def main(argv: list[str]) -> int:
    """Run each case, and print one line for each.

    Returns:
        0 when each case holds, 1 when a case fails, 2 for a usage error
    """
    if argv:
        print("usage: guard selftest tests.readers.test_compdb", file=sys.stderr)
        return 2
    failures: list[str] = []

    def expect(name: str, holds: bool) -> None:
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            failures.append(name)

    with tempfile.TemporaryDirectory(prefix="assay-compdb-") as scratch:
        read_cases(expect, Path(scratch))
        word_cases(expect)
        kept_cases(expect, Path(scratch))
        archive_cases(expect, Path(scratch))
        fixture_cases(expect, Path(scratch))
        error_cases(expect, Path(scratch))
    if failures:
        print(f"tests.readers.test_compdb: FAILED, {len(failures)} case(s) did not hold")
        return 1
    print("tests.readers.test_compdb: every case holds.")
    return 0
