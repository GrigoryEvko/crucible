"""bench_record — the judgment of one run of a bench, and the record of each run of `loop bench`.

The judgment
    reasons_of() gives each reason why a run of a bench is not valid, in
    this sequence: an exit other than 0, a tail that does not read, a run
    with no pin, a busy host, steal time on a core of the run, and a report
    with a pause over the bound of the harness (the pause check of
    bench/bench_harness.h).  A run with no reason is valid.  `loop bench`
    and the evidence runner (assay.loop.evidence.measurement) judge a run
    with this one function.  The host is busy above QUIET_OTHERS_PCT of
    assay.loop.history.

The record
    Each run of `loop bench` writes one record, RUN.json in RUNS_DIR of the
    work root of the cache: the target, the tree, its HEAD, the sha256 of the
    program, the host, the cores, the steal time of each core in ms, the
    share of the other processes, the exit, the reports of the JSON tail
    (assay.readers.bench) and the reasons.  The name RUN is the UTC time,
    the target and a short random part, such as
    20261211T140203-bench_philox-3fa9.  A record older than RECORD_DAYS days
    goes at the next write, and so does each record past the newest
    RECORDS_KEPT.  assay.loop.bench_compare reads the records.

`guard selftest tests.loop.test_bench_record` does a test of the module.
"""

import hashlib
import json
import os
import secrets
import time
from collections.abc import Mapping, Sequence
from dataclasses import asdict, dataclass
from pathlib import Path

from assay.core import cache
from assay.loop import history as loop_history
from assay.readers import bench as bench_reader

# The directory of the records in the work root of the cache, the age of the oldest record that stays in days, and the
# most records that stay (the record).
RUNS_DIR = Path("bench") / "runs"
RECORD_DAYS = 30
RECORDS_KEPT = 2000
DAY_S = 24 * 3600.0
# The bytes of the random part of the name of a run, and the block of a read of a program for its hash (the record).
RANDOM_BYTES = 2
HASH_BLOCK = 1 << 20


class RecordError(Exception):
    """A record of a run cannot be read or written."""


@dataclass(frozen=True, slots=True)
class RunRecord:
    """The record of one run of a bench (the record).

    `stolen_ms` maps the name of each core of the run, such as cpu224, to its steal time in ms.  `others_pct` is the
    share of the other processes of the host, or None when the host gave none.  `reports` holds the fields of each
    report of the JSON tail.  `reasons` holds each reason of reasons_of(), and a valid run has none.
    """

    run: str
    target: str
    tree: str
    head: str
    program_sha256: str
    host: str
    cores: tuple[int, ...]
    stolen_ms: dict[str, float]
    others_pct: float | None
    exit: int | None
    reports: tuple[dict[str, float | str], ...]
    reasons: tuple[str, ...]
    time: str = ""

    @property
    def is_valid(self) -> bool:
        """True when the run has no reason of reasons_of()."""
        return not self.reasons

    def report_map(self) -> dict[str, dict[str, float | str]]:
        """Return the reports of the run by their names."""
        return {str(report["name"]): report for report in self.reports}


# ── The judgment ───────────────────────────────────────────────────────────


def steal_text(stolen: Mapping[int, float]) -> str:
    """Return the steal time of each core with steal, such as "cpu224 40 ms, cpu226 10 ms", or ""."""
    return ", ".join(f"cpu{core} {stolen_ms:.0f} ms" for core, stolen_ms in sorted(stolen.items()) if stolen_ms > 0)


def reasons_of(
    status: int | None,
    found: Sequence[bench_reader.Report] | str | None,
    stolen: Mapping[int, float] | None,
    others_pct: float | None,
    is_pinned: bool = True,
) -> tuple[str, ...]:
    """Return each reason why a run of a bench is not valid, in the sequence of the judgment (the judgment).

    Args:
        status: The exit of the program, or None for a run past its time limit
        found: The reports of the JSON tail, None for a program with no tail, or the error of a tail that does not read
        stolen: The steal time of each core in ms, or None when the statistics give none
        others_pct: The share of the other processes of the host in percent, or None when the host gives none
        is_pinned: False for a run with no pin
    """
    reasons: list[str] = []
    if status is None:
        reasons.append("the bench ran for more time than its limit")
    elif status != 0:
        reasons.append(f"the bench stopped with the status {status}")
    if isinstance(found, str):
        reasons.append(found)
    if not is_pinned:
        reasons.append("the bench ran with no pin, on cores that other work shares")
    quiet_pct = loop_history.QUIET_OTHERS_PCT
    if others_pct is None:
        reasons.append("the host gave no busy time")
    elif others_pct > quiet_pct:
        reasons.append(f"other processes used {others_pct:.1f} % of the host, more than {quiet_pct:g} %")
    lost = steal_text(stolen or {})
    if lost:
        total = sum(stolen_ms for stolen_ms in (stolen or {}).values() if stolen_ms > 0)
        reasons.append(
            f"the cores lost {total:.0f} ms to steal ({lost}): the hypervisor ran other work on their host cores"
        )
    reports = () if found is None or isinstance(found, str) else found
    paused = [report for report in reports if report.is_paused]
    if paused:
        reasons.append(
            f"the report {paused[0].name} lost {paused[0].pause_ns / 1e6:.2f} ms to a pause, more than the bound of "
            "the pause check of the harness"
        )
    return tuple(reasons)


# ── The record ─────────────────────────────────────────────────────────────


def runs_dir() -> Path:
    """Return the directory of the records of the runs in the work root of the cache."""
    return cache.work_root() / RUNS_DIR


def run_name(target: str, moment: float) -> str:
    """Return the name of a new run: the UTC time, the target and a short random part."""
    stamp = time.strftime("%Y%m%dT%H%M%S", time.gmtime(moment))
    return f"{stamp}-{target}-{secrets.token_hex(RANDOM_BYTES)}"


def program_hash(path: Path) -> str:
    """Return the sha256 of a program, or "" when it cannot be read.  Complexity: linear in its bytes."""
    digest = hashlib.sha256()
    try:
        with open(path, "rb") as handle:
            for block in iter(lambda: handle.read(HASH_BLOCK), b""):
                digest.update(block)
    except OSError:
        return ""
    return digest.hexdigest()


def report_fields(report: bench_reader.Report) -> dict[str, float | str]:
    """Return the fields of one report for a record."""
    return {key: value for key, value in asdict(report).items() if isinstance(value, float | int | str)}


def stolen_names(stolen: Mapping[int, float]) -> dict[str, float]:
    """Return the steal time of each core by the name of the core, such as cpu224, for a record."""
    return {f"cpu{core}": round(stolen_ms, 1) for core, stolen_ms in sorted(stolen.items())}


def written(record: RunRecord, directory: Path | None = None, now: float | None = None) -> Path:
    """Write a record into the directory of the records, prune the old records, and return its path.

    Raises:
        RecordError: If the record cannot be written
    """
    folder = directory if directory is not None else runs_dir()
    path = folder / f"{record.run}.json"
    try:
        folder.mkdir(parents=True, exist_ok=True)
        cache.write_atomic(path, json.dumps(asdict(record), indent=1, sort_keys=True).encode("utf-8"))
    except OSError as problem:
        raise RecordError(f"the record {path} cannot be written: {problem}") from None
    pruned(folder, time.time() if now is None else now)
    return path


def pruned(folder: Path, now: float) -> list[Path]:
    """Remove each record older than RECORD_DAYS and each record past the newest RECORDS_KEPT, and return them.

    Complexity: one stat of each record, and a sort of them.
    """
    found: list[tuple[float, Path]] = []
    for path in folder.glob("*.json"):
        try:
            found.append((path.stat().st_mtime, path))
        except OSError:
            continue
    found.sort(reverse=True)
    oldest = now - RECORD_DAYS * DAY_S
    removed = [path for index, (mtime, path) in enumerate(found) if index >= RECORDS_KEPT or mtime < oldest]
    for path in removed:
        path.unlink(missing_ok=True)
    return removed


def read_record(name: str, directory: Path | None = None) -> RunRecord:
    """Return the record of a run, from its name, its file name or its path.

    Raises:
        RecordError: If no such record exists, or it does not read
    """
    folder = directory if directory is not None else runs_dir()
    path = Path(name)
    if not path.is_file():
        path = folder / (name if name.endswith(".json") else f"{name}.json")
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
        value["cores"] = tuple(value["cores"])
        value["reports"] = tuple(value["reports"])
        value["reasons"] = tuple(value["reasons"])
        return RunRecord(**value)
    except (OSError, ValueError, TypeError, KeyError) as problem:
        raise RecordError(f"the record of the run {name} does not read from {path}: {problem}") from None


def host_name() -> str:
    """Return the name of the host."""
    return os.uname().nodename
