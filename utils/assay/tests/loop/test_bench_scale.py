"""The test of the scale run of `loop bench` (assay.loop.bench_scale and run_scale() of assay.loop.bench).

`guard selftest tests.loop.test_bench_scale` runs the test.  Each case writes
one line.  Exit 0 when each case holds, else 1.

The order of the CPUs must put one thread on each core before a second one,
and it must keep the L3 group of cpu0 free.  A row must take a mark for its
steal and for a pause, and no row drops.  The time of a foreign thread must
refuse a run whose CPU it used, and it must be a note on a sibling.  A run of
a planted program must write a record with the steal of its CPU, and the
window must be free after it, also when the program fails or runs past the
limit.  A program past the limit must still show the lines that it printed.
No case runs on more than one CPU of the host.
"""

import contextlib
import io
import json
import os
import tempfile
import threading
from collections.abc import Callable
from dataclasses import replace
from pathlib import Path

from assay.core import cache_root, testing
from assay.loop import bench, bench_record, bench_scale, heavy
from assay.readers import bench as bench_reader

# The CPUs of a planted host: 4 groups of 8 CPUs that share an L3 cache, and cores of two CPUs.
GROUP = 8
HOST_CPUS = tuple(range(32))
CACHES = {cpu: tuple(range(cpu // GROUP * GROUP, cpu // GROUP * GROUP + GROUP)) for cpu in HOST_CPUS}
SIBLINGS = {cpu: (cpu // 2 * 2, cpu // 2 * 2 + 1) for cpu in HOST_CPUS}
# One report of the JSON tail of a planted bench: a loop of 100 ms.
REPORT: dict[str, float | str] = {
    "name": "row",
    "n": 100,
    "p50": 10.0,
    "p99": 12.0,
    "max": 20.0,
    "cv": 0.01,
    "wall_ns": 1e8,
    "drift_pct": 0,
}
# The text of that report, with the columns of the harness.
PRINTED_ROW = "  row              p50=   10.0ns  p90=   11.0ns  p99=   12.0ns  max=    20.0ns  n=100"


def report(**fields: float | str) -> bench_reader.Report:
    """Return a report of the harness with some fields changed."""
    found = bench_reader.reports(f"{bench_reader.MARKER}\n{json.dumps([dict(REPORT, **fields)])}\n")
    if found is None:
        raise AssertionError("the planted tail has no report")
    return found[0]


def judged_run(
    reports: tuple[bench_reader.Report, ...],
    stolen: dict[int, float],
    others_pct: float = 1.0,
    foreign: bench_scale.ForeignTime | None = None,
) -> bench_record.Judgment:
    """Return the judgment of a run of 10 seconds that ended with 0, on cores of two CPUs."""
    siblings = {cpu: SIBLINGS[cpu] for cpu in stolen}
    return bench_scale.scale_judgment(
        0, reports, stolen, others_pct, 10.0, foreign or bench_scale.ForeignTime({}), siblings
    )


def refusal_of(action: Callable[[], object], kind: type[Exception]) -> str:
    """Run one action, and give the text of its error of a kind, or an empty text for none."""
    try:
        action()
    except kind as problem:
        return str(problem)
    return ""


def order_cases(expect: testing.Expect) -> None:
    """Hold the order of the CPUs of a run and the CPUs that stay free."""
    twelve = bench_scale.scale_order(12, HOST_CPUS, CACHES, SIBLINGS)
    expect(
        f"a run of as many threads as free cores takes the first CPU of each core, group after group: {twelve}",
        twelve == (8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30),
    )
    whole = bench_scale.scale_order(24, HOST_CPUS, CACHES, SIBLINGS)
    expect(
        f"a larger run takes the second CPU of each core after the first ones, and the group of cpu0 stays free: {whole}",
        whole[:12] == twelve and whole[12:] == tuple(cpu + 1 for cpu in twelve),
    )
    refused = refusal_of(lambda: bench_scale.scale_order(25, HOST_CPUS, CACHES, SIBLINGS), bench_scale.ScaleError)
    expect(f"a run of more threads than free CPUs is refused with both counts: {refused!r}", "25 threads" in refused)
    part = tuple(cpu for cpu in HOST_CPUS if cpu not in (8, 16, 17))
    kept = bench_scale.scale_order(11, part, CACHES, SIBLINGS)
    expect(
        f"a core whose first CPU is reserved gives its second one, and a reserved core gives none: {kept}",
        kept == (9, 10, 12, 14, 18, 20, 22, 24, 26, 28, 30),
    )
    small = tuple(range(GROUP))
    one_group = bench_scale.scale_order(
        3, small, {cpu: CACHES[cpu] for cpu in small}, {cpu: SIBLINGS[cpu] for cpu in small}
    )
    expect(f"a host of one L3 group keeps only the core of cpu0 free: {one_group}", one_group == (2, 4, 6))


def mark_cases(expect: testing.Expect) -> None:
    """Hold the share of steal of a row, its mark, and the reasons of a run."""
    clock = bench_record.SOURCE_CLOCK
    # 4 CPUs over a loop of 100 ms have 400 ms, so 0.4 ms is the share of 0.1 %, which is no mark.
    at_limit = report(steal_source=clock, clock_steal_cores=4, clock_steal_ns=4e5, clock_steal_max_ns=4e5, stolen=1)
    above = report(name="above", steal_source=clock, clock_steal_cores=4, clock_steal_ns=8e5, stolen=1)
    four = dict.fromkeys((8, 10, 12, 14), 0.0)
    judged = judged_run((at_limit, above), four)
    expect(
        f"a row at the limit has no mark, a row above it has one, and no row drops: {judged}",
        judged.reasons == ()
        and judged.drops == {}
        and set(judged.marks) == {"above"}
        and "0.200 %" in judged.marks["above"],
    )
    # 8 CPUs over 10 s have 80 s, and 400 ms of them is 0.5 %.
    eight = {**dict.fromkeys(range(8, 15), 0.0), 15: 400.0}
    shares = bench_scale.row_steals((at_limit, above), eight, 10.0)
    expect(
        f"a row that read 4 of 8 CPUs takes the larger share of the whole run: {shares}",
        [round(row.share_pct, 3) for row in shares] == [0.5, 0.5] and all(row.read_cpus == 4 for row in shares),
    )
    ticks = report(steal_ticks=1, steal_cores=4, stolen_cores=1)
    shares = bench_scale.row_steals((ticks,), four, 10.0)
    expect(f"a row with no clock counts its ticks of 10 ms: {shares}", round(shares[0].share_pct, 3) == 2.5)
    paused = replace(ticks, steal_ticks=0.0, stolen_cores=0.0, paused=1.0, pause_ns=2_400_000.0)
    judged = judged_run((paused,), four)
    expect(
        f"a row with a pause has a mark with its length: {judged.marks}",
        judged.drops == {} and "2.40 ms to a pause" in judged.marks.get("row", ""),
    )
    busy = judged_run((paused,), four, others_pct=40.0).reasons
    expect(f"a busy host is a reason, because no fence keeps the CPUs: {busy}", len(busy) == 1 and "40.0 %" in busy[0])
    blind = judged_run((paused,), {}).reasons
    expect(f"a host that gives no steal is a reason: {blind}", len(blind) == 1 and "no steal" in blind[0])
    lines = bench_scale.scale_lines((at_limit, above), eight, 10.0, {"above": "a planted loss"})
    expect(
        f"the lines name the worst CPU, the CPUs that each row read and each mark: {lines}",
        len(lines) == 3
        and "cpu15, 400.000 ms, 4.000 %" in lines[0]
        and "4 of 8 CPUs" in lines[1]
        and "MARK" not in lines[1]
        and lines[2].endswith("MARK: a planted loss"),
    )


def planted_thread(name: str, process: int, parent: int, ticks: int, cpu: int) -> bench_scale.ThreadTime:
    """Return a thread as a read of the host gives it."""
    return bench_scale.ThreadTime(name, process, parent, ticks, cpu)


def foreign_cases(expect: testing.Expect) -> None:
    """Hold the foreign time of the CPUs of a run: which threads count, for which CPU, and the judgment."""
    fields = ["R", "7", "7", "7", "0", "-1", "4194304", *["0"] * 4, "30", "12", *["0"] * 23, "9", "0", "0"]
    # The field of the flags is the seventh after the name, and the CPU is the last but two.
    line = f"41 (a name) x) {' '.join(fields)}\n"
    found = bench_scale.thread_time(40, line)
    kernel = bench_scale.thread_time(40, line.replace("4194304", str(bench_scale.KERNEL_THREAD_FLAG)))
    expect(
        f"a line of a thread reads, also with a bracket in its name, and a kernel thread gives none: {found}, {kernel}",
        found == planted_thread("a name) x", 40, 7, 42, 9) and kernel is None,
    )
    own = bench_scale.read_threads()[threading.get_native_id()]
    expect(f"the threads of the host hold this one: {own}", own.process == os.getpid() and own.parent == os.getppid())
    with tempfile.TemporaryDirectory(prefix="bench-scale-proc-") as proc_text:
        # The task directory of the planted kernel thread holds a user thread, so a read that lists it shows it.
        kernel_line = line.replace("4194304", str(bench_scale.KERNEL_THREAD_FLAG))
        planted = {
            "40/stat": line,
            "40/task/40/stat": line,
            "40/task/41/stat": line,
            "50/stat": kernel_line,
            "50/task/51/stat": line,
            "self/stat": line,
        }
        for name, text in planted.items():
            file = Path(proc_text, name)
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_text(text)
        read = bench_scale.read_threads(Path(proc_text))
    expect(
        f"a read takes each thread of a user process, and it lists no thread of a kernel thread: {sorted(read)}",
        sorted(read) == [40, 41] and all(thread.process == 40 for thread in read.values()),
    )

    # 10 is the command, 11 the bench and 12 a child of it.  20 is a foreign process.
    first = {
        10: planted_thread("python3", 10, 1, 100, 0),
        11: planted_thread("bench", 11, 10, 0, 8),
        20: planted_thread("probe", 20, 1, 5000, 10),
    }
    second = {
        10: planted_thread("python3", 10, 1, 150, 0),
        11: planted_thread("bench", 11, 10, 900, 8),
        12: planted_thread("child", 12, 11, 900, 12),
        20: planted_thread("probe", 20, 1, 5030, 10),
        21: planted_thread("new", 21, 20, 4, 13),
    }
    family = bench_scale.family_of(10, second)
    expect(f"a command, its child and the child of that child are one family: {family}", family == {10, 11, 12})
    foreign = bench_scale.ForeignTime(first)
    foreign.note(second, family)
    counted = {cpu: dict(names) for cpu, names in foreign.by_cpu.items()}
    expect(
        f"only the foreign threads count, each for its time since the last read, a new one from its start: {counted}",
        counted == {10: {"probe": 30}, 13: {"new": 4}},
    )

    # 30 ticks are 0.3 s, so 3 % of a run of 10 s.  4 ticks are 0.4 %.
    row = report(steal_source=bench_record.SOURCE_CLOCK, clock_steal_cores=2)
    on_run = judged_run((row,), {8: 0.0, 10: 0.0}, foreign=foreign)
    expect(
        f"a foreign thread on a CPU of the run is a reason with its share and its name: {on_run.reasons}",
        len(on_run.reasons) == 1 and "3.00 % of cpu10 (probe 0.30 s)" in on_run.reasons[0] and not on_run.notes,
    )
    beside = judged_run((row,), {8: 0.0, 11: 0.0}, foreign=foreign)
    expect(
        f"the same thread on the sibling of a CPU of the run is a note: {beside.notes}",
        beside.reasons == () and len(beside.notes) == 1 and "3.00 % of cpu10" in beside.notes[0],
    )
    below = judged_run((row,), {12: 0.0, 13: 0.0}, foreign=foreign)
    expect(f"a share below the bound is no reason: {below}", below.reasons == () and below.notes == ())
    expect(
        "a short run needs the least time and not only the share",
        foreign.above((13,), 1.0) == () and foreign.above((10, 13), 1.0) == (10,),
    )
    texts = [bench_scale.foreign_line(foreign, cpus, 10.0) for cpus in ((8, 10, 13), (8, 12))]
    expect(
        f"the line of a run names the worst CPU, or none: {texts}",
        "at most 3.00 % of cpu10 (probe 0.30 s)" in texts[0] and "none on the 2 CPUs" in texts[1],
    )
    reads = iter((first, second))
    last = second

    def read_planted() -> dict[int, bench_scale.ThreadTime]:
        """Give the two planted reads, and then the second one again."""
        return next(reads, last)

    with bench_scale.watched_host(read_planted, period_s=60.0) as watched:
        pass
    expect(
        f"the watch does its last read at the end of the block, also when no period ended: {watched.by_cpu}",
        watched.seconds(10) == 30 * bench_scale.TICK_S,
    )
    before = os.sched_getaffinity(0)
    kept = min(before)
    with bench_scale.kept_on(frozenset({kept})):
        inside = os.sched_getaffinity(0)
    with bench_scale.kept_on(frozenset({max(before) + 1})):
        unknown = os.sched_getaffinity(0)
    expect(
        f"the command stays on the free CPUs for the block, and an unknown CPU changes nothing: {inside}",
        inside == {kept} and unknown == before and os.sched_getaffinity(0) == before,
    )


def parse_cases(expect: testing.Expect) -> None:
    """Hold the command line of a scale run."""
    line = "192 --no-build --runs 3 --wait 60 --drain 30 --limit 120 --rows larson,span bench_a -- base 192"
    found = bench_scale.parse_scale(line.split())
    expect(
        f"the options and the words after -- read: {found}",
        found
        == bench_scale.ScaleRequest(
            192,
            ("bench_a",),
            ("base", "192"),
            False,
            False,
            3,
            heavy.WindowBounds(60.0, 30.0),
            120.0,
            ("larson", "span"),
        ),
    )

    def refusal(line: str) -> str:
        """Give the reason of the refusal of one command line."""
        return refusal_of(lambda: bench_scale.parse_scale(line.split()), bench_scale.ScaleError)

    refused = [
        refusal(line)
        for line in (
            "",
            "0 bench_a",
            "8",
            "8 --command",
            "8 --command bench_a -- true",
            "8 --limit 0 bench_a",
            "8 --rows larson, bench_a",
            "8 --rows larson --command -- true",
            "8 --cores 2 bench_a",
        )
    ]
    expect(f"each command line that does not read is refused with a reason: {refused}", all(refused))


def run_cases(expect: testing.Expect) -> None:
    """Hold a whole scale run of a planted program on one CPU: its record, its exit, and the free window after it.

    The first run reads each thread of the host, as a real run does.  Such a read grows with the processes of the host,
    and the launcher of the test stops each open file of it for the read set.  So each other run reads only the threads
    of this process, through a directory with one link to it.

    The caches of the user are planted, so the runs take planted locks of the reserved cores, and no bench of the host
    keeps them waiting.
    """
    with (
        tempfile.TemporaryDirectory(prefix="bench-scale-") as work_text,
        testing.environment_variable(cache_root.HOME_VARIABLE, os.path.join(work_text, "caches")),
    ):
        work = Path(work_text)
        root, records = work / "tree", work / "records"
        root.mkdir()
        own_proc = work / "proc"
        own_proc.mkdir()
        (own_proc / str(os.getpid())).symlink_to(f"/proc/{os.getpid()}")
        seen = work / "held"
        # The program tells whether the window holds the lock of the heavy steps while it runs, and then ends with
        # the status of its argument.
        program = (
            "import fcntl, pathlib, sys\n"
            "handle = open(sys.argv[1], 'a')\n"
            "try:\n"
            "    fcntl.flock(handle, fcntl.LOCK_SH | fcntl.LOCK_NB)\n"
            "    held = 'free'\n"
            "except BlockingIOError:\n"
            "    held = 'held'\n"
            "pathlib.Path(sys.argv[2]).write_text(held)\n"
            "sys.exit(int(sys.argv[3]))\n"
        )
        settings = bench.Settings("build-bench", "bench")

        def read_own() -> dict[int, bench_scale.ThreadTime]:
            """Return the threads of this process."""
            return bench_scale.read_threads(own_proc)

        def ran(
            words: tuple[str, ...], limit_s: float = 60.0, read: bench_scale.HostRead = read_own
        ) -> tuple[int, str]:
            """Run one program as a scale run on one CPU of the planted root, and give its exit and the printed text."""
            request = bench_scale.ScaleRequest(1, (), words, True, bounds=heavy.WindowBounds(5.0, 5.0), limit_s=limit_s)
            return testing.captured(lambda: bench.run_scale(root, request, settings, records, read))

        def newest() -> bench_record.RunRecord:
            """Read the newest record of the case, and remove it."""
            (path,) = records.glob("*.json")
            found = bench_record.read_record(str(path))
            path.unlink()
            return found

        lock = heavy.lock_path(root)
        for exit_status, read in ((0, bench_scale.read_threads), (3, read_own)):
            status, _ = ran(("python3", "-c", program, str(lock), str(seen), str(exit_status)), read=read)
            record = newest()
            is_right = status == exit_status if exit_status else record.exit == 0
            expect(
                f"a program with the exit {exit_status} runs in the window, its record holds the steal of its one CPU, "
                f"and the window is free after it: exit {status}, {record.cores}, {record.stolen_ms}",
                is_right
                and seen.read_text() == "held"
                and len(record.cores) == 1
                and list(record.stolen_ms) == [f"cpu{record.cores[0]}"]
                and record.cores[0] in os.sched_getaffinity(0)
                and not heavy.is_held(lock),
            )
        tail = f"{bench_reader.MARKER}\n{json.dumps([REPORT])}"
        # A busy host refuses a run, so these two cases do not read the exit.
        _, printed = ran(("printf", "%s\n", PRINTED_ROW, tail))
        record = newest()
        expect(
            f"a scale run writes the reports of the JSON tail into its record, and prints the text before the tail "
            f"only: {record.reports}",
            [item["name"] for item in record.reports] == ["row"]
            and f"{PRINTED_ROW}\n" in printed
            and bench_reader.MARKER not in printed
            and "holds none of them" not in printed,
        )
        _, printed = ran(("printf", "%s\n", PRINTED_ROW, PRINTED_ROW))
        record = newest()
        last_line = printed.splitlines()[-1]
        expect(
            f"a run that prints rows and gives no report says in its last line that no number is of record: "
            f"{last_line!r}",
            record.reports == () and "the program printed 2 rows, and its record holds none of them" in last_line,
        )
        shown = io.StringIO()
        slow = bench_scale.ScaleRequest(
            1, (), ("sh", "-c", "echo a row; sleep 60"), True, bounds=heavy.WindowBounds(5.0, 5.0), limit_s=2.0
        )
        with contextlib.redirect_stdout(shown):
            refused = refusal_of(lambda: bench.run_scale(root, slow, settings, records, read_own), bench.BenchError)
        expect(
            f"a program past the limit still shows the lines that it printed: {shown.getvalue().splitlines()[-1:]}",
            "a row\n" in shown.getvalue() and "the limit of 2 s" in refused,
        )
        refused = refusal_of(lambda: ran(("sleep", "60"), limit_s=1.0), bench.BenchError)
        expect(
            f"a program past the limit stops with a reason and no record, and the window is free after it: {refused!r}",
            "the limit of 1 s" in refused and not list(records.glob("*.json")) and not heavy.is_held(lock),
        )


def main(argv: list[str]) -> int:
    """Run each case, and return 0 when each case holds."""
    return testing.run(
        __name__.removeprefix("assay."),
        argv,
        (order_cases, mark_cases, foreign_cases, parse_cases, run_cases),
        is_lock_test=True,
    )
