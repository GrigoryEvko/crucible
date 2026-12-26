"""The test of the balance of the two hosts of the farm (assay.loop.balance), on planted loads.

`guard selftest tests.loop.test_balance` runs the test.  Each case writes one line.  Exit 0 when each case holds, else 1.
"""

import tempfile
from pathlib import Path

from assay.core import testing
from assay.loop import balance, farm

CPUS = 10
# The seconds that can pass between the read of the idle times and the read of the clock on a busy host.
LATE_S = 0.5
# The counts of a farm in which no compile waits, and those with 3 compiles that wait for a place.
QUIET = (0,) * len(balance.COUNTS)
WAITING = tuple(3 if name == "waiting" else 0 for name in balance.COUNTS)


def use_of(near: list[tuple[float, int]], far: list[tuple[float, int]] | None, counts: tuple[int, ...]) -> balance.Use:
    """Return the use after one sample each second.  A sample is the idle CPUs since the last one, and the tasks now."""
    with tempfile.TemporaryDirectory(prefix="balance-") as work_text:
        table = balance.Balance(Path(work_text) / balance.FILE_NAME)
        idle_s = [0.0, 0.0]
        for at in range(len(near)):
            loads: list[balance.Load | None] = [None, None]
            for host, samples in enumerate((near, far)):
                if samples is not None:
                    idle, tasks = samples[at]
                    idle_s[host] += idle
                    # The clock of the far host has a different start.
                    loads[host] = balance.Load(100.0 * host + at, idle_s[host], tasks, CPUS)
            assert loads[0] is not None
            table.add(loads[0], loads[1], counts)
        lines = Path(work_text, balance.FILE_NAME).read_text(encoding="ascii").splitlines()
        assert len(lines) == len(near) and all(len(line.split("\t")) == len(balance.COLUMNS) for line in lines)
        return table.close()


def sum_cases(expect: testing.Expect) -> None:
    """Hold the idle time of each host, and the time of an idle CPU beside work that waits."""
    start = (0.0, 0)
    use = use_of([start, (0, 10), (0, 10)], [start, (0, 10), (0, 10)], QUIET)
    expect("two busy hosts have no idle and no misplaced time", use == balance.Use(2.0, 0, 0, 0, CPUS, CPUS))
    use = use_of([start, (0, 14)], [start, (6, 4)], QUIET)
    expect("each task above the CPUs of a host can use one idle CPU of the other", use.misplaced_s == 4)
    use = use_of([start, (0, 40)], [start, (6, 4)], QUIET)
    expect("no more CPUs are misplaced than are idle", use.misplaced_s == 6)
    use = use_of([start, (5, 5)], [start, (6, 4)], QUIET)
    found = (use.idle_here_s, use.idle_there_s, use.misplaced_s)
    expect("idle CPUs with no work that waits are not misplaced", found == (5, 6, 0))
    use = use_of([start, (0, 10)], [start, (6, 4)], WAITING)
    expect("a compile that waits for a place can use an idle CPU", use.misplaced_s == 3)
    use = use_of([start, (2, 4)], [start, (2, 4)], WAITING)
    expect("it counts one time when both hosts have an idle CPU", use.misplaced_s == 3)
    use = use_of([start, (4, 30)], None, WAITING)
    expect("one host alone has no misplaced time", (use.idle_here_s, use.misplaced_s, use.cpus_there) == (4, 0, 0))


def text_cases(expect: testing.Expect) -> None:
    """Hold the line for a person."""
    line = balance.Use(10.0, 10.0, 50.0, 40.0, CPUS, CPUS).line()
    expect("the line gives the shares of the time", all(part in line for part in ("10% ", "50% ", "40 CPU", "(20%)")))
    expect("one host has no word of the other", "there" not in balance.Use(10.0, 10.0, 0.0, 0.0, CPUS, 0).line())
    expect("a session with no sample says so", balance.Use().line() == "no sample")


def load_cases(expect: testing.Expect) -> None:
    """Hold the load of this host: the idle seconds rise with the clock, for the CPUs that this process can use."""
    first = balance.Load(*farm.host_load())
    testing.wait_until(lambda: farm.host_load()[0] > first.clock_s + 0.2)
    second = balance.Load(*farm.host_load())
    expect("the host has a CPU and a task", first.cpus >= 1 and first.tasks >= 1)
    # The function reads the clock after the idle times, so the sum of the CPUs gets the time of a late read as well.
    idle_s, most_s = second.idle_s - first.idle_s, second.cpus * (second.clock_s - first.clock_s + LATE_S)
    expect(f"the CPUs are idle for at most the time that passed: {idle_s:.2f} s", 0 <= idle_s <= most_s)


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(__name__.removeprefix("assay."), argv, (sum_cases, text_cases, load_cases))
