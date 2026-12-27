"""The test of the read set of a test (assay.loop.readset).

`guard selftest tests.loop.test_readset` runs the test.  The cases write and read
planted read sets.  They take the signatures of planted files and directories,
and they give planted events to the classes of a read.  They also call plan()
for each condition of a retrace.  The scratch files are in the work root of
assay.core.cache, because /tmp is a runtime root.  Each case writes one line.
Exit 0 when each case holds, else 1.
"""

import os
import tempfile
from pathlib import Path

from assay.core import cache, cache_root, testing
from assay.loop import readset


def record_cases(expect: testing.Expect) -> None:
    """Write and read read sets, with escapes, and refuse each record of a different shape (the record)."""
    entries = (
        readset.Entry(readset.READ, readset.KEY, "f:1:2:3", "f:1:2:3", "/a/with\ttab"),
        readset.Entry(readset.LIST, readset.FACT, readset.NOT_MEASURED, readset.NOT_MEASURED, "/proc/self/fd"),
    )
    written = readset.ReadSet("00ff", -6, False, ["/b/test", "back\\slash", "line\nbreak"], entries)
    with tempfile.TemporaryDirectory(prefix="test-readset-") as scratch:
        path = os.path.join(scratch, "test-records", "x" + readset.SUFFIX)
        readset.write(path, written)
        expect("a written read set reads back equal, with each escape", readset.read(path) == written)
        expect("read_set_file() gives NAME.test.reads in test-records", readset.read_set_file(scratch, "x") == path)
        text = Path(path).read_text()
        damaged = (
            ("a different first line", text.replace(readset.FORMAT, "crucible-read-set 1")),
            ("a status that is not a number", text.replace("status -6", "status six")),
            ("a settled word that is not yes or no", text.replace("settled no", "settled maybe")),
            ("an entry of an unknown kind", text.replace("\nread\t", "\nwrite\t")),
            ("an escape that is not known", text.replace("\\t", "\\q")),
            ("no command line", "\n".join(text.splitlines()[:4]) + "\n"),
        )
        for label, damaged_text in damaged:
            Path(path).write_text(damaged_text)
            expect(f"read() refuses a read set with {label}", readset.read(path) is None)
        readset.remove(path)
        readset.remove(path)
        expect("remove() removes a read set, and a second remove changes nothing", readset.read(path) is None)


def signature_cases(expect: testing.Expect) -> None:
    """Take the signatures of a file, a directory, a pipe and a path with no file (the signature)."""
    with tempfile.TemporaryDirectory(prefix="test-readset-") as scratch:
        root = Path(scratch)
        item = root / "item.txt"
        item.write_text("one\n")
        first = readset.signature(str(item))
        expect(
            "a file gives its size, its time and its inode",
            first.startswith(readset.FILE_SIGNATURE) and first.split(":")[1] == "4",
        )
        os.utime(item, ns=(1, 1))
        timed = readset.signature(str(item))
        expect("a new time of a file gives a different signature", timed != first)
        item.chmod(0o755)
        expect(
            "the executable bit of a file changes its signature",
            readset.signature(str(item)) == timed + readset.EXECUTABLE_SIGNATURE,
        )
        listing = readset.signature(str(root))
        item.write_text("two\n")
        expect(
            "a directory gives the names in it, and a change of a file in it keeps its signature",
            listing.startswith(readset.DIRECTORY_SIGNATURE) and readset.signature(str(root)) == listing,
        )
        (root / "new.txt").write_text("")
        expect("a new name in a directory gives a different signature", readset.signature(str(root)) != listing)
        named = readset.signature(str(root))
        (root / readset.PYTHON_CACHE).mkdir()
        expect("the cache folder of Python gives no different signature", readset.signature(str(root)) == named)
        (root / readset.PYTHON_CACHE).rmdir()
        pipe = root / "pipe"
        os.mkfifo(pipe)
        expect("a pipe gives its type", readset.signature(str(pipe)).startswith(readset.OTHER_SIGNATURE))
        expect(
            "a path with no file gives ABSENT",
            readset.signature(str(root / "none")) == readset.ABSENT
            and readset.signature(str(item / "below")) == readset.ABSENT,
        )


def classify_cases(expect: testing.Expect) -> None:
    """Give planted events to classify() (the classes of a read)."""
    work = cache.work_root()
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="test-readset-", dir=work) as scratch:
        root = Path(os.path.realpath(scratch))
        runtime = root / "runtime"
        runtime.mkdir()
        kept, made, removed, missing = (root / name for name in ("kept.txt", "made.txt", "removed.txt", "missing"))
        kept.write_text("kept\n")
        made.write_text("made\n")
        roots = (str(runtime),)
        events = {
            (readset.READ, str(kept)): readset.signature(str(kept)),
            (readset.READ, str(made)): readset.ABSENT,
            (readset.READ, str(removed)): "f:1:2:3",
            (readset.READ, str(missing)): readset.ABSENT,
            (readset.READ, str(root)): readset.signature(str(root)),
            (readset.LIST, str(root)): readset.signature(str(root)),
            (readset.READ, str(runtime / "x")): readset.NOT_MEASURED,
            (readset.EXEC, os.path.join(str(root), ".", "kept.txt")): readset.signature(str(kept)),
        }
        entries, is_settled = readset.classify(events, roots)
        roles = {(entry.kind, entry.path): entry.role for entry in entries}
        expect(
            "a file that the test read and did not change is a key part, and the read set is settled",
            roles.get((readset.READ, str(kept))) == readset.KEY and is_settled,
        )
        expect(
            "a file that the test made, and a file that it removed, are facts",
            roles.get((readset.READ, str(made))) == readset.FACT
            and roles.get((readset.READ, str(removed))) == readset.FACT,
        )
        expect(
            "a path with no file at the first stop and at the end is a key part",
            roles.get((readset.READ, str(missing))) == readset.KEY,
        )
        expect(
            "an open of a directory that a listing or a file below it shows gives no entry, and the listing gives one",
            not any(kind == readset.PROBE for kind, _ in roles)
            and (readset.READ, str(root)) not in roles
            and roles.get((readset.LIST, str(root))) == readset.KEY,
        )
        expect(
            "a path in a runtime root is a fact, which the launcher does not stat",
            roles.get((readset.READ, str(runtime / "x"))) == readset.FACT,
        )
        expect("an entry holds the real path", roles.get((readset.EXEC, str(kept))) == readset.KEY)
        events[(readset.READ, str(kept))] = "f:0:0:0"
        _, is_settled = readset.classify(events, roots)
        expect("a key part that changed while the test ran makes the read set not settled", not is_settled)
        folder = root / "folder"
        folder.mkdir()
        opened = {(readset.READ, str(folder)): readset.signature(str(folder))}
        (folder / "new.txt").touch()
        entries, is_settled = readset.classify(opened, roots)
        read_set = readset.ReadSet("00", 0, is_settled, [], entries)
        kinds = [(entry.kind, entry.role, entry.path) for entry in entries]
        expect(
            f"an opened directory with no other key part below it is a key part, and its names do not count: {kinds}",
            kinds == [(readset.PROBE, readset.KEY, str(folder))] and is_settled and read_set.is_current(),
        )
        (folder / "new.txt").unlink()
        folder.rmdir()
        expect("a read set is not current when an opened directory is gone", not read_set.is_current())


def link_cases(expect: testing.Expect) -> None:
    """Follow the links on the way to a path, and give each one an entry of its own (the classes of a read)."""
    work = cache.work_root()
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="test-readset-", dir=work) as scratch:
        root = Path(os.path.realpath(scratch))
        (root / "real").mkdir()
        target = root / "real" / "file.txt"
        target.write_text("one\n")
        folder, file, gone, turn = (root / name for name in ("folder", "file", "gone", "turn"))
        folder.symlink_to("real")
        file.symlink_to(root / "folder" / "file.txt")
        gone.symlink_to("absent")
        turn.symlink_to("turn")
        for label, path, links, folders in (
            ("a path with no link", target, [], []),
            ("a link to a directory on the way", folder / "file.txt", [folder], []),
            ("a link to a path with a link", file, [file, folder], []),
            ("a link with a target that is not there", gone, [gone], []),
            ("a parent of a linked folder", folder / ".." / "folder" / "file.txt", [folder, folder], [root / "real"]),
        ):
            found, real, crossed = readset.follow(str(path), {})
            expect(
                f"follow() follows {label}: {found} to {real} through {crossed}",
                found == [str(link) for link in links]
                and real == os.path.realpath(path)
                and crossed == [str(each) for each in folders],
            )
        for head, interpreter in (
            (b"#!/bin/own -x\nexit\n", "/bin/own"),
            (b"#! own", "own"),
            (b"#!\n", None),
            (b"one\n", None),
        ):
            target.write_bytes(head)
            expect(f"interpreter_of() reads {head!r}", readset.interpreter_of(str(target)) == interpreter)
        expect("a folder has no interpreter", readset.interpreter_of(str(root)) is None)
        expect("follow() ends for a link to itself", len(readset.follow(str(turn), {})[0]) == readset.LINK_LIMIT)
        events = {
            (readset.READ, str(file)): readset.signature(str(file)),
            (readset.READ, str(folder)): readset.signature(str(folder)),
            (readset.READ, str(gone)): readset.ABSENT,
        }
        entries, is_settled = readset.classify(events, ("/proc",))
        keys = {(entry.kind, entry.path) for entry in entries if entry.role == readset.KEY}
        linked = {(readset.LINK, str(link)) for link in (file, folder, gone)}
        read_set = readset.ReadSet("00", 0, is_settled, ["/b/test"], entries)
        expect(
            f"each link on the way to a file, to an opened directory and to a missing file is a key part: {keys}",
            is_settled
            and linked | {(readset.READ, str(target)), (readset.READ, str(root / "absent"))} == keys
            and read_set.is_current(),
        )
        record = os.path.join(scratch, "x" + readset.SUFFIX)
        readset.write(record, read_set)
        folder.unlink()
        folder.symlink_to(".")
        expect(
            "a read set with links reads back equal, and it is not current after a link gets a different target",
            readset.read(record) == read_set and not read_set.is_current(),
        )
        roots = (str(root),)
        expect(
            "a link in a runtime root is no key part",
            not any(entry.kind == readset.LINK for entry in readset.classify(events, roots)[0]),
        )


def runtime_root_cases(expect: testing.Expect) -> None:
    """Check the runtime roots of a planted environment (the classes of a read)."""
    planted = {
        readset.TMPDIR: "/planted/tmp",
        cache_root.ROOT_VARIABLE: "/planted/caches",
        cache_root.HOME_VARIABLE: "/planted/xdg",
    }
    roots = readset.runtime_roots(planted)
    named = readset.runtime_roots({**planted, readset.CCACHE_DIR: "/planted/ccache"})
    expect(
        "the runtime roots hold the fixed roots, the TMPDIR, the cache root and the directory ccache in the caches "
        "of the user",
        set(readset.RUNTIME_ROOTS) <= set(roots)
        and {"/planted/tmp", "/planted/caches", "/planted/xdg/ccache"} <= set(roots),
    )
    expect(
        "CCACHE_DIR names the directory of ccache, and the caches of the user hold no runtime root of ccache",
        "/planted/ccache" in named and "/planted/xdg/ccache" not in named,
    )


def plan_cases(expect: testing.Expect) -> None:
    """Call plan() for each condition of a retrace (the retrace)."""
    work = cache.work_root()
    work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="test-readset-", dir=work) as scratch:
        build = os.path.realpath(scratch)
        source = Path(build) / "input.txt"
        source.write_text("input\n")
        command = ("/b/test", "--flag")
        entry = readset.Entry(readset.READ, readset.KEY, "", readset.signature(str(source)), str(source))
        path = readset.read_set_file(build, "t")

        def planned(
            version: str = "v1", status: int = 0, is_settled: bool = True, words: tuple[str, ...] = command
        ) -> bool:
            """Write a read set with these fields, and return True when plan() gives a traced run."""
            readset.write(path, readset.ReadSet(version, status, is_settled, words, [entry]))
            return readset.plan(build, "t", command, "v1") is not None

        expect("a current read set of the same version and command needs no trace", not planned())
        expect("a different version needs a trace", planned(version="v0"))
        expect("a run with a status that is not 0 needs a trace", planned(status=1))
        expect("a read set that is not settled needs a trace", planned(is_settled=False))
        expect("a different command needs a trace", planned(words=("/b/test",)))
        readset.write(path, readset.ReadSet("v1", 0, True, command, [entry]))
        source.write_text("changed\n")
        is_planned = readset.plan(build, "t", command, "v1") is not None
        expect("a key part with a different signature needs a trace", is_planned)
        readset.remove(path)
        expect("a test with no read set needs a trace", readset.plan(build, "t", command, "v1") is not None)


def main(argv: list[str]) -> int:
    """Run each case, and write one line for each."""
    groups = (record_cases, signature_cases, classify_cases, link_cases, runtime_root_cases, plan_cases)
    return testing.run(__name__.removeprefix("assay."), argv, groups)
