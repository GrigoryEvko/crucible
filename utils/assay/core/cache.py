"""The directory of the content-keyed caches that the guards share, and the bound on each cache.

The root
    Each cache is a subdirectory of one root.  The root is $CRUCIBLE_CACHE_DIR
    when it is set, else $XDG_CACHE_HOME/crucible, else ~/.cache/crucible.
    The value "off" turns every cache off.  assay.core.cache_root holds this
    rule, and it imports only os, for a step meter.  The root is outside each checkout
    and each build directory, so every guard, every build directory and every
    work tree uses what one of them calculated.  The result store of the
    negative fixtures, in utils/assay/loop/fixture/store.py, is the cache
    "neg".

The tools
    The pinned tools (the tree-sitter kit and cmake) live in the
    tools subdirectory of the default root, tools_root(), and
    utils/assay/setup/install.py owns them.  $CRUCIBLE_CACHE_DIR does not
    move them, because a self-test points it at a scratch directory and
    "off" turns each cache off.  No eviction of this module reads that
    subdirectory.

The work root
    A long measurement, such as `loop gauge`, makes a copy of the tree with a
    build directory of its own.  work_root() gives the directory of these
    work directories: $XDG_CACHE_HOME/crucible-work, else
    ~/.cache/crucible-work.  The directory is not in a checkout.  A copy of
    the tree then adds no second CLAUDE.md in a repository, and Claude Code
    loads no such file into an agent.

    The directory is on the disk of the home directory, and not in /tmp,
    which can be a tmpfs in memory.  A copy with its build directory holds
    approximately 2 GB.  The directory is not in the root of the caches,
    because a work directory is no cache.  It has no limit and no eviction,
    and its owner removes it.  $CRUCIBLE_CACHE_DIR does not move it, because
    a measurement points that variable at a scratch root of its own.

The limits
    LIMITS gives the size limit of each subdirectory of the root, in
    allocated bytes.  It is the one place that declares a limit.  The
    eviction of each cache reads its row.  A size in this module is the space
    that a file takes on the disk (st_blocks), so a lock or a small file
    counts with its block.

The compiled modules
    Each master of utils/bin sets sys.pycache_prefix to the cache "pycache",
    so Python writes the compiled form of each module of the package there,
    and no __pycache__ directory goes into the tree.  Python names each
    compiled file after the absolute path of its source, so each checkout and
    each work tree adds its own files.  The loader of each master stamps the
    compiled file of a module out of the installation of Python with the
    CRC-32 and the size of its source.  A source with new bytes then compiles
    again, also after a rewrite in the same second with the same size, such
    as a move of the warm tree of the gate.  A process with no master, such
    as `python3 -c`, keeps the stamp of the time of Python, and with it the
    old form after such a rewrite.  The two stamps match only by a chance of
    1 in 2**32, so a master compiles the form of such a process again.  hold_compiled_bound() holds the cache
    under its row of LIMITS: `guard check` calls it on each run, and it takes
    the eviction turn of the section below.  A removed file costs one compile of its
    module on the next import, so the eviction is safe at each time.

A tree of files
    The compiled modules and the cache "mypy" of the rule types keep each
    entry as a file at a depth of their tool.  files_below() gives each such
    file.  hold_tree_bound() keeps such a cache in its limits at its turn.  It
    also removes at its turn each file of a kind that no run of the tree
    reads.  An example is a database that mypy wrote before the rule stopped
    the SQLite cache of mypy.  A tool that reads a set of entries during one
    long run holds the lock in the shared mode for the run (shared_use()).
    An eviction does not take its turn while a reader holds that lock.

    A tool that also writes more than one file for one entry holds the lock
    in the exclusive mode for the run (exclusive_use()).  mypy is such a tool
    (assay.guard.engines.meta.types, the one run at a time).

The entries
    An entry is a file whose name is the SHA-256 of each input that its
    contents depend on.  A changed input gives a different name, so an entry
    is never stale.  A write goes to a temporary file in the directory of the
    entry and then renames it.  A reader in another process sees all of the
    entry or none of it.  The name of a temporary file starts with a dot.

The bound
    The mtime of an entry is the time of its last use.  A run that uses an
    entry touches it when the mtime is older than TOUCH_INTERVAL
    (assay.core.cache_root), so a warm run
    writes almost nothing.  An entry with no use for its age limit goes first.
    Then the entries with the oldest use go until the cache is under EVICT_TO
    of its size limit.  A temporary file or an empty directory with no change
    for STALE_AFTER goes too: a writer that stopped left it.

The turn
    One process at a time evicts a cache: the process that gets the eviction
    lock at once.  The turn is due when the last eviction is older than
    EVICT_INTERVAL, or when a sample of the cache is over its size limit.  A
    process takes that sample at most one time for each PROBE_INTERVAL.  So a
    cache that grows fast gets its turn within PROBE_INTERVAL, and a cache
    that grows slowly gets one turn each day for its age limit.

The sample
    estimated_bytes() gives the size of a directory with no walk of each file.
    A fan-out directory is a directory whose subdirectories are named with
    two hexadecimal digits, as the first two digits of a SHA-256 name.  The
    names divide the entries evenly between those subdirectories.  So a
    sample of SAMPLE_FANS of them, scaled, gives the size of all of them.
    When the sample shows FULL_WALK files or fewer, the function walks each
    file, because a few large files in a small cache make a sample noisy.

Complexity: an eviction lists each entry one time, O(n log n) for n entries
because of the sort.  A sample stats about n * SAMPLE_FANS / 256 files.  A
lookup is one open of one file.

The driver of each negative fixture imports this module on each run, so the
module imports at load time only what cache_root() uses.

`guard selftest core.cache` runs the self-test.
"""

from __future__ import annotations

import contextlib
import fcntl
import os
import time
from collections.abc import Iterator
from pathlib import Path

# The name root_rule keeps the module apart from the function cache_root() of this module.
from assay.core import cache_root as root_rule

# The time between two evictions of a cache whose sample stays under its limit.
EVICT_INTERVAL = 86400.0
# The time between two samples of the size of one cache.
PROBE_INTERVAL = 120.0
# The age limit of an entry with no use.
MAX_AGE = 14 * 86400.0
# A temporary file or an empty directory with no change for this period is the remains of a writer that stopped.
STALE_AFTER = 3600.0
# An eviction over the size limit removes entries until the cache is under this part of the limit.
EVICT_TO = 0.75
# The fan-out subdirectories that one sample reads in each fan-out directory.
SAMPLE_FANS = 16
# A sample that shows this many files or fewer gives way to a walk of each file.
FULL_WALK = 60_000
# The size limit of each subdirectory of the root, in allocated bytes (the limits).
LIMITS: dict[str, int] = {
    "tsast": 2 << 30,
    "neg": 1 << 30,
    # The pinned toolchain and the checkouts of the proofs are about 1.1 GB of it.  The results of the units have the
    # limit LIMIT_BYTES and their sources the limit SOURCES_LIMIT_BYTES of utils/assay/oracle/unit_store.py, 256 MB
    # each.
    "session_oracle": 2 << 30,
    "clang-format": 64 << 20,
    # The hits of the rule prose-bans, one small entry for each file: 27 MB for the 6496 files of one tree on 2026-10-08.
    "prose-bans": 64 << 20,
    "tools": 512 << 20,
    # The host program of the rule rows-readers: about 0.9 MB for each version of its two sources.
    "rows-reader": 16 << 20,
    # The cache of mypy for the rule types.  The run of the package wrote 7.3 MB on 2026-10-08.
    "mypy": 128 << 20,
    # The compiled modules of the package (the compiled modules): about 6 MB for each checkout or work tree.
    "pycache": 256 << 20,
    # The cost blocks of the compiles through ccache (utils/assay/core/cost_store.py), one file of one block of
    # ENTRY_BYTES for each object and command.  An entry that the store drops while ccache keeps its object costs one
    # more compile (a hit with no cost of assay.loop.step).  So the limit holds an entry for each result that ccache
    # holds at its limit, also after an eviction to EVICT_TO (CCACHE_RESULTS).
    "compile-cost": 8 << 30,
    # The results of the runs of `loop test` with the status 0 (utils/assay/loop/affected.py, the shared store).  Each
    # test and set of inputs has one file of one 4 KB block.  The limit holds 32,768 results: 64 sets of inputs of each
    # of the 506 tests with a key of the Debug build on 2026-10-14.
    "test-results": 128 << 20,
    # The kept results of the model form of the check of the order (test/order_proof/prove_order.py), one file of one
    # block of 4 KB for each part and set of inputs.  The limit holds 4,096 results: about 100 builds of its 41 parts.
    "order-proof": 16 << 20,
    # The evidence of the sampled checks (utils/assay/loop/evidence/store.py), one file for each rule and key.  On
    # 2026-10-14, a record of 10 samples held 1142 bytes on average.  A full record of 256 samples then holds
    # approximately 7 blocks of 4 KB.  The limit holds approximately 2,300 full records: four keys of each of the 507
    # tests with a key of the Debug build on 2026-10-14.
    "evidence": 64 << 20,
    # The rows of the ledgers of the measured rules (the memo of the rows of assay.core.meter).  An entry of a ledger
    # of 78 rows holds 9 KB.  Each change of a ledger or of a module of the parse adds one entry for each rule.
    "ledger-rows": 16 << 20,
    # The imports and the shapes of the modules of the package (the parse cache of assay.loop.inputs).  Each module has
    # one file of one 4 KB block.  On 2026-10-17, the entries of one tree held 1.6 MB.  Each change of a module adds one
    # entry.
    "python-shapes": 64 << 20,
    # The kept records of the cells of the allocator (utils/assay/loop/cells.py), about 90 KB for each program that the
    # gate measured.  The limit holds about 180 programs.
    "alloc-cells": 16 << 20,
    # The kept records of the cells of the loops and the channels, with the same limit.
    "door-cells": 16 << 20,
    # The programs of main that `loop speed` compares with (utils/assay/loop/speed.py): each bench in each order of its
    # sections, with no debug information.  A landing replaces them, so nothing evicts them.
    "speed": 1 << 30,
    # The verdicts of that compare, one file of one block of 4 KB or two for each bench and each pair of programs.
    "speed-verdicts": 16 << 20,
    # The scans of the timed windows that `loop bench` keeps (utils/assay/loop/bench_windows.py), one file for each program.
    "bench-windows": 16 << 20,
}
# The bytes on the disk of one entry of the cost store.  An entry holds approximately 200 bytes, and the file system
# gives each file one block of 4 KB.
ENTRY_BYTES = 4096
# The results that ccache holds at its limit on the build host, for the row compile-cost of LIMITS.  On 2026-11-12,
# ccache held 116,916 results in 21.0 GB, 179.6 KB for each result with its manifests.  On 2026-11-13, its limit went
# from 100 GB to 200 GB: about 1,114,000 results.  The cost store held 231,471 entries in 904 MB on 2026-11-12, a mean
# of 204 bytes in each block of 4 KB.
CCACHE_RESULTS = 1_114_000
# The cache of the compiled modules of the package, which each master names in sys.pycache_prefix.
COMPILED_CACHE = root_rule.COMPILED_CACHE
# The suffix of a compiled module of the package.
COMPILED_SUFFIXES = (".pyc",)
# The lock of the eviction of a cache.  An eviction holds it alone, and a reader of a long run shares it (the turn).
EVICT_LOCK = "evict.lock"


class Entry:
    """One file of a cache, with its allocated size and the time of its last use."""

    __slots__ = ("path", "size", "used")

    def __init__(self, path: Path, size: int, used: float) -> None:
        """Hold the path of the file, its allocated size in bytes and the time of its last use."""
        self.path = path
        self.size = size
        self.used = used


def user_cache_home() -> Path:
    """Return the directory of the caches of the user, from assay.core.cache_root.  It makes no directory."""
    return Path(root_rule.user_cache_home())


def base_root() -> Path | None:
    """Return the root of the caches, from assay.core.cache_root, or None when the caches are off.

    The function makes no directory.
    """
    chosen = root_rule.base_root()
    return None if chosen is None else Path(chosen)


def tools_root() -> Path:
    """Return the directory of the pinned tools (the tools).  The function makes no directory.

    The directory is $XDG_CACHE_HOME/crucible/tools, else ~/.cache/crucible/tools.
    $CRUCIBLE_CACHE_DIR does not move it, and "off" does not hide it.
    """
    return user_cache_home() / "crucible" / "tools"


def work_root() -> Path:
    """Return the directory of the work directories of a long measurement (the work root).  It makes no directory.

    The directory is $XDG_CACHE_HOME/crucible-work, else ~/.cache/crucible-work.  $CRUCIBLE_CACHE_DIR does not move
    it, and "off" does not hide it.
    """
    return user_cache_home() / "crucible-work"


def cache_root(name: str) -> Path | None:
    """Return the directory of one named cache, and make it, or return None when the caches are off.

    Args:
        name: The name of the cache, one path segment

    Returns:
        The directory, or None when $CRUCIBLE_CACHE_DIR is "off"
    """
    base = base_root()
    if base is None:
        return None
    directory = base / name
    directory.mkdir(parents=True, exist_ok=True)
    return directory


@contextlib.contextmanager
def scratch_root() -> Iterator[Path]:
    """Move the root of the caches to a scratch directory for the block, so a self-test starts cold and leaves nothing.

    Yields:
        The scratch root
    """
    from assay.core import scratch

    saved = os.environ.get(root_rule.ROOT_VARIABLE)
    with scratch.owned_directory("crucible-cache") as root:
        os.environ[root_rule.ROOT_VARIABLE] = str(root)
        try:
            yield root
        finally:
            if saved is None:
                os.environ.pop(root_rule.ROOT_VARIABLE, None)
            else:
                os.environ[root_rule.ROOT_VARIABLE] = saved


def write_atomic(target: Path, data: bytes) -> None:
    """Write the bytes of one entry, so that a reader sees all of them or none.

    An eviction removes an empty directory with no change for STALE_AFTER.
    When it removes the directory between the mkdir and the write, the write
    makes the directory again, at most three times.

    Args:
        target: The path of the entry
        data: The contents
    """
    import threading

    staging = target.with_name(f".{target.name}.{os.getpid()}.{threading.get_ident()}.tmp")
    for attempt in range(3):
        target.parent.mkdir(parents=True, exist_ok=True)
        try:
            staging.write_bytes(data)
            break
        except FileNotFoundError:
            if attempt == 2:
                raise
    os.replace(staging, target)


def mark_used(path: Path, used: float, now: float | None = None) -> bool:
    """Touch an entry that a run used, when its last touch is older than TOUCH_INTERVAL of assay.core.cache_root.

    Args:
        path: The entry
        used: Its mtime, as the caller read it
        now: The time of the use, or None for the clock

    Returns:
        Whether the function touched the entry
    """
    moment = time.time() if now is None else now
    if moment - used <= root_rule.TOUCH_INTERVAL:
        return False
    try:
        os.utime(path, (moment, moment))
    except OSError:
        return False
    return True


def allocated(info: os.stat_result) -> int:
    """Return the bytes that a file takes on the disk, from its stat fields."""
    return info.st_blocks * 512


def entries(directory: Path, suffix: str = "") -> list[Entry]:
    """Return each entry of a cache that stores its entries one level below fan-out directories.

    A temporary file of a write in progress is not an entry.

    Args:
        directory: The directory of the fan-out directories
        suffix: Keep only the names that end with this suffix

    Returns:
        The entries, in no particular order
    """
    found: list[Entry] = []
    with contextlib.suppress(FileNotFoundError):
        for fan in os.scandir(directory):
            if not fan.is_dir(follow_symlinks=False):
                continue
            with contextlib.suppress(FileNotFoundError):
                for item in os.scandir(fan.path):
                    if item.name.startswith(".") or not item.name.endswith(suffix):
                        continue
                    with contextlib.suppress(FileNotFoundError):
                        info = item.stat(follow_symlinks=False)
                        found.append(Entry(Path(item.path), allocated(info), info.st_mtime))
    return found


def victims(candidates: list[Entry], max_bytes: int, max_age: float = MAX_AGE, now: float | None = None) -> list[Entry]:
    """Return the entries that an eviction removes: each one past the age limit, then the oldest past the size limit.

    Over the size limit, the oldest entries go until the rest is under
    EVICT_TO of the limit, so the next eviction is not due at once.

    Complexity: O(n log n) for n entries.

    Args:
        candidates: Every entry of the cache
        max_bytes: The size limit of the cache
        max_age: The age limit of an entry with no use
        now: The time of the eviction, or None for the clock

    Returns:
        The entries to remove
    """
    moment = time.time() if now is None else now
    ordered = sorted(candidates, key=lambda entry: entry.used)
    chosen = [entry for entry in ordered if moment - entry.used > max_age]
    kept = ordered[len(chosen) :]
    total = sum(entry.size for entry in kept)
    if total <= max_bytes:
        return chosen
    goal = EVICT_TO * max_bytes
    for entry in kept:
        if total <= goal:
            break
        chosen.append(entry)
        total -= entry.size
    return chosen


def remove(chosen: list[Entry]) -> int:
    """Remove entries, and return the number of bytes that the removal freed."""
    freed = 0
    for entry in chosen:
        with contextlib.suppress(FileNotFoundError):
            entry.path.unlink()
            freed += entry.size
    return freed


def remove_stale(directory: Path, now: float | None = None) -> int:
    """Remove each temporary file and each empty subdirectory one level below a cache that had no change for STALE_AFTER.

    A writer that stopped leaves its temporary file, and an eviction leaves
    an empty directory.  A change in the last STALE_AFTER shows a writer that
    can still use the file or the directory.  write_atomic() makes a removed
    directory again.

    Args:
        directory: The directory of the fan-out directories of a cache
        now: The time of the removal, or None for the clock

    Returns:
        The number of files and directories that the function removed
    """
    expired = (time.time() if now is None else now) - STALE_AFTER
    removed = 0
    with contextlib.suppress(FileNotFoundError):
        for fan in os.scandir(directory):
            if not fan.is_dir(follow_symlinks=False):
                continue
            is_empty = True
            with contextlib.suppress(FileNotFoundError):
                for item in os.scandir(fan.path):
                    is_empty = False
                    if not item.name.startswith("."):
                        continue
                    with contextlib.suppress(FileNotFoundError):
                        if item.stat(follow_symlinks=False).st_mtime < expired:
                            os.unlink(item.path)
                            removed += 1
            with contextlib.suppress(OSError):
                if is_empty and fan.stat(follow_symlinks=False).st_mtime < expired:
                    os.rmdir(fan.path)
                    removed += 1
    return removed


def _is_fan(name: str) -> bool:
    """Return whether a directory name is two lowercase hexadecimal digits, the name of a fan-out directory."""
    return len(name) == 2 and all(character in "0123456789abcdef" for character in name)


def _walk(directory: str, sample: int | None, rng) -> tuple[float, float]:
    """Return the estimated allocated bytes and files under a directory, with a sample of each fan-out level or none.

    Args:
        directory: The directory
        sample: The fan-out subdirectories to read in each fan-out directory, or None for each one
        rng: The random generator that chooses the sample

    Returns:
        (bytes, files)
    """
    size = 0.0
    files = 0.0
    try:
        with os.scandir(directory) as listing:
            items = list(listing)
    except OSError:
        return 0.0, 0.0
    fans: list[os.DirEntry] = []
    others: list[os.DirEntry] = []
    for item in items:
        try:
            if item.is_dir(follow_symlinks=False):
                (fans if _is_fan(item.name) else others).append(item)
                continue
            size += allocated(item.stat(follow_symlinks=False))
            files += 1
        except OSError:
            continue
    scale = 1.0
    if sample is not None and len(fans) > sample:
        scale = len(fans) / sample
        fans = rng.sample(fans, sample)
    for item in fans:
        part_size, part_files = _walk(item.path, sample, rng)
        size += scale * part_size
        files += scale * part_files
    for item in others:
        part_size, part_files = _walk(item.path, sample, rng)
        size += part_size
        files += part_files
    return size, files


def estimated_bytes(directory: Path, rng=None, full_walk: int = FULL_WALK) -> int:
    """Return the allocated bytes under a directory, from a sample of its fan-out directories (the sample).

    Complexity: about n * SAMPLE_FANS / 256 stat calls for n files under fan-out
    directories, and n calls when the sample shows full_walk files or fewer.

    Args:
        directory: The directory
        rng: The random generator of the sample, or None for a new one
        full_walk: The file count of the sample at or under which the function walks each file

    Returns:
        The estimated bytes.  A missing directory has 0
    """
    import random

    chooser = random.Random() if rng is None else rng
    size, files = _walk(str(directory), SAMPLE_FANS, chooser)
    if files <= full_walk:
        size, _files = _walk(str(directory), None, chooser)
    return int(size)


@contextlib.contextmanager
def eviction_turn(
    directory: Path, interval: float = EVICT_INTERVAL, max_bytes: int | None = None, stamp_name: str = "evicted"
) -> Iterator[bool]:
    """Yield True when this process holds the eviction turn of a cache, else False (the turn).

    The turn is due when the stamp is older than the interval, or when
    max_bytes is given and a sample of the directory is over it.  A process
    samples only when the last sample of the cache is older than
    PROBE_INTERVAL.  The process gets the turn only when no other process
    holds the eviction lock, and it does not wait for that lock.  It touches
    the stamp when it gets the turn.

    Args:
        directory: The directory of the cache
        interval: The time between two evictions of a cache under its limit
        max_bytes: The size limit of the cache, or None for no sample
        stamp_name: The name of the stamp of the last eviction in the directory
    """
    stamp = directory / stamp_name
    now = time.time()
    try:
        is_due = now - stamp.stat().st_mtime >= interval
    except FileNotFoundError:
        is_due = True
    if not is_due and max_bytes is not None:
        probed = directory / f"{stamp_name}.probed"
        try:
            is_probe_due = now - probed.stat().st_mtime >= PROBE_INTERVAL
        except FileNotFoundError:
            is_probe_due = True
        if is_probe_due:
            probed.touch()
            is_due = estimated_bytes(directory) > max_bytes
    if not is_due:
        yield False
        return
    with open(directory / EVICT_LOCK, "a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            has_turn = True
        except BlockingIOError:
            has_turn = False
        if has_turn:
            stamp.touch()
        yield has_turn


@contextlib.contextmanager
def shared_use(directory: Path) -> Iterator[None]:
    """Hold the lock of the eviction of a cache in the shared mode for the block (a tree of files).

    No eviction of the cache takes its turn in the block.  A tool that reads a
    set of entries during one long run then keeps each entry of the set.  The
    block waits while an eviction holds the lock.
    """
    with open(directory / EVICT_LOCK, "a+") as lock:
        fcntl.flock(lock, fcntl.LOCK_SH)
        yield


@contextlib.contextmanager
def exclusive_use(directory: Path) -> Iterator[None]:
    """Hold the lock of the eviction of a cache in the exclusive mode for the block (a tree of files).

    No eviction and no other user of the cache runs in the block.  A tool
    can write more than one file for an entry, with no lock of its own.
    Then the files of each entry come from one run.  The block waits while a
    different user or an eviction holds the lock.
    """
    with open(directory / EVICT_LOCK, "a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield


def hold_bound(directory: Path, max_bytes: int, max_age: float = MAX_AGE) -> bool:
    """Hold a cache whose entries are files one level below its subdirectories under its limits, when its turn is due.

    An entry is read whole, so its removal leaves no reader with a part of it.

    Args:
        directory: The directory of the cache
        max_bytes: The size limit of the cache
        max_age: The age limit of an entry with no use

    Returns:
        Whether this process took the turn
    """
    with eviction_turn(directory, max_bytes=max_bytes) as has_turn:
        if has_turn:
            remove(victims(entries(directory), max_bytes, max_age))
            remove_stale(directory)
        return has_turn


def files_below(directory: Path, suffixes: tuple[str, ...]) -> list[Entry]:
    """Return each file at each depth below a cache, when its name ends with one of the suffixes (a tree of files).

    The time of the last use of a file is the time of its last write.  Complexity: one stat of each file below the
    directory, O(n log n) for n files and directories because of the sort of the walk.
    """
    found: list[Entry] = []
    for folder, _directories, names in sorted(os.walk(directory)):
        for name in sorted(names):
            if not name.endswith(suffixes):
                continue
            path = os.path.join(folder, name)
            with contextlib.suppress(FileNotFoundError):
                info = os.stat(path, follow_symlinks=False)
                found.append(Entry(Path(path), allocated(info), info.st_mtime))
    return found


def hold_tree_bound(
    directory: Path, max_bytes: int, suffixes: tuple[str, ...], unread: tuple[str, ...] = (), max_age: float = MAX_AGE
) -> bool:
    """Keep a cache of files at each depth in its limits at its turn, and remove each unread file (a tree of files).

    A tool writes such a file again only when its input changes.  The time of
    the write is then the time of the last use, and a file in use can go.  It
    costs one more run of the tool on its input.

    Args:
        directory: The directory of the cache
        max_bytes: The limit of the cache, in bytes
        suffixes: The suffixes of the entries
        unread: The suffixes of the files that no run of the tree reads
        max_age: The age limit of an entry with no write

    Returns:
        True when this process took the turn
    """
    with eviction_turn(directory, max_bytes=max_bytes) as has_turn:
        if has_turn:
            if unread:
                remove(files_below(directory, unread))
            remove(victims(files_below(directory, suffixes), max_bytes, max_age))
        return has_turn


def hold_compiled_bound(max_age: float = MAX_AGE) -> bool:
    """Keep the cache of the compiled modules in the limit of its row of LIMITS, at its turn (the compiled modules).

    Args:
        max_age: The age limit of a compiled module

    Returns:
        True when this process took the turn.  With the caches off, or with no cache, False
    """
    base = base_root()
    if base is None or not (base / COMPILED_CACHE).is_dir():
        return False
    return hold_tree_bound(base / COMPILED_CACHE, LIMITS[COMPILED_CACHE], COMPILED_SUFFIXES, max_age=max_age)


def self_test() -> int:
    """Do a test of the sample, the turn and the bound on scratch caches.

    Returns:
        0 when every case holds, else 2
    """
    import random

    failures: list[str] = []

    def expect(name: str, holds: bool) -> None:
        """Record one case."""
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            failures.append(name)

    def exact(directory: Path) -> int:
        """Return the allocated bytes of each file under a directory, from a walk of each file."""
        return sum(allocated(path.lstat()) for path in directory.rglob("*") if path.is_file())

    rng = random.Random(42)
    with scratch_root() as root:
        fanned = root / "fanned"
        for fan in range(256):
            for index in range(1 + rng.randrange(8)):
                path = fanned / f"{fan:02x}" / f"{index:064x}"
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(bytes(4096 * (1 + rng.randrange(4))))
        total = exact(fanned)
        sampled = estimated_bytes(fanned, random.Random(7), full_walk=0)
        expect(
            "a sample of 16 of 256 fan-out directories gives the size within 25 percent",
            abs(sampled - total) <= total // 4 and sampled != total,
        )
        expect("a sample that shows few files gives way to a walk of each file", estimated_bytes(fanned) == total)
        expect("a missing directory has no size", estimated_bytes(root / "missing") == 0)

        stamp = fanned / "evicted"
        stamp.touch()
        probed = fanned / "evicted.probed"
        probed.touch()
        with eviction_turn(fanned, max_bytes=total // 2) as has_turn:
            expect("a recent turn and a recent sample give no turn, also over the limit", not has_turn)
        stale = time.time() - 2 * PROBE_INTERVAL
        os.utime(probed, (stale, stale))
        with eviction_turn(fanned, max_bytes=2 * total) as has_turn:
            expect("a due sample under the limit gives no turn", not has_turn)
        expect("a sample touches its stamp", time.time() - probed.stat().st_mtime < 60)
        os.utime(probed, (stale, stale))
        with eviction_turn(fanned, max_bytes=total // 2) as has_turn:
            expect(
                "a due sample over the limit gives the turn, and the turn touches the stamp",
                has_turn and time.time() - stamp.stat().st_mtime < 60,
            )

        everything = entries(fanned)
        old = time.time() - 86400
        for offset, entry in enumerate(everything):
            os.utime(entry.path, (old + offset, old + offset))
        newest = max(everything, key=lambda entry: entry.path.stat().st_mtime).path
        dead = fanned / "00" / ".writer.1.2.tmp"
        dead.write_bytes(b"x")
        os.utime(dead, (old, old))
        live = fanned / "01" / ".writer.3.4.tmp"
        live.write_bytes(b"x")
        empty = fanned / "zz"
        empty.mkdir()
        os.utime(empty, (old, old))
        os.utime(stamp, (old, old))
        expect("hold_bound takes a due turn", hold_bound(fanned, total // 2))
        kept = sum(entry.size for entry in entries(fanned))
        expect(
            "hold_bound leaves the entries under EVICT_TO of the limit, and keeps the entry of the newest use",
            kept <= EVICT_TO * (total // 2) and newest.exists(),
        )
        expect(
            "hold_bound removes an old temporary file and an old empty directory, and keeps a new temporary file",
            not dead.exists() and not empty.exists() and live.exists(),
        )
        expect(
            "write_atomic makes the directory of an entry",
            write_atomic(fanned / "new" / "entry", b"y") is None and (fanned / "new" / "entry").read_bytes() == b"y",
        )

        compiled = root / COMPILED_CACHE
        stale_module = compiled / "home" / "tree" / "utils" / "assay" / "core" / "cache.cpython-314.pyc"
        fresh_module = compiled / "home" / "tree" / "utils" / "assay" / "core" / "paths.cpython-314.pyc"
        for module in (stale_module, fresh_module):
            module.parent.mkdir(parents=True, exist_ok=True)
            module.write_bytes(bytes(4096))
        os.utime(stale_module, (time.time() - 2 * MAX_AGE, time.time() - 2 * MAX_AGE))
        expect(
            "the compiled modules are each .pyc file at each depth",
            {stale_module, fresh_module} <= {entry.path for entry in files_below(compiled, COMPILED_SUFFIXES)}
            and all(entry.path.suffix == ".pyc" for entry in files_below(compiled, COMPILED_SUFFIXES)),
        )
        expect(
            "hold_compiled_bound takes a due turn, removes a compiled module past the age limit, and keeps a new one",
            hold_compiled_bound() and not stale_module.exists() and fresh_module.exists(),
        )
        expect("hold_compiled_bound takes no second turn within the interval", not hold_compiled_bound())

        tool = root / "mypy"
        aged = tool / "3.14" / "assay" / "core" / "cache.data.ff"
        used = tool / "3.14" / "assay" / "core" / "paths.data.ff"
        database = tool / "3.14" / "cache.0.db"
        for item in (aged, used, database, tool / "CACHEDIR.TAG"):
            item.parent.mkdir(parents=True, exist_ok=True)
            item.write_bytes(bytes(4096))
        os.utime(aged, (old - 2 * MAX_AGE, old - 2 * MAX_AGE))
        with shared_use(tool):
            expect(
                "an eviction does not take its turn while a reader holds the lock in the shared mode",
                not hold_tree_bound(tool, 1 << 20, (".ff",), (".db",)) and aged.exists() and database.exists(),
            )

        def is_lock_free(mode: int) -> bool:
            with open(tool / EVICT_LOCK, "a") as other:
                try:
                    fcntl.flock(other, mode | fcntl.LOCK_NB)
                except BlockingIOError:
                    return False
                return True

        with exclusive_use(tool):
            expect(
                "no other user and no eviction gets the lock while a writer holds it in the exclusive mode",
                not is_lock_free(fcntl.LOCK_SH) and not is_lock_free(fcntl.LOCK_EX),
            )
        with shared_use(tool):
            expect(
                "two readers hold the lock in the shared mode at one time, and a writer waits for them",
                is_lock_free(fcntl.LOCK_SH) and not is_lock_free(fcntl.LOCK_EX),
            )
        expect(
            "hold_tree_bound removes an entry past the age limit and each unread file, and keeps the others",
            hold_tree_bound(tool, 1 << 20, (".ff",), (".db",))
            and not aged.exists()
            and not database.exists()
            and used.exists()
            and (tool / "CACHEDIR.TAG").exists(),
        )
    expect("each row of LIMITS is a positive size", all(limit > 0 for limit in LIMITS.values()))
    expect(
        "after an eviction, the cost store holds an entry of one block for each result that ccache holds at its limit",
        int(EVICT_TO * LIMITS["compile-cost"]) // ENTRY_BYTES >= CCACHE_RESULTS,
    )
    saved = os.environ.get(root_rule.ROOT_VARIABLE)
    os.environ[root_rule.ROOT_VARIABLE] = root_rule.OFF
    try:
        expect("with the caches off, no root and no cache", base_root() is None and cache_root("x") is None)
        expect("with the caches off, no bound of the compiled modules", not hold_compiled_bound())
        expect(
            "with the caches off, the work root stays in the caches of the user",
            work_root() == user_cache_home() / "crucible-work",
        )
        os.environ[root_rule.ROOT_VARIABLE] = str(user_cache_home() / "crucible" / "elsewhere")
        root_of_caches = base_root()
        expect(
            "the work root is not in the root of the caches, which CRUCIBLE_CACHE_DIR moves",
            root_of_caches is not None
            and not work_root().is_relative_to(root_of_caches)
            and not work_root().is_relative_to(user_cache_home() / "crucible"),
        )
    finally:
        if saved is None:
            os.environ.pop(root_rule.ROOT_VARIABLE, None)
        else:
            os.environ[root_rule.ROOT_VARIABLE] = saved
    if failures:
        print(f"cache --self-test: FAILED, {len(failures)} case(s) did not hold")
        return 2
    print("cache --self-test: every case holds.")
    return 0


def main(argv: list[str]) -> int:
    """Run the self-test (`guard selftest core.cache`).

    Args:
        argv: --self-test

    Returns:
        The exit status of the self-test, or 2 on a usage error
    """
    from assay.core import report

    return report.self_test_main(argv, self_test, "core.cache")
