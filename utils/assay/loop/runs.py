"""runs — the measurements of each call of `loop test`, kept apart from its build directory.

usage: loop history --kept [-n N] [--rows]  (assay.loop.history)

Files
    A build directory holds the record of the last run of each step only, and it goes with its tree.  So each call of
    `loop test` that is no part of a landing also writes one file, which nothing removes:

        ~/.cache/crucible-work/runs/2026-12/28/20261228T135702Z-grigory-vm-h1-two-hosts-build-4f1c.jsonl.zst

    The name gives the start of the call, its host, its tree and its build directory.  The file is on the host of the
    person who called, also for a call that ran on a second host (assay.loop.away).  A round of a landing has the
    database of the gate and the folder test/metrics/ in place of this file (assay.loop.metrics).

Format
    The file holds lines of JSON, compressed with zstd.  The first line is an object with the facts of the call (FACTS):
    its host, its tree, its build directory, its exit, and its line of the loop history.  Each other line is a list with
    the values of ROW: one compile, link, test or fixture that ran in the call.  A value that its record does not hold
    is null.  A compile that ccache answered has the result "hit" and no cost.

Size
    A row takes about 20 bytes.  A call that builds and tests the whole default configuration has about 16,000 rows.

Read
    read_run() gives one file, and kept_runs() the files in the sequence of their starts.  `loop history --kept` prints
    one line for each call, and with --rows each measurement as one object of JSON, for a tool that processes them:

        python3 utils/bin/loop history --kept -n 50 --rows | jq -r 'select(.name == "test_vigil") | .wall_s'

`guard selftest tests.loop.test_runs` does the test of the module.
"""

import json
import os
import secrets
import time
from collections.abc import Iterable, Iterator, Mapping, Sequence
from pathlib import Path
from typing import Any, NamedTuple

from assay.core import cache
from assay.core import record as cost_record
from assay.loop import away_far

FOLDER = "runs"
SUFFIX = ".jsonl.zst"
FORMAT = 1
# The level of zstd.  A call writes at most some megabytes, so a high level costs some hundredths of a second.
LEVEL = 9
FACTS = ("format", "time", "host", "tree", "build", "exit", "history")
NANOSECONDS = 1_000_000_000


class Row(NamedTuple):
    """One measurement: the kind and the name of a step, its result, and its cost."""

    kind: str
    name: str
    result: str
    wall_s: float | None
    cpu_s: float | None
    peak_rss_kb: int | None
    instructions: int | None
    end: float | None


def row_of(name: str, data: bytes) -> Row | None:
    """Return the row of a record by its path below the build directory, or None for a file that is no cost record.

    A record that does not read gives no row, because the measurements decide no verdict.
    """
    try:
        if name.endswith(cost_record.FIXTURE_SUFFIX):
            held = json.loads(data.partition(b"\n")[0])
            cpu_s = round(held["user_s"] + held["system_s"], 3)
            peak, count = held.get("peak_rss_kb"), held["instructions"]
            return Row(cost_record.FIXTURE, held["fixture"], held["result"], None, cpu_s, peak, count, None)
        if not name.endswith(cost_record.SUFFIX):
            return None
        held = json.loads(data)
        cost: Mapping[str, Any] = held.get("cost") or {}
        count = next((cost[key] for key in cost_record.COUNT_KEYS if key in cost), None)
        shown = held["test"] if held["step"] == cost_record.TEST else name.removesuffix(cost_record.SUFFIX)
        wall_s, cpu_s, peak = (cost.get(key) for key in ("wall_s", "cpu_s", "peak_rss_kb"))
        return Row(held["step"], shown, held["result"], wall_s, cpu_s, peak, count, cost.get("end"))
    except ValueError, KeyError, TypeError:
        return None


def rows_since(build: Path, since_ns: int) -> list[Row]:
    """Return the row of each record that a call wrote into a build directory since a time.

    Complexity: one read of each folder of the build directory, and one read of each such record.
    """
    found = (row_of(name, data) for name, data in away_far.changed_records(str(build), since_ns))
    return [row for row in found if row is not None]


def write_run(tree: Path, build: Path, exit_code: int, line: Mapping[str, object], rows: Sequence[Row]) -> Path | None:
    """Write the file of one call, and return its path.  A call that ran no step writes no file.

    Args:
        tree: The work tree of the call
        build: Its build directory
        exit_code: The exit of the call
        line: Its line of the loop history, which names its start and its host
        rows: The measurements, which the file holds in the sequence of their kinds and names

    Raises:
        OSError: If the file cannot be written
    """
    from compression import zstd

    if not rows:
        return None
    moment = str(line.get("time") or time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()))
    host = str(line.get("host") or os.uname().nodename)
    values = (FORMAT, moment, host, str(tree), str(build), exit_code, dict(line))
    lines = [json.dumps(dict(zip(FACTS, values, strict=True))), *map(json.dumps, sorted(rows, key=lambda row: row[:2]))]
    name = "-".join((moment.replace("-", "").replace(":", ""), host, tree.name, build.name, secrets.token_hex(2)))
    path = cache.work_root() / FOLDER / moment[:7] / moment[8:10] / f"{name}{SUFFIX}"
    path.parent.mkdir(parents=True, exist_ok=True)
    away_far.write_file(str(path), zstd.compress(("\n".join(lines) + "\n").encode(), LEVEL))
    return path


def read_run(path: Path) -> tuple[dict[str, Any], list[Row]]:
    """Return the facts and the rows of one file.

    Raises:
        OSError: If the file does not read
        ValueError: If it is no file of FORMAT
    """
    from compression import zstd

    try:
        first, *rest = zstd.decompress(path.read_bytes()).decode("utf-8").splitlines()
    except zstd.ZstdError as problem:
        raise ValueError(f"{path} is no file of zstd: {problem}") from None
    facts = json.loads(first)
    if facts.get("format") != FORMAT:
        raise ValueError(f"{path} is no file of the format {FORMAT}")
    return facts, [Row(*json.loads(text)) for text in rest]


def kept_runs(most: int | None = None) -> list[Path]:
    """Return the files of the kept calls from the first to the last, or the last `most` of them."""
    found = sorted((cache.work_root() / FOLDER).glob(f"*/*/*{SUFFIX}"), key=lambda path: path.name)
    return found if most is None else found[-most:]


def row_lines(paths: Iterable[Path]) -> Iterator[str]:
    """Yield each measurement of some files as an object of JSON, with the time, the host and the tree of its call."""
    for path in paths:
        facts, rows = read_run(path)
        call = {name: facts[name] for name in ("time", "host", "tree", "build")}
        yield from (json.dumps({**call, **row._asdict()}) for row in rows)
