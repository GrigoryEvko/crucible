"""The test of the order of the cores by their steal, and of the tool of the steal clock that the host keeps
(assay.loop.bench).

`guard selftest tests.loop.test_bench_steal` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The cases plant a host with two L3 groups of four reserved cores, its kernel statistics and its record of the runs.  The
tool of the clock is a small script.  No case reads the steal of the host, and no case needs a reserved core.
"""

import contextlib
import dataclasses
import io
import json
import os
import tempfile
from collections.abc import Mapping, Sequence
from pathlib import Path

from assay.core import testing
from assay.loop import bench, bench_record
from assay.loop.bench_groups import Share

SLICE = "b"
GROUP_A = (224, 226, 228, 230)
GROUP_B = (240, 242, 244, 246)
CORES = (*GROUP_A, *GROUP_B)
NOW = 1_800_000_000.0
# Each probe is clean, no core returns, and a claim that has to wait ends its case with an error.
HOOKS = bench.Hooks(lambda core: 0, bench.stop_waiting, lambda: NOW, lambda core: None)
SETTINGS = bench.Settings("build", "preset", slice_name=SLICE)
# The planted tool of the steal clock: each core has the nanoseconds of the file beside it, and a run adds to that file.
TOOL = """#!/bin/bash
for core in ${CRUCIBLE_BENCH_CORE_ORDER//,/ }; do echo "cpu$core $(cat "$(dirname "$0")/clock-$core")"; done
"""


def plant(path: Path, text: str) -> None:
    """Write a file and the directories above it."""
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="ascii")


def plant_stat(path: Path, steal: Mapping[int, int]) -> None:
    """Write the kernel statistics with the ticks of steal of each core, and a line of the whole host."""
    lines = [f"cpu{core} 5 0 5 9 0 0 0 {steal.get(core, 0)} 0 0" for core in CORES]
    path.write_text("\n".join(("cpu  9 0 9 9 0 0 0 777 0 0", *lines, "intr 5", "")), encoding="ascii")


def plant_host(work: Path) -> bench.Roots:
    """Plant the two groups of cores in one partition, and return the roots of the host."""
    roots = bench.Roots(work / "locks", work / "cpu", work / "cgroup", work / "proc", work / "stat")
    for group in (GROUP_A, GROUP_B):
        for core in group:
            folder = roots.cpu_root / f"cpu{core}"
            plant(folder / "topology" / "thread_siblings_list", f"{core}\n")
            plant(folder / "cache" / "index3" / "level", "3\n")
            plant(folder / "cache" / "index3" / "shared_cpu_list", f"{','.join(map(str, group))}\n")
    plant(roots.cgroup_root / SLICE / "cpuset.cpus.partition", "isolated\n")
    plant(roots.cgroup_root / SLICE / "cpuset.cpus.effective", f"{','.join(map(str, CORES))}\n")
    plant(roots.cgroup_root / SLICE / "cgroup.procs", "")
    plant_stat(roots.stat_file, {})
    return roots


def claimed(roots: bench.Roots, count: int, share: Share = Share.ALONE) -> tuple[tuple[int, ...], int | None]:
    """Take a claim on the planted host, and return its cores, slot 0 first, and its setup core."""
    said = io.StringIO()
    with (
        contextlib.redirect_stdout(said),
        contextlib.redirect_stderr(said),
        bench.claimed(SETTINGS, bench.CoreCount(count), roots, HOOKS, share=share) as where,
    ):
        return where.order, where.setup


def order_cases(expect: testing.Expect) -> None:
    """Hold which cores a claim takes, by their steal since the boot and by their last runs."""
    with tempfile.TemporaryDirectory(prefix="bench-steal-") as text:
        roots = plant_host(Path(text))
        record = (roots.lock_dir or Path()) / bench.STEAL_RECORD
        first = claimed(roots, 4)
        expect(f"with no steal, the lower numbers come first: {first}", first == (GROUP_A, 230))
        plant_stat(roots.stat_file, {224: 200})
        small, whole, wide = claimed(roots, 1), claimed(roots, 4), claimed(roots, 8)
        expect(
            f"a claim takes the group with less steal: {small[0]} {whole[0]}",
            small[0] == (240,) and whole[0] == GROUP_B,
        )
        expect(
            f"a claim of both groups takes the stolen core last, and that core is the setup core: {wide}",
            wide == ((*GROUP_B, 226, 228, 230, 224), 224),
        )
        plant_stat(roots.stat_file, {224: 200, 240: 1, 242: 300, 244: 5})
        moved = claimed(roots, 4)
        expect(f"the order follows when the host takes other cores: {moved[0]}", moved[0] == (226, 228, 230, 224))
        shared = claimed(roots, 2, Share.SHARED)
        expect(
            f"a shared claim takes the same order, and the worst core of the host is its setup core: {shared}",
            shared == ((226, 228), 242),
        )
        plant_stat(roots.stat_file, {core: 100 for core in GROUP_A} | {core: 50 for core in GROUP_B})
        bench.record_run(record, 240, 20.0, 30.0, NOW - 60)
        raised = claimed(roots, 4)
        expect(
            f"a core that lost time in its last runs puts its group behind, also with less steal since the boot: {raised}",
            raised[0] == GROUP_A,
        )
        both = claimed(roots, 8)
        expect(f"such a core stands last in its group: {both[0]}", both[0] == (*GROUP_A, 242, 244, 246, 240))
        plant_stat(roots.stat_file, {})
        bench.record_run(record, 230, 0.0, 30.0, NOW - 60)
        known = claimed(roots, 2)
        expect(
            f"with equal steal, a core with a quiet run in the record comes before the others: {known[0]}",
            known[0] == (230, 224),
        )


def rerank_cases(expect: testing.Expect) -> None:
    """Hold which core takes slot 0 when the host takes time from it in a round."""
    with tempfile.TemporaryDirectory(prefix="bench-steal-") as text:
        roots = plant_host(Path(text))
        plant_stat(roots.stat_file, {core: 900 for core in GROUP_B})
        said: list[str] = []
        output = io.StringIO()
        with (
            contextlib.redirect_stdout(output),
            contextlib.redirect_stderr(output),
            bench.claimed(SETTINGS, bench.ONE_CORE, roots, HOOKS) as where,
        ):
            # The host starts to take 226 after the claim, so the next free core is 228.
            plant_stat(roots.stat_file, {224: 40, 226: 41} | {core: 900 for core in GROUP_B})
            later = bench.reranked(where, {224: 400.0}, 10.0, said.append)
        expect(
            f"slot 0 moves to the free core with the least steal at that time: {where.order} {later.order}",
            where.order == (224,) and later.order == (228,) and len(said) == 1,
        )


def reader_cases(expect: testing.Expect) -> None:
    """Hold the reader of the steal since the boot."""
    with tempfile.TemporaryDirectory(prefix="bench-steal-") as text:
        stat = Path(text) / "stat"
        plant_stat(stat, {224: 7, 240: 3})
        found = bench.boot_steals((224, 226, 240, 999), stat)
        expect(
            f"each core has its own ticks, and a core with no line has 0: {found}",
            found == {224: 7, 226: 0, 240: 3, 999: 0},
        )
        expect("a host with no statistics gives 0", bench.boot_steals((224,), Path(text) / "absent") == {224: 0})


def plant_sources(root: Path, mark: str) -> None:
    """Write the sources of the tool of the steal clock into a tree."""
    for name in bench.STEAL_TOOL_SOURCES:
        plant(root / name, f"// {name} {mark}\n")


def tool_cases(expect: testing.Expect) -> None:
    """Hold which tool of the steal clock a run takes, and the copies that the host keeps."""
    with tempfile.TemporaryDirectory(prefix="bench-steal-") as text:
        work = Path(text)
        root, other, locks, no_launcher = work / "tree", work / "other", work / "locks", work / "no-launcher"
        plant_sources(root, "one")
        plant_sources(other, "one")
        built = root / "build" / "bench" / bench.STEAL_TOOL
        plant(built, TOOL)
        built.chmod(0o755)

        def tool_of(tree: Path, *builds: Path) -> str:
            """Return the program of the steal clock for a tree, or what the command says when there is none."""
            said = io.StringIO()
            with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
                clock = bench.steal_clock_of(tree, builds, locks, no_launcher)
            return clock.words[-1] if clock is not None else said.getvalue()

        none = tool_of(other, other / "build")
        expect(f"with no build and no copy, a line says how to get one: {none}", "builds and keeps it" in none)
        bench.keep_steal_tool(root, built, locks)
        kept = bench.kept_steal_tool(root, locks)
        expect(
            "a build gives the host its copy, and a tree with the same sources and no build takes it",
            kept is not None and tool_of(other, other / "build") == str(kept) and os.access(kept, os.X_OK),
        )
        expect("a tree with a build takes its own tool", tool_of(root, root / "build") == str(built))
        plant_sources(other, "two")
        expect("a tree with other sources takes no copy of the first ones", "builds and keeps it" in tool_of(other))
        (other / bench.STEAL_TOOL_SOURCES[0]).unlink()
        expect("a tree that lacks a source has no copy", bench.kept_steal_tool(other, locks) is None)
        for number in range(bench.KEPT_STEAL_TOOLS + 2):
            plant_sources(root, f"later {number}")
            bench.keep_steal_tool(root, built, locks)
            last = bench.kept_steal_tool(root, locks)
            if last is not None:
                os.utime(last, (NOW + number, NOW + number))
        copies = sorted(path.name for path in locks.iterdir())
        expect(
            f"the host keeps the last copies and no part of one: {len(copies)}",
            len(copies) == bench.KEPT_STEAL_TOOLS
            and last is not None
            and last.name in copies
            and not any(name.startswith(".") for name in copies),
        )


def record_cases(expect: testing.Expect) -> None:
    """Hold what the record of a run says of the source of its steal."""
    with tempfile.TemporaryDirectory(prefix="bench-steal-") as text:
        work = Path(text)
        core = min(os.sched_getaffinity(0))
        where = dataclasses.replace(bench.Placement((core,), bench.Reserved(), ()), order=(core,))
        tool = work / "tool"
        plant(tool, TOOL)
        tool.chmod(0o755)
        plant(work / f"clock-{core}", "5000000\n")
        # The program of the run is the host that takes 0.7 ms from the core.
        steal = ("/bin/bash", "-c", f"echo 5700000 > {work}/clock-{core}")

        def run(words: Sequence[str], clock: bench.StealClockTool | None) -> bench_record.RunRecord:
            """Run a program on the core, and read its record back from its file."""
            said = io.StringIO()
            with contextlib.redirect_stdout(said), contextlib.redirect_stderr(said):
                record = bench.run_placed(tuple(words), where, "command", Path("/bin/bash"), work, work, clock)
            return bench_record.read_record(record.run, work)

        exact = run(steal, bench.StealClockTool((str(tool),)))
        expect(
            f"a run with the steal clock names it, and it holds the 0.7 ms: {exact.steal_source} {exact.stolen_ms}",
            exact.steal_source == bench_record.SOURCE_CLOCK
            and abs(exact.stolen_ms[f"cpu{core}"] - 0.7) < 1e-9
            and bench_record.TICKS_NOTE not in exact.notes,
        )
        blind = run(("/bin/true",), None)
        expect(
            f"a run with no steal clock says so in its notes: {blind.steal_source} {blind.notes}",
            blind.steal_source == bench_record.SOURCE_TICKS and bench_record.TICKS_NOTE in blind.notes,
        )
        value = json.loads((work / f"{blind.run}.json").read_text(encoding="utf-8"))
        del value["steal_source"]
        older = work / "older.json"
        plant(older, json.dumps(value))
        expect("a record of an older tree has no source", bench_record.read_record(str(older)).steal_source == "")


def main(argv: list[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    groups = (order_cases, rerank_cases, reader_cases, tool_cases, record_cases)
    return testing.run(__name__.removeprefix("assay."), argv, groups, is_lock_test=True)
