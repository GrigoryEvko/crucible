"""The test of the far process of a call on a second host (assay.loop.away_far), step by step and with no near process.

`guard selftest tests.loop.test_away_far` runs the test.  Each case writes one line.  Exit 0 when each case holds, else
1.  The steps run in this process.  The test of assay.loop.away holds the two processes together.
"""

import contextlib
import fcntl
import json
import marshal
import os
import resource
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable, Iterator
from compression import zstd
from pathlib import Path
from unittest import mock

from assay.core import git, testing
from assay.loop import away_far, farm
from assay.loop.farm import Head

OLD_NS = 10**18


@contextlib.contextmanager
def folder(label: str) -> Iterator[Path]:
    """Give a folder for a case."""
    with tempfile.TemporaryDirectory(prefix=f"away-far-{label}-") as text:
        yield Path(text).resolve()


def write(path: Path, text: str, time_ns: int | None = None) -> Path:
    """Write a file with its folders, and give it a time."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    if time_ns is not None:
        os.utime(path, ns=(time_ns, time_ns))
    return path


def fails(step: Callable[[], object]) -> str:
    """Return the text of the AwayError of a step, or "" for a step that ends well."""
    try:
        step()
    except away_far.AwayError as problem:
        return str(problem)
    return ""


def far_of(work: Path, tree: Path, is_made: bool = True) -> away_far.Far:
    """Return the far process of a tree, with the lock of the tree.  With `is_made`, the tree gets the mark of git."""
    if is_made:
        write(tree / ".git", "gitdir: a place that no step reads\n")
    far = away_far.Far(str(work / "state"))
    assert far.take({"tree": str(tree), "limits": [], "umask": 0o022})["is_taken"]
    return far


def name_cases(expect: testing.Expect) -> None:
    """Hold the names of a tree: what goes over, the text of each file, and the reads of a second scan."""
    with folder("names") as top:
        for name in (
            "a.txt",
            "sub/b.txt",
            "build/a.o",
            "build-tsan/a.o",
            "sub/build/c.txt",
            "sub/__pycache__/d.pyc",
            ".git",
        ):
            write(top / name, name)
        write(top / "builder.txt", "a file whose name starts like a build")
        (top / "link").symlink_to("a.txt")
        (top / "empty").mkdir()
        os.mkfifo(top / "pipe")
        files = away_far.Files(str(top))
        found = files.names()
        wanted = {"a.txt", "sub", "sub/b.txt", "sub/build", "sub/build/c.txt", "builder.txt", "link", "empty"}
        expect(f"a build directory, a cache, git and a pipe do not go over: {sorted(found)}", found.keys() == wanted)
        expect(
            "a folder and a link have texts of their own", (found["empty"], found["link"]) == ("folder", "link a.txt")
        )
        (top / "a.txt").chmod(0o755)
        changed = away_far.Files(str(top)).names()
        expect("the mode counts", changed["a.txt"] != found["a.txt"] and changed["sub/b.txt"] == found["sub/b.txt"])
        reads: list[str] = []
        real = farm.read_file

        def read(path: str) -> bytes:
            """Read a file, and hold its name."""
            reads.append(os.path.basename(path))
            return real(path)

        with mock.patch.object(farm, "read_file", read):
            # Each file counts as an old one.
            with mock.patch.object(away_far, "SETTLED_NS", -(10**12)):
                files.names()
                reads.clear()
                files.names()
                expect(f"a second scan reads no file with the same state: {reads}", reads == [])
                write(top / "sub" / "b.txt", "other text")
                files.names()
                expect(f"it reads a changed file: {reads}", reads == ["b.txt"])
            files.names()
            reads.clear()
            files.names()
            expect(
                "a file that just changed is read again, because a second write can keep its times", "b.txt" in reads
            )


def copy_cases(expect: testing.Expect) -> None:
    """Hold the compare and the store of the files of the near tree."""
    with folder("copy") as work:
        near, tree = work / "near", work / "far"
        write(near / "same.txt", "same")
        write(near / "changed.txt", "near text")
        write(near / "new" / "deep.txt", "new")
        (near / "link").symlink_to("same.txt")
        write(tree / "same.txt", "same", OLD_NS)
        write(tree / "changed.txt", "far text", OLD_NS)
        write(tree / "strange" / "x.txt", "strange")
        write(tree / "strange" / "__pycache__" / "x.pyc", "strange")
        write(tree / "new", "a file at the path of a folder")
        write(tree / "build" / "a.o", "an object")
        far = far_of(work, tree)
        names = away_far.Files(str(near)).names()
        answer = far.compare(json.dumps(names).encode())
        expect(
            f"the far host asks for the different files: {answer}",
            set(answer["wanted"]) == {"changed.txt", "new/deep.txt", "link"},
        )
        expect("a file and a folder that only it has are gone", not (tree / "strange").exists())
        entries = [("changed.txt", 0o640, 9, None), ("new/deep.txt", 0o644, 3, None), ("link", 0o777, 0, "same.txt")]
        far.store({"entries": entries, "texts": [names["changed.txt"], names["new/deep.txt"], ""]}, b"near textnew")
        (near / "changed.txt").chmod(0o640)
        now = away_far.Files(str(near)).names()
        expect("the trees are equal after the store", away_far.Files(str(tree)).names() == now)
        expect("a file with the same content keeps its time", (tree / "same.txt").stat().st_mtime_ns == OLD_NS)
        expect(
            "a changed file has the time of the store",
            time.time_ns() - (tree / "changed.txt").stat().st_mtime_ns < 60 * 10**9,
        )
        expect("a build directory stays", (tree / "build" / "a.o").is_file())
        far.keep_state()
        os.close(far.lock)
        again = far_of(work, tree)
        expect("the next run keeps the digests of the files", again.files.kept == far.files.kept != {})
        os.close(again.lock)


def lock_cases(expect: testing.Expect) -> None:
    """Hold the lock of a tree, its state, and the limits of the caller."""
    with folder("lock") as work:
        tree = work / "tree"
        first = far_of(work, tree)
        second = away_far.Far(str(work / "state"))
        head: Head = {"tree": str(tree), "limits": [], "umask": 0o022}
        expect("a second process gets no lock of the tree", not second.take(head)["is_taken"])
        child = first.start(["sleep", "1000"], dict(os.environ), subprocess.DEVNULL)
        os.close(first.lock)
        expect("the command holds the lock after its far process", not second.take(head)["is_taken"])
        child.kill()
        child.wait()
        expect("the lock is free after the command", testing.wait_until(lambda: bool(second.take(head)["is_taken"])))
        Path(second.state_path(".state")).write_bytes(b"no state")
        os.close(second.lock)
        third = far_of(work, tree)
        expect("a state that does not read is no error", third.state == {} and third.files.kept == {})
        os.close(third.lock)
    program = (
        "import os, resource; from assay.loop import away_far; "
        "hard = resource.getrlimit(resource.RLIMIT_NOFILE)[1]; "
        "away_far.take_limits([(resource.RLIMIT_NOFILE, 100), (resource.RLIMIT_CORE, 2**62)], 0o077); "
        "print(resource.getrlimit(resource.RLIMIT_NOFILE) == (100, hard), "
        "resource.getrlimit(resource.RLIMIT_CORE)[0] <= 2**62, os.umask(0) == 0o077)"
    )
    environment = {**os.environ, "PYTHONPATH": str(Path(away_far.__file__).resolve().parents[2])}
    limited = ["prlimit", "--core=0:1000", sys.executable, "-c", program]
    out = subprocess.run(limited, capture_output=True, text=True, env=environment, check=False).stdout.split()
    expect(f"the soft limits and the mask of the caller hold, up to the hard limit: {out}", out == ["True"] * 3)
    expect("this process keeps its own limits", resource.getrlimit(resource.RLIMIT_NOFILE)[0] != 100)


def git_cases(expect: testing.Expect) -> None:
    """Hold the git state of the far tree: its commit, the main branch, and each case that must stop the call."""
    with folder("git") as work:
        repo = work / "repo"
        repo.mkdir()
        git.init(repo)
        git.run(repo, "symbolic-ref", "HEAD", away_far.BRANCH)
        write(repo / "a.txt", "one")
        first = git.commit_all(repo, "first")
        write(repo / "a.txt", "two")
        second = git.commit_all(repo, "second")
        git.run(repo, "update-ref", "refs/heads/main", first)
        git.run(repo, "read-tree", "-u", "--reset", first)
        tree = repo / ".worktrees" / "tree"
        far = far_of(work, tree, is_made=False)
        facts = far.git_facts({"repo": str(repo), "commits": [first, second, "1" * 40]})
        expect("a tree that is not there has no commit", (facts["main"], facts["head"]) == (first, ""))
        expect("the far host tells which commits it has", facts["has"] == [first, second])
        head: Head = {"repo": str(repo), "head": second, "main": second, "pack": 0, "index": "name"}
        far.take_git(head, b"")
        is_known = far.state["made"] == away_far.identity(str(tree)) != ""
        expect("the call makes the tree, and its state holds its folder", git.head(tree) == second and is_known)
        expect("the main branch moved forward", git.head(repo) == second and git.is_clean(repo))
        far.take_git({**head, "main": first}, b"")
        expect("the main branch never moves back", git.head(repo) == second)
        write(repo / "b.txt", "a commit that only the far host has")
        git.commit_all(repo, "third")
        side = git.run(
            repo, "commit-tree", f"{second}^{{tree}}", "-p", second, "-m", "side", extra=git.SCRATCH_IDENTITY
        )
        with mock.patch.object(away_far, "GIT_TRIES", 2), mock.patch.object(away_far, "GIT_PAUSE_S", 0.0):
            text = fails(lambda: far.take_git({**head, "main": side.decode().strip()}, b""))
        expect(f"a main branch that went another way stops the call: {text[:60]}", "merge" in text)
        os.close(far.lock)


def guard_cases(expect: testing.Expect) -> None:
    """Hold the guard of each step that changes a tree: no sequence of messages removes a file of a foreign folder."""
    with folder("guard") as work:
        main = work / "main"
        main.mkdir()
        git.init(main)
        strange = write(main / ".venv-torch" / "library.so", "a file that only this host has")
        plain = write(work / "plain" / "file.txt", "a folder with no git").parent
        linked = work / "linked"
        linked.symlink_to(far_folder := work / "tree")
        write(far_folder / ".git", "gitdir: a place\n")
        kept = write(far_folder / "kept.txt", "a file of a tree that nobody took")
        steps: dict[str, Callable[[away_far.Far], object]] = {
            "compare": lambda far: far.compare(b"{}"),
            "files": lambda far: far.store({"entries": [("a.txt", 0o644, 0, None)], "texts": [""]}, b""),
            "git": lambda far: far.take_git({"repo": str(main), "head": "a", "main": "a", "pack": 0, "index": ""}, b""),
            "configure": lambda far: far.configure(
                {"build": "build", "digest": "", "cmake": "true", "environment": {}}, b""
            ),
            "run": lambda far: far.run({"words": ["true"], "environment": {}}, b""),
            "clean": lambda far: far.clean({"repo": str(main), "trees": [str(far_folder)]}),
        }
        for path, name in ((main, "the main work tree"), (plain, "a plain folder"), (linked, "a link to a tree")):
            far = away_far.Far(str(work / "state"))
            head: Head = {"tree": str(path), "limits": [], "umask": 0o022}
            text = fails(lambda far=far, head=head: far.take(head))  # type: ignore[misc]
            expect(f"the far process does not take {name}", "no linked work tree" in text and far.lock < 0)
        for name, step in steps.items():
            for path in (main, far_folder):
                far = away_far.Far(str(work / "state"))
                # A process that never took the tree, as when this message comes first.
                far.tree, far.files = str(path), away_far.Files(str(path))
                is_refused = "holds no tree" in fails(lambda step=step, far=far: step(far))  # type: ignore[misc]
                expect(f"{name} with no taken tree is refused in {path.name}", is_refused)
        far = far_of(work, far_folder)
        far.tree, far.files = str(main), away_far.Files(str(main))
        refused = [name for name, step in steps.items() if "no linked work tree" in fails(lambda step=step: step(far))]  # type: ignore[misc]
        expect(f"with a lock of a different tree, each step refuses the main work tree: {refused}", refused == [*steps])
        expect("each file still stands", strange.is_file() and kept.is_file() and (plain / "file.txt").is_file())
        expect("the main work tree got no file", sorted(os.listdir(main)) == [".git", ".venv-torch"])
        os.close(far.lock)


def record_cases(expect: testing.Expect) -> None:
    """Hold the choice of the records: the files of the run, by their time and their names."""
    with folder("records") as build:
        since_ns = OLD_NS
        new = [
            "a.o.cost",
            "neg-compile/n/n.inputs",
            "test-records/t.test.reads",
            "affected-tests/plan.json",
            "x/CTestCostData.txt",
        ]
        for name in new:
            write(build / name, name, since_ns)
        write(build / "old.o.cost", "old", since_ns - 1)
        write(build / "a.o", "an object", since_ns)
        found = dict(away_far.changed_records(str(build), since_ns))
        expect("each record of the run is there, and no other file", sorted(found) == sorted(new))
        expect("each one has its bytes", all(found[name] == name.encode() for name in new))


def send_cases(expect: testing.Expect) -> None:
    """Hold the messages after a run: the changes of the tree, and the records of its build directories."""
    with folder("send") as work:
        tree = work / "tree"
        for name in ("same.txt", "changed.txt", "gone/deep.txt"):
            write(tree / name, name)
        far = far_of(work, tree)
        far.compare(json.dumps(far.files.names()).encode())
        write(tree / "changed.txt", "a new text")
        (tree / "gone" / "deep.txt").unlink()
        (tree / "gone").rmdir()
        write(tree / "new" / "tool.sh", "a tool").chmod(0o755)
        (tree / "link").symlink_to("same.txt")
        write(tree / "build" / "test-records" / "a.test.cost", "record a")
        write(tree / "build-tsan" / "b.o.cost", "record b")
        write(tree / "build" / away_far.HISTORY_FILE, '{"line": 1}\n{"line": 2}\n')
        sent: list[tuple[Head, bytes]] = []
        with mock.patch.object(far, "answer", lambda head, body=b"": sent.append((json.loads(json.dumps(head)), body))):
            last = far.send_changes()
            changes = {head["name"]: (head["link"], head["mode"], body) for head, body in sent}
            sent.clear()
            ended = [far.send_records({"builds": builds}) for builds in ([], ["build"])]
        wanted = {
            "changed.txt": (None, 0o644, b"a new text"),
            "new": (None, 0, b""),
            "new/tool.sh": (None, 0o755, b"a tool"),
            "link": ("same.txt", 0, b""),
        }
        expect(f"each change of the tree goes out, and no build directory: {sorted(changes)}", changes == wanted)
        expect("the removed files come at the end, the deepest first", last["gone"] == ["gone/deep.txt", "gone"])
        names = [[name for name, _ in head["entries"]] for head, _ in sent]
        both = ["build/test-records/a.test.cost", "build-tsan/b.o.cost"]
        expect(f"with no name, the records of each build directory go out: {names}", names == [both, both[:1]])
        expect("they have their bytes", zstd.decompress(sent[0][1]) == b"record arecord b")
        lines = [end["history"] for end in ended]
        expect("the last line of a loop history goes out", lines == [{"build": '{"line": 2}'}] * 2)
        os.close(far.lock)


def host_cases(expect: testing.Expect) -> None:
    """Hold the look at a host, and the configure of a build directory."""
    with folder("host") as work:
        tree, listed = work / "tree", work / "listed"
        far = far_of(work, tree)
        write(listed / "tool-1" / "file", "a tool")
        head: Head = {
            "tree": str(tree),
            "build": "build",
            "paths": [str(listed / "tool-1" / "file")],
            "tools": str(listed),
        }
        found = far.look(head)
        is_whole = found["cpus"] >= 1 and 0 <= found["busy"] <= found["cpus"] and found["disk_mb"] > 0
        expect("a look has the CPUs and the disk, also with no tree", is_whole and not found["has_build"])
        facts = found["facts"]
        expect("it has the digest of each path", facts[head["paths"][0]] == farm.file_digest(head["paths"][0]) != "")
        expect("it has the names of the tools", found["tools"] == ["tool-1"])
        expect("a host with no folder of tools has none", far.look({**head, "tools": f"{work}/none"})["tools"] == [])
        cmake = write(work / "cmake", '#!/bin/sh\necho one >> "$4/count"; echo why; exit $(cat code)\n')
        cmake.chmod(0o755)
        code = write(tree / "code", "0")
        asked: Head = {"build": "build", "digest": "first", "cmake": str(cmake), "environment": dict(os.environ)}
        new = [far.configure(asked, b"cache")["is_new"] for _ in range(2)]
        expect("a cache with the same options configures one time", new == [True, False])
        expect("a build directory with its cache shows in the look", far.look(head)["has_build"])
        expect("a different option configures again", far.configure({**asked, "digest": "second"}, b"cache")["is_new"])
        code.write_text("7", encoding="utf-8")
        text = fails(lambda: far.configure({**asked, "digest": "third"}, b"cache"))
        expect(f"a configure that fails stops the call: {text}", "gives 7" in text and "why" in text)
        code.write_text("0", encoding="utf-8")
        expect("the next one starts again", far.configure({**asked, "digest": "second"}, b"cache")["is_new"])
        os.close(far.lock)


def clean_cases(expect: testing.Expect) -> None:
    """Hold what the removal of a tree that is gone never touches."""
    with folder("clean") as work:
        repo = work / "repo"
        repo.mkdir()
        git.init(repo)
        write(repo / "a.txt", "one")
        git.commit_all(repo, "first")
        above = repo / ".worktrees"
        trees = {name: above / name for name in ("own", "gone", "by-hand", "busy")}
        for path in trees.values():
            git.run(repo, "worktree", "add", "-q", "--detach", str(path))
        far = away_far.Far(str(work / "state"))
        held = []

        def keep(path: Path, made: str) -> None:
            """Write the state of a tree, with the identity of the folder that a run made."""
            far.tree = str(path)
            Path(far.state_path(".state")).write_bytes(marshal.dumps({"tree": str(path), "made": made}))

        for name, path in trees.items():
            far.tree = str(path)
            lock = write(Path(far.state_path(".lock")), "")
            keep(path, "" if name == "by-hand" else away_far.identity(str(path)))
            if name == "busy":
                held.append(open(lock, encoding="ascii"))  # noqa: SIM115
                fcntl.flock(held[0], fcntl.LOCK_EX)
        outside = write(work / "elsewhere" / "other" / ".git", "no git")
        keep(outside.parent, away_far.identity(str(outside.parent)))
        # A run made this tree, a person removed it, and a person made a new one at the same path.
        again = above / "again"
        git.run(repo, "worktree", "add", "-q", "--detach", str(again))
        keep(again, away_far.identity(str(again)))
        write(Path(far.state_path(".lock")), "")
        git.run(repo, "worktree", "remove", str(again))
        git.run(repo, "worktree", "add", "-q", "--detach", str(again))
        mine = write(again / "mine.txt", "the work of a person")
        keep(above / "never", "")
        assert far.take({"tree": str(trees["own"]), "limits": [], "umask": 0o022})["is_taken"]
        nothing = far.clean({"repo": str(repo), "trees": []})
        expect("a list with no tree of the call removes nothing", nothing["removed"] == [] and trees["gone"].is_dir())
        write(above / f"{away_far.GONE_PREFIX}rest" / "a.o", "the rest of an earlier removal")
        found = far.clean({"repo": str(repo), "trees": [str(trees["own"])]})["removed"]
        expect(f"only a made tree with a free lock goes: {found}", found == [str(trees["gone"])])
        left = [name for name, path in trees.items() if path.is_dir()]
        expect(f"a tree that a person made and one with a run stay: {left}", left == ["own", "by-hand", "busy"])
        expect("a tree of a different folder stays", outside.is_file())
        expect("a tree that a person made at the path of a made one stays", mine.is_file())
        far.clean({"repo": str(repo), "trees": [str(trees["own"])]})
        expect("it stays at the next call too", mine.is_file())
        expect("the rest of an earlier removal goes too", not list(above.glob(f"{away_far.GONE_PREFIX}*")))
        held[0].close()
        os.close(far.lock)
        expect("a folder that is not there has no identity", away_far.identity(str(work / "none")) == "")


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    cases = (name_cases, copy_cases, lock_cases, git_cases, record_cases, send_cases, host_cases)
    return testing.run(__name__.removeprefix("assay."), argv, (*cases, guard_cases, clean_cases))
