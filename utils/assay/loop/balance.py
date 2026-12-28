"""balance — measure how evenly a session of the farm uses its two hosts.

Sample
    Each SAMPLE_S, the near process of the farm reads the load of each host (assay.loop.farm.host_load()).  Two loads of
    one host give the CPUs that were idle on average between them.  Each host measures that time with its own clock.

Misplaced time
    A CPU of one host is misplaced while it is idle and work of the other host waits.  The work that waits is each task
    of the other host above the count of its CPUs, and each compile that waits for a place.  The sum over a session is
    in CPU seconds (Use.misplaced_s).  With a perfect balance it is zero.  Idle CPUs with no work that waits come from
    the order of the steps of a round, and not from the balance, so they do not count here.

File
    Each sample is one line of a table with the columns COLUMNS.  When the near process does no work for some seconds,
    the times of two lines have that distance.
"""

from __future__ import annotations

from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import TextIO

# The seconds between two samples, and the name of the table in the logs of a run of the gate.
SAMPLE_S = 1.0
FILE_NAME = "balance.tsv"
# The columns of the table: the time, the tasks that can run and the idle CPUs of each host, the misplaced CPUs, and the
# counts of the farm (Near.counts_now() of assay.loop.farm_near).  The last ones are the memory of the far host in MB:
# its budget, the sum of the peaks that count against it, its free memory, and the memory that the session really holds.
FAR_MEMORY = ("budget_there", "peaks_there", "free_there", "own_there")
COUNTS = ("places_here", "places_there", "waiting", "for_scan", "sent", "for_check", *FAR_MEMORY)
COLUMNS = ("second", "tasks_here", "idle_here", "tasks_there", "idle_there", "misplaced", *COUNTS)


@dataclass(frozen=True, slots=True)
class Load:
    """The load of a host at one moment: its clock, the idle seconds of its CPUs so far, its tasks, and its CPUs."""

    clock_s: float
    idle_s: float
    tasks: int
    cpus: int

    def idle_since(self, last: Load) -> float:
        """Return the CPUs that were idle on average since an earlier load of the same host."""
        passed_s = self.clock_s - last.clock_s
        return min(float(self.cpus), max(0.0, (self.idle_s - last.idle_s) / passed_s)) if passed_s > 0 else 0.0

    @property
    def excess(self) -> int:
        """Return the count of the tasks that wait for a CPU."""
        return max(0, self.tasks - self.cpus)


@dataclass(frozen=True, slots=True)
class Use:
    """The use of the hosts over a session, in seconds and CPU seconds.  The far values are 0 with no far host."""

    seconds: float = 0.0
    idle_here_s: float = 0.0
    idle_there_s: float = 0.0
    misplaced_s: float = 0.0
    cpus_here: int = 0
    cpus_there: int = 0

    def line(self) -> str:
        """Return the use as a text for a person."""
        if not self.seconds:
            return "no sample"
        here = self.idle_here_s / (self.seconds * self.cpus_here)
        text = f"{here:.0%} of the CPU time is idle here"
        if not self.cpus_there:
            return text
        there = self.idle_there_s / (self.seconds * self.cpus_there)
        both = self.seconds * (self.cpus_here + self.cpus_there)
        return (
            f"{text} and {there:.0%} there, and {self.misplaced_s:.0f} CPU seconds ({self.misplaced_s / both:.0%}) are "
            f"idle on one host while work of the other one waits"
        )


class Balance:
    """The samples of one session, and their sums."""

    def __init__(self, path: Path) -> None:
        """Open the table, and hold no sample."""
        self.table: TextIO = path.open("w", encoding="ascii", buffering=1)
        self.table.write("\t".join(COLUMNS) + "\n")
        self.first_s: float | None = None
        self.last: tuple[Load, Load | None] | None = None
        self.use = Use()

    def add(self, near: Load, far: Load | None, counts: Sequence[int]) -> None:
        """Add a sample: the load of each host, and the counts of the farm with the names COUNTS."""
        last, self.last = self.last, (near, far)
        if self.first_s is None or last is None:
            self.first_s = near.clock_s
            return
        passed_s = near.clock_s - last[0].clock_s
        idle_here = near.idle_since(last[0])
        idle_there = far.idle_since(last[1]) if far is not None and last[1] is not None else 0.0
        misplaced = 0.0
        if far is not None:
            # A compile that waits can use an idle CPU of only one of the hosts.
            misplaced = min(idle_there, near.excess) + min(idle_here, far.excess)
            misplaced += min(idle_there + idle_here - misplaced, counts[COUNTS.index("waiting")])
        self.use = Use(
            self.use.seconds + passed_s,
            self.use.idle_here_s + passed_s * idle_here,
            self.use.idle_there_s + passed_s * idle_there,
            self.use.misplaced_s + passed_s * misplaced,
            near.cpus,
            far.cpus if far is not None else self.use.cpus_there,
        )
        far_tasks = far.tasks if far is not None else 0
        row = (near.clock_s - self.first_s, near.tasks, idle_here, far_tasks, idle_there, misplaced, *counts)
        self.table.write("\t".join(f"{value:.0f}" for value in row) + "\n")

    def close(self) -> Use:
        """Close the table, and return the sums."""
        self.table.close()
        return self.use
