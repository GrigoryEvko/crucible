"""The test of the memory policy of a run of `loop bench` and of the note of far pages (assay.loop.bench_nodes).

`guard selftest tests.loop.test_bench_nodes` runs the test.  Each case writes one line.  Exit 0 when each case holds,
else 1.

The host is a planted directory of sysfs, and numactl is a planted script, so the cases also hold on a host with one
memory node and with no numactl.
"""

import os
import tempfile
from collections.abc import Iterator, Sequence
from contextlib import contextmanager
from dataclasses import replace
from pathlib import Path

from assay.core import testing
from assay.loop import bench, bench_compare, bench_nodes, bench_record
from assay.readers import bench as bench_reader
from assay.readers import elf

REPORT = bench_reader.Report("row", 100.0, 10.0, 12.0, 20.0, 0.1, 1e6, 0.0)
NEAR = bench_nodes.NearMemory(1, "/usr/bin/numactl")
# A numactl that runs the command after its first word, or that refuses each policy.
TAKES = '#!/bin/sh\nshift\nexec "$@"\n'
REFUSES = "#!/bin/sh\nexit 1\n"


def planted_cpus(root: Path, nodes: dict[int, int], online: str) -> Path:
    """Write the CPUs of a planted host with their memory nodes, and return their directory."""
    cpus = root / "cpu"
    for cpu, node in nodes.items():
        (cpus / f"cpu{cpu}" / f"node{node}").mkdir(parents=True)
    (root / "node").mkdir()
    (root / bench_nodes.ONLINE_NODES).write_text(f"{online}\n", encoding="ascii")
    return cpus


@contextmanager
def planted_numactl(folder: Path, text: str | None) -> Iterator[None]:
    """Put a planted numactl on a PATH of its own for the block, or none for None."""
    tools = folder / f"tools-{len(list(folder.iterdir()))}"
    tools.mkdir()
    for name in ("sh", "true"):
        (tools / name).symlink_to(f"/usr/bin/{name}")
    if text is not None:
        (tools / bench_nodes.PROGRAM).write_text(text, encoding="ascii")
        (tools / bench_nodes.PROGRAM).chmod(0o755)
    with testing.environment_variable("PATH", str(tools)):
        yield


def node_cases(expect: testing.Expect) -> None:
    """Hold the node of some cores."""
    with tempfile.TemporaryDirectory(prefix="bench-nodes-") as text:
        cpus = planted_cpus(Path(text), {0: 0, 224: 1, 226: 1}, "0-1")
        for title, cores, node in (
            ("the cores of one node give it", (226, 224), 1),
            ("cores on two nodes give none", (0, 224), None),
            ("a core that the host does not name gives none", (224, 300), None),
            ("no core gives none", (), None),
        ):
            found = bench_nodes.node_of(cores, cpus)
            expect(f"{title}: {found}", found == node)
    with tempfile.TemporaryDirectory(prefix="bench-nodes-") as text:
        cpus = planted_cpus(Path(text), {0: 0, 2: 0}, "0")
        expect("a host with one memory node gives none", bench_nodes.node_of((0, 2), cpus) is None)
    with tempfile.TemporaryDirectory(prefix="bench-nodes-") as text:
        expect("a host with no node in sysfs gives none", bench_nodes.node_of((0,), Path(text) / "cpu") is None)


def policy_cases(expect: testing.Expect) -> None:
    """Hold when a run has the policy, and the warning of a host that cannot give it."""
    with tempfile.TemporaryDirectory(prefix="bench-nodes-") as text:
        root = Path(text)
        cpus = planted_cpus(root, {0: 0, 224: 1, 226: 1}, "0-1")
        for title, numactl, cores, has_policy, words in (
            ("a host with numactl gives the policy", TAKES, (224, 226), True, ""),
            ("cores on two nodes have no policy, and no warning", TAKES, (0, 224), False, ""),
            ("a host with no numactl says so", None, (224,), False, "not on PATH"),
            ("a host that refuses the policy says so", REFUSES, (224,), False, "refuses"),
        ):
            said: list[str] = []
            with planted_numactl(root, numactl):
                near = bench_nodes.near_memory(cores, cpus, said.append)
            expect(
                f"{title}: {said}",
                (near is not None) == has_policy and len(said) == bool(words) and all(words in line for line in said),
            )
            if near is not None:
                expect(f"the words name the node: {near.words}", near.words[1:] == ("--preferred-many=1",))


def placement_cases(expect: testing.Expect) -> None:
    """Hold the words, the name and the facts of a placement with the policy and of one with none."""
    reserved = bench.Reserved((224, 226), "partition", "bench.slice")
    near = bench.placement_on((226, 224), reserved, "/usr/bin/taskset", near=NEAR)
    none = bench.placement_on((226, 224), reserved, "/usr/bin/taskset")
    expect(
        f"the policy comes after taskset, and the program comes next: {near.command(('bench',))[-6:]}",
        near.command(("bench",)) == (*none.prefix, *NEAR.words, "bench") and none.prefix[-2:] == ("-c", "224,226"),
    )
    expect(f"the two have names: {near.memory}, {none.memory}", near.memory != none.memory)
    expect("the facts of a sample hold the policy", ("memory", bench_nodes.POLICY) in near.facts())
    later = bench.moved(near, (224, 226))
    expect("a change of slot 0 keeps the policy", later.near == NEAR and later.command(("bench",))[-3:-1] == NEAR.words)


def planted_program(path: Path, symbols: Sequence[elf.PlantedSymbol]) -> Path:
    """Write a planted program with a table of symbols, and return its path."""
    table, strings = elf.symbol_table(symbols)
    sections = (
        elf.Planted(".text", b"\xc3"),
        elf.Planted(".symtab", table, kind=elf.SHT_SYMTAB, link=3, entry_size=elf.SYMBOL_SIZE),
        elf.Planted(".strtab", strings, kind=elf.SHT_STRTAB),
    )
    path.write_bytes(elf.make_file(sections))
    return path


def program_cases(expect: testing.Expect) -> None:
    """Hold that a program with mimalloc runs with the policy of huge pages, and each other one with the usual policy."""
    take, other = bench_nodes.HUGE_PAGE_ALLOCATOR, "je_malloc"
    reserved = bench.Reserved((224, 226), "partition", "bench.slice")
    near = bench.placement_on((226, 224), reserved, "/usr/bin/taskset", near=NEAR)
    none = bench.placement_on((226, 224), reserved, "/usr/bin/taskset")
    with tempfile.TemporaryDirectory(prefix="bench-nodes-") as text:
        root = Path(text)
        script = root / "script"
        script.write_text(f"#!/bin/sh\n# {take}\n", encoding="ascii")
        linked = planted_program(root / "linked", [elf.PlantedSymbol(take, kind=elf.STT_FUNC, section=1)])
        for title, program, policy in (
            ("a program that links mimalloc", linked, bench_nodes.HUGE_PAGE_POLICY),
            (
                "a program that links another allocator",
                planted_program(root / "other", [elf.PlantedSymbol(other, kind=elf.STT_FUNC, section=1)]),
                bench_nodes.POLICY,
            ),
            (
                "a program that only names the function of a library",
                planted_program(root / "named", [elf.PlantedSymbol(take)]),
                bench_nodes.POLICY,
            ),
            ("a script with the name in its text", script, bench_nodes.POLICY),
            ("a program that does not stand there", root / "absent", bench_nodes.POLICY),
        ):
            placed = near.for_program(program)
            words = placed.command(("bench",))[-3:]
            expect(f"{title} runs with {policy}: {words}", words == (NEAR.program, f"--{policy}=1", "bench"))
            expect(f"the record of {title} names it: {placed.memory}", placed.memory == policy)
            expect(f"{title} keeps the cores", placed.prefix[:-2] == near.prefix[:-2] and placed.order == near.order)
        expect("a run with no policy gets none for mimalloc", none.for_program(linked) == none)


def note_cases(expect: testing.Expect) -> None:
    """Hold the note of a run with pages on a far node."""
    far = replace(REPORT, near_pages=900.0, far_pages=100.0)
    notes = bench_nodes.far_notes([far, far], NEAR)
    expect(f"a run with far pages has one note: {notes}", len(notes) == 1 and "100 of the 1000 pages" in notes[0])
    for title, reports, near in (
        ("a run with near pages alone has none", [replace(REPORT, near_pages=900.0)], NEAR),
        ("a report of an older build has none", [REPORT], NEAR),
        ("a run with no report has none", [], NEAR),
        ("a run with no policy has none, because its cores can stand on two nodes", [far], None),
    ):
        expect(title, bench_nodes.far_notes(reports, near) == ())


def record_cases(expect: testing.Expect) -> None:
    """Hold that the record names the policy, and that no two policies compare."""
    fields = bench_record.report_fields(REPORT)
    first = bench_record.RunRecord(
        "r1", "bench_a", "/tree", "abc", "def", "host", (224,), {}, 1.0, 0, (fields,), (), memory=bench_nodes.POLICY
    )
    other = replace(first, run="r2")
    expect("two runs with one policy compare", bench_compare.kind_refusals(first, other) == [])
    for memory in (bench_nodes.NO_POLICY, ""):
        found = bench_compare.kind_refusals(first, replace(other, memory=memory))
        expect(f"two policies do not compare: {found}", len(found) == 1 and "two memory policies" in found[0])


def own_cases(expect: testing.Expect) -> None:
    """Hold that this host gives the policy for a core of this process, or says why not."""
    core = min(os.sched_getaffinity(0))
    said: list[str] = []
    near = bench_nodes.near_memory((core,), bench.CPU_ROOT, said.append)
    node = bench_nodes.node_of((core,), bench.CPU_ROOT)
    expect(f"cpu{core} stands on node {node}: {near} {said}", (node is None) == (near is None and not said))


def main(argv: list[str]) -> int:
    """Run each group of cases, and return 0 when each case holds."""
    groups = (node_cases, policy_cases, placement_cases, program_cases, note_cases, record_cases, own_cases)
    return testing.run(__name__.removeprefix("assay."), argv, groups)
