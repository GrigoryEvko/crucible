"""away — run a call of `loop test` or of `loop heavy` on the least busy build host, with the result that it has here.

usage: loop test BUILD_DIR [--on auto|here|HOST] ...           (assay.loop.affected, the preset value is auto)
       loop heavy [--on auto|here|HOST] ... -- COMMAND...      (assay.loop.heavy, the preset value is here)

Hosts
    The file HOST_FILE of the work directory of the gate names the other build hosts, each one by its name for ssh, with
    spaces or line ends between them (assay.loop.farm_near).  The first one also helps a landing.  So a third host is
    one more word in that file.  With no file, each call runs here.

    A second host has the main work tree of the repository at the same path, and the same compilers, tools and packages
    at the same paths.  Before a call goes there, the two hosts compare the processor, the version of Python, the
    system headers, the programs of the compiler and the names of the pinned tools.  With a difference, the call runs
    here, and one line names the difference.  A tool counts when the pins of the tree name it and this host has it.  A
    tool of a different pin and the staging directory of an install do not count, because no run of the tree reads them.
    So an install for one tree on one host keeps the calls of each other tree.

Choice
    With --on auto, which is the preset value, the call goes to the host with the smallest cost (cost()).  The cost is
    the usual time of a call, plus the time of a first build on a host with no build directory of the tree, times one
    plus the load of the host for each of its CPUs.  The load is the larger of two numbers: the CPUs that work now, and
    the slots of the calls and of the leases that run there.  A call that just started uses no CPU yet, but its slots
    count at once.  Each call holds a file with its host and its slots until its end (reserved()), and one lock lets
    one call choose at a time.  So two calls that start together do not both see an idle host.  A call that gets no
    verdict on its host moves its slots here before it runs again.

    The free memory counts too.  When it holds only some of the jobs of the call (heavy.jobs_for_memory()), the leases
    of the call wait there, and the cost grows by the count of its jobs divided by that of the jobs that fit.

    These calls always run here:
      * a call in a different heavy step, such as a step of a landing or a command of `loop heavy`
      * a call with --plan, and a call with a word for ctest that names a path, because its file must be here
      * a call for the main work tree, or for a tree that is no work tree of the repository.
    With --no-build, a call goes to the host of the last build of the build directory, because its programs are there.  A
    command of `loop heavy` with no build in it, such as a ctest, goes there too.  So does a call with --only or
    --labels: it runs some tests only, and a guard among them reads the records that the other ones left before.

Tree
    The near host sends the text of each file of the tree: its mode and its digest.  The far host answers with the names
    of the files whose text is different there, and only these go over (away_far.Files).  So the content decides, and
    no time of a file does.  Each file gets the time of its write there.  Changed files and new files go over too, but
    no build directory does.  When the near tree changes while it goes over, the hosts compare it again.

    Git goes over too: the missing objects as one pack, the commit of the tree, its index, and the main branch, which
    only moves forward.  Some rules compare the tree with them.  The far tree has no branch.

    The near tree can change during a run, because the run reads its copy.  The last line of a call names the commit and
    the count of the changed files of that copy.

Build
    A build directory never goes over.  The far host configures its own one with the CMake cache of the near one, so an
    option that a person gave to CMake holds there too.  The first build of a tree on a host compiles each unit that the
    ccache of that host does not hold.

Changes
    A command can change files of the tree, as `loop derive --write` does.  Each such change comes back, and each new
    and each removed file, so the tree here is as after a run here.  No build directory comes back.  When the same file
    changed here during the run, the file here stays, and one line names it.

Verdict
    Only a message with the exit of the command gives a verdict.  When the connection ends before it, when a step before
    the run fails, or when a red run names a full disk or a lack of memory, the call runs again here, and one line tells
    the reason.  So a second host can cost time, and it gives no wrong verdict.

Stop
    An interrupt, a SIGTERM and a SIGHUP of the call send a stop to the far process, and the call waits for its end.  The
    end of the call itself closes the connection, also after a SIGKILL, and the far process then ends its run
    (assay.loop.away_far).  A connection that stays silent for LOST_S counts as lost on each side.

Records
    After a run there, the records of that run come back into the build directory here, and assay.loop.away_records
    tells what a reader can trust after it.

    The call also keeps the measurements of the run in a file that stays when the build directory goes
    (assay.loop.runs).

Trees that are gone
    Each call tells the far host which work trees are here.  The far host then removes each tree that a call made there
    and that is no longer here, with its build directories.  It keeps each tree that a call did not make.
"""

import contextlib
import fcntl
import hashlib
import json
import marshal
import os
import queue
import resource
import secrets
import shlex
import subprocess
import sys
import tempfile
import threading
import time
from collections.abc import Callable, Iterator, Mapping, Sequence
from concurrent.futures import Future, ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from typing import TextIO

from assay.core import cache, git, jobserver
from assay.core import pins as pin_table
from assay.core import record as cost_record
from assay.core import report as check_report
from assay.loop import away_far, away_records, farm, farm_near, heavy, runs
from assay.loop.away_far import AwayError
from assay.loop.farm import Head

# The two values of --on that are no name of a host.
AUTO, HERE = "auto", "here"
# The name of the command that a line of a call of `loop test` starts with.
TEST_TITLE = "loop test"
# The folder of the calls in the work root, on each host.
WORK_NAME = "away"
# The usual time of a call, and the time that a first build of a tree on a host adds, in seconds (cost()).
USUAL_S = 120.0
FIRST_S = 30.0
# The megabytes that the disk of a far host must have free for a build directory that is there, and for a first one.
FREE_MB = 20_000
FIRST_FREE_MB = 60_000
# The megabytes of a free disk below which a red run can have the full disk as its cause.
FULL_MB = 2_000
# The most seconds of the start of a far process with its load, and the seconds with no message after which a connection
# counts as lost.  The far process gives a sign of life each away_far.BEAT_S.
LOGIN_S = 20.0
LOST_S = 60.0
# The most logins at one time.  The server of ssh refuses some of them when ten wait.
LOGINS = 4
# The seconds between two looks at the lock of a far tree that a different call holds.
TAKE_S = 2.0
# The names of the changed files that a line shows.
SHOWN = 12
# The most compares of a tree that changes while it goes over, and the bytes of the files of one message.
COMPARES = 6
MESSAGE_BYTES = 32 << 20
# The most seconds that a call waits for the end of its run after a stop.
STOP_S = 90.0
# The names and the starts of the names of the variables that belong to a host or to a session, so the far host gives its
# own ones, and the ends of the names that hold a secret, which no run needs.
OWN_NAMES = frozenset({"MAKEFLAGS", "MFLAGS", "DBUS_SESSION_BUS_ADDRESS", "DISPLAY", "PWD", "OLDPWD", "SHLVL", "_"})
OWN_PREFIXES = ("SSH_", "XDG_RUNTIME", "XDG_SESSION", "CLAUDE", "ANTHROPIC", "CODEX", "SYSTEMD_", "GIT_")
SECRET_WORDS = ("TOKEN", "SECRET", "PASSWORD", "API_KEY", "CREDENTIAL")
# The soft limits that a run takes from its caller.
LIMITS = (resource.RLIMIT_NOFILE, resource.RLIMIT_CORE, resource.RLIMIT_STACK, resource.RLIMIT_MEMLOCK)
# The folder of the modules whose texts go over, and the program of the far host.  It reads the texts of the modules, makes each module in memory, and starts the last one.
MODULES = Path(__file__).resolve().parent
START = """import json, os, sys, types
left, parts = {size}, []
while left:
    part = os.read(0, min(left, 65536))
    if not part:
        sys.exit("the text of the far process ended early")
    parts.append(part)
    left -= len(part)
for name in ("assay", "assay.loop"):
    sys.modules[name] = types.ModuleType(name)
    sys.modules[name].__path__ = []
for name, text in json.loads(b"".join(parts)).items():
    module = sys.modules["assay.loop." + name] = types.ModuleType("assay.loop." + name)
    module.__file__ = name + ".py"
    setattr(sys.modules["assay.loop"], name, module)
    exec(compile(text, name + ".py", "exec"), module.__dict__)
sys.exit(module.main({work!r}))
"""


@dataclass(frozen=True, slots=True)
class Host:
    """A second host: its name for ssh, the words that start a program there, and its main work tree."""

    name: str
    shell: tuple[str, ...]
    repo: str

    def tree_of(self, repo: str, tree: str) -> str:
        """Return the path on that host of a work tree of the near repository."""
        return self.repo + tree.removeprefix(repo)


@dataclass(frozen=True, slots=True)
class Look:
    """What a call knows of one host: the CPUs that work, its CPUs, its free memory, and if it has the build directory."""

    name: str
    busy: float
    cpus: int
    free_mb: int
    has_build: bool


@dataclass(frozen=True, slots=True)
class Call:
    """One call: its tree, the name of its build directory in the tree, or "" for a command that names none, and its slots.

    `command` gives the words of the call from the path of the tree and the path of `given`, a file outside the tree
    that the call reads.  `must_build` tells if the call builds, and `is_partial` if it leaves out tests by a choice of
    the caller.
    """

    repo: str
    tree: str
    build: str
    jobs: int
    command: Callable[[str, str], list[str]]
    given: bytes = b""
    must_build: bool = True
    title: str = TEST_TITLE
    is_partial: bool = False


def hosts(work: Path) -> list[Host]:
    """Return each other host that HOST_FILE of the work directory of the gate names (the hosts)."""
    try:
        names = (work / farm_near.HOST_FILE).read_text(encoding="utf-8").split()
    except OSError:
        return []
    options = [word for each in farm_near.SSH_OPTIONS for word in ("-o", each)]
    return [Host(name, ("ssh", *options, name), "") for name in names]


# ── The choice ─────────────────────────────────────────────────────


def cost(look: Look, held: int, jobs: int) -> float:
    """Return the expected seconds of a call of some jobs on a host (the choice).

    Args:
        look: What the call knows of the host
        held: The slots of the calls and of the leases that run there
        jobs: The most jobs of the call
    """
    first_s = 0.0 if look.has_build else FIRST_S
    fitting = heavy.jobs_for_memory(jobs, lambda: look.free_mb / heavy.MB_PER_GB)
    return (USUAL_S + first_s) * (1.0 + max(look.busy, float(held)) / look.cpus) * jobs / fitting


def is_live(path: Path) -> bool:
    """Tell if a process holds the lock of a file."""
    try:
        with open(path, encoding="utf-8") as handle:
            return heavy.is_locked_descriptor(handle.fileno())
    except OSError:
        return False


def reserved_slots(folder: Path) -> dict[str, int]:
    """Return the slots of the calls that run now, by the name of their host, and remove the file of each ended call."""
    found: dict[str, int] = {}
    for path in folder.glob("*.call"):
        if not is_live(path):
            path.unlink(missing_ok=True)
            continue
        with contextlib.suppress(OSError, ValueError):
            name, slots = path.read_text(encoding="utf-8").split()
            found[name] = found.get(name, 0) + int(slots)
    return found


def leased_slots() -> int:
    """Return the most slots of the leases of the slot pool of this host that are no lease of a landing."""
    markers = heavy.Lease(heavy.host_pool(), 1, False).markers()
    return sum(marker.cap for marker in markers if not marker.is_gate)


@contextlib.contextmanager
def choosing(folder: Path) -> Iterator[None]:
    """Hold the lock of the files of the calls for the block, so that one call at a time reads or writes them."""
    with open(folder / "choice.lock", "a", encoding="ascii") as turn:
        fcntl.flock(turn, fcntl.LOCK_EX)
        yield


@dataclass(slots=True)
class Place:
    """The host of a call, and the open file that holds the slots of the call there."""

    folder: Path
    file: TextIO
    slots: int
    name: str = ""

    def write(self, name: str) -> None:
        """Write the host and the slots.  The caller holds the lock of the files."""
        self.name = name
        self.file.seek(0)
        self.file.truncate()
        self.file.write(f"{name} {self.slots}\n")
        self.file.flush()

    def move(self, name: str) -> None:
        """Hold the slots of the call on a different host from now on."""
        with choosing(self.folder):
            self.write(name)


@contextlib.contextmanager
def reserved(folder: Path, looks: Sequence[Look], jobs: int) -> Iterator[Place]:
    """Choose the host with the smallest cost, and hold the slots of the call there for the block.

    With equal costs, the first look wins.  The kernel frees the lock of the file with this process.
    """
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / f"{os.getpid()}-{secrets.token_hex(4)}.call"
    with choosing(folder):
        held = reserved_slots(folder)
        held[HERE] = max(held.get(HERE, 0), leased_slots())
        costs = {look.name: cost(look, held.get(look.name, 0), jobs) for look in looks}
        # The file gets its lock before its name, so no other call removes it.
        fresh = path.with_suffix(".new")
        place = Place(folder, open(fresh, "w", encoding="utf-8"), jobs)  # noqa: SIM115
        fcntl.flock(place.file, fcntl.LOCK_EX)
        place.write(min(costs, key=lambda each: costs[each]))
        os.replace(fresh, path)
    try:
        yield place
    finally:
        path.unlink(missing_ok=True)
        place.file.close()


# ── The connection ─────────────────────────────────────────────────


class Line:
    """The connection to the far process of one host."""

    def __init__(self, host: Host, work: Path) -> None:
        """Start the far process.  At most LOGINS calls of this host log in at one time."""
        self.host = host
        self.turn = threading.Lock()
        self.messages: queue.Queue[tuple[Head, bytes] | None] = queue.Queue()
        self.errors = tempfile.TemporaryFile()  # noqa: SIM115
        self.login = self.take_login(work / "logins")
        texts = {name: (MODULES / f"{name}.py").read_text(encoding="utf-8") for name in ("farm", "away_far")}
        code = json.dumps(texts).encode()
        start = START.format(size=len(code), work=str(work))
        self.child = subprocess.Popen(
            [*host.shell, f"python3 -c {shlex.quote(start)}"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=self.errors,
            # An interrupt of the terminal then reaches only this process, which sends a stop.
            start_new_session=True,
        )
        self.write(code)
        threading.Thread(target=self.read_messages, daemon=True).start()
        threading.Thread(target=self.beat, daemon=True).start()

    @staticmethod
    def take_login(folder: Path) -> int:
        """Wait for one of LOGINS places, and return its descriptor.  The first message frees the place."""
        folder.mkdir(parents=True, exist_ok=True)
        until = time.monotonic() + LOGIN_S
        while True:
            for number in range(LOGINS):
                place = os.open(folder / str(number), os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
                try:
                    fcntl.flock(place, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    return place
                except BlockingIOError:
                    if number == LOGINS - 1 and time.monotonic() > until:
                        return place
                    os.close(place)
            time.sleep(0.05)

    def write(self, data: bytes) -> None:
        """Write some bytes to the far process.  After the end of the connection, the reader tells the reason."""
        assert self.child.stdin is not None
        with self.turn, contextlib.suppress(OSError, ValueError):
            self.child.stdin.write(data)
            self.child.stdin.flush()

    def send(self, head: Head, body: bytes = b"") -> None:
        """Send one message."""
        self.write(farm.encoded(head, body))

    def beat(self) -> None:
        """Send a sign of life each BEAT_S, until the far process ended."""
        while self.child.poll() is None:
            self.send({"kind": "beat"})
            time.sleep(away_far.BEAT_S)

    def read_messages(self) -> None:
        """Put each message of the far process into the queue, and None at the end of the connection."""
        assert self.child.stdout is not None
        try:
            while True:
                self.messages.put(farm.read_message(self.child.stdout))
                if self.login >= 0:
                    os.close(self.login)
                    self.login = -1
        except EOFError, OSError, ValueError:
            self.messages.put(None)

    def receive(self, login_s: float = 0.0) -> tuple[Head, bytes]:
        """Return the next message that is no sign of life.  The first one has the limit `login_s`.

        Raises:
            AwayError: If the connection ended or stayed silent, or if the far process names a problem
        """
        within_s = login_s or LOST_S
        while True:
            try:
                found = self.messages.get(timeout=within_s)
            except queue.Empty:
                raise AwayError(f"{self.host.name} gives no sign of life for {within_s:.0f} s") from None
            if found is None:
                self.messages.put(None)
                self.errors.seek(0)
                text = self.errors.read().decode("utf-8", "replace").strip()[-300:]
                raise AwayError(f"the connection to {self.host.name} ended{f' ({text})' if text else ''}")
            if found[0]["kind"] == "problem":
                raise AwayError(f"{self.host.name}: {found[0]['text']}")
            if found[0]["kind"] != "beat":
                return found

    def ask(self, head: Head, body: bytes = b"") -> Head:
        """Send one message, and return the head of its answer."""
        self.send(head, body)
        return self.receive()[0]

    def close(self) -> None:
        """End the connection.  A far process that still does a step then ends it."""
        self.send({"kind": "bye"})
        assert self.child.stdin is not None
        with self.turn, contextlib.suppress(OSError, ValueError):
            self.child.stdin.close()
        try:
            self.child.wait(5.0)
        except subprocess.TimeoutExpired:
            self.child.kill()
            self.child.wait()
        if self.login >= 0:
            os.close(self.login)
            self.login = -1
        self.errors.close()


# ── The copy of the tree ───────────────────────────────────────────


def staged_blobs(tree: str) -> list[str]:
    """Return the names of the objects of the index that the commit of a tree does not have.

    A new file with no content in the index has a name of zeros, and it has no object.
    """
    raw = git.run(Path(tree), "diff", "--cached", "--raw", "--no-renames", "--no-abbrev", "-z", "HEAD", "--")
    names = [part.split()[3] for part in raw.decode("utf-8", "surrogateescape").split("\0") if part.startswith(":")]
    return sorted({name for name in names if name.strip("0")})


def send_git(line: Line, call: Call, far_tree: str) -> str:
    """Give the far host the commit, the index and the main branch of the near tree, and return the commit."""
    tree = Path(call.tree)
    head, main = git.head(tree), git.run(tree, "rev-parse", away_far.BRANCH).decode().strip()
    index_path = Path(git.run(tree, "rev-parse", "--path-format=absolute", "--git-path", "index").decode().strip())
    index = index_path.read_bytes()
    digest = hashlib.blake2b(index, digest_size=16).hexdigest()
    facts = line.ask({"kind": "git-facts", "repo": line.host.repo, "tree": far_tree, "commits": [head, main]})
    is_new = digest != facts["index"]
    pack = b""
    if is_new or {head, main} - set(facts["has"]):
        known = [name for name in (facts["main"], facts["head"]) if name and away_far.has_commit(call.tree, name)]
        wanted = [head, main, *staged_blobs(call.tree), *(f"^{name}" for name in dict.fromkeys(known))]
        words = ("pack-objects", "--revs", "--stdout", "--thin", "--delta-base-offset", "-q")
        pack = git.run(tree, *words, stdin=("\n".join(wanted) + "\n").encode())
        # The head of a pack holds the count of its objects.
        pack = pack if int.from_bytes(pack[8:12]) else b""
    body = pack + (index if is_new else b"")
    sent: Head = {"kind": "git", "repo": line.host.repo, "head": head, "main": main, "index": digest, "pack": len(pack)}
    line.send(sent, body)
    return head


def send_files(line: Line, files: away_far.Files) -> tuple[dict[str, str], int]:
    """Make the far tree equal to the near one, and return its names and the count of those that were different.

    Raises:
        AwayError: If the near tree changes at each compare
    """
    changed = 0
    names = files.names()
    for _ in range(COMPARES):
        found = line.ask({"kind": "compare"}, json.dumps(names).encode())
        changed += int(found["changed"])
        entries: list[tuple[str, int, int, str | None]] = []
        texts: list[str] = []
        parts: list[bytes] = []
        size = 0
        for name in found["wanted"]:
            path = os.path.join(files.top, name)
            with contextlib.suppress(FileNotFoundError):
                status = os.lstat(path)
                target = os.readlink(path) if os.path.islink(path) else None
                data = b"" if target is not None else farm.read_file(path)
                entries.append((name, status.st_mode & 0o777, len(data), target))
                texts.append("" if target is not None else away_far.text_of(status.st_mode, data))
                parts.append(data)
                size += len(data)
            if size >= MESSAGE_BYTES:
                line.send({"kind": "files", "entries": entries, "texts": texts}, b"".join(parts))
                entries, texts, parts, size = [], [], [], 0
        if entries:
            line.send({"kind": "files", "entries": entries, "texts": texts}, b"".join(parts))
        before, names = names, files.names()
        if names == before:
            line.ask({"kind": "refresh"})
            return names, changed
    raise AwayError(f"{files.top} changed during each of {COMPARES} copies")


def settings_digest(data: bytes) -> str:
    """Return the digest of the entries of a CMake cache that a person or a preset can set, and of its cmake.

    CMake writes its internal entries again at each configure, so they tell no change of the options.  The entry
    CMAKE_COMMAND is internal too, and the far build directory must take the cmake of the near one.
    """
    kept = [
        line
        for line in data.splitlines()
        if line[:1] not in (b"", b"#", b"/") and (b":INTERNAL=" not in line or line.startswith(b"CMAKE_COMMAND:"))
    ]
    return hashlib.sha256(b"\n".join(sorted(kept))).hexdigest()


def configure(line: Line, call: Call, environment: Mapping[str, str]) -> bool:
    """Give the far build directory the CMake cache of the near one, and tell if the far host configured again.

    With no near cache, the call configures a far build directory by its preset, as it does here (assay.loop.affected).
    """
    try:
        data = Path(call.tree, call.build, away_far.CACHE_FILE).read_bytes()
    except FileNotFoundError:
        return False
    named = [text for text in data.decode("utf-8", "replace").splitlines() if text.startswith("CMAKE_COMMAND:")]
    cmake = named[0].partition("=")[2] if named else "cmake"
    head: Head = {"kind": "configure", "build": call.build, "digest": settings_digest(data), "cmake": cmake}
    return bool(line.ask({**head, "environment": environment}, data)["is_new"])


def sent_environment() -> dict[str, str]:
    """Return the variables of this process that a run takes over, with none of a session, of a host or of a secret."""
    return {
        name: value
        for name, value in os.environ.items()
        if name not in OWN_NAMES
        and not name.startswith(OWN_PREFIXES)
        and not any(word in name.upper() for word in SECRET_WORDS)
    }


# ── The records ────────────────────────────────────────────────────


def take_changes(line: Line, call: Call, files: away_far.Files, names: Mapping[str, str]) -> None:
    """Take each change that the command made in the far tree into the near one (the changes).

    `names` holds the text of each file at the start of the run.  A file that changed here since then stays.
    """
    line.send({"kind": "changes"})
    now = files.names()
    taken: list[str] = []
    kept: list[str] = []
    while True:
        head, body = line.receive()
        if head["kind"] == "changes":
            break
        name = str(head["name"])
        if now.get(name) == head["text"]:
            continue
        if now.get(name) != names.get(name):
            kept.append(name)
            continue
        path = os.path.join(call.tree, name)
        if head["text"] == away_far.FOLDER:
            away_far.make_folders(call.tree, [name])
        else:
            farm.store_file(path, int(head["mode"]), head["link"], memoryview(body), None)
        taken.append(name)
    gone = [str(name) for name in head["gone"] if str(name) in now]
    changed = {name for name in gone if now[name] != names.get(name)}
    away_far.remove_strange(call.tree, set(gone) - changed)
    taken += sorted(set(gone) - changed)
    kept += sorted(changed)
    if taken:
        more = f" and {len(taken) - SHOWN} more" if len(taken) > SHOWN else ""
        check_report.write_line(
            f"{call.title}: the command changed the tree, also here now: {' '.join(taken[:SHOWN])}{more}"
        )
    for name in kept:
        check_report.write_line(
            f"{call.title}: {name} changed on both hosts, and the file of this host stays.  Run the command again"
        )


def take_records(line: Line, call: Call, code: int) -> tuple[away_records.Records, list[Path]]:
    """Take the records of the run that ended into the build directories here, and add its lines to the loop histories.

    A different call can use a build directory at this moment.  The function then waits for its end, as that call would
    wait for this one.  It returns the records, and the files that keep the measurements (assay.loop.runs).
    """
    from compression import zstd

    from assay.loop import history

    records = away_records.Records(Path(call.tree))
    is_test = call.title == TEST_TITLE
    line.send({"kind": "records", "builds": [call.build] if is_test else []})
    with contextlib.ExitStack() as stack:
        locked: set[str] = set()
        while True:
            head, body = line.receive()
            if head["kind"] == "sent":
                break
            data, at = zstd.decompress(body), 0
            for name, size in head["entries"]:
                build = str(name).partition(os.sep)[0]
                if build not in locked:
                    lock = records.tree / build / away_records.STATE_LOCK
                    lock.parent.mkdir(parents=True, exist_ok=True)
                    fcntl.flock(stack.enter_context(open(lock, "w", encoding="ascii")), fcntl.LOCK_EX)
                    locked.add(build)
                records.take(str(name), data[at : at + size])
                at += size
        lines = {str(build): json.loads(text) for build, text in head["history"].items()}
        for build, last in lines.items():
            history.append_line(records.tree / build, last)
    found = [
        runs.write_run(records.tree, records.tree / build, code, lines.get(build, {"host": line.host.name}), rows)
        for build, rows in records.rows.items()
    ]
    return records, [path for path in found if path is not None]


# ── The call ───────────────────────────────────────────────────────


class Output:
    """The output of a far command: it goes to the streams of this process, and its texts tell an error of the host."""

    def __init__(self) -> None:
        """Hold no text."""
        self.last = b""
        self.host_error = ""

    def write(self, stream: int, data: bytes) -> None:
        """Write a part of the output, and look for a text of farm_near.HOST_ERRORS in it."""
        view = memoryview(data)
        while view:
            view = view[os.write(stream, view) :]
        seen = self.last + data
        self.host_error = self.host_error or next((text.decode() for text in farm_near.HOST_ERRORS if text in seen), "")
        self.last = seen[-64:]


def follow(line: Line, call: Call, far_tree: str, given: str, environment: Mapping[str, str]) -> int:
    """Run the command on the far host, write its output here, and return its exit.

    Raises:
        AwayError: If the connection ended before the end of the command, or a red run names an error of its host
    """
    sys.stdout.flush()
    sys.stderr.flush()
    output = Output()
    line.send({"kind": "run", "words": call.command(far_tree, given), "environment": dict(environment)}, call.given)
    while True:
        head, body = line.receive()
        if head["kind"] == "text":
            output.write(int(head["stream"]), body)
            continue
        code = int(head["exit"])
        if code != 0 and (output.host_error or int(head["disk_mb"]) < FULL_MB):
            cause = output.host_error or "a full disk"
            raise AwayError(f"the run on {line.host.name} is red, and its output names a problem of that host: {cause}")
        return code


def stop(line: Line) -> None:
    """Stop the run on the far host, and wait for its end.  A second interrupt ends the wait."""
    check_report.write_line(f"loop: the call stops its run on {line.host.name}")
    line.send({"kind": "stop"})
    until = time.monotonic() + STOP_S
    with contextlib.suppress(AwayError):
        while time.monotonic() < until and line.receive()[0]["kind"] != "end":
            pass


def run_there(line: Line, call: Call, files: away_far.Files, given: str) -> int:
    """Copy the tree, run the command and take the records back, and return the exit of the command.

    Raises:
        AwayError: If the call has no verdict of the far host
    """
    started = time.monotonic()
    far_tree = line.host.tree_of(call.repo, call.tree)
    head = send_git(line, call, far_tree)
    names, changed = send_files(line, files)
    dirty = len(git.changed_files(Path(call.tree), head))
    state = f"commit {head[:10]} with {dirty} changed files" if dirty else f"commit {head[:10]}"
    check_report.write_line(
        f"{call.title}: {line.host.name} has the tree now ({state}): {changed} of {len(names)} files were different, "
        f"{time.monotonic() - started:.1f} s"
    )
    environment = sent_environment()
    if call.build and configure(line, call, environment):
        check_report.write_line(
            f"{call.title}: {line.host.name} configured {call.build} with the CMake cache of this host"
        )
    code = follow(line, call, far_tree, given, environment)
    try:
        take_changes(line, call, files, names)
        records, kept = take_records(line, call, code)
        trees = [line.host.tree_of(call.repo, str(tree)) for tree in work_trees(call.tree)]
        gone = line.ask({"kind": "clean", "repo": line.host.repo, "trees": trees})["removed"]
    except (AwayError, OSError, ValueError) as problem:
        check_report.write_line(
            f"{call.title}: the exit {code} stands, but not each change and each record of the run is here: {problem}"
        )
        return code
    tests, steps = records.count(cost_record.TEST), records.count(*cost_record.BUILD_STEPS)
    text = f"{call.title}: this run was on {line.host.name}, with {state}"
    if tests or steps:
        text += f".  The records of its {tests} tests and {steps} compiles and links are here, and its programs are not"
        text += ".  Give --on here for a build with its programs here"
    check_report.write_line(f"{text}.")
    for path in kept:
        check_report.write_line(f"{call.title}: {path} keeps the measurements of this call")
    for tree in gone:
        check_report.write_line(f"{call.title}: {line.host.name} removed {tree}, which is no longer on this host")
    return code


def work_trees(tree: str) -> list[Path]:
    """Return each work tree of the repository of a tree."""
    listed = git.run(Path(tree), "worktree", "list", "--porcelain", "-z").decode("utf-8", "surrogateescape")
    return [Path(part.removeprefix("worktree ")) for part in listed.split("\0") if part.startswith("worktree ")]


def reason_here(call: Call, words: Sequence[str]) -> str:
    """Return why a call must run on this host, or "" for one that can go to a second host (the choice)."""
    if jobserver.client_path(os.environ) is not None or heavy.STEP_VARIABLE in os.environ:
        return "it is a part of a different heavy step"
    if heavy.POOL_VARIABLE in os.environ:
        return "it has a private slot pool"
    if any(os.sep in word for word in words):
        return "a word for ctest names a path"
    if not call.tree.startswith(call.repo + os.sep) or not Path(call.tree, ".git").is_file():
        return "its tree is no linked work tree of the repository"
    if call.build and (os.sep in call.build or not call.build.startswith(farm.BUILD_MARK)):
        return "its build directory is not at the top of the tree"
    return ""


class Known:
    """What this host keeps of a tree between two calls: the digest of each file, and the host of each build directory."""

    def __init__(self, work: Path, tree: str) -> None:
        """Read the file of the tree, if there is one."""
        key = hashlib.sha256(tree.encode("utf-8", "surrogateescape")).hexdigest()[:16]
        self.path = work / "near" / f"{os.path.basename(tree)}-{key}"
        held: dict[str, dict[str, object]] = {}
        with contextlib.suppress(OSError, ValueError, EOFError, TypeError):
            held = marshal.loads(self.path.read_bytes())
        self.files = away_far.Files(tree, held.get("files"))  # type: ignore[arg-type]
        self.last = {str(name): str(host) for name, host in held.get("last", {}).items()}

    def save(self) -> None:
        """Write the file of the tree."""
        with contextlib.suppress(OSError):
            self.path.parent.mkdir(parents=True, exist_ok=True)
            away_far.write_file(str(self.path), marshal.dumps({"files": self.files.kept, "last": self.last}))


def compared_paths() -> list[str]:
    """Return the paths whose content must be the same on the two hosts: the system headers and the compiler."""
    from assay.setup import gcc

    programs: list[str] = []
    for driver in gcc.toolchain_compilers():
        with contextlib.suppress(farm.FarmError):
            programs += farm.compiler_programs(str(driver))
    return [farm.HEADERS, *dict.fromkeys(programs)]


def pinned_tools(root: Path) -> list[str]:
    """Return the names of the directories in a tools directory that hold a tool at a pin of this tree, sorted.

    Complexity: linear in the tools, with one run of the compiler that names a built tool.
    """
    from assay.setup import install

    table = pin_table.load()
    names: list[str] = []
    for tool in install.TOOLS.values():
        with contextlib.suppress(install.InstallError):
            directory = install.directory_of(tool, install.pin_of(tool, table), root, table)
            if directory.is_dir():
                names.append(directory.name)
    return sorted(names)


@dataclass(slots=True)
class Candidate:
    """A host that answered: its connection, its look, and the path of the file outside the tree of the call there."""

    line: Line
    look: Look
    given: str


class Search:
    """The look of one call at each other host."""

    def __init__(self, call: Call, work: Path, must_wait: bool) -> None:
        """Hold the call and the work directory.  With `must_wait`, a call waits for a tree that a different call uses."""
        self.call = call
        self.work = work
        self.must_wait = must_wait
        self.paths = compared_paths()
        self.tools = str(cache.tools_root())
        self.pinned = pinned_tools(cache.tools_root())
        self.lines: list[Line] = []

    def look(self, host: Host, facts: Future[dict[str, str]]) -> Candidate:
        """Open the connection to a host, take its tree, and return what it answers.

        Raises:
            AwayError: If the host does not answer, if a different call uses the tree there, or if a fact is different
        """
        line = Line(host, self.work)
        self.lines.append(line)
        tree = host.tree_of(self.call.repo, self.call.tree)
        limits = [(number, resource.getrlimit(number)[0]) for number in LIMITS]
        mask = os.umask(0o022)
        os.umask(mask)
        take: Head = {"kind": "take", "tree": tree, "limits": limits, "umask": mask}
        line.send(take)
        taken = line.receive(LOGIN_S)[0]
        while not taken["is_taken"]:
            if not self.must_wait:
                raise AwayError(f"a different call uses the tree on {host.name}")
            time.sleep(TAKE_S)
            taken = line.ask(take)
        far = line.ask(
            {"kind": "look", "tree": tree, "build": self.call.build, "paths": self.paths, "tools": self.tools}
        )
        near = facts.result()
        different = [name for name, value in near.items() if far["facts"].get(name) != value]
        different += [f"{self.tools}/{name}" for name in self.pinned if name not in far["tools"]]
        if different:
            raise AwayError(f"{host.name} is not equal to this host, see {different[0]}")
        least = FREE_MB if far["has_build"] else FIRST_FREE_MB
        if far["disk_mb"] < least:
            raise AwayError(f"{host.name} has {far['disk_mb'] >> 10} GB of free disk, and a run needs {least >> 10} GB")
        look = Look(host.name, float(far["busy"]), int(far["cpus"]), int(far["free_mb"]), bool(far["has_build"]))
        return Candidate(line, look, str(taken["given"]))

    def close(self) -> None:
        """End each connection that is still open."""
        for line in self.lines:
            line.close()


@contextlib.contextmanager
def called(
    call: Call, on: str, words: Sequence[str] = (), others: Sequence[Host] | None = None
) -> Iterator[int | None]:
    """Run a call on the host that `on` names, and give its exit, or None for a call that the caller must run here.

    The block holds the slots of the call on its host, also for a call that runs here.  `words` are the words of the
    caller for ctest, and `others` are the other hosts of a test.

    Raises:
        AwayError: If `on` names no known host
    """
    work = cache.work_root() / WORK_NAME
    known = hosts(cache.work_root() / "land") if others is None else list(others)
    known = [Host(host.name, host.shell, host.repo or call.repo) for host in known]
    if on not in (AUTO, HERE) and on not in (host.name for host in known):
        names = " ".join([AUTO, HERE, *(host.name for host in known)])
        raise AwayError(f"--on takes one of these names: {names}")
    reason = reason_here(call, words)
    if on not in (AUTO, HERE) and reason:
        check_report.write_line(f"{call.title}: the call runs here and not on {on}, because {reason}")
    kept = Known(work, call.tree)
    if on == AUTO and (call.is_partial or not call.must_build):
        on = kept.last.get(call.build, HERE)
    if on == HERE or reason or not known:
        if call.must_build and kept.last.get(call.build, HERE) != HERE:
            kept.last[call.build] = HERE
            kept.save()
        yield None
        return
    asked = [host for host in known if on in (AUTO, host.name)]
    search = Search(call, work, on != AUTO)
    with contextlib.ExitStack() as stack:
        stack.callback(search.close)
        found: dict[str, Candidate] = {}
        with ThreadPoolExecutor(len(asked) + 3) as pool:
            facts = pool.submit(away_far.host_facts, search.paths)
            busy = pool.submit(away_far.busy_cpus)
            pool.submit(kept.files.names)
            for host, answer in [(host, pool.submit(search.look, host, facts)) for host in asked]:
                try:
                    found[host.name] = answer.result()
                except (AwayError, OSError) as problem:
                    check_report.write_line(f"{call.title}: {problem}.  So the call does not go to {host.name}")
        has_build = Path(call.tree, call.build, away_far.CACHE_FILE).is_file()
        looks = [candidate.look for candidate in found.values()]
        if on == AUTO or not looks:
            looks.insert(0, Look(HERE, *busy.result(), farm.free_memory_mb(), has_build))
        place = stack.enter_context(reserved(work / "calls", looks, call.jobs))
        name = place.name
        loads = ", ".join(
            f"{look.name} {look.busy:.0f} of {look.cpus} CPUs busy and {look.free_mb >> 10} GB free" for look in looks
        )
        check_report.write_line(f"{call.title}: this call runs {'here' if name == HERE else f'on {name}'} ({loads})")
        code: int | None = None
        if name != HERE:
            candidate = found[name]
            try:
                code = run_there(candidate.line, call, kept.files, candidate.given)
            except KeyboardInterrupt:
                stop(candidate.line)
                raise
            except (AwayError, git.GitError, OSError, ValueError) as problem:
                check_report.write_line(
                    f"{call.title}: {problem}.  So the call has no result of {name}, and it runs here"
                )
        if code is None:
            place.move(HERE)
        kept.last[call.build] = place.name
        kept.save()
        search.close()
        search.lines.clear()
        yield code
