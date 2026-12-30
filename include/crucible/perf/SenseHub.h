#pragma once

#include <crucible/perf/LoadOptions.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Refined.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/OwnedMmap.h>
#include <fixy/os/ProcessUsage.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>
#include <foundation/os/RootSet.h>

#include <cstddef>
#include <cstdint>

namespace crucible::perf {

namespace detail {
struct FacadeDoor;
// The state of a hub with a thread that works on it (crucible/perf/SenseHubStart.h).
struct HubJob;
struct HubThreadDoor;
}  // namespace detail

// The programs of the hub in groups.  A window counts the losses of each group for itself,
// so a loss in one group says nothing about the counters of another one.
enum class HubGroup : std::uint8_t {
    // The system calls.  The form probed_functions counts these six groups with one pair of
    // programs (crucible/perf/detail/HubPrograms.h), so they stay first and together.
    file_io,
    socket_io,
    descriptors,
    address_space,
    futexes,
    threads,
    // The other events of the process.
    tcp_states,
    tcp_events,
    resident_memory,
    scheduler,
    kernel_locks,
    reclaim,
    disk,
    page_cache,
    signals,
    // The events of the whole host.
    packets,
    softirqs,
    host_memory,
    cpu_clock,
    host_alarms,
};
inline constexpr std::size_t kHubGroups = 20;

// What a counter still says after a loss.  A loss is a run of a program that the kernel
// skipped, or a drop of a program.
enum class CounterKind : std::uint8_t {
    // A count of events.  One run adds one for one event and reads nothing that an earlier
    // run left.  So a skipped run hides at most one event, and a drop hides none.
    events = 1,
    // A sum of amounts, such as bytes, which one run adds as a whole.  A skipped run hides
    // an amount that nobody knows.
    amount,
    // A sum of the times between two runs, each one added at the end of its time.  A drop
    // is an end with no start.  A skipped end leaves its start behind, and a later end can
    // take it and add a time that is too long.
    span,
    // A value that a run writes or raises.  One loss leaves it wrong for ever.
    gauge,
    // A value that is wrong in ways that no loss tells.
    estimate,
    // The drops of a group: the writes that failed and the ends with no start.
    drops,
    // How far the sum of a gauge stood below zero at the lowest.  The snapshot adds it to
    // the gauge.
    debt,
};

// What each counter states about itself, as an annotation of its enumerator.
struct CounterFact final {
    HubGroup group = HubGroup::file_io;
    CounterKind kind = CounterKind::estimate;
};

namespace counter {
[[nodiscard]] constexpr CounterFact events(HubGroup group) noexcept { return {group, CounterKind::events}; }
[[nodiscard]] constexpr CounterFact amount(HubGroup group) noexcept { return {group, CounterKind::amount}; }
[[nodiscard]] constexpr CounterFact span(HubGroup group) noexcept { return {group, CounterKind::span}; }
[[nodiscard]] constexpr CounterFact gauge(HubGroup group) noexcept { return {group, CounterKind::gauge}; }
[[nodiscard]] constexpr CounterFact estimate(HubGroup group) noexcept { return {group, CounterKind::estimate}; }
[[nodiscard]] constexpr CounterFact drops(HubGroup group) noexcept { return {group, CounterKind::drops}; }
[[nodiscard]] constexpr CounterFact debt(HubGroup group) noexcept { return {group, CounterKind::debt}; }
}  // namespace counter

// The counters, by their slot in the map.  The names and the numbers are the ones of the
// enum sense_idx of sense_hub.bpf.c, and test_bpf_mirror_btf compares the two.  The gaps
// in the numbering are reserved slots that read zero and keep each subsystem on its own
// cache line.
enum Idx : uint32_t {
    // The TCP sockets by state: the ones that the process connected or that listen since the
    // load, and the connections that came in for them.  A connection to a socket that listens
    // since before the load, or that listens with no bind, does not count.  When another
    // process listens on the same port, its connections count too, also when it listens on
    // another address: the hub knows the port of a listening socket and not its address.  The
    // sockets that listen in a second network namespace count, but not their connections.  The
    // kernel gives no event for TIME_WAIT.
    NET_TCP_ESTABLISHED[[= counter::estimate(HubGroup::tcp_states)]] = 0,
    NET_TCP_LISTEN[[= counter::estimate(HubGroup::tcp_states)]] = 1,
    NET_TCP_TIME_WAIT[[= counter::estimate(HubGroup::tcp_states)]] = 2,
    NET_TCP_CLOSE_WAIT[[= counter::estimate(HubGroup::tcp_states)]] = 3,
    NET_TCP_OTHER[[= counter::estimate(HubGroup::tcp_states)]] = 4,
    // The descriptors that the calls socket, openat and openat2 opened since the load, and
    // that close did not close yet.  The other calls that make or end a descriptor, such as
    // accept, dup2 and close_range, do not count, and the close of a descriptor that no counted
    // call opened takes nothing.
    NET_UDP_ACTIVE[[= counter::estimate(HubGroup::descriptors)]] = 5,
    NET_UNIX_ACTIVE[[= counter::estimate(HubGroup::descriptors)]] = 6,
    FD_CURRENT[[= counter::estimate(HubGroup::descriptors)]] = 7,

    // The bytes of the calls recvfrom and recvmsg, and of sendto and sendmsg.
    NET_RX_BYTES[[= counter::amount(HubGroup::socket_io)]] = 8,
    NET_TX_BYTES[[= counter::amount(HubGroup::socket_io)]] = 9,
    // The calls of socket, of openat and of openat2 that gave a descriptor.
    FD_OPEN_OPS[[= counter::events(HubGroup::descriptors)]] = 10,
    IO_READ_BYTES[[= counter::amount(HubGroup::file_io)]] = 11,
    IO_WRITE_BYTES[[= counter::amount(HubGroup::file_io)]] = 12,
    // The calls of read, readv, write and writev that moved a byte or more.
    IO_READ_OPS[[= counter::events(HubGroup::file_io)]] = 13,
    IO_WRITE_OPS[[= counter::events(HubGroup::file_io)]] = 14,
    MEM_MMAP_COUNT[[= counter::events(HubGroup::address_space)]] = 15,

    MEM_MUNMAP_COUNT[[= counter::events(HubGroup::address_space)]] = 16,
    // The page faults have no slot, because the kernel counts them for each process.  A window
    // reads its count (HubWindow::faults), and no program runs at a fault.
    MEM_BRK_CALLS[[= counter::events(HubGroup::address_space)]] = 19,
    // The switches, the migrations, the waits, the wakeups and the end of the thread that
    // loaded the hub.  The run time is the one of the whole process, and the kernel adds
    // the time of a running thread at its next clock tick or switch.
    SCHED_CTX_VOL[[= counter::events(HubGroup::scheduler)]] = 20,
    SCHED_CTX_INVOL[[= counter::events(HubGroup::scheduler)]] = 21,
    SCHED_MIGRATIONS[[= counter::events(HubGroup::scheduler)]] = 22,
    SCHED_RUNTIME_NS[[= counter::amount(HubGroup::scheduler)]] = 23,

    SCHED_WAIT_NS[[= counter::span(HubGroup::scheduler)]] = 24,
    FUTEX_WAIT_COUNT[[= counter::events(HubGroup::futexes)]] = 25,
    // The whole time of each wait that ended, also the part before the start of a window.
    FUTEX_WAIT_NS[[= counter::span(HubGroup::futexes)]] = 26,
    // The calls of clone and clone3 that made a thread or a process.
    THREADS_CREATED[[= counter::events(HubGroup::threads)]] = 27,
    // These three stay at zero while the host has kernel.sched_schedstats at 0.
    SCHED_SLEEP_NS[[= counter::estimate(HubGroup::scheduler)]] = 28,
    SCHED_IOWAIT_NS[[= counter::estimate(HubGroup::scheduler)]] = 29,
    SCHED_BLOCKED_NS[[= counter::estimate(HubGroup::scheduler)]] = 30,
    WAKEUPS_RECEIVED[[= counter::events(HubGroup::scheduler)]] = 31,

    // The waits of the threads of the process for a lock of the kernel.  The time starts at
    // the last start that the kernel reports for a wait.
    KERNEL_LOCK_COUNT[[= counter::events(HubGroup::kernel_locks)]] = 32,
    KERNEL_LOCK_NS[[= counter::span(HubGroup::kernel_locks)]] = 33,
    SOFTIRQ_STOLEN_NS[[= counter::span(HubGroup::softirqs)]] = 34,
    THREADS_EXITED[[= counter::events(HubGroup::scheduler)]] = 35,
    CPU_FREQ_CHANGES[[= counter::events(HubGroup::cpu_clock)]] = 36,
    WAKEUPS_SENT[[= counter::events(HubGroup::scheduler)]] = 37,

    DISK_READ_BYTES[[= counter::amount(HubGroup::disk)]] = 40,
    DISK_WRITE_BYTES[[= counter::amount(HubGroup::disk)]] = 41,
    // A request whose end the kernel does not report leaves its start for a later one.
    DISK_IO_LATENCY_NS[[= counter::estimate(HubGroup::disk)]] = 42,
    DISK_IO_COUNT[[= counter::events(HubGroup::disk)]] = 43,
    PAGE_CACHE_MISSES[[= counter::events(HubGroup::page_cache)]] = 44,
    READAHEAD_PAGES[[= counter::amount(HubGroup::page_cache)]] = 45,
    WRITE_THROTTLE_JIFFIES[[= counter::amount(HubGroup::page_cache)]] = 46,
    IO_UNPLUG_COUNT[[= counter::events(HubGroup::disk)]] = 47,

    // The last value that the kernel reported, which it does not do for each page.
    RSS_ANON_BYTES[[= counter::estimate(HubGroup::resident_memory)]] = 48,
    RSS_FILE_BYTES[[= counter::estimate(HubGroup::resident_memory)]] = 49,
    RSS_SWAP_ENTRIES[[= counter::estimate(HubGroup::resident_memory)]] = 50,
    RSS_SHMEM_BYTES[[= counter::estimate(HubGroup::resident_memory)]] = 51,
    DIRECT_RECLAIM_COUNT[[= counter::events(HubGroup::reclaim)]] = 52,
    DIRECT_RECLAIM_NS[[= counter::span(HubGroup::reclaim)]] = 53,
    SWAP_OUT_PAGES[[= counter::events(HubGroup::host_memory)]] = 54,
    THP_COLLAPSE_OK[[= counter::events(HubGroup::host_memory)]] = 55,

    THP_COLLAPSE_FAIL[[= counter::events(HubGroup::host_memory)]] = 56,
    NUMA_MIGRATE_PAGES[[= counter::amount(HubGroup::host_memory)]] = 57,
    COMPACTION_STALLS[[= counter::events(HubGroup::host_memory)]] = 58,
    EXTFRAG_EVENTS[[= counter::events(HubGroup::host_memory)]] = 59,
    // The kernel handles a packet on whichever task runs, so an event of a connection can
    // count for the wrong process.
    TCP_RETRANSMIT_COUNT[[= counter::estimate(HubGroup::tcp_events)]] = 60,
    TCP_RST_SENT[[= counter::events(HubGroup::packets)]] = 61,
    TCP_ERROR_COUNT[[= counter::estimate(HubGroup::tcp_events)]] = 62,
    SKB_DROP_COUNT[[= counter::events(HubGroup::packets)]] = 63,

    // One sample for each millisecond and CPU.
    TCP_MIN_SRTT_US[[= counter::estimate(HubGroup::tcp_events)]] = 64,
    TCP_MAX_SRTT_US[[= counter::estimate(HubGroup::tcp_events)]] = 65,
    TCP_LAST_CWND[[= counter::estimate(HubGroup::tcp_events)]] = 66,
    TCP_CONG_LOSS[[= counter::estimate(HubGroup::tcp_events)]] = 67,
    SIGNAL_FATAL_COUNT[[= counter::events(HubGroup::signals)]] = 68,
    SIGNAL_LAST_SIGNO[[= counter::gauge(HubGroup::signals)]] = 69,
    OOM_KILLS_SYSTEM[[= counter::events(HubGroup::host_alarms)]] = 70,
    OOM_KILL_US[[= counter::gauge(HubGroup::host_alarms)]] = 71,

    RECLAIM_STALL_LOOPS[[= counter::gauge(HubGroup::reclaim)]] = 72,
    THERMAL_MAX_TRIP[[= counter::gauge(HubGroup::host_alarms)]] = 73,
    MCE_COUNT[[= counter::events(HubGroup::host_alarms)]] = 74,
    FUTEX_DROPS[[= counter::drops(HubGroup::futexes)]] = 75,

    // The debts of the gauges 0 to 7 in their order.
    NET_TCP_ESTABLISHED_DEBT[[= counter::debt(HubGroup::tcp_states)]] = 76,
    NET_TCP_LISTEN_DEBT[[= counter::debt(HubGroup::tcp_states)]] = 77,
    NET_TCP_TIME_WAIT_DEBT[[= counter::debt(HubGroup::tcp_states)]] = 78,
    NET_TCP_CLOSE_WAIT_DEBT[[= counter::debt(HubGroup::tcp_states)]] = 79,

    NET_TCP_OTHER_DEBT[[= counter::debt(HubGroup::tcp_states)]] = 80,
    NET_UDP_ACTIVE_DEBT[[= counter::debt(HubGroup::descriptors)]] = 81,
    NET_UNIX_ACTIVE_DEBT[[= counter::debt(HubGroup::descriptors)]] = 82,
    FD_CURRENT_DEBT[[= counter::debt(HubGroup::descriptors)]] = 83,

    TCP_DROPS[[= counter::drops(HubGroup::tcp_states)]] = 84,
    SOCKET_DROPS[[= counter::drops(HubGroup::descriptors)]] = 85,
    LOCK_DROPS[[= counter::drops(HubGroup::kernel_locks)]] = 86,
    RECLAIM_DROPS[[= counter::drops(HubGroup::reclaim)]] = 87,

    DISK_DROPS[[= counter::drops(HubGroup::disk)]] = 88,
    SCHED_DROPS[[= counter::drops(HubGroup::scheduler)]] = 89,
    SOFTIRQ_DROPS[[= counter::drops(HubGroup::softirqs)]] = 90,

    NUM_COUNTERS = 96,
};

// The map begins with one word for each slot, which all CPUs share.  Behind them stand
// kCpuRows rows, each with a word for each of the kRowWords slots from kRowFirst on.  These
// are the counters that many CPUs can add to at one time.  A program adds to them in the row
// of its CPU, and the CPUs whose numbers have the same low bits share a row.  So on a host of
// up to kCpuRows CPUs, no CPU waits for a line of a row that another one writes.  The value
// of a counter is the sum of its shared word and of its words in the rows.
inline constexpr std::size_t kRowFirst = NET_RX_BYTES;
inline constexpr std::size_t kRowWords = 40;
inline constexpr std::size_t kCpuRows = 256;
inline constexpr std::size_t kMapWords = NUM_COUNTERS + kCpuRows * kRowWords;
using CounterRow = ::fixy::Index<kCpuRows>;

// The row with the additions of cpu.
[[nodiscard]] constexpr CounterRow counter_row_of(::foundation::algebra::lattices::CpuIndex cpu) noexcept {
    return CounterRow::check(cpu.raw() % kCpuRows).expect("a remainder is below its divisor");
}

// The place of the counter at slot in a row, or no value for one with one word for all CPUs.
[[nodiscard]] constexpr ::fixy::Option<::fixy::Index<kRowWords>>
row_place_of(::fixy::Index<NUM_COUNTERS> slot) noexcept {
    if (slot.raw() < kRowFirst) return ::fixy::none;
    return ::fixy::Index<kRowWords>::check(slot.raw() - kRowFirst);
}

// True for the slot of a counter that stands at a level, such as the open sockets, the resident
// memory or the largest round trip.  A program sets, raises or lowers it, so two of its values
// have no growth between them.
[[nodiscard]] constexpr bool is_level(::fixy::Index<NUM_COUNTERS> slot) noexcept {
    switch (slot.raw()) {
        case NET_TCP_ESTABLISHED:
        case NET_TCP_LISTEN:
        case NET_TCP_TIME_WAIT:
        case NET_TCP_CLOSE_WAIT:
        case NET_TCP_OTHER:
        case NET_UDP_ACTIVE:
        case NET_UNIX_ACTIVE:
        case FD_CURRENT:
        case RSS_ANON_BYTES:
        case RSS_FILE_BYTES:
        case RSS_SWAP_ENTRIES:
        case RSS_SHMEM_BYTES:
        case TCP_MIN_SRTT_US:
        case TCP_MAX_SRTT_US:
        case TCP_LAST_CWND:
        case SIGNAL_LAST_SIGNO:
        case OOM_KILL_US:
        case RECLAIM_STALL_LOOPS:
        case THERMAL_MAX_TRIP:
            return true;
        default:
            break;
    }
    return slot.raw() >= NET_TCP_ESTABLISHED_DEBT && slot.raw() <= FD_CURRENT_DEBT;
}

struct Snapshot {
    ::fixy::FixedArray<uint64_t, NUM_COUNTERS> counters{};

    // The counter at i, or zero for NUM_COUNTERS, which is no slot.
    [[nodiscard]] uint64_t operator[](Idx i) const noexcept {
        for (auto const& value : counters.get(static_cast<std::size_t>(i))) {
            return *value;
        }
        return 0;
    }

    // The growth of each counter that accumulates since older, and the value of this
    // snapshot for each counter that stands at a level (is_level).
    [[nodiscard]] Snapshot operator-(const Snapshot& older) const noexcept {
        Snapshot r{};
        for (::fixy::Index<NUM_COUNTERS> const i : ::fixy::IndexRange<NUM_COUNTERS>{}) {
            uint64_t const value = counters.at(i);
            r.counters.set(i, is_level(i) ? value : ::fixy::saturating_sub(value, older.counters.at(i)));
        }
        return r;
    }
};

// The end of a range with no upper end, and the skipped runs of a group that nobody can
// count.
inline constexpr uint64_t kNoBound = ~uint64_t{0};

// The values that a counter can truly have.  The true value lies from low to high, and it
// is low when both ends are equal.  A high of kNoBound says that no upper end is known.
struct CountRange final {
    uint64_t low = 0;
    uint64_t high = kNoBound;

    [[nodiscard]] constexpr bool is_exact() const noexcept { return low == high; }
    [[nodiscard]] constexpr bool operator==(CountRange const&) const noexcept = default;
};

// The runs that the kernel skipped, by the number of the group of their programs.  The
// kernel counts them for each process of the host.  kNoBound stands for a group with a
// program that does not count.  A window adds the calls from before the load to them (the
// calls in progress of a load, at SystemCallForm).
using SkippedRuns = ::fixy::FixedArray<uint64_t, kHubGroups>;

// The start of a window of the hub: the counters, the skipped runs from the load until a
// moment before the read of the counters, and the page faults since the start of the process.
struct HubWindowStart final {
    Snapshot counters{};
    SkippedRuns skipped{};
    ::fixy::process::PageFaults faults{};
};

// A window of the hub: the growth of each counter, the counters at its end, and the skipped
// runs in the window and since the load, each with the calls from before the load.  The
// growth holds the value at the end for a counter that stands at a level (is_level).
struct HubWindow final {
    Snapshot growth{};
    Snapshot end{};
    SkippedRuns skipped{};
    SkippedRuns skipped_since_load{};
    // The page faults of the process in the window.  The kernel counts each one, so no loss
    // hides one, and a snapshot has none of them.
    ::fixy::process::PageFaults faults{};

    // The range of the growth of counter in the window, or of its value at the end for a
    // gauge.  The kind of the counter decides what a loss of its group leaves
    // (CounterKind).  An estimate has no bound at all.
    [[nodiscard]] CountRange range_of(Idx counter) const noexcept;
};

// The key of the bpf system calls of a window.
using HubWindowKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::bpf>;

// Each end of a window is one bpf system call for each program, and one getrusage for the page
// faults.  A form other than the tracepoints also reads one file of the kernel.  The host
// changes the counts from read to read.
template <class Ctx>
concept CtxFitsHubWindow =
    ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::bpf, Ctx> && ::fixy::process::CtxMayReadPageFaults<Ctx>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::IO>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Block>
    && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>;

class SenseHub {
public:
    // The kernel bumps the counters at times that the schedule decides, so two
    // runs with the same inputs read two snapshots.  The read and the view of
    // the live counters each take the bare tag of Nondet.  A snapshot does not tell
    // whether it holds each event.  A window tells it.  Complexity: one load for each shared
    // word, and one for each word of the row of each CPU that can ever run on the host.
    [[nodiscard]] Snapshot read(::foundation::effects::cap::Nondet nondet) const noexcept;

    // The value of counter in such a snapshot, or zero for NUM_COUNTERS, which is no slot.
    // Complexity: one load for each CPU that can ever run on the host, or two for a counter
    // with one word for all CPUs.
    [[nodiscard]] uint64_t read_counter(Idx counter, ::foundation::effects::cap::Nondet nondet) const noexcept;

    // The start of a window, and the window from start until now.  A kernel before Linux
    // 6.7 does not count each run that it skips, so it gives eopnotsupp and no window.
    // A moved-from hub gives ebadf, and a refused call gives its own error.  With a form
    // other than the tracepoints, a window whose start or end finds kernel.ftrace_enabled at 0
    // gives the system calls no upper end.  A switch that goes off and on again inside of the
    // window stays unseen.
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHubWindow<Ctx>
    [[nodiscard]] ::fixy::Result<HubWindowStart, ::foundation::os::Errno> begin_window(Ctx const& ctx) const noexcept {
        namespace eff = ::foundation::effects;
        return begin_window_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx),
                             ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::getrusage>(ctx),
                             eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                             eff::extract_bare_from_ctx<eff::Effect::Block>(ctx));
    }
    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsHubWindow<Ctx>
    [[nodiscard]] ::fixy::Result<HubWindow, ::foundation::os::Errno>
    end_window(Ctx const& ctx, HubWindowStart const& start) const noexcept {
        namespace eff = ::foundation::effects;
        return end_window_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::bpf>(ctx),
                           ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::getrusage>(ctx),
                           eff::extract_bare_from_ctx<eff::Effect::IO>(ctx),
                           eff::extract_bare_from_ctx<eff::Effect::Block>(ctx), start);
    }

    // The live words that all CPUs share, and the live words of one row, each read with an
    // acquire load, or no value for a moved-from hub.  The words borrow the mapping of the
    // hub.  A counter with a place in the rows has zero as its shared word, and read gives its
    // sum.  The word of a gauge is its plain sum, which stands below zero after a close with
    // no counted open.  A snapshot adds the debt of the gauge.
    [[nodiscard]] ::fixy::Option<::fixy::mmap::SharedView<uint64_t const, NUM_COUNTERS>>
    shared_words_view(this SenseHub const& self CRUCIBLE_LIFETIMEBOUND,
                      ::foundation::effects::cap::Nondet nondet) noexcept;
    void shared_words_view(this SenseHub const&& self, ::foundation::effects::cap::Nondet nondet) =
        delete("the words borrow the mapping of the hub, which a temporary hub ends");
    [[nodiscard]] ::fixy::Option<::fixy::mmap::SharedView<uint64_t const, kRowWords>>
    row_words_view(this SenseHub const& self CRUCIBLE_LIFETIMEBOUND, CounterRow row,
                   ::foundation::effects::cap::Nondet nondet) noexcept;
    void row_words_view(this SenseHub const&& self, CounterRow row, ::foundation::effects::cap::Nondet nondet) =
        delete("the words borrow the mapping of the hub, which a temporary hub ends");

    // A tracepoint or a raw tracepoint that the kernel lacks drops one program
    // silently, so these two counts report how much of the map is live.  A window gives
    // the counters of such a program no upper end.
    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<64>, std::size_t> attached_programs() const noexcept;

    // A load with the reports each_step of its LoadOptions names the
    // subsystems that stayed dark.
    [[nodiscard]] ::fixy::Refined<::fixy::bounded_above<64>, std::size_t> attach_failures() const noexcept;

    // The form of the programs that count the system calls, or no value for a
    // moved-from hub.  It is the form that the load asked for, or one before it in the
    // list of SystemCallForm.
    [[nodiscard]] ::fixy::Option<SystemCallForm> system_call_form() const noexcept;

    SenseHub(const SenseHub&) = delete("SenseHub owns unique BPF object + mmap — copying would double-close");
    SenseHub&
    operator=(const SenseHub&) = delete("SenseHub owns unique BPF object + mmap — copying would double-close");
    SenseHub(SenseHub&&) noexcept;
    SenseHub& operator=(SenseHub&&) noexcept;
    ~SenseHub();

private:
    // The door builds the facade in each load.
    friend struct detail::FacadeDoor;
    // The door of the start and of the end on a thread.
    friend struct detail::HubThreadDoor;
    // The key of the owner door of the Box of the state (borrow_owned of
    // foundation/core/Ref.h).
    using OwnerKey = ::foundation::core::box_owner_key<SenseHub>;
    struct State;
    explicit SenseHub(::fixy::Box<State> state) noexcept;

    // The two ends of a window with the keys of their calls.
    [[nodiscard]] ::fixy::Result<HubWindowStart, ::foundation::os::Errno>
    begin_window_(HubWindowKey key, ::fixy::process::PageFaultsKey faults_key, ::foundation::effects::cap::IO io,
                  ::foundation::effects::cap::Block block) const noexcept;
    [[nodiscard]] ::fixy::Result<HubWindow, ::foundation::os::Errno>
    end_window_(HubWindowKey key, ::fixy::process::PageFaultsKey faults_key, ::foundation::effects::cap::IO io,
                ::foundation::effects::cap::Block block, HubWindowStart const& start) const noexcept;

    // A moved-from facade holds no state.  Each constructor sets the two members,
    // so they have no default initializer: one here would end a Box in each unit
    // that sees only the declarations of State and of HubJob.
    ::fixy::Option<::fixy::Box<State>> state_;
    // The thread that still closes the form that the kernel refused before this
    // one, for a hub of a start.  The end of the hub waits for it.
    ::fixy::Option<::fixy::Box<detail::HubJob>> refused_;
};

// Returns none when the kernel refuses the load: no CAP_BPF, a tracepoint
// this kernel does not carry, or a verifier rejection.  A diagnostic line
// goes to stderr, unless the reports of the options are none.
//
// The load takes the startup load context.  Its row carries Block,
// because the load waits in the kernel while the verifier examines the
// program.  The load stands outside the class, because an Option of a
// facade needs the complete facade.  The probe of each tracepoint reads
// beneath the sys root of roots, so a set with no sys root loads no program
// of a tracepoint.  The options name the form that counts the system calls.
[[nodiscard]] ::fixy::Option<SenseHub> load_sense_hub(::fixy::InitLoadCtx const&,
                                                      ::foundation::os::RootSetRef const& roots,
                                                      LoadOptions const& options = LoadOptions{}) noexcept;

// The load issues bpf() and perf_event_open() and maps the counter
// array.  The bpf(BPF_PROG_LOAD) call enters the kernel and waits while
// the verifier walks the program.  The wait is why the row carries
// Block.  IO covers the bpf, perf_event_open and mmap traffic.  Alloc
// covers the state the load path takes from the heap.
//
// The startup load context and the background load context each claim
// Block on top of Alloc and IO, so each passes this gate.  The cold init
// context and the compile context stop at IO, and the gate refuses
// both.  The second argument is the startup load context that the load
// takes, the third is the set of roots of its probe, and the fourth gives
// the options of the load.

using sense_hub_required_row =
    ::foundation::effects::Row<::foundation::effects::Effect::Alloc, ::foundation::effects::Effect::IO,
                               ::foundation::effects::Effect::Block>;

template <class Ctx>
concept CtxFitsSenseHubMint =
    ::foundation::effects::IsCtx<Ctx> && ::foundation::effects::Subrow<sense_hub_required_row, typename Ctx::row_type>;

template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsSenseHubMint<Ctx>
[[nodiscard]] inline ::fixy::Option<SenseHub> mint_sense_hub(Ctx const&, ::fixy::InitLoadCtx const& init,
                                                             ::foundation::os::RootSetRef const& roots,
                                                             LoadOptions const& options = LoadOptions{}) noexcept {
    return load_sense_hub(init, roots, options);
}

}  // namespace crucible::perf
