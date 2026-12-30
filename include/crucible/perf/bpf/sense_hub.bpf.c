/* SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause */
/* target_tgid, is_target(), is_target_task(), get_tid() and TRUSTED_READ() come
 * from the included header. */
#include "common.h"

#define AF_INET 2
#define AF_INET6 10
#define AF_UNIX 1
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define IPPROTO_TCP 6
#define TCP_CLOSE 7

#define STYPE_UDP 1
#define STYPE_UNIX 2

#define FUTEX_WAIT 0
#define FUTEX_WAIT_BITSET 9
#define FUTEX_LOCK_PI 6
#define FUTEX_CMD_MASK 127

#define MM_FILEPAGES 0
#define MM_ANONPAGES 1
#define MM_SWAPENTS 2
#define MM_SHMEMPAGES 3

#define RECLAIM_WB_ANON 0x0001u

#define TCP_CA_Loss 4

#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGSEGV 11
#define SIGABRT 6

static __always_inline __u32 get_tgid(void) { return bpf_get_current_pid_tgid() >> 32; }

/*
 * Userspace mmaps the counter array and indexes it by these values. The order
 * is the shared contract, and the groups of eight are laid out so that one
 * domain occupies one cache line. The slots 0 to 7 are the gauges that a program adds
 * to and takes from. The slots 8 to 47 are the counters that many CPUs can add to at one
 * time, and each CPU has a word of its own for them (counters). The other ones are rare.
 */
enum sense_idx {
    NET_TCP_ESTABLISHED = 0,
    NET_TCP_LISTEN = 1,
    NET_TCP_TIME_WAIT = 2,
    NET_TCP_CLOSE_WAIT = 3,
    NET_TCP_OTHER = 4,
    NET_UDP_ACTIVE = 5,
    NET_UNIX_ACTIVE = 6,
    FD_CURRENT = 7,

    NET_RX_BYTES = 8,
    NET_TX_BYTES = 9,
    FD_OPEN_OPS = 10,
    IO_READ_BYTES = 11,
    IO_WRITE_BYTES = 12,
    IO_READ_OPS = 13,
    IO_WRITE_OPS = 14,
    MEM_MMAP_COUNT = 15,

    MEM_MUNMAP_COUNT = 16,
    MEM_PAGE_FAULTS_MIN = 17,
    MEM_PAGE_FAULTS_MAJ = 18,
    MEM_BRK_CALLS = 19,
    SCHED_CTX_VOL = 20,
    SCHED_CTX_INVOL = 21,
    SCHED_MIGRATIONS = 22,
    SCHED_RUNTIME_NS = 23,

    SCHED_WAIT_NS = 24,
    FUTEX_WAIT_COUNT = 25,
    FUTEX_WAIT_NS = 26,
    THREADS_CREATED = 27,
    SCHED_SLEEP_NS = 28,
    SCHED_IOWAIT_NS = 29,
    SCHED_BLOCKED_NS = 30,
    WAKEUPS_RECEIVED = 31,

    KERNEL_LOCK_COUNT = 32,
    KERNEL_LOCK_NS = 33,
    SOFTIRQ_STOLEN_NS = 34,
    THREADS_EXITED = 35,
    CPU_FREQ_CHANGES = 36,
    WAKEUPS_SENT = 37,
    _RESERVED_38 = 38,
    _RESERVED_39 = 39,

    DISK_READ_BYTES = 40,
    DISK_WRITE_BYTES = 41,
    DISK_IO_LATENCY_NS = 42,
    DISK_IO_COUNT = 43,
    PAGE_CACHE_MISSES = 44,
    READAHEAD_PAGES = 45,
    WRITE_THROTTLE_JIFFIES = 46,
    IO_UNPLUG_COUNT = 47,

    RSS_ANON_BYTES = 48,
    RSS_FILE_BYTES = 49,
    RSS_SWAP_ENTRIES = 50,
    RSS_SHMEM_BYTES = 51,
    DIRECT_RECLAIM_COUNT = 52,
    DIRECT_RECLAIM_NS = 53,
    SWAP_OUT_PAGES = 54,
    THP_COLLAPSE_OK = 55,

    THP_COLLAPSE_FAIL = 56,
    NUMA_MIGRATE_PAGES = 57,
    COMPACTION_STALLS = 58,
    EXTFRAG_EVENTS = 59,
    TCP_RETRANSMIT_COUNT = 60,
    TCP_RST_SENT = 61,
    TCP_ERROR_COUNT = 62,
    SKB_DROP_COUNT = 63,

    TCP_MIN_SRTT_US = 64,
    TCP_MAX_SRTT_US = 65,
    TCP_LAST_CWND = 66,
    TCP_CONG_LOSS = 67,
    SIGNAL_FATAL_COUNT = 68,
    SIGNAL_LAST_SIGNO = 69,
    OOM_KILLS_SYSTEM = 70,
    OOM_KILL_US = 71,

    RECLAIM_STALL_LOOPS = 72,
    THERMAL_MAX_TRIP = 73,
    MCE_COUNT = 74,
    FUTEX_DROPS = 75,

    /* The debt of a gauge: how far its sum stood below zero at the lowest. The slots
     * 76 to 83 belong to the gauges 0 to 7 in their order. See gauge_sub. */
    NET_TCP_ESTABLISHED_DEBT = 76,
    NET_TCP_LISTEN_DEBT = 77,
    NET_TCP_TIME_WAIT_DEBT = 78,
    NET_TCP_CLOSE_WAIT_DEBT = 79,

    NET_TCP_OTHER_DEBT = 80,
    NET_UDP_ACTIVE_DEBT = 81,
    NET_UNIX_ACTIVE_DEBT = 82,
    FD_CURRENT_DEBT = 83,

    /* The writes that failed and the ends with no start, one count for each group of
     * programs. A drop hides a time or an update of a gauge, and no event. */
    TCP_DROPS = 84,
    SOCKET_DROPS = 85,
    LOCK_DROPS = 86,
    RECLAIM_DROPS = 87,

    DISK_DROPS = 88,
    SCHED_DROPS = 89,
    SOFTIRQ_DROPS = 90,
    _RESERVED_91 = 91,
    _RESERVED_92 = 92,
    _RESERVED_93 = 93,
    _RESERVED_94 = 94,
    _RESERVED_95 = 95,

    NUM_COUNTERS = 96,
};

/*
 * The map begins with one word for each slot, which all CPUs share. Behind them stand
 * CPU_ROWS rows of ROW_WORDS words, for the slots from ROW_FIRST on. A program adds to a
 * slot of a row in the row of its CPU, and a reader sums the rows. So on a host of up to
 * CPU_ROWS CPUs, no CPU waits for a line of a row that another one writes. With more CPUs,
 * two share a row, and the counts stay right because each addition is atomic. A row is
 * five cache lines, so no line is in two rows.
 *
 * A word that a program sets, raises or takes from needs one place for all CPUs, so its
 * slot is outside of the rows. The rare counters are there too, because a reader pays for
 * each line of each row.
 */
#define CPU_ROWS 256
#define ROW_FIRST NET_RX_BYTES
#define ROW_WORDS 40

struct {
    __uint(type, BPF_MAP_TYPE_ARRAY);
    __uint(max_entries, NUM_COUNTERS + CPU_ROWS * ROW_WORDS);
    __type(key, __u32);
    __type(value, __u64);
    __uint(map_flags, BPF_F_MMAPABLE);
} counters SEC(".maps");

/*
 * Each map that holds the start of an event is a plain HASH. A write to a full one
 * fails, so the end of the event finds no start and counts a drop, and a reader knows of
 * the loss. An LRU_HASH would evict the start of an event that still runs.
 * A start whose end never comes stays until the next start of the same key, or until
 * the thread ends (sense_process_exit).
 */

/*
 * One bit for each descriptor whose open the hub counted, until its close. So the close of
 * another descriptor takes nothing from the gauge, such as one from before the load or one
 * of a call that the hub does not count. A close that the kernel did not show to the hub
 * leaves its bit, and the next open of that number then adds nothing, so the gauge is right
 * again. A descriptor past the last bit counts a drop.
 */
#define FD_WORDS 1024
struct {
    __uint(type, BPF_MAP_TYPE_ARRAY);
    __uint(max_entries, FD_WORDS);
    __type(key, __u32);
    __type(value, __u64);
} open_fds SEC(".maps");

/* The kind of each open socket, by the number of its descriptor. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 4096);
    __type(key, __u32);
    __type(value, __u8);
} socket_fds SEC(".maps");

struct socket_args {
    __u32 domain;
    __u32 type;
};

/* The arguments of the socket() call that each thread is in. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 256);
    __type(key, __u32);
    __type(value, struct socket_args);
} socket_enter SEC(".maps");

/* The TCP sockets of the process, by the address of the socket. The low 16 bits hold the slot
 * of the gauge that has the socket. The high 16 bits hold the port of a listening socket that
 * tcp_listeners counts, or zero. A socket of another process has no entry. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 4096);
    __type(key, __u64);
    __type(value, __u32);
} tcp_socks SEC(".maps");

/* The network namespace whose listening sockets tcp_listeners counts: the one of the first
 * listening socket of the process, or zero before it. */
struct {
    __uint(type, BPF_MAP_TYPE_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, __u64);
} tcp_listen_net SEC(".maps");

/* The count of the listening sockets of the process on each port. A word holds the counts of
 * four ports, with 16 bits for each. Each change is one atomic addition, and no entry comes or
 * goes, so threads that open and close listening sockets on one port at one time lose none. A
 * count does not go below zero, because only a socket that it holds leaves it (tcp_socks). */
#define PORTS_OF_A_WORD 4
#define MOST_LISTENERS 0xFF00
struct {
    __uint(type, BPF_MAP_TYPE_ARRAY);
    __uint(max_entries, 65536 / PORTS_OF_A_WORD);
    __type(key, __u32);
    __type(value, __u64);
} tcp_listeners SEC(".maps");

/* The time at which each thread of our_tids left its CPU. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 1024);
    __type(key, __u32);
    __type(value, __u64);
} switch_ts SEC(".maps");

/* The load puts one tid in this map, the tid of the thread that loads the
 * hub, and no later thread enters it.  So each count that reads this map
 * covers that one thread. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 4096);
    __type(key, __u32);
    __type(value, __u8);
} our_tids SEC(".maps");

/* The start of the futex wait of each thread. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 1024);
    __type(key, __u32);
    __type(value, __u64);
} futex_ts SEC(".maps");

/* The start of the wait of each thread for a lock of the kernel. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 1024);
    __type(key, __u32);
    __type(value, __u64);
} lock_ts SEC(".maps");

/*
 * One slot per softirq vector, of which the kernel defines ten. A softirq can
 * nest on another on the same CPU, and separate slots keep the outer start
 * timestamp intact while the inner one runs.
 */
struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 10);
    __type(key, __u32);
    __type(value, __u64);
} softirq_ts SEC(".maps");

/* The start of the direct reclaim of each thread. */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 256);
    __type(key, __u32);
    __type(value, __u64);
} reclaim_ts SEC(".maps");

/*
 * The key is the pointer of the request, which one request holds at a time. A driver
 * path that completes a request without the done tracepoint leaves its start. The next
 * start of that request writes a new time.
 */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, 4096);
    __type(key, __u64);
    __type(value, __u64);
} bio_ts SEC(".maps");

struct {
    __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
    __uint(max_entries, 1);
    __type(key, __u32);
    __type(value, __u64);
} tcp_probe_ts SEC(".maps");

/* Adds delta to counter, in the row of this CPU when its slot has one. The compiler
 * decides that for a constant counter. The addition is atomic: a program that loses its
 * CPU, or that an interrupt stops, shares the row with the next program there.
 *
 * The parameter puts the enum into the types of this object, and a test compares its
 * names and numbers with the ones of the reader. */
static __always_inline void counter_add(enum sense_idx counter, __u64 delta) {
    __u32 idx = counter;
    __u32 place = idx - ROW_FIRST;
    if (place < ROW_WORDS)
        idx = NUM_COUNTERS + (bpf_get_smp_processor_id() & (CPU_ROWS - 1)) * ROW_WORDS + place;
    __u64* val = bpf_map_lookup_elem(&counters, &idx);
    if (val) __sync_fetch_and_add(val, delta);
}

/* Each function below writes the word that all CPUs share. */

/* Not atomic. A lost update on a gauge costs one stale reading. */
static __always_inline void counter_set(__u32 idx, __u64 new_val) {
    __u64* val = bpf_map_lookup_elem(&counters, &idx);
    if (val) *val = new_val;
}

/*
 * A plain read-then-write loses the larger value when two CPUs interleave, so
 * the write commits only if the compared value is still in place. The loop is
 * bounded because the verifier has to see it terminate. When four other CPUs raise
 * the value in between and it still is too low, the write is lost and drops counts it.
 */
static __always_inline void counter_max(__u32 idx, __u64 new_val, enum sense_idx drops) {
    __u64* val = bpf_map_lookup_elem(&counters, &idx);
    if (!val) return;
#pragma GCC unroll 4
    for (int i = 0; i < 4; i++) {
        __u64 cur = *val;
        if (new_val <= cur) return;
        if (__sync_val_compare_and_swap(val, cur, new_val) == cur) return;
    }
    if (*val < new_val) counter_add(drops, 1);
}

/* Zero means unset, so it is never a candidate minimum. */
static __always_inline void counter_min_nz(__u32 idx, __u64 new_val) {
    if (new_val == 0) return;
    __u64* val = bpf_map_lookup_elem(&counters, &idx);
    if (!val) return;
#pragma GCC unroll 4
    for (int i = 0; i < 4; i++) {
        __u64 cur = *val;
        if (cur != 0 && new_val >= cur) return;
        if (__sync_val_compare_and_swap(val, cur, new_val) == cur) return;
    }
}

/* Adds one to a gauge. gauge_sub must see each addition in the word that it takes from. */
static __always_inline void gauge_add(__u32 idx) {
    __u64* val = bpf_map_lookup_elem(&counters, &idx);
    if (val) __sync_fetch_and_add(val, 1);
}

/*
 * Takes one from a gauge that does not go below zero. A close of a descriptor
 * inherited through exec has no matching open on this side, so the gauge can be zero
 * already. The gauge is two words. The first is the plain sum of all adds and all
 * subtractions, which goes below zero then. The second is the debt: how far the sum
 * stood below zero at the lowest. The gauge is their sum, and the reader adds them.
 * Each step is atomic and none gives anything back, so the order of the CPUs does not
 * change the end.
 */
static __always_inline void gauge_sub(__u32 idx, __u32 debt_idx, enum sense_idx drops) {
    __u64* val = bpf_map_lookup_elem(&counters, &idx);
    if (!val) return;
    __s64 after = (__s64)__sync_fetch_and_sub(val, 1) - 1;
    if (after < 0) counter_max(debt_idx, (__u64)-after, drops);
}

/*
 * Each struct below mirrors one tracepoint format, and the offsets are the
 * kernel's, not this program's. They are hand-rolled where vmlinux.h has no
 * clean type for the event. Where the kernel type does exist, the handler
 * takes it and reads through BPF_CORE_READ so that the offsets relocate at
 * load time.
 */

/* vmscan/mm_vmscan_write_folio */
struct sense_write_folio_ctx {
    __u16 common_type;
    __u8 common_flags;
    __u8 common_preempt_count;
    __s32 common_pid;
    unsigned long pfn; /* offset 8 */
    __s32 reclaim_flags; /* offset 16 */
};

/* kmem/mm_page_alloc_extfrag */
struct sense_extfrag_ctx {
    __u16 common_type;
    __u8 common_flags;
    __u8 common_preempt_count;
    __s32 common_pid;
    unsigned long pfn; /* offset 8 */
    __s32 alloc_order; /* offset 16 */
    __s32 fallback_order; /* offset 20 */
    __s32 alloc_migratetype; /* offset 24 */
    __s32 fallback_migratetype; /* offset 28 */
    __s32 change_ownership; /* offset 32 */
};

/* The compiler can make a table of this switch. After a test of the state in the caller, it
 * also leaves out the check of the place in the table, and the verifier refuses the read then.
 * The empty statement makes the compiler forget that test. */
static __always_inline __u32 tcp_state_to_idx(int state) {
    asm volatile("" : "+r"(state));
    switch (state) {
        case 1:
            return NET_TCP_ESTABLISHED;
        case 10:
            return NET_TCP_LISTEN;
        case 6:
            return NET_TCP_TIME_WAIT;
        case 8:
            return NET_TCP_CLOSE_WAIT;
        default:
            return NET_TCP_OTHER;
    }
}

/*
 * The programs of this file with the section tp_btf are raw tracepoints. The
 * context is the array of the arguments of the tracepoint, and each comment names
 * the slots that the program reads. A slot of a type of 32 bits or less gets a cast
 * to that type.
 *
 * The end of a tracepoint program waits for the kernel one time for each program,
 * and the end of a raw one does not. So the hub ends faster.
 *
 * The kernel skips a raw program while the same program is busy on the CPU, and it
 * counts the skipped runs. A raw program runs with the preemption of its event. Where
 * the event fires with preemption or interrupts off, as the ones of the scheduler do,
 * no other task gets the CPU inside of the program. A program of a tracepoint record
 * always runs with preemption off, other than one of a system call.
 *
 * Five events keep the program of a tracepoint record. rss_stat needs a sum over
 * the CPUs, mm_page_alloc_extfrag the type of the block of a page, and
 * mm_vmscan_write_folio a page flag whose number the kernel chooses. The record
 * holds each of them, and a raw program cannot read them with a relocated load.
 * inet_sock_set_state and tcp_probe fire often and in a task that can lose its CPU, so
 * the kernel would skip many of their raw runs under a load of more threads than CPUs.
 */

/* The network namespace of the socket of a change. A connection that comes in has the one of
 * its listening socket, and its port too. */
static __always_inline __u64 net_of(struct trace_event_raw_inet_sock_set_state* ctx) {
    const struct sock* sock = ctx->skaddr;
    return (__u64)BPF_CORE_READ(sock, __sk_common.skc_net.net);
}

static __always_inline __u64* find_listen_net(void) {
    __u32 only = 0;
    return bpf_map_lookup_elem(&tcp_listen_net, &only);
}

/* The word of tcp_listeners that holds the count of port, and the place of the count in it. */
static __always_inline __u64* find_listeners(__u32 port) {
    __u32 word = port / PORTS_OF_A_WORD;
    return bpf_map_lookup_elem(&tcp_listeners, &word);
}
static __always_inline __u32 shift_of(__u32 port) { return port % PORTS_OF_A_WORD * 16; }

/* True when a listening socket of the process has the network and the port of the connection
 * that comes in with ctx. */
static __always_inline bool has_listener(struct trace_event_raw_inet_sock_set_state* ctx) {
    __u64* net = find_listen_net();
    if (!net || *net == 0 || *net != net_of(ctx)) return false;
    __u32 port = ctx->sport;
    __u64* listeners = find_listeners(port);
    return listeners && (*listeners >> shift_of(port) & 0xFFFF) != 0;
}

/* Counts the listening socket of ctx, and gives its port. Gives zero for a socket that
 * tcp_listeners cannot hold, and counts a drop: a socket with no port yet, one of a second
 * network, or one more than the count of a port takes. */
static __always_inline __u32 add_listener(struct trace_event_raw_inet_sock_set_state* ctx) {
    __u32 port = ctx->sport;
    __u64 net = net_of(ctx);
    __u64* kept_net = find_listen_net();
    __u64* listeners = find_listeners(port);
    if (port != 0 && kept_net && listeners && (*listeners >> shift_of(port) & 0xFFFF) < MOST_LISTENERS) {
        __u64 first = __sync_val_compare_and_swap(kept_net, 0, net);
        if (first == 0 || first == net) {
            __sync_fetch_and_add(listeners, 1ULL << shift_of(port));
            return port;
        }
    }
    counter_add(TCP_DROPS, 1);
    return 0;
}

/* Takes a socket from the count of port, which add_listener gave. Zero stands for no socket. */
static __always_inline void remove_listener(__u32 port) {
    if (port == 0) return;
    __u64* listeners = find_listeners(port);
    if (listeners) __sync_fetch_and_sub(listeners, 1ULL << shift_of(port));
}

/*
 * A change of a TCP socket can fire on any task: a softirq handles a packet on the task that
 * it interrupts, or on the idle task. So the task of a change does not tell whose socket it
 * is, and the hub knows the sockets of the process by their addresses.
 *
 * Two changes come only from a call of the owner: the one to LISTEN and the one to SYN_SENT.
 * A new connection starts as a copy of its listening socket, so its first change leaves the
 * state LISTEN. It belongs to the process when a listening socket of the process has its port.
 * The hub does not know a socket from before the load, and one that listens with no bind has
 * no port yet at its change, so the connections to such a socket do not count.
 *
 * A change of a socket of another process costs one lookup of its address. The first change of
 * a connection that comes in also compares its network and reads the count of its port.
 *
 * The lock of a socket orders its changes.
 */
SEC("tracepoint/sock/inet_sock_set_state")
int sense_tcp_state(struct trace_event_raw_inet_sock_set_state* ctx) {
    int oldstate = ctx->oldstate;
    int newstate = ctx->newstate;
    if (ctx->protocol != IPPROTO_TCP || target_tgid == 0) return 0;

    __u64 address = (__u64)ctx->skaddr;
    __u32* kept = bpf_map_lookup_elem(&tcp_socks, &address);
    if (kept) {
        __u32 entry = *kept;
        __u32 gauge = entry & 0xFFFF;
        gauge_sub(gauge, NET_TCP_ESTABLISHED_DEBT + gauge, TCP_DROPS);
        remove_listener(entry >> 16);
    } else if (oldstate == TCP_LISTEN && newstate == TCP_SYN_RECV) {
        if (!has_listener(ctx)) return 0;
    } else if ((newstate != TCP_LISTEN && newstate != TCP_SYN_SENT) || !is_target()) {
        return 0;
    }

    if (newstate == TCP_CLOSE) {
        bpf_map_delete_elem(&tcp_socks, &address);
        return 0;
    }
    __u32 gauge = tcp_state_to_idx(newstate);
    __u32 port = newstate == TCP_LISTEN ? add_listener(ctx) : 0;
    __u32 entry = port << 16 | gauge;
    if (bpf_map_update_elem(&tcp_socks, &address, &entry, BPF_ANY) != 0) {
        remove_listener(port);
        counter_add(TCP_DROPS, 1);
        return 0;
    }
    gauge_add(gauge);
    return 0;
}

/*
 * The system calls that the hub counts. Two calls of one kind, such as read and
 * readv, have one value.
 */
enum hub_call {
    CALL_SOCKET = 1,
    CALL_CLOSE = 2,
    CALL_MUNMAP = 3,
    CALL_FUTEX = 4,
    CALL_SEND = 5,
    CALL_RECEIVE = 6,
    CALL_READ = 7,
    CALL_WRITE = 8,
    CALL_OPEN = 9,
    CALL_MMAP = 10,
    CALL_BRK = 11,
    CALL_CLONE = 12,
};

static __always_inline void enter_socket(__u32 domain, __u32 type) {
    __u32 tid = get_tid();
    struct socket_args args = {
        .domain = domain,
        .type = type & 0xFF,
    };
    if (bpf_map_update_elem(&socket_enter, &tid, &args, BPF_ANY) != 0) counter_add(SOCKET_DROPS, 1);
}

/* Adds a socket of kind to its gauge, when the map takes its descriptor. The close
 * finds the kind there, so a socket with no entry never leaves the gauge. */
static __always_inline void keep_socket(__u32 fd, __u8 kind, enum sense_idx gauge) {
    if (bpf_map_update_elem(&socket_fds, &fd, &kind, BPF_ANY) != 0)
        counter_add(SOCKET_DROPS, 1);
    else
        gauge_add(gauge);
}

/* Counts the open of fd, the result of a call, and adds it to the gauge one time until its
 * close (open_fds). */
static __always_inline void count_open(long fd) {
    if (fd < 0) return;
    counter_add(FD_OPEN_OPS, 1);
    __u32 word = (__u64)fd / 64;
    __u64* bits = bpf_map_lookup_elem(&open_fds, &word);
    if (!bits) {
        counter_add(SOCKET_DROPS, 1);
        return;
    }
    __u64 bit = 1ULL << ((__u64)fd % 64);
    if (!(__sync_fetch_and_or(bits, bit) & bit)) gauge_add(FD_CURRENT);
}

/* The open counts with no arguments too. Only the kind of the socket needs them. */
static __always_inline void exit_socket(long fd) {
    count_open(fd);

    __u32 tid = get_tid();
    struct socket_args* args = bpf_map_lookup_elem(&socket_enter, &tid);
    if (!args) return;

    struct socket_args local = *args;
    bpf_map_delete_elem(&socket_enter, &tid);
    if (fd < 0) return;

    if (local.domain == AF_INET || local.domain == AF_INET6) {
        if (local.type == SOCK_DGRAM) keep_socket((__u32)fd, STYPE_UDP, NET_UDP_ACTIVE);
    } else if (local.domain == AF_UNIX) {
        keep_socket((__u32)fd, STYPE_UNIX, NET_UNIX_ACTIVE);
    }
}

/* The kernel frees the number of fd only after this enter, so no open of another thread gets
 * it before its bit is gone. */
static __always_inline void enter_close(__u32 fd) {
    __u32 word = fd / 64;
    __u64* bits = bpf_map_lookup_elem(&open_fds, &word);
    __u64 bit = 1ULL << (fd % 64);
    if (bits && (__sync_fetch_and_and(bits, ~bit) & bit)) gauge_sub(FD_CURRENT, FD_CURRENT_DEBT, SOCKET_DROPS);

    __u8* stype = bpf_map_lookup_elem(&socket_fds, &fd);
    if (stype) {
        __u8 t = *stype;
        bpf_map_delete_elem(&socket_fds, &fd);
        if (t == STYPE_UDP)
            gauge_sub(NET_UDP_ACTIVE, NET_UDP_ACTIVE_DEBT, SOCKET_DROPS);
        else if (t == STYPE_UNIX)
            gauge_sub(NET_UNIX_ACTIVE, NET_UNIX_ACTIVE_DEBT, SOCKET_DROPS);
    }
}

static __always_inline bool is_futex_wait(__u32 operation) {
    __u32 op = operation & FUTEX_CMD_MASK;
    return op == FUTEX_WAIT || op == FUTEX_WAIT_BITSET || op == FUTEX_LOCK_PI;
}

/* The second argument of the system call that the current task is in. The kernel keeps
 * the registers of the caller until the exit of the call, and changes only the one of
 * the result. */
static __always_inline __u64 read_second_argument(void) {
#if defined(__TARGET_ARCH_arm64)
    struct pt_regs___arm64 {
        __u64 regs[31];
    };
    struct pt_regs___arm64* caller = (struct pt_regs___arm64*)bpf_task_pt_regs(bpf_get_current_task_btf());
    return TRUSTED_READ(caller, regs[1]);
#else
    struct pt_regs* caller = (struct pt_regs*)bpf_task_pt_regs(bpf_get_current_task_btf());
    return TRUSTED_READ(caller, si);
#endif
}

static __always_inline void enter_futex(__u32 operation) {
    if (!is_futex_wait(operation)) return;

    __u32 tid = get_tid();
    __u64 ts = bpf_ktime_get_ns();
    /* A write that fails leaves no start, and the exit counts the drop. */
    bpf_map_update_elem(&futex_ts, &tid, &ts, BPF_ANY);
}

/* The exit reads the operation itself, so a wait counts with no start too. A start whose
 * exit the kernel skipped stays, and a later call that is no wait does not take it for
 * its own. */
static __always_inline void exit_futex(void) {
    if (!is_futex_wait((__u32)read_second_argument())) return;

    __u64 now = bpf_ktime_get_ns();
    __u32 tid = get_tid();
    counter_add(FUTEX_WAIT_COUNT, 1);
    __u64* start = bpf_map_lookup_elem(&futex_ts, &tid);
    if (!start) {
        counter_add(FUTEX_DROPS, 1);
        return;
    }
    counter_add(FUTEX_WAIT_NS, now - *start);
    bpf_map_delete_elem(&futex_ts, &tid);
}

/* The work at the enter of call, with its first two arguments. */
static __always_inline void enter_call(__u32 call, __u64 first, __u64 second) {
    switch (call) {
        case CALL_SOCKET:
            enter_socket((__u32)first, (__u32)second);
            break;
        case CALL_CLOSE:
            enter_close((__u32)first);
            break;
        case CALL_MUNMAP:
            counter_add(MEM_MUNMAP_COUNT, 1);
            break;
        case CALL_FUTEX:
            enter_futex((__u32)second);
            break;
    }
}

/* Adds the bytes of a call that moved some, and one call. */
static __always_inline void add_transfer(__u32 bytes_idx, __u32 calls_idx, long moved) {
    if (moved <= 0) return;
    counter_add(bytes_idx, (__u64)moved);
    counter_add(calls_idx, 1);
}

/* The work at the exit of call, with its result. */
static __always_inline void exit_call(__u32 call, long result) {
    switch (call) {
        case CALL_SOCKET:
            exit_socket(result);
            break;
        case CALL_FUTEX:
            exit_futex();
            break;
        case CALL_SEND:
            if (result > 0) counter_add(NET_TX_BYTES, (__u64)result);
            break;
        case CALL_RECEIVE:
            if (result > 0) counter_add(NET_RX_BYTES, (__u64)result);
            break;
        case CALL_READ:
            add_transfer(IO_READ_BYTES, IO_READ_OPS, result);
            break;
        case CALL_WRITE:
            add_transfer(IO_WRITE_BYTES, IO_WRITE_OPS, result);
            break;
        case CALL_OPEN:
            count_open(result);
            break;
        case CALL_MMAP:
            if (result >= 0) counter_add(MEM_MMAP_COUNT, 1);
            break;
        case CALL_MUNMAP:
            counter_add(MEM_MUNMAP_COUNT, 1);
            break;
        case CALL_BRK:
            /* A brk that ran gives the end of the heap, also when it did not move it. The
             * exit tracepoint fires for a call that a filter refused too, with its error. */
            if (result > 0) counter_add(MEM_BRK_CALLS, 1);
            break;
        case CALL_CLONE:
            if (result > 0) counter_add(THREADS_CREATED, 1);
            break;
    }
}

/*
 * The system calls have three forms, and a load takes one of them. LoadOptions.h gives
 * their prices.
 *
 * One tracepoint program for each call, for a load that names no form. Each of these 20
 * programs waits for the kernel at its end, and the kernel lets no two of them wait at one
 * time.
 *
 * Traced programs, one for each group of calls at the enter or at the exit, for a load that
 * asks for them. Each runs at the functions of its calls, and the cookie of a function is
 * its call. Each ends in one step, and a call that the hub does not count runs no program.
 * Linux 7.2.10 has this attach with no loss at another attach. One program for all groups
 * would start and end faster still, but a skipped run of it could hide a call of any group.
 *
 * The kernel runs the programs of these two forms with preemption on. A task that loses
 * its CPU inside of one keeps the program busy there, and the kernel skips the program
 * for each other task on that CPU. It counts the skipped runs.
 *
 * Two kprobe programs of many functions, one at the enter and one at the exit, for a
 * load that asks for them. The kernel runs them with preemption off, so each call of the
 * process counts. Linux 5.18 has this attach.
 *
 * All forms come from the lists here, so they count the same calls. Current C libraries
 * call clone3 rather than clone, so both are in the list.
 *
 * A munmap gives nothing that tells whether it ran. So each form counts it where only a call
 * that ran arrives: the tracepoints at the enter, because the kernel fires the exit for a
 * call that a filter refused too, and the functions at their exit.
 */
#define HUB_DESCRIPTOR_ENTERS(ENTRY, set) \
    ENTRY(set, socket, CALL_SOCKET)       \
    ENTRY(set, close, CALL_CLOSE)
#define HUB_FUTEX_ENTERS(ENTRY, set) ENTRY(set, futex, CALL_FUTEX)

#define HUB_CALL_ENTERS(ENTRY, set)   \
    HUB_DESCRIPTOR_ENTERS(ENTRY, set) \
    HUB_FUTEX_ENTERS(ENTRY, set)

#define HUB_FILE_EXITS(ENTRY, set) \
    ENTRY(set, read, CALL_READ)    \
    ENTRY(set, readv, CALL_READ)   \
    ENTRY(set, write, CALL_WRITE)  \
    ENTRY(set, writev, CALL_WRITE)
#define HUB_SOCKET_EXITS(ENTRY, set)   \
    ENTRY(set, sendto, CALL_SEND)      \
    ENTRY(set, sendmsg, CALL_SEND)     \
    ENTRY(set, recvfrom, CALL_RECEIVE) \
    ENTRY(set, recvmsg, CALL_RECEIVE)
#define HUB_DESCRIPTOR_EXITS(ENTRY, set) \
    ENTRY(set, socket, CALL_SOCKET)      \
    ENTRY(set, openat, CALL_OPEN)        \
    ENTRY(set, openat2, CALL_OPEN)
#define HUB_UNMAPS(ENTRY, set) ENTRY(set, munmap, CALL_MUNMAP)
#define HUB_MEMORY_EXITS(ENTRY, set) \
    ENTRY(set, mmap, CALL_MMAP)      \
    ENTRY(set, brk, CALL_BRK)
#define HUB_FUTEX_EXITS(ENTRY, set) ENTRY(set, futex, CALL_FUTEX)
#define HUB_THREAD_EXITS(ENTRY, set) \
    ENTRY(set, clone, CALL_CLONE)    \
    ENTRY(set, clone3, CALL_CLONE)

#define HUB_CALL_EXITS(ENTRY, set)   \
    HUB_FILE_EXITS(ENTRY, set)       \
    HUB_SOCKET_EXITS(ENTRY, set)     \
    HUB_DESCRIPTOR_EXITS(ENTRY, set) \
    HUB_MEMORY_EXITS(ENTRY, set)     \
    HUB_FUTEX_EXITS(ENTRY, set)      \
    HUB_THREAD_EXITS(ENTRY, set)

#ifdef __TARGET_ARCH_x86
/*
 * The functions of a program of many functions. The section of the program names its
 * enum, the set. Each enumerator is the name of the enum, an underscore and a function
 * of the kernel, and its value is the cookie of the function. The loader reads the enums
 * in the types of this object. The compiler writes only the types of the parameters and
 * of the maps there, so the parameter of each program names its enum. The context itself
 * is another one: the registers at a probe, or the arguments of a traced function.
 */
#define HUB_FUNCTION(set, name, call) set##___x64_sys_##name = call,
#define HUB_MEMORY_FUNCTIONS(ENTRY, set) \
    HUB_MEMORY_EXITS(ENTRY, set)         \
    HUB_UNMAPS(ENTRY, set)

/* A traced program of the enters or of the exits of one group. The kernel does not let it
 * read the arguments of its functions, so it takes them from the registers of the caller. */
#define SENSE_TRACED_ENTERS(set, FUNCTIONS)                                                     \
    enum set { FUNCTIONS(HUB_FUNCTION, set) };                                                  \
    SEC("fentry.multi/" #set)                                                                   \
    int sense_##set(enum set* ctx) {                                                            \
        if (!is_target()) return 0;                                                             \
        struct pt_regs* caller = (struct pt_regs*)bpf_task_pt_regs(bpf_get_current_task_btf()); \
        enter_call((__u32)bpf_get_attach_cookie(ctx), TRUSTED_READ(caller, di),                 \
                   TRUSTED_READ(caller, si));                                                   \
        return 0;                                                                               \
    }
#define SENSE_TRACED_EXITS(set, FUNCTIONS)                                      \
    enum set { FUNCTIONS(HUB_FUNCTION, set) };                                  \
    SEC("fexit.multi/" #set)                                                    \
    int sense_##set(enum set* ctx) {                                            \
        __u64 result = 0;                                                       \
        if (!is_target() || bpf_get_func_ret(ctx, &result) != 0) return 0;      \
        exit_call((__u32)bpf_get_attach_cookie(ctx), (long)result);             \
        return 0;                                                               \
    }

SENSE_TRACED_ENTERS(descriptor_enters, HUB_DESCRIPTOR_ENTERS)
SENSE_TRACED_ENTERS(futex_enters, HUB_FUTEX_ENTERS)
SENSE_TRACED_EXITS(file_exits, HUB_FILE_EXITS)
SENSE_TRACED_EXITS(socket_exits, HUB_SOCKET_EXITS)
SENSE_TRACED_EXITS(descriptor_exits, HUB_DESCRIPTOR_EXITS)
SENSE_TRACED_EXITS(memory_exits, HUB_MEMORY_FUNCTIONS)
SENSE_TRACED_EXITS(futex_exits, HUB_FUTEX_EXITS)
SENSE_TRACED_EXITS(thread_exits, HUB_THREAD_EXITS)

enum call_enters {
    HUB_CALL_ENTERS(HUB_FUNCTION, call_enters)
};

enum call_exits {
    HUB_CALL_EXITS(HUB_FUNCTION, call_exits)
    HUB_UNMAPS(HUB_FUNCTION, call_exits)
};

SEC("kprobe.multi/call_enters")
int sense_call_enters(enum call_enters* ctx) {
    if (!is_target()) return 0;
    /* The one argument of a system call function is the registers of the caller, which
     * hold the arguments of the call. */
    const struct pt_regs* caller = (const struct pt_regs*)((const struct pt_regs*)ctx)->di;
    enter_call((__u32)bpf_get_attach_cookie(ctx), BPF_CORE_READ(caller, di), BPF_CORE_READ(caller, si));
    return 0;
}

SEC("kretprobe.multi/call_exits")
int sense_call_exits(enum call_exits* ctx) {
    if (!is_target()) return 0;
    exit_call((__u32)bpf_get_attach_cookie(ctx), (long)((const struct pt_regs*)ctx)->ax);
    return 0;
}
#endif

#define SENSE_CALL_ENTER(set, name, call)                              \
    SEC("tracepoint/syscalls/sys_enter_" #name)                        \
    int sense_##name##_enter(struct trace_event_raw_sys_enter* ctx) {  \
        if (is_target()) enter_call(call, ctx->args[0], ctx->args[1]); \
        return 0;                                                      \
    }
#define SENSE_CALL_EXIT(set, name, call)                            \
    SEC("tracepoint/syscalls/sys_exit_" #name)                      \
    int sense_##name##_exit(struct trace_event_raw_sys_exit* ctx) { \
        if (is_target()) exit_call(call, ctx->ret);                 \
        return 0;                                                   \
    }

/* A program of one tracepoint has no set. */
HUB_CALL_ENTERS(SENSE_CALL_ENTER, )
HUB_UNMAPS(SENSE_CALL_ENTER, )
HUB_CALL_EXITS(SENSE_CALL_EXIT, )

/*
 * Every user fault counts as minor. Bit 0 of the x86 error code says whether
 * the page table entry was present, which separates a copy-on-write or
 * protection fault from an absent one, and neither of those is the same
 * question as whether the fault needed backing store. MEM_PAGE_FAULTS_MAJ
 * stays at zero.
 */
SEC("tp_btf/page_fault_user")
int sense_page_fault(__u64* ctx) {
    if (!is_target()) return 0;
    counter_add(MEM_PAGE_FAULTS_MIN, 1);
    return 0;
}

/*
 * The field layout of this tracepoint changed twice between kernel 5.18 and
 * 6.2, first gaining a field and then changing the type of member. Reading
 * through BPF_CORE_READ relocates the offsets at load time, so one build
 * covers that range.
 */
SEC("tracepoint/kmem/rss_stat")
int sense_rss_stat(struct trace_event_raw_rss_stat* ctx) {
    if (!is_target()) return 0;

    int member = BPF_CORE_READ(ctx, member);
    long size = BPF_CORE_READ(ctx, size);

    /* The kernel reports a byte count that goes negative on a decrement. */
    __u64 abs_size = size >= 0 ? (__u64)size : 0;
    switch (member) {
        case MM_FILEPAGES:
            counter_set(RSS_FILE_BYTES, abs_size);
            break;
        case MM_ANONPAGES:
            counter_set(RSS_ANON_BYTES, abs_size);
            break;
        case MM_SWAPENTS:
            counter_set(RSS_SWAP_ENTRIES, abs_size);
            break;
        case MM_SHMEMPAGES:
            counter_set(RSS_SHMEM_BYTES, abs_size);
            break;
    }
    return 0;
}

SEC("tp_btf/mm_vmscan_direct_reclaim_begin")
int sense_reclaim_begin(__u64* ctx) {
    if (!is_target()) return 0;
    __u32 tid = get_tid();
    __u64 ts = bpf_ktime_get_ns();
    /* A write that fails leaves no start, and the end counts the drop. */
    bpf_map_update_elem(&reclaim_ts, &tid, &ts, BPF_ANY);
    counter_add(DIRECT_RECLAIM_COUNT, 1);
    return 0;
}

SEC("tp_btf/mm_vmscan_direct_reclaim_end")
int sense_reclaim_end(__u64* ctx) {
    if (!is_target()) return 0;
    __u64 now = bpf_ktime_get_ns();
    __u32 tid = get_tid();
    __u64* start = bpf_map_lookup_elem(&reclaim_ts, &tid);
    if (!start) {
        counter_add(RECLAIM_DROPS, 1);
        return 0;
    }
    counter_add(DIRECT_RECLAIM_NS, now - *start);
    bpf_map_delete_elem(&reclaim_ts, &tid);
    return 0;
}

/* Not filtered to the target. Anonymous pages going out to swap is memory
 * pressure on the whole host, whoever owns the pages. */
SEC("tracepoint/vmscan/mm_vmscan_write_folio")
int sense_write_folio(struct sense_write_folio_ctx* ctx) {
    if (ctx->reclaim_flags & RECLAIM_WB_ANON) counter_add(SWAP_OUT_PAGES, 1);
    return 0;
}

/* Slot 2 is the status, and 1 is success. */
SEC("tp_btf/mm_collapse_huge_page")
int sense_thp_collapse(__u64* ctx) {
    if ((int)ctx[2] == 1)
        counter_add(THP_COLLAPSE_OK, 1);
    else
        counter_add(THP_COLLAPSE_FAIL, 1);
    return 0;
}

/* Slot 0 is the count of the pages that moved, slot 2 the one of the huge pages
 * that moved and slot 7 the reason. The reason 5 is numa_misplaced. */
SEC("tp_btf/mm_migrate_pages")
int sense_migrate_pages(__u64* ctx) {
    if ((int)ctx[7] == 5) counter_add(NUMA_MIGRATE_PAGES, ctx[0] + ctx[2]);
    return 0;
}

/* Slot 3 is true for a synchronous compaction, which blocks the thread. */
SEC("tp_btf/mm_compaction_end")
int sense_compaction_end(__u64* ctx) {
    if ((__u8)ctx[3] != 0) counter_add(COMPACTION_STALLS, 1);
    return 0;
}

SEC("tracepoint/kmem/mm_page_alloc_extfrag")
int sense_extfrag(struct sense_extfrag_ctx* ctx) {
    if (ctx->change_ownership) counter_add(EXTFRAG_EVENTS, 1);
    return 0;
}

/* The entry of task in our_tids, or NULL. The process comes first, because a task
 * of another process then costs one load and no lookup. The result is the entry
 * and no bool: the compiler computes a bool from the pointer with arithmetic,
 * which the verifier refuses. So a caller tests each entry with an if. */
static __always_inline __u8* find_our_thread(struct task_struct* task) {
    if (!is_target_task(task)) return NULL;
    __u32 pid = TRUSTED_READ(task, pid);
    return bpf_map_lookup_elem(&our_tids, &pid);
}

/*
 * This one runs for every switch on the host, not only for the target, and the
 * two tests of the tasks are the filter. Slot 0 is the preempt flag, slot 1 the
 * outgoing task, slot 2 the incoming task and slot 3 the state of the outgoing
 * one. The kernel counts a switch in nivcsw of the task when the flag is set or
 * the state is 0, and in nvcsw otherwise. The same rule stands here. A kernel
 * whose tracepoint has no slot 3 refuses the program, and with it the hub.
 */
SEC("tp_btf/sched_switch")
int sense_sched_switch(__u64* ctx) {
    struct task_struct* prev = (struct task_struct*)ctx[1];
    struct task_struct* next = (struct task_struct*)ctx[2];
    if (!is_target_task(prev) && !is_target_task(next)) return 0;

    __u64 now = bpf_ktime_get_ns();
    __u8* is_prev = find_our_thread(prev);
    if (is_prev) {
        bool is_involuntary = (__u8)ctx[0] != 0 || (__u32)ctx[3] == 0;
        counter_add(is_involuntary ? SCHED_CTX_INVOL : SCHED_CTX_VOL, 1);
        __u32 prev_pid = TRUSTED_READ(prev, pid);
        /* A write that fails leaves no time, and the switch back counts the drop. */
        bpf_map_update_elem(&switch_ts, &prev_pid, &now, BPF_ANY);
    }
    __u8* is_next = find_our_thread(next);
    if (is_next) {
        __u32 next_pid = TRUSTED_READ(next, pid);
        __u64* ts = bpf_map_lookup_elem(&switch_ts, &next_pid);
        if (ts && *ts > 0) {
            counter_add(SCHED_WAIT_NS, now - *ts);
            __u64 zero = 0;
            bpf_map_update_elem(&switch_ts, &next_pid, &zero, BPF_ANY);
        } else {
            counter_add(SCHED_DROPS, 1);
        }
    }
    return 0;
}

/* Slot 0 is the task that moves. */
SEC("tp_btf/sched_migrate_task")
int sense_migrate(__u64* ctx) {
    if (find_our_thread((struct task_struct*)ctx[0])) counter_add(SCHED_MIGRATIONS, 1);
    return 0;
}

/* Slot 0 is the task that ran and slot 1 its time in nanoseconds. A CPU can
 * settle the time of a task of another CPU, so the program tests the task of
 * the slot and not the current one. */
SEC("tp_btf/sched_stat_runtime")
int sense_runtime(__u64* ctx) {
    if (is_target_task((struct task_struct*)ctx[0])) counter_add(SCHED_RUNTIME_NS, ctx[1]);
    return 0;
}

/*
 * The three handlers below stay silent unless the kernel is built with
 * CONFIG_SCHEDSTATS and sched_schedstats is on at run time. Slot 0 is the task
 * and slot 1 the delay in nanoseconds.
 */

SEC("tp_btf/sched_stat_sleep")
int sense_stat_sleep(__u64* ctx) {
    if (find_our_thread((struct task_struct*)ctx[0])) counter_add(SCHED_SLEEP_NS, ctx[1]);
    return 0;
}

SEC("tp_btf/sched_stat_iowait")
int sense_stat_iowait(__u64* ctx) {
    if (find_our_thread((struct task_struct*)ctx[0])) counter_add(SCHED_IOWAIT_NS, ctx[1]);
    return 0;
}

SEC("tp_btf/sched_stat_blocked")
int sense_stat_blocked(__u64* ctx) {
    if (find_our_thread((struct task_struct*)ctx[0])) counter_add(SCHED_BLOCKED_NS, ctx[1]);
    return 0;
}

/* Slot 0 is the task that wakes. The current task wakes it. */
SEC("tp_btf/sched_waking")
int sense_waking(__u64* ctx) {
    if (find_our_thread((struct task_struct*)ctx[0])) counter_add(WAKEUPS_RECEIVED, 1);

    if (!is_target()) return 0;
    __u32 waker = get_tid();
    if (bpf_map_lookup_elem(&our_tids, &waker)) counter_add(WAKEUPS_SENT, 1);
    return 0;
}

/* Slot 0 is the task that ends. Each thread of the process can leave a start in a map,
 * so each one takes its entries with it. */
SEC("tp_btf/sched_process_exit")
int sense_process_exit(__u64* ctx) {
    struct task_struct* task = (struct task_struct*)ctx[0];
    if (!is_target_task(task)) return 0;
    __u32 pid = TRUSTED_READ(task, pid);
    bpf_map_delete_elem(&futex_ts, &pid);
    bpf_map_delete_elem(&lock_ts, &pid);
    bpf_map_delete_elem(&reclaim_ts, &pid);
    bpf_map_delete_elem(&socket_enter, &pid);
    __u8* is_ours = find_our_thread(task);
    if (is_ours) {
        counter_add(THREADS_EXITED, 1);
        bpf_map_delete_elem(&our_tids, &pid);
        bpf_map_delete_elem(&switch_ts, &pid);
    }
    return 0;
}

/* Not filtered to the target. A frequency change moves the clock for every
 * task on that CPU. */
SEC("tp_btf/cpu_frequency")
int sense_cpu_freq(__u64* ctx) {
    counter_add(CPU_FREQ_CHANGES, 1);
    return 0;
}

SEC("tp_btf/contention_begin")
int sense_lock_begin(__u64* ctx) {
    if (!is_target()) return 0;
    __u32 tid = get_tid();
    __u64 ts = bpf_ktime_get_ns();
    /* A write that fails leaves no start, and the end counts the drop. */
    bpf_map_update_elem(&lock_ts, &tid, &ts, BPF_ANY);
    return 0;
}

SEC("tp_btf/contention_end")
int sense_lock_end(__u64* ctx) {
    if (!is_target()) return 0;
    __u64 now = bpf_ktime_get_ns();
    __u32 tid = get_tid();
    counter_add(KERNEL_LOCK_COUNT, 1);
    /* A wait of an interrupt inside of the wait of its thread takes the start of the
     * outer one, whose end then finds none. */
    __u64* start = bpf_map_lookup_elem(&lock_ts, &tid);
    if (!start) {
        counter_add(LOCK_DROPS, 1);
        return 0;
    }
    counter_add(KERNEL_LOCK_NS, now - *start);
    bpf_map_delete_elem(&lock_ts, &tid);
    return 0;
}

/*
 * A softirq runs in interrupt context on whichever task happened to be current
 * when the interrupt arrived, so bpf_get_current_pid_tgid() names that task
 * and not the owner of the work. Filtering on it here would be wrong, and
 * SOFTIRQ_STOLEN_NS is a per-CPU total summed across CPUs rather than a
 * per-process figure. Slot 0 is the vector.
 */

SEC("tp_btf/softirq_entry")
int sense_softirq_entry(__u64* ctx) {
    __u32 vec = (__u32)ctx[0];
    if (vec >= 10) return 0; /* the kernel defines NR_SOFTIRQS vectors */
    __u64 ts = bpf_ktime_get_ns();
    /* The write to an array fails only for an index past its end, and vec is not. */
    bpf_map_update_elem(&softirq_ts, &vec, &ts, BPF_ANY);
    return 0;
}

SEC("tp_btf/softirq_exit")
int sense_softirq_exit(__u64* ctx) {
    __u32 vec = (__u32)ctx[0];
    if (vec >= 10) return 0;
    __u64 now = bpf_ktime_get_ns();
    __u64* start = bpf_map_lookup_elem(&softirq_ts, &vec);
    if (start && *start > 0) {
        __u64 elapsed = now - *start;
        counter_add(SOFTIRQ_STOLEN_NS, elapsed);
        __u64 z = 0;
        bpf_map_update_elem(&softirq_ts, &vec, &z, BPF_ANY);
    } else {
        counter_add(SOFTIRQ_DROPS, 1);
    }
    return 0;
}

/* Slot 0 is the request. The low 8 bits of its flags hold the operation, and each
 * other operation than a read and a write moves no data of a file. */
SEC("tp_btf/block_io_start")
int sense_block_io_start(__u64* ctx) {
    if (!is_target()) return 0;

    struct request* request = (struct request*)ctx[0];
    __u32 operation = (__u32)TRUSTED_READ(request, cmd_flags) & 0xFF;
    __u64 bytes = TRUSTED_READ(request, __data_len);
    if (operation == REQ_OP_READ)
        counter_add(DISK_READ_BYTES, bytes);
    else if (operation == REQ_OP_WRITE)
        counter_add(DISK_WRITE_BYTES, bytes);

    counter_add(DISK_IO_COUNT, 1);

    __u64 key = ctx[0];
    __u64 ts = bpf_ktime_get_ns();
    if (bpf_map_update_elem(&bio_ts, &key, &ts, BPF_ANY) != 0) counter_add(DISK_DROPS, 1);

    return 0;
}

/* Slot 0 is the request, which any CPU and any task can complete. */
SEC("tp_btf/block_io_done")
int sense_block_io_done(__u64* ctx) {
    __u64 key = ctx[0];
    __u64* start = bpf_map_lookup_elem(&bio_ts, &key);
    if (!start) return 0;
    counter_add(DISK_IO_LATENCY_NS, bpf_ktime_get_ns() - *start);
    bpf_map_delete_elem(&bio_ts, &key);
    return 0;
}

SEC("tp_btf/block_unplug")
int sense_block_unplug(__u64* ctx) {
    if (!is_target()) return 0;
    counter_add(IO_UNPLUG_COUNT, 1);
    return 0;
}

SEC("tp_btf/mm_filemap_add_to_page_cache")
int sense_page_cache_add(__u64* ctx) {
    if (!is_target()) return 0;
    counter_add(PAGE_CACHE_MISSES, 1);
    return 0;
}

/* Slot 1 is the count of the pages. */
SEC("tp_btf/iomap_readahead")
int sense_readahead(__u64* ctx) {
    if (!is_target()) return 0;
    int pages = (int)ctx[1];
    if (pages > 0) counter_add(READAHEAD_PAGES, (__u64)pages);
    return 0;
}

/* Slot 6 is the pause of the writer in jiffies. */
SEC("tp_btf/balance_dirty_pages")
int sense_dirty_pages(__u64* ctx) {
    if (!is_target()) return 0;
    long pause = (long)ctx[6];
    if (pause > 0) counter_add(WRITE_THROTTLE_JIFFIES, (__u64)pause);
    return 0;
}

/* A retransmit fires in the context of the task that owns the connection, so
 * the target test is meaningful here. */
SEC("tp_btf/tcp_retransmit_skb")
int sense_tcp_retransmit(__u64* ctx) {
    if (!is_target()) return 0;
    counter_add(TCP_RETRANSMIT_COUNT, 1);
    return 0;
}

SEC("tp_btf/tcp_send_reset")
int sense_tcp_reset(__u64* ctx) {
    counter_add(TCP_RST_SENT, 1);
    return 0;
}

SEC("tp_btf/inet_sk_error_report")
int sense_sk_error(__u64* ctx) {
    if (!is_target()) return 0;
    counter_add(TCP_ERROR_COUNT, 1);
    return 0;
}

SEC("tp_btf/kfree_skb")
int sense_skb_drop(__u64* ctx) {
    counter_add(SKB_DROP_COUNT, 1);
    return 0;
}

/* The record holds the smoothed round trip in microseconds. */
SEC("tracepoint/tcp/tcp_probe")
int sense_tcp_probe(struct trace_event_raw_tcp_probe* ctx) {
    if (!is_target()) return 0;

    /* At most one sample per millisecond per CPU. */
    __u32 zero = 0;
    __u64 now = bpf_ktime_get_ns();
    __u64* last = bpf_map_lookup_elem(&tcp_probe_ts, &zero);
    if (last && (now - *last) < 1000000) return 0;
    bpf_map_update_elem(&tcp_probe_ts, &zero, &now, BPF_ANY);

    if (ctx->srtt > 0) {
        counter_min_nz(TCP_MIN_SRTT_US, ctx->srtt);
        counter_max(TCP_MAX_SRTT_US, ctx->srtt, TCP_DROPS);
    }
    counter_set(TCP_LAST_CWND, ctx->snd_cwnd);

    return 0;
}

/* Slot 1 is the new state of the congestion control. */
SEC("tp_btf/tcp_cong_state_set")
int sense_cong_state(__u64* ctx) {
    if (!is_target()) return 0;
    if ((__u8)ctx[1] == TCP_CA_Loss) counter_add(TCP_CONG_LOSS, 1);
    return 0;
}

/* Slot 0 is the signal and slot 2 the task that gets it. A signal can go to any
 * thread of the process, so the test is the process of the task. */
SEC("tp_btf/signal_generate")
int sense_signal(__u64* ctx) {
    if (!is_target_task((struct task_struct*)ctx[2])) return 0;

    int sig = (int)ctx[0];
    counter_set(SIGNAL_LAST_SIGNO, (__u64)sig);
    if (sig == SIGSEGV || sig == SIGBUS || sig == SIGKILL || sig == SIGABRT || sig == SIGFPE)
        counter_add(SIGNAL_FATAL_COUNT, 1);

    return 0;
}

/* Slot 0 is the task that the kernel ends. It can be any thread of the process that
 * holds the memory, so the test is the process of the task. */
SEC("tp_btf/mark_victim")
int sense_oom_kill(__u64* ctx) {
    counter_add(OOM_KILLS_SYSTEM, 1);
    if (is_target_task((struct task_struct*)ctx[0])) counter_set(OOM_KILL_US, 1);
    return 0;
}

/* Slot 5 is the count of the loops with no progress. */
SEC("tp_btf/reclaim_retry_zone")
int sense_oom_retry(__u64* ctx) {
    int loops = (int)ctx[5];
    if (loops > 0) counter_max(RECLAIM_STALL_LOOPS, (__u64)loops, RECLAIM_DROPS);
    return 0;
}

/* Slot 2 is the type of the trip: 0 active, 1 passive, 2 hot and 3 critical. Other
 * CPUs can raise a value of at most 3 only three times, so no write is lost. */
SEC("tp_btf/thermal_zone_trip")
int sense_thermal_trip(__u64* ctx) {
    counter_max(THERMAL_MAX_TRIP, (__u32)ctx[2], RECLAIM_DROPS);
    return 0;
}

SEC("tp_btf/mce_record")
int sense_mce(__u64* ctx) {
    counter_add(MCE_COUNT, 1);
    return 0;
}

char LICENSE[] SEC("license") = "Dual BSD/GPL";
