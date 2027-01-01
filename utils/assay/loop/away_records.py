"""away_records — the records of a run on a second host, in the build directories of this one (assay.loop.away).

Records
    After a run on a second host, the records of that run come back into the build directory here: the cost record of
    each test, of each compile, of each link and of each fixture that ran, the read sets of the tests, the reports and
    the cost data of ctest, the plan, and the line of the loop history, which names its host.  A reader can trust these
    things after it:
      * Each record tells the last run of its step, on the host that the line of the loop history names.
      * `loop history`, the rules of the measured budgets and the order of the next tests read them as after a run here.
      * A pass there counts for the next plan here (merged_state()).  The key of a pass holds the content of each input
        of its test, with the bytes of its program and the clean environment.  So a test is skipped here only when each
        input here is the same.  The two hosts make the same bytes from the same sources.
      * The programs of the build directory here are not those of the run.  The record of a compile or of a link goes in
        only when its output is not here, or when its output here has the same size.  Else the older record stays,
        because it belongs to the file that stands beside it.

`guard selftest tests.loop.test_away_records` does the test of the module.
"""

import contextlib
import json
import os
from collections.abc import Mapping
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from assay.core import record as cost_record
from assay.loop import away_far, runs

# The results of a test in the state of `loop test`, and the lock of that state (assay.loop.affected).
RESULTS = ("passed", "failed", "holes")
STATE_LOCK = os.path.join("affected-tests", "lock")


def merged_costs(near: str, far: str) -> str:
    """Return the cost data of ctest of the two hosts as one text (the records).

    A line has the name of a test, the count of its runs and its seconds.  A run on the far host that measured a test
    wins.  The names of the last failed tests stand after a line of dashes, and they come from the far host.
    """
    rows: dict[str, str] = {}
    for text in (near, far):
        for row in text.partition("---")[0].splitlines():
            words = row.rsplit(" ", 2)
            if len(words) == 3 and (words[0] not in rows or words[2] not in ("0", "0.0")):
                rows[words[0]] = row
    return "\n".join(rows.values()) + "\n---" + far.partition("---")[2]


def merged_state(near: Mapping[str, Any], far: Mapping[str, Any]) -> dict[str, Any]:
    """Return the state of `loop test` here with the passes and the failures of a far run (the records).

    A near state of a different version or of a different tree gives way to the far one.  The memo of the plan holds the
    inodes of its host, so it is no record, and it does not come over (assay.loop.plan_memo).
    """
    same = ("version", "source", "build")
    if any(near.get(name) != far.get(name) for name in same):
        return dict(far)
    found = {name: dict(near.get(name) or {}) for name in RESULTS}
    for name in RESULTS:
        # A test has one result, so its new one takes the place of each older one.
        for test in far.get(name) or {}:
            for other in RESULTS:
                found[other].pop(test, None)
    for name in RESULTS:
        found[name] |= far.get(name) or {}
    return {**near, **found, "scans": {**(near.get("scans") or {}), **(far.get("scans") or {})}}


@dataclass(slots=True)
class Records:
    """The records of a far run that came back into the build directories of the near tree, by the build directory."""

    tree: Path
    rows: dict[str, list[runs.Row]] = field(default_factory=dict)

    def count(self, *kinds: str) -> int:
        """Return the count of the rows of some kinds."""
        return sum(row.kind in kinds for rows in self.rows.values() for row in rows)

    def take(self, name: str, data: bytes) -> None:
        """Write one record into its build directory (the records).  `name` is its path below the tree.

        Raises:
            OSError: If the record cannot be written
        """
        path = self.tree / name
        build, _, inside = name.partition(os.sep)
        row = runs.row_of(inside, data)
        if row is not None:
            self.rows.setdefault(build, []).append(row)
        if path.name == "state.json":
            near: dict[str, Any] = {}
            with contextlib.suppress(OSError, ValueError):
                near = json.loads(path.read_bytes())
            data = json.dumps(merged_state(near, json.loads(data)), sort_keys=True).encode()
        elif path.name == "CTestCostData.txt" and path.is_file():
            data = merged_costs(path.read_text(encoding="utf-8"), data.decode("utf-8")).encode()
        elif row is not None and row.kind in cost_record.BUILD_STEPS:
            output = path.with_name(path.name.removesuffix(cost_record.SUFFIX))
            if output.is_file() and json.loads(data).get("output_bytes") != output.stat().st_size:
                return
        path.parent.mkdir(parents=True, exist_ok=True)
        away_far.write_file(str(path), data)
