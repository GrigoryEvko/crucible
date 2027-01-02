"""bench — build the benches and run each one on isolated cores, with the capabilities of BPF (`loop bench`).

Steps for each bench
    1. The command builds the bench in the build directory of the bench preset,
       with the job count of assay.core.proc (DEFAULT_JOBS).  The build is
       incremental.  A bench that is current builds nothing.  --no-build
       omits the step.
    2. A bench whose x86-64 level is above the level of the host does not
       start, and a warning names the two levels (the check of
       assay.core.x86level).  The next bench runs.
       A bench with a timed window in cold code, or with one that holds no
       work of its row, does not start either.  The command prints the
       windows, the next bench runs, and the exit is 1
       (assay.loop.bench_windows).
    3. It runs the bench through the launcher of assay.loop.caps, when the
       build loads BPF (the cache entry BPF_ENTRY) and the launcher is ready
       (the capabilities).
    4. It runs the bench with taskset on the cores of the reserved CPUs of the
       host that no other bench holds, one core for each thread of the bench
       (the cores of a run).  When the host reserves no CPU, it uses the core
       of CRUCIBLE_BENCH_CORE, or no pin when that variable is not set.  It
       then warns that the results are noisy.
    5. It prints the steal time of each core during the run (the steal
       time).
    6. It writes the record of the run, with the judgment of the run, each
       reason why it does not count and each report that it drops (the
       record).
    7. It runs the bench again on the same claim until each report has the
       clean copies that it needs, and it writes the record of the rounds
       (the record).

Record
    The bench gets JSON_VARIABLE of assay.readers.bench, so a bench of the
    harness prints its reports as a JSON tail.  The command prints the
    output before that tail when the bench ends.  It judges the run with
    judgment_of() of assay.loop.bench_record.  The reasons of a run are an
    exit other than 0, a tail that does not read, no pin, a busy host, and
    steal time on a core that the reports do not judge.  A report whose
    sampled loop lost a tick to steal, or a pause over the bound of the
    harness, is dropped from the run.  A report whose threads each spun is
    judged by each window of its loop instead, and it is dropped only when
    it has too few clean windows (the judgment of
    assay.loop.bench_record).  The evidence runner judges its runs
    with the same function.  A run on the cores of a partition or of the
    isolated CPUs is fenced, and a busy host is then a note and not a
    reason.  The command writes the record of the run
    (assay.loop.bench_record) and prints its name, with "valid", "usable"
    or "NOT VALID", each reason and each note.  A run with no report never
    reads as valid: its line says that no number of it is of record.  When
    the program printed rows and the record holds no report, the last line of
    the run gives the count of the lost rows.  A form
    --command writes the record of the target "command" with the words of
    the command, and it runs one time.  Its exit is the exit of the command,
    also when the command gives no report.

    Each report of record needs ROUNDS clean copies of
    assay.loop.bench_record, or the count of --rounds.  The command runs the
    bench in rounds on its claim until each report has them, for at most
    ROUND_FACTOR rounds for each copy (run_rounds() of
    assay.loop.bench_record).  It then writes the record of the rounds and
    prints its verdict: for each report the median of its p50 with the
    first and the third quartile, the median of its p99, its largest max,
    the rounds that it needed and its drops.  A report with fewer copies
    makes the verdict a refusal that names it, and the exit is 1.  A bench
    with no report gets a refusal and the exit 1 too, unless it writes the
    host profile (PROFILE_WRITERS of assay.loop.bench_record).

    The form --command runs one command on a claim of cores in place of the
    benches: the same locks, the same slice and the same steal check, with no
    build and no launcher.  A program that is not a bench target, such as
    vessel/torch/bench_e2e.py, runs on its cores in this form.

Capabilities
    The launcher gives each bench three capabilities.  With them, the eBPF
    lines of the bench harness (SenseHub and SchedSwitch) attach.  A host
    with perf_event_paranoid 2 and unprivileged_bpf_disabled 2 attaches
    them only with the capabilities.
      cap_bpf              bpf_prog_load of a tracepoint
      cap_perfmon          perf_event_open on a tracepoint ID
      cap_dac_read_search  a read of /sys/kernel/tracing/events/*/id and of the BTF, which only root can read
    The command looks at the build and at the launcher one time for each
    run.  When the launcher is not ready, it prints the reason and the fix,
    and it runs each bench with no capabilities.  The harness then omits
    the eBPF lines, and the times and the percentiles do not change.  The
    launcher comes after the words of the placement, because the sudo of a
    partition clears the ambient set of the capabilities.

    The command does not change the clocks of a GPU or of a CPU.  The host
    sets the clocks, the reservation and the interrupt routing at boot, and the
    command only uses them.

Reserved CPUs
    The host reserves CPUs for dedicated work in one of two ways.
    read_reserved() reads the first one that the host gives:
      1. One cgroup cpuset partition: a cgroup below the root with the value
         "root" or "isolated" in its cpuset.cpus.partition.  A partition that
         the kernel refuses does not count.  A process of a different cgroup
         cannot run on the CPUs of the partition, also when the CPUs are in
         the isolated file.  So the partition comes first, and the command
         starts each bench in the systemd slice of the partition, with `sudo
         -n systemd-run --scope`, as the calling user.  When the isolated file
         holds other CPUs, the command prints the two lists.  When the host
         has two partitions, CRUCIBLE_BENCH_SLICE must name one of them.
      2. /sys/devices/system/cpu/isolated, which isolcpus=domain fills.  A
         process can run on these CPUs with taskset alone.
    A core of the runs is the lowest CPU of an SMT group that holds only
    reserved CPUs.  The SMT sibling of the core then stays idle.

Cores of a run
    Two threads on one core change the times of the two, so each command
    holds its cores alone, and a bench gets one core for each of its threads.
    A bench states the count of its threads with the argument CORES of
    crucible_bench() in bench/CMakeLists.txt, which sets the compile
    definition CORES_DEFINE.  The command reads it from the code model of
    the build, and a bench with no such definition gets one core.  --cores N
    gives each bench of the command N cores.  The harness pins each thread of
    the bench to one core of its affinity (bench/bench_harness.h).

    An affinity mask has no order, so the placement also gives the bench the
    cores in the order of the claim, in the variable ORDER_VARIABLE, as
    "240,242,224".  The word ENV_PROGRAM sets it after the sudo of a
    partition, so no policy of sudo can drop it, and the launcher of the
    capabilities keeps it.  The harness gives slot k the core k of that
    order, so slot 0, the measuring thread, gets the quietest core of the
    claim (the cores of a run of bench/bench_harness.h).

    The load and the free of the BPF programs of a bench make objects that
    the kernel frees later, and it calls back the CPU that made each one.
    Such a call lands up to 0.4 s after the load, in the first rows of the
    bench.  So the placement also names one more reserved core, the setup
    core, in the variable SETUP_VARIABLE, and the harness loads and frees the
    programs there (the senses of bench/bench_harness.h).  take_setup() gives
    the role to the core of the worst share of steal that the claim does not
    hold, so a core that is out of the claims takes it.  Of two cores of one
    share, it takes the one in the L3 group of slot 0, then the higher number.
    A claim that is alone takes the role from its idle cores, and one that uses
    each core of its groups gives it to its last slot.  A claim with --shared
    holds a shared lock on its setup core, and a claim takes exclusive locks.
    So several such runs share a setup core, and no bench measures on one.  A
    shared claim of each reserved core has no setup core.

    Threads on cores of one L3 cache disturb each other.  So a claim takes the
    L3 groups of its cores alone: it holds the lock of each reserved core of
    them, and the cores that it does not use stay idle.  A claim with --shared
    takes only its cores, other claims with --shared use the rest of the
    groups, and no number of its runs is of record (assay.loop.bench_groups).

    claimed() takes the cores of one claim.  It reads the groups of the cores
    that share one L3 cache, from the cache of level 3 in sysfs
    (cpuN/cache/indexK/shared_cpu_list).  When sysfs gives no such cache for
    any core, the cores are one group.  A claim takes the groups, and the
    cores of a group, in the order of the cores below.  A claim that fits in
    one group takes all its cores in one group: the first group in which no
    other claim holds a core, and with --shared the first one with enough
    free cores.  A claim
    larger than each group spans the groups, the group of the most clean
    cores first and the groups of one count in their order, and the command
    prints that its threads share no L3 cache.  So slot 0 and the slots after
    it share one L3 cache as far as one group allows, also when the record
    keeps most of a group out.  A bench of the harness names each row whose
    slots still span the groups (the places of the consumer of
    bench/bench_thread_scaling.cpp).  A claim larger than the reserved cores
    is refused with the two counts.

    The command takes a core when an exclusive lock of flock(2) on the file
    cpuN.lock of CORE_LOCK_DIR in the work root of the user takes with no
    wait (core_lock_dir()).  Each tree of the user on the host finds the same
    file there, also a clone that is a repository of its own, such as the tree
    of a landing.  The command holds the lock of each core of the claim for
    the run, and it frees the locks of a group in which it found too few free
    cores.  So no claim
    holds a core while it waits for another.  The file also names the process,
    the cores and the command of the claim that holds it.  On a host that isolates its
    CPUs, the command then runs a busy loop on each core for PROBE_S seconds.
    The probe judges the core by the time that the loop lost: its wall time
    minus its thread CPU time, which holds each preemption at the resolution
    of the clocks.  A core that loses more than PROBE_LOST_PCT % of the probe
    shares its host core with other work, such as an emulator thread of the
    hypervisor, so the command frees it and does not try it again in that
    claim.  When other benches hold too many
    cores, the command waits, and it tries the cores again each WAIT_S
    seconds.  It takes a place in the line of the waiting claims
    (assay.loop.bench_line).  A small claim can go before a large one for
    bench_line.PATIENCE_S seconds, and then the oldest claim gets its cores
    first.  The core of CRUCIBLE_BENCH_CORE takes the same lock and no probe,
    and a claim of more than one core with it is refused.

    A landing compares its benches with the ones of main on the same cores
    (assay.loop.speed), so it books them at its start.  Until that compare is
    done, a claim starts only with --at-most SECONDS of at most
    bench_line.SHORT_S, and a longer one waits.  A claim with --at-most holds its
    cores for at most that time: the command then stops the program that runs, and
    it exits with 1.  Each run that ended before has its record.

Order of the cores
    The host can take one reserved core again and again and leave the others
    alone.  On one bench VM, the first reserved core had 2 s of steal since the
    boot, and each of the 15 others had none.  For two minutes the host took
    that core once a second, in pieces of up to 1.4 ms.  So a claim orders the
    cores by these parts, the first one that differs decides (rank_of()):
      1. A core with a share of steal above SHARE_LOW_PCT in its last runs
         comes after each other core.  These runs are newer than the sum since
         the boot.
      2. The core with less steal since the boot comes first (boot_steals()),
         from the column steal of /proc/stat.
      3. A core of a low share in its last runs comes before a core with no run
         in the record, then the lower share comes first, then the lower number.
    The groups stand in the order of the sums of the same parts.  So a claim of
    a whole group takes the group with the least steal, and the order follows
    when the host moves its work to a different core.

End of a run
    The locks of a claim must end after its program, because the next claim
    of a core measures at once.  SIGTERM, SIGHUP and SIGINT stop the program
    first: the command sends SIGINT to the process group of the program, and
    it waits until no process of the group is alive (assay.core.proc, an
    interrupt).  Then it frees the locks, writes no record, and exits with
    130.

    SIGKILL ends the command with no such stop.  The kernel then frees the
    locks, and the program goes on in its scope.  So a claim takes no core of
    a partition on which a process of the slice can run
    (assay.loop.bench_leftovers).  It names each such process, and it waits
    as for a core that another bench holds.

Steal time
    The column steal of the line of a core in /proc/stat counts the time in
    which the hypervisor ran other work while the core had work, in ticks of
    the clock of the kernel.  The command reads it for each core of the claim
    before and after each run, and it prints the steal time in milliseconds
    after the output of the bench.

    The steal clock of the host gives the same steal in ns: the steal_time
    record of each CPU that a KVM host writes at each entry of the vCPU.  The
    guest adds to the ticks only at a tick or at the exit of an idle span, so
    the ticks of a core that idled give the steal of the idle span to the
    first tick of the next run, and the clock does not.  The tool STEAL_TOOL
    of the bench preset (bench/steal_clock_read.cpp) reads the clock of the
    cores of the claim, outside the claim and through the launcher.  The
    command builds it beside the benches, and it reads it before and after
    each run (steal_of_run()).  When it reads each core at both ends, the
    clock is the steal of the run: its line, its judgment and its lines of
    the record.  A run that no window judged is then stolen when one core
    lost more than CLOCK_BOUND_MS of assay.loop.bench_record, the bound of
    one clean window of the harness, 0.1 ms.  A quiet core reads 0, so a
    quiet run passes, and the bound does not grow with the length of the
    run.  With no tool or no clock, the ticks judge, after a wake of each
    core of the claim (wake_cores()), a step whose cure the host has not
    shown yet.

    A tree with no build of the bench preset, such as the main tree, has no
    tool, and the form --command builds nothing.  So each build of the tool
    also goes into the directory of the locks of the host, under a name with
    the digest of its sources (keep_steal_tool()).  Each tree with the same
    sources then reads the clock with that copy (steal_clock_of()).  The
    record of a run holds the source of its steal in the field steal_source.
    A run that read only the ticks gets a note that says so, because steal of
    less than a tick does not show in it.

    The harness reads the ticks and the clock for each core of the claim at
    the start and at the end of the sampled loop of each report, and a report
    whose loop lost steal by its source is dropped (Report.is_stolen of
    assay.readers.bench).  The steal time of the run is then a note.  A run
    of a program whose reports read no steal, with steal over the bound of
    its source on one of its cores, is not valid, and the line says so.  A report with a variation above 5 % is
    valid, and it asks for a second run (the run of
    assay.loop.evidence.measurement).  A run with no pin prints no steal time.  A
    tick is 10 ms, so a pause of a few milliseconds reads as no steal.  The
    harness measures such a pause in nanoseconds for each report, and it
    marks a report with a pause over its bound (the pause check of
    bench/bench_harness.h).  It also places the steal of the core of each
    thread of a report in each window of the sampled loop, from the CPU
    clock of the thread, and a report whose threads each spun is judged by
    its clean windows (the judgment of each window there).

    Some gaps of a reserved core are no steal.  The kernel spreads the work of
    an encrypted network interface over all CPUs, also the reserved ones (its
    workers have wg-crypt in their names).  On the bench VMs such a worker
    takes each core for about 0.1 ms, one time in some seconds.

    Each run adds one line to the record STEAL_RECORD in CORE_LOCK_DIR for
    each core of its claim, also with no steal: the date in UTC, the core, the
    steal time and the wall time of the run, as
    "2026-12-19T01:00:00Z cpu228 40 ms 61.200 s".  A probe of the claim adds
    no line.  The share of steal of a core is the steal time of its last
    CORE_RUNS runs over their wall time, of the lines of the last
    RECORD_KEEP_S seconds.  An idle vCPU in HLT accrues no steal, so a time
    with no run tells nothing of a core, and its last runs stay its share
    however old they are.  A core with no run in the record has no known
    share.  The vCPUs of luks-a lose a p90 of 0.030 % of their time to steal,
    and a vCPU loses a tick in about 10 % of its windows of 10 s, so a rule
    of no steal at all refuses each core that does work.  A share of at most
    SHARE_LOW_PCT % is low.  A write keeps the lines of the last
    RECORD_KEEP_S seconds when the record grows past RECORD_PRUNE_BYTES.  To
    clear the record of a host, delete the file.

    A reserved core whose last runs lost more than SHARE_OUT_PCT % of their
    busy time is out of each claim, and a line names it (excluded_cores()).
    The share that judges it takes at least BUSY_FLOOR_S of busy time, so one
    tick in one short run does not put a core out.  A core out of the claims
    runs no bench, so a claim gives it a return probe of its own: a busy loop
    of RETURN_PROBE_S on the core, in the placement of a bench
    (returned_cores(), the way back).  When the loop loses at most
    SHARE_OUT_PCT % of its time, 2 ms of 2 s, the core joins the claim, and
    the probe goes into the record as a clean run that starts the runs of the
    core again.  So a core near the share comes back at once, and a core that
    the host truly steals stays out.  A core whose probe failed takes its
    next probe after PROBE_AGAIN_S at the earliest.  The fence of the host,
    such as the partition bench.slice, stays as the host sets it.  An A/B
    takes its cores in the same order.

    The rounds of one bench hold one claim, so the record of a round puts a
    core out only of the next claim.  Between two rounds the command reads
    the steal time of the round on each core of the claim.  When the core of
    slot 0, the measuring thread, lost more than SHARE_OUT_PCT % of the wall
    time of the round, slot 0 moves to another core of the same L3 group, so
    each slot keeps its group, and a row whose consumer runs in another L3
    group keeps its meaning (reranked()).  A free core of the group takes
    slot 0 when one exists, and the core of the round leaves the claim.
    Else the held core of the group that lost the least in the round takes
    slot 0, and the two cores swap their slots.  The record of each round
    holds the order of its cores, and the record of the rounds holds the
    order of each round.  An A/B moves slot 0 in the same way between two
    pairs, from the steal time of the two runs of the last pair, and never
    between the two runs of one pair, so A and B of a pair share their cores.

Speed of a core
    The harness compares the control of a window with the best one of its
    process, so a process that was slow from its start to its end shows no
    slow window.  The command compares each run with the last runs of the
    same core too (assay.loop.core_times).  A note of the run tells when the
    core or its memory was slow for the whole run, and when the core has too
    few earlier runs for an answer.  The speeds stand in the database of the
    gate of this host (gate_work() of assay.loop.bench_rows).

Memory of a run
    On a host with more than one memory node, the kernel can give a run pages
    of the far node, and a read of them is slow.  So each run prefers the
    node of its cores, by the words of numactl after taskset, and the record
    names the policy (assay.loop.bench_nodes).  A bench that states its own
    placement keeps it.  A scale run has no policy, because its CPUs stand on
    each node.  A note tells when a run still held pages of a far node at its
    end.

Scale run
    The form --scale N runs a bench on N CPUs that the host does not reserve,
    for the rows of more threads than the reserved cores.  Those CPUs have no
    fence, so the runs hold a quiet window of the host (quiet_window() of
    assay.loop.heavy).  In the window no session of the gate and no lease of
    the slot pool runs, and the command also holds the lock of each reserved
    core, so no other bench measures beside it.
      1. The command builds each target before the window.
      2. It waits for a quiet window for at most --wait seconds.  While the
         gate runs, it holds nothing.
      3. It keeps new leases out for at most --drain seconds, until the leases
         that run end.
      4. It runs each target --runs times, for at most --limit seconds
         together.  With --rows, it runs the target for each of those rows
         alone, with the name of the row as the last argument.  Each row then
         has a record of its own, and the limit costs only the last one.
    When a bound passes, the command stops with the reason.  The window ends
    with the command, also when a bench fails or a signal ends it.  So the
    other heavy jobs of the host wait for at most the drain and the limit.
    The command prints each line of a program when it comes.

    scale_order() of assay.loop.bench_scale gives the CPUs: one thread on each
    core before a second one, one L3 group after the other, and the group of
    cpu0 stays free.  This command runs on that group while a program runs, and
    the highest CPU of the group is the setup core of the run.  A
    bench reads its CPUs from its affinity (the spread of a run of
    bench/bench_harness.h), and its arguments give the counts of its rows.  The
    command prints the steal of the run, its worst CPU and the steal of each
    row.  The record holds the steal of each CPU.  A row above the bound of the
    steal carries a mark, and no row drops (the marks of
    assay.loop.bench_scale).  A run does not count when a foreign process used
    more than 1 % of one of its CPUs (the foreign time of that module).

Environment
    CRUCIBLE_BENCH_BUILD   The build directory of the bench preset, relative to the tree.  The default is build-bench
    CRUCIBLE_BENCH_PRESET  The preset that configures it.  The default is bench
    CRUCIBLE_BENCH_CORE    The core when the host reserves no CPU.  Not set: the bench runs with no pin
    CRUCIBLE_BENCH_SLICE   The slice of the partition when the host has more than one

Usage
    loop bench [--no-build] [--cores N] [--rounds N] [--shared] [--at-most S] [TARGET]... [-- ARG...]
                                                                    build and run each TARGET, or the default set, in
                                                                    rounds until each report has N clean copies
    loop bench --cores N [--shared] [--at-most S] --command -- WORD...
                                                                    run one command on a claim of N cores
    loop bench --scale N [--no-build] [--runs N] [--rows NAME,NAME...] [--wait S] [--drain S] [--limit S] TARGET...
        [-- ARG...]
                                                                    run each TARGET on N CPUs that the host does not
                                                                    reserve, in a quiet window (the scale run)
    loop bench --scale N [--runs N] [--wait S] [--drain S] [--limit S] --command -- WORD...
                                                                    run one command in the same way
    loop bench --list                                               print the bench targets of the build directory
    loop bench --compare RUN_A RUN_B                                compare two records, and refuse a run that is not
                                                                    valid (assay.loop.bench_compare)
    loop bench --ab --a PATH --b PATH [--pairs N] [--cores N] [--shared] [--at-most S] TARGET
                                                                    run an A/B of two builds on one claim of cores
                                                                    (assay.loop.bench_compare)
    guard selftest loop.bench

    With --shared, other claims with --shared can use the other cores of the
    L3 groups of the claim, so it waits less, and no number of its runs is of
    record (assay.loop.bench_groups).  With --at-most, each claim holds its
    cores for at most S seconds, and with at most 180 it also starts while a
    landing books the cores.  Each ARG after -- goes to each bench.  The
    default set is the hot-path latency set: bench_trace_ring,
    bench_swiss_table, bench_philox and bench_pool_allocator.  With no --cores, each bench gets the count of its
    definition CORES_DEFINE, and a command gets one core.  With no --rounds,
    each report needs ROUNDS clean copies.  An A/B needs N clean pairs of
    each report, ROUNDS by default.

Exit 0 when each bench passed, or the exit status of the first bench that failed.  Exit 1 when a step failed or the
rounds of a bench refused a report, and 2 on a usage error or a failed self-test.
"""

from __future__ import annotations

import calendar
import collections
import contextlib
import dataclasses
import fcntl
import functools
import hashlib
import io
import math
import os
import shutil
import signal
import sys
import tempfile
import time
from collections.abc import Callable, Collection, Iterable, Iterator, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import NamedTuple

from assay.core import cache, git, proc, x86level
from assay.core import configuration as build_config
from assay.core.paths import REPO_ROOT
from assay.loop import (
    bench_compare,
    bench_groups,
    bench_leftovers,
    bench_line,
    bench_nodes,
    bench_record,
    bench_rows,
    bench_scale,
    bench_windows,
    caps,
    core_times,
    database,
    heavy,
    machine,
)
from assay.loop import history as loop_history
from assay.loop.bench_groups import Share
from assay.readers import bench as bench_reader
from assay.readers import cmake as cmake_reader
from assay.setup import pins as cmake_pin

DEFAULT_BUILD = "build-bench"
DEFAULT_PRESET = "bench"
# The cache entry that tells if the build loads BPF programs (the capabilities).  cmake/CrucibleBpf.cmake writes it.
BPF_ENTRY = "CRUCIBLE_HAVE_BPF"
# The hot-path latency set.  bench_dispatch and bench_meta_log are not in it, because their builds drift.
DEFAULT_TARGETS = ("bench_trace_ring", "bench_swiss_table", "bench_philox", "bench_pool_allocator")
# The CPU directory of sysfs and the root of the cgroup v2 hierarchy (the reserved CPUs).
CPU_ROOT = Path("/sys/devices/system/cpu")
CGROUP_ROOT = Path("/sys/fs/cgroup")
# The values of cpuset.cpus.partition of a valid partition.  The kernel writes "root invalid (REASON)" for a partition
# that it refuses.
PARTITION_TYPES = frozenset({"root", "isolated"})
# The program that starts a command in a slice, by its full path.  sudo can give the command a different PATH.
SYSTEMD_RUN = "/usr/bin/systemd-run"
# The program that sets the variable of the order of the cores before taskset, by its full path, and the variable that
# holds the cores in the order of the claim (the cores of a run).
ENV_PROGRAM = "/usr/bin/env"
ORDER_VARIABLE = "CRUCIBLE_BENCH_CORE_ORDER"
# The variable that names the core on which a bench loads and frees its BPF programs (the cores of a run).
SETUP_VARIABLE = "CRUCIBLE_BENCH_SETUP_CORE"
# The directory of the lock file of each core of this host, relative to the work root of the user (the cores of a run).
CORE_LOCK_DIR = Path("hosts") / os.uname().nodename / "bench-cores"
# The reserved argument of include/fixy/os/Args.h that gives a bench the directory of the host profiles of the user,
# which each load of the host facts of the bench reads (host_profiles_of_run of bench/bench_harness.h), and the
# variables of that directory, as host_profiles_of of vessel/torch/crucible_native.py reads them.
HOST_PROFILES_ARGUMENT = "--crucible-host-profile-directory="
HOST_PROFILES_VARIABLE = "CRUCIBLE_HOST_PROFILE_DIR"
CACHE_HOME_VARIABLE = "XDG_CACHE_HOME"
HOME_VARIABLE = "HOME"
# The most characters of the value of a directory variable, kDirectoryPathBytes of include/fixy/os/Args.h.
DIRECTORY_CHARACTERS = 1024
# The compile definition of a bench target that states the count of its cores, as NAME=COUNT (the cores of a run).
CORES_DEFINE = "CRUCIBLE_BENCH_CORES"
# The level of the cache whose groups of CPUs a claim keeps together, in the file level of a cache of sysfs.
SHARED_CACHE_LEVEL = "3"
# The time of the busy loop that probes a core, in seconds, and the share of that time that the core can lose, its
# wall time minus its thread CPU time, in percent.  The preemptions of the hypervisor take 0.02 % to 0.07 % of the time
# of a vCPU of luks-a, and a lost tick of 10 ms is 1 % of the probe (the cores of a run).
PROBE_S = 1.0
PROBE_LOST_PCT = 0.2
# The interval between two tries of the cores when another bench holds each one, in seconds.
WAIT_S = 2.0
# The statistics of the kernel with the steal column of each CPU (the steal time).
STAT_FILE = Path("/proc/stat")
# The index of the column steal in the line of a CPU of STAT_FILE, after the name of the CPU.
STEAL_COLUMN = 8
# The tool of the bench preset that reads the steal clock of the host for the cores of a claim
# (bench/steal_clock_read.cpp), and the time limit of one of its runs and of one wake of the cores, in seconds (the
# steal clock).  The clock gives the steal of each core in ns, and the guest does not delay it as it delays the ticks
# of STAT_FILE, so a run takes the clock when the tool reads it at both ends.
STEAL_TOOL = "steal_clock_read"
STEAL_TOOL_S = 30.0
# The sources that decide what STEAL_TOOL reads and prints.  Their digest names the copy of the host, which keeps the
# copies of the last KEPT_STEAL_TOOLS digests (keep_steal_tool()).
STEAL_TOOL_SOURCES = (
    "bench/steal_clock_read.cpp",
    "include/crucible/perf/StealClock.h",
    "include/crucible/perf/bpf/steal_clock.bpf.c",
    "src/perf/StealClock.cpp",
)
KEPT_STEAL_TOOLS = 4
# The program of wake_cores(): it moves its affinity to each core of its arguments in turn (the steal ticks).
WAKE_PROGRAM = "import os, sys\nfor core in sys.argv[1:]:\n    os.sched_setaffinity(0, {int(core)})\n"
# The record of the runs on each core, with their steal time and their wall time, in CORE_LOCK_DIR (the steal time).
STEAL_RECORD = "steal-record.txt"
# The runs of a core whose steal judges it, its last runs, and the least busy time over which its share is judged, in
# seconds (the steal time).  A run lasts about 10 s to 60 s, so 20 runs hold minutes of busy time.  A share of
# SHARE_OUT_PCT of BUSY_FLOOR_S is 100 ms, 10 ticks of the steal column, while a vCPU of luks-a loses a tick in about
# 10 % of its windows of 10 s.  So one tick in one short run does not put a core out.
CORE_RUNS = 20
BUSY_FLOOR_S = 100.0
# The share of the busy time of a core, in percent, above which the steal of its last runs puts it out of each claim, and the
# share at most which it is low.  The vCPUs of luks-a lose a p90 of 0.030 % of their time to steal (the steal time).
# The harness bounds the loss of a spinning thread by the same share (kSpinLostShareDivisor of HARNESS), and the
# self-test refuses two shares that differ.
SHARE_OUT_PCT = bench_record.CLAIM_SHARE_PCT
SHARE_LOW_PCT = 0.05
# The busy loop of the probe that brings back a core that the record keeps out, in seconds, and the least time between
# two such probes of one core, in seconds (the way back).  The loop can lose SHARE_OUT_PCT of its time, the share that
# puts a core out, so a core comes back when 2 s of busy loop lose at most 2 ms.  A core whose probe failed waits
# PROBE_AGAIN_S before its next probe, so a stolen core costs a claim 2 s at most once in 30 min.
RETURN_PROBE_S = 2.0
PROBE_AGAIN_S = 30 * 60
# The word after the wall time of a line of the record that a return probe wrote (the way back).
PROBE_WORD = "probe"
HARNESS = Path("bench") / "bench_harness.h"
SPIN_SHARE_LINE = "inline constexpr std::uint64_t kSpinLostShareDivisor = "
# The lines of the harness that give the clean windows that a judged report needs and the most loss of a clean
# window in ns, which CLEAN_WINDOWS and WINDOW_BOUND_US of assay.loop.bench_record state (the judgment).
CLEAN_WINDOWS_LINE = "inline constexpr std::size_t kCleanWindowsNeeded = "
WINDOW_BOUND_LINE = "inline constexpr std::uint64_t kWindowLostBoundNs = "
# The lines of the harness that bound a slow part of its control, which ADD_FACTOR and MEMORY_FACTOR of
# assay.loop.core_times state for a whole run (the speed of a core).
CONTROL_SHARE_LINE = "inline constexpr std::uint32_t kControlShareDivisor = "
CONTROL_MEMORY_LINE = "inline constexpr double kControlMemoryFactor = "
# The age of the oldest line that a write of the record keeps, in seconds, and the size of the record in bytes above
# which a write drops the older lines (the steal time).
RECORD_KEEP_S = 24 * 3600
RECORD_PRUNE_BYTES = 256 * 1024
# The type and the FOLDER property of a bench target in the code model of CMake.  The function crucible_bench() of
# bench/CMakeLists.txt sets the folder.
TARGET_TYPE = "EXECUTABLE"
# The target of the record of a run of the form --command (the record).
COMMAND_TARGET = "command"
BENCH_FOLDER = "crucible_bench"


class BenchError(Exception):
    """A step stops the command: a build directory that is not configured, a failed build or a missing binary."""


@dataclass(frozen=True, slots=True, order=True)
class CoreCount:
    """The count of the cores of one claim, at least one: one core for each thread of a bench (the cores of a run).

    Raises:
        BenchError: If the count is less than one
    """

    value: int

    def __post_init__(self) -> None:
        """Refuse a count of no core."""
        if self.value < 1:
            raise BenchError(f"a claim takes at least one core, and the count is {self.value}")


ONE_CORE = CoreCount(1)


@dataclass(frozen=True, slots=True)
class Request:
    """The command line: whether to build, whether to list, the targets and the arguments of each bench.

    cores is the count of --cores, or None for the count of each bench.  command holds the words of the form
    --command, and it is empty for the form of the targets.  rounds is the count of the clean copies that each report
    of a bench needs, ROUNDS of assay.loop.bench_record or the count of --rounds (the record).  share is Share.SHARED
    for --shared (assay.loop.bench_groups).  at_most_s is the time of --at-most, or None for a claim with no limit.
    """

    should_build: bool
    should_list: bool
    targets: tuple[str, ...]
    bench_args: tuple[str, ...]
    cores: CoreCount | None = None
    command: tuple[str, ...] = ()
    rounds: int = bench_record.ROUNDS
    share: Share = Share.ALONE
    at_most_s: float | None = None


@dataclass(frozen=True, slots=True)
class Settings:
    """The values of the environment: the build directory relative to the tree, the preset, the core and the slice.

    An empty core or slice is a variable that is not set.
    """

    build: str
    preset: str
    core: str = ""
    slice_name: str = ""

    @classmethod
    def from_environment(cls) -> Settings:
        """Read the settings from the environment, with the default of each variable that is not set."""
        return cls(
            os.environ.get("CRUCIBLE_BENCH_BUILD", DEFAULT_BUILD),
            os.environ.get("CRUCIBLE_BENCH_PRESET", DEFAULT_PRESET),
            os.environ.get("CRUCIBLE_BENCH_CORE", ""),
            os.environ.get("CRUCIBLE_BENCH_SLICE", ""),
        )


@dataclass(frozen=True, slots=True)
class Reserved:
    """The CPUs that the host reserves, the source of the reservation and the slice of a partition (the reserved CPUs).

    source is "isolated", "partition" or "" when the host reserves no CPU.  slice_name is empty unless the source is a
    partition.
    """

    cpus: tuple[int, ...] = ()
    source: str = ""
    slice_name: str = ""


class HeldClaim:
    """The locks of the cores of one claim, and what a change of its cores between two rounds reads (reranked()).

    The claim owns the descriptor of the lock of each of its cores, and close() frees each lock at the end of the
    claim.  take() locks a free core and runs its probe, and release() frees the lock of a core that leaves the claim.
    reserved holds the reserved cores of the host, record the record of the steal time, and clock the time of now in
    seconds since the epoch.  setup is the setup core of the run, or None, and the claim holds its shared lock beside
    the locks of its cores (take_setup()).  share tells whether the claim is alone in its L3 groups, and then locks
    holds each core of them, also the idle ones (assay.loop.bench_groups).  until is the time of clock at which the claim
    ends, or None for a claim with no limit (limit()).
    """

    __slots__ = (
        "clock",
        "cpu_root",
        "directory",
        "locks",
        "probed",
        "record",
        "reserved",
        "setup",
        "share",
        "stat_file",
        "taskset",
        "until",
    )

    def __init__(
        self,
        directory: Path,
        record: Path,
        roots: Roots,
        probed: Probed,
        clock: Callable[[], float],
        reserved: tuple[int, ...],
        taskset: str,
        share: Share,
    ) -> None:
        """Hold a claim with no lock yet."""
        self.directory = directory
        self.record = record
        self.cpu_root = roots.cpu_root
        self.stat_file = roots.stat_file
        self.probed = probed
        self.clock = clock
        self.reserved = reserved
        self.taskset = taskset
        self.share = share
        self.setup: int | None = None
        self.locks: dict[int, int] = {}
        self.until: float | None = None

    def limit(self, at_most_s: float | None) -> None:
        """Let the claim hold its cores for at most `at_most_s` seconds from now, or with no limit for None."""
        self.until = None if at_most_s is None else self.clock() + at_most_s

    def left_s(self) -> float:
        """Return the seconds for which the claim can hold its cores from now, which are infinite with no limit.

        Raises:
            BenchError: If that time is over
        """
        if self.until is None:
            return math.inf
        left = self.until - self.clock()
        if left <= 0:
            raise BenchError("the claim held its cores for the time of --at-most, so no more program starts on it")
        return left

    def hold(self, core: int, descriptor: int) -> None:
        """Keep the descriptor of the lock of a core that the claim took."""
        self.locks[core] = descriptor

    def take_setup(self, order: tuple[int, ...], load: dict[int, CoreLoad]) -> None:
        """Take the setup core of a claim on the cores of order, or none when no other reserved core is free of a claim
        (the cores of a run).

        The last core in the order of a claim comes first (rank_of()).  Of cores that only their numbers order, a core of
        the L3 group of slot 0 comes first, then the higher number.  The lock is shared, so the runs of several claims
        can hold one setup core, and a claim, which takes exclusive locks, cannot take it.

        A claim that is alone takes the role from its idle cores, in the same order, because a lock in another L3
        group would keep the next claim out of it.  When such a claim uses each core of its groups, the core of its
        last slot takes the role, so slot 0 keeps its first rows.  Complexity: linear in the reserved cores.
        """
        group = set(shared_cache_of(order[0], self.cpu_root))
        others = (core for core in self.reserved if core not in order)
        boot = boot_steals(self.reserved, self.stat_file)
        ranked = sorted(others, key=lambda core: (rank_of(core, load, boot)[:-1], core in group, core), reverse=True)
        if self.share is Share.ALONE:
            last = order[-1] if len(order) > 1 else None
            self.setup = next((core for core in ranked if core in self.locks), last)
            return
        for core in ranked:
            descriptor = try_lock(self.directory, core, fcntl.LOCK_SH)
            if descriptor is not None:
                self.setup = core
                self.hold(core, descriptor)
                return

    def take(self, core: int) -> bool:
        """Lock a free core with no wait and run its probe, and tell whether the claim now holds it (the cores of a
        run).

        A core that another holder locks, with a process of a killed run, or whose probe lost more than
        probe_bound_ns(), is not taken, and the claim frees the lock that it took for the probe.  A claim that is alone
        already holds the lock of each idle core of its groups, so it only looks at the core.  The setup core stays.
        """
        if core == self.setup:
            return False
        if core in self.locks:
            return not self.probed.has_leftover(core) and not self.probed.has_lost(core)
        descriptor = try_lock(self.directory, core)
        if descriptor is None:
            return False
        if self.probed.has_leftover(core) or self.probed.has_lost(core):
            os.close(descriptor)
            return False
        self.hold(core, descriptor)
        return True

    def release(self, core: int) -> None:
        """Give up a core that leaves the slots of the claim: free its lock, or keep it as an idle core of a claim that
        is alone."""
        if self.share is Share.SHARED:
            os.close(self.locks.pop(core))

    def close(self) -> None:
        """Free the lock of each core that the claim holds."""
        for descriptor in self.locks.values():
            os.close(descriptor)
        self.locks.clear()

    def write_holder(self, words: str) -> None:
        """Write what the claim runs into the file of each lock that it holds alone (what ran beside a run of
        assay.loop.bench_groups).  The file of a shared setup core belongs to several claims, so it gets no text."""
        held = [core for core in self.locks if self.share is Share.ALONE or core != self.setup]
        for core in held:
            bench_groups.write_holder(self.locks[core], bench_groups.holder_text(held, self.share, words))


@dataclass(frozen=True, slots=True)
class Placement:
    """Where a bench runs: the cores of the claim, the reservation that holds them, and the words before the program.

    cores is empty when the bench runs with no pin, and else sorted.  prefix holds the words that start the program on
    the cores.  record is the record of the runs with steal time of the claim, or None for a placement of no claim (the
    steal time).  order holds the cores in the order of the claim, the quietest core first, and prefix gives it to the
    program in ORDER_VARIABLE (the cores of a run).  setup is the core on which the program loads and frees its BPF
    programs, which prefix gives it in SETUP_VARIABLE, or None.  claim holds the locks of the cores of a claim, which a
    change of the cores between two rounds takes and frees, or None for a placement of no claim (reranked()).  share
    tells who can use the other cores of the L3 groups of the run, or None for a run on no reserved core
    (assay.loop.bench_groups).  near is the policy that keeps the memory of the run on the node of its cores, which
    prefix gives the program, or None for a run with no policy (assay.loop.bench_nodes).
    """

    cores: tuple[int, ...]
    reserved: Reserved
    prefix: tuple[str, ...]
    record: Path | None = None
    order: tuple[int, ...] = ()
    setup: int | None = None
    claim: HeldClaim | None = dataclasses.field(default=None, compare=False)
    share: Share | None = None
    near: bench_nodes.NearMemory | None = None

    @property
    def memory(self) -> str:
        """Return the name of the memory policy of the run, for its record and for the settings of its speed."""
        return bench_nodes.NO_POLICY if self.near is None else self.near.policy

    def for_program(self, program: Path) -> Placement:
        """Return the placement with the memory policy of a program (near_for() of assay.loop.bench_nodes)."""
        near = bench_nodes.near_for(self.near, program)
        if near is None or self.near is None or near == self.near:
            return self
        # The words of the policy are the last ones of the prefix (placement_on()).
        return dataclasses.replace(self, prefix=(*self.prefix[: -len(self.near.words)], *near.words), near=near)

    def command(self, words: tuple[str, ...]) -> tuple[str, ...]:
        """Return the words that run a program and its arguments on the cores of the placement."""
        return (*self.prefix, *words)

    def listed(self) -> str:
        """Return the cores as a CPU list of the kernel, or "not pinned" for a placement with no pin."""
        return format_cpu_list(self.cores) or "not pinned"

    def facts(self) -> tuple[tuple[str, str], ...]:
        """Return the facts of the placement for a sample of the evidence store: the cores, the reservation and the
        memory policy."""
        return (
            ("cores", format_cpu_list(self.cores) or "none"),
            ("reserved", self.reserved.source or "no"),
            ("slice", self.reserved.slice_name or "none"),
            ("memory", self.memory),
        )


def log(text: str) -> None:
    """Print one step in bold cyan."""
    print(f"\033[1;36m» {text}\033[0m", flush=True)


def warn(text: str) -> None:
    """Print one warning in bold yellow on standard error."""
    print(f"\033[1;33m! {text}\033[0m", file=sys.stderr, flush=True)


def parse_core_count(text: str) -> CoreCount:
    """Read the count of --cores or of the definition CORES_DEFINE.

    Raises:
        BenchError: If the text is not a decimal number of at least one
    """
    if not text.isdigit():
        raise BenchError(f"the count of cores {text!r} is not a decimal number")
    return CoreCount(int(text))


def parse_seconds(text: str) -> float:
    """Read the time of --at-most.

    Raises:
        BenchError: If the text is not a decimal number of at least one
    """
    if not text.isdigit() or int(text) < 1:
        raise BenchError(f"the seconds of --at-most {text!r} are not a decimal number of at least one")
    return float(text)


def parse(argv: list[str]) -> Request:
    """Read the command line.

    Raises:
        BenchError: If an option is unknown, if --cores or --rounds has no count, or if --command has a target, no
            word or --rounds
    """
    should_build, should_list, is_command, share = True, False, False, Share.ALONE
    cores: CoreCount | None = None
    rounds: int | None = None
    at_most_s: float | None = None
    targets: list[str] = []
    bench_args: tuple[str, ...] = ()
    words = iter(enumerate(argv))
    for index, word in words:
        if word == "--":
            bench_args = tuple(argv[index + 1 :])
            break
        if word == "--no-build":
            should_build = False
        elif word == "--list":
            should_list = True
        elif word == "--command":
            is_command = True
        elif word == "--shared":
            share = Share.SHARED
        elif word == "--cores":
            _, count = next(words, (index, ""))
            cores = parse_core_count(count)
        elif word == "--at-most":
            _, seconds = next(words, (index, ""))
            at_most_s = parse_seconds(seconds)
        elif word == "--rounds":
            _, count = next(words, (index, ""))
            if not count.isdigit() or int(count) < 1:
                raise BenchError(f"the count of --rounds {count!r} is not a decimal number of at least one")
            rounds = int(count)
        elif word.startswith("-"):
            raise BenchError(f"unknown option: {word}")
        else:
            targets.append(word)
    if not is_command:
        return Request(
            should_build,
            should_list,
            tuple(targets) or DEFAULT_TARGETS,
            bench_args,
            cores,
            rounds=rounds or bench_record.ROUNDS,
            share=share,
            at_most_s=at_most_s,
        )
    if targets or not bench_args or rounds is not None:
        raise BenchError(
            "--command takes no target and no --rounds, and it runs the words after -- one time: loop bench --command "
            "-- WORD..."
        )
    return Request(False, should_list, (), (), cores, bench_args, share=share, at_most_s=at_most_s)


def bench_targets(model: cmake_reader.CodeModel) -> tuple[str, ...]:
    """Return each executable target of the code model of a build with the FOLDER property BENCH_FOLDER.

    `loop pgo` reads its benches with this function too.  Complexity: linear in the number of targets.

    Returns:
        The targets, sorted and each one time
    """
    names = {
        target.name for target in model.targets if target.type_name == TARGET_TYPE and target.folder == BENCH_FOLDER
    }
    return tuple(sorted(names))


def parse_cpu_list(text: str) -> tuple[int, ...]:
    """Read a CPU list of the kernel, such as "0-3,8,10-11", as the sorted CPUs.  An empty text gives no CPU.

    Complexity: linear in the number of CPUs of the list.

    Raises:
        BenchError: If an item is not a CPU number or a range of two CPU numbers, or if a range ends before it starts
    """
    cpus: set[int] = set()
    for item in text.strip().split(","):
        if not item:
            continue
        low_text, _, high_text = item.partition("-")
        if not low_text.isdigit() or (high_text and not high_text.isdigit()):
            raise BenchError(f"the CPU list {text.strip()!r} holds the item {item!r}, which is not a CPU or a range")
        low = int(low_text)
        high = int(high_text) if high_text else low
        if high < low:
            raise BenchError(
                f"the CPU list {text.strip()!r} holds the range {item!r}, and its end is less than its start"
            )
        cpus.update(range(low, high + 1))
    return tuple(sorted(cpus))


def format_cpu_list(cpus: tuple[int, ...]) -> str:
    """Write sorted CPUs as a CPU list of the kernel: each run of consecutive CPUs as "low-high", joined by commas.

    The inverse of parse_cpu_list().  Complexity: linear in the number of CPUs.
    """
    runs: list[str] = []
    index = 0
    while index < len(cpus):
        end = index
        while end + 1 < len(cpus) and cpus[end + 1] == cpus[end] + 1:
            end += 1
        runs.append(str(cpus[index]) if end == index else f"{cpus[index]}-{cpus[end]}")
        index = end + 1
    return ",".join(runs)


def read_text(path: Path) -> str:
    """Return the text of a sysfs or cgroupfs file, or an empty text when the file cannot be read."""
    try:
        return path.read_text(encoding="ascii")
    except OSError:
        return ""


def read_reserved(slice_name: str = "", cpu_root: Path = CPU_ROOT, cgroup_root: Path = CGROUP_ROOT) -> Reserved:
    """Return the reserved CPUs of the host (the reserved CPUs).

    Args:
        slice_name: The slice of the partition when the host has more than one, or empty
        cpu_root: The CPU directory of sysfs
        cgroup_root: The root of the cgroup v2 hierarchy

    Complexity: linear in the number of cgroups of the first two levels below the root.

    Raises:
        BenchError: If the host has two partitions and slice_name names none of them
    """
    isolated = parse_cpu_list(read_text(cpu_root / "isolated"))
    partitions: dict[str, tuple[int, ...]] = {}
    for depth in ("*", "*/*"):
        for marker in sorted(cgroup_root.glob(f"{depth}/cpuset.cpus.partition")):
            if read_text(marker).strip() not in PARTITION_TYPES:
                continue
            cpus = parse_cpu_list(
                read_text(marker.parent / "cpuset.cpus.exclusive.effective")
                or read_text(marker.parent / "cpuset.cpus.effective")
            )
            if cpus:
                partitions[marker.parent.name] = cpus
    if slice_name:
        if slice_name not in partitions:
            raise BenchError(
                f"CRUCIBLE_BENCH_SLICE names {slice_name}, and the partitions of the host are "
                f"{sorted(partitions) or 'none'}"
            )
        name, cpus = slice_name, partitions[slice_name]
    elif len(partitions) > 1:
        raise BenchError(
            f"the host has the partitions {sorted(partitions)}.  Set CRUCIBLE_BENCH_SLICE to the slice of the benches"
        )
    elif partitions:
        ((name, cpus),) = partitions.items()
    elif isolated:
        return Reserved(isolated, "isolated")
    else:
        return Reserved()
    if isolated and isolated != cpus:
        warn(
            f"the isolated cpus {list(isolated)} and the cpus {list(cpus)} of the partition {name} differ: the benches "
            "run in the partition"
        )
    return Reserved(cpus, "partition", name)


def cores_of(reserved: Reserved, cpu_root: Path = CPU_ROOT) -> tuple[int, ...]:
    """Return the lowest CPU of each SMT group that holds only reserved CPUs, in the order of their numbers.

    When sysfs gives no SMT group for a CPU, the CPU is a group of one CPU.  Complexity: linear in the number of
    reserved CPUs, times one sysfs read each.
    """
    reserved_set = frozenset(reserved.cpus)
    cores: list[int] = []
    for cpu in reserved.cpus:
        group_text = read_text(cpu_root / f"cpu{cpu}" / "topology" / "thread_siblings_list")
        group = parse_cpu_list(group_text) if group_text.strip() else (cpu,)
        if reserved_set.issuperset(group) and cpu == min(group):
            cores.append(cpu)
    return tuple(cores)


def cores_of_target(target: cmake_reader.Target) -> CoreCount:
    """Return the count of the cores of a bench target: the count of its definition CORES_DEFINE, or one core.

    Raises:
        BenchError: If the definition gives no count of at least one
    """
    prefix = f"{CORES_DEFINE}="
    for define in target.defines:
        if define.startswith(prefix):
            try:
                return parse_core_count(define.removeprefix(prefix))
            except BenchError as problem:
                raise BenchError(f"the bench {target.name} has the definition {define!r}: {problem}") from None
    return ONE_CORE


def shared_cache_of(cpu: int, cpu_root: Path = CPU_ROOT) -> tuple[int, ...]:
    """Return the CPUs that share the cache of level SHARED_CACHE_LEVEL with a CPU, or none when sysfs gives no such cache.

    Complexity: linear in the caches of the CPU, times one sysfs read each.
    """
    for index in sorted((cpu_root / f"cpu{cpu}" / "cache").glob("index*")):
        if read_text(index / "level").strip() == SHARED_CACHE_LEVEL:
            return parse_cpu_list(read_text(index / "shared_cpu_list"))
    return ()


def cache_groups(cores: tuple[int, ...], cpu_root: Path = CPU_ROOT) -> tuple[tuple[int, ...], ...]:
    """Return the cores in groups that share one L3 cache, each group sorted, in the order of their first cores.

    When sysfs gives no L3 cache for any core, the cores are one group.  Else a core with no L3 cache is a group of
    its own (the cores of a run).  Complexity: linear in the cores, times the sysfs reads of one core.
    """
    core_set = frozenset(cores)
    shared = {core: shared_cache_of(core, cpu_root) for core in cores}
    if not any(shared.values()):
        return (tuple(sorted(cores)),) if cores else ()
    groups: dict[int, tuple[int, ...]] = {}
    for core in cores:
        group = tuple(sorted(core_set.intersection(shared[core]) | {core}))
        groups[group[0]] = group
    return tuple(groups[first] for first in sorted(groups))


def ranked_groups(
    groups: tuple[tuple[int, ...], ...], load: Mapping[int, CoreLoad], boot: Mapping[int, int]
) -> tuple[tuple[int, ...], ...]:
    """Return the groups in the order of a claim, and the cores of each group in that order (the order of the cores).

    The cores of a group stand in the order of rank_of().  The groups stand in the order of the sums over their cores,
    with the same parts: the cores with a raised share, the steal since the boot, the ranks and the shares.  The group
    of the lower first core comes first when all sums are equal.  Complexity: O(n log n) in the cores.
    """
    ordered = [tuple(sorted(group, key=lambda core: rank_of(core, load, boot))) for group in groups]

    def group_key(group: tuple[int, ...]) -> tuple[int, int, int, float, int]:
        keys = [rank_of(core, load, boot) for core in group]
        return (
            sum(key.is_raised for key in keys),
            sum(key.boot for key in keys),
            sum(key.rank for key in keys),
            sum(key.share for key in keys),
            min(group),
        )

    return tuple(sorted(ordered, key=group_key))


def placement_on(
    cores: tuple[int, ...],
    reserved: Reserved,
    taskset: str,
    setup: int | None = None,
    near: bench_nodes.NearMemory | None = None,
) -> Placement:
    """Return the placement of each bench on cores of the reserved CPUs, in the slice of a partition.

    cores holds the cores in the order of the claim, and setup the setup core of the run, or None.  The words of the
    placement set ORDER_VARIABLE to that order, and SETUP_VARIABLE to a setup core, before taskset (the cores of a
    run).  near is the policy that keeps the memory of the run on the node of its cores, or None for a run with no
    policy.  Its words come after taskset, so nothing between them and the program takes memory.
    """
    held = tuple(sorted(cores))
    ordered = ",".join(str(core) for core in cores)
    named = () if setup is None else (f"{SETUP_VARIABLE}={setup}",)
    policy = () if near is None else near.words
    pin = (ENV_PROGRAM, f"{ORDER_VARIABLE}={ordered}", *named, taskset, "-c", format_cpu_list(held), *policy)
    if reserved.source != "partition":
        return Placement(held, reserved, pin, order=cores, setup=setup, near=near)
    scope = (
        "sudo",
        "-n",
        "--preserve-env",
        SYSTEMD_RUN,
        "--quiet",
        "--scope",
        f"--slice={reserved.slice_name}",
        f"--uid={os.getuid()}",
        f"--gid={os.getgid()}",
        "--",
    )
    return Placement(held, reserved, (*scope, *pin), order=cores, setup=setup, near=near)


def read_steal_ticks(core: int, stat_file: Path = STAT_FILE) -> int | None:
    """Return the steal column of the line of a CPU of the kernel statistics, or None when the file has no such line.

    Complexity: linear in the number of lines of the file (the steal time).
    """
    label = f"cpu{core}"
    for line in read_text(stat_file).splitlines():
        words = line.split()
        if words and words[0] == label and len(words) > STEAL_COLUMN and words[STEAL_COLUMN].isdigit():
            return int(words[STEAL_COLUMN])
    return None


def read_steals(cores: tuple[int, ...], stat_file: Path = STAT_FILE) -> dict[int, int | None]:
    """Return the steal ticks of each core, or None for a core with no line in the statistics (the steal time).

    Complexity: linear in the cores, times the lines of the file.
    """
    return {core: read_steal_ticks(core, stat_file) for core in cores}


def tick_ms() -> float:
    """Return the length of one tick of the kernel statistics in milliseconds."""
    return 1000.0 / os.sysconf("SC_CLK_TCK")


def stolen_ms_of(before: dict[int, int | None], after: dict[int, int | None]) -> dict[int, float]:
    """Return the steal time of each core with a reading before and after a run, in milliseconds (the steal time)."""
    stolen: dict[int, float] = {}
    for core, first in before.items():
        last = after.get(core)
        if first is not None and last is not None:
            stolen[core] = (last - first) * tick_ms()
    return stolen


@dataclass(frozen=True, slots=True)
class StealClockTool:
    """The tool STEAL_TOOL of a build of the bench preset, and the words that run it, through the launcher of the
    capabilities when the launcher is ready (the steal clock)."""

    words: tuple[str, ...]

    def read(self, cores: tuple[int, ...]) -> dict[int, float] | None:
        """Return the steal clock of each core in ms, or None when the tool does not run or gives no whole read of
        each core (the steal clock).  The tool runs outside the claim and gets the cores in ORDER_VARIABLE."""
        if not cores:
            return None
        environment = {**proc.environment(), ORDER_VARIABLE: ",".join(str(core) for core in cores)}
        done = proc.run(
            proc.Command(
                list(self.words),
                timeout_s=STEAL_TOOL_S,
                env=environment,
                stdout=proc.Output.CAPTURE,
                stderr=proc.Output.DISCARD,
            )
        )
        return clock_of_lines(done.out, cores) if done.exit == 0 else None


def clock_of_lines(text: str, cores: tuple[int, ...]) -> dict[int, float] | None:
    """Return the steal clock of each core in ms from the lines of STEAL_TOOL, such as "cpu224 177394525123", or None
    when a core of `cores` has no line with a number: a read that was not whole, a CPU that the kernel lacks, or a line
    that does not read (the steal clock).  Complexity: linear in the lines."""
    found: dict[int, float] = {}
    for line in text.splitlines():
        words = line.split()
        if len(words) == 2 and words[0].startswith("cpu") and words[0][3:].isdigit() and words[1].isdigit():
            found[int(words[0][3:])] = int(words[1]) / 1e6
    return found if all(core in found for core in cores) else None


def kept_steal_tool(root: Path, lock_dir: Path) -> Path | None:
    """Return the path of the copy of STEAL_TOOL that the host keeps for the sources of a tree, or None for a tree that
    lacks one of them (the steal clock).  The copy does not have to exist.

    Complexity: linear in the bytes of the sources.
    """
    digest = hashlib.sha256()
    for name in STEAL_TOOL_SOURCES:
        try:
            content = (root / name).read_bytes()
        except OSError:
            return None
        digest.update(f"{name} {len(content)}\n".encode())
        digest.update(content)
    return lock_dir / f"{STEAL_TOOL}-{digest.hexdigest()[:16]}"


def keep_steal_tool(root: Path, tool: Path, lock_dir: Path) -> None:
    """Copy a tool that a build of a tree gave into the directory of the locks of the host, when it has no such copy, and
    remove the oldest copies past KEPT_STEAL_TOOLS (the steal clock).

    A rename puts the copy in its place, so no run starts a part of it.  A copy that fails warns and stops no bench.
    """
    kept = kept_steal_tool(root, lock_dir)
    if kept is None or kept.exists():
        return
    own = kept.with_name(f".{kept.name}.{os.getpid()}")
    try:
        lock_dir.mkdir(parents=True, exist_ok=True)
        shutil.copy2(tool, own)
        os.replace(own, kept)
        copies = sorted(lock_dir.glob(f"{STEAL_TOOL}-*"), key=lambda path: path.stat().st_mtime, reverse=True)
        for old in [path for path in copies if path != kept][KEPT_STEAL_TOOLS - 1 :]:
            old.unlink(missing_ok=True)
    except OSError as problem:
        warn(f"the host keeps no copy of the tool {STEAL_TOOL} of the steal clock: {problem}")
    finally:
        own.unlink(missing_ok=True)


def steal_clock_of(
    root: Path, directories: tuple[Path, ...], lock_dir: Path | None = None, launcher: Path = caps.LAUNCHER
) -> StealClockTool | None:
    """Return the tool of the first build directory that holds it, else the copy of the host for the sources of the
    tree, or warn and return None when there is neither (the steal clock).

    The tool needs the capabilities of a BPF load, so it runs through the launcher when the launcher is ready.  A tool
    with no capabilities does not load the clock, and its read gives None, so the run takes the steal ticks.

    Args:
        root: The source tree, whose sources name the copy
        directories: The build directories of the bench preset
        lock_dir: The directory of the copies, or None for core_lock_dir()
        launcher: The launcher of the capabilities
    """
    kept = kept_steal_tool(root, lock_dir if lock_dir is not None else core_lock_dir())
    tools = [directory / "bench" / STEAL_TOOL for directory in directories]
    for tool in [*tools, *([kept] if kept is not None else [])]:
        if os.access(tool, os.X_OK):
            words = (str(tool),)
            return StealClockTool(
                tuple(caps.wrapped(words, launcher)) if not caps.launcher_problem(launcher) else words
            )
    warn(
        f"no build of {root} holds the tool {STEAL_TOOL} of the steal clock, and the host keeps no copy for its sources: "
        "the runs read the steal ticks.  One `loop bench TARGET` in a tree with the same sources builds and keeps it"
    )
    return None


def steal_of_run(
    before: dict[int, int | None],
    after: dict[int, int | None],
    clock_before: dict[int, float] | None,
    clock_after: dict[int, float] | None,
) -> tuple[dict[int, float], str]:
    """Return the steal of each core of one run in ms and its source: the steal clock when it read each core whole at
    both ends of the run, and else the steal ticks (the steal clock)."""
    if clock_before is not None and clock_after is not None:
        clocked = {
            core: max(clock_after[core] - start, 0.0) for core, start in clock_before.items() if core in clock_after
        }
        return clocked, bench_record.SOURCE_CLOCK
    return stolen_ms_of(before, after), bench_record.SOURCE_TICKS


def wake_cores(where: Placement) -> None:
    """Wake each core of the claim before the first read of the steal ticks of a run (the steal ticks).

    The guest adds the steal of an idle span of a core to its ticks at the first tick after the span, so the first
    tick of a run can hold steal of before the run.  One program in the placement of the claim moves its affinity to
    each core in turn, so each core leaves its idle span before the read.  The host has not shown this cure yet:
    three claims after idle spans of 90 s held no pending steal to move.  Only the ticks source takes this step, and
    the steal clock needs none.
    """
    if not where.cores:
        return
    words = (sys.executable, "-I", "-c", WAKE_PROGRAM, *(str(core) for core in where.cores))
    proc.run(
        proc.Command(
            list(where.command(words)),
            timeout_s=STEAL_TOOL_S,
            stdout=proc.Output.DISCARD,
            stderr=proc.Output.DISCARD,
        )
    )


def probe_lost(core: int, seconds: float = PROBE_S) -> int | None:
    """Run a busy loop on a core for the seconds, and return the time in ns that the loop lost: its wall time minus its
    thread CPU time.

    The kernel leaves stolen time and each wait on a run queue out of the thread CPU time, so the loss holds each
    preemption of the loop, at the resolution of the clocks and not of a tick.  The calling thread runs on the core for
    the probe, and then it runs on its CPUs of before.  Returns None when the thread cannot run on the core (the cores
    of a run).
    """
    previous = os.sched_getaffinity(0)
    try:
        os.sched_setaffinity(0, {core})
    except OSError:
        return None
    try:
        wall_start = time.monotonic_ns()
        cpu_start = time.thread_time_ns()
        end = wall_start + round(seconds * 1e9)
        while time.monotonic_ns() < end:
            pass
        lost_ns = (time.monotonic_ns() - wall_start) - (time.thread_time_ns() - cpu_start)
    finally:
        os.sched_setaffinity(0, previous)
    return max(lost_ns, 0)


def probe_bound_ns(seconds: float = PROBE_S) -> float:
    """Return the most time in ns that a probe of the seconds can lose on a core that a claim takes (the cores of a
    run)."""
    return seconds * 1e9 * PROBE_LOST_PCT / 100.0


# The program of a return probe: a busy loop of the nanoseconds of its first argument, which prints the time that the
# loop lost, its wall time minus its thread CPU time, in ns (the way back).
RETURN_PROBE_PROGRAM = (
    "import sys, time\n"
    "wall = time.monotonic_ns()\n"
    "cpu = time.thread_time_ns()\n"
    "end = wall + int(sys.argv[1])\n"
    "while time.monotonic_ns() < end:\n"
    "    pass\n"
    "print((time.monotonic_ns() - wall) - (time.thread_time_ns() - cpu))\n"
)


def placed_probe_lost(core: int, reserved: Reserved, taskset: str, seconds: float = RETURN_PROBE_S) -> int | None:
    """Run the busy loop of a return probe on one core of the reservation, and return the time in ns that it lost, or
    None when it does not run (the way back).

    The loop runs as a program with the placement of a bench on that one core (placement_on()), so on a host whose
    reserved cores are a partition it runs in the slice of the partition, where the command itself cannot run.
    """
    words = (sys.executable, "-I", "-c", RETURN_PROBE_PROGRAM, str(round(seconds * 1e9)))
    done = proc.run(
        proc.Command(
            list(placement_on((core,), reserved, taskset).command(words)),
            timeout_s=seconds + 30.0,
            stdout=proc.Output.CAPTURE,
            stderr=proc.Output.DISCARD,
        )
    )
    if done.exit != 0:
        return None
    try:
        return max(int(done.out.strip()), 0)
    except ValueError:
        return None


def core_lock_dir() -> Path:
    """Return the directory of the lock files of the cores of this host, one for each tree of the user, and of their
    line and their record (the cores of a run)."""
    return cache.work_root() / CORE_LOCK_DIR


def directory_of(value: str | None) -> str | None:
    """Return the checked path of the value of a directory variable, or None.

    The path is absolute, holds no ".." part, has at most DIRECTORY_CHARACTERS characters, and loses its trailing
    slashes, so "/" stays "/".  check_directory_path of include/fixy/os/Args.h refuses the same values.
    """
    if not value or not value.startswith("/") or len(value) > DIRECTORY_CHARACTERS:
        return None
    if ".." in value.split("/"):
        return None
    return value.rstrip("/") or "/"


def host_profiles_of(environment: Mapping[str, str]) -> str | None:
    """Return the directory of the host profiles of the user, or None (the host profiles of a bench).

    The directory is CRUCIBLE_HOST_PROFILE_DIR, else crucible/host-profiles under XDG_CACHE_HOME, else under
    HOME/.cache, as the vessel reads it.  The base computes no path of the cache of a user, so loop bench gives it.
    """
    named = directory_of(environment.get(HOST_PROFILES_VARIABLE))
    if named is not None:
        return named
    caches = directory_of(environment.get(CACHE_HOME_VARIABLE))
    if caches is not None:
        return os.path.join(caches, "crucible", "host-profiles")
    home = directory_of(environment.get(HOME_VARIABLE))
    if home is not None:
        return os.path.join(home, ".cache", "crucible", "host-profiles")
    return None


def host_profile_words(environment: Mapping[str, str]) -> tuple[str, ...]:
    """Return the reserved argument of the host profiles that loop bench puts at the end of each bench, or ()."""
    directory = host_profiles_of(environment)
    return () if directory is None else (HOST_PROFILES_ARGUMENT + directory,)


@dataclass(frozen=True, slots=True)
class CoreLoad:
    """The last runs of one core in the record: the sum of their steal time in ms, the sum of their wall time in s,
    their count, and the time of the last return probe of the core in seconds since the epoch, or None (the way
    back)."""

    stolen_ms: float
    wall_s: float
    runs: int = 0
    probed_at: float | None = None

    @property
    def share_pct(self) -> float:
        """Return the steal time of the runs as a share of their wall time, in percent, or 0 for no wall time."""
        return 100.0 * self.stolen_ms / (self.wall_s * 1000.0) if self.wall_s > 0 else 0.0

    @property
    def judged_pct(self) -> float:
        """Return the steal time of the runs as a share of the larger of their wall time and BUSY_FLOOR_S, in percent.

        A core with little busy time is judged as if it had BUSY_FLOOR_S of it, so a tick of steal in one short run
        does not put it out of the claims (excluded_cores()).
        """
        return 100.0 * self.stolen_ms / (max(self.wall_s, BUSY_FLOOR_S) * 1000.0)


# The ranks of a core in the order of a claim: a low share of steal in its last runs, no run in the record, and a
# share above the low bound (the steal time).
RANK_LOW = 0
RANK_UNKNOWN = 1
RANK_RAISED = 2


@dataclass(frozen=True, slots=True)
class RunLine:
    """One line of the record: the time of the run in seconds since the epoch, its core, its steal time in ms, its
    wall time in s, and for the line of a return probe the most time in ms that the probe could lose for its core to
    come back, or None for the line of a run (the way back)."""

    stamp: float
    core: int
    stolen_ms: float
    wall_s: float
    probe_bound_ms: float | None = None

    @property
    def is_probe(self) -> bool:
        """Tell if the line is of a return probe (the way back)."""
        return self.probe_bound_ms is not None

    @property
    def is_clean_probe(self) -> bool:
        """Tell if the line is of a return probe that lost at most the bound of its line (the way back)."""
        return self.probe_bound_ms is not None and self.stolen_ms <= self.probe_bound_ms


def return_bound_ms(wall_s: float) -> float:
    """Return the most time in ms that a return probe of wall_s seconds can lose for its core to come back: its share
    of SHARE_OUT_PCT (the way back)."""
    return wall_s * 1000.0 * SHARE_OUT_PCT / 100.0


def run_line_of(line: str) -> RunLine | None:
    """Return the run of one line of the record, such as "2026-12-19T01:00:00Z cpu228 40 ms 61.200 s", or of the line
    of a return probe, such as "2026-12-19T01:00:00Z cpu242 0.500 ms 2.000 s probe 2.000 ms", or None for a line that
    does not read (the steal time)."""
    words = line.split()
    is_probe = len(words) == 9 and words[6] == PROBE_WORD and words[8] == "ms"
    if len(words) != 6 and not is_probe:
        return None
    if not words[1].startswith("cpu") or not words[1][3:].isdigit():
        return None
    if words[3] != "ms" or words[5] != "s":
        return None
    try:
        stamp = float(calendar.timegm(time.strptime(words[0], "%Y-%m-%dT%H:%M:%SZ")))
        stolen_ms = float(words[2])
        wall_s = float(words[4])
        bound_ms = float(words[7]) if is_probe else None
    except ValueError:
        return None
    if stolen_ms < 0 or wall_s < 0 or (bound_ms is not None and bound_ms < 0):
        return None
    return RunLine(stamp, int(words[1][3:]), stolen_ms, wall_s, bound_ms)


def read_steal_load(record: Path, moment: float | None = None) -> dict[int, CoreLoad]:
    """Return the load of each core in its last CORE_RUNS runs of the record, of the last RECORD_KEEP_S seconds (the
    steal time).

    An idle vCPU in HLT accrues no steal, so a time with no run tells nothing of a core, and the last runs of a core
    stay its load however old they are, up to RECORD_KEEP_S.  A core with no run in that time has no load: its steal
    is not known.  The record holds its lines in the order of their writes, so the last lines of a core are its last
    runs.  A clean return probe starts the runs of its core again, with its own line as the first run, so a core that
    came back keeps no steal of before (the way back).  A failed return probe counts as a run.  A line that does not
    read, and a record that does not exist, count nothing.

    Args:
        record: The record file
        moment: The time of now in seconds since the epoch, or None for the clock

    Complexity: linear in the lines.
    """
    oldest = (time.time() if moment is None else moment) - RECORD_KEEP_S
    last: dict[int, collections.deque[RunLine]] = {}
    probed: dict[int, float] = {}
    for line in read_text(record).splitlines():
        found = run_line_of(line)
        if found is None or found.stamp < oldest:
            continue
        runs = last.setdefault(found.core, collections.deque(maxlen=CORE_RUNS))
        if found.is_probe:
            probed[found.core] = found.stamp
        if found.is_clean_probe:
            runs.clear()
        runs.append(found)
    return {
        core: CoreLoad(sum(run.stolen_ms for run in runs), sum(run.wall_s for run in runs), len(runs), probed.get(core))
        for core, runs in last.items()
    }


def excluded_cores(load: dict[int, CoreLoad]) -> dict[int, CoreLoad]:
    """Return the load of each core whose last runs lost more than SHARE_OUT_PCT % of their busy time to steal, judged
    over at least BUSY_FLOOR_S (CoreLoad.judged_pct, the steal time).

    A claim takes no such core, so the core runs no bench, and its last runs keep it out until they pass
    RECORD_KEEP_S.  A host that stole from a core ends nothing of its record: a delete of the record clears it.
    """
    return {core: found for core, found in sorted(load.items()) if found.judged_pct > SHARE_OUT_PCT}


def boot_steals(cores: Iterable[int], stat_file: Path = STAT_FILE) -> dict[int, int]:
    """Return the ticks of steal of each core since the boot of the guest, and 0 for a core with no line (the order of
    the cores).

    Complexity: linear in the lines of the file, plus linear in the cores.
    """
    found: dict[int, int] = {}
    for line in read_text(stat_file).splitlines():
        words = line.split()
        if len(words) > STEAL_COLUMN and words[0].startswith("cpu") and words[0][3:].isdigit():
            found[int(words[0][3:])] = int(words[STEAL_COLUMN]) if words[STEAL_COLUMN].isdigit() else 0
    return {core: found.get(core, 0) for core in cores}


class CoreRank(NamedTuple):
    """The key of a core in the order of a claim, the best core first (the order of the cores).

    `is_raised` is True for a share of steal above SHARE_LOW_PCT in the last runs of the core, `boot` holds its ticks
    of steal since the boot, `rank` is RANK_LOW, RANK_UNKNOWN or RANK_RAISED, and `share` is the share of steal in its
    last runs, in percent.
    """

    is_raised: bool
    boot: int
    rank: int
    share: float
    core: int


def rank_of(core: int, load: Mapping[int, CoreLoad], boot: Mapping[int, int]) -> CoreRank:
    """Return the key of a core from its last runs and from its steal since the boot (the order of the cores)."""
    found = load.get(core)
    ticks = boot.get(core, 0)
    if found is None or found.wall_s <= 0:
        return CoreRank(False, ticks, RANK_UNKNOWN, 0.0, core)
    share = found.share_pct
    is_raised = share > SHARE_LOW_PCT
    return CoreRank(is_raised, ticks, RANK_RAISED if is_raised else RANK_LOW, share, core)


def record_run(
    record: Path,
    core: int,
    stolen_ms: float,
    wall_s: float,
    moment: float | None = None,
    probe_bound_ms: float | None = None,
) -> None:
    """Add the line of one run on one core to the record, under an exclusive lock of flock(2) (the steal time).

    Each line holds the steal in ms with three decimals, so the steal of the steal clock keeps its microseconds.  The
    line of a return probe holds its lost time, then its length, PROBE_WORD and its bound in ms, so its verdict reads
    again from the line (the way back).  When the record grows past
    RECORD_PRUNE_BYTES, the write keeps only the lines of the last RECORD_KEEP_S seconds, under the same lock, so the
    record stays bounded.  Complexity: linear in the lines of the record for a write that prunes, and constant for the
    others.

    Args:
        record: The record file
        core: The core of the run
        stolen_ms: The steal time of the run on the core, or the lost time of a return probe, in milliseconds
        wall_s: The wall time of the run, in seconds
        moment: The time of the run in seconds since the epoch, or None for the time of now
        probe_bound_ms: The bound of a return probe in milliseconds, or None for the line of a run
    """
    now = time.time() if moment is None else moment
    stamp = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(now))
    record.parent.mkdir(parents=True, exist_ok=True)
    line = (
        f"{stamp} cpu{core} {stolen_ms:.3f} ms {wall_s:.3f} s\n"
        if probe_bound_ms is None
        else f"{stamp} cpu{core} {stolen_ms:.3f} ms {wall_s:.3f} s {PROBE_WORD} {probe_bound_ms:.3f} ms\n"
    )
    with open(record, "a+", encoding="ascii") as handle:
        fcntl.flock(handle, fcntl.LOCK_EX)
        handle.write(line)
        handle.flush()
        if handle.tell() <= RECORD_PRUNE_BYTES:
            return
        handle.seek(0)
        oldest = now - RECORD_KEEP_S
        kept = []
        for line in handle.read().splitlines(keepends=True):
            found = run_line_of(line)
            if found is not None and found.stamp >= oldest:
                kept.append(line)
        handle.seek(0)
        handle.truncate()
        handle.writelines(kept)


def note_runs(where: Placement, stolen: dict[int, float], wall_s: float) -> None:
    """Add the line of a run to the record of its claim for each core with a reading, also with no steal, and nothing
    for a placement of no claim (the steal time).  `stolen` gives the steal of each core in ms, from the steal clock or
    from the ticks (steal_of_run())."""
    if where.record is None:
        return
    for core, stolen_ms in stolen.items():
        record_run(where.record, core, stolen_ms, wall_s)


def try_lock(directory: Path, core: int, kind: int = fcntl.LOCK_EX) -> int | None:
    """Return the open descriptor of the lock file of a core with its lock of flock(2), or None when another holder
    keeps it from the caller.

    kind is LOCK_EX for a core of a claim, or LOCK_SH for a setup core.  The caller closes the descriptor with
    os.close, and the close frees the lock (the cores of a run).
    """
    descriptor = os.open(directory / f"cpu{core}.lock", os.O_RDWR | os.O_CREAT | os.O_APPEND | os.O_CLOEXEC, 0o644)
    try:
        fcntl.flock(descriptor, kind | fcntl.LOCK_NB)
    except BlockingIOError:
        os.close(descriptor)
        return None
    return descriptor


def no_leftovers(core: int) -> tuple[str, ...]:
    """Give no process for a core, for a claim on a host with no partition (the end of a run)."""
    return ()


class Probed:
    """The probes of one claim: the lost time of a busy loop on a core, whether the claim runs them, and the cores
    that each answer put in the set of the cores that lost too much or in the set of the clean cores.

    The claim probes each core at most one time, so a wait does not run the probe of a core again.  leftovers_of gives
    the processes of a killed run on a core (the end of a run).  They can end, so the claim reads them at each try, and
    it names each one time.
    """

    __slots__ = ("clean", "is_run", "leftovers_of", "lost", "lost_of", "met_leftover", "named")

    def __init__(
        self,
        lost_of: Callable[[int], int | None],
        is_run: bool,
        leftovers_of: Callable[[int], tuple[str, ...]] = no_leftovers,
    ) -> None:
        """Hold a probe with no answer yet."""
        self.lost_of = lost_of
        self.is_run = is_run
        self.leftovers_of = leftovers_of
        self.lost: set[int] = set()
        self.clean: set[int] = set()
        self.named: set[str] = set()
        # True when a try of the claim met a process of a killed run.  The claim clears it before each try.
        self.met_leftover = False

    def has_leftover(self, core: int) -> bool:
        """Tell whether a process of a killed run can run on a core that the claim locked, and warn one time for each
        such process (the end of a run)."""
        found = self.leftovers_of(core)
        self.met_leftover = self.met_leftover or bool(found)
        for process in found:
            if process not in self.named:
                self.named.add(process)
                warn(
                    f"{process} runs on cpu{core} with no lock: its `loop bench` ended with no stop.  This claim skips "
                    "the core until the process ends.  Stop it when nobody needs it"
                )
        return bool(found)

    def has_lost(self, core: int) -> bool:
        """Probe a core one time, warn when its loop lost more than probe_bound_ns(), and tell whether it did (the cores
        of a run)."""
        if not self.is_run or core in self.clean:
            return False
        if core in self.lost:
            return True
        lost_ns = self.lost_of(core)
        if lost_ns is None or lost_ns <= probe_bound_ns():
            self.clean.add(core)
            return False
        warn(
            f"cpu{core} lost {lost_ns / 1e6:.2f} ms of a busy loop of {PROBE_S:g} s, more than {PROBE_LOST_PCT:g} %: "
            "its host core runs other work, so this claim skips it"
        )
        self.lost.add(core)
        return True


@dataclass(frozen=True, slots=True)
class Taken:
    """The cores that one try of a claim took: `order` holds the cores of its slots, slot 0 first, and `locks` maps each
    core that it holds to the open descriptor of its lock, also an idle core of a claim that is alone."""

    order: tuple[int, ...]
    locks: dict[int, int]


def take_alone(
    pool: tuple[int, ...], fence: tuple[int, ...], count: CoreCount, directory: Path, probed: Probed
) -> Taken | None:
    """Lock each core of the L3 groups of a pool, and give the first count cores of the pool that can run a thread, or
    lock none and return None (the rule of assay.loop.bench_groups).

    None means that another holder has a core of the groups, that a process of a killed run can run on one, or that too
    few probes passed.  Complexity: linear in the groups, plus one probe of each core that the claim did not probe.

    Args:
        pool: The cores that the claim can use, in its order
        fence: Each reserved core of the groups of the pool
        count: The count of the cores of the claim
        directory: The directory of the locks
        probed: The probes of the claim
    """
    locks: dict[int, int] = {}
    order: list[int] = []
    for core in fence:
        descriptor = try_lock(directory, core)
        if descriptor is None:
            break
        locks[core] = descriptor
    if len(locks) == len(fence):
        # Each process of a killed run gets its line, so the claim looks at each core.
        left = [core for core in fence if probed.has_leftover(core)]
        for core in pool if not left else ():
            if len(order) < count.value and not probed.has_lost(core):
                order.append(core)
    if len(order) == count.value:
        return Taken(tuple(order), locks)
    for descriptor in locks.values():
        os.close(descriptor)
    return None


def take_cores(pool: tuple[int, ...], count: CoreCount, directory: Path, probed: Probed) -> Taken | None:
    """Lock count free cores of a pool, in the order of the pool, or lock none and return None (the cores of a run).

    A core that another holder locks is skipped.  A core with a process of a killed run, or whose probe lost more than
    probe_bound_ns(), is skipped, and its lock is freed.  When the pool has too few free cores, each lock of the try is
    freed, so a claim never holds a core while it waits.  Complexity: linear in the pool, plus one probe of each core
    that the claim did not probe.
    """
    held: dict[int, int] = {}
    for core in pool:
        if core in probed.lost:
            continue
        descriptor = try_lock(directory, core)
        if descriptor is None:
            continue
        if probed.has_leftover(core) or probed.has_lost(core):
            os.close(descriptor)
            continue
        held[core] = descriptor
        if len(held) == count.value:
            return Taken(tuple(held), held)
    for descriptor in held.values():
        os.close(descriptor)
    return None


def pools_of(
    groups: tuple[tuple[int, ...], ...], count: int, lost: Collection[int]
) -> tuple[tuple[tuple[int, ...], ...], bool]:
    """Return the pools in which a claim that shares its L3 groups tries its cores, and True when it spans the groups.

    A claim that fits in one group has one pool for each group with enough cores whose probes passed.  A larger claim
    has one pool: each group, one after another, the group of the most such cores first, and the groups of one count in
    their order.  So slot 0 and the slots after it share one L3 cache as far as one group allows, and a group of one
    core does not take slot 0 away from a group of eight.  No pool fits a claim larger than the cores whose probes
    passed (the cores of a run).
    """
    clean = tuple(tuple(core for core in group if core not in lost) for group in groups)
    fitting = tuple(group for group in clean if len(group) >= count)
    if fitting:
        return fitting, False
    largest_first = sorted(clean, key=len, reverse=True)
    spanned = tuple(core for group in largest_first for core in group)
    return ((spanned,) if len(spanned) >= count else ()), True


@dataclass(frozen=True, slots=True)
class Hooks:
    """The parts of a claim that a test replaces: the probe of a core, the wait between two tries, the clock, and the
    return probe.

    probe gives the lost time of a busy loop on a core in ns (probe_lost()).  clock gives the time of now in seconds
    since the epoch, for the age of the lines of the record of the steal time.  return_probe gives the lost time of
    the return probe of a core that the record keeps out, in ns, or None when it does not run (the way back).  None in
    its place is the probe of the host, placed_probe_lost() on the placement of the claim.
    """

    probe: Callable[[int], int | None] = probe_lost
    pause: Callable[[float], None] = time.sleep
    clock: Callable[[], float] = time.time
    return_probe: Callable[[int], int | None] | None = None


@dataclass(frozen=True, slots=True)
class Roots:
    """The directories that a claim reads and writes: the lock files, the CPUs of sysfs, the cgroup v2 hierarchy and the
    processes of the host, and the file of the kernel statistics with the steal of each CPU.

    lock_dir None is core_lock_dir().
    """

    lock_dir: Path | None = None
    cpu_root: Path = CPU_ROOT
    cgroup_root: Path = CGROUP_ROOT
    proc_root: Path = bench_leftovers.PROC_ROOT
    stat_file: Path = STAT_FILE


# The roots and the hooks of a claim on the host.
HOST_ROOTS = Roots()
HOST_HOOKS = Hooks()


def returned_cores(
    excluded: dict[int, CoreLoad],
    record: Path,
    directory: Path,
    probe: Callable[[int], int | None],
    now: float,
) -> frozenset[int]:
    """Run the return probe of each core that the record keeps out, and give the cores that come back (the way back).

    A core with a return probe in the last PROBE_AGAIN_S takes no probe, and it stays out.  A core that another holder
    locks takes no probe either.  The probe holds the lock of its core while it runs.  Each probe that runs adds its
    line to the record, so a clean probe starts the runs of its core again (read_steal_load()), and a failed one
    counts as a run.  A core comes back when its probe of RETURN_PROBE_S lost at most return_bound_ms() of it.
    Complexity: one probe of RETURN_PROBE_S for each excluded core with no recent probe.
    """
    bound_ms = return_bound_ms(RETURN_PROBE_S)
    back: set[int] = set()
    for core, found in excluded.items():
        if found.probed_at is not None and now - found.probed_at < PROBE_AGAIN_S:
            continue
        descriptor = try_lock(directory, core)
        if descriptor is None:
            continue
        try:
            lost_ns = probe(core)
        finally:
            os.close(descriptor)
        if lost_ns is None:
            warn(f"cpu{core}: its return probe did not run, so it stays out of the claims")
            continue
        lost_ms = lost_ns / 1e6
        record_run(record, core, lost_ms, RETURN_PROBE_S, now, probe_bound_ms=bound_ms)
        if lost_ms <= bound_ms:
            log(
                f"cpu{core} comes back to the claims: its return probe of {RETURN_PROBE_S:g} s lost {lost_ms:.3f} ms, "
                f"at most {bound_ms:g} ms"
            )
            back.add(core)
        else:
            warn(
                f"cpu{core} stays out of the claims: its return probe of {RETURN_PROBE_S:g} s lost {lost_ms:.3f} ms, "
                f"more than {bound_ms:g} ms"
            )
    return frozenset(back)


def wait_for_cores(
    groups: tuple[tuple[int, ...], ...],
    whole: tuple[tuple[int, ...], ...],
    asked: CoreCount | None,
    directory: Path,
    probed: Probed,
    hooks: Hooks,
    turn: bench_line.Turn,
    share: Share,
    is_short: bool = False,
) -> Taken:
    """Lock the cores of a claim out of the ranked groups, and wait while other benches hold too many of them (the cores
    of a run).

    The claim holds no core while it waits, and it has a place in the line of the waiting claims (assay.loop.bench_line).
    With no count, the claim takes each core whose probe passed.

    Args:
        groups: The cores that the claim can use, in groups that share one L3 cache, in the order of the claim
        whole: The same groups with each reserved core of the host
        asked: The count of the cores, or None for each core
        directory: The directory of the locks
        probed: The probes of the claim
        hooks: The wait and the clock
        turn: Whether the claim lets the oldest waiting claim go before it
        share: Whether the claim takes its groups alone (assay.loop.bench_groups)
        is_short: Whether the claim starts beside the booking of a landing (assay.loop.bench_line)

    Raises:
        BenchError: If too few cores pass their probes
    """
    cores = tuple(sorted(core for group in groups for core in group))
    pools_for = pools_of if share is Share.SHARED else bench_groups.alone_pools
    has_spanned = False
    said = ""
    with contextlib.closing(bench_line.Line(directory)) as line:
        while True:
            count = asked if asked is not None else CoreCount(max(1, len(cores) - len(probed.lost)))
            pools, is_spanned = pools_for(groups, count.value, probed.lost)
            if not pools:
                raise BenchError(
                    f"only {len(cores) - len(probed.lost)} of the reserved cores {format_cpu_list(cores)} lost at most "
                    f"{PROBE_LOST_PCT:g} % of their probes, and the claim takes {count.value}"
                )
            if is_spanned and not has_spanned:
                listed = "; ".join(format_cpu_list(tuple(sorted(group))) for group in groups)
                log(
                    f"a claim of {count.value} cores is larger than each group of cores that share one L3 cache "
                    f"({listed}): it spans the groups, and its threads share no L3 cache"
                )
                has_spanned = True
            lost_before = len(probed.lost)
            probed.met_leftover = False
            is_in_line = turn is bench_line.Turn.IN_LINE
            booking = bench_line.booking_of(directory) if is_in_line and not is_short else None
            before = line.claim_before(hooks.clock()) if is_in_line and booking is None else None
            for pool in pools if before is None and booking is None else ():
                if share is Share.SHARED:
                    taken = take_cores(pool, count, directory, probed)
                else:
                    taken = take_alone(pool, bench_groups.fence_of(pool, whole), count, directory, probed)
                if taken is not None:
                    return taken
            if len(probed.lost) > lost_before:
                # A probe lost too much, so the pools change: try them again at once, or refuse when none fits.
                continue
            # A claim that waits for a landing, or for a person who ends a process, keeps no other claim from the cores.
            if probed.met_leftover or booking is not None or line.is_spent(hooks.clock()):
                line.close()
            wanted = bench_groups.wanted_text(count.value, share)
            if booking is None and (is_in_line or not probed.met_leftover):
                line.join(hooks.clock() if is_in_line else 0.0, f"{wanted}, for pid {os.getpid()}")
            if booking is not None:
                reason = (
                    f"{booking} needs the reserved cores soon, and until then only a claim with --at-most "
                    f"{bench_line.SHORT_S:.0f} or less starts"
                )
            elif before is not None:
                reason = f"an older claim goes first ({before})"
            else:
                reason = f"other benches hold cores of {format_cpu_list(cores)}"
            if reason != said:
                log(f"{reason}: wait for {wanted}")
                said = reason
            hooks.pause(WAIT_S)


@contextlib.contextmanager
def claimed(
    settings: Settings,
    count: CoreCount | None = ONE_CORE,
    roots: Roots = HOST_ROOTS,
    hooks: Hooks = HOST_HOOKS,
    turn: bench_line.Turn = bench_line.Turn.IN_LINE,
    share: Share = Share.ALONE,
    at_most_s: float | None = None,
) -> Iterator[Placement]:
    """Hold count cores that no other bench holds for the block, and give their placement (the cores of a run).

    A claim takes its L3 groups alone, except with Share.SHARED (assay.loop.bench_groups).

    With no reserved core and no CRUCIBLE_BENCH_CORE, the block gets no pin and no lock.  `loop evidence run
    measurement` takes a claim for each run of a bench (assay.loop.evidence.measurement).  A reserved core whose
    last runs pass the bound of excluded_cores() is out of the claim, and a line names it.  The claim takes the
    cores in the order of ranked_groups().

    Args:
        settings: The values of the environment
        count: The count of the cores of the claim, or None for each reserved core that is not out of the claims
        roots: The directories of the locks, of sysfs and of the cgroups
        hooks: The probe, the wait and the clock
        turn: Whether the claim lets the oldest waiting claim go before it (assay.loop.bench_line)
        share: Whether other claims can use the other cores of the L3 groups of the claim
        at_most_s: The most seconds that the claim holds its cores, or None.  Each run of a program on the claim ends
            then (run_placed()).  A claim of at most SHORT_S of assay.loop.bench_line starts beside a booking

    Raises:
        BenchError: If read_reserved() refuses, if taskset is not on PATH, if CRUCIBLE_BENCH_CORE is not a CPU number,
            if the claim is larger than the reserved cores, or if too few cores pass their probes
    """
    reserved = read_reserved(settings.slice_name, roots.cpu_root, roots.cgroup_root)
    cores = cores_of(reserved, roots.cpu_root)
    slice_directory = (
        bench_leftovers.slice_directory(roots.cgroup_root, reserved.slice_name) if reserved.slice_name else None
    )

    def leftovers_of(core: int) -> tuple[str, ...]:
        """Give the processes of a killed run in the slice of the partition on one core (the end of a run)."""
        if slice_directory is None:
            return ()
        return bench_leftovers.processes_on(core, slice_directory, reserved.cpus, roots.proc_root)

    probed = Probed(hooks.probe, reserved.source == "isolated", leftovers_of)
    taskset = "taskset"
    if cores:
        found = shutil.which("taskset")
        if found is None:
            raise BenchError("taskset is not on PATH, and the benches run on a reserved core with it (util-linux)")
        taskset = found
    elif not settings.core:
        yield Placement((), reserved, ())
        return
    elif not settings.core.isdigit():
        raise BenchError(f"CRUCIBLE_BENCH_CORE is {settings.core!r}, and it must be the number of one CPU")
    else:
        cores, probed = (int(settings.core),), Probed(hooks.probe, False)
    directory = roots.lock_dir if roots.lock_dir is not None else core_lock_dir()
    directory.mkdir(parents=True, exist_ok=True)
    record = directory / STEAL_RECORD
    reserved_cores = cores
    load = read_steal_load(record, hooks.clock())
    if reserved.source:
        excluded = excluded_cores({core: load[core] for core in cores if core in load})
        for core, kept_out in excluded.items():
            warn(
                f"cpu{core} is out of the claims: its last {bench_record.counted(kept_out.runs, 'run')} lost "
                f"{kept_out.judged_pct:.3f} % of their busy time to steal, more than {SHARE_OUT_PCT:g} %"
            )

        def host_probe(core: int) -> int | None:
            """Run the return probe of the host on one core of the reservation."""
            return placed_probe_lost(core, reserved, taskset)

        return_probe = hooks.return_probe if hooks.return_probe is not None else host_probe
        back = returned_cores(excluded, record, directory, return_probe, hooks.clock())
        cores = tuple(core for core in cores if core not in excluded or core in back)
        if back:
            load = read_steal_load(record, hooks.clock())
    if count is not None and count.value > len(cores):
        where = f"the reserved cores {format_cpu_list(cores)}" if reserved.source else "CRUCIBLE_BENCH_CORE"
        raise BenchError(
            f"a claim of {count.value} cores is larger than the {len(cores)} cores of {where}, so its threads would "
            "share cores.  Give the bench fewer threads, or run it on a host with more reserved cores"
        )
    groups = ranked_groups(cache_groups(cores, roots.cpu_root), load, boot_steals(cores, roots.stat_file))
    whole = cache_groups(reserved_cores, roots.cpu_root)
    is_short = at_most_s is not None and at_most_s <= bench_line.SHORT_S
    taken = wait_for_cores(groups, whole, count, directory, probed, hooks, turn, share, is_short)
    claim = HeldClaim(directory, record, roots, probed, hooks.clock, reserved_cores, taskset, share)
    claim.limit(at_most_s)
    for core, descriptor in taken.locks.items():
        claim.hold(core, descriptor)
    try:
        claim.take_setup(taken.order, load)
        claim.write_holder("no run yet")
        near = bench_nodes.near_memory(taken.order, roots.cpu_root, warn)
        placed = placement_on(taken.order, reserved, taskset, claim.setup, near)
        yield dataclasses.replace(placed, record=record, claim=claim, share=share)
    finally:
        claim.close()


def part_of_claim(order: tuple[int, ...], setup: int | None, settings: Settings) -> Placement:
    """Return the placement of a run on some cores of a claim that another process holds, such as one bench of a turn of
    `loop speed` (Share.TURN of assay.loop.bench_groups).

    The placement holds no lock, so slot 0 keeps its core (reranked()).

    Raises:
        BenchError: If read_reserved() refuses, if taskset is not on PATH, or if the host does not reserve a core
    """
    reserved = read_reserved(settings.slice_name)
    taskset = shutil.which("taskset")
    if taskset is None:
        raise BenchError("taskset is not on PATH, and the benches run on a reserved core with it (util-linux)")
    if not set(order).issubset(reserved.cpus):
        raise BenchError(f"the host does not reserve each of the cores {format_cpu_list(tuple(sorted(order)))}")
    placed = placement_on(order, reserved, taskset, setup, bench_nodes.near_memory(order, CPU_ROOT, warn))
    return dataclasses.replace(placed, record=core_lock_dir() / STEAL_RECORD, share=Share.TURN)


def round_share_pct(stolen_ms: float, wall_s: float) -> float:
    """Return the steal time of a core in one round as a share of the wall time of the round, in percent, or 0 for no
    wall time (the steal time)."""
    return 100.0 * stolen_ms / (wall_s * 1000.0) if wall_s > 0 else 0.0


def reranked(
    where: Placement, stolen_ms: dict[int, float], wall_s: float, say: Callable[[str], None] = warn
) -> Placement:
    """Return the placement of the next round of a claim, with slot 0 off a core that the last round showed stolen (the
    steal time).

    When the core of slot 0 lost more than SHARE_OUT_PCT % of the wall time of the last round to steal, slot 0 moves to
    another core of its L3 group, so each slot keeps its group:
      - A free core of the group takes slot 0 when one exists: a reserved core with no slot of the claim, that the
        record of the steal time does not put out, whose lock takes with no wait and whose probe passes, in the order
        of rank_of().  The core of the round leaves the slots.  A claim that is alone keeps its lock, and a shared
        claim frees it.
      - Else the held core of the group that lost the least in the round takes slot 0, and the two cores swap their
        slots, when that core lost less than the core of slot 0.
    Each other placement, and a placement of no claim, stays as it is, and a change says one line.

    Args:
        where: The placement of the last round
        stolen_ms: The steal time of each core of the claim in the last round, in milliseconds
        wall_s: The wall time of the last round, in seconds
        say: The printer of the line of a change

    Complexity: linear in the reserved cores, plus one lock and one probe of each free core that it tries.
    """
    claim = where.claim
    if claim is None or not where.order or wall_s <= 0:
        return where
    first = where.order[0]
    share = round_share_pct(stolen_ms.get(first, 0.0), wall_s)
    if share <= SHARE_OUT_PCT:
        return where
    shared = shared_cache_of(first, claim.cpu_root)
    group = (set(shared) & set(claim.reserved) if shared else set(claim.reserved)) | {first}
    load = read_steal_load(claim.record, claim.clock())
    excluded = excluded_cores(load)
    boot = boot_steals(group, claim.stat_file)
    free = sorted(
        (core for core in group if core not in where.order and core not in excluded),
        key=lambda core: rank_of(core, load, boot),
    )
    lost = f"cpu{first} lost {share:.3f} % of the last round to steal, more than {SHARE_OUT_PCT:g} %"
    for core in free:
        if not claim.take(core):
            continue
        claim.release(first)
        say(f"{lost}: slot 0 takes cpu{core}, a free core of its L3 group, and cpu{first} leaves the claim")
        return moved(where, (core, *where.order[1:]))
    held = [
        (round_share_pct(stolen_ms.get(core, 0.0), wall_s), slot)
        for slot, core in enumerate(where.order)
        if slot > 0 and core in group
    ]
    if not held or min(held)[0] >= share:
        say(f"{lost}, and its L3 group in the claim has no free core and no core that lost less, so slot 0 stays")
        return where
    _, slot = min(held)
    order = list(where.order)
    order[0], order[slot] = order[slot], order[0]
    say(f"{lost}: slot 0 takes cpu{order[0]} of its L3 group, which lost the least, and cpu{first} takes slot {slot}")
    return moved(where, tuple(order))


def moved(where: Placement, order: tuple[int, ...]) -> Placement:
    """Return the placement of a claim on the cores of a new order, with the record and the locks of the claim."""
    claim = where.claim
    taskset = claim.taskset if claim is not None else "taskset"
    # A claim that uses each core of its groups has its setup core in a slot, and slot 0 does not take the role.
    setup = order[-1] if where.setup == order[0] else where.setup
    # Slot 0 stays in its L3 group, and the cores of a group stand on one node, so the policy stays too.
    placed = placement_on(order, where.reserved, taskset, setup, where.near)
    return dataclasses.replace(placed, record=where.record, claim=claim, share=where.share)


def steal_verdict(
    cores: tuple[int, ...],
    stolen: dict[int, float],
    source: str = bench_record.SOURCE_TICKS,
    has_readings: bool = False,
) -> tuple[str, bool]:
    """Return the line of the steal time of one run and True when the run is valid by it (the steal time).

    A run with no pin, or cores with no line in the statistics, give a line that says so and True.  A core counts
    when its steal is over the bound of its source (steal_bound_ms() of assay.loop.bench_record): by the steal clock,
    more than the bound of one clean window, and by the ticks, a tick.  When the reports read the steal of their own
    sampled loops (has_readings), the steal of the run judges no report, and the line says so with True (the
    judgment of assay.loop.bench_record).
    """
    if not cores:
        return "steal time: not measured, the bench ran with no pin", True
    if not stolen:
        return f"steal time: not measured, /proc/stat has no line for cpu{format_cpu_list(cores)}", True
    by_clock = " by the steal clock" if source == bench_record.SOURCE_CLOCK else ""
    listed = bench_record.steal_text(stolen, source)
    if listed:
        if has_readings:
            return (
                f"steal time during the run{by_clock}: {listed}.  Each report is judged by the steal of its own "
                "sampled loop"
            ), True
        return (
            f"steal time during the run{by_clock}: {listed}.  The hypervisor ran other work on the host cores, so each "
            "result of the run is NOT VALID"
        ), False
    if source == bench_record.SOURCE_CLOCK:
        largest = max(stolen.values(), default=0.0)
        return (
            f"steal time on cpu{format_cpu_list(tuple(sorted(stolen)))}{by_clock}: {largest:.3f} ms at most on one core "
            f"during the run, at most {bench_record.CLOCK_BOUND_MS:g} ms"
        ), True
    listed_cores = format_cpu_list(tuple(sorted(stolen)))
    return f"steal time on cpu{listed_cores}: 0 ticks during the run, and {bench_record.TICKS_NOTE}", True


def uses_launcher(build_dir: Path, launcher: Path = caps.LAUNCHER) -> bool:
    """Tell if each bench of a build runs through the launcher, and print the reason when it does not (the capabilities).

    The answer is yes when the build loads BPF and the launcher is ready.
    """
    try:
        value = cmake_reader.cache_value(build_dir, BPF_ENTRY) or ""
    except cmake_reader.CmakeError as error:
        warn(f"caps: the cache of {build_dir} does not read ({error}): each bench runs with no capabilities")
        return False
    if build_config.normalized("BOOL", value) != "on":
        log(f"caps: {build_dir} loads no BPF program ({BPF_ENTRY} is off): each bench runs with no capabilities")
        return False
    problem = caps.launcher_problem(launcher)
    if problem:
        warn(f"caps: {caps.fix_line(problem, launcher)}")
        warn(
            "caps: each bench runs with no capabilities: the harness omits the eBPF lines, and the times do not change"
        )
        return False
    log(f"caps: each bench runs through {launcher}, so the harness attaches the eBPF lines")
    return True


def build_steal_tool(build_cmake: str | Path, build_dir: Path, root: Path) -> None:
    """Build the tool of the steal clock in a build directory of a tree, and keep a copy for the host (the steal clock).

    A build with no BPF substrate has no such target, and a failed build leaves the runs on the steal ticks, so no
    failure here stops a bench.
    """
    built = proc.run(
        proc.Command(
            [str(build_cmake), "--build", str(build_dir), "--target", STEAL_TOOL, "-j", str(proc.DEFAULT_JOBS)],
            timeout_s=proc.BUILD_S,
            stdout=proc.Output.DISCARD,
            stderr=proc.Output.DISCARD,
        )
    )
    if built.exit != 0:
        warn(f"the tool {STEAL_TOOL} of the steal clock does not build in {build_dir}")
        return
    keep_steal_tool(root, build_dir / "bench" / STEAL_TOOL, core_lock_dir())


def cmake_of_build(build_dir: Path, preset: str) -> str:
    """Return the cmake that configured a build directory.

    Raises:
        BenchError: If the directory is not configured, or if its cmake does not exist
    """
    if not cmake_reader.is_configured(build_dir):
        raise BenchError(f"{build_dir} not configured — run: cmake --preset {preset}")
    try:
        return cmake_pin.configured_program(build_dir, "cmake")
    except cmake_pin.PinError:
        raise BenchError(
            f"{build_dir} names no cmake that exists — configure it again: cmake --preset {preset}"
        ) from None


def built_binary(build_cmake: str, build_dir: Path, target: str, should_build: bool) -> Path:
    """Build a bench target, or take the program that a build already holds, and return its path.

    Raises:
        BenchError: If the build fails, or if the program does not exist
    """
    binary = build_dir / "bench" / target
    if should_build:
        log(f"build {target}")
        built = proc.run(
            proc.Command(
                [build_cmake, "--build", str(build_dir), "--target", target, "-j", str(proc.DEFAULT_JOBS)],
                timeout_s=proc.BUILD_S,
                stdout=proc.Output.DISCARD,
                stderr=proc.Output.INHERIT,
            )
        )
        if built.exit != 0:
            raise BenchError(f"build failed: {target} (known-drifted bench? try another target)")
    if not os.access(binary, os.X_OK):
        raise BenchError(f"missing binary: {binary} (build it first, drop --no-build)")
    return binary


def run(root: Path, request: Request, settings: Settings) -> int:
    """Build and run each bench of the request, through the launcher when it can, or list the bench targets.

    Args:
        root: The source tree
        request: The command line
        settings: The values of the environment

    Returns:
        The exit status

    Raises:
        BenchError: If a step cannot go on
    """
    roots = Roots(core_lock_dir())
    build_dir = root / settings.build
    if request.command:
        # The form --command builds nothing, so it takes the tool of the steal clock that a build or the host holds.
        clock = steal_clock_of(root, (build_dir,))
        cores, at_most_s = request.cores or ONE_CORE, request.at_most_s
        with claimed(settings, cores, roots, share=request.share, at_most_s=at_most_s) as where:
            announce(where)
            log(f"run  {' '.join(request.command)}   (cpu {where.listed()})")
            program = Path(shutil.which(request.command[0]) or request.command[0])
            record = run_placed(
                request.command, where, COMMAND_TARGET, program, root, clock=clock, gate_work=bench_rows.gate_work()
            )
            return record.exit if record.exit is not None else 1
    build_cmake = cmake_of_build(build_dir, settings.preset)
    if request.should_list:
        log(f"buildable bench targets in {build_dir}:")
        for name in bench_targets(read_model(build_dir)):
            print(name)
        return 0
    counts = core_counts(build_dir, request)
    is_launched = uses_launcher(build_dir)
    if request.should_build:
        build_steal_tool(build_cmake, build_dir, root)
    clock = steal_clock_of(root, (build_dir,))
    has_refused = False
    for target in request.targets:
        binary = built_binary(build_cmake, build_dir, target, request.should_build)
        try:
            refusal = x86level.bench_refusal(build_dir, target)
        except x86level.LevelError as problem:
            raise BenchError(f"the x86-64 level of the host cannot be read: {problem}") from None
        if refusal is not None:
            warn(refusal)
            continue
        if warn_of_windows(root, build_dir, binary):
            warn(f"{target} does not run, because a row of it gives no time of its code")
            has_refused = True
            continue
        words = (str(binary), *request.bench_args, *host_profile_words(os.environ))
        placed = tuple(caps.wrapped(words)) if is_launched else words
        cores, at_most_s = counts.get(target, ONE_CORE), request.at_most_s
        with claimed(settings, cores, roots, share=request.share, at_most_s=at_most_s) as where:
            announce(where)
            rounds = Rounds(where, clock=clock)

            def run_round(
                rounds: Rounds = rounds, target: str = target, binary: Path = binary, placed: tuple[str, ...] = placed
            ) -> bench_record.RunRecord:
                """Run the bench one time on the claim, as one round, and give the record of the round."""
                return rounds.run(placed, target, binary, root)

            records = bench_record.run_rounds(run_round, request.rounds, warn)
        status = rounds_status(records, target, request.rounds)
        if status != 0:
            return status
        print()
    return 1 if has_refused else 0


def warn_of_windows(root: Path, build_dir: Path, program: Path) -> bool:
    """Print each timed window of a bench that the scan of assay.loop.bench_windows refuses, and tell if it refuses one.

    Raises:
        BenchError: If the scan gives no verdict
    """
    try:
        lines = bench_windows.refusal_of(root, build_dir, program)
    except bench_windows.ScanError as problem:
        raise BenchError(str(problem)) from None
    for line in lines:
        warn(line)
    return bool(lines)


def rounds_status(
    records: tuple[bench_record.RunRecord, ...], target: str, needed: int, folder: Path | None = None
) -> int:
    """Write the record of the rounds of one bench, print its verdict, and return its exit (the record).

    The exit is the exit of the last round when it is not 0, 1 for a refusal of the rounds, and else 0.
    """
    last = records[-1].exit if records else 1
    record = bench_record.rounds_record(records, needed, target, time.time())
    status, lines = bench_record.rounds_lines(record)
    for line in lines:
        (log if status == 0 else warn)(line)
    try:
        path = bench_record.written_rounds(record, folder)
        log(f"the rounds are recorded as {record.run} ({path})")
    except bench_record.RecordError as problem:
        warn(f"the record of the rounds is not written: {problem}")
    if last != 0:
        return last if last is not None else 1
    return status


def read_model(build_dir: Path) -> cmake_reader.CodeModel:
    """Return the code model of a build.

    Raises:
        BenchError: If the code model cannot be read
    """
    try:
        return cmake_reader.codemodel(build_dir)
    except cmake_reader.CmakeError as problem:
        raise BenchError(str(problem)) from None


def core_counts(build_dir: Path, request: Request) -> dict[str, CoreCount]:
    """Return the count of the cores of each target of a request: the count of --cores, or the count of the bench.

    Complexity: one read of the code model when --cores is not given (the cores of a run).

    Raises:
        BenchError: If the code model cannot be read, or if a definition of a count does not read
    """
    if request.cores is not None:
        return dict.fromkeys(request.targets, request.cores)
    wanted = frozenset(request.targets)
    return {target.name: cores_of_target(target) for target in read_model(build_dir).targets if target.name in wanted}


@dataclass(frozen=True, slots=True)
class AbRequest:
    """The command line of an A/B: the two builds or programs, the count of the valid pairs, the target, --cores,
    --shared and --at-most."""

    first: Path
    second: Path
    pairs: int
    target: str
    cores: CoreCount | None = None
    share: Share = Share.ALONE
    at_most_s: float | None = None


def parse_ab(argv: list[str]) -> AbRequest:
    """Read the words after --ab: --a PATH --b PATH [--pairs N] [--cores N] [--shared] [--at-most S] TARGET (the A/B).

    Raises:
        BenchError: If a word is unknown, a value is absent, the count of pairs is not a number of at least one, or
            the target is not one word
    """
    values: dict[str, str] = {}
    targets: list[str] = []
    share = Share.ALONE
    words = iter(argv)
    for word in words:
        if word == "--shared":
            share = Share.SHARED
        elif word in ("--a", "--b", "--pairs", "--cores", "--at-most"):
            value = next(words, "")
            if not value:
                raise BenchError(f"{word} takes a value: loop bench --ab --a PATH --b PATH [--pairs N] TARGET")
            values[word] = value
        elif word.startswith("-"):
            raise BenchError(f"unknown option of --ab: {word}")
        else:
            targets.append(word)
    if "--a" not in values or "--b" not in values or len(targets) != 1:
        raise BenchError("an A/B takes --a PATH, --b PATH and one target: loop bench --ab --a PATH --b PATH TARGET")
    pairs = values.get("--pairs", str(bench_compare.AB_PAIRS))
    if not pairs.isdigit() or int(pairs) < 1:
        raise BenchError(f"the count of pairs {pairs!r} is not a decimal number of at least one")
    cores = parse_core_count(values["--cores"]) if "--cores" in values else None
    at_most_s = parse_seconds(values["--at-most"]) if "--at-most" in values else None
    return AbRequest(Path(values["--a"]), Path(values["--b"]), int(pairs), targets[0], cores, share, at_most_s)


def program_of(path: Path, target: str) -> Path:
    """Return the program of a target in a build directory of the bench preset, or the path of a program itself."""
    return path / "bench" / target if path.is_dir() else path


def run_ab(root: Path, request: AbRequest, settings: Settings) -> int:
    """Run an A/B of two programs of one bench on one claim of cores, and print its verdict (the A/B).

    The claim holds its cores for each run of the A/B, and the two runs of a pair share one placement, so the two
    programs of a pair run on the same cores in the same order.  Between two pairs, slot 0 moves off a core that the
    last pair showed stolen, as between two rounds (reranked()).  Each run writes its record, with the order of its
    cores (the record).

    Returns:
        0 for a verdict, 1 for a refusal of too few valid pairs

    Raises:
        BenchError: If a program is absent, the code model of a build does not read, or the claim refuses
    """
    programs = {"A": program_of(request.first, request.target), "B": program_of(request.second, request.target)}
    for label, program in programs.items():
        if not os.access(program, os.X_OK):
            raise BenchError(f"the program {label} {program} is absent, or it is not a program")
    count = request.cores
    if count is None and request.first.is_dir():
        plain = Request(False, False, (request.target,), ())
        count = core_counts(request.first, plain).get(request.target)
    # A program alone has no build that tells its type, so the scan reads the two builds only.
    for label, build_dir in (("A", request.first), ("B", request.second)):
        if build_dir.is_dir() and warn_of_windows(root, build_dir, programs[label]):
            warn(f"the program {label} has such a row, so no number of this row is of record")
    launched = {label: uses_launcher(program.parent.parent) for label, program in programs.items()}
    # The tool of the steal clock comes from the build of A, then from the build of the tree.
    clock = steal_clock_of(root, (programs["A"].parent.parent, root / settings.build))
    roots, at_most_s = Roots(core_lock_dir()), request.at_most_s
    with claimed(settings, count or ONE_CORE, roots, share=request.share, at_most_s=at_most_s) as where:
        announce(where)
        # The two runs of a pair share one placement, and slot 0 moves off a stolen core only between two pairs.
        pairs = Rounds(where, span=len(bench_compare.AB_ORDER) // 2, clock=clock)

        def run_one(label: str) -> bench_record.RunRecord:
            """Run the program of one side of the A/B one time on the placement of its pair, and give its record."""
            words = (str(programs[label]), *host_profile_words(os.environ))
            placed = tuple(caps.wrapped(words)) if launched[label] else words
            return pairs.run(placed, request.target, programs[label], root, label)

        result = bench_compare.ab_runs(run_one, request.pairs, warn)
    status, lines = bench_compare.ab_lines(result, request.pairs)
    for line in lines:
        print(line)
    return status


def announce(where: Placement) -> None:
    """Print the reservation and the cores of a claim, and warn when the results are noisy."""
    reserved = where.reserved
    listed = format_cpu_list(reserved.cpus)
    loads = "" if where.setup is None else f", and cpu{where.setup} takes the load of the BPF programs"
    if where.share is Share.SHARED:
        warn(bench_record.SHARED_VERDICT)
    if reserved.source == "partition":
        log(
            f"reserved partition {reserved.slice_name} on cpus {listed}: the run takes the cpus {where.listed()} in "
            f"the slice, and the SMT sibling of each stays idle{loads}"
        )
    elif reserved.source == "isolated" and where.cores:
        log(f"isolated cpus {listed}: the run takes the cpus {where.listed()}{loads}")
    elif reserved.cpus:
        warn(f"the reserved cpus {listed} hold no full SMT group: the SMT sibling of a core can run other work")
    if where.near is not None:
        log(
            f"the run prefers the memory of node{where.near.node}, the node of its cores ({bench_nodes.POLICY}, or "
            f"{bench_nodes.HUGE_PAGE_POLICY} for a program with mimalloc)"
        )
    if not where.cores:
        warn(
            "the host reserves no cpu, and CRUCIBLE_BENCH_CORE is not set: each bench runs with no pin, and its "
            "results are NOISY"
        )
    elif not reserved.source:
        warn(
            f"the host reserves no cpu: each bench runs on cpu{where.listed()} of CRUCIBLE_BENCH_CORE, a shared cpu "
            "with a tick, and its results are NOISY"
        )


def spread_of(where: Placement, cpu_root: Path = CPU_ROOT) -> tuple[str, ...]:
    """Return which slots of a run stand in which L3 group (a run across groups of assay.loop.bench_groups).

    The result has one text for each group, such as "slots 0-7 on cpu224,226", with the cores in the order of their
    slots.  A run in one group, or on no reserved core, gives no text.  Complexity: linear in the cores times the
    groups.
    """
    if where.share is None:
        return ()
    groups = cache_groups(cores_of(where.reserved, cpu_root), cpu_root)
    held = [tuple(slot for slot, core in enumerate(where.order) if core in group) for group in groups]
    used = sorted(slots for slots in held if slots)
    if len(used) < 2:
        return ()
    return tuple(
        f"slots {format_cpu_list(slots)} on cpu{','.join(str(where.order[slot]) for slot in slots)}" for slots in used
    )


def beside_run(where: Placement, records: Path, started: float, cpu_root: Path = CPU_ROOT) -> tuple[str, ...]:
    """Return a text for each run and each claim that used a core of the L3 groups of a run while it ran (what ran
    beside a run of assay.loop.bench_groups), or none for a run on no reserved core.

    A bench of a turn of `loop speed` reads no lock, because the claim that holds it is the claim of the turn.

    Args:
        where: The placement of the run
        records: The directory of the records of the runs
        started: The time at which the run began, in seconds since the epoch
        cpu_root: The directory of the CPUs in sysfs
    """
    if where.share is None:
        return ()
    groups = cache_groups(cores_of(where.reserved, cpu_root), cpu_root)
    claim = where.claim
    own = where.cores if claim is None else (*where.cores, *claim.locks)
    locks = None if claim is None else claim.directory
    return bench_groups.beside(locks, records, own, bench_groups.fence_of(where.cores, groups), started)


def streamed(command: proc.Command) -> tuple[proc.Completed, str]:
    """Run a command, print each line of its output when it comes, up to the JSON tail, and return its result with the
    text of all its output.

    The result of a streamed command holds only the lines that no loop read, so its own output is empty here.

    Raises:
        proc.ToolFailed: If the command cannot start, or if it runs past its limit
    """
    running = proc.start(command)
    lines: list[str] = []
    is_tail = False
    for line in running:
        lines.append(line)
        is_tail = is_tail or line.rstrip("\n") == bench_reader.MARKER
        if not is_tail:
            print(line, end="", flush=True)
    return running.wait(), "".join(lines)


def speed_notes(
    where: Placement,
    found: tuple[bench_reader.Report, ...] | str | None,
    reasons: Sequence[str],
    run: str,
    time_text: str,
    gate_work: Path | None,
) -> tuple[str, ...]:
    """Return the notes of a run that was slow as a whole, and keep the speeds of its cores (the speed of a core).

    A run on no reserved core and a run with no report give none.  A database that does not read or write gives a
    warning, because the numbers of the run stand without it.

    Args:
        where: The placement of the run
        found: Its reports, or the error of its tail
        reasons: The reasons why the run does not count
        run: The name of its record
        time_text: Its time in UTC, as ISO 8601 text
        gate_work: The work directory of the gate whose database holds the speeds, or None to keep and judge none
    """
    if gate_work is None or where.share is None or not isinstance(found, tuple):
        return ()
    does_count = core_times.does_count(reasons, where.cores, where.share.value)
    settings = f"{machine.kernel_settings()}, memory={where.memory}"
    place = core_times.Place(gate_work, bench_record.host_name(), settings, run, time_text, does_count)
    try:
        return core_times.judged(found, place)
    except database.DatabaseError as problem:
        warn(f"no reference judges the speed of the cores of this run: {problem}")
        return ()


def run_placed(
    words: tuple[str, ...],
    where: Placement,
    target: str,
    program: Path,
    root: Path = REPO_ROOT,
    records: Path | None = None,
    clock: StealClockTool | None = None,
    is_scale: bool = False,
    limit_s: float = proc.BUILD_S,
    read_host: bench_scale.HostRead = bench_scale.read_threads,
    gate_work: Path | None = None,
) -> bench_record.RunRecord:
    """Run a program on the cores of a placement, print its text and the steal time, and write the record of the run.

    A scale run (`is_scale`) marks its rows in place of a drop (scale_judgment() of assay.loop.bench_scale), and it
    prints the steal of each row.  It prints each line of the program when it comes, so a run past its limit still
    shows its rows, and it reads the foreign time of its CPUs with `read_host`.  `limit_s` is the most time of the
    program in seconds.  A claim with a limit of its own ends the program at that time too (HeldClaim.left_s()).

    `program` is the file of the program, whose hash goes into the record.  The program gets JSON_VARIABLE of assay.readers.bench, so a bench of the harness prints its reports as a JSON tail.
    The command prints the output of the program before that tail when the program ends.  It judges the run with
    reasons_of() of assay.loop.bench_record, and it writes the record into `records`, or the directory of the records
    (the record).  The steal of the run comes from the steal clock of `clock` when the tool reads each core at both
    ends, and else from the steal ticks, after a wake of each core (steal_of_run(), wake_cores()).  `gate_work` is the
    work directory of the gate whose database holds the speeds of the cores, or None for a run that keeps none
    (speed_notes()).

    Returns:
        The record of the run, with the exit status of the program

    Raises:
        BenchError: If the time of the claim is over
        proc.TimedOut: If the program runs past its limit
    """
    if where.claim is not None:
        limit_s = min(limit_s, where.claim.left_s())
    environment = {**proc.environment(), bench_reader.JSON_VARIABLE: "1"}
    where = where.for_program(program)
    if where.claim is not None:
        where.claim.write_holder(" ".join(words))
    clock_before = clock.read(where.cores) if clock is not None else None
    if clock_before is None:
        wake_cores(where)
    before = read_steals(where.cores)
    command = proc.Command(
        list(where.command(words)),
        timeout_s=limit_s,
        env=environment,
        stdout=proc.Output.STREAM if is_scale else proc.Output.CAPTURE,
        stderr=proc.Output.INHERIT,
    )
    with bench_scale.watched_host(read_host) if is_scale else contextlib.nullcontext() as foreign:
        host_before = loop_history.sample_host()
        began = time.time()
        started = time.monotonic()
        if is_scale:
            completed, text = streamed(command)
        else:
            completed = proc.run(command)
            text = completed.out
        wall_s = time.monotonic() - started
    others_pct = loop_history.others_share(host_before, loop_history.sample_host(), wall_s)
    beside = beside_run(where, records if records is not None else bench_record.runs_dir(), began)
    after = read_steals(where.cores)
    clock_after = clock.read(where.cores) if clock is not None and clock_before is not None else None
    stolen, steal_source = steal_of_run(before, after, clock_before, clock_after)
    marker_at = text.rfind(f"{bench_reader.MARKER}\n")
    if not is_scale:
        print(text if marker_at < 0 else text[:marker_at], end="", flush=True)
    found: tuple[bench_reader.Report, ...] | str | None
    try:
        found = bench_reader.reports(text)
    except bench_reader.BenchError as problem:
        found = str(problem)
    if foreign is not None:
        judgment = bench_scale.scale_judgment(
            completed.exit, found, stolen, others_pct, wall_s, foreign, siblings_of(where.cores)
        )
        rows = found if isinstance(found, tuple) else ()
        log(bench_scale.foreign_line(foreign, where.cores, wall_s))
        for line in bench_scale.scale_lines(rows, stolen, wall_s, judgment.marks):
            log(line)
    else:
        has_readings = isinstance(found, tuple) and any(report.steal_cores > 0 for report in found)
        line, is_valid = steal_verdict(where.cores, stolen, steal_source, has_readings)
        if is_valid:
            log(line)
        else:
            warn(line)
        note_runs(where, stolen, wall_s)
        is_fenced = bool(where.cores) and where.reserved.source in ("partition", "isolated")
        judgment = bench_record.judgment_of(
            completed.exit, found, stolen, others_pct, bool(where.cores), is_fenced, steal_source
        )
    reasons = judgment.reasons
    is_blind = bool(where.cores) and steal_source == bench_record.SOURCE_TICKS
    moment = time.time()
    run, time_text = bench_record.run_name(target, moment), time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(moment))
    notes = (
        *judgment.notes,
        *((bench_record.TICKS_NOTE,) if is_blind else ()),
        *bench_nodes.far_notes(found if isinstance(found, tuple) else (), where.near),
        *speed_notes(where, found, reasons, run, time_text, None if is_scale else gate_work),
    )
    record = bench_record.RunRecord(
        run,
        target,
        str(root),
        head_of(root),
        bench_record.program_hash(program),
        bench_record.host_name(),
        where.cores,
        bench_record.stolen_names(stolen),
        None if others_pct is None else round(others_pct, 2),
        completed.exit,
        tuple(bench_record.report_fields(report) for report in found) if isinstance(found, tuple) else (),
        reasons,
        time_text,
        notes,
        judgment.drops,
        where.order,
        words,
        judgment.marks,
        "" if where.share is None else where.share.value,
        beside,
        round(wall_s, 3),
        spread_of(where),
        steal_source if where.cores else "",
        where.memory,
    )
    if record.spread:
        warn(f"the run spans L3 groups that share no cache: {'; '.join(record.spread)}")
    if beside:
        warn(f"in the L3 groups of the run, at the same time: {'; '.join(beside)}")
    try:
        bench_record.written(record, records)
    except bench_record.RecordError as problem:
        warn(f"the record of the run is not written: {problem}")
        return record
    noted = f"; note: {'; '.join(notes)}" if notes else ""
    verdict = record.verdict()
    (log if verdict == "valid" else warn)(f"the run is recorded as {record.run} ({verdict}{noted})")
    row_count = bench_reader.printed_rows(text)
    if row_count > 0 and not record.reports:
        warn(
            f"no number of {record.run} is of record: the program printed {row_count} rows, and its record holds none "
            "of them"
        )
    return record


def siblings_of(cpus: tuple[int, ...], cpu_root: Path = CPU_ROOT) -> dict[int, tuple[int, ...]]:
    """Return the CPUs of the core of each CPU, from the topology of the host."""
    return {
        cpu: parse_cpu_list(read_text(cpu_root / f"cpu{cpu}" / "topology" / "thread_siblings_list")) for cpu in cpus
    }


def scale_placement(count: int, reserved: Reserved, cpu_root: Path = CPU_ROOT) -> tuple[Placement, frozenset[int]]:
    """Return the placement of a scale run of `count` threads on the CPUs that the host does not reserve, and the CPUs
    that stay free for the kernel and for this command (the scale run).

    The CPUs come from the affinity of this process, less the reserved ones.  The highest CPU that stays free is the
    setup core of the run (the cores of a run).

    Raises:
        BenchError: If taskset is not on PATH, or if the host has fewer CPUs than threads
    """
    taskset = shutil.which("taskset")
    if taskset is None:
        raise BenchError("taskset is not on PATH, and a scale run pins its CPUs with it (util-linux)")
    usable = tuple(sorted(os.sched_getaffinity(0) - set(reserved.cpus)))
    siblings = siblings_of(usable, cpu_root)
    caches = {cpu: shared_cache_of(cpu, cpu_root) for cpu in usable}
    try:
        order = bench_scale.scale_order(count, usable, caches, siblings)
    except bench_scale.ScaleError as problem:
        raise BenchError(str(problem)) from None
    kept_free = bench_scale.housekeeping_cpus(caches, siblings)
    setup = max(kept_free.intersection(usable), default=None)
    return placement_on(order, Reserved(usable, "window"), taskset, setup), kept_free


@contextlib.contextmanager
def quiet_cores(directory: Path, cores: tuple[int, ...], wait_s: float) -> Iterator[None]:
    """Hold the lock of each reserved core for the block, so no other bench measures beside a scale run (the scale run).

    Raises:
        BenchError: If a different bench holds a core for more than `wait_s` seconds
    """
    directory.mkdir(parents=True, exist_ok=True)
    end = time.monotonic() + wait_s
    held: list[int] = []
    try:
        for core in cores:
            while (descriptor := try_lock(directory, core)) is None:
                if time.monotonic() >= end:
                    raise BenchError(f"a different bench held cpu{core} for more than {wait_s:g} s of the window")
                time.sleep(WAIT_S)
            held.append(descriptor)
        yield
    finally:
        for descriptor in held:
            os.close(descriptor)


def run_scale(
    root: Path,
    request: bench_scale.ScaleRequest,
    settings: Settings,
    records: Path | None = None,
    read_host: bench_scale.HostRead = bench_scale.read_threads,
) -> int:
    """Run each bench of a scale request on most CPUs of the host, in one quiet window (the scale run).

    The builds come before the window, so the other heavy jobs of the host wait only for the drain and the runs.  The
    record of each run goes into `records`, or into the directory of the records.  `read_host` reads the threads of the
    host for the foreign time.

    Returns:
        The exit of the first program that failed, 1 for a run that does not count, and else 0

    Raises:
        BenchError: If a step cannot go on, or if the window or its limit refuses the runs
    """
    build_dir = root / settings.build
    # The target, the file, the words and the shown name of each program.
    programs: list[tuple[str, Path, tuple[str, ...], str]] = []
    if request.is_command:
        program = Path(shutil.which(request.words[0]) or request.words[0])
        programs.append((COMMAND_TARGET, program, request.words, COMMAND_TARGET))
    else:
        build_cmake = cmake_of_build(build_dir, settings.preset)
        is_launched = uses_launcher(build_dir)
        if request.should_build:
            build_steal_tool(build_cmake, build_dir, root)
        rows: list[tuple[str, ...]] = [(name,) for name in request.rows] or [()]
        for target in request.targets:
            binary = built_binary(build_cmake, build_dir, target, request.should_build)
            for row in rows:
                words = (str(binary), *request.words, *row, *host_profile_words(os.environ))
                shown = " ".join((target, *row))
                programs.append((target, binary, tuple(caps.wrapped(words)) if is_launched else words, shown))
    clock = steal_clock_of(root, (build_dir,))
    reserved = read_reserved(settings.slice_name)
    where, kept_free = scale_placement(request.count, reserved)
    log(
        f"a scale run on {request.count} CPUs, {where.listed()}: it waits at most {request.bounds.wait_s:g} s for a quiet "
        f"window, the drain takes at most {request.bounds.drain_s:g} s, and the runs at most {request.limit_s:g} s"
    )
    status = 0
    try:
        with (
            heavy.quiet_window(root, request.bounds),
            quiet_cores(core_lock_dir(), cores_of(reserved), request.bounds.drain_s),
            bench_scale.kept_on(kept_free),
        ):
            end = time.monotonic() + request.limit_s
            for target, program, words, shown in programs:
                for index in range(request.runs):
                    left_s = end - time.monotonic()
                    if left_s <= 0:
                        raise BenchError(
                            f"the runs took the limit of {request.limit_s:g} s before run {index + 1} of {shown}"
                        )
                    log(f"run  {shown}   ({index + 1} of {request.runs})")
                    record = run_placed(
                        words,
                        where,
                        target,
                        program,
                        root,
                        records,
                        clock,
                        is_scale=True,
                        limit_s=left_s,
                        read_host=read_host,
                    )
                    if status == 0 and not record.is_usable:
                        status = record.exit or 1
    except heavy.WindowRefused as refusal:
        raise BenchError(f"no quiet window for the scale run: {refusal}") from None
    except proc.TimedOut:
        raise BenchError(
            f"the runs took the limit of {request.limit_s:g} s, so the last program was stopped and has no record"
        ) from None
    return status


def stolen_by_core(names: dict[str, float]) -> dict[int, float]:
    """Return the steal time of each core of a record by its number, from the names of a record, such as cpu224."""
    return {int(name[3:]): ms for name, ms in names.items() if name.startswith("cpu") and name[3:].isdigit()}


class Rounds:
    """The placement of the runs of one bench on one claim, which reranked() changes after each step (the steal time).

    A step is `span` runs on one placement: one round of the rounds, or one pair of an A/B, whose two runs must share
    their cores.  After each step, the steal time and the wall time of its runs give the placement of the next step.
    """

    __slots__ = ("clock", "placement", "runs", "span", "stolen_ms", "wall_s")

    def __init__(self, placement: Placement, span: int = 1, clock: StealClockTool | None = None) -> None:
        """Hold the placement of the first step, of `span` runs, at least one, and the tool of the steal clock of its
        runs, or None for the steal ticks."""
        if span < 1:
            raise BenchError(f"a step of the rounds holds at least one run, and {span} is fewer")
        self.clock = clock
        self.placement = placement
        self.span = span
        self.runs = 0
        self.stolen_ms: dict[int, float] = {}
        self.wall_s = 0.0

    def note(self, stolen_ms: dict[int, float], wall_s: float) -> None:
        """Add the steal time and the wall time of one run to its step, and rerank at the end of the step."""
        for core, lost in stolen_ms.items():
            self.stolen_ms[core] = self.stolen_ms.get(core, 0.0) + lost
        self.wall_s += wall_s
        self.runs += 1
        if self.runs < self.span:
            return
        self.placement = reranked(self.placement, self.stolen_ms, self.wall_s)
        self.runs = 0
        self.stolen_ms = {}
        self.wall_s = 0.0

    def run(
        self, words: tuple[str, ...], target: str, program: Path, root: Path, label: str = ""
    ) -> bench_record.RunRecord:
        """Run the program one time on the placement of the step, and give the record of the run.

        `label` names the side of an A/B in the line of the run.  The placement of the next step comes from the steal
        time of this step (reranked()), and the record of each run holds the order of its cores.
        """
        where = self.placement
        order = f", order {','.join(str(core) for core in where.order)}" if where.order else ""
        side = f"{label}: " if label else ""
        log(f"run  {side}{target}   (cpu {where.listed()}{order})")
        started = time.monotonic()
        record = run_placed(words, where, target, program, root, clock=self.clock, gate_work=bench_rows.gate_work())
        self.note(stolen_by_core(record.stolen_ms), time.monotonic() - started)
        return record


def head_of(root: Path) -> str:
    """Return HEAD of the tree, or "" when git cannot read it."""
    try:
        return git.head(root)
    except git.GitError:
        return ""


# ── The self-test ──────────────────────────────────────────────────────────


class Waited(Exception):
    """The wait of a claim of the self-test when other holders have too many cores."""


def stop_waiting(seconds: float) -> None:
    """Stop a claim of the self-test at its first wait."""
    raise Waited(seconds)


def l3_cases(expect: Callable[[str, bool], None], plant: Callable[[Path, str], None], work: Path, now: float) -> None:
    """Check the claims of several cores on a planted host with the shape of the bench VM (the cores of a run).

    The host has the partition bench.slice on the even CPUs 224 to 254, with each odd SMT sibling offline, and two L3
    groups of eight cores: 224 to 238 and 240 to 254.
    """
    cpu_root, cgroup_root, locks = work / "cpu", work / "cgroup", work / "locks"
    group_a, group_b = tuple(range(224, 240, 2)), tuple(range(240, 256, 2))
    for cpu in (*group_a, *group_b):
        plant(cpu_root / f"cpu{cpu}" / "topology" / "thread_siblings_list", f"{cpu}\n")
        plant(cpu_root / f"cpu{cpu}" / "cache" / "index0" / "level", "1\n")
        plant(cpu_root / f"cpu{cpu}" / "cache" / "index0" / "shared_cpu_list", f"{cpu}\n")
        plant(cpu_root / f"cpu{cpu}" / "cache" / "index3" / "level", "3\n")
        shared = group_a if cpu in group_a else group_b
        plant(cpu_root / f"cpu{cpu}" / "cache" / "index3" / "shared_cpu_list", f"{format_cpu_list(shared)}\n")
    plant(cpu_root / "isolated", f"{format_cpu_list((*group_a, *group_b))}\n")
    plant(cgroup_root / "bench.slice" / "cpuset.cpus.partition", "isolated\n")
    plant(cgroup_root / "bench.slice" / "cpuset.cpus.exclusive.effective", f"{format_cpu_list((*group_a, *group_b))}\n")

    def claim(
        count: int | None,
        lock_dir: Path = locks,
        return_probe: Callable[[int], int | None] = lambda core: None,
        clock: Callable[[], float] = lambda: now,
        share: Share = Share.ALONE,
    ) -> contextlib.AbstractContextManager[Placement]:
        hooks = Hooks(lambda core: 0, stop_waiting, clock, return_probe)
        # No statistics of the kernel stand there, so each core has no steal since the boot.
        roots = Roots(lock_dir, cpu_root, cgroup_root, stat_file=work / "stat")
        wanted = None if count is None else CoreCount(count)
        return claimed(Settings("b", "p"), wanted, roots, hooks, share=share)

    shared_claim = functools.partial(claim, share=Share.SHARED)
    expect(
        "the cache of level 3 gives two groups of eight cores, and the cache of level 1 does not count",
        cache_groups((*group_a, *group_b), cpu_root) == (group_a, group_b),
    )
    alone_cases(expect, claim, shared_claim, work / "alone", group_a, group_b)
    with shared_claim(2) as first, shared_claim(2) as second:
        expect(
            f"two shared claims of two cores at the same time take disjoint cores of one L3 group: {first.cores} "
            f"{second.cores}",
            first.cores == (224, 226)
            and second.cores == (228, 230)
            and first.prefix[-2:] == ("-c", "224,226")
            and "--slice=bench.slice" in first.prefix,
        )
    with claim(6) as held, claim(8) as whole:
        expect(
            "a claim of eight cores skips the group in which another claim holds six, and takes the other group",
            held.cores == group_a[:6] and whole.cores == group_b,
        )
    printed = io.StringIO()
    with contextlib.redirect_stdout(printed), claim(10) as spanned:
        pass
    expect(
        "a claim larger than an L3 group spans the groups, the first group whole, and prints it",
        spanned.cores == (*group_a, 240, 242) and "spans the groups" in printed.getvalue(),
    )
    lone = work / "lone"
    for core in group_a:
        if core != 228:
            record_run(lone / STEAL_RECORD, core, 3920.0, 60.0, now - 60)
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()), claim(9, lone) as nine:
        pass
    expect(
        "a claim that spans the groups puts the group of the most clean cores first, so slot 0 and slot 1 share one "
        f"L3 cache, and a group of one core after it takes the last slot: {nine.order}",
        nine.order == (*group_b, 228),
    )
    texts = (spread_of(nine, cpu_root), spread_of(dataclasses.replace(nine, order=nine.order[:8]), cpu_root))
    expect(
        f"the record of a run across groups tells which slots stand in which group, and a run in one has no text: {texts}",
        texts == (("slots 0-7 on cpu240,242,244,246,248,250,252,254", "slots 8 on cpu228"), ()),
    )
    try:
        with claim(17):
            expect("a claim larger than the partition is refused with a text", False)
    except BenchError as problem:
        expect(
            "a claim larger than the partition is refused with a text that gives the two counts",
            "17 cores" in str(problem) and "16 cores" in str(problem),
        )
    with claim(6) as left, claim(6) as right:
        try:
            with claim(4):
                expect("a claim that fits in one group waits when no group has room, and does not span", False)
        except Waited:
            expect(
                "a claim that fits in one group waits when no group has room, and does not span",
                left.cores == group_a[:6] and right.cores == group_b[:6],
            )
    ranked = work / "ranked"
    record_run(ranked / STEAL_RECORD, 226, 20.0, 30.0, now - 60)
    with claim(2, ranked) as unknown:
        expect(
            "a group with a core of a raised share of steal comes after a group of cores with no run in the record",
            unknown.cores == (240, 242),
        )
    low = work / "low"
    for core in group_a:
        record_run(low / STEAL_RECORD, core, 10.0, 60.0, now - 60)
    with claim(2, low) as quiet:
        expect(
            "a group of cores with a low share comes before a group of cores with no run in the record",
            quiet.cores == (224, 226),
        )
    noisy = work / "noisy"
    record_run(noisy / STEAL_RECORD, 224, 27.0, 30.0, now - 60)
    record_run(noisy / STEAL_RECORD, 230, 21.0, 30.0, now - 120)
    with contextlib.redirect_stdout(io.StringIO()), claim(16, noisy) as whole:
        pass
    expected = (*group_b, 226, 228, 232, 234, 236, 238, 230, 224)
    expect(
        "a claim of 16 cores orders its cores by the record: the group of no raised share first, then the cores of no "
        f"run in the record, then the raised shares from the lowest, so cpu224 at 0.09 % comes last: {whole.order}",
        whole.cores == tuple(sorted(expected))
        and whole.order == expected
        and f"{ORDER_VARIABLE}={','.join(str(core) for core in expected)}" in whole.prefix
        and whole.prefix.index(ENV_PROGRAM) < whole.prefix.index("-c"),
    )
    exclusion_cases(expect, claim, work, now, group_a, group_b)
    rerank_cases(expect, shared_claim, work / "reranked", group_a)
    plant(cpu_root / "cpu256" / "topology" / "thread_siblings_list", "256\n")
    expect(
        "a core with no L3 cache in sysfs is a group of its own when other cores have one",
        cache_groups((224, 226, 256), cpu_root) == ((224, 226), (256,)),
    )


def alone_cases(
    expect: Callable[[str, bool], None],
    claim: Callable[..., contextlib.AbstractContextManager[Placement]],
    shared_claim: Callable[..., contextlib.AbstractContextManager[Placement]],
    locks: Path,
    group_a: tuple[int, ...],
    group_b: tuple[int, ...],
) -> None:
    """Check the claims that take their L3 groups alone on the planted host of l3_cases() (assay.loop.bench_groups)."""

    def waits(other: contextlib.AbstractContextManager[Placement]) -> str | None:
        """Return what a claim says when it waits, or None when it gets its cores."""
        said = io.StringIO()
        with contextlib.redirect_stdout(said), contextlib.redirect_stderr(io.StringIO()):
            try:
                with other:
                    return None
            except Waited:
                return said.getvalue()

    with claim(2, locks) as first:
        tries = {core: try_lock(locks, core) for core in (*group_a, *group_b)}
        held = tuple(core for core, descriptor in tries.items() if descriptor is None)
        for descriptor in tries.values():
            if descriptor is not None:
                os.close(descriptor)
        expect(
            f"a claim of two cores holds the lock of each core of its L3 group: {first.cores} {held}",
            first.cores == (224, 226) and held == group_a and first.setup == 238,
        )
        with claim(1, locks) as second:
            said = waits(claim(1, locks))
            expect(
                f"a second claim takes the other L3 group, and a third one waits and says for what: {said}",
                second.cores == (240,)
                and said is not None
                and "wait for 1 core in L3 groups with no other claim" in said,
            )
        expect("a claim of nine cores waits for both groups", waits(claim(9, locks)) is not None)
        with shared_claim(3, locks) as beside:
            expect("a shared claim takes no core beside a claim that is alone", beside.cores == group_b[:3])
        moved_to = reranked(first, {224: 2200.0, 226: 0.0}, 10.0, lambda text: None)
        still = try_lock(locks, 224)
        expect(
            f"a stolen slot 0 moves to an idle core, and the claim keeps the lock of the old one: {moved_to.order}",
            moved_to.order == (228, 226) and still is None and moved_to.share is Share.ALONE,
        )
        if still is not None:
            os.close(still)
    with shared_claim(1, locks), claim(8, locks) as second:
        expect(
            "a claim takes no L3 group in which a shared claim holds one core",
            second.cores == group_b and second.setup == second.order[-1],
        )
        expect("a claim waits when each group has another claim", waits(claim(1, locks)) is not None)
        said = waits(shared_claim(8, locks))
        expect(
            f"a shared claim that waits says that it can stand beside others: {said}",
            said is not None and "wait for 8 cores beside other shared claims" in said,
        )
    with claim(None, locks) as each:
        expect(
            "a claim with no count takes each reserved core",
            each.cores == (*group_a, *group_b) and waits(shared_claim(1, locks)) is not None,
        )
    free = [try_lock(locks, core) for core in (*group_a, *group_b)]
    expect("the end of a claim frees the lock of each core of its groups", all(lock is not None for lock in free))
    for descriptor in free:
        if descriptor is not None:
            os.close(descriptor)


def rerank_cases(
    expect: Callable[[str, bool], None],
    claim: Callable[..., contextlib.AbstractContextManager[Placement]],
    locks: Path,
    group_a: tuple[int, ...],
) -> None:
    """Check the move of slot 0 between two rounds of a claim on the planted host of l3_cases() (the steal time).

    A round of 10 s in which a core lost 2200 ms lost 22 % of it, and a round in which it lost 5 ms lost 0.05 %.
    """
    said: list[str] = []
    with claim(2, locks) as pair:
        free = reranked(pair, {224: 2200.0, 226: 0.0}, 10.0, said.append)
        second = try_lock(locks, 224)
        is_224_free = second is not None
        if second is not None:
            os.close(second)
        taken = try_lock(locks, 228)
        is_228_held = taken is None
        if taken is not None:
            os.close(taken)
        expect(
            f"a stolen slot 0 takes a free core of its L3 group, and the stolen core leaves the claim: {free.order} "
            f"{said}",
            free.order == (228, 226)
            and free.cores == (226, 228)
            and f"{ORDER_VARIABLE}=228,226" in free.prefix
            and free.claim is pair.claim
            and is_224_free
            and is_228_held
            and "slot 0 takes cpu228, a free core of its L3 group, and cpu224 leaves the claim" in said[-1],
        )
        quiet = reranked(free, {228: 5.0, 226: 0.0}, 10.0, said.append)
        expect("a slot 0 that lost at most 0.1 % of the round keeps its core", quiet is free and len(said) == 1)
    after = try_lock(locks, 228)
    expect("the end of the claim frees the lock of the core that joined it", after is not None)
    if after is not None:
        os.close(after)
    with claim(2, locks) as start:
        pairs = Rounds(start, span=2)
        pairs.note({224: 1100.0, 226: 0.0}, 5.0)
        is_kept_in_pair = pairs.placement is start
        pairs.note({224: 1100.0, 226: 0.0}, 5.0)
        expect(
            f"the two runs of an A/B pair share one placement, and the steal of the pair moves slot 0 after the pair: "
            f"{pairs.placement.order}",
            is_kept_in_pair and start.order == (224, 226) and pairs.placement.order == (228, 226),
        )
        pairs.note({228: 0.0, 226: 0.0}, 5.0)
        moved_once = pairs.placement
        pairs.note({228: 0.0, 226: 0.0}, 5.0)
        expect("a quiet pair keeps the placement of the pair before it", pairs.placement is moved_once)
    try:
        Rounds(Placement((), Reserved(), ()), span=0)
        is_empty_step_refused = False
    except BenchError:
        is_empty_step_refused = True
    expect("a step of the rounds of no run is refused", is_empty_step_refused)
    with claim(9, locks) as spanned:
        losses = {core: 0.0 for core in spanned.order}
        losses.update({224: 2200.0, 226: 50.0})
        swapped = reranked(spanned, losses, 10.0, said.append)
        expect(
            f"with no free core in its L3 group, a stolen slot 0 swaps with the core of its group that lost the least, "
            f"and the slot of the other L3 group keeps its core: {swapped.order}",
            swapped.order == (228, 226, 224, *group_a[3:], 240)
            and swapped.cores == spanned.cores
            and "slot 0 takes cpu228 of its L3 group, which lost the least, and cpu224 takes slot 2" in said[-1],
        )
        each = reranked(spanned, {core: 2200.0 for core in spanned.order}, 10.0, said.append)
        expect(
            "a stolen slot 0 stays when each core of its L3 group in the claim lost as much, and a line says so",
            each is spanned and "so slot 0 stays" in said[-1],
        )
    unclaimed = Placement((), Reserved(), ())
    expect(
        "a placement of no claim stays as it is",
        reranked(unclaimed, {224: 2200.0}, 10.0, said.append) is unclaimed,
    )


def exclusion_cases(
    expect: Callable[[str, bool], None],
    claim: Callable[..., contextlib.AbstractContextManager[Placement]],
    work: Path,
    now: float,
    group_a: tuple[int, ...],
    group_b: tuple[int, ...],
) -> None:
    """Check the exclusion of a core by the share of steal of its last runs, and a claim when each core had steal (the
    steal time)."""
    excluded = work / "excluded"
    for minutes in (1, 2, 3):
        record_run(excluded / STEAL_RECORD, 224, 200.0, 10.0, now - 60 * minutes)
    record_run(excluded / STEAL_RECORD, 242, 150.0, 30.0, now - 60)
    record_run(excluded / STEAL_RECORD, 226, 20.0, 30.0, now - 60)
    record_run(excluded / STEAL_RECORD, 228, 10.0, 10.0, now - 60)
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as said:
        with claim(14, excluded) as rest:
            pass
        try:
            with claim(15, excluded):
                is_refused = False
        except BenchError:
            is_refused = True
    expect(
        "a core whose last runs lost more than 0.1 % of their busy time to steal, judged over at least 100 s, is out "
        f"of each claim, and a line names it: {rest.cores}",
        224 not in rest.cores
        and 242 not in rest.cores
        and 226 in rest.cores
        and is_refused
        and "cpu224 is out of the claims: its last 3 runs lost 0.600 % of their busy time to steal" in said.getvalue()
        and "cpu242 is out of the claims: its last 1 run lost 0.150 % of their busy time to steal" in said.getvalue(),
    )
    expect(
        "one tick of steal in one run of 10 s is 0.01 % of the floor of 100 s, so the core stays in the claims",
        228 in rest.cores and "cpu228" not in said.getvalue(),
    )
    idle = work / "idle"
    record_run(idle / STEAL_RECORD, 224, 3920.0, 60.0, now - 3600)
    record_run(idle / STEAL_RECORD, 230, 3920.0, 60.0, now - RECORD_KEEP_S - 60)
    with (
        contextlib.redirect_stdout(io.StringIO()),
        contextlib.redirect_stderr(io.StringIO()) as said,
        claim(15, idle) as kept,
    ):
        pass
    expect(
        "a core that lost steal in its last run stays out after an hour with no run, because an idle core accrues no "
        f"steal, and a run older than the record counts nothing: {kept.cores}",
        224 not in kept.cores
        and 230 in kept.cores
        and "cpu224 is out of the claims: its last 1 run lost 3.920 % of their busy time to steal" in said.getvalue()
        and "cpu230" not in said.getvalue(),
    )
    last = work / "last"
    record_run(last / STEAL_RECORD, 232, 3920.0, 60.0, now - 7200)
    for run in range(CORE_RUNS):
        record_run(last / STEAL_RECORD, 232, 0.0, 10.0, now - 3600 + run)
    load = read_steal_load(last / STEAL_RECORD, now)
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()), claim(16, last) as each:
        pass
    expect(
        f"only the last {CORE_RUNS} runs of a core count, so a stolen run before them puts it out of no claim: "
        f"{load.get(232)}",
        load.get(232) == CoreLoad(0.0, 10.0 * CORE_RUNS, CORE_RUNS) and 232 in each.cores,
    )
    returned = work / "returned"
    record_run(returned / STEAL_RECORD, 224, 3920.0, 60.0, now - 3600)
    record_run(returned / STEAL_RECORD, 242, 150.0, 30.0, now - 3600)
    probed: list[int] = []

    def planted_probe(core: int) -> int | None:
        """Give a planted lost time of the return probe of a core: 95 ms for cpu224, 0.5 ms for cpu242."""
        probed.append(core)
        return {224: 95_000_000, 242: 500_000}.get(core)

    with (
        contextlib.redirect_stdout(io.StringIO()) as told,
        contextlib.redirect_stderr(io.StringIO()) as said,
        claim(15, returned, planted_probe) as first,
    ):
        pass
    load = read_steal_load(returned / STEAL_RECORD, now)
    expect(
        "a return probe of 2 s that lost at most 2 ms brings its core back at once, one that lost more keeps it out, "
        f"and each probe goes into the record: {first.cores}",
        sorted(probed) == [224, 242]
        and 242 in first.cores
        and 224 not in first.cores
        and "cpu242 comes back to the claims: its return probe of 2 s lost 0.500 ms, at most 2 ms" in told.getvalue()
        and "cpu224 stays out of the claims: its return probe of 2 s lost 95.000 ms, more than 2 ms" in said.getvalue()
        and load[242] == CoreLoad(0.5, 2.0, 1, now)
        and load[224].probed_at == now,
    )
    lines = read_text(returned / STEAL_RECORD)
    stamp = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(now))
    strict = run_line_of(f"{stamp} cpu242 1.500 ms 2.000 s probe 1.000 ms")
    expect(
        "the line of a return probe states its length and its bound, and its verdict reads again by its own bound",
        f"{stamp} cpu242 0.500 ms 2.000 s probe 2.000 ms\n" in lines
        and f"{stamp} cpu224 95.000 ms 2.000 s probe 2.000 ms\n" in lines
        and strict is not None
        and strict.is_probe
        and not strict.is_clean_probe
        and run_line_of(f"{stamp} cpu242 0.500 ms 2.000 s probe 2.000") is None
        and run_line_of(f"{stamp} cpu242 0.500 ms 2.000 s probe -1 ms") is None,
    )
    probed.clear()
    with (
        contextlib.redirect_stdout(io.StringIO()),
        contextlib.redirect_stderr(io.StringIO()),
        claim(15, returned, planted_probe) as second,
    ):
        pass
    expect(
        "a core whose return probe failed takes no probe again for 30 min, and the core that came back needs none",
        probed == [] and 242 in second.cores and 224 not in second.cores,
    )
    with (
        contextlib.redirect_stdout(io.StringIO()),
        contextlib.redirect_stderr(io.StringIO()),
        claim(15, returned, planted_probe, lambda: now + PROBE_AGAIN_S + 1) as later,
    ):
        pass
    expect(
        "after 30 min the core whose return probe failed takes its probe again, and it stays out",
        probed == [224] and 224 not in later.cores,
    )
    busy = work / "busy"
    for core in (*group_a, *group_b):
        record_run(busy / STEAL_RECORD, core, 10.0, 60.0, now - 120)
    with contextlib.redirect_stdout(io.StringIO()), claim(9, busy) as nine:
        pass
    expect(
        "each core lost a tick to steal in its last run, under the bound, and a claim of nine cores takes them in "
        f"the order of the claim: {nine.cores}",
        nine.cores == (*group_a, 240),
    )


def self_test() -> int:
    """Check the command line, the list of targets, the choice of the core and the refusal of a build that is absent.

    Returns:
        0 when every case holds, 2 otherwise
    """
    failures: list[str] = []

    def expect(name: str, holds: bool) -> None:
        print(f"  {'ok  ' if holds else 'FAIL'} {name}")
        if not holds:
            failures.append(name)

    expect(
        "no target gives the default set, and the words after -- go to each bench",
        parse(["--", "--iterations", "5"]) == Request(True, False, DEFAULT_TARGETS, ("--iterations", "5")),
    )
    expect(
        "--no-build and two targets",
        parse(["--no-build", "bench_arena", "bench_philox"])
        == Request(False, False, ("bench_arena", "bench_philox"), ()),
    )
    try:
        parse(["--fast"])
        expect("an unknown option is refused", False)
    except BenchError:
        expect("an unknown option is refused", True)
    expect(
        "--cores gives the count of each bench, and --command runs the words after -- with no build",
        parse(["--cores", "2", "bench_arena"]) == Request(True, False, ("bench_arena",), (), CoreCount(2))
        and parse(["--cores", "2", "--command", "--", "python3", "-V"])
        == Request(False, False, (), (), CoreCount(2), ("python3", "-V")),
    )
    expect(
        "each bench gets the directory of the host profiles of the user as a reserved argument",
        host_profile_words({"HOME": "/home/user/"})
        == (HOST_PROFILES_ARGUMENT + "/home/user/.cache/crucible/host-profiles",)
        and host_profile_words({"HOME": "/home/user", "XDG_CACHE_HOME": "/var/cache"})
        == (HOST_PROFILES_ARGUMENT + "/var/cache/crucible/host-profiles",)
        and host_profile_words({"CRUCIBLE_HOST_PROFILE_DIR": "/scratch/profiles/", "HOME": "/home/user"})
        == (HOST_PROFILES_ARGUMENT + "/scratch/profiles",),
    )
    expect(
        "no checked directory gives no reserved argument: no variable, a relative path and a .. part",
        host_profile_words({}) == ()
        and host_profile_words({"HOME": "home/user"}) == ()
        and host_profile_words({"XDG_CACHE_HOME": "/var/../cache"}) == (),
    )
    harness_lines = (REPO_ROOT / HARNESS).read_text(encoding="utf-8").splitlines()

    def harness_values(prefix: str) -> list[str]:
        """Return the value of each line of the harness that starts with the prefix."""
        return [line.removeprefix(prefix).removesuffix(";") for line in harness_lines if line.startswith(prefix)]

    shares = harness_values(SPIN_SHARE_LINE)
    expect(
        f"the harness bounds the loss of a spinning thread by the share of the claim, SHARE_OUT_PCT: {shares}",
        len(shares) == 1 and shares[0].isdigit() and int(shares[0]) == round(100 / SHARE_OUT_PCT),
    )
    clean_counts = harness_values(CLEAN_WINDOWS_LINE)
    window_bounds = harness_values(WINDOW_BOUND_LINE)
    expect(
        f"the harness needs the clean windows of the judgment, CLEAN_WINDOWS, and bounds the loss of a clean window "
        f"by WINDOW_BOUND_US: {clean_counts} {window_bounds}",
        clean_counts == [str(bench_record.CLEAN_WINDOWS)]
        and window_bounds == [str(bench_record.WINDOW_BOUND_US * 1000)],
    )
    control_shares, memory_factors = harness_values(CONTROL_SHARE_LINE), harness_values(CONTROL_MEMORY_LINE)
    expect(
        f"a run is slow as a whole by the bounds of the harness for a window: {control_shares} {memory_factors}",
        len(control_shares) == 1
        and 1 + 1 / int(control_shares[0]) == core_times.ADD_FACTOR
        and memory_factors == [str(core_times.MEMORY_FACTOR)],
    )
    planted_report: dict[str, float | str] = {"name": "push", "p50": 10.0, "p99": 12.0, "max": 20.0}
    planted_round = bench_record.RunRecord(
        "r1", "bench_a", "/tree", "abc", "def", "host", (224,), {}, 1.0, 0, (planted_report,), ()
    )
    with tempfile.TemporaryDirectory(prefix="loop-bench-rounds-") as rounds_work:
        folder = Path(rounds_work)
        complete = rounds_status((planted_round, dataclasses.replace(planted_round, run="r2")), "bench_a", 2, folder)
        short = rounds_status((planted_round,), "bench_a", 2, folder)
        failed = rounds_status((dataclasses.replace(planted_round, exit=3),), "bench_a", 2, folder)
        expect(
            "the rounds give 0 when each report has its copies, 1 for a report that fell short, and the exit of a "
            "round that failed, and each writes its record",
            (complete, short, failed) == (0, 1, 3) and len(list(folder.glob("*.json"))) == 3,
        )
    expect(
        "--rounds gives the clean copies of each report, and with no --rounds each report needs ROUNDS",
        parse(["--rounds", "3", "bench_arena"]).rounds == 3
        and parse(["bench_arena"]).rounds == bench_record.ROUNDS
        and parse(["--command", "--", "python3", "-V"]).rounds == bench_record.ROUNDS,
    )
    for words in (
        ["--cores"],
        ["--cores", "x"],
        ["--cores", "0"],
        ["--command"],
        ["--command", "bench_arena"],
        ["--rounds"],
        ["--rounds", "0", "bench_arena"],
        ["--rounds", "2", "--command", "--", "python3", "-V"],
    ):
        try:
            parse(words)
            expect(f"the command line {words} is refused", False)
        except BenchError:
            expect(f"the command line {words} is refused", True)
    stated = cmake_reader.Target("bench_two", TARGET_TYPE, folder=BENCH_FOLDER, defines=("A", f"{CORES_DEFINE}=2"))
    plain = cmake_reader.Target("bench_one", TARGET_TYPE, folder=BENCH_FOLDER, defines=("A",))
    broken = cmake_reader.Target("bench_bad", TARGET_TYPE, folder=BENCH_FOLDER, defines=(f"{CORES_DEFINE}=two",))
    expect(
        "a bench states its cores with its definition, and a bench with no definition gets one core",
        cores_of_target(stated) == CoreCount(2) and cores_of_target(plain) == ONE_CORE,
    )
    try:
        cores_of_target(broken)
        expect("a definition of the cores that is no count is refused, with the name of the bench", False)
    except BenchError as problem:
        expect(
            "a definition of the cores that is no count is refused, with the name of the bench",
            "bench_bad" in str(problem),
        )
    model = cmake_reader.CodeModel(
        "/source",
        "/build",
        (
            cmake_reader.Target("bench_trace_ring", TARGET_TYPE, folder=BENCH_FOLDER),
            cmake_reader.Target("bench_arena", TARGET_TYPE, folder=BENCH_FOLDER),
            cmake_reader.Target("bench_arena", TARGET_TYPE, folder=BENCH_FOLDER),
            cmake_reader.Target("bench_unmarked", TARGET_TYPE),
            cmake_reader.Target("bench_harness", "STATIC_LIBRARY", folder=BENCH_FOLDER),
            cmake_reader.Target("bench_report", "UTILITY"),
            cmake_reader.Target("bench_philox", TARGET_TYPE, folder=BENCH_FOLDER),
        ),
    )
    expect(
        "the code model gives each executable of the bench folder one time, and no library and no other target",
        bench_targets(model) == ("bench_arena", "bench_philox", "bench_trace_ring"),
    )
    expect(
        "a CPU list gives its sorted CPUs, and an empty list gives none",
        parse_cpu_list("8,0-3\n") == (0, 1, 2, 3, 8) and parse_cpu_list("\n") == (),
    )
    expect(
        "the printed list gives the exact cpus: a run of consecutive cpus as a range, and the even cpus one by one",
        format_cpu_list((0, 1, 2, 3, 8)) == "0-3,8"
        and format_cpu_list(tuple(range(224, 256, 2))) == ",".join(str(cpu) for cpu in range(224, 256, 2))
        and format_cpu_list(()) == "",
    )
    for bad in ("3-1", "a", "1-b"):
        try:
            parse_cpu_list(bad)
            expect(f"the CPU list {bad!r} is refused", False)
        except BenchError:
            expect(f"the CPU list {bad!r} is refused", True)
    with tempfile.TemporaryDirectory(prefix="loop-bench-") as work:
        cpu_root, cgroup_root = Path(work, "cpu"), Path(work, "cgroup")

        def plant(path: Path, text: str) -> None:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="ascii")

        locks = Path(work, "locks")
        # The time of now of the test: 2026-11-16T13:20:00Z, a little after the lines of the record below.
        now = 1794835200.0

        def no_loss(core: int) -> int | None:
            del core
            return 0

        def claim(
            settings: Settings,
            probe: Callable[[int], int | None] = no_loss,
            pause: Callable[[float], None] = time.sleep,
            count: CoreCount = ONE_CORE,
            share: Share = Share.ALONE,
        ) -> contextlib.AbstractContextManager[Placement]:
            return claimed(
                settings,
                count,
                Roots(locks, cpu_root, cgroup_root, stat_file=Path(work, "no-stat")),
                Hooks(probe, pause, lambda: now, lambda core: None),
                share=share,
            )

        for cpu in range(220, 256):
            plant(cpu_root / f"cpu{cpu}" / "topology" / "thread_siblings_list", f"{cpu & ~1}-{cpu | 1}\n")
        plant(cpu_root / "isolated", "\n")
        with claim(Settings("b", "p")) as where:
            expect("with no reservation and no CRUCIBLE_BENCH_CORE, no pin", where == Placement((), Reserved(), ()))
        with claim(Settings("b", "p", "5")) as where:
            expect(
                "with no reservation, CRUCIBLE_BENCH_CORE is the core, and the order of the cores names it",
                where.prefix == (ENV_PROGRAM, f"{ORDER_VARIABLE}=5", "taskset", "-c", "5") and where.order == (5,),
            )
        try:
            with claim(Settings("b", "p", "cpu5")):
                expect("a CRUCIBLE_BENCH_CORE that is no CPU number is refused", False)
        except BenchError as problem:
            expect("a CRUCIBLE_BENCH_CORE that is no CPU number is refused", "CRUCIBLE_BENCH_CORE" in str(problem))
        try:
            with claim(Settings("b", "p", "5"), count=CoreCount(2)):
                expect("a claim of two cores on the one core of CRUCIBLE_BENCH_CORE is refused", False)
        except BenchError as problem:
            expect(
                "a claim of two cores on the one core of CRUCIBLE_BENCH_CORE is refused",
                "CRUCIBLE_BENCH_CORE" in str(problem) and "2 cores" in str(problem),
            )
        plant(
            cgroup_root / "bad.slice" / "cpuset.cpus.partition",
            "root invalid (Cpu list in cpuset.cpus not exclusive)\n",
        )
        plant(cgroup_root / "bad.slice" / "cpuset.cpus.effective", "0-3\n")
        plant(cgroup_root / "reserved.slice" / "cpuset.cpus.partition", "root\n")
        plant(cgroup_root / "reserved.slice" / "cpuset.cpus.exclusive.effective", "224-255\n")
        with claim(Settings("b", "p", "5")) as where:
            expect(
                "a valid partition is the reservation, and the kernel's invalid one is not",
                where.reserved == Reserved(tuple(range(224, 256)), "partition", "reserved.slice"),
            )
            expect(
                "a partition starts the bench in its slice, on the lowest CPU of a full SMT group",
                where.cores == (224,)
                and "--slice=reserved.slice" in where.prefix
                and where.prefix[-2:] == ("-c", "224")
                and where.command(("bench",))[-1] == "bench",
            )
            launched = where.command(tuple(caps.wrapped(("bench",))))
            expect(
                "the launcher comes after the sudo of a partition, which clears the ambient set",
                launched.index(str(caps.LAUNCHER)) > launched.index("sudo") and launched[-1] == "bench",
            )
        plant(cgroup_root / "reserved.slice" / "cpuset.cpus.exclusive.effective", "225-255\n")
        expect(
            "a half SMT group is skipped, so each core has an idle sibling",
            cores_of(read_reserved("", cpu_root, cgroup_root), cpu_root)[:2] == (226, 228),
        )
        plant(cgroup_root / "other.slice" / "cpuset.cpus.partition", "isolated\n")
        plant(cgroup_root / "other.slice" / "cpuset.cpus.exclusive.effective", "220-223\n")
        try:
            read_reserved("", cpu_root, cgroup_root)
            expect("two partitions with no CRUCIBLE_BENCH_SLICE are refused", False)
        except BenchError as problem:
            expect("two partitions with no CRUCIBLE_BENCH_SLICE are refused", "CRUCIBLE_BENCH_SLICE" in str(problem))
        expect(
            "CRUCIBLE_BENCH_SLICE chooses one of two partitions",
            read_reserved("other.slice", cpu_root, cgroup_root).cpus == (220, 221, 222, 223),
        )
        both = Path(work, "cgroup-both")
        plant(both / "bench.slice" / "cpuset.cpus.partition", "isolated\n")
        plant(both / "bench.slice" / "cpuset.cpus.exclusive.effective", "224-255\n")
        plant(cpu_root / "isolated", "224-255\n")
        printed = io.StringIO()
        with contextlib.redirect_stderr(printed):
            agreed = read_reserved("", cpu_root, both)
        expect(
            "a valid partition wins over the isolated file, and the same cpus print nothing",
            agreed == Reserved(tuple(range(224, 256)), "partition", "bench.slice") and not printed.getvalue(),
        )
        plant(cpu_root / "isolated", "220-227\n")
        printed = io.StringIO()
        with contextlib.redirect_stderr(printed):
            differed = read_reserved("", cpu_root, both)
        expect(
            "a partition and an isolated file that differ give the partition and print the two lists",
            differed.source == "partition" and "[220, 221" in printed.getvalue() and "[224, 225" in printed.getvalue(),
        )
        refused = Path(work, "cgroup-refused")
        plant(refused / "bench.slice" / "cpuset.cpus.partition", "isolated invalid (Cpu list is not exclusive)\n")
        plant(refused / "bench.slice" / "cpuset.cpus.exclusive.effective", "224-255\n")
        expect(
            "a partition that the kernel refuses gives the isolated file",
            read_reserved("", cpu_root, refused) == Reserved(tuple(range(220, 228)), "isolated"),
        )
        # The cases of the isolated file alone, with no partition.
        cgroup_root = Path(work, "cgroup-none")
        with claim(Settings("b", "p"), share=Share.SHARED) as where:
            expect(
                "isolcpus with no partition: taskset alone puts the bench on its core",
                where.reserved.source == "isolated" and where.cores == (220,) and "sudo" not in where.prefix,
            )
            with claim(Settings("b", "p"), share=Share.SHARED) as second:
                expect("two shared claims at the same time take two cores", second.cores == (222,))
        expect(
            "a sysfs with no L3 cache gives one group of each core",
            cache_groups((220, 222, 224, 226), cpu_root) == ((220, 222, 224, 226),),
        )
        lost_ns = round(probe_bound_ns()) + 1
        with (
            contextlib.redirect_stderr(io.StringIO()) as said,
            claim(Settings("b", "p"), lambda core: lost_ns if core == 220 else 0) as where,
        ):
            pass
        expect(
            "a core whose probe lost more than 0.2 % of its time is skipped, and a line names it",
            where.cores == (222,) and "cpu220 lost 2.00 ms of a busy loop of 1 s" in said.getvalue(),
        )
        with claim(Settings("b", "p"), lambda core: lost_ns - 1) as where:
            expect("a core whose probe lost at most 0.2 % of its time is taken", where.cores == (220,))
        probed: list[int] = []

        def lost_on_222(core: int) -> int | None:
            probed.append(core)
            return lost_ns if core == 222 else 0

        with (
            contextlib.redirect_stderr(io.StringIO()),
            claim(Settings("b", "p"), lost_on_222, count=CoreCount(2)) as where,
        ):
            pass
        expect(
            "a claim of two cores probes each core, and a core that lost too much does not join it",
            where.cores == (220, 224) and probed == [220, 222, 224] and where.prefix[-2:] == ("-c", "220,224"),
        )
        try:
            with contextlib.redirect_stderr(io.StringIO()), claim(Settings("b", "p"), lambda core: lost_ns):
                expect("a claim is refused when each core lost too much in its probe", False)
        except BenchError as problem:
            expect("a claim is refused when each core lost too much in its probe", "0.2 %" in str(problem))
        expect(
            "a probe of a core that the thread cannot run on gives no answer, and a short probe of an allowed core "
            "gives a loss of zero or more",
            probe_lost(1 << 20, 0.001) is None
            and (probe_lost(min(os.sched_getaffinity(0)), 0.01) or 0) >= 0
            and probe_bound_ns() == 2e6,
        )

        with (
            claim(Settings("b", "p"), share=Share.SHARED) as one,
            claim(Settings("b", "p"), share=Share.SHARED) as two,
            claim(Settings("b", "p"), share=Share.SHARED) as three,
        ):
            expect(
                "three shared claims of one core on four cores have the fourth one as their setup core, and the words of each "
                f"placement name it: {one.setup} {two.setup} {three.setup}",
                (one.cores, two.cores, three.cores) == ((220,), (222,), (224,))
                and one.setup == two.setup == three.setup == 226
                and f"{SETUP_VARIABLE}=226" in three.prefix
                and three.prefix.index(ENV_PROGRAM) < three.prefix.index("-c"),
            )
            try:
                with claim(Settings("b", "p"), pause=stop_waiting, share=Share.SHARED):
                    expect("a claim waits while other holders have each core, and takes no setup core", False)
            except Waited:
                expect("a claim waits while other holders have each core, and takes no setup core", True)
        with claim(Settings("b", "p"), count=CoreCount(4), share=Share.SHARED) as each:
            expect(
                "a shared claim of each reserved core has no setup core, and its words name none",
                each.setup is None and not any(SETUP_VARIABLE in word for word in each.prefix),
            )
        with claim(Settings("b", "p"), count=CoreCount(4)) as each:
            expect(
                f"a claim that is alone and uses each core of its group gives the role to its last slot: {each.setup}",
                each.setup == each.order[-1] == 226 and f"{SETUP_VARIABLE}=226" in each.prefix,
            )
        stat = Path(work, "stat")
        plant(stat, "cpu  9 0 9 9 0 0 0 7 0 0\ncpu220 1 2 3 4 5 6 7 8 0 0\ncpu222 1 2 3 4 5 6 7 x 0 0\n")
        expect(
            "the steal column of a CPU reads, and a CPU with no line or no number reads as None",
            read_steal_ticks(220, stat) == 8
            and read_steal_ticks(222, stat) is None
            and read_steal_ticks(224, stat) is None,
        )
        expect(
            "the steal ticks of the cores of a claim read one by one",
            read_steals((220, 222, 224), stat) == {220: 8, 222: None, 224: None},
        )
        ticks = bench_record.SOURCE_TICKS
        clocked = bench_record.SOURCE_CLOCK
        line, is_valid = steal_verdict((220,), stolen_ms_of({220: 8}, {220: 8}), ticks)
        expect(
            f"a run with no steal tick is valid, and its line says that the clock did not read: {line}",
            is_valid and "0 ticks" in line and bench_record.TICKS_NOTE in line,
        )
        line, is_valid = steal_verdict((224,), stolen_ms_of({224: 8}, {224: 11}), ticks)
        expect("a run with steal time is not valid, and its line says so", not is_valid and "NOT VALID" in line)
        line, is_valid = steal_verdict((224, 226), stolen_ms_of({224: 8, 226: 3}, {224: 8, 226: 5}), ticks)
        expect(
            "a run with steal time on one core of two is not valid, and its line names that core",
            not is_valid and "NOT VALID" in line and "cpu226" in line and "cpu224" not in line,
        )
        line, is_valid = steal_verdict((224,), stolen_ms_of({224: 8}, {224: 11}), ticks, has_readings=True)
        expect(
            "a run whose reports read the steal of their sampled loops is valid by the steal of the run, and its line "
            "says that the reports judge it",
            is_valid and "cpu224 30 ms" in line and "steal of its own sampled loop" in line,
        )
        expect("a run with no pin is valid, with no steal time", steal_verdict((), {}, ticks)[1])
        # The ticks of a core that idled grew by 2 at the first tick of the run, and the steal clock of the same run
        # read 0.050 ms: the clock judges, and the run is valid.  A clock of 0.150 ms on one core passes the bound of
        # one clean window, 0.1 ms, and the run is not valid.
        stolen, source = steal_of_run({224: 8}, {224: 10}, {224: 1000.0}, {224: 1000.05})
        line, is_valid = steal_verdict((224,), stolen, source)
        expect(
            f"a run whose ticks grew and whose steal clock stayed under 0.1 ms is valid by the clock: {line}",
            source == clocked and is_valid and "0.050 ms at most on one core" in line,
        )
        stolen, source = steal_of_run({224: 8}, {224: 8}, {224: 1000.0}, {224: 1000.15})
        line, is_valid = steal_verdict((224,), stolen, source)
        expect(
            f"a run whose steal clock passed 0.1 ms on one core is not valid, by the clock: {line}",
            source == clocked and not is_valid and "cpu224 0.150 ms" in line and "by the steal clock" in line,
        )
        stolen, source = steal_of_run({224: 8}, {224: 10}, {224: 1000.0}, None)
        expect(
            "a run whose steal clock did not read at its end takes the ticks",
            source == ticks and stolen == {224: 2 * tick_ms()},
        )
        expect(
            "the lines of the tool give the steal clock of each core in ms, and a torn core gives no reading",
            clock_of_lines("cpu224 1500000\ncpu226 20\n", (224, 226)) == {224: 1.5, 226: 2e-05}
            and clock_of_lines("cpu224 1500000\ncpu226 torn\n", (224, 226)) is None
            and clock_of_lines("", (224,)) is None,
        )
        record = locks / STEAL_RECORD
        record_run(record, 220, 4.0, 30.0, 1794835123.0)
        record_run(record, 220, 6.0, 30.0, 1794835124.0)
        record_run(record, 224, 30.0, 50.0, 1794835125.0)
        with open(record, "a", encoding="ascii") as handle:
            handle.write("a line that does not read\n")
            handle.write("2026-11-16T13:18:50Z cpu226 40 ms\n")
        load = read_steal_load(record, now)
        expect(
            "the record holds the date in UTC, the core, the steal time and the wall time of each run, and a bad line "
            "or a line of the form with no wall time counts nothing",
            read_text(record).splitlines()[0] == "2026-11-16T13:18:43Z cpu220 4.000 ms 30.000 s"
            and load == {220: CoreLoad(10.0, 60.0, 2), 224: CoreLoad(30.0, 50.0, 1)}
            and abs(load[220].share_pct - 10.0 / 600.0) < 1e-12
            and abs(load[220].judged_pct - 10.0 / 1000.0) < 1e-12,
        )
        aged = Path(work, "aged.txt")
        record_run(aged, 230, 20.0, 10.0, now - RECORD_KEEP_S - 1)
        record_run(aged, 232, 20.0, 10.0, now - RECORD_KEEP_S + 1)
        expect(
            "a line older than the record counts nothing, and an old line of the record counts",
            read_steal_load(aged, now) == {232: CoreLoad(20.0, 10.0, 1)},
        )
        expect(
            "the rank of a core: a low share first, then no run in the record, then a raised share",
            rank_of(220, load, {}) == (False, 0, RANK_LOW, 10.0 / 600.0, 220)
            and rank_of(222, load, {}) == (False, 0, RANK_UNKNOWN, 0.0, 222)
            and rank_of(224, load, {})[:3] == (True, 0, RANK_RAISED),
        )
        with claim(Settings("b", "p"), share=Share.SHARED) as where:
            expect("a claim tries the core of a low share first", where.cores == (220,) and where.record == record)
            with (
                claim(Settings("b", "p"), share=Share.SHARED) as second,
                claim(Settings("b", "p"), share=Share.SHARED) as third,
            ):
                expect(
                    "the cores of no run in the record come next, and the core of a raised share is the setup core of "
                    f"each claim: {where.setup} {second.setup} {third.setup}",
                    second.cores == (222,)
                    and third.cores == (226,)
                    and where.setup == second.setup == third.setup == 224,
                )
        with claim(Settings("b", "p"), count=CoreCount(4)) as each:
            expect(
                "a claim of each core puts the core of a raised share last",
                each.order == (220, 222, 226, 224),
            )
        noted = Path(work, "noted.txt")
        note_runs(Placement((226, 228), Reserved(), (), noted), stolen_ms_of({226: 5, 228: 1}, {226: 7, 228: 4}), 5.0)
        note_runs(Placement((226,), Reserved(), (), noted), stolen_ms_of({226: 7}, {226: 7}), 5.0)
        note_runs(Placement((226,), Reserved(), ()), stolen_ms_of({226: 5}, {226: 9}), 5.0)
        expect(
            "a run on a claim adds one line for each core of the claim, also with no steal, and a run of no claim adds "
            "none",
            read_steal_load(noted) == {226: CoreLoad(2 * tick_ms(), 10.0, 2), 228: CoreLoad(3 * tick_ms(), 5.0, 1)},
        )
        clock_noted = locks / "clock-noted.txt"
        note_runs(Placement((226,), Reserved(), (), clock_noted), {226: 0.075}, 5.0)
        expect(
            "a line of the steal clock keeps its microseconds in the record, and the load reads them back",
            read_steal_load(clock_noted) == {226: CoreLoad(0.075, 5.0, 1)}
            and " cpu226 0.075 ms 5.000 s" in read_text(clock_noted),
        )
        pruned = Path(work, "pruned.txt")
        old_line = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(now - RECORD_KEEP_S - 60)) + " cpu230 0 ms 1.000 s\n"
        with open(pruned, "w", encoding="ascii") as handle:
            handle.write(old_line * (RECORD_PRUNE_BYTES // len(old_line) + 1))
        record_run(pruned, 232, 0.0, 1.0, now)
        expect(
            "a write past RECORD_PRUNE_BYTES keeps only the lines of the last day",
            read_text(pruned).splitlines()
            == [time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(now)) + " cpu232 0.000 ms 1.000 s"],
        )
        l3_cases(expect, plant, Path(work, "l3"), now)
        scaled, kept_free = scale_placement(1, Reserved())
        expect(
            f"a scale run on this host takes a CPU that it keeps free as its setup core: {scaled.order} {scaled.setup}",
            scaled.setup in kept_free
            and scaled.setup not in scaled.order
            and f"{SETUP_VARIABLE}={scaled.setup}" in scaled.prefix,
        )
        expect("a build with no reply of the cache runs each bench with no capabilities", not uses_launcher(Path(work)))
        try:
            run(Path(work), parse([]), Settings("absent", DEFAULT_PRESET))
            expect("a build directory that is not configured is refused", False)
        except BenchError as problem:
            expect("a build directory that is not configured is refused", "not configured" in str(problem))

    if failures:
        print(f"loop bench --self-test: FAILED, {len(failures)} case(s) did not hold")
        return 2
    print("loop bench --self-test: every case holds.")
    return 0


def stopped_in_order(body: Callable[[], int]) -> int:
    """Run the body of a command, and end a stop signal after the program of its run (the end of a run).

    Args:
        body: The command, which gives its exit status

    Returns:
        The exit status of the body, or 130 when a signal stopped it
    """
    try:
        with heavy.stop_signals_handled(signal.default_int_handler):
            return body()
    except KeyboardInterrupt:
        warn("a signal stopped the command.  Its program ended first, and the run has no record")
        return heavy.SIGNAL_EXIT_BASE + signal.SIGINT


def main(argv: list[str]) -> int:
    """Run one command of `loop bench`, whose program ends before the locks of its cores do (the end of a run).

    Args:
        argv: The words after `loop bench`

    Returns:
        The exit status
    """
    return stopped_in_order(lambda: run_words(argv))


def run_words(argv: list[str]) -> int:
    """Run the benches, list the targets, print the usage or run the self-test.

    Args:
        argv: The words after `loop bench`

    Returns:
        The exit status
    """
    if argv == ["--self-test"]:
        return self_test()
    if argv[:1] in (["-h"], ["--help"]):
        print(__doc__)
        return 0
    if argv[:1] == ["--compare"]:
        if len(argv) != 3:
            print("\033[1;31m✗ usage: loop bench --compare RUN_A RUN_B\033[0m", file=sys.stderr)
            return 2
        return bench_compare.compare_main(argv[1], argv[2])
    if argv[:1] == ["--ab"]:
        try:
            ab_request = parse_ab(argv[1:])
        except BenchError as problem:
            print(f"\033[1;31m✗ {problem}\033[0m", file=sys.stderr)
            return 2
        try:
            return run_ab(REPO_ROOT, ab_request, Settings.from_environment())
        except (BenchError, proc.ToolFailed) as problem:
            print(f"\033[1;31m✗ {problem}\033[0m", file=sys.stderr)
            return 1
    if argv[:1] == ["--scale"]:
        try:
            scale_request = bench_scale.parse_scale(argv[1:])
        except bench_scale.ScaleError as problem:
            print(f"\033[1;31m✗ {problem}\033[0m", file=sys.stderr)
            return 2
        try:
            return run_scale(REPO_ROOT, scale_request, Settings.from_environment())
        except (BenchError, proc.ToolFailed) as problem:
            print(f"\033[1;31m✗ {problem}\033[0m", file=sys.stderr)
            return 1
    try:
        request = parse(argv)
    except BenchError as problem:
        print(f"\033[1;31m✗ {problem}\033[0m", file=sys.stderr)
        return 2
    try:
        return run(REPO_ROOT, request, Settings.from_environment())
    except (BenchError, proc.ToolFailed) as problem:
        print(f"\033[1;31m✗ {problem}\033[0m", file=sys.stderr)
        return 1
