/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
/* The steal clock of the host for each CPU of a list (StealClock.h).
 *
 * steal_time is the record of each CPU that a KVM host shares with its guest.
 * Its word steal holds the nanoseconds that the host gave the vCPU of that CPU
 * to other work, and the host writes it at each entry of the vCPU.  So a read
 * from any CPU sees the steal of a vCPU as of its last entry, and the tick of
 * the guest does not delay it, as it delays the steal column of /proc/stat.
 * The host makes version odd while it writes and even after, so a read under
 * one even version that does not change is whole.  The record exists only on
 * x86, where the processor keeps two loads in their order, so the three
 * volatile loads need no barrier.  A kernel with no such record refuses the
 * load of the program, and the facade is then not available.
 *
 * The program has the type syscall.  The reader runs it with
 * BPF_PROG_TEST_RUN.  The context carries the list of CPUs in, and the kernel
 * copies the context back with one state and one value for each CPU.  The
 * read of one CPU tries STEAL_CLOCK_TRIES times.  After the last try it gives
 * the state torn and no value, and never a value of two writes. */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

/* The header of a kernel for a different processor does not define the record.
 * This definition has the members that the program reads, so the program compiles
 * there too.  Such a kernel has no steal_time and refuses the load. */
#if !defined(__TARGET_ARCH_x86)
struct kvm_steal_time {
    __u64 steal;
    __u32 version;
};
#endif

/* The most CPUs of one read, and the tries of the read of one CPU.  The
 * facade of StealClock.h holds the same numbers (kStealClockMaxCpus and
 * kStealClockTries). */
#define STEAL_CLOCK_MAX_CPUS 64
#define STEAL_CLOCK_TRIES 4

/* The state of the read of one CPU (StealState of StealClock.h). */
#define STEAL_STATE_NOT_READ 0
#define STEAL_STATE_WHOLE 1
#define STEAL_STATE_TORN 2
#define STEAL_STATE_NO_CPU 3

/* The context of the program.  Its layout is the wire contract with
 * StealClockArgs of StealClock.h. */
struct steal_clock_args {
    __u32 count;
    __u32 pad_after_count;
    __u32 cpus[STEAL_CLOCK_MAX_CPUS];
    __u64 steal_ns[STEAL_CLOCK_MAX_CPUS];
    __u8 states[STEAL_CLOCK_MAX_CPUS];
};

extern const struct kvm_steal_time steal_time __ksym;

SEC("syscall")
int read_steal_clock(struct steal_clock_args* args) {
    __u32 count = args->count;
    if (count > STEAL_CLOCK_MAX_CPUS) count = STEAL_CLOCK_MAX_CPUS;
    /* The loop stays rolled, and each pass reads one CPU.  The index of the
     * pass goes through an empty asm and a mask.  So the compiler keeps one
     * index for the three arrays, and the verifier sees a bound on it.  A pass
     * writes the two values of its slot one time, at its end.  Each part keeps
     * the pending branches of the verifier below its limit of 8192. */
#pragma GCC unroll 0
    for (__u32 i = 0; i < STEAL_CLOCK_MAX_CPUS; ++i) {
        if (i >= count) break;
        __u32 slot = i;
        asm volatile("" : "+r"(slot));
        slot &= STEAL_CLOCK_MAX_CPUS - 1;
        __u64 steal = 0;
        __u8 state = STEAL_STATE_NO_CPU;
        const struct kvm_steal_time* record = bpf_per_cpu_ptr(&steal_time, args->cpus[slot]);
        if (record) {
            state = STEAL_STATE_TORN;
#pragma GCC unroll 4
            for (int attempt = 0; attempt < STEAL_CLOCK_TRIES; ++attempt) {
                const __u32 before = *(const volatile __u32*)&record->version;
                const __u64 value = *(const volatile __u64*)&record->steal;
                const __u32 after = *(const volatile __u32*)&record->version;
                if (before == after && (before & 1) == 0) {
                    steal = value;
                    state = STEAL_STATE_WHOLE;
                    break;
                }
            }
        }
        args->steal_ns[slot] = steal;
        args->states[slot] = state;
    }
    return 0;
}

char LICENSE[] SEC("license") = "Dual BSD/GPL";
