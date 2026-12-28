/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
/* The global ids of the thread that runs the program (GlobalTask.h).
 *
 * getpid and gettid give the ids of a thread in its own pid namespace.  Each
 * other program of the senses compares global ids, so a process in a
 * container needs its global ids, and only the kernel knows them.
 *
 * The program has the type syscall.  The kernel runs it with
 * BPF_PROG_TEST_RUN in the thread that made the call, and it copies the
 * context back.  The program attaches to nothing. */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

/* The context of the program.  Its layout is the wire contract with
 * CallerIdsArgs of GlobalTask.h. */
struct caller_ids_args {
    /* The id of the process in the high half, the id of the thread in the low
     * half. */
    __u64 pid_tgid;
};

SEC("syscall")
int read_caller_ids(struct caller_ids_args* args) {
    args->pid_tgid = bpf_get_current_pid_tgid();
    return 0;
}

char LICENSE[] SEC("license") = "Dual BSD/GPL";
