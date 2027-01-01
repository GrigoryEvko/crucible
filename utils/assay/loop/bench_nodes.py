"""bench_nodes — the memory node of a run of `loop bench`: the policy that keeps its pages near, and the note of far ones.

Gap
    On a host with more than one memory node, a read that misses the caches takes about 1.7 times as long from a page on
    the far node.  kswapd is the thread of the kernel that takes memory back for one node.  Linux 7.2 passes over a node
    while its kswapd is awake, and it takes the page from a node whose kswapd sleeps (get_page_from_freelist() of
    mm/page_alloc.c).  So a process gets far pages in bursts while other programs use the memory of the host, also when
    the near node has much free memory.  A run in such a burst is slow from its start to its end.

Policy
    near_memory() gives the words that start a program with the policy POLICY for the node of its cores.  The kernel then
    looks at the near node alone first.  It finds no node with a sleeping kswapd, so it takes the near page in spite of
    its rule.  Only when the near node has no page, it looks at the other nodes.  The policy passes through each exec, so
    the launcher and the program get it, and no bench changes for it.

    The other policies are out:
      none and preferred  look at all nodes at once, and give far pages in the same bursts
      bind                gives no far page.  But when the bound node is full, the kernel ends a process, and it can
                          choose each process of the host with memory on that node

Huge pages
    POLICY is wrong for memory with the advice for huge pages (MADV_HUGEPAGE).  When the near node has no free huge page,
    the kernel takes one of the far node.  With each other policy, it takes base pages of the near node
    (alloc_pages_mpol() of mm/mempolicy.c).  So a program whose allocator gives the advice runs with HUGE_PAGE_POLICY,
    and near_for() reads the symbols of the program to tell it.  Each allocator of such a program gets the same policy.
    The price is a burst of far base pages, and the note of a run with far pages shows it.

    One run of each allocator in bench_alloc_memory, with its calls counted by strace, gives these allocators:
      with the advice   mimalloc 3.7.0, for its arenas of 1 GiB
      with none         jemalloc 5.4.0, snmalloc 0.7.6, glibc 2.43 and the base, whose spans also bind themselves

    A bench that gives the advice by its own call names the node of its thread there (Reservation::advise_huge() of
    foundation/os/PageSource.h), so the policy of its range stands above the one of the process.

No policy
    A run has no policy in these cases:
      - The host has one memory node.
      - The cores of the run stand on more than one node, as those of a scale run can.
      - The host has no numactl, or its numactl or its kernel refuses the policy.  Then a warning says so.

Benches with a placement of their own
    Such a bench states its placement with a call of its own, and the call wins over the policy of the run:
      bench_alloc_cells and bench_alloc_memory
          stay_on_one_node() of bench/bench_alloc_cells_process.h sets a policy of the thread, which replaces the one of
          the process.  It is HUGE_PAGE_POLICY too, because the cells compare mimalloc
      bench_alloc_scaling
          The rows with a NodeSpan bind their range to a node (Placement::on_node() of foundation/os/PageSource.h), and
          the policy of a range stands above the one of the process.
    No bench measures the memory of two nodes.  One that does so names each node in the same two ways.

Far pages
    When the near node is full, the policy still gives far pages.  The harness counts the private pages of its process by
    their node after the last row (NodePages of bench/bench_harness.h), and far_notes() gives a note for a run with far
    ones.  A row that gave its memory back before that moment is not in the count.

Record
    The record of a run holds the policy (RunRecord.memory of assay.loop.bench_record), and so do the settings of the
    speeds of the cores (assay.loop.core_times).  A time with one policy is no measure for a time with a different one,
    so an A/B compares no two runs with two policies (assay.loop.bench_compare).

`guard selftest tests.loop.test_bench_nodes` does the test of the module.
"""

import functools
import shutil
from collections.abc import Callable, Sequence
from dataclasses import dataclass, replace
from pathlib import Path

from assay.core import proc
from assay.loop import machine
from assay.readers import bench as bench_reader
from assay.readers import elf

PROGRAM = "numactl"
POLICY = "preferred-many"
# The policy of a program with an allocator that gives the advice for huge pages, and the function that tells such a
# program: the take of mimalloc (the huge pages).
HUGE_PAGE_POLICY = "preferred"
HUGE_PAGE_ALLOCATOR = "mi_malloc"
# The name of a run with no policy in the settings of the speeds of the cores.
NO_POLICY = "first-touch"
# The file with the memory nodes of a host, beside the directory of its CPUs, and the limit of a try of the policy.
ONLINE_NODES = Path("node") / "online"
TRY_S = 10.0


@dataclass(frozen=True, slots=True)
class NearMemory:
    """The policy of a run: the memory node of its cores, the path of numactl, and the name of the policy."""

    node: int
    program: str
    policy: str = POLICY

    @property
    def words(self) -> tuple[str, ...]:
        """Return the words that start a program with the policy."""
        return (self.program, f"--{self.policy}={self.node}")


def asks_for_huge_pages(program: Path) -> bool:
    """Tell if a program holds an allocator that gives the advice for huge pages (the huge pages).

    A script and a file that does not read hold none.  Complexity: one read of the symbols of the program.
    """
    try:
        if not elf.is_elf(program):
            return False
        with elf.mapped(program) as member:
            return any(symbol.name == HUGE_PAGE_ALLOCATOR and symbol.is_defined for symbol in member.symbols())
    except OSError, elf.ElfError:
        return False


def near_for(near: NearMemory | None, program: Path) -> NearMemory | None:
    """Return the policy of a run for its program, or None for a run with no policy (the huge pages)."""
    if near is None or not asks_for_huge_pages(program):
        return near
    return replace(near, policy=HUGE_PAGE_POLICY)


def node_of(cores: Sequence[int], cpu_root: Path) -> int | None:
    """Return the one memory node of some cores, or None for cores on more than one node and for a host with one.

    Complexity: one listing of a directory for each core.
    """
    if len(machine.numbers_in(machine.read_text(cpu_root.parent / ONLINE_NODES))) < 2:
        return None
    nodes: set[int] = set()
    for core in cores:
        names = [path.name.removeprefix("node") for path in (cpu_root / f"cpu{core}").glob("node*")]
        numbers = [int(name) for name in names if name.isdigit()]
        if not numbers:
            return None
        nodes.update(numbers)
    return nodes.pop() if len(nodes) == 1 else None


@functools.cache
def takes_policy(program: str, node: int) -> bool:
    """Tell if numactl and the kernel take the policy for a node, by one run of `true` with it."""
    try:
        return proc.run(proc.Command([*NearMemory(node, program).words, "true"], timeout_s=TRY_S)).exit == 0
    except proc.ToolFailed:
        return False


def near_memory(cores: Sequence[int], cpu_root: Path, say: Callable[[str], None]) -> NearMemory | None:
    """Return the policy for a run on some cores, or None for a run with no policy (the policy).

    Args:
        cores: The cores of the run
        cpu_root: The directory of the CPUs in sysfs
        say: The printer of the warning of a host that cannot give the policy
    """
    node = node_of(cores, cpu_root)
    if node is None:
        return None
    program = shutil.which(PROGRAM)
    if program is not None and takes_policy(program, node):
        return NearMemory(node, program)
    cause = f"{PROGRAM} is not on PATH" if program is None else f"{program} or the kernel refuses --{POLICY}"
    say(f"{cause}, so the kernel can give a run pages of a far memory node, and its memory is then slow")
    return None


def far_notes(reports: Sequence[bench_reader.Report], near: NearMemory | None) -> tuple[str, ...]:
    """Return the note of a run with pages on a far node, or none for a run with no policy and with no far page.

    The pages are those of the process, so each report holds the same counts, and the first one gives them.
    """
    if near is None or not reports or reports[0].far_pages <= 0:
        return ()
    far, whole = reports[0].far_pages, reports[0].far_pages + reports[0].near_pages
    counts = f"{far:.0f} of the {whole:.0f} pages of the process ({100 * far / whole:.1f} %)"
    place = f"stood on a memory node other than node{near.node} at its end"
    return (f"{counts} {place}, so a row that misses the cache can be slow",)
