#pragma once

// Benchmark harness.
//
// Methodology — each primitive has a citation in its doc comment:
//   • RDTSC bracketing via LFENCE / RDTSCP + LFENCE — Intel, "How to
//     Benchmark Code Execution Times on Intel IA-32 and IA-64" (2010).
//   • Per-sample collection + sorted-percentile extraction with linear
//     interpolation — Hyndman & Fan (1996) type 7, the R default.
//   • Bootstrap confidence intervals — Efron (1979).
//   • Mann-Whitney U rank-sum for A/B comparison — Mann & Whitney (1947).
//   • Kernel-side context via eBPF — 96 counters in a BPF_F_MMAPABLE
//     array map (bench/bpf/sense_hub.bpf.c, ported from symbiotic).
//     Tracepoint handlers run in kernel context on the event; the bench
//     side just does volatile mmap loads on entry and exit of the run,
//     so zero overhead lands inside the timed region.
//
// What the harness gives you:
//   bench::Run("name").samples(N).warmup(W).core(C).measure(body) → Report
//   Report → text + JSON; bootstrap CI on any percentile on demand.
//   bench::compare(a, b) → Mann-Whitney U; distinguishable at p<0.01 or not.
//
// Pin-by-default: picks a core of the affinity of the process, an isolated
// CPU first (so an isolcpu reserved via the kernel cmdline wins), falling back
// to sched_getcpu() only if the affinity is empty.  The pin never leaves the
// affinity, so the one core that loop bench gives a bench is the core of each
// of its runs. A body that starts threads
// asks for Run::fan_out instead, because its threads take the one-CPU
// pin of the measuring thread. Each pin goes through the gated door of
// fixy/os/Sched.h, which records a pin event, and a Run gives the thread
// back its affinity when the measurement ends. Each Run also reads
// cpufreq at the start and end of the run, and — when BPF is available
// — reads the 96-counter sense hub on both sides of the measurement.
// The reported deltas cover context switches, page faults, migrations,
// futex contention, I/O bytes, and the rest of the kernel surface the
// bench inadvertently touches.
//
// If BPF fails to load (missing CAP_BPF, kernel.unprivileged_bpf_disabled,
// kernel too old), the harness degrades gracefully: ns/cycle numbers are
// unchanged, sensory fields read zero, and the text output omits the
// sensory line.
//
// Auto-batching averages over 2^k calls until the timed region exceeds
// 1000 cycles — batched percentiles are over batch means, labeled
// "[batch-avg]" in the output.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
// Bench BPF sensing uses the production observability substrate directly.
#include <crucible/perf/CounterDelta.h>
#include <crucible/perf/SenseHub.h>
#include <crucible/perf/SchedSwitch.h>
// Senses aggregator — single entry point for senses_instance() below.
// Every bench shares one Senses singleton instead of separate SenseHub
// and SchedSwitch loaders.
#include <crucible/perf/Senses.h>
#endif

// The options of a perf load, which perf_load_options gives also in a build
// with no BPF substrate.
#include <crucible/perf/LoadOptions.h>
#include <crucible/warden/CpuTopology.h>
#include <crucible/warden/Hardening.h>
#include <crucible/warden/Policy.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/Args.h>
#include <fixy/os/CpuList.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Fs.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/PerfEvent.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Time.h>
#include <fixy/os/Topology.h>
#include <foundation/Quarantine.h>
#include <foundation/Transfer.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/PathText.h>
#include <foundation/reflect/Mix.h>

namespace bench {

// ── CPU of a run ───────────────────────────────────────────────
//
// A CPU of the harness is a ::fixy::CpuIndex, and a CPU that can be absent,
// such as the CPU of a run with no pin, is an Option of it.  Each set of CPUs
// is an AffinityMask, and the readers of crucible/warden/CpuTopology.h refuse
// a host with a CPU past the capacity of a mask, which the harness does not
// measure on.

// The number of a CPU for a line of a report, or -1 for no CPU.
[[nodiscard]] constexpr std::int64_t printed_cpu(::fixy::Option<::fixy::CpuIndex> const& cpu) noexcept {
    for (::fixy::CpuIndex const held : cpu) {
        return std::int64_t{held.raw()};
    }
    return -1;
}

// The set of CPUs of a read of the warden, on a bench host, which names no CPU
// past the capacity of a mask.  The process ends on such a host, because no
// mask holds its CPUs.
[[nodiscard]] inline ::fixy::AffinityMask cpus_of_bench_host(::fixy::topology::CpuListRead read) noexcept {
    return std::move(read).expect("the bench host names no CPU past the capacity of an affinity mask");
}

namespace detail {

// The topology of the host that the host facts of the process keep, defined
// below.  Its map gives the isolated CPUs and the SMT siblings of the host.
[[nodiscard]] inline crucible::warden::TopologyRef harness_topology() noexcept;

}  // namespace detail

// ── Fenced RDTSC primitives ────────────────────────────────────────
//
// Intel's "How to Benchmark..." (2010) §3.2.1: LFENCE before RDTSC to
// serialize preceding loads/stores; RDTSCP + LFENCE at the end so that
// subsequent loads cannot be sampled into the timed region. Bare RDTSC
// is out-of-order-able with both adjacent instructions and is incorrect
// for short-region timing. Overhead ~15-30 cycles; Timer measures the
// exact value and we subtract it.
//
// RDTSCP waits until each earlier instruction executes, and not until its
// store reaches the cache.  So a sample of stores would end with the stores
// of its last calls in the store buffer, and they would drain after the end
// read, in the time of the overhead between two samples.  Such a sample
// reads fast: a fill of 16 KiB in the L1 read 3 % above the rate that its
// body sustains.  The end read drains the stores first, with MFENCE on
// x86_64 and DSB ISH on aarch64, and Timer measures the overhead with that
// drain in it, so the subtraction of the overhead stays exact.
//
// The two reads and clobber_memory() below are the raw instructions that
// bracket each sample, so they stay in a region of the class MEASURE.  The fence
// before the start read is not in the TSC reader of fixy/os/Time.h, and the
// timed loop must keep each instruction that it had.

// The text of the end read of each sample, which the JSON of each report
// gives as its field end_read: rdtsc_end drains the stores of the sample
// before its read.  A program built before that field ended its samples with
// stores in flight, so loop bench compares no run of it with a run of this
// harness (utils/assay/loop/bench_compare.py).
inline constexpr ::fixy::TextView kEndReadText{"drained"};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[fenced-reads-tsc]: the fenced reads of the TSC and the compiler barrier bracket each sample")

[[nodiscard, gnu::always_inline]] inline uint64_t rdtsc_start() noexcept {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_lfence();
    return __builtin_ia32_rdtsc();
#else
    return static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

// A read of the TSC with no fence.  Two of them in a row stand closer than one
// step of a TSC that counts from a slower reference, so they show that step
// (Timer::grain_cycles).  It brackets no sample.
[[nodiscard, gnu::always_inline]] inline uint64_t rdtsc_with_no_fence() noexcept {
#if defined(__x86_64__) || defined(__i386__)
    return __builtin_ia32_rdtsc();
#else
    return rdtsc_start();
#endif
}

// The drain, the read and the fence after it are one asm statement with a
// memory clobber, so the optimizer puts no instruction between the drain
// and the read, and moves no store of the caller past the drain.
[[nodiscard, gnu::always_inline]] inline uint64_t rdtsc_end() noexcept {
#if defined(__x86_64__) || defined(__i386__)
    uint32_t low = 0;
    uint32_t high = 0;
    uint32_t aux = 0;
    asm volatile("mfence\n\trdtscp\n\tlfence" : "=a"(low), "=d"(high), "=c"(aux) : : "memory");
    static_cast<void>(aux);
    return (static_cast<uint64_t>(high) << 32) | low;
#else
#if defined(__aarch64__)
    asm volatile("dsb ish" : : : "memory");
#endif
    return static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

// A compiler barrier: no load or store moves across it, and it emits no
// instruction.  After it, the optimizer reads each object in memory again.
// A row calls it only where it must see the effects of its body on memory
// (the sink).
[[gnu::always_inline]] inline void clobber_memory() noexcept { asm volatile("" : : : "memory"); }

// A compiler barrier that reads and writes value in memory, so the optimizer
// keeps each store of value before it, also of a local that no other code
// reads.  It emits no instruction and makes no call, so a timed loop keeps
// only its own instructions.
template <typename T>
[[gnu::always_inline]] inline void keep_in_memory(T& value) noexcept {
    asm volatile("" : "+m"(value) : : "memory");
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// ── RdtscPinned witness + pinned-overload rdtsc primitives ───────────
//
// Modern x86 has invariant_tsc, so cross-core TSC reads are comparable
// in absolute value — but a thread that migrates BETWEEN the rdtsc_start
// and rdtsc_end of a short-window measurement still sees pipeline-state
// artifacts (warm-vs-cold L1, branch-predictor reset, store-buffer
// drain on context switch).  Short-window measurements must be pinned
// for the duration of the pair.
//
// `RdtscPinned` is a move-only phantom witness — its existence at a
// call site is a static proof that `Run::pin_()` succeeded
// just prior, and the thread has not migrated since.  The construction
// is mint-private to Run, so the only legitimate way to
// produce a witness is the bench-harness affinity-set path.
//
// The pinned-overload `rdtsc_start(RdtscPinned const&) / rdtsc_end(...)`
// share the body of the bare forms — the overload is pure type-system
// discipline, zero runtime cost.  The bare forms remain available for
// startup-time Timer calibration / overhead measurement (pre-pin) and
// for ad-hoc external benches that don't run the harness affinity path.
//
// fixy::CpuPinned<Mask, Posture, Unit> requires Mask as an
// NTTP — fits production code where the target core is compile-time
// chosen, but bench's `warden::select_hot_cpu` picks the target at
// runtime.  RdtscPinned is the dynamic-mask analogue specifically for
// bench measurement loops.
class RdtscPinned {
    ::fixy::Option<::fixy::CpuIndex> core_{};
    struct mint_tag {};

    constexpr RdtscPinned(::fixy::Option<::fixy::CpuIndex> core, mint_tag) noexcept : core_{core} {}

    // Run is the sole mint authority; the witness is produced
    // immediately after sched_setaffinity success and travels through
    // the measurement loop by const-ref.
    friend class Run;

public:
    RdtscPinned(const RdtscPinned&) = delete;
    RdtscPinned& operator=(const RdtscPinned&) = delete;
    constexpr RdtscPinned(RdtscPinned&&) noexcept = default;
    constexpr RdtscPinned& operator=(RdtscPinned&&) noexcept = default;

    // The CPU of the pin, or no value for a pin that failed.
    [[nodiscard]] constexpr ::fixy::Option<::fixy::CpuIndex> core() const noexcept { return core_; }
};

// Pinned-overload rdtsc_start / rdtsc_end — gate per-iteration TSC
// reads on the RdtscPinned proof.  Body is identical to the bare form;
// the witness parameter is the type-level discipline marker.
[[nodiscard, gnu::always_inline]] inline uint64_t rdtsc_start(RdtscPinned const&) noexcept { return rdtsc_start(); }

[[nodiscard, gnu::always_inline]] inline uint64_t rdtsc_end(RdtscPinned const&) noexcept { return rdtsc_end(); }

// ── Sink ───────────────────────────────────────────────────────
//
// do_not_optimize(value) gives value to an empty asm statement.  The
// optimizer must compute value for the statement, and it cannot remove the
// statement.  The statement makes no call and has no memory clobber.  So a
// timed loop keeps each other value in its register, as the loop of a real
// caller does, and the loop holds only its own instructions.
//
// The operand of the statement holds value in the place of its type
// (SinkOperand):
//   - An integer, an enumeration or a pointer of at most 8 bytes is in a
//     general register.
//   - A float or a double is in a vector register.
//   - A class of 1, 2, 4 or 8 bytes whose copy is a copy of its bytes, such
//     as an id, a hash or a step, is in a general register when GCC can put
//     it in one, and else in memory.
//   - A value of each other type is in memory, and the statement reads each
//     byte of the object.
// A const value is an input of the statement.  A value that is not const is
// an input and an output.  After the statement, the optimizer then does not
// know the value, so a timed loop cannot move a computation that reads the
// value out of the loop.  Give each input of a timed operation that does not
// change to the sink in this form, so that each call of the body computes
// the operation again.  In this form a class is in memory, as the bytes of
// the object.
//
// A pointer is an address, and the sink holds the address only, not the
// object.  To make an object opaque, give the object itself.
// clobber_memory() makes each object in memory opaque.  A row calls it only
// where it must see the effects of its body on memory, and it states the
// reason beside the call.
//
// mark_changed(object) is the input sink of an object in memory.  The
// statement reads and writes each byte of the object, so a read of the
// object after it loads the object again, and a write before it stays.  It
// emits no instruction and holds no other object.  A body that reads an
// object that does not change, such as a cell or a table, gives the object
// to mark_changed() first.  Else the optimizer reads the object one time
// before the timed loop, and the loop holds no instruction of the body.  The
// form that is not const of do_not_optimize() holds an integer in a
// register, so for an integer in memory it adds a load and a store to the
// loop, and the load can still move out of the loop with the store.
// make_opaque(value) gives a copy of a const value, such as a view, through
// that form, so a body that takes the copy computes its operation again.
//
// Each operand has one alternative.  The forms with two alternatives,
// "+m,r" and "r,m", lose the value or its earlier stores when GCC picks the
// register (GCC PR124958, PR109057 and PR105519).

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[empty-asm-statement](forged-tag): an empty asm statement holds each value of a timed body, with no call.  Its operand is the bytes of the object, and it changes none of them, so each tag of the object stays true")

// The place of the operand of the sink for a type (the sink).
enum class SinkOperand : std::uint8_t {
    GeneralRegister,
    VectorRegister,
    RegisterOrMemory,
    Memory,
};

template <typename T>
inline constexpr SinkOperand sink_operand_of =
    (std::is_integral_v<T> || std::is_enum_v<T> || std::is_pointer_v<T>) && sizeof(T) <= sizeof(std::uint64_t)
        ? SinkOperand::GeneralRegister
    : (std::is_same_v<T, float> || std::is_same_v<T, double>) ? SinkOperand::VectorRegister
    : (std::is_class_v<T> && std::is_trivially_copyable_v<T>
       && (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8))
        ? SinkOperand::RegisterOrMemory
        : SinkOperand::Memory;

template <typename T>
[[gnu::always_inline]] inline void do_not_optimize(T const& value) noexcept {
    constexpr SinkOperand operand = sink_operand_of<std::remove_cv_t<T>>;
    if constexpr (operand == SinkOperand::GeneralRegister) {
        asm volatile("" : : "r"(value));
    } else if constexpr (operand == SinkOperand::VectorRegister) {
#if defined(__aarch64__)
        asm volatile("" : : "w"(value));
#else
        asm volatile("" : : "x"(value));
#endif
    } else if constexpr (operand == SinkOperand::RegisterOrMemory) {
        asm volatile("" : : "rm"(value));
    } else {
        asm volatile("" : : "m"(value));
    }
}

template <typename T>
[[gnu::always_inline]] inline void do_not_optimize(T& value) noexcept {
    constexpr SinkOperand operand = sink_operand_of<std::remove_cv_t<T>>;
    if constexpr (operand == SinkOperand::GeneralRegister) {
        asm volatile("" : "+r"(value));
    } else if constexpr (operand == SinkOperand::VectorRegister) {
#if defined(__aarch64__)
        asm volatile("" : "+w"(value));
#else
        asm volatile("" : "+x"(value));
#endif
    } else {
        // The bytes of the object.  GCC refuses an output of a class with a
        // const member, such as Vigil.  A byte aliases each object, so after
        // the statement the optimizer reads each member of the object again.
        using ObjectBytes = unsigned char[sizeof(T)];
        asm volatile("" : "+m"(*static_cast<ObjectBytes*>(static_cast<void*>(__builtin_addressof(value)))));
    }
}

// The placement on the memory node of the calling thread, or the unknown one on
// a host that names no node.  A bench that asks for huge pages gives it to
// Reservation::advise_huge, so no huge page of it comes from a far node (the
// policy of one node of foundation/os/PageSource.h).
[[nodiscard]] inline ::foundation::os::Placement placement_of_this_thread() noexcept {
    return ::foundation::os::current_node().match(
        [](::foundation::os::NumaNodeId node) noexcept { return ::foundation::os::Placement::on_node(node); },
        [](::foundation::os::Errno) noexcept { return ::foundation::os::Placement::unknown(); });
}

// The input sink of an object in memory (the sink).  The operand is the bytes
// of the object, as for a class in the form of do_not_optimize() that is not
// const.
template <typename T>
[[gnu::always_inline]] inline void mark_changed(T& object) noexcept {
    using ObjectBytes = unsigned char[sizeof(T)];
    asm volatile("" : "+m"(*static_cast<ObjectBytes*>(static_cast<void*>(__builtin_addressof(object)))));
}

// A copy of value that the optimizer does not know: the input sink of a
// value that does not change, such as a const view of a table (the sink).
// The copy goes through the form of do_not_optimize() that is not const, so
// a copy of a class goes through memory.
template <typename T>
[[nodiscard, gnu::always_inline]] inline T make_opaque(T value) noexcept {
    do_not_optimize(value);
    return value;
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// ── clobber_array(View) — array-side DCE kill ─────────────────────
//
// Companion to `do_not_optimize()` (single-value DCE kill) and
// `clobber_memory()` (global memory barrier).  Use when the bench body
// fills or scans an array and the array's memory is otherwise dead
// at the timed region's exit — without this, the optimizer is free
// to elide the fill / scan because nothing observably consumes the
// result.
//
// Implementation: an empty `[[gnu::noipa]]` function.  The View (its
// first element and its count) goes in the registers of the ABI, and
// noipa stops the analysis across the call.  So for the optimizer the
// function can read or write each byte that the arguments reach, and the
// writes and the reads of the elements stay.  An asm statement has no
// operand for a run whose count only the run gives, so the call stays.
//
// One template takes a View of each element type and extent, so a View of
// const elements serves a read-only scan.  A FixedArray, a HeapArray and
// each other owner of the base gives its View through view().
//
// Cost: one real call instruction per use.  No bench row calls it.
//
// Usage:
//
//   ::fixy::FixedArray<int, N> data{};
//   for (int& v : data) v = compute(...);
//   bench::clobber_array(data.view());  // forces materialization
//
//   ::fixy::HeapArray<float> readings = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<float>::constant<N>(), 0.0f);
//   bench::Run("scan").measure([&]() noexcept {
//       float sum = 0;
//       for (float x : readings) sum += x;
//       bench::clobber_array(::fixy::View<const float>{readings.view()});
//       bench::do_not_optimize(sum);
//   });

template <typename T, std::size_t Extent>
[[gnu::noipa]] void clobber_array(::fixy::View<T, Extent> elements) noexcept {
    (void)elements;
}

// The same sink for the run of a frame.  The call takes the ViewMut through
// a const reference, so the body keeps the one writer of its run.  As for a
// View, the optimizer keeps each write and each read of the elements.
template <typename T, typename Brand, std::size_t Extent>
[[gnu::noipa]] void clobber_array(::fixy::ViewMut<T, Brand, Extent> const& elements) noexcept {
    (void)elements;
}

namespace detail {

// The system calls of the pins and of the priority of a bench thread
// (fixy/os/GrantKey.h), and the grant key of each call.
using bench_syscall_atoms =
    ::fixy::Pack<::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_getaffinity>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::sched_setaffinity>,
                 ::fixy::atom::syscall::per<::fixy::atom::syscall::SyscallId::setpriority>>;

}  // namespace detail
}  // namespace bench

// The grant set of the harness (the grant sets of fixy/os/GrantKey.h).
template <>
struct fixy::GrantSet<bench::detail::bench_syscall_atoms> final {
    static constexpr bool is_stated = true;
};

namespace bench {
namespace detail {

inline constexpr auto affinity_read_key =
    ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_getaffinity, bench_syscall_atoms>();
inline constexpr auto affinity_set_key =
    ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setaffinity, bench_syscall_atoms>();
inline constexpr auto priority_key =
    ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::setpriority, bench_syscall_atoms>();

// The context of the reads of /proc and /sys of the harness.  The file door
// and the directory door take its tags IO and Block.
inline constexpr ::foundation::effects::Test file_reads = ::foundation::effects::testing::test();

// The time of the monotonic clock in nanoseconds, through the clock door of
// fixy/os/Time.h.  Each caller times a loop with it, so a clock that does not
// read ends the process.  The read is not inline, so a loop that a template
// instantiates holds only the call.
[[nodiscard, gnu::noinline]] inline std::uint64_t read_monotonic_ns() noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::foundation::effects::cap::Nondet nondet = ::foundation::effects::testing::test().nondet;
    const auto wall = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(startup);
    return wall.read(nondet).expect("the monotonic clock of the bench harness reads").peek();
}

}  // namespace detail

// ── Timer: ns/cycle calibration + rdtsc overhead (Meyer singleton) ──

class Timer {
public:
    [[nodiscard, gnu::pure]] static double ns_per_cycle() noexcept { return instance().ns_per_cycle_; }
    [[nodiscard, gnu::pure]] static uint64_t overhead_cycles() noexcept { return instance().overhead_cycles_; }
    [[nodiscard, gnu::pure]] static double overhead_ns() noexcept {
        return static_cast<double>(overhead_cycles()) * ns_per_cycle();
    }
    [[nodiscard, gnu::pure]] static double tsc_freq_hz() noexcept {
        return (ns_per_cycle() > 0) ? 1e9 / ns_per_cycle() : 0.0;
    }

    [[nodiscard, gnu::pure]] static double to_ns(uint64_t cycles) noexcept {
        return static_cast<double>(cycles) * ns_per_cycle();
    }

    // The least positive step of the TSC between two reads, in ticks.  A
    // TSC that counts from a slower reference steps by more than one tick,
    // such as 22 ticks for each 10 ns, so the time of a sample of a batch
    // moves on a grid of that step over the calls of the batch.
    [[nodiscard, gnu::pure]] static uint64_t grain_cycles() noexcept { return instance().grain_cycles_; }

private:
    Timer() noexcept
        : ns_per_cycle_{calibrate_()}, overhead_cycles_{measure_overhead_()}, grain_cycles_{measure_grain_()} {}

    [[nodiscard]] static Timer& instance() noexcept {
        static Timer t;
        return t;
    }

    // The three measures of the clock are hot functions of their own.  The first
    // call of the timer can stand after a cold call, and their loops would then
    // be cold code of the caller (Run::measure).
    //
    // Correlate TSC vs the monotonic clock over 200 ms. Longer window dampens
    // transient frequency wobble at process start.
    [[nodiscard, gnu::noinline, gnu::hot]] static double calibrate_() noexcept {
        constexpr std::uint64_t kWindowNs = 200000000;

        (void)detail::read_monotonic_ns();
        (void)rdtsc_start();

        const std::uint64_t wall0_ns = detail::read_monotonic_ns();
        const uint64_t tsc0 = rdtsc_start();
        const std::uint64_t deadline_ns = wall0_ns + kWindowNs;
        while (detail::read_monotonic_ns() < deadline_ns) { /* spin */
        }
        const uint64_t tsc1 = rdtsc_end();
        const std::uint64_t wall1_ns = detail::read_monotonic_ns();

        const double ns = static_cast<double>(wall1_ns - wall0_ns);
        const double cycles = static_cast<double>(tsc1 - tsc0);
        return (cycles > 0) ? (ns / cycles) : 0.0;
    }

    // The least time of a pair of reads with one store between them.  A
    // sample of a row ends with a store of its calls in the store buffer, at
    // least the return address of the last call, and the drain of the end
    // read waits for it.  So the overhead holds the drain of one store, and
    // its subtraction leaves no fixed cost of the fence in a short row.
    [[nodiscard, gnu::noinline, gnu::hot]] static uint64_t measure_overhead_() noexcept {
        uint64_t best = UINT64_MAX;
        std::uint64_t pending = 0;
        for (int i = 0; i < 10000; ++i) {
            const uint64_t t0 = rdtsc_start();
            pending = t0;
            keep_in_memory(pending);
            const uint64_t t1 = rdtsc_end();
            const uint64_t d = t1 - t0;
            if (d < best) best = d;
        }
        return best;
    }

    // The least positive difference of two reads of the TSC in a row.  A fence
    // between them takes longer than one step, and two steps would then read as one.
    [[nodiscard, gnu::noinline, gnu::hot]] static uint64_t measure_grain_() noexcept {
        uint64_t best = UINT64_MAX;
        for (int i = 0; i < 10000; ++i) {
            const uint64_t t0 = rdtsc_with_no_fence();
            const uint64_t t1 = rdtsc_with_no_fence();
            if (t1 > t0 && t1 - t0 < best) best = t1 - t0;
        }
        return best == UINT64_MAX ? 1 : best;
    }

    double ns_per_cycle_;
    uint64_t overhead_cycles_;
    uint64_t grain_cycles_;
};

// ── Environment ────────────────────────────────────────────────
//
// The harness reads its variables, such as CRUCIBLE_BENCH_SAMPLES and
// CRUCIBLE_BENCH_CORE_ORDER, from /proc/self/environ: the environment of the
// process at its start, with a zero after each variable.  loop bench and
// ctest set the variables of a bench in that environment, and no bench
// changes its environment.  The process reads the file one time, at the first
// read of a variable.  A file that does not read gives no variable.  An
// environment larger than the buffer ends the process, because a cut can drop
// a variable.

namespace detail {

// The bytes of the environment that the harness reads, at most.
inline constexpr std::size_t kEnvironBytes = 65536;

// The text of /proc/self/environ, and whether the file read.
struct StartEnvironment {
    ::fixy::FixedText<kEnvironBytes> text{};
    bool is_read = false;
};

// The environment of the process at its start.  Complexity: one read of
// procfs at the first call, and none after it.
[[nodiscard]] inline StartEnvironment const& start_environment() noexcept {
    static StartEnvironment const environment = []() noexcept {
        StartEnvironment read{};
        read.is_read = ::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block,
                                                   "/proc/self/environ", read.text)
                           .is_ok();
        if (read.is_read && read.text.size() == kEnvironBytes) {
            ::fixy::fatal("the environment of the process holds {} bytes or more, so the harness cannot read its "
                          "variables in it",
                          kEnvironBytes);
        }
        return read;
    }();
    return environment;
}

// The value of the variable name in an environment text, with a zero after
// each variable, which can be empty, or none when the text has no such
// variable.  The view borrows the text.  Complexity: linear in the text.
[[nodiscard]] inline ::fixy::Option<::fixy::TextView> value_in(::fixy::TextView environment,
                                                               ::fixy::TextView name) noexcept {
    namespace topology = crucible::warden::detail;
    ::fixy::TextView rest = environment;
    while (rest.size() != 0) {
        std::size_t const end = ::fixy::find(rest, '\0').value_or(rest.size());
        ::fixy::TextView const variable = topology::text_prefix(rest, end);
        rest = topology::text_suffix(rest, end + 1);
        // The variable is the name, an equals sign, and the value.
        bool const is_named = ::fixy::starts_with(variable, name)
                           && ::fixy::starts_with(topology::text_suffix(variable, name.size()), ::fixy::TextView{"="});
        if (is_named) return ::fixy::some(topology::text_suffix(variable, name.size() + 1));
    }
    return ::fixy::none;
}

// The value of the variable name in the environment at the start, as
// value_in gives it.  The view lives as long as the process.
[[nodiscard]] inline ::fixy::Option<::fixy::TextView> start_value(::fixy::TextView name) noexcept {
    return value_in(start_environment().text.view(), name);
}

}  // namespace detail

// The value of the variable name in the environment at the start, or none
// when the variable is not set or empty, as the benches read an empty value
// as no value (the environment).
[[nodiscard]] inline ::fixy::Option<::fixy::TextView> env_value(::fixy::TextView name) noexcept {
    ::fixy::Option<::fixy::TextView> const value = detail::start_value(name);
    for (::fixy::TextView const text : value) {
        if (text.size() == 0) return ::fixy::none;
    }
    return value;
}

// The options of each perf load of a bench, from the variables
// CRUCIBLE_PERF_VERBOSE and CRUCIBLE_PERF_QUIET of the environment at the
// start, by the rule of the vessel (perf_reports_of of
// vessel/torch/crucible_native.py).  VERBOSE that starts with 1 gives the
// reports each_step, else QUIET that starts with 1 gives none, else the
// reports are failures.  The perf layer reads no environment, so the bench
// gives it these options.  The PMU events keep their own periods.
[[nodiscard]] inline ::crucible::perf::LoadOptions perf_load_options() noexcept {
    auto const is_on = [](::fixy::TextView name) noexcept {
        return env_value(name).is_some_and(
            [](::fixy::TextView value) noexcept { return ::fixy::starts_with(value, ::fixy::TextView{"1"}); });
    };
    ::crucible::perf::LoadOptions options{};
    if (is_on("CRUCIBLE_PERF_VERBOSE")) {
        options.reports = ::crucible::perf::LoadReports::each_step;
    } else if (is_on("CRUCIBLE_PERF_QUIET")) {
        options.reports = ::crucible::perf::LoadReports::none;
    }
    return options;
}

// ── Cores of a run ─────────────────────────────────────────────
//
// loop bench gives a bench the cores of its claim as the affinity of its
// process: one isolated core for each thread that the bench states with
// CORES in bench/CMakeLists.txt (the cores of a run of
// utils/assay/loop/bench.py).  The cores of a run are the isolated CPUs of
// that affinity.
//
// An affinity mask has no order, so loop bench also gives the cores in the
// order of its claim, in the variable CRUCIBLE_BENCH_CORE_ORDER, as
// "240,242,224".  A core with a lower recent share of steal comes first in
// that order (the steal time of utils/assay/loop/bench.py).
// The slots of a run take the cores of the run in that order, and then each
// core that the variable does not name, in ascending order.  With no such
// variable, as under ctest, the slots take the cores in ascending order.
//
// Each thread of a run has a slot.  Slot 0 is the measuring thread of each
// Run, so it takes the quietest core of the claim.  A body gives the threads
// that it starts the slots 1, 2 and so on.  The thread of slot k runs on the
// core k of the run, so no two threads of a run share a core.  A thread that
// starts on an isolated CPU with a mask of
// several CPUs stays on the CPU of the thread that started it, because no load
// balancer reaches an isolated CPU.  So each thread takes a pin of its own:
// a worker calls pin_calling_thread_to() with the core of its slot, and a
// thread that a library starts, such as the drain thread of a Vigil, starts
// inside run_on_core() with that core.
//
// loop bench names one more reserved core in the variable
// CRUCIBLE_BENCH_SETUP_CORE, as "224": the setup core, on which no bench
// measures.  The load and the free of the BPF programs of the harness make
// kernel objects, and the kernel frees such an object later and calls back the
// CPU that made it.  On the bench VM such a call came 8 to 405 ms after the
// load.  It landed in the first row of a bench, which lost 0.1 to 0.3 ms.  So
// the measuring thread moves to the setup core for the load and for the free
// (HeldOnSetupCore), and the callbacks go there.  With no such variable, as in
// a run by hand, the load stays on the core of the thread, and the harness
// prints a line that says so.
//
// Read the cores with Cores::of_calling_thread() on the main thread before
// the first Run.  A Run pins its thread to one core for the measurement, and
// a thread that its body starts takes that one core as its affinity.  A run
// with no isolated CPU in its affinity, such as a run under ctest, has no
// cores.  No slot then has a core, and each thread keeps the affinity that it
// inherits.

namespace side {

// The roles of the two sets of CPUs of Cores::of.
struct AllowedCpus final {};
struct IsolatedCpus final {};

}  // namespace side

struct ThreadSlotTag final {};

// The slot of one thread of a run.
using ThreadSlot = ::fixy::Id<ThreadSlotTag, std::uint32_t>;

// The slot of the measuring thread of each Run.
inline constexpr ThreadSlot kMeasuringSlot{0};

// The CPUs of the slots of a run, at most: the CPUs that an affinity mask of
// the thread door can name.  A spread holds as many (the spread of a run).
inline constexpr std::size_t kSpreadCpus = ::fixy::AffinityMask::kBits;

// The cores of a claim in the order of loop bench (the cores of a run).
using CoreOrder = ::fixy::FixedList<::fixy::CpuIndex, kSpreadCpus>;

// Where the order of the slots of a run comes from: the order of the claim of
// loop bench, or the ascending order of the CPUs.
enum class SlotOrder : std::uint8_t {
    Ascending,
    Claim,
};

// The order of a text of the variable CRUCIBLE_BENCH_CORE_ORDER: CPU numbers
// with one comma between two, such as "240,242,224".  An empty text gives an
// empty order.  None for a text with a number that parse() refuses, a CPU that
// an affinity mask cannot name, a CPU twice, or more than kSpreadCpus CPUs.
// Complexity: linear in the text, times the CPUs of the order for the check of
// a CPU twice.
[[nodiscard]] inline ::fixy::Option<CoreOrder> parse_core_order(::fixy::TextView text) noexcept {
    namespace topology = crucible::warden::detail;
    CoreOrder order{};
    ::fixy::TextView rest = text;
    bool has_number = text.size() != 0;
    while (has_number) {
        std::size_t const comma = ::fixy::find(rest, ',').value_or(rest.size());
        has_number = comma < rest.size();
        ::fixy::Option<::fixy::CpuIndex> cpu =
            ::fixy::parse<std::uint16_t>(topology::text_prefix(rest, comma))
                .match(
                    [](std::uint16_t parsed) noexcept -> ::fixy::Option<::fixy::CpuIndex> {
                        if (parsed > ::fixy::AffinityMask::kMaxCore) return ::fixy::none;
                        return ::fixy::some(::fixy::CpuIndex{parsed});
                    },
                    [](::fixy::ParseError) noexcept -> ::fixy::Option<::fixy::CpuIndex> { return ::fixy::none; });
        rest = topology::text_suffix(rest, comma + 1);
        CRUCIBLE_LET_ELSE(parsed, std::move(cpu), ::fixy::none);
        for (::fixy::CpuIndex const held : order) {
            if (held == parsed) return ::fixy::none;
        }
        if (order.append(parsed).is_err()) return ::fixy::none;
    }
    return ::fixy::some(order);
}

// The order of the variable CRUCIBLE_BENCH_CORE_ORDER of the process, or an
// empty order when the process has no such variable (the cores of a run).
[[nodiscard]] inline CoreOrder read_core_order() noexcept;

// The setup core of a text of the variable CRUCIBLE_BENCH_SETUP_CORE: one CPU
// number, or none for each other text.  Complexity: linear in the text.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> parse_setup_core(::fixy::TextView text) noexcept {
    return parse_core_order(text).and_then([](CoreOrder order) noexcept -> ::fixy::Option<::fixy::CpuIndex> {
        if (order.size() != 1) return ::fixy::none;
        for (::fixy::CpuIndex const named : order) {
            return ::fixy::some(named);
        }
        return ::fixy::none;
    });
}

// The setup core of the variable CRUCIBLE_BENCH_SETUP_CORE of the process, or
// none when the process has no such variable (the cores of a run).  A text that
// parse_setup_core() refuses ends the process, because loop bench writes each
// such text.  Complexity: linear in the environment.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> read_setup_core() noexcept {
    const ::fixy::Option<::fixy::TextView> text = detail::start_value("CRUCIBLE_BENCH_SETUP_CORE");
    for (::fixy::TextView const named : text) {
        const ::fixy::Option<::fixy::CpuIndex> core = parse_setup_core(named);
        if (core.is_none()) ::fixy::fatal("CRUCIBLE_BENCH_SETUP_CORE is '{}', and it must hold one CPU number", named);
        return core;
    }
    return ::fixy::none;
}

// The isolated cores of a run, in the order of its slots.  A Cores holds an
// AffinityMask of 128 bytes and the CPUs of the slots, 4 KiB, and it is a
// plain value.
class Cores {
public:
    // The isolated CPUs of the allowed CPUs.  The slots take them in the
    // order of order, which can name other CPUs, and then each core that order
    // does not name, in ascending order.  Complexity: linear in the CPUs of
    // the set, times the CPUs of order.
    [[nodiscard]] static Cores of(::fixy::Side<side::AllowedCpus, ::fixy::AffinityMask> const& allowed,
                                  ::fixy::Side<side::IsolatedCpus, ::fixy::AffinityMask> const& isolated,
                                  CoreOrder const& order) noexcept {
        Cores cores{};
        cores.set_ = ::fixy::AffinityLattice::meet(allowed.value(), isolated.value());
        for (::fixy::CpuIndex const cpu : order) {
            bool is_held = false;
            for (::fixy::CpuIndex const held : cores.slots_) {
                is_held = is_held || held == cpu;
            }
            if (is_held || !cores.set_.holds(cpu)) continue;
            static_cast<void>(cores.slots_.append(cpu));
            cores.source_ = SlotOrder::Claim;
        }
        for (::fixy::CpuIndex const cpu : cores.set_) {
            bool is_named = false;
            for (::fixy::CpuIndex const named : order) {
                is_named = is_named || named == cpu;
            }
            if (is_named) continue;
            if (cores.slots_.append(cpu).is_err()) break;
        }
        return cores;
    }

    // The cores of the affinity of the calling thread, in the order of
    // CRUCIBLE_BENCH_CORE_ORDER.  Complexity: one read of procfs for the
    // affinity and one for the order.  The isolated CPUs come from the map of
    // the topology of the host.
    [[nodiscard]] static Cores of_calling_thread() noexcept {
        const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
        return of(::fixy::side_as<side::AllowedCpus>(cpus_of_bench_host(crucible::warden::allowed_cpus(startup))),
                  ::fixy::side_as<side::IsolatedCpus>((*detail::harness_topology()).isolated_cpus()),
                  read_core_order());
    }

    // The count of the cores: one for each slot.
    [[nodiscard]] std::size_t count() const noexcept { return slots_.size(); }

    // Where the order of the slots comes from.
    [[nodiscard]] SlotOrder source() const noexcept { return source_; }

    // The core of a slot: the CPU at the position of the slot in the order of
    // the slots, or none when the run has too few cores.  Two slots never get
    // one core.  Complexity: linear in the slots up to the slot.
    [[nodiscard]] ::fixy::Option<::fixy::CpuIndex> of_slot(ThreadSlot slot) const noexcept {
        std::uint32_t position = 0;
        for (::fixy::CpuIndex const cpu : slots_) {
            if (position == slot.raw()) return ::fixy::some(cpu);
            ++position;
        }
        return ::fixy::none;
    }

    // The core of each slot, in the order of the slots.
    [[nodiscard]] ::fixy::View<::fixy::CpuIndex const> slots() const& noexcept { return slots_.view(); }
    void slots() const&& = delete("a view into a temporary Cores dangles at the end of the full expression");

    // The cores as a set, for the affinity mask of a thread door.
    [[nodiscard]] ::fixy::AffinityMask const& set() const& noexcept { return set_; }
    void set() const&& = delete("a reference into a temporary Cores dangles at the end of the full expression");

    // The cores of the slots from first to the last slot of the run, as a set,
    // or the empty set when the run has too few cores.  A library that starts
    // several threads and pins each one inside the mask of its caller, such as
    // the pipeline of a Vigil, takes these cores through run_on_cores().
    // Complexity: linear in the slots.
    [[nodiscard]] ::fixy::AffinityMask from_slot(ThreadSlot first) const noexcept {
        ::fixy::AffinityMask later{};
        std::uint32_t position = 0;
        for (::fixy::CpuIndex const cpu : slots_) {
            if (position >= first.raw()) later = ::fixy::AffinityLattice::join(later, mask_of_slot_(cpu));
            ++position;
        }
        return later;
    }

    // The first cores of the order of the slots apart from one core, as a set
    // of at most count cores.  A row of count threads that a mask places, such
    // as the shards of a parallel walk, takes them, so the row takes the
    // quietest cores of the claim and not the lowest.  Complexity: linear in
    // the slots.
    [[nodiscard]] ::fixy::AffinityMask
    first_slots_apart(::fixy::CpuIndex apart,
                      ::fixy::Quantity<::fixy::unit::Element, std::size_t> count) const noexcept {
        ::fixy::AffinityMask first{};
        std::size_t taken = 0;
        for (::fixy::CpuIndex const cpu : slots_) {
            if (taken == count.raw()) break;
            if (cpu == apart) continue;
            first = ::fixy::AffinityLattice::join(first, mask_of_slot_(cpu));
            ++taken;
        }
        return first;
    }

private:
    // The mask of the core of a slot.  A slot holds a CPU of a mask, so the
    // mask of the CPU is never empty.
    [[nodiscard]] static ::fixy::AffinityMask mask_of_slot_(::fixy::CpuIndex cpu) noexcept {
        return ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a slot holds a CPU of a mask");
    }

    ::fixy::AffinityMask set_{};
    ::fixy::FixedList<::fixy::CpuIndex, kSpreadCpus> slots_{};
    SlotOrder source_ = SlotOrder::Ascending;
};

// The CPUs that share the L3 cache of a CPU: the shared_cpu_list of the cache
// of level 3 of the CPU in sysfs, or the empty set when sysfs gives no such
// cache.  Complexity: at most two reads of sysfs for each of the first eight
// caches of the CPU.
[[nodiscard]] inline ::fixy::AffinityMask read_l3_group(::fixy::CpuIndex cpu) noexcept {
    namespace topology = crucible::warden::detail;
    constexpr std::uint64_t kCacheIndexes = 8;
    for (std::uint64_t index = 0; index < kCacheIndexes; ++index) {
        const auto read = [&cpu, index](::fixy::TextView leaf, auto& text) noexcept {
            ::foundation::os::AbsolutePathText<96> path{"/sys/devices/system/cpu/cpu"};
            const bool is_built = path.append_decimal(std::uint64_t{cpu.raw()}).is_ok()
                               && path.append(::fixy::TextView{"/cache/index"}).is_ok()
                               && path.append_decimal(index).is_ok() && path.append(leaf).is_ok();
            return is_built
                && ::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block,
                                               path.c_text(), text)
                       .is_ok();
        };
        ::fixy::FixedText<16> level{};
        if (!read("/level", level)) return ::fixy::AffinityMask{};
        if (!::fixy::starts_with(level.view(), ::fixy::TextView{"3"})) continue;
        ::fixy::FixedText<4096> listed{};
        if (!read("/shared_cpu_list", listed)) return ::fixy::AffinityMask{};
        const std::size_t line_end = ::fixy::find(listed.view(), '\n').value_or(listed.size());
        return cpus_of_bench_host(::fixy::topology::parse_cpu_list(topology::text_prefix(listed.view(), line_end)));
    }
    return ::fixy::AffinityMask{};
}

// ── Spread of a run ────────────────────────────────────────────
//
// A run of many threads gives slot k the CPU k of a list.  With a claim of
// loop bench, the list is the cores of the claim in the order of their slots,
// as Cores::of_slot gives them.  With no claim, such as a row of more threads
// than the reserved cores, the list is the CPUs of the affinity of the process
// in the order of the topology: the first allowed CPU of each core in
// ascending order, then the second allowed CPU of each core, and so on.  A run
// of as many threads as the host has cores then puts no two threads on one
// core, and the SMT siblings come last.  Linux gives adjacent numbers to the
// cores of one L3 group and of one socket, so the first slots fill one group
// and one socket before the next.  The CPUs of the core of cpu0 come last in
// their rank, because cpu0 takes the timer interrupts on most hosts, and slot
// 0 is the measuring thread.
//
// A spread holds at most kSpreadCpus CPUs: the CPUs that an affinity mask of
// the thread door can name.

// Where the CPUs of a spread come from.
enum class SpreadSource : std::uint8_t {
    Claim,
    Topology,
};

class Spread {
public:
    // The cores of a claim, in the order of their slots.  Complexity: linear
    // in the cores.
    [[nodiscard]] static Spread of_claim(Cores const& cores) noexcept {
        Spread spread{};
        spread.source_ = SpreadSource::Claim;
        for (::fixy::CpuIndex const cpu : cores.slots()) {
            if (spread.order_.append(cpu).is_err()) break;
        }
        return spread;
    }

    // The CPUs of allowed in the order of the topology.  siblings_of gives
    // the SMT group of a CPU: the CPU and its siblings.  Complexity: linear
    // in the CPUs of allowed times the CPUs of a group, plus one pass of the
    // CPUs for each rank in a group.
    template <class SiblingsOf>
    [[nodiscard]] static Spread of_topology(::fixy::AffinityMask const& allowed,
                                            SiblingsOf const& siblings_of) noexcept {
        // Where a CPU goes in its rank: the CPUs of the core of cpu0 go last.
        enum class Turn : std::uint8_t {
            First,
            Last,
        };
        // The rank of a CPU in its core: the count of the allowed CPUs of its
        // group with a lower number.
        struct RankedCpu {
            ::fixy::CpuIndex cpu = ::fixy::CpuIndex{0};
            std::size_t rank = 0;
            Turn turn = Turn::First;
        };
        ::fixy::FixedList<RankedCpu, kSpreadCpus> ranked{};
        std::size_t deepest = 0;
        for (::fixy::CpuIndex const cpu : allowed) {
            ::fixy::AffinityMask const group = siblings_of(cpu);
            std::size_t rank = 0;
            for (::fixy::CpuIndex const sibling : group) {
                if (sibling.raw() < cpu.raw() && allowed.holds(sibling)) ++rank;
            }
            deepest = rank > deepest ? rank : deepest;
            bool const is_on_core_of_cpu0 = cpu == ::fixy::CpuIndex{0} || group.holds(::fixy::CpuIndex{0});
            Turn const turn = is_on_core_of_cpu0 ? Turn::Last : Turn::First;
            if (ranked.append(RankedCpu{.cpu = cpu, .rank = rank, .turn = turn}).is_err()) break;
        }
        Spread spread{};
        spread.source_ = SpreadSource::Topology;
        for (std::size_t rank = 0; rank <= deepest; ++rank) {
            for (RankedCpu const& each : ranked) {
                if (each.rank == rank && each.turn == Turn::First) static_cast<void>(spread.order_.append(each.cpu));
            }
            for (RankedCpu const& each : ranked) {
                if (each.rank == rank && each.turn == Turn::Last) static_cast<void>(spread.order_.append(each.cpu));
            }
        }
        return spread;
    }

    // The spread of the calling thread: the claim when its affinity holds an
    // isolated CPU, else the topology of its affinity, with the SMT groups of
    // the map of the topology of the host that its trust holds
    // (trusted_siblings_of of fixy/os/MachineModel.h).  A core whose trust
    // holds no SMT level gives each of its CPUs a group of its own.
    // Complexity: one read of procfs.
    [[nodiscard]] static Spread of_calling_thread() noexcept {
        Cores const cores = Cores::of_calling_thread();
        if (cores.count() > 0) return of_claim(cores);
        const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
        crucible::warden::TopologyRef const topology = detail::harness_topology();
        ::fixy::topology::HostTrust const trust = ::fixy::concurrent::ParallelismRule::host_trust();
        return of_topology(cpus_of_bench_host(crucible::warden::allowed_cpus(startup)),
                           [topology, trust](::fixy::CpuIndex cpu) noexcept {
                               return ::fixy::AffinityLattice::join(
                                   ::fixy::topology::trusted_siblings_of(*topology, trust, cpu),
                                   ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(::fixy::AffinityMask{}));
                           });
    }

    // The count of the slots.
    [[nodiscard]] std::size_t count() const noexcept { return order_.size(); }

    [[nodiscard]] SpreadSource source() const noexcept { return source_; }

    // The CPU of a slot, or none past the last slot.  Complexity: linear in
    // the slots up to the slot.
    [[nodiscard]] ::fixy::Option<::fixy::CpuIndex> of_slot(ThreadSlot slot) const noexcept {
        std::uint32_t position = 0;
        for (::fixy::CpuIndex const cpu : order_) {
            if (position == slot.raw()) return ::fixy::some(cpu);
            ++position;
        }
        return ::fixy::none;
    }

private:
    ::fixy::FixedList<::fixy::CpuIndex, kSpreadCpus> order_{};
    SpreadSource source_ = SpreadSource::Topology;
};

// The directory of the host profiles of the run: the reserved argument
// --crucible-host-profile-directory that loop bench gives from the cache of
// the user (the reserved arguments of fixy/os/Args.h), or no directory for a
// bench that a person runs by hand.  Each load of the host facts of a bench
// takes it.
[[nodiscard]] inline ::fixy::Option<::fixy::topology::ProfileDirectory> host_profiles_of_run() noexcept {
    using Profiles = ::fixy::Option<::fixy::topology::ProfileDirectory>;
    return ::fixy::os::reserved_host_profile_directory().match(
        [](::fixy::os::DirectoryPath reserved) noexcept -> Profiles {
            ::fixy::topology::ProfileDirectory directory{};
            directory.append(reserved.c_text().view()).expect("a directory of a reserved argument fits a path");
            return Profiles::some(directory);
        },
        [] noexcept -> Profiles { return ::fixy::none; });
}

namespace detail {

// The topology of the host that the harness lends to each choice of a CPU of
// the warden: the topology that the host facts of the process keep.  The
// first call loads them with the start-up context of the bench and the host
// profiles of the run, and each other call reads the cell.
[[nodiscard]] inline crucible::warden::TopologyRef harness_topology() noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    return ::fixy::concurrent::ParallelismRule::load_host_topology(startup, host_profiles_of_run());
}

// The text of the host profile of the run, which the JSON of each report
// gives as its field host_profile: the name of the file of the identity of
// the host and the origin of the profile, or "none" before the load of the
// host facts, then the CPUs that the measure covered, the confidence of each
// level of the measured trust on those CPUs, and the SMT level of the
// declaration on each other CPU, as the placement of the run reads them
// (ParallelismRule::host_trust).  Such as "host-0123456789abcdef.profile
// measured covered=176-191 sibling=contradicted l3-group=measured
// die=declared node=declared outside-sibling=declared".  A covered list past
// 256 characters gives its count and a fold of its CPUs in place of the
// list.  Two runs under two profiles, two trusts or two covered sets then
// give two texts, and no compare takes their rows as equal.  The text holds
// only letters, digits, spaces and the characters "-.,=", so its JSON string
// needs no escape.
using HostProfileText = ::fixy::FixedText<512>;

// The covered CPUs of the text of the host profile: their CPU list, or their
// count and a fold of their CPUs for a list past 256 characters, or "none".
[[nodiscard]] inline ::fixy::FixedText<256> covered_text(::fixy::AffinityMask const& covered) noexcept {
    ::fixy::FixedText<256> text{};
    if (covered.is_empty()) {
        text.append(::fixy::TextView{"none"}).expect("a word fits 256 characters");
        return text;
    }
    if (::fixy::topology::append_cpu_list(text, covered).is_ok()) return text;
    std::uint64_t state = covered.popcount();
    for (::fixy::CpuIndex const cpu : covered) {
        state = ::foundation::reflect::combine_ids(state, cpu.raw());
    }
    text = ::fixy::FixedText<256>{};
    static_cast<void>(::fixy::format(text, "{}-cpus-{}", covered.popcount(), ::fixy::Hex<16>{state})
                          .expect("a count and a fold fit 256 characters"));
    return text;
}

[[nodiscard]] inline HostProfileText host_profile_text() noexcept {
    using ::fixy::topology::HostProfile;
    using ::fixy::topology::TopologyLevel;
    HostProfileText text{};
    auto const add = [&text](::fixy::TextView part) noexcept {
        if (text.append(part).is_err()) ::fixy::fatal("the text of a host profile fits 512 characters");
    };
    ::fixy::concurrent::ParallelismRule::with_host_profile(
        [&add](HostProfile const& profile) noexcept {
            ::fixy::FixedText<32> const name = ::fixy::topology::profile_file_name(profile.identity());
            add(name.view());
            add(profile.origin() == ::fixy::topology::ProfileOrigin::Measured ? ::fixy::TextView{" measured"}
                                                                              : ::fixy::TextView{" defaults"});
        },
        [&add]() noexcept { add(::fixy::TextView{"none"}); });
    ::fixy::topology::HostTrust const trust = ::fixy::concurrent::ParallelismRule::host_trust();
    ::fixy::topology::MeasuredTrust const measured = trust.measured();
    ::fixy::FixedText<256> const covered = covered_text(measured.covered);
    add(::fixy::TextView{" covered="});
    add(covered.view());
    for (TopologyLevel const level : ::fixy::FixedArray<TopologyLevel, ::fixy::topology::topology_level_count>{
             TopologyLevel::sibling, TopologyLevel::l3_group, TopologyLevel::die, TopologyLevel::node}) {
        add(::fixy::TextView{" "});
        add(::fixy::topology::level_name(level));
        add(::fixy::TextView{"="});
        add(::fixy::topology::confidence_name(measured.levels.confidence(level)));
    }
    add(::fixy::TextView{" outside-sibling="});
    add(::fixy::topology::confidence_name(trust.declared().confidence(TopologyLevel::sibling)));
    return text;
}

// The core of a run in the affinity allowed of the process: the asked core
// when allowed holds it, else the core of the measuring slot, else the core
// that warden::select_hot_cpu_of picks in allowed.  A run never leaves its
// affinity.  loop bench gives each bench cores of its own, so a pin to a core
// outside them would measure on the core of another bench.  None for an empty
// affinity.  Complexity: linear in the CPUs of allowed, times one sysfs read
// each.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex>
core_of_run(Cores const& cores, ::fixy::AffinityMask const& allowed, ::fixy::Option<::fixy::CpuIndex> asked) noexcept {
    for (::fixy::CpuIndex const core : asked) {
        if (allowed.holds(core)) return ::fixy::some(core);
    }
    for (::fixy::CpuIndex const core : cores.of_slot(kMeasuringSlot)) {
        if (allowed.holds(core)) return ::fixy::some(core);
    }
    return crucible::warden::detail::select_hot_cpu_of(
        file_reads.io, file_reads.block, ::fixy::side_as<crucible::warden::side::AllowedCpus>(allowed),
        harness_topology(), crucible::warden::CoreSelector{},
        ::fixy::side_as<crucible::warden::side::ExcludedCpus>(::fixy::AffinityMask{}));
}

// The core of the measuring thread of a fan-out (Run::fan_out): the core of
// slot 0 of the claim when each allowed CPU is isolated, a claim of loop
// bench, and none when an allowed CPU is not isolated, where the load
// balancer spreads the threads of the body.  None for an empty affinity.
// Complexity: linear in the CPUs of allowed, times the CPUs of order.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex>
fan_out_core(::fixy::Side<side::AllowedCpus, ::fixy::AffinityMask> const& allowed,
             ::fixy::Side<side::IsolatedCpus, ::fixy::AffinityMask> const& isolated, CoreOrder const& order) noexcept {
    for (::fixy::CpuIndex const cpu : allowed.value()) {
        if (!isolated.value().holds(cpu)) return ::fixy::none;
    }
    return Cores::of(allowed, isolated, order).of_slot(kMeasuringSlot);
}

}  // namespace detail

// Pins the calling thread to one core for the rest of its life, through the
// gated door of fixy/os/Sched.h (the cores of a run).  A worker that a body
// starts calls it first, with the core of its slot.  The result is the error
// of the kernel, or einval for a core past the capacity of a mask.
[[nodiscard]] inline ::fixy::Result<::fixy::Unit, ::foundation::os::Errno>
pin_calling_thread_to(::fixy::CpuIndex core) noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    return ::fixy::sched::apply_affinity_to_cpu(startup, detail::affinity_read_key, detail::affinity_set_key, core)
        .match(
            [](::fixy::sched::PriorAffinity prior) noexcept -> ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> {
                std::move(prior).keep();
                return ::fixy::Unit{};
            },
            [](::foundation::os::Errno error) noexcept -> ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> {
                return ::fixy::err(error);
            });
}

// The pin of the calling thread to some cores for a scope, and the restore of
// its affinity at the end of the scope.  A hold of no core changes nothing.
// The process ends when the pin or the restore fails, because the thread would
// then run on a CPU that the claim does not give it.
//
// The constructors and the destructor are not inline.  They are setup work
// outside the timed loops.  Inline in the hot code of a caller, GCC 16 at -O3
// reported a read of the storage of an empty prior_ (-Wmaybe-uninitialized),
// although the flag of the Option keeps each read on the full arm.
class CoreHold {
public:
    explicit CoreHold(::fixy::CpuIndex core) noexcept : CoreHold{::fixy::Option<::fixy::CpuIndex>::some(core)} {}

    [[gnu::noinline]] explicit CoreHold(::fixy::Option<::fixy::CpuIndex> core) noexcept {
        for (::fixy::CpuIndex const held : core) {
            const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
            prior_.fill(
                ::fixy::sched::apply_affinity_to_cpu(startup, detail::affinity_read_key, detail::affinity_set_key, held)
                    .expect("the pin of a thread to a core of the claim of its run")
                    .hold());
        }
    }

    [[gnu::noinline]] explicit CoreHold(::fixy::AffinityMask const& cores) noexcept {
        if (cores.is_empty()) return;
        const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
        prior_.fill(
            ::fixy::sched::apply_affinity_to_mask(startup, detail::affinity_read_key, detail::affinity_set_key, cores)
                .expect("the pin of a thread to the cores of the claim of its run")
                .hold());
    }

    [[gnu::noinline]] ~CoreHold() {
        prior_.take().match(
            [](::fixy::sched::HeldAffinity held) noexcept {
                held.restore().expect("the restore of the affinity of a thread after a hold of one core");
            },
            []() noexcept {});
    }

    CoreHold(CoreHold const&) = delete("a copy would restore one affinity two times");
    CoreHold& operator=(CoreHold const&) = delete("a copy would restore one affinity two times");
    CoreHold(CoreHold&&) = delete("a hold ends in the scope of the thread that pinned");
    CoreHold& operator=(CoreHold&&) = delete("a hold ends in the scope of the thread that pinned");

private:
    ::fixy::Option<::fixy::sched::HeldAffinity> prior_{};
};

// Calls fn with the calling thread on one core, and then gives the thread back
// its affinity (the cores of a run).  A thread that fn starts takes that core
// as its affinity and keeps it, so a thread that a library starts, such as the
// drain thread of a Vigil, runs on the core of its slot.  The result of fn is a
// prvalue, so an object that cannot move, such as a Vigil, is built in the
// place of the result:
//
//   Vigil vigil = bench::run_on_core(drain_core, [] { return Vigil{}; });
//
// No core calls fn with no pin.
template <class Fn>
[[nodiscard]] decltype(auto) run_on_core(::fixy::Option<::fixy::CpuIndex> core, Fn&& fn) {
    CoreHold const hold{core};
    return static_cast<Fn&&>(fn)();
}

// Calls fn with the calling thread on a set of cores, and then gives the
// thread back its affinity.  A thread that fn starts takes that set as its
// mask.  It stays on the core on which it starts, but a library that pins its
// threads inside the mask of their caller gives each thread its own core of
// the set.  The pipeline of a Vigil does so for its four stages (fixy/
// concurrent/StageCpus.h):
//
//   Vigil vigil = bench::run_on_cores(cores.from_slot(bench::ThreadSlot{1}),
//                                     [] { return mint_vigil(startup, Vigil::Config{}); });
//
// An empty set calls fn with no pin.
template <class Fn>
[[nodiscard]] decltype(auto) run_on_cores(::fixy::AffinityMask const& cores, Fn&& fn) {
    CoreHold const hold{cores};
    return static_cast<Fn&&>(fn)();
}

namespace detail {

// A value that a load makes on the setup core and that ends there too (the
// cores of a run).  The thread moves to the setup core for the load and for the
// end of the value, and it gets its affinity back after each.  With no setup
// core, both stay on the core of the thread.  The holder has no copy and no
// move, so the value ends one time.
template <class Held>
class HeldOnSetupCore final {
public:
    template <class Load>
        requires requires(Load const& load) {
            { load() } noexcept -> std::same_as<Held>;
        }
    [[gnu::noinline]] HeldOnSetupCore(::fixy::Option<::fixy::CpuIndex> setup, Load const& load) noexcept
        : setup_{setup},
          held_{::fixy::mint_box_built<Held>(::foundation::effects::testing::test().alloc,
                                             [setup, &load]() noexcept { return run_on_core(setup, load); })} {}

    // The value ends before the hold of the setup core, because the locals of the
    // body end in the reverse order.
    [[gnu::noinline]] ~HeldOnSetupCore() {
        CoreHold const hold{setup_};
        ::fixy::Box<Held> const ended{std::move(held_)};
    }

    HeldOnSetupCore(HeldOnSetupCore const&) = delete("the value ends one time, on the setup core");
    HeldOnSetupCore& operator=(HeldOnSetupCore const&) = delete("the value ends one time, on the setup core");

    // The value, for the life of the holder.
    [[nodiscard]] ::fixy::Ref<Held const> value() const& noexcept { return ::fixy::erase_brand(::fixy::to(*held_)); }
    void value() const&& = delete("a reference into a temporary holder dangles at the end of the full expression");

private:
    ::fixy::Option<::fixy::CpuIndex> setup_{};
    ::fixy::Box<Held> held_;
};

}  // namespace detail

// ── Pause check ────────────────────────────────────────────────
//
// loop bench reads the steal column of /proc/stat, which counts in ticks of
// 10 ms, so a pause of a few milliseconds reads as no steal.  The harness
// measures the time that the threads of a run lost, in nanoseconds, over the
// sampled loop of each Run.
//
// The thread CPU time of the kernel (CLOCK_THREAD_CPUTIME_ID) counts only the
// time in which the thread ran.  Under a hypervisor with a steal clock, the
// kernel leaves the stolen time out of it.  On the bench VM a busy loop of 2 s
// on cpu224 lost 0.25 to 3.3 ms between the wall time and the CPU time, while
// /proc/stat gave 0 ms of steal in 7 of 8 such loops.  So for the measuring
// thread, the wall time of the sampled loop minus its CPU time is its lost
// time: the steal of the hypervisor, the interrupts, and each wait on the run
// queue behind another thread of its core.
//
// A thread that sleeps, such as a thread that waits in a join, also loses the
// time of its sleep.  The harness reads the count of the voluntary switches of
// the measuring thread.  When it switched, its pause is its run delay alone:
// the time in which it waited on a run queue, from
// /proc/thread-self/schedstat.  The steal of its core is then not measured,
// and the report says so.
//
// The readings make no open and no listing between the clocks of the first
// reading and the clocks of the second (PauseFiles).  The measuring thread
// opens its status and its schedstat one time, and each reading reads the two
// files again from their start.  The first reading lists the other threads
// before its clocks, and the second reading lists them after its clocks.  The
// read-set tracer of `loop test-step` stops the caller of each open and of
// each listing until the launcher answers.  An open inside the window can
// give the measuring thread a voluntary switch that the body did not make,
// and an arrival for each thread of the process.  The check then judges the
// thread by its run delay, and the mean wait of its arrivals can fall below
// kWaitBoundNs.
//
// The order of the own reads: the first reading reads the files of the
// measuring thread after its clocks, and the second reads them before its
// clocks.  So each wait that the run delay of the thread counts ends inside
// the wall window, and it starts inside it too, because a thread that waits
// reads nothing.  The run delay and the CPU time of the thread then fit in
// its wall window.  With the files read outside the clock pair, a wait beside
// a read counted in the run delay and not in the window: under a load of
// twelve sleepers on its CPU, a run delay of 43863 us came out of a window of
// 29252 us.
//
// Each other thread of the process that lives at the start and at the end of
// the sampled loop gives its run delay from /proc/self/task/TID/schedstat.  A
// run delay shows two threads on one core.  A thread that starts and ends in
// the loop gives none.
//
// A run delay is a pause only when its mean wait for each arrival on a CPU is
// more than kWaitBoundNs.  A thread that shares its core with a thread that
// runs waits a slice of the scheduler at each arrival, hundreds of
// microseconds or more.  A thread that parks and wakes many times, such as a
// stage of a pipeline, can wait some microseconds at each wake, and the sum of
// many such waits says nothing about a lost core.  The arrivals are the third
// number of schedstat.  The check marked the start of the pipeline of a Vigil
// in a sampled loop: a stage waited 1.6 ms in 5 arrivals on the core of the
// pipeline thread, before it moved to its own core.
//
// A Run whose pause is more than its bound is not valid: its row prints the
// pause and not valid, and its JSON gives paused 1.  The bound of the lost time
// follows the timer tick of the CPU of the measuring thread
// (own_lost_bound_ns).  The kernel stops the tick of a nohz_full CPU, such as a
// core of the claim, and the bound there is kPauseBoundNs.  Each other CPU takes
// the tick, and a tick and the work that it starts take time from the thread.
// So the lost time grows with the loop, and the bound there is a share of the
// loop, 1 %.  The CPUs of a scale run of loop bench take the tick.  At 1000
// ticks in one second a thread lost 5 to 7 us in each ms there (the medians of
// seven programs), so kPauseBoundNs refused each loop of 200 ms.  The JSON gives
// the tick and the lost share, and a compare of two runs refuses two ticks, and
// two shares that differ by too much (assay.loop.bench_compare).
//
// The run delay of schedstat is a fact of the guest: the time that a thread
// waited on a run queue of the guest.  When the hypervisor runs other work on
// the host core of the vCPU of another thread, that thread waits on no queue
// of the guest, so its run delay does not grow.  So the check judges the other
// threads two more ways, at the two readings of each Run:
//   - An other thread that was in the state R at the first reading, and made
//     no voluntary switch in the loop, slept at no time in it: it spins.  Its
//     lost time is the growth of the wall clock beside its CPU clock minus the
//     growth of that CPU clock, which leaves out stolen time.  A loss over
//     spin_bound_ns() of its window, kPauseBoundNs or the share of the claim or
//     of the tick, makes the Run paused.  A thread that parks lost the time of its sleeps
//     too, so its loss tells nothing, and the JSON counts it apart.
//   - The steal column of /proc/stat for each core of the claim, the cores of
//     CRUCIBLE_BENCH_CORE_ORDER.  The JSON gives the sum of the ticks, and the
//     cores with a reading and with steal.  A tick is 10 ms, so a shorter
//     preemption of the core of a thread that parks stays as noise in the
//     tail of the report.
//   - The steal clock of the host for each core of the claim, in ns
//     (crucible/perf/StealClock.h), when it loaded.  It judges the steal of
//     the Run in place of the ticks (StealSource), because the guest adds to
//     the ticks of a core that idled the steal of the idle span at the first
//     tick of the next run.  A Run that no window judges is stolen when one
//     core lost more than kWindowLostBoundNs (Pause::has_steal).
// The reads of the ticks stand at the start and at the end of the sampled
// loop, beside the other reads of procfs of the check, and not at the ends of
// each window (the windows).  The steal clock reads no file, so it is also read
// at the ends of the windows of a Run whose threads can park.
//
// The run time of a thread is not the first number of its schedstat.  The
// kernel moves that number only at a tick or at a switch.  A thread that
// spins, read every 50 us for 100 ms, moved it in steps of about 1 ms, the
// tick, and its thread CPU clock in steps of 51 us.  On a nohz_full core,
// such as a core of the bench claim, the tick stops, so that number can be
// late by up to 1 s.  The thread CPU clock adds the current slice of the
// thread (task_sched_runtime of the kernel), so each reader of the run time
// of a thread reads that clock (ClockReader::read_of of fixy/os/Time.h).

// Whether the CPU of a thread takes the periodic timer tick, or nohz_full
// stopped it.
using ::fixy::topology::Tick;

// The bound of the pause check on a CPU with no tick: a Run in which a thread
// lost more time than this is not valid.  A clean isolated core of the bench VM
// loses less than 0.1 ms in 2 s, and a core whose host core runs other work
// loses 0.25 to 3.3 ms.
inline constexpr std::uint64_t kPauseBoundNs = 1000000;

// The share of its window that a thread can lose on a CPU with the tick, as a
// divisor: 100 is 1 %.
inline constexpr std::uint64_t kTickLostShareDivisor = 100;

// The bound of the lost time of the measuring thread over its window:
// kPauseBoundNs, or on a CPU with the tick the share of the window when that is
// larger.
[[nodiscard]] constexpr std::uint64_t own_lost_bound_ns(std::uint64_t window_ns, Tick tick) noexcept {
    if (tick == Tick::NohzFull) return kPauseBoundNs;
    const std::uint64_t share_ns = window_ns / kTickLostShareDivisor;
    return share_ns > kPauseBoundNs ? share_ns : kPauseBoundNs;
}

// The bound of the mean wait for each arrival of a run delay that is a pause:
// a wait longer than the wake of an idle vCPU, and shorter than a slice of the
// scheduler.
inline constexpr std::uint64_t kWaitBoundNs = 100000;

// The most time that a judged thread or core can lose in one window that
// stays clean (the judgment of each window).  An isolated core loses a few
// microseconds to an interrupt, and a host that runs other work on the host
// core takes milliseconds.  A Run that no window judges takes the same bound
// for the steal of each core of the claim by the steal clock, over its whole
// sampled loop (Pause::has_steal).
inline constexpr std::uint64_t kWindowLostBoundNs = 100000;

// The threads whose run delay one reading holds, at most.  The other threads
// of a larger process are not read.
inline constexpr std::size_t kPauseThreads = 64;

// A count of the voluntary switches of a thread, as its status gives it in a
// reading of the pause check.
enum class VoluntarySwitches : std::uint64_t {
};

// The state of a thread at a reading, from the line State of its status: on a
// CPU or ready for one, waiting, or not read.  Its four bytes fill the place
// after the thread id of a ThreadDelay.
enum class ThreadRunState : std::uint32_t {
    Unread = 0,
    Running = 1,
    Waiting = 2,
};

// The run delay of one thread at one reading, in nanoseconds, and the count of
// its arrivals on a CPU, from its schedstat.  cpu_ns is the time that the
// thread ran, from its thread CPU clock (ClockReader::read_of of
// fixy/os/Time.h), which leaves out stolen time.  wall_ns is the monotonic
// clock just after that read, so the two readings of a thread give its own
// wall window.  state is its state and switches the count of its voluntary
// switches, from its status.
struct ThreadDelay {
    ::fixy::process::ThreadId tid{};
    ThreadRunState state = ThreadRunState::Unread;
    std::uint64_t run_delay_ns = 0;
    std::uint64_t arrivals = 0;
    std::uint64_t cpu_ns = 0;
    std::uint64_t wall_ns = 0;
    VoluntarySwitches switches{};
};

// The share of the wall window of a spinning thread that it can lose before
// the check drops its report, as a divisor: 1000 is 0.1 %.  It is the share of
// steal by which the claim of utils/assay/loop/bench.py still admits a core
// (SHARE_OUT_PCT), so a long row on an admitted core is not dropped for a loss
// that the claim admits.  The self-test of that file reads this line and
// refuses a divisor that is not 100 / SHARE_OUT_PCT.
inline constexpr std::uint64_t kSpinLostShareDivisor = 1000;

// The bound of the loss of a spinning thread over its wall window:
// kPauseBoundNs, or the share of the window when that is larger: the claim
// share, or on a CPU with the tick the share of the tick.  A short window keeps
// the floor of 1 ms, above the jitter of the reads.
[[nodiscard]] constexpr std::uint64_t spin_bound_ns(std::uint64_t window_ns, Tick tick) noexcept {
    if (tick == Tick::Periodic) return own_lost_bound_ns(window_ns, tick);
    const std::uint64_t share_ns = window_ns / kSpinLostShareDivisor;
    return share_ns > kPauseBoundNs ? share_ns : kPauseBoundNs;
}

// True when a run delay over a window is a pause: more than kPauseBoundNs in
// all, with a mean wait for each arrival of more than kWaitBoundNs.  A delay
// with no arrival waited in one piece.
[[nodiscard]] constexpr bool is_run_delay_paused(ThreadDelay const& window) noexcept {
    return window.run_delay_ns > kPauseBoundNs && window.run_delay_ns > window.arrivals * kWaitBoundNs;
}

// How the pause of the measuring thread is judged: by its lost time, or, when
// it slept, by its run delay alone.
enum class PauseBasis : std::uint8_t {
    NotMeasured,
    LostTime,
    RunDelay,
};

// The cores of the claim whose steal one reading holds, at most.  The thread
// of slot k of a run takes the core k of the claim, and a scale run of loop
// bench takes most CPUs of its host.
inline constexpr std::size_t kStealCores = 256;

// The steal ticks of one core of the claim at one reading: the column steal
// of the line of the CPU in /proc/stat.
struct CoreSteal {
    std::uint32_t cpu = 0;
    std::uint32_t pad = 0;
    std::uint64_t ticks = 0;
};

// The steal clock of one core of the claim at one reading: the nanoseconds
// that the host gave the vCPU of the core to other work, from the steal_time
// record that a KVM host shares (crucible/perf/StealClock.h).  is_whole is
// false when the read of the core failed: the host wrote the record in each
// try, or the read failed as a whole.  A core with a read that is not whole
// has no known steal.
struct ClockSteal {
    std::uint32_t cpu = 0;
    bool is_whole = false;
    ::fixy::FixedArray<std::uint8_t, 3> pad_after_flag{};
    std::uint64_t ns = 0;
};

// The source of the steal of a Run (the pause check): the steal clock of the
// host in nanoseconds, the ticks of /proc/stat in 10 ms, or none for a Run
// whose claim names no core.  The clock judges when it loaded, because the
// guest adds to the ticks only at a tick or at the exit of an idle span.  So
// the ticks of a core that idled give the steal of the idle span to the first
// tick of the next run, and the clock does not.
enum class StealSource : std::uint8_t {
    None,
    Ticks,
    Clock,
};

// What the pause check reads at the start and at the end of a sampled loop:
// the clocks and the switches of the measuring thread, its run delay, the run
// delay of each thread of the process, and the steal ticks and the steal clock
// of each core of the claim.  basis is NotMeasured when a read of the measuring
// thread failed.  clock_steal is empty when the steal clock did not load.  tick
// is the tick of the CPU of the measuring thread.
struct PauseReading {
    PauseBasis basis = PauseBasis::NotMeasured;
    Tick tick = Tick::NohzFull;
    std::uint64_t wall_ns = 0;
    std::uint64_t cpu_ns = 0;
    VoluntarySwitches voluntary_switches{};
    ThreadDelay own{};
    ::fixy::FixedList<ThreadDelay, kPauseThreads> others{};
    ::fixy::FixedList<CoreSteal, kStealCores> steal{};
    ::fixy::FixedList<ClockSteal, kStealCores> clock_steal{};
};

// The steal of the cores of the claim that a test plants in place of the
// steal clock (Run::steal_for_test).  The plant gives `cores` cores, 0 to
// cores - 1, so a Run under ctest, whose claim names no core, has a claim.
// Each core loses stolen_ns in the window stolen_window, and the read of core
// 0 at the end of the window torn_window is not whole.  kNoPlantedWindow names
// no window.  A plant is a value and no borrow, so a frame body that captures a
// Run by reference still stores no borrow.
inline constexpr std::uint32_t kNoPlantedWindow = UINT32_MAX;
struct PlantedSteal {
    std::uint32_t cores = 1;
    std::uint32_t stolen_window = kNoPlantedWindow;
    std::uint64_t stolen_ns = 0;
    std::uint32_t torn_window = kNoPlantedWindow;
    std::uint32_t pad_after_window = 0;
};

// The counts of the voluntary switches that a test plants in the two readings
// of the pause check of a Run (Run::pause_switches_for_test).
struct PlantedSwitches {
    VoluntarySwitches before{};
    VoluntarySwitches after{};
};

// A wait that a test plants in each reading of the pause check of a Run,
// between the clock pair and the files of the measuring thread
// (Run::pause_gap_for_test).  At the gap, the reading spins until it has lost
// lost_ns of its wall time, its wall time minus its CPU time, or until
// kPlantedGapCapNs of wall time pass.  A thread of the test that spins on the
// CPU of the measuring thread takes that CPU from the reading, so the loss is
// a run delay of the measuring thread at a known place of the reading.  The
// plant is a value and no borrow, so a frame body that captures a Run by
// reference still stores no borrow.
struct PlantedGap {
    std::uint64_t lost_ns = 0;
};

// The most wall time of one planted wait: a plant that no thread contends
// ends after 1 s, and its reading lost less than the plant asks.
inline constexpr std::uint64_t kPlantedGapCapNs = 1000000000;

// The pause of one Run (the pause check).
struct Pause {
    PauseBasis basis = PauseBasis::NotMeasured;
    // The wall time of the window, and the time that the measuring thread
    // did not run in it.
    std::uint64_t wall_ns = 0;
    std::uint64_t lost_ns = 0;
    // The run delay of the measuring thread in the window, and its arrivals.
    ThreadDelay own{};
    // The run delay of the other thread that the check names: the longest
    // delay that is a pause, or else the longest delay.
    ThreadDelay other{};
    // The other threads that were on a CPU or ready for one at the first
    // reading and made no voluntary switch in the window, which spin, and the
    // rest, which park.  A spinning thread is judged by its lost time too: its
    // own wall window minus the time that it ran.  spin_lost_ns is the longest
    // such loss, and spin_paused_threads counts the spinning threads whose loss
    // passed spin_bound_ns() of their window.  A parking thread lost the time
    // of its sleeps too, so only the steal ticks judge its core.
    std::uint32_t spinning_threads = 0;
    std::uint32_t parked_threads = 0;
    std::uint64_t spin_lost_ns = 0;
    std::uint32_t spin_paused_threads = 0;
    std::uint32_t spin_pad = 0;
    // The cores of the claim with a steal reading at both ends, the cores of
    // them with steal in the window, and the sum of their steal ticks.  A
    // tick of /proc/stat is 10 ms (USER_HZ), so a smaller loss of a core of
    // another thread does not show here.
    std::uint32_t steal_cores = 0;
    std::uint32_t stolen_cores = 0;
    std::uint64_t steal_ticks = 0;
    // The steal of the cores of the claim by the steal clock: the cores whose
    // reads at both ends were whole, the cores of them with steal in the
    // window, the cores with a read that was not whole at either end, the sum
    // of the steal and its largest part on one core, in nanoseconds.
    // steal_source names the source that judges the steal of the Run.
    StealSource steal_source = StealSource::None;
    // The tick of the CPU of the measuring thread, which gives the bound of the
    // lost time.  The other threads take the bound of the same tick.
    Tick tick = Tick::NohzFull;
    ::fixy::FixedArray<std::uint8_t, 2> pad_after_tick{};
    std::uint32_t clock_cores = 0;
    std::uint32_t clock_stolen_cores = 0;
    std::uint32_t clock_unknown_cores = 0;
    std::uint64_t clock_steal_ns = 0;
    std::uint64_t clock_steal_max_ns = 0;

    // The pause of the measuring thread by its basis: its lost time, its run
    // delay when it slept, or zero when the check did not read.
    [[nodiscard]] constexpr std::uint64_t own_ns() const noexcept {
        switch (basis) {
            case PauseBasis::LostTime:
                return lost_ns;
            case PauseBasis::RunDelay:
                return own.run_delay_ns;
            case PauseBasis::NotMeasured:
                return 0;
            default:
                return 0;
        }
    }

    // The share of the window that the measuring thread lost, in parts of a
    // million, or zero when its lost time does not judge it.
    [[nodiscard]] constexpr std::uint64_t lost_share_ppm() const noexcept {
        if (basis != PauseBasis::LostTime || wall_ns == 0) return 0;
        double const share = static_cast<double>(lost_ns) / static_cast<double>(wall_ns);
        return ::fixy::saturating_narrow<std::uint64_t>(share * 1e6 + 0.5);
    }

    // True when the measuring thread lost more than the bound of its window
    // (own_lost_bound_ns), when a run delay of a thread of the Run is a pause,
    // or when a spinning thread lost more than the bound of its window
    // (spin_bound_ns).
    [[nodiscard]] constexpr bool is_over_bound() const noexcept {
        const bool is_own_paused = basis == PauseBasis::LostTime ? lost_ns > own_lost_bound_ns(wall_ns, tick)
                                 : basis == PauseBasis::RunDelay ? is_run_delay_paused(own)
                                                                 : false;
        return is_own_paused || is_run_delay_paused(other) || spin_paused_threads > 0;
    }

    // True when a core of the claim lost steal in the window, for a Run that
    // no window judges.  By the steal clock: a core lost more than
    // kWindowLostBoundNs, the bound of one clean window, or a core has no
    // known steal.  A quiet core reads 0, so a quiet Run passes, and the bound
    // does not grow with the length of the Run.  By the ticks: a core lost a
    // tick.
    [[nodiscard]] constexpr bool has_steal() const noexcept {
        if (steal_source == StealSource::Clock) {
            return clock_steal_max_ns > kWindowLostBoundNs || clock_unknown_cores > 0;
        }
        return steal_ticks > 0;
    }
};

namespace side {

// The roles of the two readings of a pause.
struct ReadingBefore final {};
struct ReadingAfter final {};

}  // namespace side

// The clocks of the measuring thread at one end of a window of the sampled
// loop, in nanoseconds (the windows).  is_read is false when a clock did not
// read.
struct WindowClock {
    std::uint64_t wall_ns = 0;
    std::uint64_t cpu_ns = 0;
    bool is_read = false;
    ::fixy::FixedArray<std::uint8_t, 7> pad_after_flag{};
};

namespace detail {

// The value of the first line of text that starts with key: the characters
// after the colon of the line, with no blank at either end, or no character.
// Complexity: linear in the text.
[[nodiscard]] inline ::fixy::TextView value_of_line(::fixy::TextView text, ::fixy::TextView key) noexcept {
    namespace topology = crucible::warden::detail;
    ::fixy::TextView rest = text;
    while (rest.size() != 0) {
        std::size_t const end = ::fixy::find(rest, '\n').value_or(rest.size());
        ::fixy::TextView const line = topology::text_prefix(rest, end);
        rest = topology::text_suffix(rest, end + 1);
        if (!::fixy::starts_with(line, key)) continue;
        std::size_t const colon = ::fixy::find(line, ':').value_or(line.size());
        return topology::trim_blanks(topology::text_suffix(line, colon + 1));
    }
    return ::fixy::TextView{};
}

// The first line of a small file of procfs or sysfs, or no character when the
// file does not read.  The text lives in the FixedText of the caller.
template <std::size_t Capacity>
[[nodiscard]] ::fixy::TextView read_first_line(::foundation::os::AbsoluteCText path,
                                               ::fixy::FixedText<Capacity>& text) noexcept {
    if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, path, text)
            .is_err())
        return ::fixy::TextView{};
    ::fixy::TextView const all = text.view();
    return crucible::warden::detail::text_prefix(all, ::fixy::find(all, '\n').value_or(all.size()));
}

// The difference of two counters that never go down, or zero when the later
// one is lower, as for a counter of a thread that the kernel reset.
[[nodiscard]] constexpr std::uint64_t grown(::fixy::Side<side::ReadingBefore, std::uint64_t> before,
                                            ::fixy::Side<side::ReadingAfter, std::uint64_t> after) noexcept {
    return after.value() > before.value() ? after.value() - before.value() : 0;
}

// The run delay of one thread over a window: the growth of its delay and of
// its arrivals between two readings.
[[nodiscard]] constexpr ThreadDelay delay_between(::fixy::Side<side::ReadingBefore, ThreadDelay> const& before,
                                                  ::fixy::Side<side::ReadingAfter, ThreadDelay> const& after) noexcept {
    const auto delta = [](std::uint64_t first, std::uint64_t last) noexcept {
        return grown(::fixy::side_as<side::ReadingBefore>(first), ::fixy::side_as<side::ReadingAfter>(last));
    };
    return ThreadDelay{.tid = after.value().tid,
                       .run_delay_ns = delta(before.value().run_delay_ns, after.value().run_delay_ns),
                       .arrivals = delta(before.value().arrivals, after.value().arrivals),
                       .cpu_ns = delta(before.value().cpu_ns, after.value().cpu_ns),
                       .wall_ns = delta(before.value().wall_ns, after.value().wall_ns),
                       .switches = VoluntarySwitches{delta(static_cast<std::uint64_t>(before.value().switches),
                                                           static_cast<std::uint64_t>(after.value().switches))}};
}

// The steal of the cores of the claim between two readings (the pause check):
// the cores that both readings hold, the cores of them whose steal grew, and
// the sum of the growth in ticks, into pause.  Complexity: O(n * m) in the
// cores of the two readings.
constexpr void count_steal(::fixy::View<CoreSteal const> before, ::fixy::View<CoreSteal const> after,
                           Pause& pause) noexcept {
    for (CoreSteal const& late : after) {
        for (CoreSteal const& early : before) {
            if (early.cpu != late.cpu) continue;
            const std::uint64_t ticks = grown(::fixy::side_as<side::ReadingBefore>(early.ticks),
                                              ::fixy::side_as<side::ReadingAfter>(late.ticks));
            pause.steal_cores += 1;
            pause.stolen_cores += ticks > 0 ? 1U : 0U;
            pause.steal_ticks += ticks;
        }
    }
}

// The steal of the cores of the claim by the steal clock between two readings
// (the pause check), into pause: the cores that both readings hold with a read
// that is whole at both ends, their steal, its largest part on one core, and
// the cores whose read was not whole at either end.  The source of the steal
// is the clock when either reading holds the clock, then the ticks when a core
// has ticks at both ends, and else none.  Complexity: O(n * m) in the cores of
// the two readings.
constexpr void count_clock_steal(::fixy::View<ClockSteal const> before, ::fixy::View<ClockSteal const> after,
                                 Pause& pause) noexcept {
    pause.steal_source = before.size() > 0 || after.size() > 0 ? StealSource::Clock
                       : pause.steal_cores > 0                 ? StealSource::Ticks
                                                               : StealSource::None;
    for (ClockSteal const& late : after) {
        bool is_found = false;
        for (ClockSteal const& early : before) {
            if (early.cpu != late.cpu) continue;
            is_found = true;
            if (!early.is_whole || !late.is_whole) {
                pause.clock_unknown_cores += 1;
                continue;
            }
            const std::uint64_t ns =
                grown(::fixy::side_as<side::ReadingBefore>(early.ns), ::fixy::side_as<side::ReadingAfter>(late.ns));
            pause.clock_cores += 1;
            pause.clock_stolen_cores += ns > 0 ? 1U : 0U;
            pause.clock_steal_ns = ::fixy::saturating_add(pause.clock_steal_ns, ns);
            pause.clock_steal_max_ns = ns > pause.clock_steal_max_ns ? ns : pause.clock_steal_max_ns;
        }
        if (!is_found) pause.clock_unknown_cores += 1;
    }
}

// True when a thread spun between two readings: it was on a CPU or ready for
// one at the first reading and made no voluntary switch until the second, so
// it slept at no time in the window (the pause check).
[[nodiscard]] constexpr bool has_spun_between(ThreadDelay const& early, ThreadDelay const& late) noexcept {
    const std::uint64_t switches =
        grown(::fixy::side_as<side::ReadingBefore>(static_cast<std::uint64_t>(early.switches)),
              ::fixy::side_as<side::ReadingAfter>(static_cast<std::uint64_t>(late.switches)));
    return early.state == ThreadRunState::Running && late.state != ThreadRunState::Unread && switches == 0;
}

// The pause between two readings of one thread (the pause check).  The
// measuring thread is judged by its run delay when it made a voluntary switch,
// and else by its lost time.  The other threads that both readings hold give
// the longest run delay that is a pause, or else the longest run delay.  An
// other thread in the state R at the first reading with no voluntary switch
// spins, and its lost time is its own wall window minus the time that it ran.
// The wall clock of each thread stands beside the read of its CPU clock, so
// the order of the reads of the threads and of the measuring thread changes
// no loss.  A loss over spin_bound_ns() of the window of the thread makes the
// window paused.  The steal of the cores of the claim comes from count_steal()
// and count_clock_steal(), also when a reading of the measuring thread failed.
// Complexity: O(n * m) in the threads of the two readings, at most
// kPauseThreads each, and in their cores, at most kStealCores each.
[[nodiscard]] constexpr Pause pause_between(::fixy::Side<side::ReadingBefore, PauseReading> const& before_side,
                                            ::fixy::Side<side::ReadingAfter, PauseReading> const& after_side) noexcept {
    PauseReading const& before = before_side.value();
    PauseReading const& after = after_side.value();
    Pause pause{};
    count_steal(before.steal.view(), after.steal.view(), pause);
    count_clock_steal(before.clock_steal.view(), after.clock_steal.view(), pause);
    pause.tick = before.tick;
    if (before.basis == PauseBasis::NotMeasured || after.basis == PauseBasis::NotMeasured) return pause;
    pause.wall_ns =
        grown(::fixy::side_as<side::ReadingBefore>(before.wall_ns), ::fixy::side_as<side::ReadingAfter>(after.wall_ns));
    const std::uint64_t cpu_ns =
        grown(::fixy::side_as<side::ReadingBefore>(before.cpu_ns), ::fixy::side_as<side::ReadingAfter>(after.cpu_ns));
    pause.lost_ns = pause.wall_ns > cpu_ns ? pause.wall_ns - cpu_ns : 0;
    pause.own =
        delay_between(::fixy::side_as<side::ReadingBefore>(before.own), ::fixy::side_as<side::ReadingAfter>(after.own));
    pause.basis = after.voluntary_switches > before.voluntary_switches ? PauseBasis::RunDelay : PauseBasis::LostTime;
    for (ThreadDelay const& late : after.others) {
        if (late.tid == after.own.tid) continue;
        for (ThreadDelay const& early : before.others) {
            if (early.tid != late.tid) continue;
            const ThreadDelay window =
                delay_between(::fixy::side_as<side::ReadingBefore>(early), ::fixy::side_as<side::ReadingAfter>(late));
            const bool is_paused = is_run_delay_paused(window);
            const bool was_paused = is_run_delay_paused(pause.other);
            const bool is_longer = window.run_delay_ns > pause.other.run_delay_ns;
            if ((is_paused && (!was_paused || is_longer)) || (!was_paused && is_longer)) pause.other = window;
            if (!has_spun_between(early, late)) {
                pause.parked_threads += 1;
                continue;
            }
            pause.spinning_threads += 1;
            const std::uint64_t lost_ns = window.wall_ns > window.cpu_ns ? window.wall_ns - window.cpu_ns : 0;
            if (lost_ns > pause.spin_lost_ns) pause.spin_lost_ns = lost_ns;
            pause.spin_paused_threads += lost_ns > spin_bound_ns(window.wall_ns, pause.tick) ? 1U : 0U;
        }
    }
    return pause;
}

// A reading with the count of voluntary switches that a test plants in place
// of the count of the status (Run::pause_switches_for_test).  The clocks and
// the run delays stay as the host gave them.  A reading that did not read
// stays NotMeasured, so a plant cannot make a failed read look measured.
template <class Role>
[[nodiscard]] constexpr ::fixy::Side<Role, PauseReading>
with_planted_switches(::fixy::Side<Role, PauseReading> const& reading_side, VoluntarySwitches planted) noexcept {
    PauseReading reading = reading_side.value();
    if (reading.basis != PauseBasis::NotMeasured) reading.voluntary_switches = planted;
    return ::fixy::side_as<Role>(std::move(reading));
}

// The first decimal number of a text, after the blanks that lead it, or none.
[[nodiscard]] inline ::fixy::Option<std::uint64_t> leading_number(::fixy::TextView text) noexcept {
    namespace topology = crucible::warden::detail;
    ::fixy::TextView const trimmed = topology::trim_blanks(text);
    std::size_t digits = 0;
    for (char const character : trimmed) {
        if (character < '0' || character > '9') break;
        ++digits;
    }
    if (digits == 0) return ::fixy::none;
    return ::fixy::parse<std::uint64_t>(topology::text_prefix(trimmed, digits))
        .match([](std::uint64_t value) noexcept -> ::fixy::Option<std::uint64_t> { return ::fixy::some(value); },
               [](::fixy::ParseError) noexcept -> ::fixy::Option<std::uint64_t> { return ::fixy::none; });
}

// The run delay and the arrivals of the text of a schedstat file of procfs,
// which holds the run time, the run delay in nanoseconds and the arrivals on a
// CPU, or none when the text holds no such numbers.  The thread id of the
// result is zero.  The run time is not read: the kernel moves it only at a
// tick or at a switch (the pause check).
[[nodiscard]] inline ::fixy::Option<ThreadDelay> schedstat_of_text(::fixy::TextView all) noexcept {
    namespace topology = crucible::warden::detail;
    ::fixy::TextView const delay_text = topology::text_suffix(all, ::fixy::find(all, ' ').value_or(all.size()) + 1);
    ::fixy::TextView const arrivals_text =
        topology::text_suffix(delay_text, ::fixy::find(delay_text, ' ').value_or(delay_text.size()) + 1);
    ::fixy::Option<std::uint64_t> delay = leading_number(delay_text);
    ::fixy::Option<std::uint64_t> arrivals = leading_number(arrivals_text);
    if (delay.is_none() || arrivals.is_none()) return ::fixy::none;
    return ::fixy::some(
        ThreadDelay{.run_delay_ns = std::move(delay).value_or(0), .arrivals = std::move(arrivals).value_or(0)});
}

// The steal column of the line of a CPU in the text of /proc/stat: the eighth
// number after the name of the CPU, or none when the text holds no such line
// or number.  The line of each CPU starts with its name, such as "cpu224 ",
// and the line of all CPUs is "cpu " with no number, which no CPU matches.
// The search ends at a line with no line end, which a cut read gives.
// Complexity: linear in the text.
[[nodiscard]] inline ::fixy::Option<std::uint64_t> steal_ticks_of_stat(::fixy::TextView all,
                                                                       std::uint32_t cpu) noexcept {
    namespace topology = crucible::warden::detail;
    constexpr std::size_t kStealColumn = 8;
    constexpr std::size_t kPrefix = 3;
    ::fixy::TextView rest = all;
    while (rest.size() != 0) {
        std::size_t const end = ::fixy::find(rest, '\n').value_or(rest.size());
        // A line with no end is the last line of a read that filled its buffer,
        // and its last number can be cut.
        if (end == rest.size()) return ::fixy::none;
        ::fixy::TextView line = topology::text_prefix(rest, end);
        rest = topology::text_suffix(rest, end + 1);
        if (!::fixy::starts_with(line, ::fixy::TextView{"cpu"})) continue;
        ::fixy::TextView const named = topology::text_suffix(line, kPrefix);
        std::size_t const blank = ::fixy::find(named, ' ').value_or(named.size());
        if (blank == 0 || blank == named.size()) continue;
        ::fixy::Option<std::uint64_t> number = leading_number(topology::text_prefix(named, blank));
        if (number.is_none() || std::move(number).value_or(0) != std::uint64_t{cpu}) continue;
        for (std::size_t column = 0; column < kStealColumn; ++column) {
            line = topology::text_suffix(line, ::fixy::find(line, ' ').value_or(line.size()) + 1);
        }
        return leading_number(line);
    }
    return ::fixy::none;
}

// The run delay and the arrivals of the schedstat file of procfs at path, or
// none when the file does not read.  The thread id of the result is zero.
[[nodiscard]] inline ::fixy::Option<ThreadDelay> read_schedstat(::foundation::os::AbsoluteCText path) noexcept {
    ::fixy::FixedText<128> text{};
    if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, path, text)
            .is_err())
        return ::fixy::none;
    return schedstat_of_text(text.view());
}

// The private memory of the process by its memory node, in pages of 4 KiB: the
// pages on the node of the measuring thread, and the pages on each other node.
struct NodePages {
    std::uint64_t near = 0;
    std::uint64_t far = 0;
};

// The bytes of /proc/self/numa_maps that the harness reads, at most.
inline constexpr std::size_t kNumaMapsBytes = std::size_t{1} << 18;

// The pages of the text of a numa_maps file of procfs, or none for a text whose
// last line is cut.  Each line names one range of the process with words such as
// "N1=6 kernelpagesize_kB=4", which are six pages of 4 KiB on node 1.  Only a
// range with a word "anon=" and no word "file=" counts.  The pages of a file are
// in the cache of the host, so another program can have put them there.  The page
// of the clock of the vDSO belongs to the kernel, and its range has no word
// "anon=".  No policy of this process moves these pages.  Complexity: linear in
// the text.
[[nodiscard]] inline ::fixy::Option<NodePages> node_pages_of_text(::fixy::TextView maps,
                                                                  std::uint64_t near_node) noexcept {
    namespace topology = crucible::warden::detail;
    constexpr std::uint64_t kCountedKib = 4;
    NodePages pages{};
    ::fixy::TextView rest = maps;
    while (rest.size() != 0) {
        std::size_t const end = ::fixy::find(rest, '\n').value_or(rest.size());
        if (end == rest.size()) return ::fixy::none;
        ::fixy::TextView line = topology::text_prefix(rest, end);
        rest = topology::text_suffix(rest, end + 1);
        NodePages range{};
        std::uint64_t page_kib = kCountedKib;
        bool is_file = false;
        bool has_private_page = false;
        while (line.size() != 0) {
            std::size_t const blank = ::fixy::find(line, ' ').value_or(line.size());
            ::fixy::TextView const word = topology::text_prefix(line, blank);
            line = topology::text_suffix(line, blank + 1);
            is_file = is_file || ::fixy::starts_with(word, ::fixy::TextView{"file="});
            has_private_page = has_private_page || ::fixy::starts_with(word, ::fixy::TextView{"anon="});
            std::size_t const equals = ::fixy::find(word, '=').value_or(word.size());
            std::uint64_t const value = leading_number(topology::text_suffix(word, equals + 1)).value_or(0);
            if (::fixy::starts_with(word, ::fixy::TextView{"kernelpagesize_kB="})) page_kib = value;
            if (!::fixy::starts_with(word, ::fixy::TextView{"N"})) continue;
            for (std::uint64_t const node : leading_number(topology::text_suffix(word, 1))) {
                if (node == near_node) {
                    range.near = ::fixy::saturating_add(range.near, value);
                } else {
                    range.far = ::fixy::saturating_add(range.far, value);
                }
            }
        }
        if (is_file || !has_private_page) continue;
        pages.near = ::fixy::saturating_add(pages.near, ::fixy::saturating_mul(range.near, page_kib) / kCountedKib);
        pages.far = ::fixy::saturating_add(pages.far, ::fixy::saturating_mul(range.far, page_kib) / kCountedKib);
    }
    return ::fixy::some(pages);
}

// The pages of this process, or none when the kernel has no memory nodes or its
// text is longer than kNumaMapsBytes.  The kernel walks each page of the process
// for this text, so a bench reads it one time, after its last row.
[[nodiscard, gnu::noinline, gnu::cold]] inline ::fixy::Option<NodePages> read_node_pages() noexcept {
    ::fixy::FixedText<kNumaMapsBytes> text{};
    if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block,
                                    "/proc/self/numa_maps", text)
            .is_err())
        return ::fixy::none;
    return ::foundation::os::current_node().match(
        [&text](::foundation::os::NumaNodeId node) noexcept {
            return node_pages_of_text(text.view(), std::uint64_t{node.raw()});
        },
        [](::foundation::os::Errno) noexcept -> ::fixy::Option<NodePages> { return ::fixy::none; });
}

// The frequency in Hz of the text of a scaling_cur_freq file of sysfs, which
// holds kHz: the first decimal number after the blanks that lead it, times
// 1000, or 0 for a text that starts with no digit.
[[nodiscard]] inline std::uint64_t freq_hz_of_text(::fixy::TextView text) noexcept {
    constexpr std::uint64_t kHzPerKhz = 1000;
    return ::fixy::saturating_mul(leading_number(text).value_or(0), kHzPerKhz);
}

// The frequency of a CPU in Hz: scaling_cur_freq of its cpufreq directory in
// sysfs, or 0 when the CPU is none or the file does not read.  Complexity: one
// read of sysfs.
[[nodiscard]] inline std::uint64_t read_cpu_freq_hz(::fixy::Option<::fixy::CpuIndex> cpu) noexcept {
    CRUCIBLE_LET_ELSE(held, std::move(cpu), 0);
    ::foundation::os::AbsolutePathText<96> path{"/sys/devices/system/cpu/cpu"};
    const bool is_built = path.append_decimal(std::uint64_t{held.raw()}).is_ok()
                       && path.append(::fixy::TextView{"/cpufreq/scaling_cur_freq"}).is_ok();
    ::fixy::FixedText<32> text{};
    if (!is_built
        || ::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, path.c_text(),
                                       text)
               .is_err())
        return 0;
    return freq_hz_of_text(text.view());
}

// The state of the text of a status file of procfs: Running for the state R,
// Waiting for each other state, and Unread for a text with no line State.
[[nodiscard]] inline ThreadRunState run_state_of_status(::fixy::TextView text) noexcept {
    ::fixy::TextView const state = value_of_line(text, "State");
    if (state.size() == 0) return ThreadRunState::Unread;
    return ::fixy::starts_with(state, ::fixy::TextView{"R"}) ? ThreadRunState::Running : ThreadRunState::Waiting;
}

// The voluntary switches and the state of the status file of procfs at path,
// into delay.  A file that does not read, or that holds no count of switches,
// leaves the state Unread.
inline void read_thread_status(::foundation::os::AbsoluteCText path, ThreadDelay& delay) noexcept {
    ::fixy::FixedText<4096> text{};
    if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, path, text)
            .is_err())
        return;
    ::fixy::Option<std::uint64_t> switches = leading_number(value_of_line(text.view(), "voluntary_ctxt_switches"));
    if (switches.is_none()) return;
    delay.switches = VoluntarySwitches{std::move(switches).value_or(0)};
    delay.state = run_state_of_status(text.view());
}

// The run delay, the CPU time with the wall time beside it, the voluntary
// switches and the state of each thread of the process, at most kPauseThreads
// of them.  A thread whose status or clocks do not read counts as a thread
// that parks, so the check never judges it by a loss that it cannot tell from
// a sleep.  Complexity: one listing of /proc/self/task, two reads and two
// reads of a clock for each thread.
inline void read_thread_delays(::fixy::FixedList<ThreadDelay, kPauseThreads>& delays) noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const auto clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(startup);
    const auto wall = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(startup);
    static_cast<void>(::foundation::os::for_each_entry(
        ::bench::detail::file_reads.io, ::bench::detail::file_reads.block, ::bench::detail::file_reads.nondet,
        "/proc/self/task", [&delays, &clock, &wall](::foundation::os::DirectoryEntry const& entry) noexcept {
            ::fixy::CText const name = entry.name().c_text();
            ::fixy::Option<std::uint64_t> tid = leading_number(name.view());
            ::foundation::os::AbsolutePathText<64> path{"/proc/self/task/"};
            ::foundation::os::AbsolutePathText<64> status{"/proc/self/task/"};
            const bool is_built = path.append(name).is_ok() && path.append(::fixy::CText{"/schedstat"}).is_ok()
                               && status.append(name).is_ok() && status.append(::fixy::CText{"/status"}).is_ok();
            if (tid.is_none() || !is_built) return ::foundation::os::Visit::proceed;
            ::fixy::Option<ThreadDelay> found = read_schedstat(path.c_text());
            if (found.is_none()) return ::foundation::os::Visit::proceed;
            ThreadDelay delay = std::move(found).value_or(ThreadDelay{});
            delay.tid =
                ::fixy::process::ThreadId{::fixy::narrow<std::uint32_t>(std::move(tid).value_or(0)).value_or(0)};
            read_thread_status(status.c_text(), delay);
            auto cpu_read = clock.read_of(::bench::detail::file_reads.nondet, delay.tid);
            auto wall_read = wall.read(::bench::detail::file_reads.nondet);
            if (cpu_read.is_err() || wall_read.is_err()) {
                delay.state = ThreadRunState::Unread;
            } else {
                delay.cpu_ns = std::move(cpu_read).expect("the test above found the reading").peek();
                delay.wall_ns = std::move(wall_read).expect("the test above found the reading").peek();
            }
            return delays.append(delay).is_ok() ? ::foundation::os::Visit::proceed : ::foundation::os::Visit::stop;
        }));
}

// Reads the two clocks of the calling thread for the check of a window (the
// windows): two reads of a clock and no read of procfs, so the check makes no
// call that can sleep inside the sampled loop.  A clock that does not read
// gives a reading that is not read.
[[nodiscard, gnu::noinline]] inline WindowClock read_window_clock() noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::foundation::effects::cap::Nondet nondet = ::foundation::effects::testing::test().nondet;
    const auto wall = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(startup);
    const auto cpu = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(startup);
    auto cpu_read = cpu.read(nondet);
    auto wall_read = wall.read(nondet);
    if (cpu_read.is_err() || wall_read.is_err()) return WindowClock{};
    return WindowClock{.wall_ns = std::move(wall_read).expect("the test above found the reading").peek(),
                       .cpu_ns = std::move(cpu_read).expect("the test above found the reading").peek(),
                       .is_read = true};
}

// One other thread of the process that the windows watch (the judgment of
// each window): its id, and the clocks of its last reading.  is_read is false
// after a read that failed, such as the read of a thread that ended.
struct WatchedThread {
    ::fixy::process::ThreadId tid{};
    std::uint32_t pad_after_tid = 0;
    std::uint64_t cpu_ns = 0;
    std::uint64_t wall_ns = 0;
    bool is_read = false;
    ::fixy::FixedArray<std::uint8_t, 7> pad_after_flag{};
};

// The other threads of the first reading of the pause check that a window
// watches: each one in the state R, which can spin, and not the measuring
// thread (the judgment of each window).  Each keeps the clocks of that
// reading.  Complexity: linear in the threads of the reading.
inline void watch_running_threads(PauseReading const& first,
                                  ::fixy::FixedList<WatchedThread, kPauseThreads>& watched) noexcept {
    for (ThreadDelay const& other : first.others) {
        if (other.tid == first.own.tid || other.state != ThreadRunState::Running) continue;
        static_cast<void>(watched.append(
            WatchedThread{.tid = other.tid, .cpu_ns = other.cpu_ns, .wall_ns = other.wall_ns, .is_read = true}));
    }
}

// The places in the list of the watched threads of each thread that spun over
// the whole sampled loop: it is in the two readings of the pause check, and it
// spun between them (has_spun_between, the judgment of each window).
// Complexity: O(n * m) in the watched threads and the threads of the readings.
inline void spun_watched(PauseReading const& before, PauseReading const& after,
                         ::fixy::View<WatchedThread const> watched,
                         ::fixy::FixedList<std::size_t, kPauseThreads>& spun) noexcept {
    std::size_t place = 0;
    for (WatchedThread const& thread : watched) {
        bool has_spun = false;
        for (ThreadDelay const& early : before.others) {
            if (early.tid != thread.tid) continue;
            for (ThreadDelay const& late : after.others) {
                if (late.tid == thread.tid && has_spun_between(early, late)) has_spun = true;
            }
        }
        if (has_spun) static_cast<void>(spun.append(place));
        ++place;
    }
}

// Reads the CPU clock of a watched thread and the monotonic clock beside it,
// keeps the two readings, and gives the time that the thread lost since its
// last reading: the growth of the wall time minus the growth of its CPU time
// (the judgment of each window).  A read that fails gives the most time, so
// no window that holds it is clean.  One read of a clock of another thread is
// a system call that does not sleep, and no file of procfs.
[[nodiscard, gnu::noinline]] inline std::uint64_t read_watched(WatchedThread& thread) noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::foundation::effects::cap::Nondet nondet = ::foundation::effects::testing::test().nondet;
    const auto cpu = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(startup);
    const auto wall = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(startup);
    auto cpu_read = cpu.read_of(nondet, thread.tid);
    auto wall_read = wall.read(nondet);
    if (!thread.is_read || cpu_read.is_err() || wall_read.is_err()) {
        thread.is_read = false;
        return UINT64_MAX;
    }
    std::uint64_t const cpu_ns = std::move(cpu_read).expect("the test above found the reading").peek();
    std::uint64_t const wall_ns = std::move(wall_read).expect("the test above found the reading").peek();
    std::uint64_t const wall_grown =
        grown(::fixy::side_as<side::ReadingBefore>(thread.wall_ns), ::fixy::side_as<side::ReadingAfter>(wall_ns));
    std::uint64_t const cpu_grown =
        grown(::fixy::side_as<side::ReadingBefore>(thread.cpu_ns), ::fixy::side_as<side::ReadingAfter>(cpu_ns));
    thread.cpu_ns = cpu_ns;
    thread.wall_ns = wall_ns;
    return wall_grown > cpu_grown ? wall_grown - cpu_grown : 0;
}

// A file of procfs that the measuring thread holds open for the readings of
// the pause check.
using ProcFile = ::fixy::fs::FileOf<::fixy::fs::read_only>;

// The two files of procfs of the measuring thread that each reading of the
// pause check reads (the pause check): its status, with the count of its
// voluntary switches, and its schedstat, with its run delay and its arrivals.
// The thread opens them one time before the first reading, and each reading
// reads them again from their start.  A file that did not open is an empty
// handle, and a reading of it is not measured.  stat is /proc/stat, which
// each reading reads for the steal of the cores of the claim: the cores of
// CRUCIBLE_BENCH_CORE_ORDER, which loop bench sets.  A run with no such
// variable, as under ctest, reads no steal.  gap is the wait that a test
// plants in each reading, or none.  steal_plant is the steal that a test plants
// in place of the steal clock, or none.  tick is the tick of the CPUs of the
// measuring thread.
struct PauseFiles {
    ProcFile status{};
    ProcFile schedstat{};
    ProcFile stat{};
    CoreOrder cores{};
    Tick tick = Tick::NohzFull;
    ::fixy::Option<PlantedGap> gap{};
    ::fixy::Option<PlantedSteal> steal_plant{};
};

// Opens the file of procfs at the absolute path for a read, beneath the proc
// root of roots, or gives an empty handle when no root of roots holds the
// path or the open fails.  A link such as /proc/thread-self resolves beneath
// the root, so the file opens through the link.
[[nodiscard]] inline ProcFile open_proc_file(::foundation::os::RootSetRef const& roots,
                                             ::fixy::AbsolutePath const& path) noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    using Minted = ::fixy::Result<::fixy::Linear<ProcFile>, ::foundation::os::Errno>;
    using Rooted = ::fixy::fs::RootedPath<::fixy::fs::read_root_rights>;
    return ::fixy::fs::locate<::fixy::fs::read_root_rights>(roots, path)
        .match(
            [&startup](Rooted rooted) noexcept -> Minted {
                return ::fixy::fs::mint_file_at<::fixy::fs::read_only>(startup, rooted);
            },
            [](::foundation::os::RootRefusal refusal) noexcept -> Minted {
                return ::fixy::err(::foundation::os::error_of(refusal));
            })
        .match([](::fixy::Linear<ProcFile> opened) noexcept -> ProcFile { return std::move(opened).consume(); },
               [](::foundation::os::Errno) noexcept -> ProcFile { return ProcFile{}; });
}

// The tick of the CPUs of the calling thread: stopped when nohz_full holds each
// CPU of its affinity, and else periodic, because the thread can run on a CPU
// that takes the tick.  Complexity: one read of the affinity, and the map of the
// topology of the host.
[[nodiscard]] inline Tick tick_of_calling_thread() noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::fixy::AffinityMask allowed = cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
    return ::fixy::AffinityLattice::leq(allowed, (*harness_topology()).nohz_full_cpus()) ? Tick::NohzFull
                                                                                         : Tick::Periodic;
}

// Opens the status and the schedstat of the calling thread for the readings
// of the pause check, and reads the tick of its CPUs.  The calling thread is the
// measuring thread, because /proc/thread-self names the thread that opens it.
// The files open beneath the proc root of a set of the host roots, which ends
// with the opens.
[[nodiscard, gnu::noinline]] inline PauseFiles open_pause_files() noexcept {
    ::foundation::os::RootSet const roots =
        ::fixy::fs::mint_root_set(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, ::fixy::fs::RootPlan{});
    return PauseFiles{.status = open_proc_file(roots.ref(), ::fixy::absolute_path("/proc/thread-self/status")),
                      .schedstat = open_proc_file(roots.ref(), ::fixy::absolute_path("/proc/thread-self/schedstat")),
                      .stat = open_proc_file(roots.ref(), ::fixy::absolute_path("/proc/stat")),
                      .cores = read_core_order(),
                      .tick = tick_of_calling_thread()};
}

// Reads a file of procfs that the caller holds open again, from its start,
// into text.  procfs makes the text at each read, so the text holds the
// values of the time of the read.  The read is no open, so the read-set
// tracer of `loop test-step` does not stop it.  A failed read leaves no
// character in text.  Complexity: linear in the size of the file.
template <std::size_t Capacity>
[[nodiscard]] ::fixy::Result<::fixy::Unit, ::foundation::os::Errno>
read_proc_file_again(ProcFile const& file, ::fixy::FixedText<Capacity>& text) noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    text = ::fixy::FixedText<Capacity>{};
    auto [bytes_read, bytes] = ::fixy::build_fixed_array<std::byte, Capacity>([&startup, &file](auto run) noexcept {
        return ::fixy::fs::read_full_at(startup, file.ref(), std::move(run), ::fixy::fs::FileOffset{0});
    });
    CRUCIBLE_TRY(count, std::move(bytes_read));
    for (std::byte const byte : bytes.view().window(0, count).expect("a read gives at most the size of its buffer")) {
        if (text.append(::fixy::bit_cast<char>(byte)).is_err()) return ::fixy::err(::foundation::os::Errno::efbig);
    }
    return ::fixy::Unit{};
}

// The bytes of /proc/stat that a reading of the steal holds.  The lines of the
// CPUs come first in the file, about 80 bytes each, so this holds the lines of
// about 400 CPUs.  The lines of the interrupts after them can be cut, and the
// reading does not need them.
inline constexpr std::size_t kStatBytes = 32 * 1024;

// The steal ticks of each core of the claim, at most kStealCores of them, from
// the first kStatBytes of /proc/stat, into steal (the pause check).  A file
// that does not read, and a core whose line is cut or absent, give no entry,
// so the check counts no steal for that core, and the count of the cores with
// a reading tells so.  Complexity: linear in the text, times the cores of the
// claim.
inline void read_core_steals(PauseFiles const& files, ::fixy::FixedList<CoreSteal, kStealCores>& steal) noexcept {
    if (files.cores.size() == 0) return;
    ::fixy::FixedText<kStatBytes> text{};
    if (read_proc_file_again(files.stat, text).is_err()) return;
    for (::fixy::CpuIndex const cpu : files.cores) {
        const std::uint32_t number = std::uint32_t{cpu.raw()};
        const bool is_full = steal_ticks_of_stat(text.view(), number)
                                 .match(
                                     [&steal, number](std::uint64_t ticks) noexcept {
                                         return steal.append(CoreSteal{.cpu = number, .ticks = ticks}).is_err();
                                     },
                                     []() noexcept { return false; });
        if (is_full) return;
    }
}

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
// The aggregate of the BPF facades of the harness, defined below.
[[nodiscard]] inline ::fixy::Ref<::crucible::perf::Senses const> senses_instance() noexcept;
#endif

// The phase of a read of the steal clock: the count of the ends of windows
// before the read.  The first reading and the start of the first window read
// at phase 0, the end of window k at phase k + 1, and the second reading at
// kAfterLastWindow.  Only a planted steal reads the phase.
inline constexpr std::uint32_t kAfterLastWindow = UINT32_MAX;

// The steal of each core of a plant at one phase (PlantedSteal): stolen_ns
// after the end of the window stolen_window, and a read that is not whole
// for core 0 at the end of the window torn_window.
inline void read_planted_steals(PlantedSteal const& plant, std::uint32_t phase,
                                ::fixy::FixedList<ClockSteal, kStealCores>& steal) noexcept {
    bool const is_stolen =
        plant.stolen_window != kNoPlantedWindow && (phase == kAfterLastWindow || phase > plant.stolen_window);
    for (std::uint32_t core = 0; core < plant.cores; ++core) {
        bool const is_torn = core == 0 && plant.torn_window != kNoPlantedWindow && phase != kAfterLastWindow
                          && phase == plant.torn_window + 1;
        ClockSteal const read{.cpu = core, .is_whole = !is_torn, .ns = is_stolen && !is_torn ? plant.stolen_ns : 0};
        if (steal.append(read).is_err()) return;
    }
}

// True when the steal clock judges the cores of a claim: a test planted the
// steal, or the claim names a core and the clock loaded (the pause check).
[[nodiscard]] inline bool has_steal_clock(PauseFiles const& files) noexcept {
    if (files.steal_plant.is_some()) return true;
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    return files.cores.size() > 0 && senses_instance()->steal_clock().is_some();
#else
    return false;
#endif
}

// The steal clock of each core of the claim, at most kStealCores of them, into
// steal (the pause check): one bpf system call for each kStealClockMaxCpus
// cores, about 1.6 us for 16 cores, and no file of procfs.  A read that fails
// as a whole gives each of its cores a read that is not whole.  A claim with no
// core, a build with no BPF and a clock that did not load give no entry, and
// the source of the steal is then the ticks.  A planted steal takes the place
// of the clock.  Complexity: linear in the cores of the claim.
inline void read_clock_steals(PauseFiles const& files, std::uint32_t phase,
                              ::fixy::FixedList<ClockSteal, kStealCores>& steal) noexcept {
    for (PlantedSteal const& plant : files.steal_plant) {
        read_planted_steals(plant, phase, steal);
        return;
    }
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    if (files.cores.size() == 0) return;
    std::size_t const count = ::fixy::min(files.cores.size(), kStealCores);
    for (::fixy::Ref<::crucible::perf::StealClock const> const clock : senses_instance()->steal_clock()) {
        for (std::size_t first = 0; first < count; first += ::crucible::perf::kStealClockMaxCpus) {
            ::fixy::View<::fixy::CpuIndex const> const cores =
                files.cores.view()
                    .window(first, ::fixy::min(count - first, ::crucible::perf::kStealClockMaxCpus))
                    .expect("the part lies in the claim");
            ::fixy::Result<::crucible::perf::StealReading, ::crucible::perf::StealReadError> const clock_read =
                clock->read(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}, cores);
            clock_read.match(
                [&steal](::crucible::perf::StealReading const& reading) noexcept {
                    for (::crucible::perf::CoreSteal const& core : reading) {
                        ClockSteal const read{.cpu = core.cpu.raw(),
                                              .is_whole = core.steal().is_ok(),
                                              .ns = core.steal().ok().value_or(std::uint64_t{0})};
                        if (steal.append(read).is_err()) return;
                    }
                },
                [&steal, cores](::crucible::perf::StealReadError) noexcept {
                    for (::fixy::CpuIndex const cpu : cores) {
                        if (steal.append(ClockSteal{.cpu = cpu.raw()}).is_err()) return;
                    }
                });
        }
    }
#endif
}

// The texts of the two files of the measuring thread at one reading.
struct OwnTexts {
    ::fixy::FixedText<4096> status{};
    ::fixy::FixedText<128> schedstat{};
};

// Reads the two files of the measuring thread again into texts, and gives the
// error of the first read that failed.
[[nodiscard]] inline ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> read_own_files(PauseFiles const& files,
                                                                                          OwnTexts& texts) noexcept {
    CRUCIBLE_TRY(_, read_proc_file_again(files.status, texts.status));
    return read_proc_file_again(files.schedstat, texts.schedstat);
}

// The facts of the measuring thread at one reading, from the texts of its two
// files and from its two clocks, into reading.  A text without its numbers or
// a clock that did not read leaves the basis NotMeasured.
inline void fill_own_pause(OwnTexts const& texts, WindowClock const& clock, PauseReading& reading) noexcept {
    ::fixy::Option<std::uint64_t> switches =
        leading_number(value_of_line(texts.status.view(), "voluntary_ctxt_switches"));
    ::fixy::Option<ThreadDelay> own = schedstat_of_text(texts.schedstat.view());
    if (switches.is_none() || own.is_none() || !clock.is_read) return;
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    reading.wall_ns = clock.wall_ns;
    reading.cpu_ns = clock.cpu_ns;
    reading.voluntary_switches = VoluntarySwitches{std::move(switches).value_or(0)};
    reading.own = std::move(own).value_or(ThreadDelay{});
    reading.own.tid = ::fixy::process::current_thread(startup);
    reading.basis = PauseBasis::LostTime;
}

// The planted wait of a test at the gap of one reading (PlantedGap): a spin
// until the calling thread has lost the planted time of its wall time, or
// until kPlantedGapCapNs pass.  A clock that does not read ends the wait.  A
// reading with no plant waits for nothing.
inline void wait_planted_gap(::fixy::Option<PlantedGap> const& gap) noexcept {
    for (PlantedGap const& planted : gap) {
        WindowClock const start = read_window_clock();
        while (start.is_read) {
            WindowClock const now = read_window_clock();
            if (!now.is_read) break;
            std::uint64_t const wall_ns = now.wall_ns - start.wall_ns;
            std::uint64_t const cpu_ns = now.cpu_ns - start.cpu_ns;
            std::uint64_t const lost_ns = wall_ns > cpu_ns ? wall_ns - cpu_ns : 0;
            if (lost_ns >= planted.lost_ns || wall_ns >= kPlantedGapCapNs) break;
            CRUCIBLE_SPIN_PAUSE;
        }
    }
}

// The first reading of the pause check (the pause check): the steal of the
// cores of the claim, the run delay of each thread of the process, then the
// clocks and the files of the measuring thread.  The listing and its opens
// then come before the window, and the steal reading holds each of them.  The
// clocks come before the files, so the run delay of the measuring thread
// starts inside its wall window (the order of the own reads).  The reads cost
// a read of /proc/stat, a listing of /proc/self/task and some reads of procfs,
// outside the timed regions.
[[nodiscard, gnu::noinline]] inline ::fixy::Side<side::ReadingBefore, PauseReading>
read_pause_before(PauseFiles const& files) noexcept {
    PauseReading reading{.tick = files.tick};
    read_core_steals(files, reading.steal);
    read_clock_steals(files, 0, reading.clock_steal);
    read_thread_delays(reading.others);
    WindowClock const clock = read_window_clock();
    wait_planted_gap(files.gap);
    OwnTexts texts{};
    const bool is_read = read_own_files(files, texts).is_ok();
    if (is_read) fill_own_pause(texts, clock, reading);
    return ::fixy::side_as<side::ReadingBefore>(std::move(reading));
}

// The second reading of the pause check (the pause check): the files and the
// clocks of the measuring thread, then the run delay of each thread of the
// process, then the steal of the cores of the claim.  The listing and its
// opens then come after the window, inside the steal reading.  The files come
// before the clocks, so the run delay of the measuring thread ends inside its
// wall window (the order of the own reads).
[[nodiscard, gnu::noinline]] inline ::fixy::Side<side::ReadingAfter, PauseReading>
read_pause_after(PauseFiles const& files) noexcept {
    PauseReading reading{};
    OwnTexts texts{};
    const bool is_read = read_own_files(files, texts).is_ok();
    wait_planted_gap(files.gap);
    WindowClock const clock = read_window_clock();
    read_thread_delays(reading.others);
    read_core_steals(files, reading.steal);
    read_clock_steals(files, kAfterLastWindow, reading.clock_steal);
    if (is_read) fill_own_pause(texts, clock, reading);
    return ::fixy::side_as<side::ReadingAfter>(std::move(reading));
}

// The time that the measuring thread did not run between two readings of its
// clocks: the growth of the wall time minus the growth of the CPU time, or
// zero when a reading is not read.
[[nodiscard]] constexpr std::uint64_t
lost_between(::fixy::Side<side::ReadingBefore, WindowClock> const& before,
             ::fixy::Side<side::ReadingAfter, WindowClock> const& after) noexcept {
    if (!before.value().is_read || !after.value().is_read) return 0;
    const std::uint64_t wall_ns = grown(::fixy::side_as<side::ReadingBefore>(before.value().wall_ns),
                                        ::fixy::side_as<side::ReadingAfter>(after.value().wall_ns));
    const std::uint64_t cpu_ns = grown(::fixy::side_as<side::ReadingBefore>(before.value().cpu_ns),
                                       ::fixy::side_as<side::ReadingAfter>(after.value().cpu_ns));
    return wall_ns > cpu_ns ? wall_ns - cpu_ns : 0;
}

// The windows whose lost time is over kPauseBoundNs, when the check of the
// whole loop judged the measuring thread by its lost time, or no window for
// each other basis (the windows).  A thread that made no voluntary switch in
// the loop slept in no window, so the lost time of each window is a pause.  A
// thread that slept lost the time of its sleep too, and the clocks of a window
// cannot tell the two apart.  Complexity: linear in the windows.
[[nodiscard]] constexpr std::size_t paused_windows_of(::fixy::View<std::uint64_t const> lost_ns,
                                                      PauseBasis whole_loop) noexcept {
    if (whole_loop != PauseBasis::LostTime) return 0;
    std::size_t paused = 0;
    for (std::uint64_t const window_lost_ns : lost_ns) {
        paused += window_lost_ns > kPauseBoundNs ? std::size_t{1} : std::size_t{0};
    }
    return paused;
}

// The field processor of a stat file of procfs: the CPU on which the thread
// ran last, or none.  The name of a thread can hold a parenthesis and blanks,
// so the fields start after the last closing parenthesis.  Field 3, the
// state, comes first there, and processor is field 39.  Complexity: linear in
// the text.
[[nodiscard]] inline ::fixy::Option<std::uint64_t> processor_of_stat(::fixy::TextView stat) noexcept {
    namespace topology = crucible::warden::detail;
    constexpr std::size_t kFieldsBeforeProcessor = 36;
    std::size_t after_name = 0;
    std::size_t position = 0;
    for (char const character : stat) {
        ++position;
        if (character == ')') after_name = position;
    }
    if (after_name == 0) return ::fixy::none;
    ::fixy::TextView rest = topology::trim_blanks(topology::text_suffix(stat, after_name));
    for (std::size_t field = 0; field < kFieldsBeforeProcessor; ++field) {
        std::size_t const blank = ::fixy::find(rest, ' ').value_or(rest.size());
        rest = topology::trim_blanks(topology::text_suffix(rest, blank + 1));
    }
    return leading_number(rest);
}

}  // namespace detail

// Prints the id of each thread of the process, the CPU on which it ran last,
// and the count of its involuntary switches since it started, from
// /proc/self/task/TID/stat and status, on one line after the label.  A bench
// of several threads prints it after a row, while its threads live, to show
// that no two of them share a core (the cores of a run).  A thread that is
// alone on its core makes an involuntary switch only for a kernel thread of
// that core.  It is noipa, as each door that prints (the print doors of
// print()).  Complexity: one listing of /proc/self/task and two reads for
// each thread.
[[gnu::noipa]] inline void print_thread_cpus(::fixy::TextView label) noexcept {
    using ::fixy::Sink;
    ::fixy::report(Sink::Out, "     └─ threads of {} (cpu, involuntary switches):", label);
    static_cast<void>(::foundation::os::for_each_entry(
        ::bench::detail::file_reads.io, ::bench::detail::file_reads.block, ::bench::detail::file_reads.nondet,
        "/proc/self/task", [](::foundation::os::DirectoryEntry const& entry) noexcept {
            ::fixy::CText const name = entry.name().c_text();
            const auto read = [&name](::fixy::CText leaf, auto& text) noexcept {
                ::foundation::os::AbsolutePathText<64> path{"/proc/self/task/"};
                const bool is_built = path.append(name).is_ok() && path.append(leaf).is_ok();
                return is_built
                    && ::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block,
                                                   path.c_text(), text)
                           .is_ok();
            };
            ::fixy::FixedText<1024> stat{};
            ::fixy::FixedText<4096> status{};
            if (!read("/stat", stat) || !read("/status", status)) return ::foundation::os::Visit::proceed;
            ::fixy::Option<std::uint64_t> cpu = detail::processor_of_stat(stat.view());
            ::fixy::Option<std::uint64_t> switches =
                detail::leading_number(detail::value_of_line(status.view(), "nonvoluntary_ctxt_switches"));
            if (cpu.is_some()) {
                ::fixy::report(Sink::Out, " {} cpu{} {},", name.view(), std::move(cpu).value_or(0),
                               std::move(switches).value_or(0));
            }
            return ::foundation::os::Visit::proceed;
        }));
    ::fixy::report(Sink::Out, "\n");
}

namespace detail {

// The CPU on which the calling thread runs, or none when the kernel gives no
// CPU: the one read of the current CPU in the harness, through the door of
// fixy/os/Sched.h.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> calling_cpu() noexcept {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    return ::fixy::sched::read_current_cpu(startup);
}

}  // namespace detail

// The CPUs on which the threads of a body ran.  Each thread that the body
// starts notes the CPU on which it runs, and the main thread prints the set
// after the measurement, with the count of the notes of each CPU.  A body
// whose threads share one CPU shows one CPU.  The tally holds one counter for
// each CPU that an affinity mask can name, and a note of a CPU past them
// counts in the last counter.  Complexity: one atomic add for each note, and
// one pass of the counters for each print.
class CpuTally {
public:
    CpuTally() = default;
    CpuTally(CpuTally const&) = delete("the threads of a body note into one tally");
    CpuTally& operator=(CpuTally const&) = delete("the threads of a body note into one tally");

    // Notes the CPU of the calling thread.
    void note_calling_thread() noexcept { note(detail::calling_cpu()); }

    // Notes a CPU that a thread of the body read, or none when it read no CPU.  A
    // body of independent parts gives its CPU back as a value, because it reaches no
    // counter (design note 4 of fixy/concurrent/Spawn.h).
    void note(::fixy::Option<::fixy::CpuIndex> const& read) noexcept {
        std::size_t position = kSpreadCpus - 1;
        for (::fixy::CpuIndex const cpu : read) {
            if (cpu.raw() < kSpreadCpus) position = cpu.raw();
        }
        // Each count is an atomic counter, which each thread of the bench
        // steps at the same time.
        counts_.with_element(::fixy::Index<kSpreadCpus>::check(position).expect("the test above bounds the CPU"),
                             [](Counter& counter) noexcept { static_cast<void>(counter.fetch_add_relaxed(1)); });
    }

    // Prints each CPU with a note, and its count of notes, on one line after
    // the label.  Call it after the threads that noted joined.  It is noipa,
    // as each door that prints (the print doors of print()).
    [[gnu::noipa]] void print(::fixy::TextView label) const noexcept {
        using ::fixy::Sink;
        ::fixy::report(Sink::Out, "     └─ cpus of the threads of {} (cpu: notes):", label);
        std::size_t cpu = 0;
        for (Counter const& count : counts_) {
            const std::uint64_t notes = count.load_acquire();
            if (notes != 0) ::fixy::report(Sink::Out, " cpu{}: {}", cpu, notes);
            ++cpu;
        }
        ::fixy::report(Sink::Out, "\n");
    }

private:
    using Counter = ::fixy::Atomic<std::uint64_t, ::fixy::Counter>;
    ::fixy::FixedArray<Counter, kSpreadCpus> counts_{};
};

// ── BPF perf::Senses accessor (shared aggregator singleton) ───────
//
// Single entry point for every BPF program the harness consumes.
//
// All Runs in the same process share one loaded set of BPF programs
// via crucible::perf::Senses — the kernel tracepoints stay attached
// for the lifetime of the bench binary.  First call loads + attaches;
// subsequent calls are a simple pointer return.  load_subset() is
// used so the harness pays the same per-event cost as before (only
// the three facades the harness actually consumes: SenseHub, SchedSwitch
// and the steal clock); callers that want richer telemetry (PmuSample /
// LockContention / SyscallLatency) can construct their own Senses with a
// wider mask.
//
// Per-facade availability is queried via Senses accessors:
//   senses_instance()->sense_hub()    — 96-counter mmap snapshot
//   senses_instance()->sched_switch() — per-tenant off-CPU timeline
//   senses_instance()->steal_clock()  — the steal of the host, in ns
// Each may return none if that facade failed to attach (missing
// CAP_BPF, kernel.unprivileged_bpf_disabled=2, kernel too old, or for
// the steal clock a host that is no KVM guest with steal time);
// senses_instance() gives a Ref, which is never null (Senses is a value).
// A build with no BPF has no senses, and no code of its arm reads them.

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
namespace detail {

[[nodiscard]] inline ::fixy::Ref<::crucible::perf::Senses const> senses_instance() noexcept {
    // Senses::load_subset(startup load context, roots, mask) loads only the
    // masked facades, which are sense_hub, sched_switch and steal_clock.  The bench
    // takes the startup load context from the test door.  Hot-path code
    // holds no init context, so it cannot make the argument, and the
    // call chain of Senses::load_subset() never reaches a hot frame.
    // Senses is move-only, and the static is built from the returned
    // value.  The probe of each tracepoint reads beneath the sys root of a
    // set of the host roots, which ends with the load.
    // The load and the end of the static run on the setup core (the cores of a
    // run).
    static HeldOnSetupCore<::crucible::perf::Senses> const slot{
        read_setup_core(), []() noexcept {
            ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
            ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
            ::crucible::perf::Senses senses = ::crucible::perf::Senses::load_subset(startup, roots.ref(),
                                                                                    ::crucible::perf::SensesMask{
                                                                                        .sense_hub = true,
                                                                                        .sched_switch = true,
                                                                                        .steal_clock = true,
                                                                                    },
                                                                                    perf_load_options());
            if (read_setup_core().is_none() && senses.coverage().attached_count() > 0) {
                ::fixy::report(
                    ::fixy::Sink::Out,
                    "  BPF load:  on cpu{}, with no setup core (CRUCIBLE_BENCH_SETUP_CORE), so the first row "
                    "can lose up to 0.3 ms to callbacks of the kernel\n",
                    printed_cpu(calling_cpu()));
            }
            return senses;
        }};
    return slot.value();
}

// The longest off-CPU spikes of the window of a run (Report::sched_offcpu).
inline constexpr std::size_t kOffCpuTopK = 5;

// One off-CPU spike of the timeline of SchedSwitch: the time off the CPU in
// nanoseconds, and the CPU on which the thread came back.
struct OffCpuSpike {
    std::uint64_t off_ns = 0;
    std::uint32_t cpu = 0;
    std::uint32_t pad_after_cpu = 0;
};

// The kOffCpuTopK longest spikes of a window, longest first, and the count of
// the events of the window.  The spikes from 0 to kept are in use.
struct OffCpuTop {
    ::fixy::FixedArray<OffCpuSpike, kOffCpuTopK> longest{};
    std::uint32_t kept = 0;
    std::uint32_t count = 0;

    // Counts the event, and keeps its spike when it is among the
    // kOffCpuTopK longest of the window so far.  Complexity: at most
    // kOffCpuTopK moves.
    void keep(OffCpuSpike spike) noexcept {
        ++count;
        if (kept == kOffCpuTopK && spike.off_ns <= at_(kOffCpuTopK - 1).off_ns) return;
        std::size_t place = kept < kOffCpuTopK ? kept : kOffCpuTopK - 1;
        if (kept < kOffCpuTopK) ++kept;
        while (place > 0 && at_(place - 1).off_ns < spike.off_ns) {
            put_(place, at_(place - 1));
            --place;
        }
        put_(place, spike);
    }

    // The spike at a place below kOffCpuTopK.
    [[nodiscard]] OffCpuSpike const& at_(std::size_t place) const noexcept {
        return longest.at(::fixy::Index<kOffCpuTopK>::check(place).expect("a place of the top set is below its size"));
    }

    // Writes the spike at a place below kOffCpuTopK.
    void put_(std::size_t place, OffCpuSpike spike) noexcept {
        longest.set(::fixy::Index<kOffCpuTopK>::check(place).expect("a place of the top set is below its size"), spike);
    }
};

}  // namespace detail

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[bpf-program-schedswitch]: the BPF program of SchedSwitch writes the timeline that the harness reads")
namespace detail {

// The longest off-CPU spikes of the events from pre to post of the timeline
// of SchedSwitch, at most its capacity, newest first, so a window that the
// ring wrapped reads the newest events.  The view is a SharedView, and each
// event is the copy of the record of one ticket (the ring ticket of
// fixy/os/OwnedMmap.h), so each field is an atomic load.  An event that is not
// whole, whose write dropped, or that the ring wrote over does not count.  The
// window of the fixed extent of the ring checks the count of the view one time,
// so a read of a ticket takes no check.  A view of fewer slots than the ring
// gives no spike.  Complexity: linear in the events of the window.
[[nodiscard]] inline OffCpuTop top_offcpu_of(::fixy::mmap::SharedView<const ::crucible::perf::TimelineSchedEvent> view,
                                             ::fixy::Side<side::ReadingBefore, std::uint64_t> pre,
                                             ::fixy::Side<side::ReadingAfter, std::uint64_t> post) noexcept {
    using Event = ::crucible::perf::TimelineSchedEvent;
    OffCpuTop top{};
    if (post.value() <= pre.value()) return top;
    const uint64_t window_size =
        ::fixy::min(post.value() - pre.value(), static_cast<uint64_t>(::crucible::perf::TIMELINE_CAPACITY));
    for (auto const ring : view.window<::crucible::perf::TIMELINE_CAPACITY>(0)) {
        for (uint64_t i = 0; i < window_size; ++i) {
            const ::fixy::mmap::RingTicket ticket = ::fixy::mmap::RingTicket::mask(post.value() - 1 - i);
            for (Event const event : ring.template read_ticket<&Event::commit>(ticket)) {
                top.keep(OffCpuSpike{.off_ns = event.off_cpu_ns, .cpu = event.on_cpu});
            }
        }
    }
    return top;
}

}  // namespace detail
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
#endif

// ── Percentile with linear interpolation (R type 7) ───────────────
//
// Hyndman & Fan (1996) enumerate nine sample-quantile definitions.
// Type 7 (R default) interpolates between the two samples straddling
// frac * (n-1). Removes the integer-floor bias that otherwise appears
// in commit-to-commit diffs.

// A frac outside [0, 1] names no sample, and the read of it ends the process.
// Complexity: two reads.
[[nodiscard]] inline double percentile_interp(::fixy::View<const double> sorted, double frac) noexcept {
    const size_t n = sorted.size();
    if (n == 0) return 0.0;
    if (n == 1) return *sorted.get(0).expect("a run of one sample holds its first sample");
    const double q = frac * static_cast<double>(n - 1);
    const size_t lo = static_cast<size_t>(q);
    const size_t hi = (lo + 1 < n) ? (lo + 1) : lo;
    const double f = q - static_cast<double>(lo);
    return *sorted.get(lo).expect("a fraction in [0, 1] names a sample") * (1.0 - f)
         + *sorted.get(hi).expect("the sample after the low sample is in the run") * f;
}

// The samples in ascending order, sorted in their own storage by sort_stably
// and Ascending, with a scratch from the heap.  A sample is a time of at
// least zero with no NaN, so Ascending gives the order of <.  Complexity: one
// radix sort of the samples, and one allocation of the scratch.
[[nodiscard]] inline ::fixy::HeapArray<double> sorted_samples(::fixy::HeapArray<double> samples) noexcept {
    std::size_t const count = samples.size();
    if (count == 0) return samples;
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::HeapArray<double> scratch = ::fixy::mint_heap_array(
        alloc, ::fixy::HeapCount<double>::expect_fits(count, "the count of the test fits a layout"), 0.0);
    bool is_sorted = false;
    samples = ::fixy::with_mut(std::move(samples), [&scratch, &is_sorted](auto elements) noexcept {
        scratch = ::fixy::with_mut(std::move(scratch), [&elements, &is_sorted](auto room) noexcept {
            is_sorted =
                ::foundation::core::sort_stably(std::move(elements), std::move(room), ::foundation::core::Ascending{})
                    .is_ok();
        });
    });
    if (!is_sorted) ::fixy::fatal("the scratch of the sort of the samples of a run has the count of the samples");
    return samples;
}

// The median of the samples of one part of a run, such as a window or a half,
// with the interpolation of percentile_interp at 0.5, from sorted_samples.  An
// empty part gives 0.  Complexity: one sort of the part, and one pass up to
// its middle.
[[nodiscard]] inline double median_of_part(::fixy::HeapArray<double> unsorted) noexcept {
    std::size_t const count = unsorted.size();
    if (count == 0) return 0.0;
    ::fixy::HeapArray<double> const part = sorted_samples(std::move(unsorted));
    double const middle = 0.5 * static_cast<double>(count - 1);
    auto const low_position = static_cast<std::size_t>(middle);
    std::size_t const high_position = low_position + 1 < count ? low_position + 1 : low_position;
    double const fraction = middle - static_cast<double>(low_position);
    double low = 0.0;
    double high = 0.0;
    std::size_t position = 0;
    for (double const value : part) {
        if (position == low_position) low = value;
        if (position == high_position) {
            high = value;
            break;
        }
        ++position;
    }
    return low * (1.0 - fraction) + high * fraction;
}

namespace side {

// The roles of the two positions of a part of the samples.
struct PartFirst final {};
struct PartEnd final {};

}  // namespace side

// A copy of the samples from first up to end, the part of median_of_part.
// Complexity: one allocation and one copy of the part.
[[nodiscard]] inline ::fixy::HeapArray<double> part_of_samples(::fixy::View<const double> samples,
                                                               ::fixy::Side<side::PartFirst, std::size_t> first,
                                                               ::fixy::Side<side::PartEnd, std::size_t> end) noexcept {
    std::size_t const begin = first.value();
    ::fixy::View<const double> const part =
        samples.window(begin, end.value() - begin).expect("a part of the samples lies inside the samples");
    return ::fixy::mint_heap_array_with<double>(
        ::foundation::effects::testing::test().alloc,
        ::fixy::HeapCount<double>::expect_fits(part.size(), "the count of the test fits a layout"),
        [&part](std::size_t position) noexcept { return *part.get(position).expect("a position below the count"); });
}

struct Percentiles {
    double p50 = 0, p75 = 0, p90 = 0, p95 = 0;
    double p99 = 0, p99_9 = 0, p99_99 = 0;
    double min = 0, max = 0, mean = 0, stddev = 0, cv = 0;
    size_t n = 0;

    // Sorts the samples in place (sorted_samples) and reads the percentiles,
    // the mean and the deviation of the sorted samples.  Complexity: one sort
    // and one pass of the samples.
    [[nodiscard]] static Percentiles compute(::fixy::HeapArray<double>& ns_samples) noexcept {
        Percentiles p{};
        p.n = ns_samples.size();
        if (p.n == 0) return p;

        ns_samples = sorted_samples(std::move(ns_samples));
        ::fixy::View<const double> const sorted{ns_samples.view()};
        p.min = *sorted.get(0).expect("a run of samples holds its first sample");
        p.max = *sorted.get(p.n - 1).expect("a run of samples holds its last sample");
        p.p50 = percentile_interp(sorted, 0.50);
        p.p75 = percentile_interp(sorted, 0.75);
        p.p90 = percentile_interp(sorted, 0.90);
        p.p95 = percentile_interp(sorted, 0.95);
        p.p99 = percentile_interp(sorted, 0.99);
        p.p99_9 = percentile_interp(sorted, 0.999);
        p.p99_99 = percentile_interp(sorted, 0.9999);

        // Welford's one-pass online algorithm with IEEE 754 binary64
        // (double) accumulators, for two reasons:
        //
        // (1) Numerical stability.  The two-pass formula
        //     var = (Σx² − (Σx)²/n) / (n−1) catastrophically cancels
        //     when σ² ≪ μ² — the common case for bench timing where
        //     mean=50ns σ=5ns gives Σx²≈n·2500 minus (Σx)²/n≈n·2500
        //     and the small difference is the variance.  Welford
        //     accumulates Σ(x−mean)² directly, no cancellation.
        //     Welford 1962, "Note on a Method for Calculating
        //     Corrected Sums of Squares and Products".
        //
        // (2) Cross-platform bit-equality.  `long double` is 80-bit
        //     on x86-64 (x87 extended precision) but 64-bit on
        //     AArch64/Apple-Silicon — same input would give
        //     bit-different stddev across the fleet.  `double` is
        //     IEEE 754 binary64 on every conforming platform.  The
        //     project's crucible_fp_strict floor (-ffp-contract=off,
        //     -fno-fast-math, -fno-associative-math) blocks compiler
        //     FMA fusion that would otherwise perturb the
        //     accumulator update order.
        double mean = 0.0;
        double m2 = 0.0;
        size_t k = 0;
        for (double v : sorted) {
            ++k;
            const double delta = v - mean;
            mean += delta / static_cast<double>(k);
            const double delta2 = v - mean;
            m2 += delta * delta2;
        }
        p.mean = mean;
        if (p.n > 1) {
            const double var = m2 / static_cast<double>(p.n - 1);
            p.stddev = ::fixy::fp::sqrt(::fixy::max(0.0, var));
        }
        p.cv = (p.mean > 0) ? (p.stddev / p.mean) : 0.0;
        return p;
    }
};

// ── CoreClock: the cycles of the core in one nanosecond ──────────
//
// The TSC counts at a fixed rate (Timer), and the core runs at the rate of
// its boost, so a cycle of the TSC is no cycle of the core.  A chain of
// dependent integer adds takes one cycle of the core for each add, because
// an integer add has a latency of one cycle (AMD 57647, the latency of the
// integer operations).  So the time of the chain gives the cycles of the
// core in one nanosecond, in this run, on the core that runs it.  The
// harness measures it one time in a process, at the first call, on the
// thread of that call: kClockSamples samples of kClockBatch calls of a chain
// of kClockAdds adds, and the median sample.  A measure of the harness pins
// its thread before it reads the door, so the first call of a pinned bench
// runs on the core of its rows.  Each report gives its cycles in cycles of
// this clock, and each bench that states cycles of the core reads this door.
// The door measure_now reads the clock again at a moment, from
// kClockNowSamples samples, for a bench whose rows run while the clock
// moves.
namespace detail {

inline constexpr std::uint32_t kClockAdds = 64;
inline constexpr std::size_t kClockBatch = 256;
inline constexpr std::size_t kClockSamples = 2048;
inline constexpr std::size_t kClockNowSamples = 64;
inline constexpr std::uint32_t kWideLines = 8;
inline constexpr std::uint32_t kWideAdds = 8 * kWideLines;

}  // namespace detail

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[core-clock-add-chain]: a chain of dependent adds gives the clock of the core")
namespace detail {

// kClockAdds dependent adds to the value in one block of code, which the
// compiler cannot fold.
[[gnu::always_inline]] inline void add_chain_(std::uint64_t& value) noexcept {
#if defined(__x86_64__)
    asm volatile(".rept %c1\n\tadd $1, %0\n\t.endr" : "+r"(value) : "i"(kClockAdds));
#else
    asm volatile(".rept %c1\n\tadd %0, %0, #1\n\t.endr" : "+r"(value) : "i"(kClockAdds));
#endif
}

// kWideLines lines of eight adds, each add to a register of its own (the
// control).  The adds of a line wait for no other add of it, so the core runs as
// many in one cycle as it has units for them.
[[gnu::always_inline]] inline void add_wide_() noexcept {
#if defined(__x86_64__)
    asm volatile(".rept %c0\n\tadd $1, %%rax\n\tadd $1, %%rcx\n\tadd $1, %%rdx\n\tadd $1, %%rsi\n\tadd $1, %%rdi\n\t"
                 "add $1, %%r8\n\tadd $1, %%r9\n\tadd $1, %%r10\n\t.endr"
                 :
                 : "i"(kWideLines)
                 : "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "cc");
#else
    asm volatile(".rept %c0\n\tadd x0, x0, #1\n\tadd x1, x1, #1\n\tadd x2, x2, #1\n\tadd x3, x3, #1\n\t"
                 "add x4, x4, #1\n\tadd x5, x5, #1\n\tadd x6, x6, #1\n\tadd x7, x7, #1\n\t.endr"
                 :
                 : "i"(kWideLines)
                 : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7");
#endif
}

// One cache line of the memory part of the control, which names the line after it.
struct alignas(64) ControlLine {
    std::uint64_t next = 0;
    ::fixy::FixedArray<std::uint64_t, 7> pad_after_next{};
};

// Writes a line back and drops it from each cache, so the next load of it goes to
// the memory.
[[gnu::always_inline]] inline void flush_line_(ControlLine const& line) noexcept {
#if defined(__x86_64__)
    asm volatile("clflush %0" : : "m"(line));
#else
    asm volatile("dc civac, %0" : : "r"(&line), "m"(line));
#endif
}

}  // namespace detail
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

class CoreClock {
public:
    // The cycles of the core in one nanosecond, or 0 when the TSC has no
    // calibration.
    [[nodiscard, gnu::pure]] static double cycles_per_ns() noexcept { return instance().cycles_per_ns_; }

    // The cycles of the core in one nanosecond at this moment on the core of
    // the calling thread, from kClockNowSamples samples of the same chain,
    // about 0.4 ms at 3 GHz.  The clock of a core moves with the load of its
    // host, so a bench that turns cycles into time at a moment reads this
    // door at that moment.  Each door reads the clock in the same way, so the
    // ratio of two of its reads is the ratio of the two clocks.
    [[nodiscard]] static double measure_now() noexcept { return measure_(detail::kClockNowSamples); }

private:
    CoreClock() noexcept : cycles_per_ns_{measure_(detail::kClockSamples)} {}

    [[nodiscard]] static CoreClock& instance() noexcept {
        static CoreClock clock;
        return clock;
    }

    // The median time of one call of the chain over the samples, as
    // kClockAdds over that time.  The loop of the batch runs on other ports
    // than the chain, so it adds no cycle to it.  A sample takes away the
    // overhead of the pair of reads (Timer), as a sample of a row does, so
    // the drain of the end read adds no time to the chain.  A bench can read
    // the clock from code that GCC takes for cold, so the function is hot,
    // and its timed loop keeps its code of a hot loop.  Complexity: count
    // times kClockBatch calls of the chain, about 11 ms at 3 GHz for
    // kClockSamples.
    [[nodiscard, gnu::hot]] static double measure_(std::size_t count) noexcept {
        std::uint64_t value = 0;
        std::uint64_t const overhead = Timer::overhead_cycles();
        ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
            ::foundation::effects::testing::test().alloc,
            ::fixy::HeapCount<double>::expect_fits(count, "the count of the samples of the clock fits a layout"),
            [&value, overhead](std::size_t) noexcept {
                uint64_t const started = rdtsc_start();
                for (std::size_t call = 0; call < detail::kClockBatch; ++call) {
                    detail::add_chain_(value);
                }
                uint64_t const ended = rdtsc_end();
                uint64_t const raw = ended - started;
                return Timer::to_ns(raw > overhead ? raw - overhead : 0) / static_cast<double>(detail::kClockBatch);
            });
        do_not_optimize(value);
        Percentiles const pct = Percentiles::compute(samples);
        return pct.p50 > 0.0 ? static_cast<double>(detail::kClockAdds) / pct.p50 : 0.0;
    }

    double cycles_per_ns_;
};

// ── Bootstrap CI (Efron 1979) ─────────────────────────────────────

struct CI {
    double lo = 0;
    double hi = 0;
};

// The interval of the percentile frac of the samples from B resamples, each a
// draw of n samples with replacement.  Draw d of the run takes the word d mod
// 4 of the Philox4x32-10 block of the counter d / 4 under the key seed, and
// the high 32 bits of its product with n are the position of the drawn
// sample.  The samples of one run are fewer than 2^32, so the product fits 64
// bits.  One seed gives the same interval on each run and each host.  Fewer
// than 30 samples or no resample gives the interval {0, 0}.  Complexity: B
// resamples, each with n draws and one radix sort of n samples.
[[nodiscard]] inline CI bootstrap_ci(::fixy::View<const double> ns_samples, double frac, size_t B = 1000,
                                     double alpha = 0.05, uint64_t seed = 0xBEEFCAFEDEADF00Dull) {
    const size_t n = ns_samples.size();
    if (n < 30 || B == 0) return CI{};

    auto const alloc = ::foundation::effects::testing::test().alloc;
    uint64_t draw = 0;
    ::foundation::core::Philox4x32::Counter block{};
    const auto pick = [&ns_samples, &draw, &block, n, seed](std::size_t) noexcept {
        const uint64_t lane = draw % 4;
        if (lane == 0) block = ::foundation::core::Philox4x32::generate(draw / 4, seed);
        ++draw;
        const uint64_t word = block.at(::fixy::Index<4>::check(lane).expect("a lane of a block is below 4"));
        const std::size_t position = (word * uint64_t{n}) >> 32;
        return *ns_samples.get(position).expect("the high half of a product with n is below n");
    };
    // The mint builds the estimates in the order of the resamples, so the draws keep their order.
    ::fixy::HeapArray<double> estimates = ::fixy::mint_heap_array_with<double>(
        alloc, ::fixy::HeapCount<double>::expect_fits(B, "the count of the resamples fits a layout"),
        [&alloc, &pick, n, frac](std::size_t) noexcept {
            const ::fixy::HeapArray<double> resample = sorted_samples(::fixy::mint_heap_array_with<double>(
                alloc, ::fixy::HeapCount<double>::expect_fits(n, "the count of the test fits a layout"), pick));
            return percentile_interp(::fixy::View<const double>{resample.view()}, frac);
        });
    estimates = sorted_samples(std::move(estimates));
    const ::fixy::View<const double> sorted{estimates.view()};
    return {
        percentile_interp(sorted, alpha / 2.0),
        percentile_interp(sorted, 1.0 - alpha / 2.0),
    };
}

// ── Windows ────────────────────────────────────────────────────
//
// Run::measure splits its sampled loop into consecutive windows of about
// kWindowNs each.  The count of the windows comes from the cost of one sample
// in the warmup: the planned time of the loop over kWindowNs, at least
// kWindows and at most kMaxWindows, and at most one window for each
// kMinWindowSamples samples.  With no warmup the loop has kWindows windows.
// Each window takes its part of the samples and its part of the time that the
// wall cap leaves after the warmup, so the samples and the time of a run do
// not grow.  A window ends after its part of the samples, or at the first
// sample past the end of its part of the time after its first
// kMinWindowSamples samples.  A heavy body, such as a walk of threads, keeps
// the samples of its run, and a body of nanoseconds never meets the cap.  A
// run of fewer than kWindows samples has one window for each sample.
//
// Each window has its own pause check: the time that the measuring thread
// lost in the window, its wall time minus its CPU time, against kPauseBoundNs
// (the pause check).  paused_windows counts the windows over the bound.  The
// check reads two clocks at each end of a window and no file of procfs.  A
// read of procfs inside the loop can sleep, and a sleep makes the check of the
// whole loop judge the measuring thread by its run delay, which can miss a
// pause.  A measuring thread that slept in the loop, such as a thread that
// joins the threads of its body, lost the time of its sleep too, and two clocks
// cannot tell a sleep from a pause.  So the windows judge only a loop that the
// check of the whole loop judges by its lost time, and window_basis says so.
// The pause of a report is the check of the whole loop, with the run delays of
// the threads.
//
// Judgment of each window
//   The kernel leaves the stolen time out of the thread CPU clock (the pause
//   check), and a read of the clock of a running thread brings that clock up
//   to the time of the read.  So the wall time of a window minus the CPU time
//   of a thread in it holds the steal of the core of that thread in that
//   window, in nanoseconds.  At each end of a window the measuring thread
//   also reads the CPU clock of each other thread that ran at the start of the
//   loop (ClockReader::read_of of fixy/os/Time.h), with the monotonic clock
//   beside it: one read of a clock for each thread and no file of procfs.
//   The steal ticks of /proc/stat count in 10 ms and the kernel adds the
//   steal of a spinning thread on a core with no tick only at its next entry,
//   so a tick cannot be placed in one window.
//
//   A window is clean when the measuring thread lost at most
//   kWindowLostBoundNs in it, and each spinning thread lost at most that
//   bound in it and in the next window.  A read of the clock of another thread
//   while the host has stolen its vCPU sees that steal only after the vCPU
//   runs again, so that loss can land in the next window.  A report needs
//   kCleanWindowsNeeded clean windows, or each window of a loop of fewer
//   windows (clean_windows_needed), and then it holds the percentiles of the
//   samples of its clean windows beside the percentiles of all its samples.
//   The lost time judges only a report whose measuring thread made no sleep
//   and whose other threads each spun (WindowRule::Spin).  A thread that slept
//   lost the time of its sleep, so its lost time tells nothing.
//
//   A report with a thread that parks, or whose measuring thread slept, is
//   judged by the steal clock of each core of the claim (WindowRule::Park,
//   crucible/perf/StealClock.h).  At each end of a window the measuring
//   thread reads the clock of the cores of the claim: one bpf system call of
//   about 1.6 us for 16 cores, between two samples.  A window is clean when no
//   core lost more than kWindowLostBoundNs of steal in it and in the next
//   window, because the host writes the steal of a vCPU at its next entry.  A
//   window with a read of a core that is not whole has no known steal, and it
//   is not clean.  The loop reads the clock only when the clock loaded, the
//   claim names a core, and the process had another thread at the first
//   reading.  With no clock, such a report keeps the judgment of the whole
//   loop, with the steal ticks of the cores of the claim, and its line says
//   why.
//
// The steal ticks of the cores of the claim are read only at the start and
// at the end of the sampled loop.  A read of /proc/stat at each end of a
// window could sleep, for the reason above.  It would also pull about 22 KB
// of text into the cache of the measuring core between two windows, which
// would change the cache state of the next window, a bias that no counter
// shows.  The steal clock reads no file, so its read can stand at each end of
// a window.
//
// The fields of a report before the windows keep their meaning: each
// percentile is over all the samples of the run.  The report adds the count
// of the windows, the median of the p50 of the windows, and their spread: the
// largest p50 minus the smallest, as a part of that median.  A row whose time
// moves between the windows of one run shows a large spread, as a row that
// moves between two runs does.

// The windows of a sampled loop: at least kWindows of them, at most
// kMaxWindows, about kWindowNs each, and the samples that a window takes
// before the end of its time can end it.  Five windows take at least 65
// samples.
inline constexpr std::size_t kWindows = 5;
inline constexpr std::size_t kMaxWindows = 256;
inline constexpr std::uint64_t kWindowNs = 2000000;
inline constexpr std::size_t kMinWindowSamples = 13;

// The clean windows that a report needs for the percentiles of its clean
// windows (the judgment of each window).  A window is clean when each judged
// thread or core lost at most kWindowLostBoundNs in it (the pause check).  The
// claim of utils/assay/loop/bench_record.py reads kCleanWindowsNeeded
// (CLEAN_WINDOWS), and its self-test refuses two counts that differ.
inline constexpr std::size_t kCleanWindowsNeeded = 32;

// The clean windows that a loop of `windows` windows needs (the judgment of
// each window): kCleanWindowsNeeded, or each window of a loop of fewer
// windows, such as a short loop of kWindows windows.
[[nodiscard]] constexpr std::size_t clean_windows_needed(std::size_t windows) noexcept {
    return windows < kCleanWindowsNeeded ? windows : kCleanWindowsNeeded;
}

namespace detail {

// The planned time of a sampled loop from its warmup (the windows): the cost
// of one call of the body in the warmup, times the calls of the samples, or
// zero with no warmup.  The product saturates.
[[nodiscard]] constexpr std::uint64_t planned_loop_ns(std::uint64_t warmup_ns, std::size_t warmed, std::size_t samples,
                                                      std::size_t batch) noexcept {
    if (warmed == 0) return 0;
    std::uint64_t const calls = ::fixy::saturating_mul(std::uint64_t{samples}, std::uint64_t{batch});
    return ::fixy::saturating_mul(warmup_ns / std::uint64_t{warmed}, calls);
}

// The count of the windows of a sampled loop (the windows).  budget_ns is the
// planned time of the loop, or the time that the cap leaves when that is
// less.  The count is the budget over kWindowNs, at least kWindows and at most
// kMaxWindows, or kWindows with no plan.  Each window takes kMinWindowSamples
// samples before its time can end it, so the count is also at most one window
// for each kMinWindowSamples of the samples that fit in the budget, but at
// least kWindows, as a run with no plan has.  It is at most one window for each
// sample.
[[nodiscard]] constexpr std::size_t window_count_of(std::size_t samples, std::uint64_t planned_ns,
                                                    std::uint64_t budget_ns) noexcept {
    std::uint64_t const by_time = budget_ns / kWindowNs;
    std::size_t count = planned_ns == 0       ? kWindows
                      : by_time < kWindows    ? kWindows
                      : by_time > kMaxWindows ? kMaxWindows
                                              : static_cast<std::size_t>(by_time);
    std::uint64_t const fitting = planned_ns == 0 || budget_ns >= planned_ns
                                    ? std::uint64_t{samples}
                                    : ::fixy::saturating_mul(std::uint64_t{samples}, budget_ns) / planned_ns;
    std::uint64_t const by_samples = fitting / kMinWindowSamples;
    if (count > by_samples) count = by_samples > kWindows ? static_cast<std::size_t>(by_samples) : kWindows;
    return count < samples ? count : samples;
}

}  // namespace detail

// The time that the judged threads of a sampled loop lost in each window (the
// judgment of each window).  own holds the loss of the measuring thread in
// each window.  others holds the loss of each spinning thread, `windows`
// values for each thread, one thread after another.
struct WindowLosses {
    ::fixy::View<std::uint64_t const> own{};
    ::fixy::View<std::uint64_t const> others{};
    std::size_t threads = 0;
};

// True when a window is clean (the judgment of each window): the measuring
// thread lost at most kWindowLostBoundNs in it, and each other thread lost at
// most that bound in it and in the window after it.  A window past the end of
// the losses is not clean.  Complexity: linear in the threads.
[[nodiscard]] constexpr bool is_clean_window(WindowLosses const& losses, std::size_t window) noexcept {
    std::size_t const windows = losses.own.size();
    if (window >= windows) return false;
    if (*losses.own.get(window).expect("the test above found the window") > kWindowLostBoundNs) return false;
    std::size_t const last = window + 1 < windows ? window + 1 : window;
    for (std::size_t thread = 0; thread < losses.threads; ++thread) {
        for (std::size_t seen = window; seen <= last; ++seen) {
            std::size_t const position = ::fixy::strict_add(::fixy::strict_mul(thread, windows), seen);
            if (position >= losses.others.size()) return false;
            if (*losses.others.get(position).expect("the test above found the loss") > kWindowLostBoundNs) return false;
        }
    }
    return true;
}

// The steal of a window whose steal is not known: a read of a core of the
// claim at either end of the window was not whole (the judgment of each
// window).  It is more than each bound, so the window is not clean.
inline constexpr std::uint64_t kStealNotKnown = UINT64_MAX;

// The largest steal of a core of the claim in one window, between the steal
// clock at its start and at its end, or kStealNotKnown when a read of a core
// at either end was not whole, or when the two ends do not hold the same
// cores in the same order (the judgment of each window).  Complexity: linear
// in the cores.
[[nodiscard]] constexpr std::uint64_t largest_steal_between(::fixy::View<ClockSteal const> start,
                                                            ::fixy::View<ClockSteal const> end) noexcept {
    if (start.size() != end.size() || start.size() == 0) return kStealNotKnown;
    std::uint64_t largest = 0;
    for (std::size_t place = 0; place < end.size(); ++place) {
        ClockSteal const& early = *start.get(place).expect("the test above found the core");
        ClockSteal const& late = *end.get(place).expect("the test above found the core");
        if (early.cpu != late.cpu || !early.is_whole || !late.is_whole) return kStealNotKnown;
        std::uint64_t const ns = late.ns > early.ns ? late.ns - early.ns : 0;
        largest = ns > largest ? ns : largest;
    }
    return largest;
}

// True when a window of a report with parked threads is clean (the judgment
// of each window): no core of the claim lost more than kWindowLostBoundNs to
// steal in it and in the window after it, and each of the two has a known
// steal.  The host writes the steal of a vCPU at its next entry, so the steal
// of a vCPU that the host held at the end of a window lands in the next
// window.  A window past the end of the steal is not clean.  steal_ns holds
// the largest steal of a core in each window.
[[nodiscard]] constexpr bool is_clean_steal_window(::fixy::View<std::uint64_t const> steal_ns,
                                                   std::size_t window) noexcept {
    std::size_t const windows = steal_ns.size();
    if (window >= windows) return false;
    std::size_t const last = window + 1 < windows ? window + 1 : window;
    for (std::size_t seen = window; seen <= last; ++seen) {
        if (*steal_ns.get(seen).expect("the test above found the window") > kWindowLostBoundNs) return false;
    }
    return true;
}

// The count of the clean windows of a sampled loop (the judgment of each
// window).  Complexity: linear in the windows times the threads.
[[nodiscard]] constexpr std::size_t clean_windows_of(WindowLosses const& losses) noexcept {
    std::size_t clean = 0;
    for (std::size_t window = 0; window < losses.own.size(); ++window) {
        clean += is_clean_window(losses, window) ? std::size_t{1} : std::size_t{0};
    }
    return clean;
}

// The rule that judged the windows of a report (the judgment of each window):
// none, the lost time of each spinning thread, or the steal clock of each core
// of the claim for a report with parked threads.
enum class WindowRule : std::uint8_t {
    None,
    Spin,
    Park,
};

// The text of a window rule in the JSON of a report.
[[nodiscard]] constexpr ::fixy::TextView window_rule_text(WindowRule rule) noexcept {
    switch (rule) {
        case WindowRule::Spin:
            return "spin";
        case WindowRule::Park:
            return "park";
        case WindowRule::None:
        default:
            return "none";
    }
}

// The text of a source of steal in the JSON of a report.
[[nodiscard]] constexpr ::fixy::TextView steal_source_text(StealSource source) noexcept {
    switch (source) {
        case StealSource::Clock:
            return "clock";
        case StealSource::Ticks:
            return "ticks";
        case StealSource::None:
        default:
            return "none";
    }
}

// The values of the windows of one run, summed up (the windows).  The values
// of a Report are the p50 of its windows in nanoseconds.  A bench can sum up
// other values of its windows, such as a throughput.
struct WindowSpread {
    // The windows with a value.
    std::size_t windows = 0;
    // The median of the values, by R type 7, in the unit of the values.
    double median = 0.0;
    // The largest value minus the smallest, as a part of the median.  Zero
    // for fewer than two windows, and for a median of zero.
    double spread = 0.0;
};

// The median and the spread of the medians of the windows of one run (the
// windows).  The median is the R type 7 median of percentile_interp: the
// middle value of an odd count, and the mean of the two middle values of an
// even count.  A value takes its rank from the values below it and the equal
// values before it, so no sort and no compare of two floats for equality is
// necessary.  Complexity: quadratic in the count of the medians.
[[nodiscard]] inline WindowSpread spread_of_windows(::fixy::View<double const> medians) noexcept {
    std::size_t const count = medians.size();
    if (count == 0) return WindowSpread{};
    std::size_t const low_rank = (count - 1) / 2;
    std::size_t const high_rank = count / 2;
    double low = 0.0;
    double high = 0.0;
    double smallest = 0.0;
    double largest = 0.0;
    std::size_t position = 0;
    for (double const value : medians) {
        std::size_t rank = 0;
        std::size_t other = 0;
        for (double const compared : medians) {
            bool const is_before = compared < value || (other < position && !(value < compared));
            rank += is_before ? std::size_t{1} : std::size_t{0};
            ++other;
        }
        low = rank == low_rank ? value : low;
        high = rank == high_rank ? value : high;
        smallest = rank == 0 ? value : smallest;
        largest = rank + 1 == count ? value : largest;
        ++position;
    }
    double const median = low * 0.5 + high * 0.5;
    double const spread = count >= 2 && median > 0.0 ? (largest - smallest) / median : 0.0;
    return WindowSpread{.windows = count, .median = median, .spread = spread};
}

// ── Control ────────────────────────────────────────────────────
//
// A slow sample can come from the code or from the host.  Other work on the
// second hardware thread of a core takes a part of its units, and the thread of
// the bench still runs all the time.  So the pause check sees nothing, and under
// a hypervisor the steal clock sees nothing.  On a loaded core of the bench VM
// the same calls took 256 and 453 cycles, with the same instructions.
//
// Work on a core that shares the L3 cache makes each cache miss slower, also with
// a core of its own for each thread.  Five cores that fill memory in the L3 group
// of a bench made one read of the L3 cache 20 times slower there.
//
// The control is a fixed piece of code.  Run::measure runs it before the first
// window and after each window, between two samples.  Each window then has a
// reading at its start and at its end, and no sample holds one.  A reading has
// three parts, and the first two touch no memory:
//   - The chain: kControlChains calls of the chain of dependent adds of
//     CoreClock.  An add takes one cycle, so the chain gives the clock of the
//     core.  Other work on the core does not change it.
//   - The wide adds: kControlWides calls of adds that do not wait for each
//     other.  They use each unit of the core for an add, so other work on the
//     core makes them slower, up to two times.
//   - The memory reads: kControlLines loads, each of a line that the control
//     flushed before, and each after the load before it.  The lines stand in the
//     frame of the control, and they are in the cache again after the reads.
// Each part is the least of kControlRepeats repeats, so one interrupt changes no
// reading.  A reading takes about 5 us.  A partner thread of a bench spins for
// at least 10 us before it parks, so the control parks none.
//
// The adds of a reading are slow when one of the first two parts takes more than
// 1 / kControlShareDivisor more time than the best one (is_slow_part).  A window
// is slow when the adds at its start or at its end are slow.  The report counts
// the slow windows and their samples, and it keeps each sample in its
// percentiles.
//
// The time of a memory read changes from one to the next, also on a quiet host.
// So its reference is the median of a run and not the best reading, and a window
// takes the mean of its two readings.  A window has slow memory when that mean is
// more than kControlMemoryFactor times the least median of a run of the process.
// The report counts these windows apart, because the other threads of a bench can
// make them too.
//
// The best chain is the best one of the run, because two cores can have two
// clocks.  The best wide adds are also the best ones of the process, as the adds
// in one cycle.  So a run that is slow from its first window to its last one is
// slow by a run before it.  A process that is slow in each run has no such run,
// so the report gives the adds in one cycle and the time of a memory read too,
// and two processes compare by them.
//
// A bench with a loop of its own calls read_control() beside its samples, and it
// gives the readings to judge_control().

// The calls of the parts of one repeat, and the repeats of one reading.
inline constexpr std::size_t kControlChains = 32;
inline constexpr std::size_t kControlWides = 128;
inline constexpr std::size_t kControlLines = 8;
inline constexpr std::size_t kControlRepeats = 2;

// How many times the reference the memory reads of a window can take.  On a quiet
// host less than 0.1 % of the windows are over it.
inline constexpr double kControlMemoryFactor = 1.4;

// The share of the best part that a part can take more, as a divisor: 20 is 5 %.
// On a core with no other work less than 0.2 % of the readings are over it.
inline constexpr std::uint32_t kControlShareDivisor = 20;

// The most readings of a run: one before the first window, and one after each.
inline constexpr std::size_t kMaxControls = kMaxWindows + 1;

// One reading of the control: the least time of each part, in ticks of the TSC.
struct ControlReading {
    std::uint32_t chain = 0;
    std::uint32_t wide = 0;
    std::uint32_t memory = 0;
};

// Reads the control on the calling thread.  It is hot, so its loops keep the
// code of a hot loop also beside a cold caller, and it stays out of line, so it
// changes no code of its caller.
[[nodiscard, gnu::noinline, gnu::hot]] inline ControlReading read_control() noexcept {
    std::uint64_t const overhead = Timer::overhead_cycles();
    auto const least_ticks = [overhead](auto part, auto prepare) noexcept {
        std::uint64_t least = UINT64_MAX;
        for (std::size_t repeat = 0; repeat < kControlRepeats; ++repeat) {
            prepare();
            std::uint64_t const started = rdtsc_start();
            part();
            std::uint64_t const raw = rdtsc_end() - started;
            least = ::fixy::min(least, raw > overhead ? raw - overhead : std::uint64_t{0});
        }
        return ::fixy::saturating_narrow<std::uint32_t>(least);
    };
    auto const nothing = []() noexcept {};
    std::uint64_t value = 0;
    std::uint32_t const chain = least_ticks(
        [&value]() noexcept {
            for (std::size_t call = 0; call < kControlChains; ++call)
                detail::add_chain_(value);
        },
        nothing);
    do_not_optimize(value);
    std::uint32_t const wide = least_ticks(
        []() noexcept {
            for (std::size_t call = 0; call < kControlWides; ++call)
                detail::add_wide_();
        },
        nothing);

    // The steps between the lines go up by five and down by three, so no
    // prefetcher of a constant step loads a line before its turn.
    using Lines = ::fixy::FixedArray<detail::ControlLine, kControlLines>;
    Lines lines{detail::ControlLine{.next = 5}, detail::ControlLine{.next = 6}, detail::ControlLine{.next = 7},
                detail::ControlLine{.next = 0}, detail::ControlLine{.next = 1}, detail::ControlLine{.next = 2},
                detail::ControlLine{.next = 3}, detail::ControlLine{.next = 4}};
    std::uint64_t at = 0;
    std::uint32_t const memory = least_ticks(
        [&lines, &at]() noexcept {
            for (std::size_t load = 0; load < kControlLines; ++load)
                at = lines.at(::fixy::Index<kControlLines>::mask(at)).next;
        },
        [&lines]() noexcept {
            // The end read waits until each line is out of the caches.
            for (detail::ControlLine const& line : lines)
                detail::flush_line_(line);
            keep_in_memory(lines);
            static_cast<void>(rdtsc_end());
        });
    do_not_optimize(at);
    return ControlReading{.chain = chain, .wide = wide, .memory = memory};
}

// What judges the readings of a run beside themselves: the time of one tick of
// the TSC in nanoseconds, the step of the TSC in ticks (Timer), the most adds in
// one cycle that an earlier run of the process read, and the least median of the
// memory reads of such a run in ticks.  Zero stands for no earlier run.
struct ControlScale {
    double ns_per_tick = 0.0;
    std::uint64_t grain_ticks = 0;
    double best_adds_per_cycle = 0.0;
    std::uint32_t best_memory_ticks = 0;
    std::uint32_t pad_after_ticks = 0;
};

// The control of one run, judged.
struct Control {
    std::size_t readings = 0;
    std::size_t slow_windows = 0;
    std::size_t slow_samples = 0;
    // The clock of the core by the best chain, in GHz, or zero with no
    // calibration of the TSC.
    double core_ghz = 0.0;
    // The adds in one cycle of the core by the best wide adds of the run.
    double adds_per_cycle = 0.0;
    // The time of the slowest chain and of the slowest wide adds of the run, as a
    // factor of the best one.
    double slowest_chain = 0.0;
    double slowest_wide = 0.0;
    // The windows with slow memory and their samples, the median time of one
    // memory read in nanoseconds, and the slowest window as a factor of the
    // reference.
    std::size_t slow_memory_windows = 0;
    std::size_t slow_memory_samples = 0;
    double memory_ns = 0.0;
    double slowest_memory = 0.0;
};

// The median of the memory reads of a run in ticks: the lower one of the two
// middle values of an even count, or zero for no reading.  Complexity: quadratic
// in the readings.
[[nodiscard]] constexpr std::uint32_t median_memory_ticks(::fixy::View<ControlReading const> readings) noexcept {
    for (ControlReading const& reading : readings) {
        std::size_t below = 0;
        std::size_t not_above = 0;
        for (ControlReading const& other : readings) {
            below += other.memory < reading.memory ? std::size_t{1} : std::size_t{0};
            not_above += other.memory <= reading.memory ? std::size_t{1} : std::size_t{0};
        }
        std::size_t const rank = (readings.size() - 1) / 2;
        if (below <= rank && rank < not_above) return reading.memory;
    }
    return 0;
}

// True when a part of a reading took more time than its share over the best one
// (the control).  Two steps of the TSC are always allowed, because the best part
// and this one can each stand one step away from their time.
[[nodiscard]] constexpr bool is_slow_part(double ticks, double best, std::uint64_t grain_ticks) noexcept {
    double const allowed = ::fixy::max(best / double{kControlShareDivisor}, 2.0 * static_cast<double>(grain_ticks));
    return ticks > best + allowed;
}

// The adds in one cycle of the core of wide adds beside a chain, or zero for a
// part with no time.
[[nodiscard]] constexpr double adds_per_cycle_of(double chain_ticks, double wide_ticks) noexcept {
    if (!(chain_ticks > 0.0) || !(wide_ticks > 0.0)) return 0.0;
    double const chain_adds = static_cast<double>(kControlChains) * double{detail::kClockAdds};
    double const wide_adds = static_cast<double>(kControlWides) * double{detail::kWideAdds};
    return wide_adds / wide_ticks * (chain_ticks / chain_adds);
}

// Judges the readings of a run (the control).  readings holds the reading before
// the first window and the reading after each window, and ends holds the count of
// the samples at the end of each window.  A window with no two readings is not
// judged.  Complexity: linear in the readings.
[[nodiscard]] constexpr Control judge_control(::fixy::View<ControlReading const> readings,
                                              ::fixy::View<std::size_t const> ends,
                                              ControlScale const& scale) noexcept {
    if (readings.size() == 0) return Control{};
    std::uint32_t best_chain = UINT32_MAX;
    std::uint32_t best_wide = UINT32_MAX;
    std::uint32_t last_chain = 0;
    std::uint32_t last_wide = 0;
    for (ControlReading const& reading : readings) {
        best_chain = ::fixy::min(best_chain, reading.chain);
        best_wide = ::fixy::min(best_wide, reading.wide);
        last_chain = ::fixy::max(last_chain, reading.chain);
        last_wide = ::fixy::max(last_wide, reading.wide);
    }
    double const chain = best_chain;
    double wide = best_wide;
    Control judged{.readings = readings.size(), .adds_per_cycle = adds_per_cycle_of(chain, wide)};
    if (chain > 0.0 && scale.ns_per_tick > 0.0) {
        double const chain_adds = static_cast<double>(kControlChains) * double{detail::kClockAdds};
        judged.core_ghz = chain_adds / (chain * scale.ns_per_tick);
    }
    // The wide adds that this clock gives at the best share of the process.
    if (judged.adds_per_cycle > 0.0 && scale.best_adds_per_cycle > judged.adds_per_cycle)
        wide *= judged.adds_per_cycle / scale.best_adds_per_cycle;
    judged.slowest_chain = chain > 0.0 ? last_chain / chain : 0.0;
    judged.slowest_wide = wide > 0.0 ? last_wide / wide : 0.0;
    std::uint32_t const median = median_memory_ticks(readings);
    bool const has_better_run = scale.best_memory_ticks > 0 && scale.best_memory_ticks < median;
    double const memory = has_better_run ? scale.best_memory_ticks : median;
    judged.memory_ns = median * scale.ns_per_tick / static_cast<double>(kControlLines);

    auto const is_slow = [&](ControlReading const& reading) noexcept {
        return is_slow_part(reading.chain, chain, scale.grain_ticks)
            || is_slow_part(reading.wide, wide, scale.grain_ticks);
    };
    std::size_t begin = 0;
    std::size_t window = 0;
    for (std::size_t const end : ends) {
        std::size_t const samples = end > begin ? end - begin : 0;
        for (auto const early : readings.get(window)) {
            for (auto const late : readings.get(window + 1)) {
                if (is_slow(*early) || is_slow(*late)) {
                    judged.slow_windows += 1;
                    judged.slow_samples += samples;
                }
                double const mean = early->memory * 0.5 + late->memory * 0.5;
                double const factor = memory > 0.0 ? mean / memory : 0.0;
                judged.slowest_memory = ::fixy::max(judged.slowest_memory, factor);
                if (factor > kControlMemoryFactor) {
                    judged.slow_memory_windows += 1;
                    judged.slow_memory_samples += samples;
                }
            }
        }
        begin = end;
        ++window;
    }
    return judged;
}

// The control that a test plants in place of each reading of a run
// (Run::control_for_test): the same fast reading at each place, wide adds of twice
// the time at the place slow_reading, and memory reads of four times the time at
// the place slow_memory.  kNoPlantedReading names no place.  A plant is a value and
// no borrow, as each plant of a Run.
inline constexpr std::uint32_t kNoPlantedReading = UINT32_MAX;
struct PlantedControl {
    std::uint32_t slow_reading = kNoPlantedReading;
    std::uint32_t slow_memory = kNoPlantedReading;

    [[nodiscard]] constexpr ControlReading reading_at(std::size_t place) const noexcept {
        return ControlReading{.chain = 1500,
                              .wide = place == slow_reading ? 3000U : 1500U,
                              .memory = place == slow_memory ? 8000U : 2000U};
    }
};

namespace detail {

// Judges the readings of a run on this host, and keeps the most adds in one cycle
// and the least median of the memory reads of the runs of the process (the
// control).
[[nodiscard]] inline Control judge_control_of_process(::fixy::View<ControlReading const> readings,
                                                      ::fixy::View<std::size_t const> ends) noexcept {
    // The adds in one cycle, in thousandths, because the largest value of an
    // atomic needs an integer.
    static constinit ::fixy::Atomic<std::uint32_t> best_milli_adds{std::uint32_t{0}};
    static constinit ::fixy::Atomic<std::uint32_t> best_memory{std::uint32_t{UINT32_MAX}};
    std::uint32_t const memory = median_memory_ticks(readings);
    std::uint32_t const before = memory > 0 ? best_memory.fetch_min_acq_rel(memory) : best_memory.load_acquire();
    Control const judged = judge_control(readings, ends,
                                         ControlScale{.ns_per_tick = Timer::ns_per_cycle(),
                                                      .grain_ticks = Timer::grain_cycles(),
                                                      .best_adds_per_cycle = best_milli_adds.load_acquire() / 1000.0,
                                                      .best_memory_ticks = before == UINT32_MAX ? 0U : before});
    static_cast<void>(
        best_milli_adds.fetch_max_acq_rel(::fixy::saturating_narrow<std::uint32_t>(judged.adds_per_cycle * 1000.0)));
    return judged;
}

}  // namespace detail

// ── Report ────────────────────────────────────────────────────────

// The longest name of a Run, of a Report and of a side of a Compare, in
// bytes.  The longest name of a bench of the tree holds 55 bytes.
inline constexpr std::size_t kNameBytes = 128;

// The name of a Run, of a Report and of a side of a Compare.  It owns its
// bytes, so a report keeps its name after the text that a bench formatted it
// from ends.
using RunName = ::fixy::FixedText<kNameBytes>;

// The name of a text.  A text longer than kNameBytes ends the process, because
// a cut name would name a different row.  Complexity: one copy of the text.
[[nodiscard]] inline RunName name_of(::fixy::TextView text) noexcept {
    RunName name{};
    if (name.append(text).is_err()) {
        ::fixy::fatal("the name of a bench row holds {} bytes, and a name holds at most {}: '{}'", text.size(),
                      kNameBytes, text);
    }
    return name;
}

// The name of a row that a bench formats from its parts, such as a count of
// threads, with the text and the arguments of the Report family.  A text
// longer than kNameBytes ends the process, as for name_of.
template <class... Args>
    requires(::fixy::Formattable<Args> && ...)
[[nodiscard]] RunName format_name(::fixy::Fmt<std::type_identity_t<Args>...> const& fmt, Args... args) noexcept {
    RunName name{};
    if (::fixy::format(name, fmt, args...).is_err()) {
        ::fixy::fatal("the name of a bench row holds more than {} bytes: '{}'", kNameBytes, name.view());
    }
    return name;
}

// Writes a line of a bench, such as its header, to standard output, with the
// text and the arguments of the Report family.  A bench writes each of its
// lines through print(), and an error line through report() to Sink::Err.
//
// Print doors
//   report() is a cold function.  GCC takes each block after a call of a cold
//   function in main for code that runs rarely, so a report() before the rows
//   moves the rows to cold code: GCC optimizes them for size, puts them in
//   .text.unlikely, and calls the body of each row in place of an inline copy.
//   A function whose body is only a call of report() is cold for GCC too: its
//   blocks all call a cold function, so GCC marks it as unlikely executed, and
//   a call of it is a cold call in its caller.  So print() and each other door
//   of the harness that prints is noipa.  Its caller then knows nothing of its
//   body, as of a function of a different unit, and a call of it can end its
//   block, so GCC does not take the blocks after it for cold code.  The rows
//   after such a call stay in the hot code of main.  The scan of the bench
//   binaries refuses a timed body in cold code (test/bench_windows/
//   check_windows.py, the placement), and its probe holds a door of the cold
//   form as its control.
template <class... Args>
    requires(::fixy::Formattable<Args> && ...)
[[gnu::noipa]] void print(::fixy::Fmt<std::type_identity_t<Args>...> const& fmt, Args... args) noexcept {
    ::fixy::report(::fixy::Sink::Out, fmt, args...);
}

namespace detail {

// The text of a time in nanoseconds for the columns of a report: the value
// with two decimals in ns, µs, ms or s, the largest unit in which the value is
// at least 1, and the unit after it, as "12.35ns" or "1.00µs".  A value whose
// digits do not fit 32 bytes, at least 10^29 s, writes nan before the unit.
// µs is two bytes of UTF-8, so a column of 9 bytes holds "999.99µs".
using NsText = ::fixy::FixedText<40>;

[[nodiscard]] inline NsText ns_text(double ns) noexcept {
    ::fixy::TextView unit{"ns"};
    double scaled = ns;
    if (ns >= 1e9) {
        unit = ::fixy::TextView{"s"};
        scaled = ns / 1e9;
    } else if (ns >= 1e6) {
        unit = ::fixy::TextView{"ms"};
        scaled = ns / 1e6;
    } else if (ns >= 1e3) {
        unit = ::fixy::TextView{"µs"};
        scaled = ns / 1e3;
    }
    ::fixy::FixedText<32> digits{};
    const bool is_cut = ::fixy::format(digits, "{}", ::fixy::Fixed<2>{scaled}).is_err();
    NsText text{};
    static_cast<void>(::fixy::format(text, "{}{}", is_cut ? ::fixy::TextView{"nan"} : digits.view(), unit));
    return text;
}

// The JSON text of a name: the characters between two quotes, with each
// character that a JSON parser refuses in a string written as its escape of
// RFC 8259.  A name holds at most kNameBytes characters, and an escape at
// most 6, so the text holds each name.
using JsonName = ::fixy::FixedText<2 + 6 * kNameBytes>;

[[nodiscard]] inline JsonName json_name_of(::fixy::TextView name) noexcept {
    JsonName text{};
    const auto put = [&text](::fixy::TextView part) noexcept {
        if (text.append(part).is_err()) ::fixy::fatal("the JSON text of a name holds each escaped name");
    };
    put(::fixy::TextView{"\""});
    for (char const character : name) {
        const auto code = static_cast<unsigned char>(character);
        switch (code) {
            case '"':
                put(::fixy::TextView{"\\\""});
                break;
            case '\\':
                put(::fixy::TextView{"\\\\"});
                break;
            case '\b':
                put(::fixy::TextView{"\\b"});
                break;
            case '\f':
                put(::fixy::TextView{"\\f"});
                break;
            case '\n':
                put(::fixy::TextView{"\\n"});
                break;
            case '\r':
                put(::fixy::TextView{"\\r"});
                break;
            case '\t':
                put(::fixy::TextView{"\\t"});
                break;
            default:
                if (code < 0x20) {
                    ::fixy::FixedText<8> escape{};
                    static_cast<void>(::fixy::format(escape, "\\u{}", ::fixy::Hex<4>{std::uint16_t{code}}));
                    put(escape.view());
                } else if (text.append(character).is_err()) {
                    ::fixy::fatal("the JSON text of a name holds each escaped name");
                }
        }
    }
    put(::fixy::TextView{"\""});
    return text;
}

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
// The unit of a counter of the sense hub in the BPF line of a report.
enum class BpfUnit : std::uint8_t {
    Count,
    Ns,
    Bytes
};

// One counter of the BPF line and of the BPF part of the JSON of a report:
// its label, its slot of the snapshot, and its unit.
struct BpfField {
    ::fixy::TextView label{};
    ::crucible::perf::Idx idx{};
    BpfUnit unit = BpfUnit::Count;
};

// Every counter whose (post - pre) is meaningful. Order = the story
// the reader walks: first what interrupted us, then what the bench
// touched (memory → sync → I/O → thread mgmt), finally reliability.
inline constexpr ::fixy::FixedArray<BpfField, 52> kBpfFields{
    // Scheduling interference.
    // preempt and voluntary count the switches of one thread, the thread that loaded the sense hub.
    BpfField{"preempt", ::crucible::perf::SCHED_CTX_INVOL, BpfUnit::Count},
    BpfField{"voluntary", ::crucible::perf::SCHED_CTX_VOL, BpfUnit::Count},
    BpfField{"migrate", ::crucible::perf::SCHED_MIGRATIONS, BpfUnit::Count},
    BpfField{"runtime", ::crucible::perf::SCHED_RUNTIME_NS, BpfUnit::Ns},
    BpfField{"wait", ::crucible::perf::SCHED_WAIT_NS, BpfUnit::Ns},
    BpfField{"sleep", ::crucible::perf::SCHED_SLEEP_NS, BpfUnit::Ns},
    BpfField{"iowait", ::crucible::perf::SCHED_IOWAIT_NS, BpfUnit::Ns},
    BpfField{"blocked", ::crucible::perf::SCHED_BLOCKED_NS, BpfUnit::Ns},
    BpfField{"softirq", ::crucible::perf::SOFTIRQ_STOLEN_NS, BpfUnit::Ns},
    BpfField{"wake_rx", ::crucible::perf::WAKEUPS_RECEIVED, BpfUnit::Count},
    BpfField{"wake_tx", ::crucible::perf::WAKEUPS_SENT, BpfUnit::Count},
    BpfField{"freq_chg", ::crucible::perf::CPU_FREQ_CHANGES, BpfUnit::Count},
    BpfField{"tid_new", ::crucible::perf::THREADS_CREATED, BpfUnit::Count},
    BpfField{"tid_end", ::crucible::perf::THREADS_EXITED, BpfUnit::Count},

    // Memory.
    BpfField{"mmap", ::crucible::perf::MEM_MMAP_COUNT, BpfUnit::Count},
    BpfField{"munmap", ::crucible::perf::MEM_MUNMAP_COUNT, BpfUnit::Count},
    BpfField{"brk", ::crucible::perf::MEM_BRK_CALLS, BpfUnit::Count},
    BpfField{"reclaim_n", ::crucible::perf::DIRECT_RECLAIM_COUNT, BpfUnit::Count},
    BpfField{"reclaim_t", ::crucible::perf::DIRECT_RECLAIM_NS, BpfUnit::Ns},
    BpfField{"swap_out", ::crucible::perf::SWAP_OUT_PAGES, BpfUnit::Count},
    BpfField{"thp_ok", ::crucible::perf::THP_COLLAPSE_OK, BpfUnit::Count},
    BpfField{"thp_fail", ::crucible::perf::THP_COLLAPSE_FAIL, BpfUnit::Count},
    BpfField{"numa", ::crucible::perf::NUMA_MIGRATE_PAGES, BpfUnit::Count},
    BpfField{"compact", ::crucible::perf::COMPACTION_STALLS, BpfUnit::Count},
    BpfField{"extfrag", ::crucible::perf::EXTFRAG_EVENTS, BpfUnit::Count},

    // Sync contention.
    BpfField{"futex", ::crucible::perf::FUTEX_WAIT_COUNT, BpfUnit::Count},
    BpfField{"futex_t", ::crucible::perf::FUTEX_WAIT_NS, BpfUnit::Ns},
    BpfField{"klock", ::crucible::perf::KERNEL_LOCK_COUNT, BpfUnit::Count},
    BpfField{"klock_t", ::crucible::perf::KERNEL_LOCK_NS, BpfUnit::Ns},

    // I/O (syscall-level).
    BpfField{"read", ::crucible::perf::IO_READ_BYTES, BpfUnit::Bytes},
    BpfField{"write", ::crucible::perf::IO_WRITE_BYTES, BpfUnit::Bytes},
    BpfField{"r_ops", ::crucible::perf::IO_READ_OPS, BpfUnit::Count},
    BpfField{"w_ops", ::crucible::perf::IO_WRITE_OPS, BpfUnit::Count},
    BpfField{"fd_open", ::crucible::perf::FD_OPEN_OPS, BpfUnit::Count},

    // Block I/O (device-level).
    BpfField{"disk_r", ::crucible::perf::DISK_READ_BYTES, BpfUnit::Bytes},
    BpfField{"disk_w", ::crucible::perf::DISK_WRITE_BYTES, BpfUnit::Bytes},
    BpfField{"disk_t", ::crucible::perf::DISK_IO_LATENCY_NS, BpfUnit::Ns},
    BpfField{"disk_n", ::crucible::perf::DISK_IO_COUNT, BpfUnit::Count},
    BpfField{"pg_miss", ::crucible::perf::PAGE_CACHE_MISSES, BpfUnit::Count},
    BpfField{"readahead", ::crucible::perf::READAHEAD_PAGES, BpfUnit::Count},
    BpfField{"unplug", ::crucible::perf::IO_UNPLUG_COUNT, BpfUnit::Count},
    BpfField{"throttle", ::crucible::perf::WRITE_THROTTLE_JIFFIES, BpfUnit::Count},

    // Network.
    BpfField{"tx", ::crucible::perf::NET_TX_BYTES, BpfUnit::Bytes},
    BpfField{"rx", ::crucible::perf::NET_RX_BYTES, BpfUnit::Bytes},
    BpfField{"retrans", ::crucible::perf::TCP_RETRANSMIT_COUNT, BpfUnit::Count},
    BpfField{"rst", ::crucible::perf::TCP_RST_SENT, BpfUnit::Count},
    BpfField{"sk_err", ::crucible::perf::TCP_ERROR_COUNT, BpfUnit::Count},
    BpfField{"skb_drop", ::crucible::perf::SKB_DROP_COUNT, BpfUnit::Count},
    BpfField{"cng_loss", ::crucible::perf::TCP_CONG_LOSS, BpfUnit::Count},

    // Reliability (delta-meaningful signals only).
    BpfField{"sig_fatal", ::crucible::perf::SIGNAL_FATAL_COUNT, BpfUnit::Count},
    BpfField{"oom_kills", ::crucible::perf::OOM_KILLS_SYSTEM, BpfUnit::Count},
    BpfField{"mce", ::crucible::perf::MCE_COUNT, BpfUnit::Count},
};

// The page faults of the process until now, or zeros when a filter of system calls refuses the
// read.  The kernel counts them itself, so they are no counters of the sense hub.
[[nodiscard]] inline ::fixy::process::PageFaults read_process_faults() noexcept {
    const ::fixy::TestRunnerCtx runner{::foundation::effects::testing::test()};
    return ::fixy::process::read_page_faults(runner).ok().value_or(::fixy::process::PageFaults{});
}
#endif

}  // namespace detail

// Cycle floor
//
// A row whose median call takes less than kCycleFloor cycles of the core
// (CoreClock) is Not valid.  A body that does one load in each call takes
// one cycle a call, so a floor of one cycle marks correct rows.  A loop that
// lost the work of its body holds only its counter, and it takes one cycle a
// call too, so the time cannot tell the two apart.  Only an unrolled loop of
// the counter goes below one cycle, such as two calls in each cycle.  So the
// floor catches that case, and it keeps a margin for the noise of the clock
// of the core.  The scan of the timed windows (test/bench_windows) catches
// the loop that is not unrolled.
inline constexpr double kCycleFloor = 0.75;

// Indirect branches
//
// A call through an address runs at full speed only when the processor predicts
// its target.  In some processes the processor mispredicts most of the calls of
// one loop, and the same code then takes two or three times as long.  Such a row
// measures the branch predictor and not its body.  So the harness counts the
// indirect branches of the measuring thread in user space over the sampled loop,
// and it counts those that the processor mispredicted.  A row whose share is over
// kIndirectMissBound gets a mark, and it stays valid.
//
// A row shows no share when it makes less than kLeastBranches indirect branches, or
// less than one in kCallsOfOneBranch calls of its body.  The branches of the harness
// between two samples then decide the share, and not the body.
//
// The counters follow the measuring thread, so the count holds no other thread of
// the bench.  The events are events of AMD.  On a host of another vendor, on a host
// whose kernel refuses a counter, and in a run where a counter had to wait for its
// turn, a report has no count, and its JSON leaves the three fields out.
inline constexpr double kIndirectMissBound = 0.01;
inline constexpr double kCallsOfOneBranch = 100.0;
inline constexpr std::uint64_t kLeastBranches = 1000;

// The indirect branches of one thread without its returns, and those of them that
// the processor mispredicted.
struct IndirectBranches final {
    std::uint64_t retired = 0;
    std::uint64_t mispredicted = 0;

    // The part of the branches that the processor mispredicted, from 0 to 1.
    [[nodiscard]] constexpr double miss_share() const noexcept {
        return retired == 0 ? 0.0 : static_cast<double>(mispredicted) / static_cast<double>(retired);
    }
};

namespace detail {

// The codes of the two events in the manual of AMD: the retired indirect branches,
// and the retired indirect branches that the processor mispredicted.
inline constexpr ::fixy::perf::EventConfig kAmdIndirectBranches{0xCC};
inline constexpr ::fixy::perf::EventConfig kAmdIndirectMisses{0xCA};

// The two open counters of one thread.
struct IndirectCounters final {
    ::fixy::perf::PerfEventHandle retired{};
    ::fixy::perf::PerfEventHandle mispredicted{};
};

// Opens a counter of the calling thread for an event of its processor, or gives no
// value when the kernel refuses it.
[[nodiscard]] inline ::fixy::Option<::fixy::perf::PerfEventHandle>
open_processor_counter(::fixy::perf::EventConfig code) noexcept {
    const ::fixy::TestRunnerCtx runner{::foundation::effects::testing::test()};
    return ::fixy::perf::mint_perf_event(runner, ::fixy::perf::processor_event(code), ::fixy::perf::SamplePeriod{0},
                                         ::fixy::process::current_thread(runner))
        .ok()
        .map([](::fixy::Linear<::fixy::perf::PerfEventHandle> opened) noexcept { return std::move(opened).consume(); });
}

// Opens the two counters of the calling thread, or gives no value on a host with no
// count (the indirect branches).
[[nodiscard]] inline ::fixy::Option<IndirectCounters> open_indirect_counters() noexcept {
    if ((*harness_topology()).cpu_vendor() != ::fixy::TextView{"AuthenticAMD"}) return ::fixy::none;
    return open_processor_counter(kAmdIndirectBranches).and_then([](::fixy::perf::PerfEventHandle retired) noexcept {
        return open_processor_counter(kAmdIndirectMisses)
            .map([&retired](::fixy::perf::PerfEventHandle mispredicted) noexcept {
                return IndirectCounters{.retired = std::move(retired), .mispredicted = std::move(mispredicted)};
            });
    });
}

// The counts of the two counters since their open.  No value with no counter, after a
// read that failed, or when a counter had to wait for its turn, because the share of
// two parts of a time tells nothing.  Costs two system calls.
[[nodiscard]] inline ::fixy::Option<IndirectBranches>
read_indirect_branches(::fixy::Option<IndirectCounters> const& counters) noexcept {
    return counters.match(
        [](IndirectCounters const& open) noexcept -> ::fixy::Option<IndirectBranches> {
            const ::fixy::TestRunnerCtx runner{::foundation::effects::testing::test()};
            auto const whole_count = [&runner](::fixy::perf::PerfEventHandle const& counter) noexcept {
                return ::fixy::perf::read_timed_count(runner, counter.ref())
                    .ok()
                    .and_then([](::fixy::perf::TimedCount read) noexcept { return read.whole(); });
            };
            for (std::uint64_t const retired : whole_count(open.retired)) {
                for (std::uint64_t const mispredicted : whole_count(open.mispredicted))
                    return ::fixy::some(IndirectBranches{.retired = retired, .mispredicted = mispredicted});
            }
            return ::fixy::none;
        },
        []() noexcept -> ::fixy::Option<IndirectBranches> { return ::fixy::none; });
}

// The branches between two reads of one pair of counters, or no value when a read
// has no value.
[[nodiscard]] constexpr ::fixy::Option<IndirectBranches>
branches_between(::fixy::Option<IndirectBranches> const& before,
                 ::fixy::Option<IndirectBranches> const& after) noexcept {
    for (IndirectBranches const& first : before) {
        for (IndirectBranches const& last : after) {
            return ::fixy::some(IndirectBranches{.retired = last.retired - first.retired,
                                                 .mispredicted = last.mispredicted - first.mispredicted});
        }
    }
    return ::fixy::none;
}

}  // namespace detail

// A report owns each of its parts: the name and the samples own their bytes,
// and each other part is a plain value.  So a report moves to another
// thread, and it states sendable (foundation/Transfer.h), which the pointer
// of the samples hides.
struct[[= ::foundation::transfer::sendable{}]] Report {
    RunName name{};
    size_t batch = 1;  // > 1 → pct over batch means  // TODO: strong type
    // The CPU of the pin, or no value for no pin and for a Run::fan_out
    // measurement.
    ::fixy::Option<::fixy::CpuIndex> pinned_cpu{};
    // The CPUs that the measuring thread and the threads of its body could
    // use: 1 for a pin to one CPU, the CPUs that isolcpus did not isolate
    // for Run::fan_out, 0 when the harness set no affinity.
    size_t pinned_cpu_count = 0;
    double wall_ns = 0;  // total measurement wall time
    double drift_pct = 0;  // |first-half - second-half p50| / p50
    bool drift_flag = false;  // drift_pct > 10 %
    Percentiles pct{};

    // sysfs-derived frequency bracketing (not PMU).
    uint64_t freq_start_hz = 0;  // scaling_cur_freq at run start
    uint64_t freq_end_hz = 0;  // scaling_cur_freq at run end
    bool freq_drift_flag = false;

    // The cycles of the core of the mean call: its ns times the cycles of
    // the core in one ns of this run (CoreClock).  These are cycles of the
    // time of the core, not cycles that the PMU counts.
    double cycles_per_op = 0;

    // The cycles of the core of the median call, or 0 when the TSC has no
    // calibration (the cycle floor).
    double p50_cycles = 0;

    // The indirect branches of the measuring thread over the sampled loop, and true when
    // the run counted them (the indirect branches).  Each reader takes them through
    // counted_branches().  A list holds its reports in a union, so no Option stands here.
    IndirectBranches indirect_branches{};
    bool has_indirect_branches = false;

    // The time that the threads of the run lost over the sampled loop (the
    // pause check).  A pause over kPauseBoundNs makes the run not valid.
    Pause pause{};

    // The medians of the windows of the sampled loop, how the windows were
    // judged, and the count of the windows whose own pause is over
    // kPauseBoundNs (the windows).  window_basis is LostTime when the windows
    // were judged, and NotMeasured when the measuring thread slept in the loop.
    WindowSpread windows{};
    PauseBasis window_basis = PauseBasis::NotMeasured;
    std::size_t paused_windows = 0;

    // The judgment of each window.  is_window_judged is true when the windows
    // judged the run, and window_rule names the rule.  Spin: the measuring
    // thread made no sleep, each other thread spun, and the lost time of each
    // judged thread judges each window.  Park: a thread parked or the
    // measuring thread slept, the steal clock loaded, and the steal of each
    // core of the claim judges each window (is_clean_steal_window).
    // window_count counts the windows, clean_windows the clean ones,
    // judged_threads the other threads that the windows judged, and window_ns
    // is the planned length of a window.  clean_pct holds the percentiles of
    // the samples of the clean windows when the report has the clean windows
    // that it needs (clean_windows_needed), and else no sample.
    // window_lost_ns holds the loss of the measuring thread in each window,
    // then the loss of each judged thread in each window.  window_steal_ns
    // holds the largest steal of a core in each window of the rule park, and
    // steal_unknown_windows counts its windows whose steal is not known.
    bool is_window_judged = false;
    WindowRule window_rule = WindowRule::None;
    std::size_t window_count = 0;
    std::size_t clean_windows = 0;
    std::size_t judged_threads = 0;
    std::size_t steal_unknown_windows = 0;
    std::uint64_t window_ns = 0;
    Percentiles clean_pct{};
    ::fixy::HeapArray<std::uint64_t> window_lost_ns{};
    ::fixy::HeapArray<std::uint64_t> window_steal_ns{};

    // The control beside the windows of the run, with no reading for a report
    // that no Run made (the control).
    Control control{};

    // True when the windows judged the report and it has the clean windows
    // that its percentiles of the clean windows need.
    [[nodiscard]] bool has_clean_windows() const noexcept {
        return is_window_judged && window_count > 0 && clean_windows >= clean_windows_needed(window_count);
    }

    // Kernel-side context via eBPF sense hub. All zero when BPF is
    // unavailable. The growth of each counter over the measured run, and
    // the value after the run for each one that stands at a level
    // (is_level of crucible/perf/SenseHub.h).
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    ::crucible::perf::Snapshot bpf_delta{};
    size_t bpf_attached = 0;  // # programs the kernel accepted
    // The page faults of the process over the measured run, which the kernel counts.
    ::fixy::process::PageFaults faults{};

    // SchedSwitch off-CPU drill-down for the bench window.  Pre/post
    // are timeline_write_index() captures (~1 ns each, no syscall);
    // events in [pre, post) are the off-CPU records that completed
    // during this run.  At print time we walk that range and keep a
    // sorted top-K of the longest off-CPU spikes — explains *which*
    // preempts cost the most when SenseHub's `preempt`/`wait` deltas
    // are non-zero.  K=5 covers the common diagnosis scenario (a few
    // big spikes + many tiny ones); the `(×N)` suffix on print
    // discloses the total event count when N > K.  All zero on
    // systems without SchedSwitch loaded.
    uint64_t sched_pre_idx = 0;
    uint64_t sched_post_idx = 0;
    detail::OffCpuTop sched_offcpu{};
#endif

    ::fixy::HeapArray<double> samples{};  // kept for bootstrap_ci, compare

    // Report owns a potentially-large sample vector (~100k doubles by
    // default = 800 KB). Copying is almost always an accidental pessim-
    // ization — accepted callers either take `const Report&` (compare,
    // print_*) or move from a return value. Delete copy, keep move.
    Report() = default;
    ~Report() = default;
    Report(const Report&) =
        delete("copy of Report is almost always unintentional; use move semantics or pass by const&");
    Report&
    operator=(const Report&) = delete("copy-assignment of Report is almost always unintentional; use move or const&");
    Report(Report&&) noexcept = default;
    Report& operator=(Report&&) noexcept = default;

    // Bootstrap CI on a sample percentile. Returns CI{0,0} on insufficient
    // samples (n < 30) — callers that need to distinguish "no data" from
    // a genuine interval centred at zero should use `ci_opt()`, which
    // surfaces the "not enough samples" case as no value.
    //
    // Marked noexcept: bootstrap_ci allocates std::vectors, but OOM in
    // this project aborts() per the MemSafe axiom, so throwing here is
    // structurally impossible and std::terminate via the noexcept barrier
    // is the desired outcome if an allocator ever did throw.
    [[nodiscard]] CI ci(double frac, size_t B = 1000) const noexcept {
        return bootstrap_ci(::fixy::View<const double>{samples.view()}, frac, B);
    }

    // Same as ci() but distinguishes "insufficient samples" (none) from a
    // computed interval.  A CI with lo == hi == 0 from 30 or more samples is
    // still a value.
    [[nodiscard]] ::fixy::Option<CI> ci_opt(double frac, size_t B = 1000) const {
        if (samples.size() < 30) return ::fixy::none;
        return ::fixy::some(bootstrap_ci(::fixy::View<const double>{samples.view()}, frac, B));
    }

    [[nodiscard]] bool noisy(double cv_threshold = 0.05) const noexcept { return pct.cv > cv_threshold; }

    // True when the median call takes less than kCycleFloor cycles of the
    // TSC, so the row is not valid (the cycle floor).
    [[nodiscard]] bool is_below_cycle_floor() const noexcept { return p50_cycles > 0.0 && p50_cycles < kCycleFloor; }

    // The indirect branches of the row, or no value in a run with no count.
    [[nodiscard]] ::fixy::Option<IndirectBranches> counted_branches() const noexcept {
        if (!has_indirect_branches) return ::fixy::none;
        return ::fixy::some(indirect_branches);
    }
    void keep_branches(::fixy::Option<IndirectBranches> const& counted) noexcept {
        has_indirect_branches = counted.is_some();
        for (IndirectBranches const& branches : counted)
            indirect_branches = branches;
    }

    // The part of the indirect branches of the row that the processor mispredicted,
    // or no value for a row with no count or with too few of them (the indirect
    // branches).
    [[nodiscard]] ::fixy::Option<double> indirect_miss_share() const noexcept {
        const double calls = static_cast<double>(pct.n) * static_cast<double>(batch);
        for (IndirectBranches const& counted : counted_branches()) {
            const bool is_rare = static_cast<double>(counted.retired) * kCallsOfOneBranch < calls;
            if (!is_rare && counted.retired >= kLeastBranches) return ::fixy::some(counted.miss_share());
        }
        return ::fixy::none;
    }

    // True when the processor mispredicted more of the indirect branches of the row
    // than kIndirectMissBound.
    [[nodiscard]] bool has_mispredicted_calls() const noexcept {
        return indirect_miss_share().value_or(0.0) > kIndirectMissBound;
    }

    // Writes the summary line of the report to standard output, then the
    // pause line when the pause is over its bound, then the BPF line.  The
    // columns of the times are 9 bytes wide and the column of max 10 bytes,
    // and µs is two bytes of UTF-8, so a column of µs holds one character
    // less.  It is noipa, so its report() calls stay out of a caller that
    // measures more rows after it (the print doors of print()).
    [[gnu::noipa]] void print_text() const noexcept {
        using ::fixy::Align;
        using ::fixy::Fixed;
        using ::fixy::Padded;
        using ::fixy::Sink;
        const detail::NsText p50_text = detail::ns_text(pct.p50);
        const detail::NsText p90_text = detail::ns_text(pct.p90);
        const detail::NsText p99_text = detail::ns_text(pct.p99);
        const detail::NsText p999_text = detail::ns_text(pct.p99_9);
        const detail::NsText max_text = detail::ns_text(pct.max);
        const detail::NsText mean_text = detail::ns_text(pct.mean);
        const detail::NsText sigma_text = detail::ns_text(pct.stddev);
        ::fixy::report(Sink::Out, "  {}  p50={}  p90={}  p99={}  p99.9={}  max={}  μ={}  σ={}  cv={}%",
                       Padded<38, Align::Left>{name.view()}, Padded<9>{p50_text.view()}, Padded<9>{p90_text.view()},
                       Padded<9>{p99_text.view()}, Padded<9>{p999_text.view()}, Padded<10>{max_text.view()},
                       Padded<9>{mean_text.view()}, Padded<9>{sigma_text.view()}, Fixed<1, 4>{pct.cv * 100.0});
        if (windows.windows > 0) print_windows_();

        if (cycles_per_op > 0.0) {
            ::fixy::report(Sink::Out, "  cyc={}", Fixed<1, 7>{cycles_per_op});
        }
        if (freq_start_hz > 0) {
            ::fixy::report(Sink::Out, "  @{}GHz", Fixed<2>{static_cast<double>(freq_start_hz) / 1e9});
        }
        if (control.core_ghz > 0.0) {
            ::fixy::report(Sink::Out, "  core={}GHz", Fixed<2>{control.core_ghz});
        }
        ::fixy::report(Sink::Out, "  n={}", pct.n);
        if (pinned_cpu_count > 1) {
            ::fixy::report(Sink::Out, "  cpus={}", pinned_cpu_count);
        } else {
            for (::fixy::CpuIndex const cpu : pinned_cpu) {
                ::fixy::report(Sink::Out, "  cpu{}", cpu.raw());
            }
        }
        if (batch > 1) ::fixy::report(Sink::Out, "  [batch-avg]");
        if (noisy()) ::fixy::report(Sink::Out, "  [noisy]");
        if (drift_flag) ::fixy::report(Sink::Out, "  [drift]");
        if (freq_drift_flag) ::fixy::report(Sink::Out, "  [freq-drift]");
        if (is_below_cycle_floor()) {
            ::fixy::report(Sink::Out, "  [NOT VALID: {} cycle a call, below {}]", Fixed<2>{p50_cycles},
                           Fixed<2>{kCycleFloor});
        }
        for (double const share : indirect_miss_share()) {
            ::fixy::report(Sink::Out, "  ind-miss={}%{}", Fixed<2>{share * 100.0},
                           has_mispredicted_calls() ? ::fixy::TextView{"  [mispredicted calls]"} : ::fixy::TextView{});
        }
        if (pause.steal_source == StealSource::Clock) {
            if (pause.clock_steal_max_ns > kWindowLostBoundNs) {
                ::fixy::report(Sink::Out, "  [steal {} us on {} of {} cores, {} us at most on one core]",
                               pause.clock_steal_ns / 1000, pause.clock_stolen_cores, pause.clock_cores,
                               pause.clock_steal_max_ns / 1000);
            }
            if (pause.clock_unknown_cores > 0) {
                ::fixy::report(Sink::Out, "  [the steal of {} cores is not known]", pause.clock_unknown_cores);
            }
        } else if (pause.has_steal()) {
            ::fixy::report(Sink::Out, "  [steal {} ticks on {} of {} cores]", pause.steal_ticks, pause.stolen_cores,
                           pause.steal_cores);
        }
        if (control.slow_windows > 0) {
            ::fixy::report(Sink::Out, "  [slow host in {} of {} windows: clock 1/{}, share of the core 1/{}]",
                           control.slow_windows, window_count, Fixed<2>{control.slowest_chain},
                           Fixed<2>{control.slowest_wide});
        }
        if (control.slow_memory_windows > 0) {
            ::fixy::report(Sink::Out, "  [slow memory in {} of {} windows: a read took up to {} times as long]",
                           control.slow_memory_windows, window_count, Fixed<1>{control.slowest_memory});
        }
        ::fixy::report(Sink::Out, "\n");
        if (pause.is_over_bound()) print_pause_();
        if (is_window_judged) {
            print_clean_windows_();
        } else {
            print_unjudged_steal_();
        }

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        // One-line sensory summary. When BPF is attached and every
        // interesting counter is zero we still emit "└─ sched clean"
        // as confirmation that senses are attached (so the reader can
        // trust the silence). When any counter fires, only the fields
        // that actually have a delta are printed.
        print_bpf_summary_();
#endif
    }

    // The least difference of two samples in ns of one operation: one step of the
    // TSC over the calls of a batch.  A percentile lies on a grid of that step, so
    // two medians one step apart can come from two almost equal times.
    [[nodiscard]] double step_ns() const noexcept {
        return static_cast<double>(Timer::grain_cycles()) * Timer::ns_per_cycle() / static_cast<double>(batch);
    }

    // Writes the JSON object of the report to standard output: the name as
    // a JSON string (detail::json_name_of), each percentile and time with
    // three decimals, the variation and the spread with five, the wall time
    // with none, each count and each flag as an integer, the host profile of
    // the run as a string (detail::host_profile_text), the end read of the
    // samples as a string (kEndReadText), the pages of the process by their
    // memory node when the kernel gave them, and the BPF counters when BPF is
    // attached.  It is noipa, as print_text() is.
    [[gnu::noipa]] void print_json(::fixy::Option<detail::NodePages> const& pages) const noexcept {
        using ::fixy::Fixed;
        using ::fixy::Sink;
        const detail::JsonName json_name = detail::json_name_of(name.view());
        ::fixy::report(Sink::Out, "{{\"name\":{},\"batch\":{},\"step_ns\":{},\"n\":{},\"cpu\":{},\"cpu_count\":{},",
                       json_name.view(), batch, Fixed<5>{step_ns()}, pct.n, printed_cpu(pinned_cpu), pinned_cpu_count);
        ::fixy::report(Sink::Out,
                       "\"p50\":{},\"p75\":{},\"p90\":{},\"p95\":{},\"p99\":{},\"p99_9\":{},\"p99_99\":{},"
                       "\"min\":{},\"max\":{},\"mean\":{},\"stddev\":{},",
                       Fixed<3>{pct.p50}, Fixed<3>{pct.p75}, Fixed<3>{pct.p90}, Fixed<3>{pct.p95}, Fixed<3>{pct.p99},
                       Fixed<3>{pct.p99_9}, Fixed<3>{pct.p99_99}, Fixed<3>{pct.min}, Fixed<3>{pct.max},
                       Fixed<3>{pct.mean}, Fixed<3>{pct.stddev});
        ::fixy::report(Sink::Out,
                       "\"cv\":{},\"wall_ns\":{},\"drift_pct\":{},\"cycles_per_op\":{},\"freq_start_hz\":{},"
                       "\"freq_end_hz\":{},",
                       Fixed<5>{pct.cv}, Fixed<0>{wall_ns}, Fixed<3>{drift_pct}, Fixed<3>{cycles_per_op}, freq_start_hz,
                       freq_end_hz);
        ::fixy::report(Sink::Out,
                       "\"pause_ns\":{},\"thread_delay_ns\":{},\"thread_arrivals\":{},\"paused\":{},\"windows\":{},"
                       "\"window_p50_median\":{},\"window_spread\":{},\"windows_judged\":{},\"paused_windows\":{},"
                       "\"p50_cycles\":{},\"below_cycle_floor\":{}",
                       pause.own_ns(), pause.other.run_delay_ns, pause.other.arrivals, pause.is_over_bound() ? 1 : 0,
                       windows.windows, Fixed<3>{windows.median}, Fixed<5>{windows.spread},
                       window_basis == PauseBasis::LostTime ? 1 : 0, paused_windows, Fixed<3>{p50_cycles},
                       is_below_cycle_floor() ? 1 : 0);
        ::fixy::report(Sink::Out,
                       ",\"steal_ticks\":{},\"steal_cores\":{},\"stolen_cores\":{},\"spin_lost_ns\":{},"
                       "\"spinning_threads\":{},\"parked_threads\":{},\"spin_paused_threads\":{}",
                       pause.steal_ticks, pause.steal_cores, pause.stolen_cores, pause.spin_lost_ns,
                       pause.spinning_threads, pause.parked_threads, pause.spin_paused_threads);
        ::fixy::report(Sink::Out, ",\"tick\":\"{}\",\"lost_share_ppm\":{}",
                       pause.tick == Tick::Periodic ? ::fixy::TextView{"periodic"} : ::fixy::TextView{"stopped"},
                       pause.lost_share_ppm());
        ::fixy::report(Sink::Out,
                       ",\"steal_source\":\"{}\",\"clock_steal_cores\":{},\"clock_stolen_cores\":{},"
                       "\"clock_unknown_cores\":{},\"clock_steal_ns\":{},\"clock_steal_max_ns\":{},\"stolen\":{}",
                       steal_source_text(pause.steal_source), pause.clock_cores, pause.clock_stolen_cores,
                       pause.clock_unknown_cores, pause.clock_steal_ns, pause.clock_steal_max_ns,
                       pause.has_steal() ? 1 : 0);
        ::fixy::report(Sink::Out,
                       ",\"window_judged\":{},\"window_count\":{},\"clean_windows\":{},\"clean_windows_needed\":{},"
                       "\"judged_threads\":{},\"window_ns\":{},\"clean_samples\":{},\"clean_p50\":{},\"clean_p99\":{},"
                       "\"clean_max\":{}",
                       is_window_judged ? 1 : 0, window_count, clean_windows, clean_windows_needed(window_count),
                       judged_threads, window_ns, clean_pct.n, Fixed<3>{clean_pct.p50}, Fixed<3>{clean_pct.p99},
                       Fixed<3>{clean_pct.max});
        ::fixy::report(Sink::Out, ",\"window_rule\":\"{}\",\"steal_unknown_windows\":{}", window_rule_text(window_rule),
                       steal_unknown_windows);
        if (control.readings > 0) {
            ::fixy::report(Sink::Out,
                           ",\"control_readings\":{},\"slow_windows\":{},\"slow_samples\":{},\"core_ghz\":{},"
                           "\"adds_per_cycle\":{},\"slowest_chain\":{},\"slowest_wide\":{}",
                           control.readings, control.slow_windows, control.slow_samples, Fixed<4>{control.core_ghz},
                           Fixed<3>{control.adds_per_cycle}, Fixed<3>{control.slowest_chain},
                           Fixed<3>{control.slowest_wide});
            ::fixy::report(Sink::Out,
                           ",\"slow_memory_windows\":{},\"slow_memory_samples\":{},\"memory_ns\":{},"
                           "\"slowest_memory\":{}",
                           control.slow_memory_windows, control.slow_memory_samples, Fixed<1>{control.memory_ns},
                           Fixed<3>{control.slowest_memory});
        }
        for (IndirectBranches const& counted : counted_branches())
            ::fixy::report(Sink::Out, ",\"indirect_branches\":{},\"indirect_misses\":{},\"mispredicted_calls\":{}",
                           counted.retired, counted.mispredicted, has_mispredicted_calls() ? 1 : 0);
        print_window_losses_json_();
        print_window_steal_json_();
        // The text of the host profile needs no escape (detail::host_profile_text).
        const detail::HostProfileText host_profile = detail::host_profile_text();
        ::fixy::report(Sink::Out, ",\"host_profile\":\"{}\",\"end_read\":\"{}\"", host_profile.view(), kEndReadText);
        for (detail::NodePages const& counted : pages)
            ::fixy::report(Sink::Out, ",\"near_pages\":{},\"far_pages\":{}", counted.near, counted.far);
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        print_bpf_json_();
#endif
        ::fixy::report(Sink::Out, "}}");
    }

private:
    // Prints the windows of the run inside its line, to standard output, which
    // each caller of print_text gives (the windows): their count, the median of
    // their p50 with two decimals in the unit of the other columns, their
    // spread in percent with one decimal, and the count of the windows over the
    // bound of the pause check.
    void print_windows_() const noexcept {
        using ::fixy::Sink;
        double scaled = windows.median;
        ::fixy::TextView unit{"ns"};
        if (scaled >= 1e9) {
            scaled /= 1e9;
            unit = ::fixy::TextView{"s"};
        } else if (scaled >= 1e6) {
            scaled /= 1e6;
            unit = ::fixy::TextView{"ms"};
        } else if (scaled >= 1e3) {
            scaled /= 1e3;
            unit = ::fixy::TextView{"µs"};
        }
        auto const hundredths = static_cast<std::uint64_t>(scaled * 100.0 + 0.5);
        auto const tenths = static_cast<std::uint64_t>(windows.spread * 1000.0 + 0.5);
        ::fixy::report(Sink::Out, "  win={} w50={}.{}{}{} spread={}.{}%", windows.windows, hundredths / 100,
                       hundredths % 100 / 10, hundredths % 10, unit, tenths / 10, tenths % 10);
        if (paused_windows > 0) ::fixy::report(Sink::Out, "  [paused windows {}]", paused_windows);
    }

    // Prints the judgment of each window on a line of its own after the row,
    // to standard output, which each caller of print_text gives (the judgment
    // of each window): the clean windows, the planned length of a window, and
    // the percentiles of the samples of the clean windows when the report has
    // the clean windows that it needs (clean_windows_needed).
    void print_clean_windows_() const noexcept {
        using ::fixy::Sink;
        if (window_rule == WindowRule::Park) {
            ::fixy::report(Sink::Out, "     └─ [clean windows {} of {}, {} us each, by the steal of {} cores",
                           clean_windows, window_count, window_ns / 1000,
                           pause.clock_cores + pause.clock_unknown_cores);
            if (steal_unknown_windows > 0) {
                ::fixy::report(Sink::Out, ", the steal of {} windows not known", steal_unknown_windows);
            }
            ::fixy::report(Sink::Out, "]");
        } else {
            ::fixy::report(Sink::Out, "     └─ [clean windows {} of {}, {} us each, {} judged threads]", clean_windows,
                           window_count, window_ns / 1000, judged_threads);
        }
        if (has_clean_windows()) {
            const detail::NsText p50_text = detail::ns_text(clean_pct.p50);
            const detail::NsText p99_text = detail::ns_text(clean_pct.p99);
            const detail::NsText max_text = detail::ns_text(clean_pct.max);
            ::fixy::report(Sink::Out, " clean p50={} clean p99={} clean max={} of {} samples\n", p50_text.view(),
                           p99_text.view(), max_text.view(), clean_pct.n);
        } else {
            ::fixy::report(Sink::Out, " fewer than {}, so the report has no percentiles of clean windows\n",
                           clean_windows_needed(window_count));
        }
    }

    // Prints why no window judged a report whose threads park, on a line of
    // its own after the row, to standard output (the judgment of each
    // window).  The steal ticks of the whole loop then judge the report.  A
    // report whose threads each spun, and a Run whose claim names no core,
    // print no line.
    void print_unjudged_steal_() const noexcept {
        using ::fixy::Sink;
        bool const is_parked = pause.parked_threads > 0 || pause.basis == PauseBasis::RunDelay;
        if (!is_parked || pause.steal_source == StealSource::None) return;
        ::fixy::TextView const reason =
            pause.steal_source == StealSource::Ticks
                ? ::fixy::TextView{"the steal clock of BPF did not load (set CRUCIBLE_PERF_VERBOSE=1 for the log of "
                                   "the load), so the ticks of 10 ms of the whole loop judge its cores"}
                : ::fixy::TextView{"the loop read the steal clock at no end of a window, because the process had no "
                                   "other thread at its start, so the steal of the whole loop judges its cores"};
        ::fixy::report(Sink::Out, "     └─ [the steal of each window is not known: {}]\n", reason);
    }

    // Writes the largest steal of a core of the claim in each window of the
    // rule park, as a JSON array of microseconds, window_steal_us (the
    // judgment of each window).  A window whose steal is not known prints as
    // -1.  A report of another rule writes an empty array.
    void print_window_steal_json_() const noexcept {
        using ::fixy::Sink;
        ::fixy::report(Sink::Out, ",\"window_steal_us\":[");
        std::size_t index = 0;
        for (std::uint64_t const steal : window_steal_ns.view()) {
            if (index > 0) ::fixy::report(Sink::Out, ",");
            if (steal == kStealNotKnown) {
                ::fixy::report(Sink::Out, "-1");
            } else {
                ::fixy::report(Sink::Out, "{}", steal / 1000);
            }
            ++index;
        }
        ::fixy::report(Sink::Out, "]");
    }

    // Writes the loss of the measuring thread in each window, and the largest
    // loss of the judged threads in each window, as two JSON arrays of
    // microseconds in the array window_lost_us (the judgment of each window).
    // A loss of a read that failed prints as -1.
    void print_window_losses_json_() const noexcept {
        using ::fixy::Sink;
        const ::fixy::View<const std::uint64_t> losses{window_lost_ns.view()};
        const auto print_us = [](std::uint64_t lost) noexcept {
            if (lost == UINT64_MAX) {
                ::fixy::report(Sink::Out, "-1");
            } else {
                ::fixy::report(Sink::Out, "{}", lost / 1000);
            }
        };
        ::fixy::report(Sink::Out, ",\"window_lost_us\":[[");
        for (std::size_t index = 0; index < window_count && index < losses.size(); ++index) {
            if (index > 0) ::fixy::report(Sink::Out, ",");
            print_us(*losses.get(index).expect("the losses hold the measuring thread"));
        }
        ::fixy::report(Sink::Out, "],[");
        for (std::size_t index = 0; index < window_count; ++index) {
            std::uint64_t largest = 0;
            for (std::size_t thread = 0; thread < judged_threads; ++thread) {
                std::size_t const position = ::fixy::strict_add(
                    ::fixy::strict_mul(::fixy::strict_add(thread, std::size_t{1}), window_count), index);
                if (position >= losses.size()) break;
                std::uint64_t const lost = *losses.get(position).expect("the test above found the loss");
                largest = lost > largest ? lost : largest;
            }
            if (index > 0) ::fixy::report(Sink::Out, ",");
            print_us(largest);
        }
        ::fixy::report(Sink::Out, "]]");
    }

    // Prints the pause of a run over its bound on a line of its own after
    // the row, to standard output, which each caller of print_text gives (the
    // pause check).  The times are in microseconds.
    void print_pause_() const noexcept {
        using ::fixy::Sink;
        ::fixy::report(Sink::Out, "     └─ [pause] in {} ms of the sampled loop:", pause.wall_ns / 1000000);
        if (pause.basis == PauseBasis::LostTime) {
            ::fixy::report(Sink::Out,
                           " the measuring thread did not run for {} us (steal, interrupts or other threads).",
                           pause.lost_ns / 1000);
        } else {
            ::fixy::report(Sink::Out,
                           " the measuring thread slept, and it waited {} us on its run queue in {} arrivals.  The "
                           "steal of its core is not measured.",
                           pause.own.run_delay_ns / 1000, pause.own.arrivals);
        }
        if (pause.other.run_delay_ns > 0) {
            ::fixy::report(Sink::Out, "  Thread {} waited {} us on its run queue in {} arrivals.",
                           static_cast<std::uint32_t>(pause.other.tid), pause.other.run_delay_ns / 1000,
                           pause.other.arrivals);
        }
        if (pause.spin_paused_threads > 0) {
            ::fixy::report(Sink::Out, "  {} spinning threads lost more than the bound of their window, at most {} us.",
                           pause.spin_paused_threads, pause.spin_lost_ns / 1000);
        }
        ::fixy::report(Sink::Out,
                       "  The bounds are {} us in all, on a CPU {} the timer tick, and {} us for each arrival, so the "
                       "row is NOT VALID.\n",
                       own_lost_bound_ns(pause.wall_ns, pause.tick) / 1000,
                       pause.tick == Tick::Periodic ? ::fixy::TextView{"with"} : ::fixy::TextView{"without"},
                       kWaitBoundNs / 1000);
    }

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    // Print every monotonic counter that actually incremented during the
    // run, in unit-scaled form. The table has no counter that stands at a
    // level (is_level of crucible/perf/SenseHub.h), because such a counter
    // has no growth.
    //
    // Output:
    //   └─ clean                                   (no monotonic counter moved)
    //   └─ 6 preempt · 243 pgfault · 4.3ms softirq · 48 mmap
    //
    // "N label" reads as English. Times auto-scale ns → µs → ms → s,
    // bytes auto-scale to KB/MB/GB, counts to k/M/G above 10k.
    //
    // The labels and the units of the counters are detail::kBpfFields.

    // Writes a counter in the unit of its field, with one decimal above the
    // first step of its scale, as "1.2G", "4.3ms" or "12KB".
    static void print_scaled_(uint64_t v, detail::BpfUnit u) noexcept {
        using ::fixy::Fixed;
        using ::fixy::Sink;
        const auto value = static_cast<double>(v);
        switch (u) {
            case detail::BpfUnit::Count:
                if (v >= 1000000000)
                    ::fixy::report(Sink::Out, "{}G", Fixed<1>{value / 1e9});
                else if (v >= 1000000)
                    ::fixy::report(Sink::Out, "{}M", Fixed<1>{value / 1e6});
                else if (v >= 10000)
                    ::fixy::report(Sink::Out, "{}k", Fixed<1>{value / 1e3});
                else
                    ::fixy::report(Sink::Out, "{}", v);
                break;
            case detail::BpfUnit::Ns:
                if (v >= 1000000000)
                    ::fixy::report(Sink::Out, "{}s", Fixed<1>{value / 1e9});
                else if (v >= 1000000)
                    ::fixy::report(Sink::Out, "{}ms", Fixed<1>{value / 1e6});
                else if (v >= 1000)
                    ::fixy::report(Sink::Out, "{}µs", Fixed<1>{value / 1e3});
                else
                    ::fixy::report(Sink::Out, "{}ns", v);
                break;
            case detail::BpfUnit::Bytes:
                if (v >= (1ULL << 30))
                    ::fixy::report(Sink::Out, "{}GB", Fixed<1>{value / static_cast<double>(1ULL << 30)});
                else if (v >= (1ULL << 20))
                    ::fixy::report(Sink::Out, "{}MB", Fixed<1>{value / static_cast<double>(1ULL << 20)});
                else if (v >= (1ULL << 10))
                    ::fixy::report(Sink::Out, "{}KB", Fixed<1>{value / 1024.0});
                else
                    ::fixy::report(Sink::Out, "{}B", v);
                break;
            default:
                ::fixy::report(Sink::Out, "{}", v);
                break;
        }
    }

    void print_bpf_summary_() const noexcept {
        using ::fixy::Sink;
        if (bpf_attached == 0) return;
        const auto& d = bpf_delta;

        ::fixy::report(Sink::Out, "     └─ ");
        bool first = true;
        auto const print_field = [&first](::fixy::TextView label, uint64_t v, detail::BpfUnit unit) noexcept {
            if (v == 0) return;
            if (!first) ::fixy::report(Sink::Out, " · ");
            first = false;
            ::fixy::report(Sink::Out, "{}=", label);
            print_scaled_(v, unit);
        };
        for (const detail::BpfField& f : detail::kBpfFields)
            print_field(f.label, d[f.idx], f.unit);
        print_field("pgfault", faults.minor, detail::BpfUnit::Count);
        print_field("majfault", faults.major, detail::BpfUnit::Count);
        // SchedSwitch off-CPU top-K — appended inline (same line) as
        // the SenseHub deltas.  Dense
        // answer to "WHICH preempts cost the most during this bench
        // window".  SenseHub already shows aggregate `preempt`/`voluntary`
        // counts and total `wait`/`sleep` ns; the top-K shows the
        // longest individual off-CPU spikes + which CPUs we ended up
        // on.  Format:
        //   offcpu=19µs@1/17µs@1/15µs@5            (3 events, all shown)
        //   offcpu=19µs@1/17µs@1/15µs@5 (×8)       (top 3 of 8 total)
        // `/` separates events; `@N` is the CPU we landed on; `(×N)`
        // appears only when the timeline saw more events than K, so
        // the reader knows the top-K is a truncation rather than the
        // exhaustive list.
        if (sched_offcpu.kept > 0) {
            if (!first) ::fixy::report(Sink::Out, " · ");
            first = false;
            ::fixy::report(Sink::Out, "offcpu=");
            std::uint32_t written = 0;
            for (detail::OffCpuSpike const& spike : sched_offcpu.longest) {
                if (written == sched_offcpu.kept) break;
                if (written > 0) ::fixy::report(Sink::Out, "/");
                print_scaled_(spike.off_ns, detail::BpfUnit::Ns);
                ::fixy::report(Sink::Out, "@{}", spike.cpu);
                ++written;
            }
            if (sched_offcpu.count > sched_offcpu.kept) {
                ::fixy::report(Sink::Out, " (×{})", sched_offcpu.count);
            }
        }
        if (first) ::fixy::report(Sink::Out, "clean");
        ::fixy::report(Sink::Out, "\n");
    }

    // JSON: emit every counter in the kBpfFields table and the page faults as a stable schema
    // (all present whether zero or not) so downstream consumers can
    // rely on field presence.
    void print_bpf_json_() const noexcept {
        using ::fixy::Sink;
        if (bpf_attached == 0) return;
        const auto& d = bpf_delta;
        ::fixy::report(Sink::Out, ",\"bpf\":{{\"attached\":{}", bpf_attached);
        for (const detail::BpfField& f : detail::kBpfFields) {
            ::fixy::report(Sink::Out, ",\"{}\":{}", f.label, d[f.idx]);
        }
        ::fixy::report(Sink::Out, ",\"pgfault\":{},\"majfault\":{}", faults.minor, faults.major);
        ::fixy::report(Sink::Out, "}}");
    }
#endif
};

// ── Mann-Whitney U (Mann & Whitney 1947) for A/B ──────────────────

struct Compare {
    RunName a_name{};
    RunName b_name{};
    double delta_p50_pct = 0;
    double delta_p99_pct = 0;
    double delta_mean_pct = 0;
    double u = 0;
    double z = 0;
    bool distinguishable = false;  // |z| > 2.576 → p < 0.01

    // The p99 change, in percent, past which a distinguishable pair counts
    // as a regression or an improvement.
    static constexpr double kFlagDeltaP99Pct = 5.0;

    [[nodiscard]] bool is_regression() const noexcept { return distinguishable && delta_p99_pct > kFlagDeltaP99Pct; }
    [[nodiscard]] bool is_improvement() const noexcept { return distinguishable && delta_p99_pct < -kFlagDeltaP99Pct; }

    // Writes the one-line summary to standard output.  A pair that the test
    // tells apart but whose p99 moves less than the threshold says so, and
    // does not claim to be indistinguishable.  It is noipa, as
    // Report::print_text() is.
    [[gnu::noipa]] void print_text() const noexcept {
        using ::fixy::Fixed;
        using ::fixy::SignMark;
        using ::fixy::Sink;
        using Delta = Fixed<2, 6, ::fixy::Align::Right, SignMark::Always>;
        ::fixy::report(Sink::Out, "  Δ {} → {}:  Δp50={}%  Δp99={}%  Δμ={}%  z={}", a_name.view(), b_name.view(),
                       Delta{delta_p50_pct}, Delta{delta_p99_pct}, Delta{delta_mean_pct},
                       Fixed<2, 5, ::fixy::Align::Right, SignMark::Always>{z});
        if (is_regression()) {
            ::fixy::report(Sink::Out, "  [REGRESS]\n");
        } else if (is_improvement()) {
            ::fixy::report(Sink::Out, "  [IMPROVE]\n");
        } else if (distinguishable) {
            ::fixy::report(Sink::Out, "  [distinguishable, |Δp99| <= {}%]\n", Fixed<0>{kFlagDeltaP99Pct});
        } else {
            ::fixy::report(Sink::Out, "  [indistinguishable]\n");
        }
    }
};

[[nodiscard]] inline Compare compare(const Report& a, const Report& b) {
    Compare c{.a_name = a.name, .b_name = b.name};

    const auto pct = [](double x, double y) { return (x > 0) ? 100.0 * (y - x) / x : 0.0; };
    c.delta_p50_pct = pct(a.pct.p50, b.pct.p50);
    c.delta_p99_pct = pct(a.pct.p99, b.pct.p99);
    c.delta_mean_pct = pct(a.pct.mean, b.pct.mean);

    const size_t n1 = a.samples.size();
    const size_t n2 = b.samples.size();
    if (n1 < 30 || n2 < 30) {
        c.distinguishable = false;
        return c;
    }

    // The union of the samples of A and B, each with its source, in the order
    // of the samples: sort_stably by the key v, a radix sort.  A sample is a
    // time of at least zero with no NaN, so the order of the key is the order
    // of <.  The ranks below read each tie group whole, so the order inside a
    // group does not change them.  Each padding byte has a name, so the sort
    // copies a run of the samples as bytes.
    struct Tagged {
        double v = 0.0;
        uint8_t src = 0;
        [[= ::fixy::pad_part{}]] ::fixy::FixedArray<uint8_t, 7> pad{};
    };
    const ::fixy::View<const double> a_samples{a.samples.view()};
    const ::fixy::View<const double> b_samples{b.samples.view()};
    auto const alloc = ::foundation::effects::testing::test().alloc;
    auto const samples = ::fixy::strict_add(n1, n2);
    ::fixy::HeapArray<Tagged> tagged = ::fixy::mint_heap_array_with<Tagged>(
        alloc, ::fixy::HeapCount<Tagged>::expect_fits(samples, "the count of the test fits a layout"),
        [&a_samples, &b_samples, n1](std::size_t position) noexcept {
            if (position < n1) return Tagged{.v = *a_samples.get(position).expect("a position of A"), .src = 0};
            return Tagged{.v = *b_samples.get(position - n1).expect("a position of B"), .src = 1};
        });
    ::fixy::HeapArray<Tagged> scratch = ::fixy::mint_heap_array(
        alloc, ::fixy::HeapCount<Tagged>::expect_fits(samples, "the count of the test fits a layout"), Tagged{});
    bool is_sorted = false;
    tagged = ::fixy::with_mut(std::move(tagged), [&scratch, &is_sorted](auto elements) noexcept {
        scratch = ::fixy::with_mut(std::move(scratch), [&elements, &is_sorted](auto room) noexcept {
            is_sorted = ::foundation::core::sort_stably(std::move(elements), std::move(room),
                                                        ::foundation::core::order_by_key(&Tagged::v))
                            .is_ok();
        });
    });
    if (!is_sorted) ::fixy::fatal("the scratch of the sort of the union of two runs has the count of the union");
    const ::fixy::View<const Tagged> all{tagged.view()};
    const auto value_at = [&all](std::size_t position) noexcept {
        return all.get(position).expect("a position of the union is below its count")->v;
    };
    const auto source_at = [&all](std::size_t position) noexcept {
        return all.get(position).expect("a position of the union is below its count")->src;
    };

    // Rank the union of A and B. In a tie group spanning positions
    // [i..j] (inclusive), every element gets the average of the ranks
    // i+1 through j+1. Simultaneously accumulate the tie-correction
    // sum T = Σ(tᵢ³ − tᵢ), where tᵢ is each tie-group's size; used
    // below to adjust sigma for ties.
    // The accumulators are `double` (IEEE 754 binary64), not
    // `long double` — `long double` is 80-bit on x86 but 64-bit on
    // AArch64; same rank-sum input would produce bit-different sigma
    // across the fleet.  `double` precision is sufficient: for the
    // worst-case n=10⁴ the maximum tie_sum ≤ N³ ≈ 8·10¹² fits in
    // double (15-16 decimal digits); maximum r1 ≤ n·N ≤ 2·10⁸ same.
    double r1 = 0.0;
    double tie_sum = 0.0;
    size_t i = 0;
    while (i < all.size()) {
        size_t j = i;
        while (j + 1 < all.size() && !(value_at(j + 1) < value_at(i)) && !(value_at(i) < value_at(j + 1))) {
            ++j;
        }
        const double avg_rank = (static_cast<double>(i + j) + 2.0) / 2.0;
        const double t = static_cast<double>(j - i + 1);
        tie_sum += t * t * t - t;  // 0 for tie groups of size 1
        for (size_t k = i; k <= j; ++k) {
            if (source_at(k) == 0) r1 += avg_rank;
        }
        i = j + 1;
    }

    const double dn1 = static_cast<double>(n1);
    const double dn2 = static_cast<double>(n2);
    const double u1 = r1 - dn1 * (dn1 + 1.0) / 2.0;
    const double u2 = dn1 * dn2 - u1;
    const double u_min = ::fixy::min(u1, u2);
    const double mu = dn1 * dn2 / 2.0;

    // Tie-corrected variance (Mann & Whitney 1947 §5; Siegel 1956):
    //   sigma² = (n1·n2 / 12) · (N + 1 − T / (N·(N − 1)))
    // For T = 0 (no ties) this reduces to the classical form.
    const double N = static_cast<double>(n1) + static_cast<double>(n2);
    const double n1n2_12 = (static_cast<double>(n1) * dn2) / 12.0;
    const double Ncorr = (N > 1.0) ? (N + 1.0 - tie_sum / (N * (N - 1.0))) : (N + 1.0);
    const double sigma = ::fixy::fp::sqrt(::fixy::max(0.0, n1n2_12 * Ncorr));

    // Continuity correction: subtract 0.5 from |u_min − mu| before
    // dividing by sigma (normal approximation of a discrete statistic).
    // Sign of z preserves direction (is A tending below or above B?).
    const double diff = u_min - mu;
    const double adj = (diff >= 0.0 ? +1.0 : -1.0) * ::fixy::max(0.0, ::fixy::fp::abs(diff) - 0.5);

    c.u = u_min;
    c.z = (sigma > 0) ? (adj / sigma) : 0.0;
    c.distinguishable = ::fixy::fp::abs(c.z) > 2.576;
    return c;
}

// Home of a row
//   A Run times its body in its own function, Run::measure, whose frame is
//   on the stack below the frame of its caller.  A row whose object lives in
//   the frame of main then depends on the distance from that object to the
//   frame of the loop.  That distance changes with the size of the frame of
//   main, so a change in another row changes the time of the row.
//
//   A RowHome holds the state of a row and the step of its body at the start
//   of a page of its own.  A Run of a home calls measure through a door whose
//   frame starts at a page (call_on_page_frame), so the frame of the loop
//   also starts at a fixed page offset.  The distance then depends only on
//   the code of the row, on each run and with each layout of the stack.  A
//   row with its state on the stack keeps the distance of its build.

// The alignment of a home of a row and of the frame of its door: one page.
inline constexpr std::size_t kRowHomeBytes = 4096;

// The state of a row and the step of its body, at the start of a page.  The
// step takes the state as an lvalue in each call of the body.  The home
// lives in a Box (build_row_home), so a state that cannot move, such as a
// Vigil, is built in place: the constructor takes the call that gives it.
template <typename State, typename Step>
struct alignas(kRowHomeBytes) RowHome {
    State state;
    Step step;

    template <typename Build>
    RowHome(Build& build, Step const& body_step) noexcept : state(build()), step(body_step) {}
};

// A step of a home: a call on the state as an lvalue that does not throw,
// and whose result holds no borrow.
template <typename Step, typename State>
concept RowHomeStep = !std::is_reference_v<State> && std::is_nothrow_invocable_v<Step&, State&>
                   && ::foundation::core::HoldsNoBorrow<std::invoke_result_t<Step&, State&>>;

// A build of the state of a home: a call that gives the state as a prvalue
// and does not throw.
template <typename Build>
concept RowHomeBuild = std::is_nothrow_invocable_v<Build&> && !std::is_reference_v<std::invoke_result_t<Build&>>
                    && !std::is_void_v<std::invoke_result_t<Build&>>;

namespace detail {

// True for a RowHome.
template <typename T>
inline constexpr bool is_row_home_v = false;
template <typename State, typename Step>
inline constexpr bool is_row_home_v<RowHome<State, Step>> = true;

// The body of a Run of a home: one call of the step on the state.
template <typename State, typename Step>
struct HomeBody {
    RowHome<State, Step>& home;

    [[gnu::always_inline]] void operator()() noexcept { static_cast<void>(home.step(home.state)); }
};

// An object at the start of a page in a frame.  GCC aligns the stack of a
// function with such a local to the page.
struct alignas(kRowHomeBytes) PageAnchor {
    std::uint8_t byte = 0;
};

// Calls call in a frame that starts at a page.  The frame of the callee of
// call then starts at a fixed distance from a page, whatever the depth and
// the random offset of the stack of the caller.  The anchor stays in memory,
// so the alignment of the frame stays.  Complexity: one call, and at most
// one page of stack.
template <typename Call>
[[nodiscard, gnu::noinline]] auto call_on_page_frame(Call const& call) -> std::invoke_result_t<Call const&> {
    PageAnchor anchor{};
    mark_changed(anchor);
    return call();
}

}  // namespace detail

// A Box of the home of a row: the state that build gives, built in place,
// and the step.  Complexity: one allocation of whole pages.
template <typename Build, typename Step>
    requires RowHomeBuild<Build> && RowHomeStep<Step, std::invoke_result_t<Build&>>
[[nodiscard]] ::fixy::Box<RowHome<std::invoke_result_t<Build&>, Step>> build_row_home(Build build, Step step) noexcept {
    using Home = RowHome<std::invoke_result_t<Build&>, Step>;
    return ::fixy::mint_box_built<Home>(::foundation::effects::testing::test().alloc,
                                        [&build, &step]() noexcept { return Home(build, step); });
}

// ── Run: fluent builder + measurement loop ─────────────────────────

class Run {
public:
    // A run whose name is a literal or a view of a text of the base.  The run
    // copies the name, so the text can end before the run.  A name of more
    // than kNameBytes bytes ends the process (name_of).
    explicit Run(::fixy::TextView name) noexcept : name_{name_of(name)} {}

    // A run whose name is a text of the base that a bench formats, such as
    // the name of a row with its count of threads.  Complexity: one copy of
    // the text.
    template <std::size_t Capacity>
    explicit Run(::fixy::FixedText<Capacity> const& name) noexcept : name_{name_of(name.view())} {}

    // Pinning policy:
    //   default:       pin to first isolcpu (else sched_getcpu())
    //   .core(N):      pin to CPU N
    //   .core(none):   treat as .default; still applies affinity to
    //                  isolcpu/sched_getcpu(), so a bench with no
    //                  CRUCIBLE_BENCH_CORE still measures pinned
    //   .no_pin():     do not touch affinity
    //   .fan_out():    start on a CPU that isolcpus did not isolate, and
    //                  keep the affinity of the thread, for a body that
    //                  starts threads
    //
    // Each pin ends with the measurement: the thread gets back the affinity
    // that it had before the Run.
    //
    // [[nodiscard]] on every setter — the fluent builder is worthless if
    // the returned Run& is thrown away before .measure().
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& samples(size_t n) noexcept {
        samples_ = n;
        return *this;
    }
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& warmup(size_t n) noexcept {
        warmup_ = n;
        return *this;
    }
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& batch(size_t n) noexcept {
        batch_ = n;
        return *this;
    }
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& core(::fixy::CpuIndex cpu) noexcept {
        return core(::fixy::Option<::fixy::CpuIndex>::some(cpu));
    }
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& core(::fixy::Option<::fixy::CpuIndex> cpu) noexcept {
        core_ = cpu;
        pin_mode_ = Pin::Explicit;
        return *this;
    }
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& no_pin() noexcept {
        pin_mode_ = Pin::None;
        return *this;
    }

    // For a body that starts threads.  A new thread takes the affinity set
    // of the thread that starts it.  So under a pin to one CPU, every
    // thread of the body runs on that CPU, and a parallel body measures no
    // parallel work.  A thread that starts on an isolated CPU gives the
    // same result: the load balancer does not reach an isolated CPU, so
    // the thread stays there.  This mode moves the measuring thread to one
    // allowed CPU that the kernel command line did not isolate, and then
    // gives the thread back its affinity.  The threads of the body start
    // on that CPU, and the scheduler spreads them over the CPUs that are
    // not isolated.  The measuring thread can move too.  The two readings
    // of a sample still agree on a host with an invariant TSC, and a body
    // that starts threads runs far longer than a move costs.  On a claim of
    // loop bench, whose cores are all isolated, the measuring thread takes
    // the core of slot 0, and each thread of the body pins itself to a core
    // of the slots from 1 (the cores of a run).
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& fan_out() noexcept {
        pin_mode_ = Pin::FanOut;
        return *this;
    }

    // Apply a `crucible::warden::Policy` to the measuring thread for the
    // duration of the Run. When set, the policy's `hot_core` selector
    // drives pinning and the direct pin_() path is skipped entirely —
    // so `.hardening(p)` unconditionally wins over any prior or
    // subsequent `.core(N)` / `.no_pin()` in the same builder chain.
    // The RAII guard returned by crucible::warden::mint_hardening()
    // reverts sched class, affinity, mlock'd regions, and THP flag when
    // measure() returns.
    //
    // Default: no hardening (have_hardening_ == false -> direct pin_()).
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& hardening(const crucible::warden::Policy& p) noexcept {
        hardening_ = p;
        have_hardening_ = true;
        return *this;
    }

    // A door for a test of the pause check.  The two readings of the Run
    // give the planted counts of voluntary switches in place of the counts
    // of the status of the measuring thread.  The clocks, the lost time and
    // the run delays stay the readings of the host.  Thus the test states if
    // the measuring thread slept, and a block of that thread in the kernel
    // cannot change the basis of the judgment.  A Run with no plant reads
    // the counts of the kernel.
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& pause_switches_for_test(::fixy::TestRunnerCtx const& test, PlantedSwitches planted) noexcept {
        static_cast<void>(test);
        planted_switches_ = ::fixy::some(planted);
        return *this;
    }

    // A door for a test of the order of the readings of the pause check.
    // Each reading of the Run waits by the planted gap between its clock pair
    // and the files of the measuring thread (PlantedGap).  A test that spins a
    // thread on the CPU of the measuring thread plants a run delay there, and
    // the order of the own reads keeps it out of the run delay and in the
    // lost time.  A Run with no plant waits for nothing.
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& pause_gap_for_test(::fixy::TestRunnerCtx const& test, PlantedGap gap) noexcept {
        static_cast<void>(test);
        planted_gap_ = ::fixy::some(gap);
        return *this;
    }

    // A door for a test of the judgment of the steal clock.  Each read of the
    // steal clock of the Run reads the planted steal in place of the clock of
    // the host (PlantedSteal), so a Run under ctest, with no claim and no BPF,
    // has a claim of planted cores whose steal falls in a known window.  A Run
    // with no plant reads the clock of the host.
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& steal_for_test(::fixy::TestRunnerCtx const& test, PlantedSteal steal) noexcept {
        static_cast<void>(test);
        planted_steal_ = ::fixy::some(steal);
        return *this;
    }

    // A door for a test of the control.  The report judges the planted readings in
    // place of the readings of the host (PlantedControl), so a loaded host changes
    // no result of the test.  A Run with no plant judges the readings of the host.
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& control_for_test(::fixy::TestRunnerCtx const& test, PlantedControl control) noexcept {
        static_cast<void>(test);
        planted_control_ = ::fixy::some(control);
        return *this;
    }

    // Cap the Run's total wall time. `ms=0` disables the cap (fall
    // back to the raw samples_ × batch iteration count). Default
    // budget is 10 seconds per Run — enough for stable p99.9 on any
    // sensible body, short enough that heavy bodies (~1 ms) don't
    // iterate so many times that glibc's heap pool stops returning
    // pages to the OS (observed: bench_graph at N=4096 built 1 MB
    // per body, 100k samples → 20 GB RSS before the cap).
    //
    // Behavior when the cap hits:
    //   - Warmup stops as soon as wall exceeds max_wall_ms_/4.
    //   - The sample loop stops at the first sample boundary past
    //     max_wall_ms_. Collected samples are kept (ns_samples.size()
    //     < samples_), drift calculation and Percentiles::compute
    //     work on whatever landed.
    //
    // Override with env CRUCIBLE_BENCH_WALL_MS=<ms>. Explicit
    // `.max_wall_ms(0)` disables capping even with env set.
    [[nodiscard("builder chain result is discarded — did you forget .measure(...)?")]]
    Run& max_wall_ms(size_t ms) noexcept {
        max_wall_ms_ = ms;
        have_max_wall_ = true;
        return *this;
    }

    // The affinity that a pin gave the calling thread, and the affinity that
    // the pin replaced.  cpu is the CPU of a pin to one CPU, and none for a
    // fan-out or a failed pin.  cpu_count is the number of CPUs that the
    // thread and its workers could use, and 0 when no affinity was set.
    // prior holds the replaced affinity while a pin to one CPU holds.
    // restore() gives it back to the thread, and changes nothing when
    // prior is empty or on a thread that did not pin.  The end of the result
    // restores too.
    struct PinResult {
        ::fixy::Option<::fixy::CpuIndex> cpu{};
        size_t cpu_count = 0;
        ::fixy::Option<::fixy::sched::HeldAffinity> prior{};

        [[nodiscard]] static PinResult one(::fixy::Option<::fixy::CpuIndex> pinned) noexcept {
            return PinResult{.cpu = pinned, .cpu_count = pinned.is_some() ? size_t{1} : size_t{0}};
        }

        // A second restore changes nothing.  A restore that another thread
        // refuses leaves the mask in prior.
        [[nodiscard]] ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> restore() noexcept {
            return prior.with_mut(
                [](auto held) noexcept { return held->restore(); },
                []() noexcept -> ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> { return ::fixy::Unit{}; });
        }
    };

    // Pins the calling thread as measure() would, with no measurement.  The
    // pin holds until the caller restores it.  A bench that builds its data
    // while the pin holds touches the pages first from that CPU, so the
    // kernel puts them on the NUMA node of the CPU that the default Run
    // measures on.
    [[nodiscard]] PinResult pin_calling_thread() const noexcept { return pin_(); }

    // The policy, the pin and the report of a measurement are cold work
    // outside the timed loops.  Three members that are not templates do that
    // work: open_ before the loops, start_window_ before the sampled loop and
    // close_ after it.  Each instantiation of measure holds only its two
    // loops, so a translation unit compiles the cold work one time and not one
    // time for each body.
    //
    // A body with a member before_sample() gets a call of it before each
    // sample, outside the timed region.  A body that allocates puts its
    // allocator back to the same state there.  Each sample then times the same
    // path, and no sample meets a new block or the first touch of a page.  A
    // body with no such member gives the instructions of a measure with no
    // hook, because the discarded branch makes no code.
    //
    // Each instantiation is a function of its own, and the body is inline in
    // its loops.  The code of the caller then cannot change the code of the
    // timed loop.  A measure that GCC inlines into a small main gets the
    // registers and the alignment of main, and a call of a cold function
    // before it moves the loops into main.cold.
    //
    // The function is hot, because GCC also takes a function for cold when each
    // call of it is in cold code.  A call of a cold function, such as the mint
    // of a ring, makes each block that always runs after it cold.  The rows of a
    // bench after such a call then got code for size, in each loop and in each
    // body.  A function with the attribute keeps the code of a hot loop below
    // each caller.
    //
    // A home of a row takes the overload after this one, so its loop always
    // runs in a frame at a fixed page offset (the home of a row).
    template <typename Body>
        requires(!detail::is_row_home_v<std::remove_cvref_t<Body>>)
    [[nodiscard, gnu::noinline, gnu::hot]] Report measure(Body&& body) const {
        MeasureOpening opening = open_();
        const ::fixy::Option<::fixy::CpuIndex> pinned_cpu = opening.pin.cpu;

        const double nspc = Timer::ns_per_cycle();
        const uint64_t ovh = Timer::overhead_cycles();
        const size_t S = samples_ ? samples_ : env_samples_();

        // Mint the RdtscPinned witness immediately after
        // sched_setaffinity (or warden hardening apply) — the proof
        // travels by const-ref through the measurement loop and
        // auto_batch_; calls to rdtsc_start/end go through the
        // pinned-overload pair, gated on the witness.  No CPU
        // (pin failure) still mints a witness — the type-system
        // invariant is "we tried to pin"; runtime observation of
        // pin_witness.core().is_some() distinguishes hard-failed
        // from successful pins on the report.
        const RdtscPinned pin_witness{pinned_cpu, RdtscPinned::mint_tag{}};

        const size_t batch = (batch_ == 0) ? auto_batch_(body, pin_witness) : batch_;

        // Wall-time cap: explicit `.max_wall_ms()` wins; else env var
        // CRUCIBLE_BENCH_WALL_MS; else default `kDefaultMaxWallMs`.
        // Zero disables capping entirely.
        const size_t wall_cap_ms = have_max_wall_ ? max_wall_ms_ : env_wall_ms_().value_or(kDefaultMaxWallMs);
        const std::uint64_t start_all_ns = detail::read_monotonic_ns();
        // Both budgets are in nanoseconds, the unit of the clock.  A
        // compare of a count of milliseconds with a count of nanoseconds once
        // ended the warmup after 2.5 us in place of 2.5 s.
        const std::uint64_t wall_budget_ns = ::fixy::saturating_mul(std::uint64_t{wall_cap_ms}, kNsPerMs);
        const std::uint64_t warmup_budget_ns = wall_budget_ns / 4;

        std::size_t warmed = 0;
        for (size_t i = 0; i < warmup_; ++i) {
            body();
            warmed = i + 1;
            // Budget check every 64 iterations — a read of the clock is
            // ~20 ns, amortizing it keeps overhead under 1% for ≥2 µs
            // bodies and invisible for anything heavier.
            if (wall_cap_ms > 0 && (i & 63) == 63) {
                if (detail::read_monotonic_ns() - start_all_ns > warmup_budget_ns) {
                    break;
                }
            }
        }
        // The time of the warmup, from which the plan reads the cost of one
        // call of the body (the windows).
        const std::uint64_t warmup_ns = detail::read_monotonic_ns() - start_all_ns;

        // Pre-sized to S; if the wall-cap cutoff fires early, we trim to
        // `filled` below so downstream stats (sort, percentile) only see
        // real samples — never default-zero trailing slots.
        ::fixy::HeapArray<double> ns_samples = ::fixy::mint_heap_array(
            ::foundation::effects::testing::test().alloc,
            ::fixy::HeapCount<double>::expect_fits(S, "the count of the samples fits a layout"), 0.0);
        size_t filled = 0;

        SampleWindow window = start_window_(pinned_cpu, planted_gap_, planted_steal_);
        // The windows share the samples and the time that the cap leaves
        // after the warmup (the windows).
        const std::uint64_t used_ns = window.start_ns - start_all_ns;
        const WindowPlan plan = plan_windows_(WindowRequest{
            .samples = S,
            .cap = wall_cap_ms > 0 ? WallCap::On : WallCap::Off,
            .remaining_ns = wall_budget_ns > used_ns ? wall_budget_ns - used_ns : 0,
            .planned_ns = detail::planned_loop_ns(warmup_ns, warmed, S, batch),
        });
        window.window_ns = plan.window_ns;

        for (WindowBound const& bound : plan.bounds) {
            for (size_t taken = 0; taken < bound.samples; ++taken) {
                if constexpr (requires { body.before_sample(); }) {
                    body.before_sample();
                }
                // The pinned-overload form — the witness's existence
                // proves a sched_setaffinity (or hardening apply) ran above
                // and the thread has not migrated since.
                const uint64_t t0 = rdtsc_start(pin_witness);
                for (size_t j = 0; j < batch; ++j)
                    body();
                const uint64_t t1 = rdtsc_end(pin_witness);
                // RDTSCP+LFENCE guarantees t1 >= t0 (each RDTSC pair is
                // monotone on a single core); modular unsigned subtraction
                // is therefore safe. The older form `(t1 > t0 + ovh)`
                // wraps to false when t0 + ovh overflows UINT64_MAX, which
                // can happen after a long runtime on a 4+ GHz core.
                const uint64_t raw = t1 - t0;
                const uint64_t d = (raw > ovh) ? (raw - ovh) : 0;
                // After the reading of the end, so the check of the position
                // is outside the timed region.  The windows share S samples.
                // The value door set takes the value alone, so no closure holds
                // the body of the bench.
                const double sample_ns = (static_cast<double>(d) * nspc) / static_cast<double>(batch);
                ns_samples.set(filled, sample_ns);
                ++filled;
                // The reading of the end of the sample is the clock of the
                // part of the time of the window, so the check costs no read.
                if (taken + 1 >= kMinWindowSamples && t1 > bound.deadline_tsc) break;
            }
            static_cast<void>(window.ends.append(filled));
            close_window_(window);
        }
        return close_(std::move(opening), window, ns_samples, LoopCounts{.filled = filled, .batch = batch});
    }

    // Times the step of a home on its state (the home of a row).  The call
    // goes through the door of a page frame, so the frame of the loop and
    // the home have fixed page offsets.
    template <typename State, typename Step>
    [[nodiscard]] Report measure(RowHome<State, Step>& home) const {
        return detail::call_on_page_frame(
            [this, &home]() noexcept { return measure(detail::HomeBody<State, Step>{home}); });
    }

private:
    // What open_ holds for the whole measurement: the policy guard, which
    // reverts the policy when the measurement ends, and the pin.
    struct MeasureOpening {
        crucible::warden::AppliedPolicy hardening_guard{};
        PinResult pin{};
    };

    // Whether the wall cap bounds the time of the sampled loop.
    enum class WallCap : std::uint8_t {
        Off,
        On,
    };

    // What plan_windows_ splits: the samples of the run, the time that the cap
    // leaves after the warmup, which can be zero, and the planned time of the
    // sampled loop from the warmup, or zero with no warmup
    // (detail::planned_loop_ns).
    struct WindowRequest {
        std::size_t samples = 0;
        WallCap cap = WallCap::Off;
        std::uint64_t remaining_ns = 0;
        std::uint64_t planned_ns = 0;
    };

    // What the sampled loop gives close_: the count of the samples that it
    // filled, and the count of the calls of the body in each sample.
    struct LoopCounts {
        std::size_t filled = 0;
        std::size_t batch = 1;
    };

    // One window of the sampled loop: its part of the samples, and the
    // reading of the TSC after which it takes no more sample (the windows).
    struct WindowBound {
        std::size_t samples = 0;
        std::uint64_t deadline_tsc = 0;
    };

    // The windows of the sampled loop, in order, and the planned length of a
    // window.
    struct WindowPlan {
        ::fixy::FixedList<WindowBound, kMaxWindows> bounds{};
        std::uint64_t window_ns = 0;
    };

    // What one end of a window keeps: the control that ran there (the control),
    // and the time that each watched thread lost in the window that ends there
    // (the judgment of each window), in the order of SampleWindow::watched.
    struct WindowEnd {
        ::fixy::FixedArray<std::uint64_t, kPauseThreads> watched_lost_ns{};
        ControlReading control{};
        std::uint32_t pad = 0;
    };

    // What start_window_ reads just before the sampled loop: the clock of
    // the pinned CPU and, with BPF, the counters that close_ subtracts.  The
    // loop adds the end of each window, and close_window_ adds the time that
    // the measuring thread and each watched thread lost in it.
    struct SampleWindow {
        uint64_t freq_start = 0;
        // The monotonic clock at the start of the sampled loop, in
        // nanoseconds.
        std::uint64_t start_ns = 0;
        // The files of the measuring thread that the two readings of the
        // pause check read, and the first reading (the pause check).
        detail::PauseFiles pause_files{};
        ::fixy::Side<side::ReadingBefore, PauseReading> pause_before{PauseReading{}};
        // The clocks at the end of the last window, and the count of the
        // samples at the end of each window with the time that the measuring
        // thread lost in it (the windows).
        WindowClock clock_last{};
        ::fixy::FixedList<std::size_t, kMaxWindows> ends{};
        ::fixy::FixedList<std::uint64_t, kMaxWindows> lost_ns{};
        // The other threads that ran at the first reading, with the clocks of
        // their last reading (the judgment of each window).
        ::fixy::FixedList<detail::WatchedThread, kPauseThreads> watched{};
        // The start of the first window, and then the end of each window that
        // ended.  They stand on the heap in one list, because a row depends on
        // the distance from its state to the frame of the loop (the home of a
        // row), and this frame holds the window.
        ::fixy::HeapArray<WindowEnd> window_ends{};
        // The planned length of a window.
        std::uint64_t window_ns = 0;
        // The steal clock of the cores of the claim at the end of the last
        // window, and the largest steal of a core in each window, or
        // kStealNotKnown (the judgment of each window).  The loop reads the
        // clock at each end of a window only when reads_clock is true: the
        // clock judges the claim (has_steal_clock), and the process had another
        // thread at the first reading, which can park.  A Run of one thread then
        // makes no read of the clock in its loop, and each read costs one bpf
        // system call between two samples.
        bool reads_clock = false;
        ::fixy::FixedList<ClockSteal, kStealCores> clock_steal_last{};
        ::fixy::FixedList<std::uint64_t, kMaxWindows> steal_ns{};
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        ::fixy::Option<::fixy::Ref<::crucible::perf::SenseHub const>> hub{};
        // SchedSwitch — see detail::senses_instance() docblock for cost
        // analysis.  Pre/post are ~1 ns volatile loads each; the walk
        // happens at print time on bg thread, never per-iteration.
        ::fixy::Option<::fixy::Ref<::crucible::perf::SchedSwitch const>> sw{};
        ::crucible::perf::Snapshot bpf_pre{};
        ::fixy::process::PageFaults faults_pre{};
        uint64_t sched_pre_idx = 0;
#endif
        // The counters of the measuring thread and their first read (the indirect
        // branches).
        ::fixy::Option<detail::IndirectCounters> indirect_counters{};
        ::fixy::Option<IndirectBranches> indirect_before{};
    };

    // Resolves the policy and pins the thread.  The policy wins when the
    // builder set one; else the variable CRUCIBLE_BENCH_HARDENING
    // (production, cloud_vm, dev_quiet or none) names one; else pin_()
    // pins the thread directly.
    [[nodiscard, gnu::noinline]] MeasureOpening open_() const noexcept {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        // The first opening of a process loads the senses, before its pin.  So
        // the warmup stands between the load and the sampled loop, and it warms
        // the caches of the measuring core after the move back.
        static_cast<void>(detail::senses_instance());
#endif
        // The bench applies a policy at the start of a measurement, which is
        // startup work, so it holds the startup load context.
        const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
        ::fixy::Option<crucible::warden::Policy> policy = have_hardening_ ? ::fixy::some(hardening_) : env_hardening_();
        return std::move(policy).match(
            [&startup](crucible::warden::Policy chosen) noexcept {
                crucible::warden::AppliedPolicy guard =
                    crucible::warden::mint_hardening(startup, detail::harness_topology(), chosen);
                ::fixy::Option<::fixy::CpuIndex> const pinned = guard.pinned_cpu();
                return MeasureOpening{.hardening_guard = std::move(guard), .pin = PinResult::one(pinned)};
            },
            [this]() noexcept { return MeasureOpening{.hardening_guard = {}, .pin = pin_()}; });
    }

    [[nodiscard, gnu::noinline]] static SampleWindow start_window_(::fixy::Option<::fixy::CpuIndex> pinned_cpu,
                                                                   ::fixy::Option<PlantedGap> const& gap,
                                                                   ::fixy::Option<PlantedSteal> const& steal) {
        SampleWindow window{};
        window.freq_start = detail::read_cpu_freq_hz(pinned_cpu);
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        const ::fixy::Ref<::crucible::perf::Senses const> senses = detail::senses_instance();
        window.hub = senses->sense_hub();
        window.sw = senses->sched_switch();
        for (auto const hub : window.hub) {
            window.bpf_pre = hub->read(::foundation::effects::testing::test().nondet);
            window.faults_pre = detail::read_process_faults();
        }
        for (auto const sw : window.sw)
            window.sched_pre_idx = sw->timeline_write_index();
#endif
        window.pause_files = detail::open_pause_files();
        window.pause_files.gap = gap;
        window.pause_files.steal_plant = steal;
        window.pause_before = detail::read_pause_before(window.pause_files);
        // The watched threads and the room of the ends of the windows come
        // before the clocks of the start, so the loop makes no allocation.
        detail::watch_running_threads(window.pause_before.value(), window.watched);
        window.window_ends =
            ::fixy::mint_heap_array(::foundation::effects::testing::test().alloc,
                                    ::fixy::HeapCount<WindowEnd>::constant<kMaxControls>(), WindowEnd{});
        // The first reading holds the measuring thread among the threads of
        // the process, so another thread makes two of them.
        window.reads_clock =
            detail::has_steal_clock(window.pause_files) && window.pause_before.value().others.size() > 1;
        if (window.reads_clock) detail::read_clock_steals(window.pause_files, 0, window.clock_steal_last);
        window.indirect_counters = detail::open_indirect_counters();
        window.window_ends.set(0, WindowEnd{.control = read_control()});
        window.indirect_before = detail::read_indirect_branches(window.indirect_counters);
        window.clock_last = detail::read_window_clock();
        window.start_ns = detail::read_monotonic_ns();
        return window;
    }

    // The windows of the sampled loop (the windows): window_count_of() of the
    // request, the first samples % count of them with one more sample, and
    // each window with the end of its part of the time, from the TSC of now.
    // With no cap, or with no calibration of the TSC, a window has no end of
    // its time.  The planned length of a window is its part of the planned
    // time of the loop, or of the time that the cap leaves when that is less.
    [[nodiscard, gnu::noinline]] static WindowPlan plan_windows_(WindowRequest const& request) noexcept {
        WindowPlan plan{};
        double const nspc = Timer::ns_per_cycle();
        bool const is_timed = request.cap == WallCap::On && nspc > 0.0;
        std::uint64_t const budget_ns =
            is_timed && request.remaining_ns < request.planned_ns ? request.remaining_ns : request.planned_ns;
        std::size_t const count = detail::window_count_of(request.samples, request.planned_ns, budget_ns);
        if (count == 0) return plan;
        auto const remaining_ns = static_cast<double>(request.remaining_ns);
        std::uint64_t const span_tsc =
            is_timed ? static_cast<std::uint64_t>(remaining_ns / nspc / static_cast<double>(count)) : 0;
        plan.window_ns = budget_ns / count;
        std::size_t const base = request.samples / count;
        std::size_t const extra = request.samples % count;
        std::uint64_t const start_tsc = rdtsc_start();
        for (std::size_t done = 0; done < count; ++done) {
            std::size_t const share = base + (done < extra ? std::size_t{1} : std::size_t{0});
            std::uint64_t const deadline = is_timed ? start_tsc + span_tsc * (done + 1) : UINT64_MAX;
            static_cast<void>(plan.bounds.append(WindowBound{.samples = share, .deadline_tsc = deadline}));
        }
        return plan;
    }

    // Reads the clocks at the end of the last window that the loop ended, and
    // keeps the time that the measuring thread lost in that window (the
    // windows).  The two reads come between two samples, outside the timed
    // regions.
    [[gnu::noinline]] static void close_window_(SampleWindow& window) noexcept {
        WindowClock const clock = detail::read_window_clock();
        static_cast<void>(window.lost_ns.append(detail::lost_between(
            ::fixy::side_as<side::ReadingBefore>(window.clock_last), ::fixy::side_as<side::ReadingAfter>(clock))));
        window.clock_last = clock;
        // The losses of the watched threads in the window that ends here (the
        // judgment of each window): one read of a clock for each thread.
        std::size_t const closed = window.lost_ns.size() - 1;
        WindowEnd window_end{};
        for (::fixy::Index<kPauseThreads> const place : ::fixy::IndexRange<kPauseThreads>{}) {
            if (place.raw() >= window.watched.size()) break;
            detail::WatchedThread watched =
                *window.watched.view().get(place.raw()).expect("the test above found the watched thread");
            std::uint64_t const lost = detail::read_watched(watched);
            window.watched.set(place, watched);
            window_end.watched_lost_ns.set(place, lost);
        }
        // The steal of the cores of the claim in the window that ends here:
        // one read of the steal clock (the judgment of each window).
        if (window.reads_clock) {
            ::fixy::FixedList<ClockSteal, kStealCores> now{};
            detail::read_clock_steals(window.pause_files, ::fixy::saturating_narrow<std::uint32_t>(closed + 1), now);
            static_cast<void>(
                window.steal_ns.append(largest_steal_between(window.clock_steal_last.view(), now.view())));
            window.clock_steal_last = now;
        }
        // The control after the window, and before the next one (the control).
        window_end.control = read_control();
        window.window_ends.set(::fixy::strict_add(closed, std::size_t{1}), window_end);
    }

    // The judgment of each window, into the report (the judgment of each
    // window).  It keeps the loss of the measuring thread in each window and
    // the loss of each watched thread that spun over the whole loop.  The
    // windows judge a report whose measuring thread made no sleep and whose
    // other threads each spun.  A judged report with the clean windows that it
    // needs (clean_windows_needed) gets the percentiles of the samples of its
    // clean windows, from loop_order, the samples in the order of the loop.
    // Complexity: linear in the samples and in the windows times the judged
    // threads.
    static void judge_windows_(SampleWindow const& window, PauseReading const& after,
                               ::fixy::View<const double> loop_order, Report& r) noexcept {
        std::size_t const count = window.lost_ns.size();
        r.window_count = count;
        r.window_ns = window.window_ns;
        if (count == 0) return;
        ::fixy::FixedList<std::size_t, kPauseThreads> spun{};
        detail::spun_watched(window.pause_before.value(), after, window.watched.view(), spun);
        r.judged_threads = spun.size();
        bool const is_spin_rule = r.pause.basis == PauseBasis::LostTime && r.pause.parked_threads == 0;
        bool const is_park_rule = !is_spin_rule && window.reads_clock && window.steal_ns.size() == count
                               && r.pause.steal_source == StealSource::Clock;
        r.window_rule = is_spin_rule ? WindowRule::Spin : is_park_rule ? WindowRule::Park : WindowRule::None;
        r.is_window_judged = r.window_rule != WindowRule::None;
        const ::foundation::effects::Alloc alloc = ::foundation::effects::testing::test().alloc;
        r.window_lost_ns =
            ::fixy::mint_heap_array(alloc,
                                    ::fixy::HeapCount<std::uint64_t>::expect_fits(
                                        ::fixy::strict_mul(count, ::fixy::strict_add(std::size_t{1}, spun.size())),
                                        "the count of the test fits a layout"),
                                    std::uint64_t{0});
        std::size_t place = 0;
        for (std::uint64_t const lost : window.lost_ns) {
            r.window_lost_ns.set(place, lost);
            ++place;
        }
        // The first element is the start of the first window.
        const ::fixy::View<const WindowEnd> ends =
            window.window_ends.view().window(1, count).expect("each window has its end");
        for (std::size_t const watched_place : spun) {
            for (WindowEnd const& window_end : ends) {
                r.window_lost_ns.set(place, *window_end.watched_lost_ns.view()
                                                 .get(watched_place)
                                                 .expect("a watched thread has a loss for each window"));
                ++place;
            }
        }
        if (!r.is_window_judged) return;
        const ::fixy::View<const std::uint64_t> losses_view{r.window_lost_ns.view()};
        const WindowLosses losses{
            .own = losses_view.window(0, count).expect("the losses hold the window of the measuring thread"),
            .others = spun.size() == 0 ? ::fixy::View<const std::uint64_t>{}
                                       : losses_view.window(count, ::fixy::strict_mul(count, spun.size()))
                                             .expect("the losses hold each judged thread"),
            .threads = spun.size(),
        };
        // The rule park keeps the steal of each window in the report, and the
        // windows whose steal is not known.
        if (is_park_rule) {
            r.window_steal_ns = ::fixy::mint_heap_array(
                alloc, ::fixy::HeapCount<std::uint64_t>::expect_fits(count, "the count of the test fits a layout"),
                std::uint64_t{0});
            std::size_t slot = 0;
            for (std::uint64_t const steal : window.steal_ns) {
                r.window_steal_ns.set(slot, steal);
                r.steal_unknown_windows += steal == kStealNotKnown ? std::size_t{1} : std::size_t{0};
                ++slot;
            }
        }
        // The clean flag of each window by the rule of the report.
        ::fixy::FixedList<bool, kMaxWindows> is_clean{};
        const ::fixy::View<const std::uint64_t> steal_view{r.window_steal_ns.view()};
        for (std::size_t window_index = 0; window_index < count; ++window_index) {
            bool const is_window_clean =
                is_park_rule ? is_clean_steal_window(steal_view, window_index) : is_clean_window(losses, window_index);
            static_cast<void>(is_clean.append(is_window_clean));
            r.clean_windows += is_window_clean ? std::size_t{1} : std::size_t{0};
        }
        auto const is_clean_at = [&is_clean](std::size_t window_index) noexcept {
            for (auto const flag : is_clean.view().get(window_index)) {
                return bool{*flag};
            }
            return false;
        };
        if (!r.has_clean_windows()) return;
        std::size_t clean_samples = 0;
        std::size_t begin = 0;
        std::size_t index = 0;
        for (std::size_t const end : window.ends) {
            if (is_clean_at(index) && end > begin) clean_samples += end - begin;
            begin = end;
            ++index;
        }
        if (clean_samples == 0) return;
        ::fixy::HeapArray<double> clean = ::fixy::mint_heap_array(
            alloc, ::fixy::HeapCount<double>::expect_fits(clean_samples, "the count of the test fits a layout"), 0.0);
        std::size_t filled = 0;
        begin = 0;
        index = 0;
        for (std::size_t const end : window.ends) {
            if (is_clean_at(index)) {
                for (std::size_t sample = begin; sample < end; ++sample) {
                    clean.set(filled, *loop_order.get(sample).expect("a window holds samples of the loop"));
                    ++filled;
                }
            }
            begin = end;
            ++index;
        }
        r.clean_pct = Percentiles::compute(clean);
    }

    // The control beside the windows of the run (the control).  A planted control
    // gives each reading, and it changes no best value of the process.
    [[nodiscard]] Control judge_controls_(SampleWindow const& window) const noexcept {
        std::size_t const count = window.ends.size() + 1;
        ::fixy::FixedList<ControlReading, kMaxControls> readings{};
        for (PlantedControl const& planted : planted_control_) {
            for (std::size_t place = 0; place < count; ++place)
                static_cast<void>(readings.append(planted.reading_at(place)));
            return judge_control(readings.view(), window.ends.view(),
                                 ControlScale{.ns_per_tick = Timer::ns_per_cycle(), .grain_ticks = 1});
        }
        for (WindowEnd const& window_end :
             window.window_ends.view().window(0, count).expect("each window that ended has a reading"))
            static_cast<void>(readings.append(window_end.control));
        return detail::judge_control_of_process(readings.view(), window.ends.view());
    }

    // Ends the measurement and builds its report from the samples that the
    // sampled loop filled.
    [[nodiscard, gnu::noinline]] Report close_(MeasureOpening opening, SampleWindow const& window,
                                               ::fixy::HeapArray<double> const& taken, LoopCounts counts) const {
        const std::size_t filled = counts.filled;
        const std::size_t batch = counts.batch;
        const ::fixy::Side<side::ReadingAfter, PauseReading> pause_after = detail::read_pause_after(window.pause_files);
        const ::fixy::Option<IndirectBranches> indirect_after =
            detail::read_indirect_branches(window.indirect_counters);
        // The samples that the loop filled, the first filled of taken.
        ::fixy::HeapArray<double> ns_samples =
            part_of_samples(::fixy::View<const double>{taken.view()}, ::fixy::side_as<side::PartFirst>(std::size_t{0}),
                            ::fixy::side_as<side::PartEnd>(filled));
        const ::fixy::Option<::fixy::CpuIndex> pinned_cpu = opening.pin.cpu;
        const uint64_t freq_start = window.freq_start;

        const std::uint64_t end_ns = detail::read_monotonic_ns();
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        ::crucible::perf::Snapshot const& bpf_pre = window.bpf_pre;
        const uint64_t sched_pre_idx = window.sched_pre_idx;
        ::crucible::perf::Snapshot bpf_post{};
        ::fixy::process::PageFaults faults_post{};
        uint64_t sched_post_idx = 0;
        for (auto const hub : window.hub) {
            faults_post = detail::read_process_faults();
            bpf_post = hub->read(::foundation::effects::testing::test().nondet);
        }
        for (auto const sw : window.sw)
            sched_post_idx = sw->timeline_write_index();
#endif
        const uint64_t freq_end = detail::read_cpu_freq_hz(pinned_cpu);
        // The measurement ends here, and so does the pin.  A failed restore
        // leaves the pin in place, and the next Run pins again in any case.
        PinResult& pin = opening.pin;
        (void)pin.restore();

        // Drift: compare first-half vs second-half p50 as a proxy for
        // frequency or cache-state transitions during the run. Use
        // (N+1)/2 so that on odd N, h1 contains the median element and
        // is never shorter than h2 — makes the comparison symmetric in
        // "which half includes the middle sample?" rather than biased
        // toward the lower half (which N/2 would do).
        //
        // N is ns_samples.size(), not the requested S — when the
        // wall-time cap breaks the sample loop early, ns_samples is
        // shorter than S and using S here would read past the end.
        double drift = 0;
        bool drift_flag = false;
        const size_t N = ns_samples.size();
        const ::fixy::View<const double> loop_order{ns_samples.view()};
        if (N >= 200) {
            std::size_t const half = (N + 1) / 2;
            const double m1 = median_of_part(part_of_samples(
                loop_order, ::fixy::side_as<side::PartFirst>(std::size_t{0}), ::fixy::side_as<side::PartEnd>(half)));
            const double m2 = median_of_part(
                part_of_samples(loop_order, ::fixy::side_as<side::PartFirst>(half), ::fixy::side_as<side::PartEnd>(N)));
            const double m = (m1 + m2) / 2.0;
            drift = (m > 0) ? ::fixy::fp::abs(m1 - m2) / m * 100.0 : 0.0;
            drift_flag = drift > 10.0;
        }

        // The median of each window, from its samples in the order of the
        // loop, before the sort of all the samples (the windows).
        ::fixy::FixedList<double, kMaxWindows> window_medians{};
        std::size_t window_begin = 0;
        for (std::size_t const window_end : window.ends) {
            if (window_end > window_begin) {
                static_cast<void>(window_medians.append(
                    median_of_part(part_of_samples(loop_order, ::fixy::side_as<side::PartFirst>(window_begin),
                                                   ::fixy::side_as<side::PartEnd>(window_end)))));
            }
            window_begin = window_end;
        }
        Report r;
        r.windows = spread_of_windows(window_medians.view());
        r.name = name_;
        r.batch = batch;
        r.pinned_cpu = pinned_cpu;
        r.pinned_cpu_count = pin.cpu_count;
        r.drift_pct = drift;
        r.drift_flag = drift_flag;
        r.wall_ns = static_cast<double>(end_ns - window.start_ns);
        // The arm takes the two readings by value, so it reaches no writer of
        // the sum through the window.
        r.pause = planted_switches_.match(
            [pause_before = window.pause_before, pause_after](PlantedSwitches const& planted) noexcept {
                return detail::pause_between(detail::with_planted_switches(pause_before, planted.before),
                                             detail::with_planted_switches(pause_after, planted.after));
            },
            [&window, &pause_after]() noexcept { return detail::pause_between(window.pause_before, pause_after); });
        r.window_basis = r.pause.basis == PauseBasis::LostTime ? PauseBasis::LostTime : PauseBasis::NotMeasured;
        r.paused_windows = detail::paused_windows_of(window.lost_ns.view(), r.pause.basis);
        // The judgment of each window reads the samples in the order of the
        // loop, so it comes before the sort of all the samples.
        judge_windows_(window, pause_after.value(), loop_order, r);
        r.control = judge_controls_(window);
        r.pct = Percentiles::compute(ns_samples);
        r.samples = std::move(ns_samples);

        // Sysfs-based freq drift check.
        r.freq_start_hz = freq_start;
        r.freq_end_hz = freq_end;
        if (freq_start > 0 && freq_end > 0) {
            const auto hi = ::fixy::max(freq_start, freq_end);
            const auto lo = ::fixy::min(freq_start, freq_end);
            const double ratio = static_cast<double>(hi - lo) / static_cast<double>(hi);
            r.freq_drift_flag = ratio > 0.05;
        }

        // The cycles of the core of the mean call and of the median call,
        // from the clock of the core (CoreClock), independent of the PMU.
        if (const double cycles_per_ns = CoreClock::cycles_per_ns(); cycles_per_ns > 0.0) {
            r.cycles_per_op = r.pct.mean * cycles_per_ns;
            r.p50_cycles = r.pct.p50 * cycles_per_ns;
        }
        // A bench that prints its rows with no report of the harness still
        // shows the mark of the floor, on standard error (the cycle floor).
        if (r.is_below_cycle_floor()) {
            ::fixy::report(::fixy::Sink::Err,
                           "bench: the row {} takes {} cycle a call, below {}, so its timed loop lost the work of its "
                           "body, and the row is NOT VALID.  Give each input of the body an input sink, such as "
                           "bench::mark_changed(object).\n",
                           r.name.view(), ::fixy::Fixed<2>{r.p50_cycles}, ::fixy::Fixed<2>{kCycleFloor});
        }

        // The mark of the indirect branches goes to standard error too, for the same
        // reason.
        r.keep_branches(detail::branches_between(window.indirect_before, indirect_after));
        if (r.has_mispredicted_calls()) {
            ::fixy::report(::fixy::Sink::Err,
                           "bench: the processor mispredicted {} % of the indirect branches of the row {}, so the time "
                           "of the row holds the branch predictor.  Call each function of the body directly, or start "
                           "the bench again and compare the rows of a process with no mark.\n",
                           ::fixy::Fixed<2>{r.indirect_miss_share().value_or(0.0) * 100.0}, r.name.view());
        }

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
        for (auto const hub : window.hub) {
            r.bpf_delta = bpf_post - bpf_pre;
            r.faults = ::crucible::perf::growth_between(window.faults_pre, faults_post);
            // attached_programs() returns Refined<bounded_above<64>, size_t>
            // — the type carries a structural ≤64 bound that
            // matches inplace_vector<bpf_link*, 64>'s capacity.  Unwrap with
            // .value() for the raw count expected by the bench Report
            // struct (kept as plain size_t for printf-friendly emission).
            r.bpf_attached = hub->attached_programs().value();
        }
        // SchedSwitch off-CPU top-K — walk the timeline events that
        // landed during this bench window and maintain a sorted
        // top-K (K=5) of the longest spikes.  All work is on the bg
        // thread; per-iteration cost is the 2 × ~1 ns
        // timeline_write_index() reads done pre/post the loop.
        // Per-event walk cost is ≤ K comparisons + at most K element
        // shifts — for K=5 that's <50 ns per event, totalled across
        // ≤TIMELINE_CAPACITY events per bench.
        r.sched_pre_idx = sched_pre_idx;
        r.sched_post_idx = sched_post_idx;
        // With no scheduler counter, the view stays empty and both indexes
        // stay zero, so the walk below does nothing.
        ::fixy::mmap::SharedView<const ::crucible::perf::TimelineSchedEvent> view{};
        for (auto const sw : window.sw)
            view = sw->timeline_view();
        r.sched_offcpu = detail::top_offcpu_of(view, ::fixy::side_as<side::ReadingBefore>(sched_pre_idx),
                                               ::fixy::side_as<side::ReadingAfter>(sched_post_idx));
#endif

        return r;
    }

    enum class Pin : uint8_t {
        Auto,
        Explicit,
        None,
        FanOut
    };

    RunName name_{};
    size_t samples_ = 0;  // TODO: strong type (count, not an id)
    size_t warmup_ = 10000;  // TODO: strong type
    size_t batch_ = 0;  // TODO: strong type
    // The CPU of .core(), or no value, which falls through to Auto.
    ::fixy::Option<::fixy::CpuIndex> core_{};
    Pin pin_mode_ = Pin::Auto;

    // Default wall-time budget per Run. Caps any bench where the body
    // × 100'000 samples × 10'000 warmup would run for hours or hold
    // gigabytes of short-lived allocations that glibc's heap pool
    // can't promptly return to the OS. Override globally via
    // CRUCIBLE_BENCH_WALL_MS; per-Run via .max_wall_ms(ms); disable
    // entirely via .max_wall_ms(0) or CRUCIBLE_BENCH_WALL_MS=0.
    static constexpr size_t kDefaultMaxWallMs = 10000;
    static constexpr std::uint64_t kNsPerMs = 1000000;
    size_t max_wall_ms_ = kDefaultMaxWallMs;
    bool have_max_wall_ = false;  // true iff .max_wall_ms() was called

    // CRUCIBLE_BENCH_WALL_MS=<n>.  Empty, unset, or a text with no leading
    // decimal number, such as a negative value → default applies.
    [[nodiscard]] static ::fixy::Option<std::size_t> env_wall_ms_() noexcept {
        return env_value("CRUCIBLE_BENCH_WALL_MS")
            .match([](::fixy::TextView text) noexcept { return detail::leading_number(text); },
                   []() noexcept -> ::fixy::Option<std::uint64_t> { return ::fixy::none; });
    }

    // Optional realtime policy applied for the duration of measure().
    // When set, crucible::warden::mint_hardening() is invoked at the top of measure()
    // and the returned AppliedPolicy is held until measure() returns —
    // scheduler / affinity / mlocks revert automatically. `.core()` and
    // `.no_pin()` are overridden by the policy's own CoreSelector when
    // hardening is set (the policy's Topology-based pick wins).
    crucible::warden::Policy hardening_{crucible::warden::Policy::none()};
    bool have_hardening_ = false;

    // The counts of voluntary switches that a test plants in the two
    // readings of the pause check (pause_switches_for_test), or none.
    ::fixy::Option<PlantedSwitches> planted_switches_{};

    // The wait that a test plants in the two readings of the pause check
    // (pause_gap_for_test), or none.
    ::fixy::Option<PlantedGap> planted_gap_{};

    // The steal that a test plants in place of the steal clock
    // (steal_for_test), or none.
    ::fixy::Option<PlantedSteal> planted_steal_{};

    // The control that a test plants in place of each reading
    // (control_for_test), or none.
    ::fixy::Option<PlantedControl> planted_control_{};

    // CRUCIBLE_BENCH_HARDENING=production|cloud_vm|dev_quiet|none —
    // applies the named profile to every Run that doesn't call
    // .hardening() itself. Unset -> fall through to direct pin_() (no
    // hardening).
    [[nodiscard]] static ::fixy::Option<crucible::warden::Policy> env_hardening_() noexcept {
        using Named = ::fixy::Option<crucible::warden::Policy>;
        return env_value("CRUCIBLE_BENCH_HARDENING")
            .match(
                [](::fixy::TextView name) noexcept -> Named {
                    using ::fixy::TextView;
                    if (name == TextView{"production"}) return ::fixy::some(crucible::warden::Policy::production());
                    if (name == TextView{"cloud_vm"} || name == TextView{"vm"} || name == TextView{"cloud"})
                        return ::fixy::some(crucible::warden::Policy::cloud_vm());
                    if (name == TextView{"dev_quiet"} || name == TextView{"dev"})
                        return ::fixy::some(crucible::warden::Policy::dev_quiet());
                    if (name == TextView{"none"}) return ::fixy::some(crucible::warden::Policy::none());
                    return ::fixy::none;
                },
                []() noexcept -> Named { return ::fixy::none; });
    }

    // CRUCIBLE_BENCH_SAMPLES=<n> with n above zero, or 100000.
    [[nodiscard]] static size_t env_samples_() noexcept {
        constexpr std::size_t kDefaultSamples = 100000;
        const std::uint64_t asked =
            env_value("CRUCIBLE_BENCH_SAMPLES")
                .match([](::fixy::TextView text) noexcept { return detail::leading_number(text).value_or(0); },
                       []() noexcept { return std::uint64_t{0}; });
        return asked > 0 ? asked : kDefaultSamples;
    }

    // Apply affinity and return the CPU we actually ended up on.
    //
    //  • Pin::None → no affinity change, just report sched_getcpu().
    //  • Pin::Explicit with core_ >= 0 → target = core_, when the
    //    affinity of the process holds it.  A core outside the affinity
    //    prints a warning and takes the Auto choice (core_of_run).
    //  • Pin::Explicit with core_ < 0 (e.g. `.core(-1)` because the
    //    caller's env var defaulted to -1) → fall through to the Auto
    //    discovery path instead of silently skipping pinning.
    //  • Pin::Auto → hand off to `warden::select_hot_cpu_of` over the
    //    affinity of the process, which honors isolcpus, prefers P-cores,
    //    and (crucially) steers away from cpu0 and its SMT sibling because
    //    cpu0 absorbs timer IRQs / RCU callbacks on most Linux configs.
    //    Falls back to sched_getcpu() only if the selector returns -1
    //    (empty allowed set).  The pin never leaves the affinity.
    //
    // Each pin goes through fixy::sched::apply_affinity_to_cpu, the gated
    // door that records a pin event, so a CpuPinned proof of an earlier pin
    // on this thread stops being in force.  The harness holds the startup
    // load context, which owns Init, and the door admits it.  The result
    // holds the affinity that the pin replaced, and measure() restores it.
    //
    // After a successful pin, re-read sched_getcpu() — the
    // scheduler is not obliged to migrate us synchronously, so the
    // value we return is the one actually executing user code. On
    // a failed pin we return no CPU rather than
    // the pre-call sched_getcpu(), to avoid silently pretending we
    // successfully pinned.
    [[nodiscard]] PinResult pin_() const noexcept {
#ifdef __linux__
        if (pin_mode_ == Pin::None) return PinResult{.cpu = detail::calling_cpu(), .cpu_count = 0};
        const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
        if (pin_mode_ == Pin::FanOut) return fan_out_(startup);

        // The core of the run stays in the affinity of the process: the
        // explicit core when the affinity holds it, else the selector of
        // warden inside the affinity, with the heuristic of the Keeper's
        // mint_hardening(): isolcpu first, P-core preference, and no cpu0 or
        // its SMT sibling (timer-tick IRQ landing pad).
        const ::fixy::Option<::fixy::CpuIndex> asked =
            (pin_mode_ == Pin::Explicit) ? core_ : ::fixy::Option<::fixy::CpuIndex>{};
        const ::fixy::AffinityMask allowed = cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
        const Cores cores = Cores::of(
            ::fixy::side_as<side::AllowedCpus>(allowed),
            ::fixy::side_as<side::IsolatedCpus>((*detail::harness_topology()).isolated_cpus()), read_core_order());
        const ::fixy::Option<::fixy::CpuIndex> of_run = detail::core_of_run(cores, allowed, asked);
        for (::fixy::CpuIndex const named : asked) {
            if (of_run == asked) break;
            ::fixy::report(::fixy::Sink::Err,
                           "WARN bench: cpu{} is outside the affinity of the process, so the run measures on cpu{}\n",
                           named.raw(), printed_cpu(of_run));
        }
        CRUCIBLE_LET_ELSE(target, (::fixy::Option<::fixy::CpuIndex>{of_run.is_some() ? of_run : detail::calling_cpu()}),
                          PinResult{});

        // A failed pin gives an empty result: fail loudly, not silently.
        CRUCIBLE_LET_ELSE(
            prior,
            ::fixy::sched::apply_affinity_to_cpu(startup, detail::affinity_read_key, detail::affinity_set_key, target),
            PinResult{});
        // Re-read — scheduler may not have migrated us yet. This is a
        // benign race: `sched_getcpu()` reads the currently-executing
        // CPU, which, having just been restricted to {target} by
        // the pin, must be `target` on the next schedule
        // boundary. On short paths (no preemption between the pin
        // and getcpu) we might still report the previous CPU — accept
        // that inaccuracy rather than giving the kernel scheduler a vote and
        // burning a context switch inside every .measure().
        const ::fixy::Option<::fixy::CpuIndex> actual = detail::calling_cpu();
        return PinResult{.cpu = actual.is_some() ? actual : ::fixy::Option<::fixy::CpuIndex>::some(target),
                         .cpu_count = 1,
                         .prior = ::fixy::some(std::move(prior).hold())};
#else
        return PinResult{};
#endif
    }

    // Moves the measuring thread to a CPU of its affinity that isolcpus did
    // not isolate, and gives the thread back its affinity at once.  A pin
    // migrates the calling thread before the system call returns, so the
    // thread then runs on that CPU with its whole affinity.  The load
    // balancer never moves a thread to an isolated CPU, so the thread and
    // each thread of the body stay on the CPUs that are not isolated.  The
    // current CPU is the choice when it is not isolated.  Else the choice is
    // the CPU that warden::select_hot_cpu gives with the isolated CPUs left
    // out, and that selector keeps away from cpu0 and its interrupts.
    // Returns the number of CPUs that are not isolated.
    //
    // An affinity of isolated CPUs only is a claim of loop bench (the cores
    // of a run).  No load balancer spreads the threads of the body there, so
    // each thread of the body pins itself to a core of its slot: a worker
    // through pin_calling_thread_to(), and the threads of a door through the
    // placement OneCpuEach over Cores::first_slots_apart of slot 0.  The
    // measuring thread then takes the core of slot 0 for the measurement, and
    // the result counts each core of the claim.  An affinity with no CPU gets
    // no pin and a count of zero.  Complexity: linear in the number of
    // allowed CPUs, times the cost of one sysfs read.
    [[nodiscard]] static PinResult fan_out_(const ::fixy::InitLoadCtx& startup) noexcept {
#ifdef __linux__
        const ::fixy::AffinityMask allowed = cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
        const ::fixy::AffinityMask isolated = (*detail::harness_topology()).isolated_cpus();
        // A CPU that the run can start on: an allowed CPU that isolcpus did
        // not isolate.
        const auto is_free = [&allowed, &isolated](::fixy::CpuIndex cpu) noexcept {
            return allowed.holds(cpu) && !isolated.holds(cpu);
        };
        size_t free_count = 0;
        for (const ::fixy::CpuIndex cpu : allowed) {
            if (is_free(cpu)) ++free_count;
        }
        if (free_count == 0) return pin_to_measuring_core_(startup, allowed, isolated);

        ::fixy::Option<::fixy::CpuIndex> start_cpu = detail::calling_cpu();
        if (!start_cpu.is_some_and(is_free)) {
            crucible::warden::CoreSelector selector{};
            selector.prefer_isolcpu = false;
            selector.avoid_smt_sibling = false;
            start_cpu = crucible::warden::select_hot_cpu(startup, detail::harness_topology(), selector, isolated);
        }
        CRUCIBLE_LET_ELSE(start, std::move(start_cpu).filter(is_free), PinResult{});
        CRUCIBLE_LET_ELSE(
            prior,
            ::fixy::sched::apply_affinity_to_cpu(startup, detail::affinity_read_key, detail::affinity_set_key, start),
            PinResult{});
        if (std::move(prior).restore().is_err()) {
            // The thread keeps the pin to the start CPU, and the body runs
            // on that one CPU.
            return PinResult::one(::fixy::Option<::fixy::CpuIndex>::some(start));
        }
        return PinResult{.cpu = ::fixy::none, .cpu_count = free_count};
#else
        (void)startup;
        return PinResult{};
#endif
    }

#ifdef __linux__
    // The pin of the measuring thread of a fan-out to the core of slot 0 of a
    // claim, whose CPUs are all isolated.  The count of the result is the
    // count of the cores of the claim, and the result holds the replaced
    // affinity, which measure() gives back.  An empty claim or a failed pin
    // gives no pin and a count of zero.  Complexity: linear in the CPUs of the
    // claim, times the CPUs of the order of loop bench.
    [[nodiscard]] static PinResult pin_to_measuring_core_(const ::fixy::InitLoadCtx& startup,
                                                          ::fixy::AffinityMask const& allowed,
                                                          ::fixy::AffinityMask const& isolated) noexcept {
        const CoreOrder order = read_core_order();
        const Cores cores = Cores::of(::fixy::side_as<side::AllowedCpus>(allowed),
                                      ::fixy::side_as<side::IsolatedCpus>(isolated), order);
        CRUCIBLE_LET_ELSE(measuring,
                          detail::fan_out_core(::fixy::side_as<side::AllowedCpus>(allowed),
                                               ::fixy::side_as<side::IsolatedCpus>(isolated), order),
                          PinResult{});
        CRUCIBLE_LET_ELSE(prior,
                          ::fixy::sched::apply_affinity_to_cpu(startup, detail::affinity_read_key,
                                                               detail::affinity_set_key, measuring),
                          PinResult{});
        return PinResult{.cpu = ::fixy::Option<::fixy::CpuIndex>::some(measuring),
                         .cpu_count = cores.count(),
                         .prior = ::fixy::some(std::move(prior).hold())};
    }
#endif

    // Ramp batch size by 2× until the **body itself** (raw region minus
    // rdtsc overhead) exceeds 1000 cycles — keeps rdtsc overhead below
    // ~3 % of the measured region. Cap at 2^18.
    //
    // Older form compared `best` (includes overhead) to MIN_CYCLES, so
    // the terminator fired ~30 cycles early. Add `ovh` to the threshold
    // so the real body cost crosses 1000, not body+overhead.
    //
    // Takes `RdtscPinned const&` so the auto-tune pilot
    // loops use the pinned-overload TSC reads — same discipline as
    // the main measurement loop.  auto_batch_ runs *after* pin_() so
    // a witness is always available at the call site (measure()).
    template <typename Body>
    [[nodiscard]] size_t auto_batch_(Body&& body, RdtscPinned const& pin) const {
        constexpr uint64_t MIN_CYCLES = 1000;
        constexpr size_t MAX_BATCH = 1u << 18;
        constexpr size_t PILOT_SAMPLES = 100;

        const uint64_t ovh = Timer::overhead_cycles();

        size_t batch = 1;
        while (batch <= MAX_BATCH) {
            uint64_t best = UINT64_MAX;
            for (size_t i = 0; i < PILOT_SAMPLES; ++i) {
                const uint64_t t0 = rdtsc_start(pin);
                for (size_t j = 0; j < batch; ++j)
                    body();
                const uint64_t t1 = rdtsc_end(pin);
                // Same wrap-safety argument as in the main loop.
                const uint64_t d = t1 - t0;
                if (d < best) best = d;
            }
            if (best >= MIN_CYCLES + ovh) return batch;
            batch *= 2;
        }
        return MAX_BATCH;
    }
};

// ── System info ────────────────────────────────────────────────────

[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> env_core() noexcept;

// Prints the facts of the host and of the run: the processor, the governor,
// the profile, the CPUs, the cores of the run, the TSC and the BPF senses.
// Call it first in main, before a Run pins the thread.  It is noipa, so its
// report() calls stay out of main, and the rows after it stay in the hot code
// of main (the print doors of print()).
[[gnu::noipa]] inline void print_system_info() {
    using ::fixy::Sink;
    using ::fixy::TextView;
    ::fixy::report(Sink::Out, "=== system ===\n");

    // The first 4 KiB of /proc/cpuinfo hold the block of the first CPU.
    ::fixy::FixedText<4096> cpuinfo{};
    if (::foundation::os::read_file(::bench::detail::file_reads.io, ::bench::detail::file_reads.block, "/proc/cpuinfo",
                                    cpuinfo)
            .is_ok()) {
        ::fixy::report(Sink::Out, "  cpu:       {}\n", detail::value_of_line(cpuinfo.view(), "model name"));
    }
    ::fixy::FixedText<64> governor_text{};
    TextView const governor =
        detail::read_first_line("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", governor_text);
    if (governor.size() != 0) ::fixy::report(Sink::Out, "  governor:  {}\n", governor);

    // The profile this binary was built with, or none.  The root
    // CMakeLists.txt defines CRUCIBLE_PGO_PROFILE under CRUCIBLE_PGO=use
    // as "<tier> <collected> <commit> <tree>".  A number from a profiled
    // build and a number from a plain build are not comparable, and the
    // report says which one it is.
#ifdef CRUCIBLE_PGO_PROFILE
    ::fixy::report(Sink::Out, "  pgo:       {}\n", TextView{CRUCIBLE_PGO_PROFILE});
#else
    ::fixy::report(Sink::Out, "  pgo:       none\n");
#endif

#ifdef __linux__
    // The cores of the run, and the core of each Run with the default pin,
    // from the affinity of the process and CRUCIBLE_BENCH_CORE, as pin_()
    // picks it.
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    ::fixy::report(Sink::Out, "  cpus:      {} online\n", crucible::warden::num_online_cpus(startup));
    const ::fixy::AffinityMask allowed = cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
    const Cores cores = Cores::of(::fixy::side_as<side::AllowedCpus>(allowed),
                                  ::fixy::side_as<side::IsolatedCpus>((*detail::harness_topology()).isolated_cpus()),
                                  read_core_order());
    ::fixy::report(Sink::Out, "  core:      cpu{}, of the {} cpus of the affinity of the process\n",
                   printed_cpu(detail::core_of_run(cores, allowed, env_core())), allowed.popcount());
    if (cores.count() > 0) {
        ::fixy::report(Sink::Out, "  cores:     {} isolated cores, slot k on core k, in {}:", cores.count(),
                       cores.source() == SlotOrder::Claim
                           ? TextView{"the order of the claim from CRUCIBLE_BENCH_CORE_ORDER, the quietest first"}
                           : TextView{"ascending order, with no order from loop bench"});
        for (::fixy::CpuIndex const cpu : cores.slots()) {
            ::fixy::report(Sink::Out, " cpu{}", cpu.raw());
        }
        ::fixy::report(Sink::Out, "\n");
    }
    for (::fixy::CpuIndex const setup : read_setup_core()) {
        ::fixy::report(Sink::Out, "  setup:     cpu{} takes the load and the free of the BPF programs\n", setup.raw());
    }
#endif

    const double nspc = Timer::ns_per_cycle();
    const auto tsc_khz = static_cast<std::uint64_t>(Timer::tsc_freq_hz() / 1e3);
    ::fixy::report(Sink::Out, "  TSC:       {} kHz\n", tsc_khz);
    ::fixy::report(Sink::Out, "  RDTSC oh:  {} cycles, the TSC steps by {}\n", Timer::overhead_cycles(),
                   Timer::grain_cycles());
    if (nspc <= 0.0) {
        ::fixy::report(Sink::Err, "WARN bench: TSC calibration failed (ns_per_cycle == 0); cycles/op will read 0.\n");
    }

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    const ::fixy::Ref<::crucible::perf::Senses const> senses = detail::senses_instance();
    auto hub = senses->sense_hub();
    const auto cov = senses->coverage();
    if (hub.is_some()) {
        // Show both the SenseHub-internal tracepoint count and the
        // Senses-aggregator coverage, so a 0/3 attached banner is
        // distinguishable from a partial sense_hub-only attach.
        ::fixy::report(Sink::Out,
                       "  BPF senses: harness subset loaded (SenseHub={} tracepoints, {}/3 harness facades, steal "
                       "clock {}; full suite is reported by bench_perf_loader)\n",
                       std::move(hub).expect("the test above found the hub")->attached_programs().value(),
                       cov.attached_count(),
                       cov.steal_clock_attached ? ::fixy::TextView{"loaded"} : ::fixy::TextView{"not loaded"});
    } else if (cov.attached_count() > 0) {
        ::fixy::report(Sink::Out,
                       "  BPF senses: harness subset partial, {}/3 facades attached (sense_hub failed; set "
                       "CRUCIBLE_PERF_VERBOSE=1 for the logs of the loads)\n",
                       cov.attached_count());
    } else {
        ::fixy::report(Sink::Out, "  BPF senses: UNAVAILABLE. Set CRUCIBLE_PERF_VERBOSE=1 for the logs of the loads.\n"
                                  "              typical fix: sudo sysctl kernel.unprivileged_bpf_disabled=0\n"
                                  "              or run it through /usr/local/bin/crucible-caps (loop bench does)\n");
    }
#else
    ::fixy::report(Sink::Out, "  BPF senses: disabled at build time\n");
#endif

    for (TextView const samples : detail::start_value("CRUCIBLE_BENCH_SAMPLES")) {
        ::fixy::report(Sink::Out, "  samples:   {} (CRUCIBLE_BENCH_SAMPLES)\n", samples);
    }
    ::fixy::report(Sink::Out, "\n");
}

// The bench raises its nice value through the scheduling frame
// `mint_priority<-10>(ctx, body)`, not through a raw setpriority(2).  On
// Linux, `setpriority(PRIO_PROCESS, 0, nice)` sets the nice value of the
// calling thread.  The frame lends a `SchedPriority<-10>` proof to its body,
// which shows that the change ran in a context whose row owns Init.  The
// bench needs no proof after the call, so its body gives nothing.  The nice
// value stays in force after the frame ends.
//
// A failed call (EPERM, EACCES or EINVAL) is ignored.  A bench that runs
// without the permission keeps the default nice value.  The measurement
// still runs, with more scheduler noise in the tail.
inline void elevate_priority() noexcept {
#ifdef __linux__
    // ColdInitCtx owns Init, Alloc and IO, and it satisfies
    // CtxFitsPriorityMint.  A context over Init is built only from an Init
    // source, and the bench takes that source from the test witness.
    ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> const raised = ::fixy::sched::mint_priority<-10>(
        ::fixy::ColdInitCtx{::foundation::effects::testing::init()}, detail::priority_key, [](auto) noexcept {});
    static_cast<void>(raised.is_ok());
#endif
}

// ── Per-bench boilerplate helpers ──────────────────────────────────
//
// Every bench executable ends up duplicating:
//   - getenv-with-empty-check
//   - CRUCIBLE_BENCH_CORE → int parse (-1 if unset/invalid)
//   - CRUCIBLE_BENCH_JSON → bool
//   - a local `run = [&](...)` lambda that applies env-core to a new Run
//   - a JSON emission block after the reports array
//
// Pull those into the harness so every migration is the minimum needed.
// CRUCIBLE_BENCH_HARDENING is not parsed here — it's consumed by
// Run::measure() directly, so no bench-side work is required.

// The text of CRUCIBLE_BENCH_CORE_ORDER comes from the environment of the
// process at its start (the environment).  loop bench sets the variable in
// that environment (the cores of a run).  A file that does not read gives a
// warning and the empty order.  A text that parse_core_order() refuses ends
// the process, because loop bench writes each such text.  Complexity: linear
// in the environment.
inline CoreOrder read_core_order() noexcept {
    if (!detail::start_environment().is_read) {
        ::fixy::report(::fixy::Sink::Err, "WARN bench: /proc/self/environ does not read, so the slots of the run take "
                                          "the cores in ascending order\n");
        return CoreOrder{};
    }
    return detail::start_value("CRUCIBLE_BENCH_CORE_ORDER")
        .match(
            [](::fixy::TextView text) noexcept {
                return parse_core_order(text).match(
                    [](CoreOrder order) noexcept { return order; },
                    [&text]() noexcept -> CoreOrder {
                        ::fixy::fatal("CRUCIBLE_BENCH_CORE_ORDER is '{}', and it must hold CPU numbers with a comma "
                                      "between two, each CPU one time, such as 240,242,224",
                                      text);
                    });
            },
            []() noexcept { return CoreOrder{}; });
}

// CRUCIBLE_BENCH_CORE as a CPU, or no value when it is not set, is not a
// decimal number, or is past the range of a CpuIndex.  No value is the "no
// explicit pin" signal that Run::pin_() falls back to Auto on.
[[nodiscard]] inline ::fixy::Option<::fixy::CpuIndex> env_core() noexcept {
    return env_value("CRUCIBLE_BENCH_CORE")
        .and_then([](::fixy::TextView text) noexcept { return detail::leading_number(text); })
        .and_then([](std::uint64_t cpu) noexcept { return ::fixy::narrow<std::uint32_t>(cpu); })
        .map([](std::uint32_t cpu) noexcept { return ::fixy::CpuIndex{cpu}; });
}

// Whether a bench prints the JSON tail of its reports after their text.
enum class JsonTail : std::uint8_t {
    Off,
    On,
};

// CRUCIBLE_BENCH_JSON set to a value other than "0" asks for the JSON tail.
[[nodiscard]] inline JsonTail env_json() noexcept {
    return env_value("CRUCIBLE_BENCH_JSON")
        .match(
            [](::fixy::TextView text) noexcept { return text == ::fixy::TextView{"0"} ? JsonTail::Off : JsonTail::On; },
            []() noexcept { return JsonTail::Off; });
}

// One-shot: build a Run with env-driven core pinning and measure body.
// For benches that need .samples()/.warmup() overrides, construct Run
// directly and apply env_core() manually.
template <typename Body>
[[nodiscard]] inline Report run(::fixy::TextView name, Body&& body) {
    Run r{name};
    for (::fixy::CpuIndex const cpu : env_core())
        (void)r.core(cpu);
    return r.measure(std::forward<Body>(body));
}

// The same, for a name that a bench formats into a text of the base.
template <std::size_t Capacity, typename Body>
[[nodiscard]] inline Report run(::fixy::FixedText<Capacity> const& name, Body&& body) {
    return run(name.view(), std::forward<Body>(body));
}

// The report of a row in a home of its own: build_row_home builds the home
// from build and step, and run times the step on the state of the home (the
// home of a row).  The home ends after the Run.  A row that reads its state
// after the Run builds its home with build_row_home, and gives the home to
// run.
template <typename Build, typename Step>
    requires RowHomeBuild<Build> && RowHomeStep<Step, std::invoke_result_t<Build&>>
[[nodiscard]] inline Report run_in_home(::fixy::TextView name, Build build, Step step) {
    auto home = build_row_home(static_cast<Build&&>(build), static_cast<Step&&>(step));
    return run(name, *home);
}

// The report of samples that a bench took with a loop of its own, each in ns
// of one operation, as the mean of batch operations.  Such a loop is one that
// several threads run together, such as the episodes of a barrier, so the
// harness cannot run it.  The report holds no steal, no pause and no window of
// that loop.  loop bench then judges the steal of the whole run, and steal on
// a core of the claim refuses each such report.  A row whose body the harness
// can call uses run() and not this.  Complexity: one sort of the samples.
[[nodiscard]] inline Report report_of_samples(RunName const& name, ::fixy::ElementCount batch,
                                              ::fixy::HeapArray<double>& samples) noexcept {
    Report report{};
    report.name = name;
    report.batch = batch.raw();
    for (double const sample : samples) {
        report.wall_ns += sample * static_cast<double>(report.batch);
    }
    report.pct = Percentiles::compute(samples);
    return report;
}

// The report of one operation, from the report of a body that does operations
// of them in each call.  Each time of the report goes over that count, and the
// batch goes times the count.  A report holds its times in more than one
// place, and each has its reader: loop bench reads the percentiles of the
// clean windows when the windows judged the report and those of all samples
// when they did not, compare() reads the samples, and the cycle floor reads
// p50_cycles.  So a bench calls this, and it does not divide one field.  The
// cv, the drift and the spread are ratios, and the lost times are times of the
// loop, so they stay.  Complexity: linear in the samples.
[[nodiscard]] inline Report per_operation(Report body, ::fixy::ElementCount operations) noexcept {
    CRUCIBLE_PRE(operations.raw() > 0);
    double const count = static_cast<double>(operations.raw());
    auto const divide = [count](Percentiles& pct) noexcept {
        pct.p50 /= count;
        pct.p75 /= count;
        pct.p90 /= count;
        pct.p95 /= count;
        pct.p99 /= count;
        pct.p99_9 /= count;
        pct.p99_99 /= count;
        pct.min /= count;
        pct.max /= count;
        pct.mean /= count;
        pct.stddev /= count;
    };
    divide(body.pct);
    divide(body.clean_pct);
    body.windows.median /= count;
    body.cycles_per_op /= count;
    body.p50_cycles /= count;
    body.batch *= operations.raw();
    if (body.samples.size() > 0) {
        body.samples = ::fixy::mint_heap_array_with<double>(
            ::foundation::effects::testing::test().alloc,
            ::fixy::HeapCount<double>::expect_fits(body.samples.size(), "the samples of a report fit a layout"),
            [&body, count](std::size_t index) noexcept {
                return *body.samples.view().get(index).expect("the index is below the samples") / count;
            });
    }
    return body;
}

// State of a row
//   run_with(name, state, body) times body(state) as run(name, body) times
//   body().  The harness holds the state by value for the whole row, the
//   body takes it as an lvalue in each call, and the call gives the state
//   back beside the Report in one Record.  So a row whose state is linear,
//   such as the Seat of a session, needs no lambda that captures the state by
//   reference: the row takes the state back and ends it at its own door.  The
//   result of the body holds no borrow, so no reference to the state leaves
//   a call.  measure_with(run, state, body) is the same for a Run that a row
//   sets up itself.
template <typename State, typename Body>
struct StateBody {
    State state;
    Body body;

    StateBody(State&& row_state, Body&& row_body) noexcept
        : state(static_cast<State&&>(row_state)), body(static_cast<Body&&>(row_body)) {}

    [[gnu::always_inline]] void operator()() noexcept(noexcept(body(state))) { body(state); }

    // The state, out of a body that the row gives up.
    [[nodiscard]] State take_state() && noexcept { return static_cast<State&&>(state); }
};

// A body of a row with a state: a call on the state as an lvalue, whose
// result holds no borrow.
template <typename Body, typename State>
concept StateRowBody = !std::is_reference_v<State> && std::is_invocable_v<Body&, State&>
                    && ::foundation::core::HoldsNoBorrow<std::invoke_result_t<Body&, State&>>;

template <typename State, typename Body>
    requires StateRowBody<Body, State>
[[nodiscard]] inline ::fixy::Record<Report, State> measure_with(Run const& run, State state, Body body) {
    StateBody<State, Body> held{static_cast<State&&>(state), static_cast<Body&&>(body)};
    Report report = run.measure(held);
    return {static_cast<Report&&>(report), static_cast<StateBody<State, Body>&&>(held).take_state()};
}

template <typename State, typename Body>
    requires StateRowBody<Body, State>
[[nodiscard]] inline ::fixy::Record<Report, State> run_with(::fixy::TextView name, State state, Body body) {
    Run r{name};
    for (::fixy::CpuIndex const cpu : env_core())
        (void)r.core(cpu);
    return measure_with(r, static_cast<State&&>(state), static_cast<Body&&>(body));
}

// Writes the text line of each report to standard output, in order.  A bench
// holds its reports in an owner of the base and passes its view().  Each emit
// function is noipa, so its report() calls stay out of a caller that measures
// more rows after it (the print doors of print()).
[[gnu::noipa]] inline void emit_reports_text(::fixy::View<const Report> reports) noexcept {
    for (Report const& report : reports)
        report.print_text();
}

// Writes the one-line summary of each Compare to standard output, in the
// order of the view.
[[gnu::noipa]] inline void emit_compares(::fixy::View<const Compare> compares) noexcept {
    for (Compare const& compare : compares)
        compare.print_text();
}

// Writes the line "=== json ===" and the JSON array of the reports to
// standard output when tail is On, and nothing when it is Off.  The reader of
// utils/assay/readers/bench.py reads the text after the last such line, so a
// bench calls this last.  A bench that prints more between the text and the
// JSON, such as a bench::compare block, calls emit_reports_text, then its
// prints, then this.  Each report holds the pages of the process at this moment
// by their memory node, so memory that a row gave back is not in the count.
[[gnu::noipa]] inline void emit_reports_json(::fixy::View<const Report> reports, JsonTail tail) noexcept {
    using ::fixy::Sink;
    if (tail == JsonTail::Off) return;
    ::fixy::Option<detail::NodePages> const pages = detail::read_node_pages();
    ::fixy::report(Sink::Out, "\n=== json ===\n[\n");
    std::size_t written = 0;
    for (Report const& report : reports) {
        ++written;
        ::fixy::report(Sink::Out, "  ");
        report.print_json(pages);
        ::fixy::report(Sink::Out, "{}\n", written < reports.size() ? ::fixy::TextView{","} : ::fixy::TextView{});
    }
    ::fixy::report(Sink::Out, "]\n");
}

// The usual end of main: the text of the reports, then their JSON tail.
[[gnu::noipa]] inline void emit_reports(::fixy::View<const Report> reports, JsonTail tail) noexcept {
    emit_reports_text(reports);
    emit_reports_json(reports, tail);
}

// Puts a report after the last report of the list of a bench.  The bench
// states the capacity of its list, so a push into a full list ends the
// process.
template <std::size_t Capacity>
void add_report(::fixy::FixedList<Report, Capacity>& reports, Report report) noexcept {
    static_cast<void>(
        reports.append(std::move(report)).expect("the list of the reports of a bench has room for each row"));
}

// ── Setup checks ───────────────────────────────────────────────────
//
// Each preset that builds the benches (bench, pgo-generate and pgo)
// defines NDEBUG, so assert checks nothing in a bench.
// CRUCIBLE_BENCH_CHECK checks in each build.  A failed check ends the
// process through fatal() of the Report family, which writes the file, the
// line and the condition to stderr, with the site of the check.  fatal() is
// a cold call that is not inline, so the check leaves one branch in the code.
//
// Put each check outside the timed body.  The body can count the results
// that are not the expected ones, and a check after the measurement reads
// the count.

}  // namespace bench

#define CRUCIBLE_BENCH_CHECK(cond)                                                                              \
    do {                                                                                                        \
        if (!(cond)) [[unlikely]]                                                                               \
            ::fixy::fatal("{}:{}: bench check failed: {}", ::fixy::TextView{__FILE__}, std::uint32_t{__LINE__}, \
                          ::fixy::TextView{#cond});                                                             \
    } while (0)
