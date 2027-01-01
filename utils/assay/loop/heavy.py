"""heavy — the slot pool of the build host, the lock of an exclusive heavy step, and the jobs that the memory gives.

Pool
    Each heavy job of the host takes its jobs from one pool of slots.  A
    heavy job is a configuration of a run of the gate, a `loop test` with no
    jobserver, or a command of `loop heavy`.  The pool is the directory
    POOL_NAME of the work root of assay.core.cache, with one file for each
    slot.  The variable POOL_VARIABLE moves the pool to a different
    directory (private_pool()).  A self-test that starts `loop test` holds a
    private pool, because the gate runs it in a lease of the gate (the
    priority of the gate).  The leases of the gate can hold each slot of the
    host, and their jobs then wait for the test, so a lease of the test in
    the pool of the host waits for ever.  The pool has SLOTS_PER_CPU slots
    for each CPU of the process.  A
    process holds a slot with an exclusive lock of flock(2) on the file of
    the slot.  The kernel frees the lock when the process ends, also on
    SIGKILL, so a slot never stays lost.  No daemon owns the slots.

    A lease is the slots of one job (leased()).  Its cap is the slice of
    the caller, with SLICE as the usual value, the size of the pool, and the
    jobs that the memory holds (the memory).  A capped lease has its cap as
    its most slots (the burst), so it never grows past its cap.  The lease of
    a command is capped (step_leased()): `loop heavy -j N`, `loop test -j N`
    and the nightly and release entries take at most N slots, because the
    owner gives each job at most its -j slots.  The vessel of the gate is
    capped too, because its large compiles must not take the memory of a
    quiet host (the vessel of assay.loop.gate).  Each other lease of the
    gate bursts: its most slots are the size of the pool, or the jobs of
    the memory at the smallest memory of a job that the lease gets
    (later_gb of leased()).  One run of the gate holds main, and each other
    heavy job waits for it, so it may take the slots that no different lease
    wants.  The lease waits until
    one slot is free, and it takes at most START_SLOTS free slots.  It makes
    a jobserver of its burst with one token for each slot less one
    (assay.core.jobserver, the server).  Its job gives MAKEFLAGS of that
    jobserver to each command.  A thread of the lease (the pump) looks at
    the idle tokens of the FIFO each TICK_S seconds (the valve):
      * No idle token: the job uses each slot, and the lease is hungry.
        The pump doubles the slots, with the free slots, the memory and the
        room of the host as limits (the load).  It grows to the burst while
        no different lease waits that it makes room for, and to the cap
        else.  A lease waits when it is hungry and holds less than its cap.
        A lease of the gate makes room only for a lease of the gate (the
        priority of the gate).
      * A different lease waits: the pump pulls each idle token above the
        cap at once.  A lease then grows past its cap only on slots that no
        different lease wants, and no lease keeps a slot that it does not
        use.
      * A different hungry lease of the same class holds less than its fair
        share: the pump pulls each idle token above its own fair share at
        once, and it does not grow above that share.  The fair share of a
        lease is the slots that its class can share times the weight of
        the lease, divided by the sum of the weights of the leases of the
        class.  A lease has the weight 1, unless its caller gives a larger
        weight (the weight).  The leases of the gate share each slot of the
        pool, at most the runnable limit (Pool.gate_slots, the load), and
        they share the memory budget by the same weights.  The share of a
        lease is the smaller of the two.  On 2026-12-26, five leases that
        started first reserved the whole budget of a round that compiled
        each unit.  The build with the longest compiles of the round then
        held two slots for minutes.  The
        other leases share the slots that they hold, and the slots that the
        memory budget and the room of the host still give them
        (shared_slots()).  So many leases on a pool that the memory stops far
        below its size still get equal parts.
      * Idle tokens for IDLE_TICKS ticks: the pump pulls them, with one
        slot as the minimum, and it frees their slots.  It does not grow
        for HOLDOFF_S seconds after that.  A build whose compiles the farm
        places has a larger minimum (the first look of Ninja).
    The pump pulls only idle tokens, so it never stops a job that runs.  A
    lease that must give slots back waits on the FIFO between two ticks.  It
    pulls a token that a child gives back before the child takes it again.
    Each lease writes its slots, its cap, its hunger, its class, its weight
    and the memory of one job into a marker file in the directory
    LEASES_NAME of the pool, which it locks.  A marker with no lock is the
    marker of a process that ended, and a reader removes it.  A marker that
    does not read as four to six numbers counts as a lease of the weight 1
    of the class of the reader that does not wait (parsed_marker()).

Lent slots
    A compile of a lease can wait for a place, and it can run on a second
    host (assay.loop.farm).  Its process keeps its slot, because the build
    tool gave it a token, and it tells the jobserver of the lease (the lent
    slots of assay.core.jobserver).  Such a job uses no CPU and no memory of
    this host.  So the pump counts the used slots of a lease: the slots that it
    holds, less the lent ones.  The fair share, the cap, the room and the
    memory budget compare the used slots.  The lease then gets one more
    slot for each one that it lent, and the build starts one more job here.
    The marker holds the count of the used slots, so a reader needs no
    other number, and a tree with older code reads it too.  The slots of the
    pool stay the bound of all jobs, here and there.

First look of Ninja
    Ninja 1.13.0 looks for a free token when it starts and when one of its
    jobs ends, and at no other time.  A configure step before the build
    leaves the tokens idle, so the pump pulled them down to one.  Ninja then
    started one compile, and it started no other one until that compile
    ended.  In a round of 2026-12-26, one compile of 230 s held the build of
    the benches in this way.  So a lease of a build whose compiles the farm
    places (assay.loop.farm) takes PLACED_PART of the pool at once, and it
    keeps these slots until the build ends, also while they are idle and also
    above its cap and its fair share (Lease.least).

    The desk of the farm knows a compile only when Ninja starts it.  With the
    slots of the cap alone, 64 long compiles held a build, and no small one
    started.  PLACED_PART gives one slot for each CPU, and Ninja starts at
    most as many compiles of one build (cmake/JobPools.cmake).  So more slots
    start no more compiles.

    The desk bounds the compiles that run, so these slots start no more of
    them.  Such a lease also never uses more slots than these (most_used()).
    A compile that waits is no runnable task, so the room of the host does
    not stop the growth.  On 2026-12-26, two parse builds held more than 600
    slots each with compiles that only waited.

    The marker of such a lease shows almost none of the memory that its
    compiles hold.  So the lease counts as hungry until its build ends, and
    each lease that is not of the gate then keeps one job (the priority of
    the gate).  The leases of the gate read the memory of the farm, and they
    do not count that hunger.

Weight
    A job whose length sets the length of a larger job can take a weight
    above 1.  An example is the run of ALWAYS of the gate, which has about
    half of the work of a round (ALWAYS_WEIGHT of assay.loop.gate).
    The weight multiplies the fair share of the lease in its class, and the
    caller gives the lease a cap of its slice times the weight.  The weight
    changes no priority between the classes, and it changes no limit of
    the memory.

    The leases of a run of the gate (leased() with is_gate) go first.  One
    run of the gate at a time holds main, and each other heavy job of the
    host waits for it.  While a lease of the gate is hungry, the other
    leases use only the quiet part of the host (Lease.quiet_room()):
      * They grow while the host has fewer runnable tasks than
        QUIET_PER_CPU for each CPU, and while their reservations are below
        QUIET_MEMORY_PART of the memory budget.
      * Above one of the two limits, a lease does not grow, and it gives
        each idle token above one at once.  So it always runs, with one job
        as the least.
    A run of the gate has a lease that is hungry for nearly all of its time,
    and one long test can be its last work.  On 2026-12-30, nine builds held
    one job each in that time, on a host with 210 idle CPUs.
    A lease of the gate makes room only for a different lease of the gate:
    a different lease that waits does not hold it at its cap, and it gets
    no idle token of it.  A lease of the gate waits when it is hungry and
    holds less than its cap and less than the fair share of the leases of
    the gate.  The leases of the gate share the pool fairly among
    themselves.

    A token that a child holds when SIGKILL ends it does not come back to
    the FIFO.  The job then runs one job less, and the lease keeps the
    slot of that token until it ends.

Load
    A slot is not a CPU.  A test that waits for its children holds a slot
    and no CPU, so the pool has SLOTS_PER_CPU slots for each CPU.  But a
    compile uses its CPU for all of its time, and one token can run many
    tasks: ctest takes exactly one token for each test, also for a test
    with the property PROCESSORS, and a test can start a pool of
    compilers.  On 2026-11-19 the leases of a run of the gate held 271
    slots, and 290 to 400 tasks of the host were runnable.  Thus a lease
    also grows only into the room of the host: the runnable limit of the
    pool less the runnable tasks of the host (room_of()).  The runnable
    tasks are the fourth field of /proc/loadavg (runnable_tasks()), and
    the runnable limit of the pool of the host is RUNNABLE_PER_CPU tasks
    for each CPU of the process.
      * The pump keeps a moving average of the runnable tasks over
        RUNNABLE_WINDOW_S seconds.  The room is the limit less the larger
        of the average and the last read.  The jobs of a growth then show
        in the next read, and a dip of one read does not open the room.
      * A lease takes its part of the room: the room divided among the
        hungry leases with the lease itself, rounded up.  A lease of the
        gate counts only the hungry leases of the gate, because no other
        lease grows while a lease of the gate is hungry.  Two leases then
        seldom take the same room.
      * A lease of the gate below its fair share grows to that share with no
        room too, and each lease of the gate above its share gives slots back
        to it.  The shares together are at most the runnable limit, so the
        host has more tasks than the limit only until the slots moved.  On
        2026-12-26, the leases that started first took all of the room.  The
        lease with half of the work of the round then held one slot for 35 s.
      * A lease starts with at most the room, and with one slot as the
        least.
      * The room limits only a start and a growth.  A lease always takes
        its first slot, and the pump pulls no token that a job holds.  Idle
        tokens go back to the pool as before.  A lease that the room stops
        is hungry, so the other leases give a lease of the gate that the
        room stops their idle tokens (the priority of the gate).  On a quiet host the room is large, and the pool grows to
        each of its slots as before.
    A planted pool and a private pool have no runnable limit, so the
    leases of a test do not change with the load of the host.

Lock
    The work trees of one repository share the build host, and a large
    virtual machine of the owner shares it too.  A lease holds the lock of
    the file LOCK_FILE of the main work tree in the shared mode, so the
    leases run at the same time.  An exclusive heavy step, such as a step of
    `loop nightly`, holds an exclusive lock on that file.  No lease then
    runs at the same time as it (the turnstile).  The main work
    tree is the parent of the git directory that each work tree of the
    repository shares.  Each work tree then finds the same file.  The lock is
    a lock of flock(2), as the program flock(1) takes it.  A heavy step of
    this module and a step that flock(1) runs on the same file then keep each
    other apart.  The kernel removes the lock when the process ends, also on
    a signal.

    Two hosts can share the repository on NFS, and each host has its own CPUs
    and its own memory.  So the lock files stand in HOST_DIR, which has the
    name of the host, and a job of one host never waits for a job of the
    other one.  An NFS client gives a shared lock only to a file that is open
    for reads, and an exclusive lock only to a file that is open for writes.
    A local file system has no such rule.  So each file here is open for the
    mode of its lock.

    A child of a holder does not share the lock of its parent.  The child
    opens the file again, and flock(2) sees a different open file.  A child
    that asks for the lock then waits for its parent, and the parent waits
    for the child.  For this reason, a holder whose command can ask for a
    lease gives that command MAKEFLAGS of a jobserver.  `loop heavy` does
    this for each command (the command of a step), and the tests job of
    `loop nightly` does it for `loop test`.  `loop test` with such a
    jobserver takes no lease (assay.loop.affected, the jobserver).

Priority of the gate
    The gate of `loop land` is the one serial path of each landing
    (assay.loop.land).  All work trees of the host wait for it, because no
    change gets on main before the gate accepts it.  A heavy step of a work
    tree only makes its own work shorter.  For this reason, the gate goes
    first.  A session of the gate holds a lock of flock(2) in the shared
    mode on the file GATE_FILE for all of its batch (gate_session()), so the
    sessions of the lanes of the gate run at the same time.  That file is
    adjacent to LOCK_FILE.  A heavy step that is not a step of the gate
    takes that lock in the exclusive mode and frees it immediately.  Then it
    waits for LOCK_FILE, and it holds nothing while it waits.  The session
    then gets its lock with no wait.  When the step gets LOCK_FILE, it looks
    again.  When a session started while it waited, it frees LOCK_FILE and
    waits for the session to end.  A step that started before the session
    continues to its end, and the gate waits for it.  The steps of the gate
    do not look at GATE_FILE.  The kernel frees the lock of a session that
    ends, also on a signal.

Turnstile
    An exclusive heavy step goes before each new lease (writer preference).
    The step and each new lease pass the file TURN_FILE, which is adjacent
    to LOCK_FILE.  The step holds an exclusive lock of TURN_FILE while it
    waits for its exclusive lock of LOCK_FILE, and it frees TURN_FILE when it
    gets LOCK_FILE.  A new lease holds TURN_FILE only while it waits for its
    shared lock of LOCK_FILE.  So a waiting step stops each new lease, and it
    waits only for the leases that run.  A lease that waits behind a running
    step holds TURN_FILE, and the next step then waits for that lease.  The
    steps and the leases then take turns, and neither one waits for ever.

Quiet window
    A bench of many threads needs a host with no other heavy job
    (quiet_window()).  The scale mode of `loop bench` takes such a window.
    The window is an exclusive hold of LOCK_FILE with two bounds, so it never
    stops the work of the host for long:
      * It waits for its start for at most wait_s seconds.  While a session
        of the gate runs, it holds nothing, so the gate and each lease go on.
      * It then passes the turnstile, and no new lease starts.  It waits for
        the end of the leases that run for at most drain_s seconds.  When a
        session of the gate starts in that time, the window frees the
        turnstile and waits for the session again.
    A window that does not start in its bounds is refused with the reason
    (WindowRefused), and it holds nothing.  The other heavy jobs wait only for
    the drain and for the block.  The kernel frees the locks when the process
    ends, also on a signal.

Command of a step
    `loop heavy` holds a lease of at most -j slots (step_leased()) in its own process, on
    descriptors that the command does not get (the pool).  A process that
    the command starts and that continues after it then does not keep the
    slots.  The command gets MAKEFLAGS of the jobserver of the lease, and
    the variable STEP_VARIABLE.  It does not get the variable
    BUILD_PARALLEL_VARIABLE, because `cmake --build` gives ninja -j from it,
    and ninja obeys the jobserver only with no -j.  So `loop heavy -j 32 --
    cmake --build build` builds in the lease, and `loop heavy -j 32 --
    ctest --test-dir build -j 32` tests in it.  ctest obeys the jobserver
    also with -j.  The gate of `loop land` takes a lease for
    each configuration.  A landing in an exclusive heavy step then waits
    for itself, and `loop land` refuses to run with that variable
    (assay.loop.land, the lock of a heavy step).

    A command that needs the whole host reads the value of STEP_VARIABLE.  A
    step of `loop nightly` runs under heavy_lock() of its entry and gets
    HOST_STEP_VALUE, so the host is already its own (is_host_step()).  A
    command in a lease gets STEP_VALUE and shares the host.

Stop of a command
    The command runs in a process group of its own (assay.core.proc).  A
    signal to `loop heavy`, such as the SIGTERM of timeout(1), does not
    reach it.  So `loop heavy` handles each signal of STOP_SIGNALS: it sends
    SIGINT to the group of the command, as a terminal does.  Ninja then ends
    its compiles and removes their partial outputs.  A group that does not
    end after STOP_GRACE_S gets SIGKILL.  `loop heavy` exits with 128 plus
    the number of the signal.  `loop test` handles the same signals as an
    interrupt of the terminal.

Lock of a build directory
    Ninja takes no lock, so two builds of one build directory at the same
    time write the same outputs, and a linker can read a file that the other
    build cuts.  A command of `loop heavy` with `cmake --build DIR` or `ninja
    -C DIR`, and the build of `loop test DIR`, hold an exclusive lock of
    flock(2) on BUILD_LOCK_NAME in DIR (build_lock()).  A second build writes
    one line and waits, and it holds no slot while it waits.
    The command gets the descriptor of the lock.  So the lock lives as long
    as any process of the build that keeps the descriptor, also after a
    SIGKILL of `loop heavy`.  The variable BUILD_LOCKS_VARIABLE names the
    directories whose lock a parent holds, so a build inside such a command
    takes no second lock and does not wait for itself.

Memory
    While heavy_step() holds the lock, it reads one time the memory that the
    host keeps available.  The available memory is the free memory of the
    budget (available_gb()).  The step keeps RESERVE_GB for the host,
    and it gives GB_PER_JOB of the remaining memory to each job.  The job
    count is the smaller of the count of the caller and the count of the
    memory, with a minimum of one (jobs_for_memory()).  The step writes the
    available memory and the two counts.  When the step cannot read the
    file, it gives the job count of the caller, and it writes a note.

    The step does not wait for the memory.  A wait for a level of the memory
    does not make the memory of a build smaller, but a smaller job count
    does.  heavy_lock() holds only the lock and reads no memory.

    A lease reads the memory when it starts, and its cap holds the jobs
    of the memory.  Each slot that it takes, at its start and at each growth,
    goes through the budget.

    A lease can give the memory of one of its jobs, when its jobs are larger
    than GB_PER_JOB (the parameter gb_per_job of leased()).  Its cap, its
    reservation and each growth then count that memory.  An example is the
    vessel of the gate, whose shard compiles use more than 1.5 GB each (the
    vessel of assay.loop.gate).

Budget
    The leases of the host share one memory budget.  A lease reserves its
    used slots times the memory of one of its jobs, and its marker holds that
    memory as its sixth number, in MB.  A dead lease loses its marker with
    its lock, so it loses its reservation with its slots.  Each take of
    slots holds the lock BUDGET_LOCK_NAME of the pool while it reads the
    other markers, takes the slots and writes its marker.  Two leases then
    never count the same memory.

    A take fits two limits (budget_jobs()):
      * The sum of the reservations of the pool after the take stays at
        most the ceiling of the pool less RESERVE_GB, times the overcommit
        of the pool.  The ceiling is the smallest of MemTotal and the limit
        of each group of the control group chain of the process
        (memory_ceiling_gb()).  The overcommit of the pool of the host is
        MEMORY_OVERCOMMIT, because the jobs never hold their peaks all at
        one time.  A private pool has the overcommit 1.  This limit holds
        also when many leases start together, before a job holds its
        memory.
      * The new jobs fit in the free memory less RESERVE_GB.  The free
        memory is the smallest of MemAvailable and, for each group of the
        chain, its limit less memory.current plus its inactive page cache
        (available_gb()).  This limit holds when processes with no lease use
        the memory.
    The limit of a group is the smaller of memory.high and memory.max
    (group_limit_bytes()).  Above memory.high, the kernel takes memory back
    in each task of the group that asks for memory, and it makes the task
    sleep.  The load average counts such a task.  On 2026-11-19 the user
    slice had memory.high at 170 GiB and memory.max at 181.65 GiB.  The pool
    read only memory.max, so its leases could fill the slice past
    memory.high.  The kernel log then had no line for 12 minutes, and
    compiles of 3 s ran past their limit of 900 s.
    The free memory already holds the memory of the jobs that run, so the
    first limit does not count it again.  A pool where each job holds its
    memory then still grows to its ceiling, not to half of it.

    The compiles that the farm places hold memory with no reservation.  The
    farm gives the memory that they really hold (Lease.outside_gb), and a
    reservation is the peak of a job.  So the first limit counts that memory
    times the overcommit.  The desk of the farm gives its compiles only the
    memory that the reservations leave (assay.loop.desk).

    A lease with no slot takes one slot when no other lease holds a
    reservation, so a job runs also on a host whose ceiling is below the
    reserve.  Else it waits, and it counts as a waiting lease (the priority
    of the gate).  A marker of older code has no memory field, and it counts
    each slot at UNKNOWN_GB_PER_JOB.  Such a lease does not obey the budget
    until it ends.

Short memory
    The two limits of the budget hold a take, and not the jobs that run.  A
    job can need more than its reservation, and the compiles that a landing
    of a second host places here have none.  On 2027-01-01, five builds and
    such compiles brought the user slice of a host to memory.high, and the
    host stood still for seven minutes, also for a login.

    So the pump of each lease that is not of the gate also reads the free
    memory at each tick.  Below SHORT_MEMORY_PART of the ceiling of the pool,
    the memory is short (is_memory_short()).  The lease then does not grow,
    and it gives back each slot above its least one when a job ends.  No job
    stops.  The leases of the gate keep their slots, and the desk of the farm
    has a rule of its own for its compiles (assay.loop.desk).  A private pool
    has no such limit.

Second host
    With --on HOST or --on auto, the command runs in the copy of the tree on
    a different build host, in a lease of the pool of that host
    (assay.loop.away).  Its output, its exit and each change that it made in
    the tree come back, and its build directories stay there.  A command
    names no host itself, so a file that it writes outside the tree, such as
    /tmp/log, is on that host too.  The preset value is here, because the
    caller of a build mostly runs its programs next.

Usage
    loop heavy [-C DIR] [-j N] [--on auto|here|HOST] -- COMMAND [ARGUMENT]...

    `loop heavy` runs one command with a lease of at most N slots, SLICE as
    the default, in the directory DIR (the command of a step).  It exits
    with the exit of the command.  A command that ends on a signal gives 128
    plus the number of the signal, and so does a signal that stops `loop
    heavy` (the stop of a command).  `guard selftest tests.loop.test_heavy`
    does a test of the module.
"""

import contextlib
import fcntl
import itertools
import math
import os
import random
import re
import secrets
import signal
import sys
import threading
import time
from collections.abc import Callable, Iterator, Mapping, Sequence
from dataclasses import dataclass, replace
from pathlib import Path
from types import FrameType
from typing import IO, TYPE_CHECKING

from assay.core import cache, cli, git, jobserver, proc, scratch
from assay.core import report as check_report
from assay.core.exit import ExitCode
from assay.core.paths import REPO_ROOT

if TYPE_CHECKING:
    from assay.loop import away

# The directory of the lock files of this host, relative to the main work tree of the repository (the lock).
HOST_DIR = Path(".worktrees/.grun") / os.uname().nodename
# The lock file of the heavy steps, relative to the main work tree of the repository (the lock).
LOCK_FILE = HOST_DIR / "heavy.lock"
# The lock file of a session of the gate, relative to the main work tree of the repository (the priority of the gate).
GATE_FILE = HOST_DIR / "gate.lock"
# The turnstile in front of LOCK_FILE, relative to the main work tree of the repository (the turnstile).
TURN_FILE = HOST_DIR / "turn.lock"
# The memory of one job, in GB (the memory): that of the parses of the two parse configurations, which have no row in
# KIND_GB_PER_JOB, by the measure of its compile rows.
GB_PER_JOB = 0.90
# The memory of one job of a lease whose marker gives no memory, in GB (the budget): the largest memory of one job of
# the gate, a compile of a shard of the vessel.
UNKNOWN_GB_PER_JOB = 2.41
# The memory of one job of each kind of each configuration, in GB of 10^9 bytes (the budget, the memory of a command).
#   * A compile counts with the memory that the compiles of its configuration held at their worst moment, divided by
#     their count.  The compiles of a build reach their peaks at different times, and the largest ones start first.  The
#     samples are the resident memory of each compiler process, each 3 s in two full rounds with a compile of each unit
#     on 2026-12-26, at the moments with 16 or more compiles of the configuration.  In the median moment, a compile of a
#     configuration other than bench-fuzz and vessel held 0.34 to 0.38 GB.
#   * The vessel compiles 96 shards of about the same size, which start together, so its compile counts at its peak:
#     2.402 GB of the shard crucible_dispatch_register_41, with the smallest shard at 1.970 GB.
#   * A test counts with the 99th percentile by nearest rank of the peaks, and a link with the largest peak, because each
#     link is about as heavy as each other link.  The peaks are peak_rss_kb of the cost records and of the test records
#     in the build directories of the gate tree, read on 2026-12-10, rounded up to 0.01: 618 to 789 links and 4688 to
#     6719 tests for each configuration.
# When the reservations are too small, the pool admits more compiles than the memory holds.  Each compile past the high
# limit of the user slice then reclaims in direct mode, at up to 750 s of system time each.
KIND_GB_PER_JOB = {
    "default": {"compile": 0.73, "link": 0.51, "test": 0.55},
    "release": {"compile": 0.60, "link": 0.38, "test": 0.51},
    "release-v3": {"compile": 0.78, "link": 0.38, "test": 0.52},
    "tsan": {"compile": 0.78, "link": 0.36, "test": 0.61},
    "ubsan-strict": {"compile": 0.80, "link": 0.40, "test": 0.52},
    "bench-fuzz": {"compile": 1.49, "link": 0.49, "test": 0.36},
    "vessel": {"compile": 2.41, "link": 1.41, "test": 1.21},
}
# The memory of one job of a lease during a build whose compiles the farm places, in GB.  The desk of the farm counts the
# memory of each compile by its known peak (assay.loop.desk).  So the lease reserves only that of the launchers and of
# the few links that run at one time.  On 2026-12-26, 1,712 compiles that waited held 10 GB.  The eight builds of a full
# round on 224 CPUs reserve 40 GB (PLACED_PART).
PLACED_GB_PER_JOB = 0.02
# The kinds of jobs of each step of a lease.  A token of the jobserver names no kind, so a lease reserves the largest
# kind of the step that holds it.  `loop test` builds and tests in one command, and the vessel builds and tests in two.
BUILD_KINDS = ("compile", "link")
EACH_KIND = ("compile", "link", "test")
TEST_KINDS = ("test",)
# The share of a GB that the memory of a job of KIND_GB_PER_JOB rounds up to.
GB_STEP = 0.1
# The file of a configured build directory, and the presets file of a tree (the memory of a command).
CACHE_FILE = "CMakeCache.txt"
PRESETS_FILE = "CMakePresets.json"
# The memory that the pool keeps for the processes that hold no lease, in GB (the memory, the budget).
RESERVE_GB = 8.0
# The reservations of the pool of the host for each GB of its memory (the budget).  A job reserves the memory that its
# peak needs, but the jobs reach their peaks at different times.  In 4840 seconds of 19 rounds of the gate with 60 or
# more jobs, on 2026-12-25 and 2026-12-26, the processes held at most 0.67 of the reservations, and 0.32 in the median.
# With five full builds at one time, the factor 1.5 was at most 3 % faster than 1.3, and one of its two runs reached the
# memory limit of the user slice.
MEMORY_OVERCOMMIT = 1.3
# The part of the ceiling of the pool of the host below which its free memory is short (the short memory).  In 39,561
# seconds of 120 rounds of the gate up to 2027-01-01, the free memory of the host was below it for 155 seconds.
SHORT_MEMORY_PART = 1 / 8
MEMORY_FILE = Path("/proc/meminfo")
MEMORY_FIELD = "MemAvailable:"
TOTAL_FIELD = "MemTotal:"
KB_PER_GB = 1024 * 1024
BYTES_PER_GB = 1024**3
MB_PER_GB = 1024
# The file that names the control group of this process, and the root of the control groups (the budget).
CGROUP_FILE = Path("/proc/self/cgroup")
CGROUP_ROOT = Path("/sys/fs/cgroup")
# The page cache that the kernel can take back before an out-of-memory kill, in memory.stat of a control group.
RECLAIMABLE_FIELD = "inactive_file"
# The two limits of a control group: the throttle line and the kill line (the budget).
LIMIT_FILES = ("memory.high", "memory.max")
# The lock of the pool for each change of the slots under the budget (the budget).
BUDGET_LOCK_NAME = "budget.lock"
# The file with the count of the host of the kills for lack of memory, and the name of that count there and in
# memory.events of a control group (oom_kills()).
VMSTAT_FILE = Path("/proc/vmstat")
OOM_FIELD = "oom_kill"
# The exit of a command that ends on a signal: this base plus the number of the signal, as a shell gives it.
SIGNAL_EXIT_BASE = 128
# The signals that stop the command of a step, and the wait between SIGINT and SIGKILL to its group, in seconds (the
# stop of a command).
STOP_SIGNALS = (signal.SIGTERM, signal.SIGHUP)
STOP_GRACE_S = 20.0
# The lock file of the builds of a build directory, in that directory, the words in front of a build directory in a
# command, and the variable that names each directory whose lock a parent holds (the lock of a build directory).
BUILD_LOCK_NAME = "crucible-build.lock"
BUILD_DIRECTORY_WORDS = frozenset({"--build", "-C"})
BUILD_LOCKS_VARIABLE = "CRUCIBLE_BUILD_LOCKS"
# The name of a build directory of a preset in a command, and the words of a command that builds, so its programs are new
# on each host (the second host).
BUILD_NAME = re.compile(r"build(-[\w.-]+)?")
BUILDING_WORDS = frozenset({"--build", "ninja", "test"})
# The variable that the command of a step gets, and its value: STEP_VALUE for a step that shares the host in a lease, and
# HOST_STEP_VALUE for a step whose parent holds the whole host with heavy_lock() (the command of a step).
STEP_VARIABLE = "CRUCIBLE_HEAVY_STEP"
STEP_VALUE = "1"
HOST_STEP_VALUE = "host"
# The seconds between two looks for a session of the gate, and between the two looks that tell a session from a short
# look of a different process, which holds the same lock for a moment (gate_watch()).
GATE_WATCH_S = 0.25
GATE_CONFIRM_S = 0.05
# The variable that makes `cmake --build` give ninja -j, which the command of a step does not get (the command of a
# step).
BUILD_PARALLEL_VARIABLE = "CMAKE_BUILD_PARALLEL_LEVEL"
# The pool of the slots of the host in the work root, the directory of the markers of the leases in it, and the digits
# of the name of a slot file (the pool).
POOL_NAME = "slots"
# The slots of the pool for each CPU of the process (the pool).  A job of the gate waits for much of its time: a test
# waits for its children, and a check in Python uses one core.  On 2026-11-13, 35 leases of the gate held each of the
# 224 slots of one slot for each CPU, and the load of the host was 49.  A round of the gate also lends one slot for each
# compile on a second host and for up to 1,230 compiles that wait (assay.loop.desk), and each of its builds keeps some
# idle slots (PLACED_PART).  On 2026-12-26, a round on two hosts held each of 1,792 slots for 100 s, and up to 55 % of
# the CPUs of the second host were idle.  The runnable limit and the memory bound the jobs that run here, so more slots
# start no more of them.
SLOTS_PER_CPU = 16
# The part of the pool that a build whose compiles the farm places takes at its start and keeps (the first look of
# Ninja): one slot for each CPU.  Eight such builds leave a half of the pool to the lent slots and to the tests.
PLACED_PART = 1 / 16
# The largest count for the option -j of a command (Share.width).
MOST_WIDTH = 384
# The variable that names a different directory of the pool, and the label of the directory of a private pool (the
# pool).  A private pool is an owned directory of assay.core.scratch, so the next private pool removes the pool of a
# process that a signal ended.
POOL_VARIABLE = "CRUCIBLE_SLOT_POOL"
PRIVATE_LABEL = "crucible-slots"
LEASES_NAME = "leases"
SLOT_WIDTH = 4
MARKER_SUFFIX = ".lease"
NEW_MARKER_PREFIX = ".new-"
# The most slots of one lease.  Two build hosts share the jobs, so one job can take 64 slots, and many jobs still run at
# one time.  One job with all the slots made each other job wait.
SLICE = 64
# The most slots that a lease takes when it starts.  The pump doubles them while the job uses each one (the pool).
START_SLOTS = 4
# The interval of the pump, the ticks of idle tokens before the pump pulls them, and the time with no growth after a
# pull, in seconds.  The interval of the wait for the first slot and for the shared lock, in seconds.
TICK_S = 0.25
IDLE_TICKS = 8
HOLDOFF_S = 2.0
WAIT_S = 0.25
# The seconds that an ask for slots stays open before the lease counts as one that waits (Starved).
STARVED_S = 3.0
# The file whose fourth field gives the runnable tasks of the host (the load).
LOADAVG_FILE = Path("/proc/loadavg")
# The runnable tasks of the host that the growth of the leases aims for, for each CPU of the process (the load).  The
# owner set 30 % more tasks than CPUs on 2026-12-26, so a task that ends or waits leaves no CPU idle.
RUNNABLE_PER_CPU = 1.3
# The runnable tasks for each CPU up to which the other leases grow while a lease of the gate is hungry, and the part of
# the memory budget that their reservations can then take (the priority of the gate).  A quarter of the CPUs stays free
# for the next step of the gate.
QUIET_PER_CPU = 0.75
QUIET_MEMORY_PART = 1 / 3
# The time of the moving average of the runnable tasks in the pump, in seconds, and the weight of one tick in it (the
# load).
RUNNABLE_WINDOW_S = 2.0
RUNNABLE_WEIGHT = TICK_S / RUNNABLE_WINDOW_S

# The most time that a quiet window waits for its start, and the most time that it keeps new leases out while the leases
# that run end, in seconds (the quiet window).
WINDOW_WAIT_S = 1800.0
WINDOW_DRAIN_S = 300.0

type Reader = Callable[[], float | None]
# A function that waits a number of seconds (assay.loop.land).
type Pause = Callable[[float], None]
# The check after the lock: it takes the open file of GATE_FILE, and it tells if a session of the gate runs.
type SessionCheck = Callable[[IO[str]], bool]


def meminfo_gb(field: str, path: Path = MEMORY_FILE) -> float | None:
    """Return one field of /proc/meminfo in GB, such as MemAvailable, or None when it cannot be read."""
    try:
        with open(path, encoding="ascii") as handle:
            for line in handle:
                if line.startswith(field):
                    return int(line.split()[1]) / KB_PER_GB
    except OSError, ValueError, IndexError:
        return None
    return None


def cgroup_chain(cgroup_file: Path = CGROUP_FILE, cgroup_root: Path = CGROUP_ROOT) -> list[Path]:
    """Return the control group of this process and each parent with a file memory.max, the innermost first.

    The chain goes up to the user slice and above, and it does not hold the root, which has no limit (the budget).  A
    host with no control group of version 2 gives no group.  Complexity: linear in the depth of the group.
    """
    try:
        text = cgroup_file.read_text(encoding="ascii")
    except OSError:
        return []
    relative = next((line.split("::", 1)[1].strip() for line in text.splitlines() if line.startswith("0::")), None)
    if relative is None:
        return []
    chain: list[Path] = []
    directory = cgroup_root / relative.lstrip("/")
    while directory != cgroup_root and cgroup_root in directory.parents:
        if (directory / "memory.max").is_file():
            chain.append(directory)
        directory = directory.parent
    return chain


def cgroup_bytes(path: Path) -> int | None:
    """Return the number of bytes of one file of a control group, or None for the value max or a file that does not
    read."""
    try:
        text = path.read_text(encoding="ascii").strip()
    except OSError:
        return None
    return int(text) if text.isdigit() else None


def counter_of(path: Path, field: str) -> int:
    """Return the number of one line `FIELD NUMBER` of a file of counters, or 0 when the file or the line is missing."""
    try:
        for line in path.read_text(encoding="ascii").splitlines():
            name, _, value = line.partition(" ")
            if name == field and value.strip().isdigit():
                return int(value)
    except OSError:
        return 0
    return 0


def reclaimable_bytes(directory: Path) -> int:
    """Return the page cache of a control group that the kernel can take back (RECLAIMABLE_FIELD), or 0."""
    return counter_of(directory / "memory.stat", RECLAIMABLE_FIELD)


def group_limit_bytes(directory: Path) -> int | None:
    """Return the limit of a control group in bytes: the smaller of LIMIT_FILES, or None when each one is max.

    Above memory.high the kernel throttles each task of the group, and at memory.max it kills one (the budget).
    """
    limits = [limit for limit in (cgroup_bytes(directory / name) for name in LIMIT_FILES) if limit is not None]
    return min(limits) if limits else None


def available_gb(
    path: Path = MEMORY_FILE, cgroup_file: Path = CGROUP_FILE, cgroup_root: Path = CGROUP_ROOT
) -> float | None:
    """Return the free memory of this process in GB, or None when nothing can be read (the budget).

    The free memory is the smallest of MemAvailable of the host and, for each group of the control group chain with a
    limit, its limit (group_limit_bytes()) less its memory.current, plus the page cache that the group can give back.
    """
    values = [meminfo_gb(MEMORY_FIELD, path)]
    for directory in cgroup_chain(cgroup_file, cgroup_root):
        limit, current = group_limit_bytes(directory), cgroup_bytes(directory / "memory.current")
        if limit is not None and current is not None:
            values.append((limit - current + reclaimable_bytes(directory)) / BYTES_PER_GB)
    known = [value for value in values if value is not None]
    return min(known) if known else None


def oom_kills(vmstat: Path = VMSTAT_FILE, cgroup_file: Path = CGROUP_FILE, cgroup_root: Path = CGROUP_ROOT) -> int:
    """Return the count of the processes of the control group of this process that the kernel ended for lack of memory.

    The kernel counts each such process in memory.events of its own group and of each parent, for a limit of a group
    and for a host with no free memory.  Thus the innermost group of the chain counts the jobs of this process, and it
    does not count a program that ends in a memory limit of its own group beside this one.  The counts of the parents
    and of the host in /proc/vmstat hold such programs too.  A process with no group reads the count of the host.  The
    count only grows, so a rise during a job tells of a kill in that time (the kill for memory of assay.loop.gate).
    """
    groups = cgroup_chain(cgroup_file, cgroup_root)
    return counter_of(groups[0] / "memory.events" if groups else vmstat, OOM_FIELD)


def memory_ceiling_gb(
    path: Path = MEMORY_FILE, cgroup_file: Path = CGROUP_FILE, cgroup_root: Path = CGROUP_ROOT
) -> float | None:
    """Return the most memory that this process can use in GB, or None when nothing can be read (the budget).

    The ceiling is the smallest of MemTotal of the host and the limit of each group of the control group chain
    (group_limit_bytes()).
    """
    values = [meminfo_gb(TOTAL_FIELD, path)]
    for directory in cgroup_chain(cgroup_file, cgroup_root):
        limit = group_limit_bytes(directory)
        if limit is not None:
            values.append(limit / BYTES_PER_GB)
    known = [value for value in values if value is not None]
    return min(known) if known else None


def runnable_tasks(path: Path = LOADAVG_FILE) -> float | None:
    """Return the tasks of the host that run or wait for a CPU at this time, or None when the file does not read.

    The fourth field of /proc/loadavg is RUNNING/TOTAL, and the count holds the reader itself (the load).
    """
    try:
        running = path.read_text(encoding="ascii").split()[3].partition("/")[0]
    except OSError, IndexError:
        return None
    return float(running) if running.isdigit() else None


def no_memory() -> float:
    """Return 0.0: no work outside the leases holds memory on this host (Lease.outside_gb)."""
    return 0.0


def main_work_tree(root: Path) -> Path:
    """Return the main work tree of the repository of a tree, the parent of its shared git directory (the lock).

    A tree that git cannot read gives the tree itself.
    """
    try:
        return git.common_dir(root).parent
    except git.GitError:
        return root


def lock_path(root: Path) -> Path:
    """Return the lock file of the heavy steps of the repository of a tree (the lock)."""
    return main_work_tree(root) / LOCK_FILE


def gate_path(root: Path) -> Path:
    """Return the lock file of a session of the gate of the repository of a tree (the priority of the gate)."""
    return main_work_tree(root) / GATE_FILE


def turn_path(root: Path) -> Path:
    """Return the turnstile in front of the lock of the heavy steps of the repository of a tree (the turnstile)."""
    return main_work_tree(root) / TURN_FILE


@contextlib.contextmanager
def gate_session(root: Path = REPO_ROOT) -> Iterator[None]:
    """Hold the lock of a session of the gate in the shared mode for the block (the priority of the gate).

    The sessions of the lanes of the gate run at the same time.  The block does not wait for a heavy step, because a
    heavy step holds no lock of GATE_FILE while it waits.
    """
    path = gate_path(root)
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "a+", encoding="ascii") as handle:
        fcntl.flock(handle, fcntl.LOCK_SH)
        try:
            yield
        finally:
            fcntl.flock(handle, fcntl.LOCK_UN)


def is_locked(handle: IO[str], mode: int) -> bool:
    """Tell if a different open file holds a lock of flock(2) that keeps the lock of a mode from an open file."""
    try:
        fcntl.flock(handle, mode | fcntl.LOCK_NB)
    except BlockingIOError:
        return True
    fcntl.flock(handle, fcntl.LOCK_UN)
    return False


def is_held(path: Path) -> bool:
    """Tell if a different open file holds a lock of flock(2) on a file.  A missing file gives False."""
    try:
        with open(path, "r+", encoding="ascii") as handle:
            return is_locked(handle, fcntl.LOCK_EX)
    except FileNotFoundError:
        return False


def is_gate_running(handle: IO[str]) -> bool:
    """Tell if a session of the gate holds its lock: the exclusive mode is not free (the priority of the gate)."""
    return is_locked(handle, fcntl.LOCK_EX)


def wait_for_gate(handle: IO[str]) -> None:
    """Wait while a session of the gate holds its lock, and hold nothing after the wait (the priority of the gate)."""
    if is_gate_running(handle):
        check_report.write_line("heavy: a session of the gate runs, and the step waits for it")
        fcntl.flock(handle, fcntl.LOCK_EX)
        fcntl.flock(handle, fcntl.LOCK_UN)


def gb_per_job_of(name: str, kinds: Sequence[str] = EACH_KIND) -> float:
    """Return the memory of one job of a lease of a configuration that runs jobs of `kinds`, in GB (the budget).

    The memory is the largest of the kinds in KIND_GB_PER_JOB, rounded up to GB_STEP.  A configuration with no row,
    such as a parse configuration, has GB_PER_JOB.
    """
    row = KIND_GB_PER_JOB.get(name)
    if row is None:
        return GB_PER_JOB
    largest = max(row[kind] for kind in kinds)
    return round(math.ceil(round(largest / GB_STEP, 6)) * GB_STEP, 6)


def presets_root(build_dir: Path) -> Path | None:
    """Return the nearest directory above a build directory that holds PRESETS_FILE, or None (the memory of a command).

    Complexity: linear in the depth of the directory.
    """
    for directory in build_dir.parents:
        if (directory / PRESETS_FILE).is_file():
            return directory
    return None


def command_gb_per_job(directory: Path, command: Sequence[str]) -> float:
    """Return the memory of one job of a command, from the presets of the build directories that it names.

    A word of the command, or the part after its last "=", names a build directory when that path, absolute or
    relative to `directory`, holds CACHE_FILE.  The configuration of such a directory is each configure preset of
    KIND_GB_PER_JOB whose binaryDir is that directory, in the tree of the nearest PRESETS_FILE above it.  The memory is
    the largest gb_per_job_of() of those configurations, and GB_PER_JOB for a command that names no build directory
    of a row.  A tree whose presets file cannot be read gives nothing.  Complexity: linear in the words times the rows.
    """
    from assay.readers import cmake

    found: list[float] = []
    known: dict[Path, dict[Path, str]] = {}
    for word in command:
        candidate = Path(word.rsplit("=", 1)[-1])
        build_dir = (candidate if candidate.is_absolute() else directory / candidate).resolve()
        if not (build_dir / CACHE_FILE).is_file():
            continue
        root = presets_root(build_dir)
        if root is None:
            continue
        if root not in known:
            try:
                configure = [preset for presets_file in cmake.presets(root) for preset in presets_file.configure]
                names = {preset.name for preset in configure}
                known[root] = {
                    cmake.build_directory(root, name, configure).resolve(): name
                    for name in KIND_GB_PER_JOB
                    if name in names
                }
            except cmake.CmakeError, OSError:
                known[root] = {}
        name = known[root].get(build_dir)
        if name is not None:
            found.append(gb_per_job_of(name))
    return max(found, default=GB_PER_JOB)


def jobs_for_memory(requested: int, read: Reader = available_gb, gb_per_job: float = GB_PER_JOB) -> int:
    """Return the job count that the available memory holds, with a minimum of 1 (the memory).

    Args:
        requested: The job count of the caller, which is the maximum
        read: The reader of the available memory, which gives None when it cannot read it
        gb_per_job: The memory of one job of the caller, in GB

    Returns:
        The count of the caller when the reader gives None.  Else the smaller of that count and the count of
        `gb_per_job` in the available memory less RESERVE_GB, with a minimum of 1
    """
    value = read()
    if value is None:
        return requested
    return max(1, min(requested, math.floor((value - RESERVE_GB) / gb_per_job)))


@contextlib.contextmanager
def heavy_lock(root: Path, is_gate_step: bool = False, is_session: SessionCheck = is_gate_running) -> Iterator[None]:
    """Hold the lock of the heavy steps for the block, and read no memory (the lock).

    A step that is not a step of the gate also waits while a session of the gate runs (the priority of the gate).

    Args:
        root: A tree of the repository
        is_gate_step: True for a step of the gate, which does not wait for a session of the gate
        is_session: The check after the lock, which tells if a session of the gate started.  A step of the gate
            does not call it
    """
    path = lock_path(root)
    path.parent.mkdir(parents=True, exist_ok=True)
    with (
        open(path, "a", encoding="ascii") as handle,
        open(gate_path(root), "a", encoding="ascii") as gate_handle,
        open(turn_path(root), "a", encoding="ascii") as turn,
    ):
        while True:
            if not is_gate_step:
                wait_for_gate(gate_handle)
            fcntl.flock(turn, fcntl.LOCK_EX)
            try:
                fcntl.flock(handle, fcntl.LOCK_EX)
            finally:
                fcntl.flock(turn, fcntl.LOCK_UN)
            if is_gate_step or not is_session(gate_handle):
                break
            fcntl.flock(handle, fcntl.LOCK_UN)
        try:
            yield
        finally:
            fcntl.flock(handle, fcntl.LOCK_UN)


@contextlib.contextmanager
def heavy_step(
    root: Path,
    jobs: int,
    read: Reader = available_gb,
    is_gate_step: bool = False,
    is_session: SessionCheck = is_gate_running,
) -> Iterator[int]:
    """Hold the lock of the heavy steps for the block, and give the block the job count of the memory (the memory).

    The step reads the memory one time, after it gets the lock, and it does not wait for the memory (heavy_lock()).

    Args:
        root: A tree of the repository
        jobs: The job count of the caller, which is the maximum of the step
        read: The reader of the available memory, which gives None when it cannot read it
        is_gate_step: True for a step of the gate, which does not wait for a session of the gate
        is_session: The check after the lock, which tells if a session of the gate started.  A step of the gate
            does not call it

    Yields:
        The job count of the step (jobs_for_memory())
    """
    with heavy_lock(root, is_gate_step, is_session):
        value = read()
        step_jobs = jobs_for_memory(jobs, lambda: value)
        if value is None:
            check_report.write_line(f"memory: {MEMORY_FILE} gives no {MEMORY_FIELD}, so the step keeps {jobs} jobs")
        else:
            check_report.write_line(f"memory: available {value:.1f} GB, {step_jobs} of {jobs} jobs")
        yield step_jobs


@dataclass(frozen=True, slots=True)
class Pool:
    """The slot pool of a host: its directory, its count of slots, its memory ceiling in GB and its runnable limit.

    A ceiling of None puts no limit on the sum of the reservations of the leases (the budget).  A runnable limit of
    None puts no limit on a growth from the runnable tasks of the host (the load).  The overcommit is the reservations
    that the pool admits for each GB below its ceiling (the budget).  The quiet limit is the runnable tasks up to which
    the other leases grow while a lease of the gate is hungry.  With None, they keep one job (the priority of the gate).
    Below `short_gb` of free memory, the other leases give slots back, and None gives no such limit (the short memory).
    """

    directory: Path
    size: int
    ceiling_gb: float | None = None
    runnable_limit: int | None = None
    overcommit: float = 1.0
    quiet_limit: int | None = None
    short_gb: float | None = None

    @property
    def gate_slots(self) -> int:
        """The slots that the leases of the gate share: each slot of the pool, at most the runnable limit (the load)."""
        return self.size if self.runnable_limit is None else min(self.size, self.runnable_limit)

    @property
    def most_gb(self) -> float | None:
        """The most reservations of the pool in GB, or None for a pool with no ceiling (the budget)."""
        return None if self.ceiling_gb is None else (self.ceiling_gb - RESERVE_GB) * self.overcommit


def host_pool() -> Pool:
    """Return the slot pool of this host, with SLOTS_PER_CPU slots for each CPU of the process (the pool).

    The directory is the value of POOL_VARIABLE when the variable is set, else POOL_NAME in the work root.  The
    ceiling is memory_ceiling_gb() (the budget).  The pool of POOL_NAME has RUNNABLE_PER_CPU runnable tasks for each
    CPU as its runnable limit (the load), the overcommit MEMORY_OVERCOMMIT (the budget), and SHORT_MEMORY_PART of its
    ceiling as the limit of a short memory.  A private pool has no such limits and the overcommit 1, so the leases of a
    test do not change with the load of the host.
    """
    moved = os.environ.get(POOL_VARIABLE)
    directory = Path(moved) if moved else cache.work_root() / POOL_NAME
    limit = None if moved else math.floor(proc.DEFAULT_JOBS * RUNNABLE_PER_CPU)
    quiet = None if moved else math.floor(proc.DEFAULT_JOBS * QUIET_PER_CPU)
    overcommit = 1.0 if moved else MEMORY_OVERCOMMIT
    ceiling_gb = memory_ceiling_gb()
    short_gb = None if moved or ceiling_gb is None else ceiling_gb * SHORT_MEMORY_PART
    return Pool(directory, proc.DEFAULT_JOBS * SLOTS_PER_CPU, ceiling_gb, limit, overcommit, quiet, short_gb)


def room_of(pool: Pool, runnable: float | None) -> int | None:
    """Return the runnable tasks that the host takes before the runnable limit of the pool, or None for no limit.

    A pool with no runnable limit, and a read that gives None, give no limit (the load).  The room is below 0 on a
    host with more runnable tasks than the limit.
    """
    if pool.runnable_limit is None or runnable is None:
        return None
    return math.floor(pool.runnable_limit - runnable)


@contextlib.contextmanager
def private_pool() -> Iterator[Path]:
    """Give this process and each child a new empty pool for the block, and remove it after the block (the pool).

    No other lease uses the pool, so a lease in it gets its first slots at once.

    Yields:
        The directory of the pool
    """
    saved = os.environ.get(POOL_VARIABLE)
    with scratch.owned_directory(PRIVATE_LABEL) as directory:
        os.environ[POOL_VARIABLE] = str(directory)
        try:
            yield directory
        finally:
            if saved is None:
                os.environ.pop(POOL_VARIABLE, None)
            else:
                os.environ[POOL_VARIABLE] = saved


def budget_jobs(pool: Pool, reserved_gb: float, free_gb: float | None, gb_per_job: float, count: int) -> int:
    """Return how many of `count` new jobs of `gb_per_job` GB the memory budget of the pool holds (the budget).

    The sum of the reservations of the pool after the growth stays at most the ceiling of the pool less RESERVE_GB,
    times the overcommit of the pool.  The growth also fits in the free memory less RESERVE_GB.  `reserved_gb` is the
    sum of the reservations of each lease, with the lease that grows.  A ceiling or a free memory of None gives no
    limit of its kind.
    """
    fits = count
    if pool.most_gb is not None:
        fits = min(fits, math.floor((pool.most_gb - reserved_gb) / gb_per_job))
    if free_gb is not None:
        fits = min(fits, math.floor((free_gb - RESERVE_GB) / gb_per_job))
    return max(0, fits)


def fair_share(size: int, weight: int, total: int, most_gb: float | None = None, gb_per_job: float = 1.0) -> int:
    """Return the fair share of a lease of `weight` in a class that shares `size` slots, at least one slot.

    The weights of the class sum to `total`.  `most_gb` is the memory that the class shares, or None for no limit.  The
    share is then at most the jobs of `gb_per_job` GB in the part of the lease.  The pool and the weight give the rule.
    """
    share = size * weight // max(1, total)
    if most_gb is not None:
        share = min(share, math.floor(most_gb * weight / max(1, total) / gb_per_job))
    return max(1, share)


@dataclass(frozen=True, slots=True)
class Demand:
    """The other leases of the pool at one time, from their markers (the pool).

    `weight` is the sum of the weights of the leases of the class of the reader, with the reader (the weight).  A lease
    waits when it is hungry and holds less than its cap.  `share_size` is the slots that the class of the reader shares
    (Lease.shared_slots()).  `peers_below_fair` counts the hungry leases of the class of the reader below their fair
    share: `share_size` times their weight, divided by `weight`.  `hungry` counts the hungry leases of each class, with
    no reader (the load).  `hungry_gate` counts the hungry leases of the gate, with no reader (the priority of the
    gate).  `quiet_room` is the jobs that the other leases can add while a lease of the gate is hungry, for a reader that
    is not of the gate.  Below 0, they give slots back (Lease.quiet_room()).
    """

    weight: int
    waiting_gate: int
    waiting_other: int
    peers_below_fair: int
    share_size: int
    hungry: int = 0
    hungry_gate: int = 0
    quiet_room: int = 0

    def is_waiting_for(self, is_gate: bool) -> bool:
        """Tell if a different lease waits that a lease of the class `is_gate` makes room for (the priority of the gate).

        A lease of the gate makes room only for a lease of the gate.  A different lease makes room for each lease.
        """
        return self.waiting_gate > 0 or (not is_gate and self.waiting_other > 0)


@dataclass(frozen=True, slots=True)
class Marker:
    """The marker of a different live lease: its used slots, cap, hunger, class, weight and memory of a job (the pool).

    `is_read` is False for a marker that does not read as numbers.  Such a marker counts as a lease of the weight 1 that
    does not wait and holds no reservation.
    """

    used: int = 0
    cap: int = 0
    is_hungry: bool = False
    is_gate: bool = False
    weight: int = 1
    gb_per_job: float = UNKNOWN_GB_PER_JOB
    is_read: bool = False
    # The name of the marker file, which one lease keeps for its life.
    name: str = ""

    @property
    def reserved_gb(self) -> float:
        """The reservation of the lease: its used slots times the memory of one of its jobs (the budget)."""
        return self.used * self.gb_per_job

    @property
    def is_placed(self) -> bool:
        """Tell if the farm places the compiles of the lease: the memory of a job is then PLACED_GB_PER_JOB."""
        return self.is_read and self.gb_per_job <= 2 * PLACED_GB_PER_JOB


def parsed_marker(words: Sequence[bytes]) -> Marker:
    """Return the marker of the words of a marker file: four, five or six numbers (the pool, the budget).

    The fifth number is the weight, and the sixth the memory of one job in MB.  A lease of code that writes no weight
    has the weight 1, and one that writes no memory has UNKNOWN_GB_PER_JOB.
    """
    if not 4 <= len(words) <= 6 or not all(word.isdigit() for word in words):
        return Marker()
    numbers = [int(word) for word in words]
    weight = max(1, numbers[4]) if len(numbers) > 4 else 1
    gb_per_job = numbers[5] / MB_PER_GB if len(numbers) > 5 else UNKNOWN_GB_PER_JOB
    return Marker(numbers[0], numbers[1], numbers[2] == 1, numbers[3] == 1, weight, gb_per_job, True)


def asking_tests(pool: Pool) -> dict[str, int]:
    """Return the used slots of each lease of the gate that asks for more, by the name of its marker.

    A lease whose jobs are compiles that the farm places does not count, so the leases are steps of tests.
    Complexity: linear in the markers of the pool.
    """
    return {
        marker.name: marker.used
        for marker in Lease(pool, 1, False).markers()
        if marker.is_gate and marker.is_hungry and marker.is_read and not marker.is_placed
    }


def unreserved_gb(pool: Pool) -> float:
    """Return the memory in GB that work with no reservation can really hold beside the leases of the pool (the budget).

    The reservations are peaks, so the function divides what they leave by the overcommit of the pool.  The result is
    below zero when they pass the limit, and infinite for a pool with no ceiling.  Complexity: linear in the markers.
    """
    if pool.most_gb is None:
        return math.inf
    reserved_gb = sum(marker.reserved_gb for marker in Lease(pool, 1, False).markers())
    return (pool.most_gb - reserved_gb) / pool.overcommit


class Starved:
    """The leases that ask for slots and get none for STARVED_S, from the asks of several moments.

    A step of tests asks for one more slot each time that it uses the ones that it has.  It mostly gets the slot at
    once, or a test ends and it asks no more.  In a full round of the gate on 2026-12-26, 120 of 133 asks ended in 3 s,
    and the others stayed open for 4 s to 27 s.
    """

    def __init__(self, now: Callable[[], float] = time.monotonic) -> None:
        """Hold no ask, and the clock."""
        self.now = now
        # The used slots of each lease that asks, and the time of the first ask since it got its last slot.
        self.since: dict[str, tuple[int, float]] = {}

    def is_any(self, asks: Mapping[str, int]) -> bool:
        """Hold the asks of this moment, and tell if a lease asks for STARVED_S and got no slot in that time."""
        now = self.now()
        kept: dict[str, tuple[int, float]] = {}
        for name, used in asks.items():
            before, first_s = self.since.get(name, (used, now))
            kept[name] = (used, now if used > before else first_s)
        self.since = kept
        return any(now - first_s >= STARVED_S for _, first_s in kept.values())


class Lease:
    """The slots of the pool that one job holds, and the marker of the job (the pool).

    `cap` is the slice of the job, and `is_gate` tells that the job is a part of a run of the gate (the priority of the
    gate).  `weight` multiplies the fair share of the lease in its class (the weight).  `gb_per_job` is the memory of
    one job, for the reservation of the lease (the budget).  One thread at a time changes the slots: the pump while it
    runs, else the owner of the lease.  The owner can change `gb_per_job` while the pump runs, under the lock of the
    budget (set_gb_per_job()).  `least` is the count of the slots that the lease keeps while its tokens are idle (the
    first look of Ninja).  `outside_gb` reads the memory that work with no slot of its own memory holds on this host,
    such as the compiles of the farm.  `is_short` tells that the last tick of the pump found a short memory.
    """

    __slots__ = (
        "_held",
        "_marker",
        "_marker_path",
        "cap",
        "gb_per_job",
        "hungry",
        "is_gate",
        "is_short",
        "least",
        "lent",
        "outside_gb",
        "pool",
        "slot_seconds",
        "weight",
    )

    def __init__(self, pool: Pool, cap: int, is_gate: bool, weight: int = 1, gb_per_job: float = GB_PER_JOB) -> None:
        """Keep the pool, the cap, the class, the weight and the memory of a job, and hold no slot and no marker."""
        self.pool = pool
        self.cap = cap
        self.is_gate = is_gate
        self.weight = weight
        self.gb_per_job = gb_per_job
        self._held: list[int] = []
        self._marker = -1
        self._marker_path = Path()
        self.hungry = True
        self.least = 1
        self.lent = 0
        self.outside_gb: Callable[[], float] = no_memory
        self.is_short = False
        self.slot_seconds = 0.0

    @property
    def held(self) -> int:
        """The count of the slots that the lease holds."""
        return len(self._held)

    @property
    def kept_cap(self) -> int:
        """The used slots above which the lease makes room: its cap, or the slots that it keeps (Lease.least)."""
        return max(self.cap, self.least)

    @property
    def used(self) -> int:
        """The slots whose jobs use this host: each held slot that is not lent (the lent slots)."""
        return max(0, self.held - self.lent)

    def register(self) -> None:
        """Write the marker of the lease with its lock, then give it its name, so no reader sees it with no lock."""
        markers = self.pool.directory / LEASES_NAME
        markers.mkdir(parents=True, exist_ok=True)
        name = f"{os.getpid()}-{secrets.token_hex(4)}"
        fresh = markers / f"{NEW_MARKER_PREFIX}{name}"
        self._marker = os.open(fresh, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
        fcntl.flock(self._marker, fcntl.LOCK_EX)
        self._marker_path = markers / f"{name}{MARKER_SUFFIX}"
        os.rename(fresh, self._marker_path)
        self.mark()

    def mark(self) -> None:
        """Write the numbers of the lease into its marker, in the sequence of parsed_marker().

        Each field has a fixed width, so one write of 32 bytes replaces the line, and a reader sees the old line or the
        new one.  A placed build of the gate counts as hungry until its end (the first look of Ninja).
        """
        if self._marker >= 0:
            megabytes = math.ceil(self.gb_per_job * MB_PER_GB)
            is_hungry = self.hungry or (self.is_gate and self.least > 1)
            slots = f"{self.used:6d} {self.cap:6d} {int(is_hungry)} {int(self.is_gate)}"
            os.pwrite(self._marker, f"{slots} {self.weight:6d} {megabytes:6d}\n".encode("ascii"), 0)

    def take(self, count: int) -> int:
        """Take at most `count` free slots with no wait, and return the count taken.

        The scan starts at a random slot, so two leases seldom try the same file.  Complexity: linear in the size of
        the pool.
        """
        taken = 0
        size = self.pool.size
        start = random.randrange(size)
        for step in range(size):
            if taken >= count:
                break
            path = self.pool.directory / f"{(start + step) % size:0{SLOT_WIDTH}d}"
            descriptor = os.open(path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o644)
            try:
                fcntl.flock(descriptor, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                os.close(descriptor)
                continue
            self._held.append(descriptor)
            taken += 1
        return taken

    def give(self, count: int) -> None:
        """Free `count` slots of the lease, the last ones first."""
        for _ in range(min(count, len(self._held))):
            descriptor = self._held.pop()
            fcntl.flock(descriptor, fcntl.LOCK_UN)
            os.close(descriptor)

    def markers(self) -> list[Marker]:
        """Read the marker of each different live lease of the pool, and remove each marker with no lock (the pool).

        The kernel frees the lock of a lease that ends, so a dead lease loses its slots and its reservation at once.
        Complexity: linear in the markers.
        """
        found: list[Marker] = []
        for path in sorted((self.pool.directory / LEASES_NAME).glob(f"*{MARKER_SUFFIX}")):
            if path == self._marker_path:
                continue
            try:
                descriptor = os.open(path, os.O_RDONLY | os.O_CLOEXEC)
            except FileNotFoundError:
                continue
            try:
                if not is_locked_descriptor(descriptor):
                    path.unlink(missing_ok=True)
                    continue
                found.append(replace(parsed_marker(os.pread(descriptor, 64, 0).split()), name=path.name))
            finally:
                os.close(descriptor)
        return found

    def shared_slots(self, markers: Sequence[Marker], room: int | None) -> int:
        """Return the slots that the leases of the class of this lease share, at most the size of the pool (the pool).

        The leases of the gate share Pool.gate_slots.  The other leases share the slots that they use, and the other
        slots that the ceiling of the memory and `room`, the room of the host, still give.  A room of None gives no
        limit.  Complexity: linear in the markers.
        """
        if self.is_gate:
            return self.pool.gate_slots
        used_class = self.used + sum(marker.used for marker in markers if not marker.is_gate)
        free = self.pool.size - self.used - sum(marker.used for marker in markers)
        reserved_gb = self.used * self.gb_per_job + sum(marker.reserved_gb for marker in markers)
        more = budget_jobs(self.pool, reserved_gb, None, self.gb_per_job, max(0, free))
        if room is not None:
            more = min(more, max(0, room))
        return used_class + more

    def quiet_room(self, markers: Sequence[Marker], room: int | None) -> int:
        """Return the jobs that the leases outside the gate can add while a lease of the gate is hungry.

        The result is the smaller of two numbers.  One is the runnable tasks below the quiet limit of the pool.  The
        other one is the jobs of this lease in the free part of QUIET_MEMORY_PART of the budget.  Below 0, the leases
        give slots back.  `room` is the room of the host (room_of()).  A pool with no quiet limit and a room of None
        give a number below 0.  Complexity: linear in the markers.
        """
        pool = self.pool
        if room is None or pool.runnable_limit is None or pool.quiet_limit is None:
            return -pool.size
        tasks = room - (pool.runnable_limit - pool.quiet_limit)
        if pool.most_gb is None:
            return tasks
        others_gb = self.used * self.gb_per_job + sum(marker.reserved_gb for marker in markers if not marker.is_gate)
        return min(tasks, math.floor((pool.most_gb * QUIET_MEMORY_PART - others_gb) / self.gb_per_job))

    def fair_slots(self, demand: Demand) -> int:
        """Return the fair share of this lease in its class (the pool).

        The leases of the gate share the budget of the pool too.  The share of a different lease already counts the
        budget (shared_slots()).
        """
        most_gb = self.pool.most_gb if self.is_gate else None
        return fair_share(demand.share_size, self.weight, demand.weight, most_gb, self.gb_per_job)

    def demand(self, room: int | None = None) -> Demand:
        """Read the markers of the pool, remove each one with no lock, and give the demand (the pool).

        A marker that does not read as numbers counts as a lease of the weight 1 of the class of the reader that does
        not wait.  A lease of the gate waits only below the smaller of its cap and its fair share of the gate leases, so
        a busy gate lease at its share does not stop the other leases.  A lease of the gate does not count the hunger of
        a placed build, which is only for the other leases (the first look of Ninja).  `room` is the room of the host for
        the share of a lease that is not of the gate (shared_slots()).  While a lease of the gate is hungry, such a
        lease shares only the quiet room.  Complexity: linear in the markers.
        """
        markers = self.markers()
        is_second = not self.is_gate and any(marker.is_gate and marker.is_hungry for marker in markers)
        quiet_room = self.quiet_room(markers, room) if is_second else 0
        share_size = self.shared_slots(markers, quiet_room if is_second else room)
        weight = self.weight
        gate_weight = self.weight if self.is_gate else 0
        gate_rows: list[Marker] = []
        waiting_other = 0
        hungry = 0
        peers: list[Marker] = []
        for marker in markers:
            if not marker.is_read:
                weight += 1
                continue
            is_hungry = marker.is_hungry and not (self.is_gate and marker.is_placed)
            hungry += int(is_hungry)
            gate_weight += marker.weight if marker.is_gate else 0
            if marker.is_gate and is_hungry:
                gate_rows.append(marker)
            waiting_other += int(not marker.is_gate and is_hungry and marker.used < marker.cap)
            if marker.is_gate == self.is_gate:
                weight += marker.weight
                if is_hungry:
                    peers.append(marker)
        most_gb = self.pool.most_gb
        waiting_gate = 0
        for row in gate_rows:
            fair = fair_share(self.pool.gate_slots, row.weight, gate_weight, most_gb, row.gb_per_job)
            waiting_gate += int(row.used < min(row.cap, fair))
        class_gb = most_gb if self.is_gate else None
        below = sum(
            1 for peer in peers if peer.used < fair_share(share_size, peer.weight, weight, class_gb, peer.gb_per_job)
        )
        return Demand(weight, waiting_gate, waiting_other, below, share_size, hungry, len(gate_rows), quiet_room)

    def set_gb_per_job(self, gb_per_job: float) -> None:
        """Give the lease a new memory of one job, such as a step of tests after a build, and write its marker.

        The lease holds the lock BUDGET_LOCK_NAME while it changes its reservation, as a take does (the budget).  From
        then on it keeps one slot while its tokens are idle, because the build has ended (the first look of Ninja).
        """
        self.least = 1
        with open(self.pool.directory / BUDGET_LOCK_NAME, "a", encoding="ascii") as handle:
            fcntl.flock(handle, fcntl.LOCK_EX)
            try:
                self.gb_per_job = gb_per_job
                self.mark()
            finally:
                fcntl.flock(handle, fcntl.LOCK_UN)

    def take_within_budget(self, count: int, read: Reader) -> int:
        """Take at most `count` free slots that the memory budget of the pool holds, and return the count (the budget).

        The lease holds the lock BUDGET_LOCK_NAME of the pool while it reads the reservations of the other live leases,
        takes its slots and writes its marker.  Two leases then never count the same free memory.  A lease with no slot
        takes one slot when no other lease holds a reservation, so a job on a small host still runs.
        """
        with open(self.pool.directory / BUDGET_LOCK_NAME, "a", encoding="ascii") as handle:
            fcntl.flock(handle, fcntl.LOCK_EX)
            try:
                others_gb = sum(marker.reserved_gb for marker in self.markers())
                outside_gb = self.outside_gb() * self.pool.overcommit
                reserved_gb = others_gb + self.used * self.gb_per_job + outside_gb
                fits = budget_jobs(self.pool, reserved_gb, read(), self.gb_per_job, count)
                if fits == 0 and self.held == 0 and others_gb == 0 and count > 0:
                    fits = 1
                taken = self.take(fits)
                self.mark()
                return taken
            finally:
                fcntl.flock(handle, fcntl.LOCK_UN)

    def close(self) -> None:
        """Free each slot, and remove the marker."""
        self.give(len(self._held))
        if self._marker >= 0:
            self._marker_path.unlink(missing_ok=True)
            os.close(self._marker)
            self._marker = -1


def is_locked_descriptor(descriptor: int) -> bool:
    """Tell if a different open file holds a lock of flock(2) on the file of a descriptor."""
    try:
        fcntl.flock(descriptor, fcntl.LOCK_SH | fcntl.LOCK_NB)
    except BlockingIOError:
        return True
    fcntl.flock(descriptor, fcntl.LOCK_UN)
    return False


def is_memory_short(lease: Lease, read: Reader) -> bool:
    """Tell if a lease has to make the host use less memory (the short memory).

    A lease of the gate and a pool with no such limit read nothing.  `read` gives the free memory of the host in GB.
    """
    if lease.is_gate or lease.pool.short_gb is None:
        return False
    free_gb = read()
    return free_gb is not None and free_gb < lease.pool.short_gb


def pulled_count(lease: Lease, demand: Demand, idle: int, idle_ticks: int) -> int:
    """Return the count of idle tokens that the pump pulls at one tick (the pool).

    A lease gives each idle token above its least slots while the memory is short.  A lease that is not of the gate
    gives each idle token above one while a lease of the gate is hungry and the quiet room is below 0.  A lease above its cap gives the idle tokens above its cap while a different lease waits that it makes room for
    (Demand.is_waiting_for()).  A lease above its fair share gives the idle tokens above that share while a hungry lease
    of its class holds less.  Else a lease gives its idle tokens after IDLE_TICKS ticks, with Lease.least slots as the
    minimum.  Each comparison takes the used slots of the lease (the lent slots).
    """
    if lease.is_short:
        return max(0, min(idle, lease.used - lease.least))
    fair = lease.fair_slots(demand)
    if not lease.is_gate and demand.hungry_gate and demand.quiet_room < 0:
        return max(0, min(idle, lease.used - 1))
    if lease.used > lease.kept_cap and demand.is_waiting_for(lease.is_gate):
        return min(idle, lease.used - lease.kept_cap)
    kept = max(fair, lease.least)
    if lease.used > kept and demand.peers_below_fair:
        return min(idle, lease.used - kept)
    return max(0, min(idle, lease.used - lease.least)) if idle_ticks >= IDLE_TICKS else 0


def most_used(lease: Lease, burst: int) -> int:
    """Return the most slots that a lease uses: `burst`, or the slots that a placed build keeps (the first look of
    Ninja)."""
    return min(burst, lease.least) if lease.least > 1 else burst


def grown_count(lease: Lease, demand: Demand, burst: int, room: int | None = None) -> int:
    """Return the count of slots that the pump tries to add at one tick to a lease that uses each slot (the pool).

    The count doubles the slots, and it is zero while the memory is short.  A lease grows to `burst` while no different
    lease waits that it makes room for (Demand.is_waiting_for()), and to its cap else.  A lease with a hungry peer below the fair share grows only to that
    share.  A lease that is not of the gate grows only into the quiet room while a lease of the gate is hungry, and it
    divides that room among the hungry leases outside the gate with itself.  `room` is the room of the host (room_of()): a lease grows only into its part of the room, rounded up (the load).  A lease of the gate
    divides the room among the hungry leases of the gate with itself, because no other lease grows while it is hungry.
    It also grows to its fair share with no room.  A different lease divides the room among each hungry lease with
    itself.  The limits count the used slots, so a lease gets one more slot for each one that it lent (the lent slots).
    """
    is_second = not lease.is_gate and demand.hungry_gate > 0
    if lease.is_short or (is_second and demand.quiet_room <= 0):
        return 0
    fair = lease.fair_slots(demand)
    limit = lease.kept_cap if demand.is_waiting_for(lease.is_gate) else most_used(lease, burst)
    if demand.peers_below_fair:
        limit = min(limit, max(lease.least, fair))
    if is_second:
        room = demand.quiet_room
    if room is not None:
        sharers = demand.hungry_gate if lease.is_gate else demand.hungry - (demand.hungry_gate if is_second else 0)
        in_room = lease.used + max(0, math.ceil(room / (sharers + 1)))
        limit = min(limit, max(in_room, fair) if lease.is_gate else in_room)
    return max(0, min(lease.held, limit - lease.used))


def must_give_back(lease: Lease, demand: Demand) -> bool:
    """Tell if a lease has to give slots back, so the pump waits for the next token that a child gives back (the pool).

    A lease gives back each slot above its fair share while a hungry lease of its class holds less than its own.  A lease
    that is not of the gate gives back each slot above one while a lease of the gate is hungry and the quiet room is
    below 0.  A lease above its cap
    gives back the slots above it while a different lease waits that it makes room for.  While the memory is short, a
    lease gives back each slot above its least ones.  Each comparison takes the used slots of the lease (the lent slots).
    """
    if lease.is_short and lease.used > lease.least:
        return True
    if lease.used > lease.kept_cap and demand.is_waiting_for(lease.is_gate):
        return True
    if not lease.is_gate and demand.hungry_gate > 0 and demand.quiet_room < 0 and lease.used > 1:
        return True
    return demand.peers_below_fair > 0 and lease.used > max(lease.least, lease.fair_slots(demand))


def pumped(
    lease: Lease,
    opened: jobserver.Valve,
    burst: int,
    read: Reader,
    stop: threading.Event,
    runnable: Reader = runnable_tasks,
) -> None:
    """Change the slots of a lease to the use of its job, each TICK_S seconds, until the stop event (the pool).

    The lease holds one slot more than the tokens of its jobserver.  The function puts one token for each new slot,
    and it frees one slot for each token that it pulls.  `burst` is the most slots of the lease, the jobs of its
    jobserver.  A growth adds at most the jobs that the memory budget of the pool holds (the budget), and only into the
    room of the host (the load).  `runnable` reads the runnable tasks of the host.
    """
    idle_ticks = 0
    hold_until = 0.0
    last = time.monotonic()
    is_draining = False
    average = runnable()
    while not stop.is_set():
        # A lease that must give slots back waits for the next token that a child gives back, and pulls it at once.  A
        # look at the other leases takes longer than a child needs to take the token again, so the look comes after
        # the pull.  Each other tick waits for the stop event.
        caught = 0
        if is_draining:
            caught = opened.pull(1) if opened.wait_idle(TICK_S) else 0
        elif stop.wait(TICK_S):
            break
        now = time.monotonic()
        lease.slot_seconds += lease.held * (now - last)
        last = now
        lease.lent = opened.lent()
        current = runnable()
        if current is not None:
            average = current if average is None else average + RUNNABLE_WEIGHT * (current - average)
        room = room_of(lease.pool, None if current is None or average is None else max(current, average))
        demand = lease.demand(room)
        lease.is_short = is_memory_short(lease, read)
        if lease.is_short:
            hold_until = now + HOLDOFF_S
        if caught and must_give_back(lease, demand):
            lease.give(caught)
        else:
            opened.put(caught)
        idle = opened.idle()
        if idle > 0:
            idle_ticks += 1
            pulled = opened.pull(pulled_count(lease, demand, idle, idle_ticks))
            lease.give(pulled)
            if lease.used < lease.least:
                opened.put(lease.take_within_budget(lease.least - lease.used, read))
            if pulled:
                idle_ticks = 0
                hold_until = now + HOLDOFF_S
            lease.hungry = False
        else:
            idle_ticks = 0
            lease.hungry = lease.used < most_used(lease, burst)
            count = grown_count(lease, demand, burst, room) if lease.hungry and now >= hold_until else 0
            opened.put(lease.take_within_budget(count, read) if count > 0 else 0)
        lease.mark()
        is_draining = must_give_back(lease, demand)
    lease.slot_seconds += lease.held * (time.monotonic() - last)


@dataclass(frozen=True, slots=True)
class Share:
    """The jobs of one lease: the jobserver, a client of it, its cap, the wait for the first slot, and the lease.

    `lease.slot_seconds` holds the sum of the slots over the time of the lease after the end of its block.
    """

    server: jobserver.Server
    client: jobserver.Client
    jobs: int
    wait_s: float
    lease: Lease

    @property
    def width(self) -> int:
        """The count for the option -j of a command of the lease: its jobs, at most MOST_WIDTH.

        A command takes its jobs from the jobserver.  It makes a thread for each one of -j, or it divides its work by
        that count.  A lease of a placed build has a job for each slot of the pool, which is far above both uses.
        """
        return min(self.jobs, MOST_WIDTH)

    @property
    def environment(self) -> dict[str, str]:
        """The variable MAKEFLAGS of the jobserver of the lease."""
        return {jobserver.VARIABLE: self.server.makeflags}


def start_count(pool: Pool, cap: int, runnable: float | None) -> int:
    """Return the slots that a lease takes at its start: START_SLOTS or its cap, at most the room of the host.

    The count is at least one slot, so a lease always starts (the load).
    """
    room = room_of(pool, runnable)
    count = min(START_SLOTS, cap)
    return count if room is None else max(1, min(count, room))


def held_flock(handle: IO[str], mode: int, stop: threading.Event | None, pause: Pause) -> bool:
    """Wait for a lock of flock(2) in a mode, and tell if the lock is held.  A set stop event gives False."""
    while True:
        try:
            fcntl.flock(handle, mode | fcntl.LOCK_NB)
            return True
        except BlockingIOError:
            if stop is not None and stop.is_set():
                return False
            pause(WAIT_S)


def held_shared(handle: IO[str], turn: IO[str], stop: threading.Event | None, pause: Pause) -> bool:
    """Pass the turnstile, and wait for the lock of LOCK_FILE in the shared mode (the turnstile).

    The function holds the lock of TURN_FILE only while it waits for the shared lock.  A set stop event gives False.
    """
    if not held_flock(turn, fcntl.LOCK_EX, stop, pause):
        return False
    try:
        return held_flock(handle, fcntl.LOCK_SH, stop, pause)
    finally:
        fcntl.flock(turn, fcntl.LOCK_UN)


@contextlib.contextmanager
def leased(
    root: Path,
    want: int,
    pool: Pool | None = None,
    read: Reader = available_gb,
    stop: threading.Event | None = None,
    pause: Pause = time.sleep,
    is_gate: bool = False,
    gb_per_job: float = GB_PER_JOB,
    is_capped: bool = False,
    weight: int = 1,
    runnable: Reader = runnable_tasks,
    later_gb: float | None = None,
    is_placed: bool = False,
    outside_gb: Callable[[], float] = no_memory,
) -> Iterator[Share | None]:
    """Hold a lease with the cap `want` of the pool for the block, and give its share (the pool).

    The block gets None when the stop event is set before the lease holds a slot.  The lease also holds LOCK_FILE of
    the repository of root in the shared mode (the lock, the turnstile).  A lease of the gate goes before each other
    lease (the priority of the gate).  The jobs of the share are the most slots of the lease.  A lease with
    `is_capped` never grows past its cap, and its most slots are its cap.  Each other lease bursts: its most slots
    are the size of the pool, or the jobs of the memory.  Only the gate takes a lease that bursts, because one run of
    the gate holds main and each other heavy job waits for it, so the gate may take the slots that no different
    lease wants.  The lease of a command takes step_leased(), which caps it at its jobs: the owner gives each job at
    most its -j slots, and a command that bursts past its -j can take the memory of the host.  The vessel of the gate
    is capped too (the vessel of assay.loop.gate).
    `gb_per_job` is the memory of one job of the lease, for its cap and for each growth (the memory).  `weight`
    multiplies the fair share of the lease in its class (the weight).  `runnable` reads the runnable tasks of the host,
    which limit the start and each growth of the lease (the load).  `later_gb` is the memory of one job that the caller
    gives the lease later (Lease.set_gb_per_job()), such as the memory of a test after a build.  The most slots stay
    fixed for the life of the lease, because its jobserver has one token for each, so they come from the smaller of
    the two memories.  Each growth reads the budget with the memory of that time.  With `is_placed`, the farm places the
    compiles of the lease, and the lease keeps PLACED_PART of the pool (the first look of Ninja).  The farm counts the
    memory of each compile (assay.loop.farm), so the most slots of such a lease that bursts are those of the pool.
    `outside_gb` reads the memory that these compiles hold, and the budget counts it beside the reservations of the
    leases.

    Raises:
        jobserver.JobserverError: If the jobserver of the lease cannot be made
        OSError: If the pool cannot be written
    """
    chosen = pool if pool is not None else host_pool()
    chosen.directory.mkdir(parents=True, exist_ok=True)
    lock = lock_path(root)
    lock.parent.mkdir(parents=True, exist_ok=True)
    started = time.monotonic()
    value = read()
    cap = jobs_for_memory(max(1, min(want, chosen.size)), lambda: value, gb_per_job)
    least_gb = gb_per_job if later_gb is None else min(gb_per_job, later_gb)
    most = chosen.size if is_placed else jobs_for_memory(chosen.size, lambda: value, least_gb)
    burst = min(jobserver.MAX_JOBS, cap if is_capped else max(cap, most))
    each = f", {gb_per_job:.2f} GB for each job" if gb_per_job != GB_PER_JOB else ""
    if value is None:
        check_report.write_line(f"memory: {MEMORY_FILE} gives no {MEMORY_FIELD}, so the lease keeps {cap} jobs")
    else:
        check_report.write_line(f"memory: available {value:.1f} GB, {cap} of {want} jobs, {burst} at most{each}")
    lease = Lease(chosen, cap, is_gate, weight, gb_per_job)
    lease.outside_gb = outside_gb
    lease.least = max(1, min(burst, int(chosen.size * PLACED_PART))) if is_placed else 1
    with open(lock, "a+", encoding="ascii") as handle, open(turn_path(root), "a", encoding="ascii") as turn:
        try:
            if not held_shared(handle, turn, stop, pause):
                yield None
                return
            lease.register()
            while True:
                tasks = runnable()
                demand = lease.demand(room_of(chosen, tasks))
                count = start_count(chosen, cap, tasks)
                if not lease.is_gate and demand.hungry_gate > 0:
                    count = max(1, min(count, demand.quiet_room))
                if lease.take_within_budget(count, read):
                    break
                if stop is not None and stop.is_set():
                    yield None
                    return
                pause(WAIT_S)
            wait_s = time.monotonic() - started
            lease.hungry = False
            lease.mark()
            halt = threading.Event()
            with (
                jobserver.serving(burst, lease.held - 1) as server,
                jobserver.valve(server.path) as opened,
                jobserver.connected(server.path) as client,
            ):
                pump = threading.Thread(target=pumped, args=(lease, opened, burst, read, halt, runnable), daemon=True)
                pump.start()
                try:
                    yield Share(server, client, burst, wait_s, lease)
                finally:
                    halt.set()
                    pump.join()
        finally:
            lease.close()


class WindowRefused(Exception):
    """The host gave no quiet window in the bounds of the caller, and the text gives the reason (the quiet window)."""


@dataclass(frozen=True, slots=True)
class WindowBounds:
    """The bounds of a quiet window in seconds: the wait for its start, and the drain of the leases that run."""

    wait_s: float = WINDOW_WAIT_S
    drain_s: float = WINDOW_DRAIN_S


# The bounds of a window whose caller gives none.
WINDOW_BOUNDS = WindowBounds()


def is_taken(handle: IO[str], mode: int) -> bool:
    """Take a lock of flock(2) in a mode with no wait, and tell if the lock is held."""
    try:
        fcntl.flock(handle, mode | fcntl.LOCK_NB)
    except BlockingIOError:
        return False
    return True


def is_ready_before(end: float, is_ready: Callable[[], bool], pause: Pause, clock: Callable[[], float]) -> bool:
    """Ask `is_ready` each WAIT_S seconds until it gives True or the clock passes `end`, and tell which one came."""
    while not is_ready():
        if clock() >= end:
            return False
        pause(WAIT_S)
    return True


def running_text(pool: Pool) -> str:
    """Return the count of the live leases of the pool and of their slots as a text (the quiet window)."""
    found = Lease(pool, 1, False).markers()
    return f"{len(found)} leases with {sum(marker.used for marker in found)} slots"


@contextlib.contextmanager
def quiet_window(
    root: Path,
    bounds: WindowBounds = WINDOW_BOUNDS,
    pool: Pool | None = None,
    pause: Pause = time.sleep,
    clock: Callable[[], float] = time.monotonic,
) -> Iterator[None]:
    """Hold the host with no session of the gate and no lease for the block (the quiet window).

    Args:
        root: A tree of the repository
        bounds: The most time of the wait for the start and of the drain
        pool: The slot pool, for the text of a refusal, or None for the pool of the host
        pause: The wait between two looks
        clock: The clock of the bounds, in seconds

    Raises:
        WindowRefused: If the window does not start in its bounds
    """
    chosen = pool if pool is not None else host_pool()
    lock = lock_path(root)
    lock.parent.mkdir(parents=True, exist_ok=True)
    end = clock() + bounds.wait_s
    with (
        open(lock, "a", encoding="ascii") as handle,
        open(gate_path(root), "a", encoding="ascii") as gate_handle,
        open(turn_path(root), "a", encoding="ascii") as turn,
    ):
        while True:
            if not is_ready_before(end, lambda: not is_gate_running(gate_handle), pause, clock):
                raise WindowRefused(f"a session of the gate ran at the end of the wait of {bounds.wait_s:g} s")
            if not is_ready_before(end, lambda: is_taken(turn, fcntl.LOCK_EX), pause, clock):
                raise WindowRefused(f"a different heavy step held the turnstile for the wait of {bounds.wait_s:g} s")
            try:
                is_settled = is_ready_before(
                    clock() + bounds.drain_s,
                    lambda: is_gate_running(gate_handle) or is_taken(handle, fcntl.LOCK_EX),
                    pause,
                    clock,
                )
                # The drain also ends for a session of the gate, and then it can hold no lock.  A second take of a lock
                # that this file holds changes nothing.
                has_lock = is_settled and is_taken(handle, fcntl.LOCK_EX)
            finally:
                fcntl.flock(turn, fcntl.LOCK_UN)
            if not is_settled:
                raise WindowRefused(f"{running_text(chosen)} did not end in the drain of {bounds.drain_s:g} s")
            if has_lock and not is_gate_running(gate_handle):
                break
            # The gate goes first, also when its session started at the moment of the lock.
            fcntl.flock(handle, fcntl.LOCK_UN)
        try:
            yield
        finally:
            fcntl.flock(handle, fcntl.LOCK_UN)


def is_host_step(root: Path) -> bool:
    """Tell if this process runs in a step whose parent holds the exclusive lock of the heavy steps (the command of a
    step).

    The variable alone proves nothing, because a process can outlive its step.  So the lock must be held too.
    """
    if os.environ.get(STEP_VARIABLE) != HOST_STEP_VALUE:
        return False
    try:
        with open(lock_path(root), "r+", encoding="ascii") as handle:
            return is_locked(handle, fcntl.LOCK_SH)
    except FileNotFoundError:
        return False


@contextlib.contextmanager
def gate_watch(root: Path, stop: threading.Event) -> Iterator[threading.Event]:
    """Look for a session of the gate during the block, and set `stop` when one starts, so its caller gives way.

    A session that starts in a quiet window waits for the end of the window, because the window holds the exclusive lock.
    A landing goes first, so the work in the window ends on `stop`.

    Args:
        root: A tree of the repository
        stop: The event that ends the work of the caller

    Yields:
        An event that is set when a session of the gate started
    """
    came, ended = threading.Event(), threading.Event()
    path = gate_path(root)
    path.parent.mkdir(parents=True, exist_ok=True)

    def look() -> None:
        """Look each GATE_WATCH_S seconds until a session starts or the block ends."""
        with open(path, "a", encoding="ascii") as handle:
            while not ended.wait(GATE_WATCH_S):
                if is_gate_running(handle) and not ended.wait(GATE_CONFIRM_S) and is_gate_running(handle):
                    came.set()
                    stop.set()
                    return

    watcher = threading.Thread(target=look, name="gate-watch", daemon=True)
    watcher.start()
    try:
        yield came
    finally:
        ended.set()
        watcher.join()


def step_leased(
    root: Path,
    jobs: int,
    pool: Pool | None = None,
    read: Reader = available_gb,
    gb_per_job: float = GB_PER_JOB,
    runnable: Reader = runnable_tasks,
    stop: threading.Event | None = None,
) -> contextlib.AbstractContextManager[Share | None]:
    """Hold the lease of a command with the cap `jobs` for the block, and give its share (the pool).

    The lease never grows past `jobs`, and its jobserver never holds more tokens than `jobs` less one: the owner gives
    each job at most its -j slots.  `loop heavy`, `loop test` and the nightly and release entries take their leases
    here.  The gate takes leased() with is_gate, which bursts (leased()).  The block gets None when the stop event is
    set before the lease holds a slot.
    """
    return leased(root, jobs, pool, read, stop, gb_per_job=gb_per_job, is_capped=True, runnable=runnable)


def build_directories(directory: Path, command: Sequence[str]) -> list[Path]:
    """Return the build directories that a command builds, in the order of their paths (the lock of a build directory).

    A word after a word of BUILD_DIRECTORY_WORDS names such a directory when that path, absolute or relative to
    `directory`, holds CACHE_FILE.  The words of a text for a shell count too, such as the text of `bash -c`.
    Complexity: linear in the words.
    """
    found: set[Path] = set()
    parts = [part.strip("\"';") for word in command for part in word.split()]
    for words in (command, parts):
        for option, value in itertools.pairwise(words):
            build_dir = (directory / value).resolve() if option in BUILD_DIRECTORY_WORDS else None
            if build_dir is not None and (build_dir / CACHE_FILE).is_file():
                found.add(build_dir)
    return sorted(found)


@dataclass(frozen=True, slots=True)
class BuildLock:
    """The held locks of some build directories (the lock of a build directory).

    Attributes:
        descriptors: The descriptor of each lock, for the command of the build
        variables: The variables that the command of the build gets
    """

    descriptors: tuple[int, ...]
    variables: dict[str, str]


@contextlib.contextmanager
def build_lock(
    build_dirs: Sequence[Path],
    stop: threading.Event | None = None,
    pause: Pause = time.sleep,
    environment: Mapping[str, str] = os.environ,
) -> Iterator[BuildLock | None]:
    """Hold the lock of each build directory for the block, and give the locks (the lock of a build directory).

    The function takes the locks in the order of the paths, so two commands with two directories never wait for each
    other.  It takes no lock of a directory of BUILD_LOCKS_VARIABLE.  The end of the block closes the descriptors and
    does not free the locks, because LOCK_UN would free them also for a process of the build that still runs.  The
    block gets None when the stop event is set before each lock is held.

    Raises:
        OSError: If a build directory does not exist, or its lock file cannot be written
    """
    above = [Path(name) for name in environment.get(BUILD_LOCKS_VARIABLE, "").split(os.pathsep) if name]
    wanted = sorted({build_dir.resolve() for build_dir in build_dirs} - set(above))
    descriptors: list[int] = []
    with contextlib.ExitStack() as stack:
        for build_dir in wanted:
            handle = stack.enter_context(open(build_dir / BUILD_LOCK_NAME, "a+", encoding="ascii"))
            if is_locked(handle, fcntl.LOCK_EX):
                handle.seek(0)
                check_report.write_line(
                    f"build lock: a build of the process {handle.read().strip() or 'with no number'} writes {build_dir}, "
                    f"so this one waits for its end"
                )
            if not held_flock(handle, fcntl.LOCK_EX, stop, pause):
                yield None
                return
            handle.truncate(0)
            handle.write(f"{os.getpid()}\n")
            handle.flush()
            descriptors.append(handle.fileno())
        names = os.pathsep.join(str(build_dir) for build_dir in (*above, *wanted))
        yield BuildLock(tuple(descriptors), {BUILD_LOCKS_VARIABLE: names} if names else {})


@contextlib.contextmanager
def stop_signals_handled(handler: Callable[[int, FrameType | None], object]) -> Iterator[None]:
    """Give each signal of STOP_SIGNALS a handler for the block, on the main thread (the stop of a command).

    A signal that this process ignores stays ignored, such as SIGHUP under nohup(1).
    """
    before = {number: signal.getsignal(number) for number in STOP_SIGNALS}
    handled = [number for number, present in before.items() if present is not signal.SIG_IGN]
    for number in handled:
        signal.signal(number, handler)
    try:
        yield
    finally:
        for number in handled:
            signal.signal(number, before[number])


def run_step(directory: Path, jobs: int, command: Sequence[str], stop: threading.Event) -> proc.Completed | None:
    """Run the command of a step with its lease and the locks of its build directories, and return its result.

    A set stop event stops the command (the stop of a command).  The result is None when the event is set before the
    command starts.

    Raises:
        proc.ToolFailed: If the command cannot start, or it runs past its limit
        jobserver.JobserverError: If the jobserver of the lease cannot be made
        OSError: If the pool or a lock file cannot be written
    """
    with build_lock(build_directories(directory, command), stop) as lock:
        if lock is None:
            return None
        gb_per_job = command_gb_per_job(directory, command)
        with step_leased(directory, jobs, gb_per_job=gb_per_job, stop=stop) as share:
            if share is None:
                return None
            environment = proc.environment({STEP_VARIABLE: STEP_VALUE, **lock.variables, **share.environment})
            environment.pop(BUILD_PARALLEL_VARIABLE, None)
            running = proc.start(
                proc.Command(
                    list(command),
                    timeout_s=proc.BUILD_S,
                    cwd=directory,
                    env=environment,
                    stdout=proc.Output.INHERIT,
                    stderr=proc.Output.INHERIT,
                    grace_s=STOP_GRACE_S,
                    stop=proc.Stop.INTERRUPT,
                    descriptors=lock.descriptors,
                )
            )
            while (completed := running.poll(WAIT_S)) is None:
                if stop.is_set():
                    return running.stop()
            return completed


def away_call(directory: Path, jobs: int, command: Sequence[str]) -> away.Call:
    """Return the call of a command for a second host (the second host)."""
    from assay.loop import away

    try:
        tree = git.toplevel(directory)
        repo = git.common_dir(tree).parent
    except git.GitError:
        tree = repo = directory
    inside = os.path.relpath(directory, tree)
    parts = [part.strip("\"';") for word in command for part in word.split()]
    build = next((part for part in parts if BUILD_NAME.fullmatch(part)), "")

    def words(far_tree: str, _given: str) -> list[str]:
        """Return the words of the call on the far host."""
        own = [sys.executable, os.path.join(far_tree, "utils", "bin", "loop"), "heavy"]
        return [*own, "-C", os.path.normpath(os.path.join(far_tree, inside)), "-j", str(jobs), "--", *command]

    must_build = not BUILDING_WORDS.isdisjoint(parts)
    return away.Call(str(repo), str(tree), build, jobs, words, b"", must_build, "loop heavy")


def exit_of(completed: proc.Completed) -> int:
    """Return the exit of a command as a shell gives it: the status, or SIGNAL_EXIT_BASE plus the number of a signal."""
    return completed.exit if completed.exit >= 0 else SIGNAL_EXIT_BASE - completed.exit


def main(argv: list[str]) -> int:
    """Run one command as a heavy step, and return its exit.

    Args:
        argv: The words after `loop heavy`

    Returns:
        The exit of the command, 128 plus the number of a signal that stopped the step, or 2 on a usage error
    """
    if "--" not in argv:
        check_report.write_line("loop heavy: put -- before the command", is_error=True)
        return ExitCode.USAGE
    split = argv.index("--")
    parser = cli.parser("loop heavy", "Run one command with a lease of the slot pool of the host.")
    parser.add_argument("-C", dest="directory", type=Path, default=Path.cwd(), help="the directory of the command")
    parser.add_argument("-j", dest="jobs", type=int, default=SLICE, help="the most slots of the lease")
    parser.add_argument(
        "--on",
        metavar="HOST",
        default="here",
        help="the host of the command: here, auto for the least busy one, or the name of a build host",
    )
    options = parser.parse_args(argv[:split])
    command = argv[split + 1 :]
    if not command:
        check_report.write_line("loop heavy: give a command after --", is_error=True)
        return ExitCode.USAGE
    if options.jobs < 1:
        check_report.write_line(f"loop heavy: -j takes a number above 0, not {options.jobs}", is_error=True)
        return ExitCode.USAGE
    with contextlib.ExitStack() as stack:
        if options.on != "here":
            from assay.loop import away
            from assay.loop.away_far import AwayError

            # A signal then stops the run on the far host as an interrupt of the terminal does.
            stack.enter_context(stop_signals_handled(signal.default_int_handler))
            try:
                call = away_call(options.directory.resolve(), options.jobs, command)
                far_exit = stack.enter_context(away.called(call, options.on))
            except AwayError as problem:
                check_report.write_line(f"loop heavy: {problem}", is_error=True)
                return ExitCode.USAGE
            if far_exit is not None:
                return far_exit
        return run_here(options.directory.resolve(), options.jobs, command)


def run_here(directory: Path, jobs: int, command: Sequence[str]) -> int:
    """Run one command as a heavy step of this host, and return its exit (the stop of a command)."""
    stop = threading.Event()
    received: list[int] = []

    def request_stop(number: int, _frame: FrameType | None) -> None:
        """Keep the number of a signal, and set the stop event."""
        received.append(number)
        stop.set()

    try:
        with stop_signals_handled(request_stop):
            completed = run_step(directory, jobs, command, stop)
    except (proc.ToolFailed, jobserver.JobserverError, OSError) as problem:
        check_report.write_line(f"loop heavy: {problem}", is_error=True)
        return ExitCode.TOOL_FAILED
    if received:
        name = signal.Signals(received[0]).name
        check_report.write_line(f"loop heavy: {name} stopped the command and its process group", is_error=True)
        return SIGNAL_EXIT_BASE + received[0]
    return ExitCode.TOOL_FAILED if completed is None else exit_of(completed)
