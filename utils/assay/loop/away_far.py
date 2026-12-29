"""away_far — the far process of a call of `loop test` on a second host: its copy of the tree, the run and the records.

assay.loop.away gives the rules.  The near process sends the text of this module and of assay.loop.farm through one ssh
connection, and the far host runs them from memory.  So the two processes always have one version, and no file of the
program stays there.  This module imports only the standard library and assay.loop.farm.

Threads
    The main thread does the steps that the near process asks for.  It also starts the command, because the kernel sends
    the signal of WITH_PARENT at the end of the thread that started the child.  A second thread reads the messages, so a
    stop and the end of the connection count at once, also during a step.

End of a run
    A stop, the end of the connection and a silence of SILENT_S each send SIGTERM to the command.  `loop test` then ends
    its build and its tests as after an interrupt of the terminal.  A command that still runs after GRACE_S gets
    SIGKILL, with each process below this one.  When a signal ends this process itself, the kernel sends SIGTERM to the
    command.

    A step that moves main or adds a work tree first comes to its end (Far.end_rest()).  A SIGKILL in the middle of it
    would leave a part of the files of main and the lock of the index, and then no later run could start on this host.
"""

import contextlib
import fcntl
import hashlib
import json
import marshal
import os
import queue
import resource
import select
import shutil
import signal
import subprocess
import sys
import threading
import time
from collections.abc import Iterable, Iterator, Mapping, Sequence
from pathlib import Path
from typing import Any

from assay.loop import farm
from assay.loop.farm import Head, State

# The folders at the top of a tree that do not go over, beside each build directory (farm.BUILD_MARK), and the ones that
# do not go over at any depth.
TOP_SKIPPED = frozenset({".git", ".worktrees"})
SKIPPED = frozenset({"__pycache__"})
# The text of a folder in the names of a tree, and the start of the text of a symbolic link (Files).
FOLDER = "folder"
LINK = "link "
# The nanoseconds that a file must be old before its digest counts for the next scan.  A write in the same moment as the
# scan could else keep the times of the file.
SETTLED_NS = 1_000_000_000
# The seconds between two signs of life, the seconds with no message after which the far process ends, and the seconds
# between the SIGTERM of a command and the SIGKILL.
BEAT_S = 5.0
SILENT_S = 60.0
GRACE_S = 60.0
# The seconds of the sample of the load.
LOAD_S = 0.4
# The tries of a step of git that a different run of the host can lock, and the seconds between them.
GIT_TRIES = 20
GIT_PAUSE_S = 0.5
BRANCH = "refs/heads/main"
# The records that a run leaves in a build directory: each file with one of these suffixes, and these files of ctest and
# of the plan.
RECORD_SUFFIXES = (".cost", ".inputs", ".test.reads")
RECORD_NAMES = frozenset(
    {"CTestCostData.txt", "LastTest.log", "LastTestsFailed.log", "junit.xml", "plan.json", "skipped.txt", "state.json"}
)
HISTORY_FILE = os.path.join("loop-history", "history.jsonl")
CACHE_FILE = "CMakeCache.txt"
# The bytes of the records of one message before the compression.
RECORD_BYTES = 64 << 20
# The start of the name of a tree that is on its way out (clean()).
GONE_PREFIX = ".away-gone-"
# The words before a command, with which the kernel sends SIGTERM to it at the end of the far process.
WITH_PARENT = ("setpriv", "--pdeathsig", "TERM", "--")


class AwayError(Exception):
    """A step on a second host failed, so the run must be on the near host.  The message gives the reason."""


def identity(folder: str) -> str:
    """Return the inode and the birth of a folder, or "" for one that is not there or whose disk gives no birth.

    A folder that somebody makes later at the same path has a different birth, also when it gets the same inode.
    """
    done = subprocess.run(["stat", "-c", "%d %i %.9W", folder], capture_output=True, text=True, check=False)
    words = done.stdout.split()
    return " ".join(words) if len(words) == 3 and float(words[2]) > 0 else ""


def is_work_tree(path: str) -> bool:
    """Tell if a folder is a linked work tree of git.  The main work tree has a folder in place of the file .git."""
    mark = os.path.join(path, ".git")
    return os.path.isfile(mark) and not os.path.islink(mark) and not os.path.islink(path)


# ── The files of a tree ────────────────────────────────────────────


def text_of(mode: int, data: bytes) -> str:
    """Return the text of a regular file in the names of a tree: its mode and the digest of its bytes."""
    return f"{mode & 0o777:o} {hashlib.blake2b(data, digest_size=16).hexdigest()}"


class Files:
    """The files of a tree, each with a text that tells its content.  The two hosts compare these texts.

    The object keeps the text of each file with its state (farm.signature()), so a later scan reads only a file whose
    state changed.  `kept` holds the entries of an earlier scan.
    """

    def __init__(self, top: str, kept: Mapping[str, tuple[State, str]] | None = None) -> None:
        """Hold the tree and the entries of an earlier scan."""
        self.top = top
        self.kept: dict[str, tuple[State, str]] = dict(kept or {})

    def walk(self) -> Iterator[tuple[str, os.DirEntry[str]]]:
        """Yield each folder, file and symbolic link of the tree that goes over, with its name below the tree."""
        stack = [""]
        while stack:
            folder = stack.pop()
            with os.scandir(os.path.join(self.top, folder)) as entries:
                for entry in entries:
                    is_folder = entry.is_dir(follow_symlinks=False)
                    if not folder and (
                        entry.name in TOP_SKIPPED or (is_folder and entry.name.startswith(farm.BUILD_MARK))
                    ):
                        continue
                    if is_folder and entry.name in SKIPPED:
                        continue
                    name = os.path.join(folder, entry.name)
                    if is_folder:
                        stack.append(name)
                    if is_folder or entry.is_symlink() or entry.is_file(follow_symlinks=False):
                        yield name, entry

    def names(self) -> dict[str, str]:
        """Return the text of each folder, file and link of the tree by its name.

        A file that goes away during the scan is not in the result.  Complexity: one stat of each file, and one read of
        each file with a new state.
        """
        settled_ns = time.time_ns() - SETTLED_NS
        found: dict[str, str] = {}
        kept: dict[str, tuple[State, str]] = {}
        for name, entry in self.walk():
            if entry.is_dir(follow_symlinks=False):
                found[name] = FOLDER
                continue
            with contextlib.suppress(FileNotFoundError):
                if entry.is_symlink():
                    found[name] = LINK + os.readlink(entry.path)
                    continue
                status = entry.stat(follow_symlinks=False)
                state = farm.signature(status)
                known = self.kept.get(name)
                text = known[1] if known and known[0] == state else text_of(status.st_mode, farm.read_file(entry.path))
                found[name] = text
                if status.st_ctime_ns < settled_ns:
                    kept[name] = (state, text)
        self.kept = kept
        return found


def remove_strange(top: str, names: Iterable[str]) -> None:
    """Remove files and folders of a tree that the near tree does not have, the deepest ones first."""
    for name in sorted(names, reverse=True):
        path = os.path.join(top, name)
        if os.path.isdir(path) and not os.path.islink(path):
            for skipped in SKIPPED:
                shutil.rmtree(os.path.join(path, skipped), ignore_errors=True)
            with contextlib.suppress(OSError):
                os.rmdir(path)
        else:
            with contextlib.suppress(FileNotFoundError):
                os.unlink(path)


def make_folders(top: str, names: Iterable[str]) -> None:
    """Make folders of a tree, the highest ones first.  A file or a link at the path of a folder goes first."""
    for name in sorted(names):
        path = os.path.join(top, name)
        if os.path.lexists(path) and (os.path.islink(path) or not os.path.isdir(path)):
            os.unlink(path)
        os.makedirs(path, exist_ok=True)


def changed_records(build: str, since_ns: int) -> Iterator[tuple[str, bytes]]:
    """Yield each record that a run wrote into a build directory since a time, with its path below the directory.

    Complexity: one read of each folder of the build directory, and one read of each such record.
    """
    for folder, _, files in os.walk(build):
        for name in files:
            if name.endswith(RECORD_SUFFIXES) or name in RECORD_NAMES:
                path = os.path.join(folder, name)
                with contextlib.suppress(OSError):
                    if os.lstat(path).st_mtime_ns >= since_ns:
                        yield os.path.relpath(path, build), farm.read_file(path)


# ── Git ────────────────────────────────────────────────────────────


def git(root: str, *words: str, data: bytes | None = None) -> str:
    """Return the output of a git command in a tree.

    Raises:
        AwayError: If the command fails
    """
    done = subprocess.run(["git", "-C", root, *words], input=data, capture_output=True, check=False)
    if done.returncode != 0:
        text = done.stderr.decode("utf-8", "replace").strip()[-400:]
        raise AwayError(f"git {' '.join(words)[:120]} gives {done.returncode}: {text}")
    return done.stdout.decode("utf-8", "surrogateescape").strip()


def has_commit(root: str, name: str) -> bool:
    """Tell if a repository has a commit."""
    words = ["git", "-C", root, "cat-file", "-e", f"{name}^{{commit}}"]
    return subprocess.run(words, capture_output=True, check=False).returncode == 0


def is_ancestor(root: str, older: str, newer: str) -> bool:
    """Tell if a commit is an ancestor of a second one, or that one itself."""
    words = ["git", "-C", root, "merge-base", "--is-ancestor", older, newer]
    return subprocess.run(words, capture_output=True, check=False).returncode == 0


def move_main(repo: str, main: str) -> None:
    """Move the main branch of the far repository forward to a commit, with its work tree.

    A main that already holds the commit stays, because a different run moved it.  A run of a different tool can hold
    the lock of the index for a moment, so the function tries some times.

    Raises:
        AwayError: If the main of the far host holds a commit that the near one does not have, or git refuses the move
    """
    for number in range(GIT_TRIES):
        if is_ancestor(repo, main, BRANCH):
            return
        try:
            git(repo, "merge", "--ff-only", "-q", main)
        except AwayError:
            if number == GIT_TRIES - 1:
                raise
            time.sleep(GIT_PAUSE_S)


def write_file(path: str, data: bytes) -> None:
    """Write a file in one step, so a reader never sees a part of it."""
    staging = f"{path}.{os.getpid()}.away"
    with open(staging, "wb") as handle:
        handle.write(data)
    os.replace(staging, path)


# ── The host ───────────────────────────────────────────────────────


def busy_cpus() -> tuple[float, int]:
    """Return how many CPUs of this host worked in the last LOAD_S on average, and the count of its CPUs."""
    first = farm.host_load()
    time.sleep(LOAD_S)
    last = farm.host_load()
    return max(0.0, last[3] - (last[1] - first[1]) / (last[0] - first[0])), last[3]


def free_disk_mb(path: str) -> int:
    """Return the free megabytes of the disk of a path, which need not be there yet."""
    while not os.path.isdir(path):
        path = os.path.dirname(path)
    disk = os.statvfs(path)
    return (disk.f_bavail * disk.f_frsize) >> 20


def host_facts(paths: Iterable[str]) -> dict[str, str]:
    """Return the facts of this host that can change an object or a verdict, each with its name.

    They are the processor, the version of Python, and the content of each path, such as a program of the compiler.
    """
    facts = {"the processor": farm.processor(), "the version of Python": sys.version}
    return facts | {path: farm.path_digest(path) for path in paths}


# ── The far process ────────────────────────────────────────────────


class Source:
    """The standard input as a stream for farm.read_message(), which ends after SILENT_S with no byte."""

    def __init__(self, descriptor: int) -> None:
        """Hold the descriptor."""
        self.descriptor = descriptor

    def read(self, count: int) -> bytes:
        """Return at most `count` bytes, or no byte at the end of the stream and after a silence."""
        if not select.select([self.descriptor], [], [], SILENT_S)[0]:
            return b""
        return os.read(self.descriptor, count)


def take_limits(limits: Iterable[Sequence[int]], mask: int) -> None:
    """Take the soft limits and the file mask of the near caller, so a test has the same ones on the two hosts.

    The server of ssh starts a program with 1,024 open files, and a shell of the near host can have 524,288.  A limit
    above the hard one of this host gets that one.
    """
    os.umask(mask)
    for number, soft in limits:
        _, hard = resource.getrlimit(number)
        is_above = hard != resource.RLIM_INFINITY and (soft == resource.RLIM_INFINITY or soft > hard)
        with contextlib.suppress(OSError, ValueError):
            resource.setrlimit(number, (hard if is_above else soft, hard))


class Far:
    """The far process of one call: the messages, the lock of its tree, and the command that runs."""

    def __init__(self, work: str) -> None:
        """Hold the work directory of the far processes of this host, and no tree."""
        self.work = work
        self.turn = threading.Lock()
        # Held during a step of git that changes the main work tree of this host (the end of a run).
        self.moving = threading.Lock()
        self.messages: queue.Queue[tuple[Head, bytes]] = queue.Queue()
        self.child: subprocess.Popen[bytes] | None = None
        self.is_stopped = threading.Event()
        self.lock = -1
        self.tree = ""
        self.files = Files("")
        # The names of the near tree at the last compare, which a run can change (send_changes()).
        self.near: dict[str, str] = {}
        # What the last runs left on this host for the tree (state_path()).
        self.state: dict[str, Any] = {}
        self.started_ns = 0

    # ── The messages ──

    def answer(self, head: Head, body: bytes = b"") -> None:
        """Write one message, one at a time.  With no near process, the message goes nowhere."""
        data = memoryview(farm.encoded(head, body))
        with self.turn, contextlib.suppress(OSError):
            while data:
                data = data[os.write(1, data) :]

    def read_messages(self) -> None:
        """Read the messages in a thread of their own.  At the end of them, end the command and this process."""
        source: Any = Source(0)
        with contextlib.suppress(EOFError, ValueError, OSError):
            while True:
                head, body = farm.read_message(source)
                if head["kind"] == "stop":
                    self.stop()
                elif head["kind"] != "beat":
                    self.messages.put((head, body))
        self.stop()
        child = self.child
        end = time.monotonic() + GRACE_S
        while child is not None and child.poll() is None and time.monotonic() < end:
            time.sleep(0.05)
        self.end_rest()
        os._exit(1)

    def beat(self) -> None:
        """Send a sign of life each BEAT_S."""
        while True:
            time.sleep(BEAT_S)
            self.answer({"kind": "beat"})

    def stop(self) -> None:
        """Send SIGTERM to the command, and let no later command start.  After GRACE_S, end each process below this one."""
        self.is_stopped.set()
        child = self.child
        if child is not None and child.poll() is None:
            child.send_signal(signal.SIGTERM)
            late = threading.Timer(GRACE_S, self.end_rest)
            late.daemon = True
            late.start()

    def end_rest(self) -> None:
        """End each process below this one, after a step that changes the main work tree (the end of a run).

        The function waits for the step at most GRACE_S.
        """
        is_held = self.moving.acquire(timeout=GRACE_S)
        farm.end_children()
        if is_held:
            self.moving.release()

    # ── The load ──

    def look(self, head: Head) -> Head:
        """Return the load of this host, its free memory and disk, the facts that decide a result, and its tree."""
        busy, cpus = busy_cpus()
        tree, build = str(head["tree"]), str(head["build"])
        return {
            "kind": "look",
            "host": os.uname().nodename,
            "busy": busy,
            "cpus": cpus,
            "free_mb": farm.free_memory_mb(),
            "disk_mb": free_disk_mb(tree),
            "has_build": os.path.isfile(os.path.join(tree, build, CACHE_FILE)),
            "facts": host_facts([str(path) for path in head["paths"]]),
            "tools": sorted(os.listdir(str(head["tools"]))) if os.path.isdir(str(head["tools"])) else [],
        }

    # ── The tree ──

    def state_path(self, suffix: str) -> str:
        """Return the path of a file of this host for the tree: its lock, or what the last runs left."""
        key = hashlib.sha256(self.tree.encode("utf-8", "surrogateescape")).hexdigest()[:16]
        return os.path.join(self.work, "trees", f"{os.path.basename(self.tree)}-{key}{suffix}")

    def take(self, head: Head) -> Head:
        """Take the lock of a tree for the life of this process and of its command, and tell if it is taken.

        The kernel frees the lock with the last process that holds it.  So a command that outlives its far process keeps
        a later run out of its tree.

        Raises:
            AwayError: If the tree is there and is no linked work tree.  The main work tree of this host holds files that
                the near host never sends, such as the environments of PyTorch
        """
        tree = str(head["tree"])
        if os.path.lexists(tree) and not is_work_tree(tree):
            raise AwayError(f"{tree} is there and is no linked work tree of git")
        self.tree = tree
        os.makedirs(os.path.join(self.work, "trees"), exist_ok=True)
        lock = os.open(self.state_path(".lock"), os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            os.close(lock)
            return {"kind": "take", "is_taken": False}
        self.lock = lock
        take_limits(head["limits"], int(head["umask"]))
        with (
            contextlib.suppress(OSError, ValueError, EOFError, TypeError),
            open(self.state_path(".state"), "rb") as handle,
        ):
            self.state = marshal.load(handle)
        self.files = Files(self.tree, self.state.get("files"))
        return {"kind": "take", "is_taken": True, "given": self.state_path(".given")}

    def hold_tree(self, can_be_absent: bool = False) -> None:
        """Refuse a step on a tree that this process did not take.  Each step that changes a tree calls it first.

        Raises:
            AwayError: If this process holds no lock of a tree, or if the tree is no linked work tree
        """
        if self.lock < 0:
            raise AwayError("the far process holds no tree, so it changes none")
        if not is_work_tree(self.tree) and not (can_be_absent and not os.path.lexists(self.tree)):
            raise AwayError(f"{self.tree} is no linked work tree of git, so the far process does not change it")

    def keep_state(self) -> None:
        """Write what this run leaves for the next one."""
        self.state |= {"files": self.files.kept, "tree": self.tree}
        write_file(self.state_path(".state"), marshal.dumps(self.state))

    def git_facts(self, head: Head) -> Head:
        """Tell which commits the repository of this host has, its main, the commit of the tree, and its last index."""
        repo = str(head["repo"])
        commit = git(self.tree, "rev-parse", "HEAD") if is_work_tree(self.tree) else ""
        return {
            "kind": "git-facts",
            "main": git(repo, "rev-parse", BRANCH),
            "head": commit,
            "has": [name for name in head["commits"] if has_commit(repo, str(name))],
            "index": str(self.state.get("index", "")) if commit else "",
        }

    def take_git(self, head: Head, body: bytes) -> None:
        """Take the objects, the main, the commit and the index of the near tree.

        The far tree has no branch, because its HEAD is a commit.  So no later run finds a branch that moved there.
        """
        self.hold_tree(can_be_absent=True)
        repo, commit = str(head["repo"]), str(head["head"])
        pack, index = body[: int(head["pack"])], body[int(head["pack"]) :]
        if pack:
            git(repo, "index-pack", "--stdin", "--fix-thin", data=pack)
        with open(os.path.join(self.work, "main.lock"), "a", encoding="ascii") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            with self.moving:
                move_main(repo, str(head["main"]))
                if not os.path.lexists(self.tree):
                    git(repo, "worktree", "prune")
                    git(repo, "worktree", "add", "-q", "--no-checkout", "--detach", self.tree, commit)
                    self.state = {"made": identity(self.tree)}
        folder = git(self.tree, "rev-parse", "--absolute-git-dir")
        write_file(os.path.join(folder, "HEAD"), f"{commit}\n".encode())
        if index:
            write_file(os.path.join(folder, "index"), index)
            self.state["index"] = str(head["index"])

    def compare(self, body: bytes) -> Head:
        """Compare the names of the near tree with this one, and return the files that must go over.

        The function removes each file that only this host has, and it makes each folder.
        """
        self.hold_tree()
        near = self.near = json.loads(body)
        own = self.files.names()
        strange = own.keys() - near.keys()
        remove_strange(self.tree, strange)
        different = [name for name, text in near.items() if own.get(name) != text]
        make_folders(self.tree, (name for name in different if near[name] == FOLDER))
        wanted = [name for name in different if near[name] != FOLDER]
        return {"kind": "compare", "wanted": wanted, "changed": len(strange) + len(different)}

    def store(self, head: Head, body: bytes) -> None:
        """Write some files of the near tree.  Each one gets the time of this write.

        Ninja compares times.  A file with the old time of its edit could look older than an object that an earlier run
        made after that edit, and Ninja would then not build the object again.
        """
        self.hold_tree()
        stored: dict[str, State] = {}
        farm.store_files(self.tree, [tuple(entry) for entry in head["entries"]], body, stored)
        texts = dict(zip((entry[0] for entry in head["entries"]), head["texts"], strict=True))
        self.files.kept |= {name: (state, texts[name]) for name, state in stored.items() if texts[name]}

    def refresh(self) -> None:
        """Let git read the times of the new files into the index, and keep the state of the tree."""
        words = ["git", "-C", self.tree, "update-index", "-q", "--refresh"]
        subprocess.run(words, capture_output=True, check=False)
        self.keep_state()

    # ── The run ──

    def configure(self, head: Head, body: bytes) -> Head:
        """Configure a build directory with the CMake cache of the near one, when the last run here had a different one.

        Raises:
            AwayError: If the configure fails.  The run on the near host then tells if the tree or this host is the cause
        """
        self.hold_tree()
        build = os.path.join(self.tree, str(head["build"]))
        cache = os.path.join(build, CACHE_FILE)
        key = f"cache {head['build']}"
        if os.path.isfile(cache) and self.state.get(key) == head["digest"]:
            return {"kind": "configure", "is_new": False}
        os.makedirs(build, exist_ok=True)
        write_file(cache, body)
        code, text = self.finished([str(head["cmake"]), "-S", self.tree, "-B", build], dict(head["environment"]))
        if code != 0:
            os.unlink(cache)
            raise AwayError(f"the configure of {build} gives {code}: {text[-600:]}")
        self.state[key] = head["digest"]
        self.keep_state()
        return {"kind": "configure", "is_new": True}

    def finished(self, words: Sequence[str], environment: Mapping[str, str]) -> tuple[int, str]:
        """Run a command of a step until its end, and return its exit and its output."""
        child = self.start(words, environment, subprocess.STDOUT)
        out = child.communicate()[0]
        return child.returncode, out.decode("utf-8", "replace")

    def start(self, words: Sequence[str], environment: Mapping[str, str], err: int) -> subprocess.Popen[bytes]:
        """Start a command in the tree, in a session of its own, which holds the lock of the tree.

        Raises:
            AwayError: If a stop came before the start
        """
        if self.is_stopped.is_set():
            raise AwayError("the run was stopped")
        self.child = subprocess.Popen(
            [*WITH_PARENT, *words],
            cwd=self.tree,
            env=dict(environment),
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=err,
            pass_fds=(self.lock,),
            start_new_session=True,
        )
        if self.is_stopped.is_set():
            self.stop()
        return self.child

    def run(self, head: Head, body: bytes) -> Head:
        """Run the command of the call, send its two texts while it runs, and return its end.

        `body` is a file of the caller outside the tree that a word of the command names, such as that of --only.

        Raises:
            AwayError: If the command does not start
        """
        self.hold_tree()
        write_file(self.state_path(".given"), body)
        self.started_ns = time.time_ns()

        def forward(stream: Any, number: int) -> None:
            """Send each part of a stream of the command."""
            while part := os.read(stream.fileno(), 1 << 16):
                self.answer({"kind": "text", "stream": number}, part)

        child = self.start([str(word) for word in head["words"]], dict(head["environment"]), subprocess.PIPE)
        readers = [
            threading.Thread(target=forward, args=(stream, number), daemon=True)
            for number, stream in ((1, child.stdout), (2, child.stderr))
        ]
        for reader in readers:
            reader.start()
        code = child.wait()
        # A process that the command left behind can hold a stream open, so its end comes before the wait.
        farm.end_children()
        for reader in readers:
            reader.join()
        return {"kind": "end", "exit": code if code >= 0 else 128 - code, "disk_mb": free_disk_mb(self.tree)}

    # ── The records ──

    def send_records(self, head: Head) -> Head:
        """Send each record that the run wrote into a build directory, and the last lines of the loop histories.

        `builds` names the build directories of the run.  With none, each one at the top of the tree counts.
        """
        from compression import zstd

        with os.scandir(self.tree) as found:
            each = [entry.name for entry in found if entry.name.startswith(farm.BUILD_MARK) and entry.is_dir()]
        builds = [str(name) for name in head["builds"]] or sorted(each)
        entries: list[tuple[str, int]] = []
        parts: list[bytes] = []
        size, count = 0, 0

        def flush() -> None:
            """Send the records so far in one message."""
            nonlocal size
            self.answer({"kind": "records", "entries": entries}, zstd.compress(b"".join(parts), 3))
            entries.clear()
            parts.clear()
            size = 0

        lines: dict[str, str] = {}
        for build in builds:
            for name, data in changed_records(os.path.join(self.tree, build), self.started_ns):
                entries.append((os.path.join(build, name), len(data)))
                parts.append(data)
                size, count = size + len(data), count + 1
                if size >= RECORD_BYTES:
                    flush()
            history = os.path.join(self.tree, build, HISTORY_FILE)
            with contextlib.suppress(OSError, IndexError):
                if os.stat(history).st_mtime_ns >= self.started_ns:
                    lines[build] = farm.read_file(history).decode("utf-8").splitlines()[-1]
        flush()
        return {"kind": "sent", "count": count, "history": lines}

    def send_changes(self) -> Head:
        """Send each file of the tree that the run changed, and return the names of those that it removed.

        No build directory counts.  Complexity: one stat of each file of the tree, and one read of each changed one.
        """
        own = self.files.names()
        for name in sorted(own):
            if own[name] == self.near.get(name):
                continue
            path = os.path.join(self.tree, name)
            entry: Head = {"kind": "change", "name": name, "text": own[name], "mode": 0, "link": None}
            data = b""
            with contextlib.suppress(FileNotFoundError):
                if own[name].startswith(LINK):
                    entry["link"] = os.readlink(path)
                elif own[name] != FOLDER:
                    entry["mode"] = os.lstat(path).st_mode & 0o777
                    data = farm.read_file(path)
                self.answer(entry, data)
        return {"kind": "changes", "gone": sorted(self.near.keys() - own.keys(), reverse=True)}

    # ── The end ──

    def clean(self, head: Head) -> Head:
        """Remove each tree that these far processes made and that the near host no longer has.

        `trees` names the work trees of the near host.  The function removes only a tree with a free lock whose state
        holds the identity of its folder, so a run made exactly this folder.  It never touches a tree that a person or a
        copy of the disk put here, also when a run made an earlier tree at the same path.
        """
        self.hold_tree()
        alive = {str(name) for name in head["trees"]}
        repo = str(head["repo"])
        above = os.path.dirname(self.tree)
        removed: list[str] = []
        if self.tree not in alive:
            return {"kind": "clean", "removed": removed}
        for rest in Path(above).glob(f"{GONE_PREFIX}*"):
            shutil.rmtree(rest, ignore_errors=True)
        for path in sorted(Path(self.work, "trees").glob("*.state")):
            with contextlib.suppress(OSError, ValueError, EOFError, TypeError, KeyError):
                state = marshal.loads(path.read_bytes())
                tree = str(state["tree"])
                if tree in alive or not state.get("made") or os.path.dirname(tree) != above:
                    continue
                with open(path.with_suffix(".lock"), "a", encoding="ascii") as lock:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    gone = os.path.join(above, f"{GONE_PREFIX}{os.path.basename(tree)}-{os.getpid()}")
                    if is_work_tree(tree) and state["made"] == identity(tree):
                        os.rename(tree, gone)
                        shutil.rmtree(gone, ignore_errors=True)
                        removed.append(tree)
                    # The state of a tree that somebody else removed tells nothing about a later one.
                    path.unlink()
        if removed:
            git(repo, "worktree", "prune")
        return {"kind": "clean", "removed": removed}

    def serve(self) -> int:
        """Do each step that the near process asks for, until it says goodbye or its connection ends."""
        farm.adopt_orphans()
        threading.Thread(target=self.read_messages, daemon=True).start()
        threading.Thread(target=self.beat, daemon=True).start()
        while True:
            head, body = self.messages.get()
            kind = head["kind"]
            try:
                if kind == "look":
                    self.answer(self.look(head))
                elif kind == "take":
                    self.answer(self.take(head))
                elif kind == "git-facts":
                    self.answer(self.git_facts(head))
                elif kind == "git":
                    self.take_git(head, body)
                elif kind == "compare":
                    self.answer(self.compare(body))
                elif kind == "files":
                    self.store(head, body)
                elif kind == "refresh":
                    self.refresh()
                    self.answer({"kind": "refresh"})
                elif kind == "configure":
                    self.answer(self.configure(head, body))
                elif kind == "run":
                    self.answer(self.run(head, body))
                elif kind == "records":
                    self.answer(self.send_records(head))
                elif kind == "changes":
                    self.answer(self.send_changes())
                elif kind == "clean":
                    self.answer(self.clean(head))
                elif kind == "bye":
                    return 0
            except (AwayError, OSError, ValueError, KeyError, subprocess.SubprocessError) as problem:
                name = "" if isinstance(problem, AwayError) else f"{type(problem).__name__}: "
                self.answer({"kind": "problem", "text": f"{name}{problem}"})


def main(work: str) -> int:
    """Serve one call.  `work` is the work directory of the far processes of this host."""
    code = Far(work).serve()
    sys.stdout.flush()
    return code
