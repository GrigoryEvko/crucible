/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
#ifndef __CRUCIBLE_PERF_BPF_COMMON_H
#define __CRUCIBLE_PERF_BPF_COMMON_H

#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include <bpf/bpf_core_read.h>
#include "ring_ticket.h"

/* The process whose events the programs count.  The loader finds this constant by
 * its name in the type records and writes the id before the load of the programs.
 * It is the global id of the process, as each id of a helper and of a tracepoint
 * record is.  An id of getpid is not one in a container (GlobalId.h). */
const volatile __u32 target_tgid = 0;

#define MAX_STACK_DEPTH 127
#define MAX_ENTRIES 65536
#define MAX_STACKS 16384

struct offcpu_key {
    __s32 stack_id;
    __u32 tid;
};

struct offcpu_val {
    __u64 total_ns;
    __u64 count;
    __u64 max_ns;
};

struct syscall_stats {
    __u64 count;
    __u64 total_ns;
    __u64 max_ns;
    __u64 min_ns;
};

struct lock_key {
    __u64 addr; /* futex address in the user address space */
    __s32 stack_id;
    __u32 _pad;
};

struct lock_val {
    __u64 total_wait_ns;
    __u64 count;
    __u64 max_wait_ns;
};

struct fault_key {
    __s32 stack_id;
    __u32 tid;
};

struct fault_val {
    __u64 count;
    __u64 major_count;
};

#ifndef BPF_F_MMAPABLE
#define BPF_F_MMAPABLE (1U << 10)
#endif

#define TIMELINE_CAPACITY 4096
#define TIMELINE_MASK (TIMELINE_CAPACITY - 1)

/*
 * The commit word of a record holds the ticket of its write (the ring ticket
 * of ring_ticket.h). The size of a record divides the cache line of 64 bytes,
 * so no slot straddles two lines.
 */
struct timeline_sched_event {
    __u64 off_cpu_ns;
    __u32 tid;
    __u32 on_cpu; /* CPU core switched onto */
    __u64 ts_ns;
    __u64 commit; /* the ticket of the write */
};

struct timeline_syscall_event {
    __u64 duration_ns;
    __u32 tid;
    __u32 syscall_nr;
    __u64 ts_ns;
    __u64 commit; /* the ticket of the write */
};

struct timeline_lock_event {
    __u64 futex_addr;
    __u64 wait_ns;
    __u32 tid;
    __u32 _pad;
    __u64 ts_ns;
    __u64 commit; /* the ticket of the write */
    __u64 _pad8[3]; /* Rounds the record to one line. */
};

/*
 * write_idx counts each claim of a slot. dropped counts the claims whose write
 * dropped, and the events whose start found no room (count_lost_start). Neither
 * resets. The slot is write_idx masked to the capacity.
 * The header fills a whole cache line so that the events array starts
 * cache-aligned.
 */
struct timeline_header {
    __u64 write_idx;
    __u64 dropped;
    __u64 _pad[6];
};

struct sched_timeline {
    struct timeline_header hdr;
    struct timeline_sched_event events[TIMELINE_CAPACITY];
};

struct syscall_timeline {
    struct timeline_header hdr;
    struct timeline_syscall_event events[TIMELINE_CAPACITY];
};

struct lock_timeline {
    struct timeline_header hdr;
    struct timeline_lock_event events[TIMELINE_CAPACITY];
};

/*
 * Counts an event whose start found no room in its map as dropped, in the map of
 * the ring. The end of the event finds no start, so neither the ring nor the
 * counter of the object holds the event.
 */
static __always_inline void count_lost_start(void* ring_map) {
    __u32 zero = 0;
    struct timeline_header* header = bpf_map_lookup_elem(ring_map, &zero);
    if (header) __sync_fetch_and_add(&header->dropped, 1);
}

#define PMU_SAMPLE_CAPACITY 32768
#define PMU_SAMPLE_MASK (PMU_SAMPLE_CAPACITY - 1)

/*
 * One record per hardware counter overflow. event_type is 0 for cycles,
 * 1 for L1D miss, 2 for LLC miss, 3 for branch miss, 4 for DTLB miss,
 * 5 for AMD IBS-Op, 6 for AMD IBS-Fetch, 7 for major page fault,
 * 8 for CPU migration and 9 for alignment fault.
 */
struct pmu_sample_event {
    __u64 ip; /* instruction pointer in the user address space */
    __u32 tid;
    __u8 event_type;
    __u8 _pad[3];
    __u64 ts_ns;
    __u64 commit; /* the ticket of the write */
};

struct pmu_sample_timeline {
    struct timeline_header hdr;
    struct pmu_sample_event events[PMU_SAMPLE_CAPACITY];
};

/*
 * The target_tgid != 0 test rejects the case where no loader wrote the id.
 * Without it the idle task, whose tgid is 0, matches every call and fills the
 * downstream maps with swapper records.
 */
static __always_inline bool is_target(void) {
    __u32 tgid = bpf_get_current_pid_tgid() >> 32;
    return target_tgid != 0 && tgid == target_tgid;
}

static __always_inline __u32 get_tid(void) { return (__u32)bpf_get_current_pid_tgid(); }

/*
 * A load of a field through a pointer that a raw tracepoint (tp_btf) hands
 * over.  The verifier knows the type of such a pointer, so the program loads
 * from it with no call of a helper.  The offset relocates at the load of the
 * program, as the one of BPF_CORE_READ does.
 */
#define TRUSTED_READ(src, field) (*__builtin_preserve_access_index(&(src)->field))

/*
 * True when task is a thread of the target process.  A raw tracepoint of the
 * scheduler runs for each task of the host.  This test is one load, so a
 * program does it before each other work.
 */
static __always_inline bool is_target_task(struct task_struct* task) {
    return target_tgid != 0 && (__u32)TRUSTED_READ(task, tgid) == target_tgid;
}

/*
 * The state that the sched_switch tracepoint gives for an outgoing task when
 * __schedule runs in its preempt mode: TASK_REPORT_MAX of the kernel, which
 * is TASK_REPORT_IDLE << 1, that is 0x80 << 1 = 0x100.
 * __trace_sched_switch_state of include/trace/events/sched.h gives it for each
 * such switch, whatever the state of the task.  __schedule runs in that mode
 * when a tick or a wakeup preempts a task in kernel mode.  A task that stays
 * runnable gives 0 for each other switch: a yield, or the schedule on the
 * return to user mode after a tick asked for one.  A task that waits gives one
 * bit of its sleep state, below 0x100.  So a test of 0 alone misses each
 * preemption in kernel mode.
 */
#define SCHED_SWITCH_PREEMPTED 0x100L

/*
 * True when the outgoing task can still run: the switch is involuntary.  The
 * kernel counts the same switches in nivcsw of the task, and each other
 * switch in nvcsw.
 */
static __always_inline bool is_involuntary_switch(long prev_state) {
    return prev_state == 0 || prev_state == SCHED_SWITCH_PREEMPTED;
}

#endif /* __CRUCIBLE_PERF_BPF_COMMON_H */
