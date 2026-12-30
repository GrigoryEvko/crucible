#include <crucible/perf/SenseHub.h>
#include <crucible/perf/SenseHubStart.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include "door_keys.h"
#include "perf_capabilities.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>
#include <foundation/os/PageSource.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
namespace {

// The switches of the loading thread, the one thread that the load puts in
// our_tids of the hub.  The hub counts them in SCHED_CTX_VOL and
// SCHED_CTX_INVOL.  The kernel counts the same switches of the thread in
// nvcsw and nivcsw by the same rule: a switch in the preempt mode of
// __schedule, or a switch of a thread that stays runnable, is involuntary,
// and each other switch is voluntary.  The status file of the thread in
// procfs gives the two counts of the kernel, so they are the oracle of the
// hub.
struct SwitchCounts {
    std::uint64_t voluntary = 0;
    std::uint64_t involuntary = 0;
};

// One read of the kernel counts between two reads of the hub.  Each switch of
// the thread falls between two of its own instructions, so it is before or
// after each read.  Over a window from one such read to a later one, the hub
// counts no more switches of a class between the inner reads than the kernel
// counts, and no fewer between the outer reads.  These bounds hold on any
// load of the host.
struct BracketedRead {
    SwitchCounts hub_before{};
    SwitchCounts kernel{};
    SwitchCounts hub_after{};
};

// The involuntary switches that the kernel counts in a busy phase before the
// phase ends.
inline constexpr std::uint64_t kPreemptions = 16;

// The loads of one round of the user phase: work in user mode with no system
// call.  A round takes some tenths of a millisecond in Release and some
// milliseconds in Debug.
inline constexpr std::uint32_t kSpinLoads = std::uint32_t{1} << 18;

// The CPU time of the loading thread between two reads of the counts of the
// kernel, and the bound of the CPU time of one busy phase.  A thread that
// shares its CPU with a busy thread loses the CPU at the end of each slice of
// some milliseconds, so a span holds several slices, and a phase ends far
// below its bound.  The read of the counts opens the status file.  The
// launcher of a test (assay.loop.tracer) stops each open of the test until it
// answers, so the thread sleeps there, and the busy thread takes the CPU.  A
// thread that slept starts a new slice, so a read after each round of some
// tenths of a millisecond left the thread with no preemption.  A span far
// above one slice keeps the preemptions between two reads.  The phase reads
// the CPU clock of the thread after each round, which stops at no tracer.
inline constexpr std::uint64_t kSpanNs = std::uint64_t{20} * 1000 * 1000;
inline constexpr std::uint64_t kMaxPhaseNs = std::uint64_t{4} * 1000 * 1000 * 1000;

// The bytes that one round of the kernel phase faults in with
// MADV_POPULATE_WRITE and then gives back: 8192 pages of 4 KiB, which keep
// the thread in kernel mode for some milliseconds.
inline constexpr std::size_t kPopulateBytes = std::size_t{32} << 20;

// The sleeps of the sleep phase, each of 1 ms.
inline constexpr std::uint64_t kSleeps = 64;
inline constexpr std::uint64_t kSleepNs = 1000000;

// The busy thread reads this cell, and the loading thread sets it after the
// busy phases.
constinit ::foundation::core::Atomic<bool> may_competitor_stop{false};

// The two counts of the hub.
[[nodiscard]] SwitchCounts read_hub_switches(crucible::perf::SenseHub const& hub) noexcept {
    crucible::perf::Snapshot const snapshot = hub.read(::foundation::effects::testing::test().nondet);
    return SwitchCounts{.voluntary = snapshot[crucible::perf::SCHED_CTX_VOL],
                        .involuntary = snapshot[crucible::perf::SCHED_CTX_INVOL]};
}

// The decimal number after key on its line of the status text, or none when
// no line starts with key or the rest of the line is no number.
[[nodiscard]] ::fixy::Option<std::uint64_t> read_count_of_line(::fixy::TextView status, ::fixy::TextView key) noexcept {
    return crucible::test::perf_capabilities_detail::value_of_line(status, key)
        .match(
            [](::fixy::TextView digits) noexcept {
                return ::fixy::parse<std::uint64_t>(digits).match(
                    [](std::uint64_t value) noexcept -> ::fixy::Option<std::uint64_t> { return ::fixy::some(value); },
                    [](::fixy::ParseError) noexcept -> ::fixy::Option<std::uint64_t> { return ::fixy::none; });
            },
            [] noexcept -> ::fixy::Option<std::uint64_t> { return ::fixy::none; });
}

// The two counts of the kernel for the calling thread, or none when its
// status file cannot be read.  Complexity: one read of the file and one pass
// over each of two lines.
[[nodiscard]] ::fixy::Option<SwitchCounts> read_kernel_switches() noexcept {
    ::foundation::effects::Test const test = ::foundation::effects::testing::test();
    ::fixy::FixedText<8192> status{};
    if (::foundation::os::read_file(test.io, test.block, "/proc/thread-self/status", status).is_err()) {
        return ::fixy::none;
    }
    ::fixy::Option<std::uint64_t> voluntary = read_count_of_line(status.view(), "voluntary_ctxt_switches:\t");
    ::fixy::Option<std::uint64_t> involuntary = read_count_of_line(status.view(), "nonvoluntary_ctxt_switches:\t");
    if (voluntary.is_none() || involuntary.is_none()) return ::fixy::none;
    return ::fixy::some(
        SwitchCounts{.voluntary = std::move(voluntary).value_or(0), .involuntary = std::move(involuntary).value_or(0)});
}

// The kernel counts between two reads of the hub, or none when the status
// file cannot be read.
[[nodiscard]] ::fixy::Option<BracketedRead> read_bracketed(crucible::perf::SenseHub const& hub) noexcept {
    SwitchCounts const before = read_hub_switches(hub);
    ::fixy::Option<SwitchCounts> kernel = read_kernel_switches();
    SwitchCounts const after = read_hub_switches(hub);
    if (kernel.is_none()) return ::fixy::none;
    return ::fixy::some(
        BracketedRead{.hub_before = before, .kernel = std::move(kernel).value_or(SwitchCounts{}), .hub_after = after});
}

// Reports the failure of a step of the test, and gives the verdict 1.
[[nodiscard]] int report_failure(::fixy::TextView what) noexcept {
    ::fixy::report(::fixy::Sink::Err, "perf::SenseHub: {}\n", what);
    return 1;
}

// Reports a status file that cannot be read, and gives the verdict 1.
[[nodiscard]] int report_unread_status(::fixy::TextView phase) noexcept {
    ::fixy::report(::fixy::Sink::Err, "perf::SenseHub {}: /proc/thread-self/status gave no switch counts\n", phase);
    return 1;
}

// True when the kernel count of one class of switch lies between the inner and
// the outer count of the hub over a window.  Otherwise reports the counts.
[[nodiscard]] bool does_class_agree(::fixy::TextView phase, ::fixy::TextView kind, std::uint64_t hub_inner,
                                    std::uint64_t kernel, std::uint64_t hub_outer) noexcept {
    if (hub_inner <= kernel && kernel <= hub_outer) return true;
    ::fixy::report(::fixy::Sink::Err,
                   "perf::SenseHub {}: the hub counted from {} to {} {} switches of the loading thread, and the "
                   "kernel counted {}\n",
                   phase, hub_inner, hub_outer, kind, kernel);
    return false;
}

// True when both counts of the hub agree with the kernel over the window from
// start to end.  Prints the counts of the window.
[[nodiscard]] bool does_window_agree(::fixy::TextView phase, BracketedRead const& start,
                                     BracketedRead const& end) noexcept {
    SwitchCounts const kernel{.voluntary = end.kernel.voluntary - start.kernel.voluntary,
                              .involuntary = end.kernel.involuntary - start.kernel.involuntary};
    SwitchCounts const inner{.voluntary = end.hub_before.voluntary - start.hub_after.voluntary,
                             .involuntary = end.hub_before.involuntary - start.hub_after.involuntary};
    SwitchCounts const outer{.voluntary = end.hub_after.voluntary - start.hub_before.voluntary,
                             .involuntary = end.hub_after.involuntary - start.hub_before.involuntary};
    ::fixy::report(::fixy::Sink::Out,
                   "perf::SenseHub {}: the kernel counted {} voluntary and {} involuntary switches, and the hub {} "
                   "and {}\n",
                   phase, kernel.voluntary, kernel.involuntary, inner.voluntary, inner.involuntary);
    bool const does_voluntary_agree =
        does_class_agree(phase, "voluntary", inner.voluntary, kernel.voluntary, outer.voluntary);
    bool const does_involuntary_agree =
        does_class_agree(phase, "involuntary", inner.involuntary, kernel.involuntary, outer.involuntary);
    return does_voluntary_agree && does_involuntary_agree;
}

// Runs rounds until the kernel counts kPreemptions involuntary switches of
// the calling thread, or until the thread used kMaxPhaseNs of CPU time.  The
// phase reads the counts of the kernel after the first round past each span
// of kSpanNs.  A round gives false when its work failed, and it reports the
// failure.  Gives 0 when the hub agrees with the kernel over the rounds, and
// 1 otherwise.
template <class Round>
[[nodiscard]] int run_busy_phase(crucible::perf::SenseHub const& hub, ::fixy::TextView phase,
                                 Round const& run_round) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(kTest);
    auto const read_cpu_ns = [&clock]() noexcept {
        return clock.read(::foundation::effects::testing::test().nondet)
            .expect("the read of the CPU time of the loading thread")
            .peek();
    };
    CRUCIBLE_LET_ELSE(start, read_bracketed(hub), report_unread_status(phase));
    std::uint64_t const first_ns = read_cpu_ns();
    std::uint64_t next_read_ns = first_ns + kSpanNs;
    std::uint64_t used_ns = 0;
    SwitchCounts seen = start.kernel;
    while (seen.involuntary - start.kernel.involuntary < kPreemptions && used_ns < kMaxPhaseNs) {
        if (!run_round()) return 1;
        std::uint64_t const now_ns = read_cpu_ns();
        used_ns = now_ns - first_ns;
        if (now_ns < next_read_ns && used_ns < kMaxPhaseNs) continue;
        CRUCIBLE_LET_ELSE(now, read_kernel_switches(), report_unread_status(phase));
        seen = now;
        next_read_ns = now_ns + kSpanNs;
    }
    CRUCIBLE_LET_ELSE(end, read_bracketed(hub), report_unread_status(phase));
    std::uint64_t const preemptions = seen.involuntary - start.kernel.involuntary;
    if (preemptions < kPreemptions) {
        ::fixy::report(::fixy::Sink::Err,
                       "perf::SenseHub {}: the kernel counted {} involuntary and {} voluntary switches of the loading "
                       "thread in {} ms of its CPU time beside a busy thread on its CPU, fewer than {} involuntary\n",
                       phase, preemptions, seen.voluntary - start.kernel.voluntary, used_ns / 1000000, kPreemptions);
        return 1;
    }
    return does_window_agree(phase, start, end) ? 0 : 1;
}

// The user phase: the thread loads one cell in user mode, and makes no system
// call apart from the read of its CPU clock after each round and the read of
// its status after each span.  A tick that ends its slice in the loads takes
// it off the CPU on the return to user mode, with the state 0.
[[nodiscard]] int run_user_phase(crucible::perf::SenseHub const& hub) noexcept {
    return run_busy_phase(hub, "user phase", []() noexcept {
        for (std::uint32_t load = 0; load < kSpinLoads; ++load) {
            static_cast<void>(may_competitor_stop.load_acquire());
        }
        return true;
    });
}

// The kernel phase: each round faults in kPopulateBytes with
// MADV_POPULATE_WRITE and gives the pages back with MADV_DONTNEED, so the
// thread spends nearly all of its time in kernel mode.  A tick that ends its
// slice there marks it, and the next tick preempts it in kernel mode, with
// the state 0x100.  A kernel below 5.14 does not know the advice, and the
// phase then prints one skip line.
[[nodiscard]] int run_kernel_phase(crucible::perf::SenseHub const& hub) noexcept {
    CRUCIBLE_LET_ELSE(reservation,
                      ::foundation::os::reserve_read_write(::foundation::core::ByteCount{kPopulateBytes},
                                                           ::foundation::os::ReserveAlignment::page),
                      report_failure("the kernel phase could not reserve its 32 MiB"));
    CRUCIBLE_LET_ELSE(range, reservation.commit(reservation.whole()),
                      report_failure("the kernel phase could not commit its 32 MiB"));
    CRUCIBLE_LET_ELSE(first_kind, reservation.populate_by_kernel(range),
                      report_failure("the first MADV_POPULATE_WRITE of the kernel phase failed"));
    if (first_kind != ::foundation::os::PopulateKind::kernel) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] perf::SenseHub kernel phase: the kernel does not know "
                                          "MADV_POPULATE_WRITE\n");
        return 0;
    }
    return run_busy_phase(hub, "kernel phase", [&reservation, &range]() noexcept {
        bool const is_populated = reservation.populate_by_kernel(range).is_ok();
        bool const is_given_back = reservation.decommit(range, ::foundation::os::PurgeKind::dont_need).is_ok();
        if (!is_populated || !is_given_back) {
            ::fixy::report(::fixy::Sink::Err, "perf::SenseHub kernel phase: a populate or a decommit failed\n");
        }
        return is_populated && is_given_back;
    });
}

// The two busy phases.  The calling thread and a busy thread both hold the
// CPU of the calling thread, so the scheduler preempts the calling thread at
// the end of each of its slices.  The pin of the calling thread ends before
// the return.
[[nodiscard]] int run_busy_phases(crucible::perf::SenseHub const& hub) noexcept {
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    CRUCIBLE_LET_ELSE(cpu, ::fixy::sched::read_current_cpu(kTest),
                      report_failure("the kernel gave no current CPU of the loading thread"));
    CRUCIBLE_LET_ELSE(mask, ::foundation::algebra::lattices::mask_of_cpu(cpu),
                      report_failure("the current CPU of the loading thread has no affinity mask"));
    CRUCIBLE_LET_ELSE(
        prior,
        (::fixy::sched::apply_affinity_to_cpu(
             background, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
             crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>, cpu)
             .or_else([cpu](::foundation::os::Errno error) noexcept {
                 ::fixy::report(::fixy::Sink::Err, "perf::SenseHub: the pin to CPU {} failed with the errno {}\n",
                                cpu.raw(), ::foundation::os::error_number(error));
                 return ::fixy::Result<::fixy::sched::PriorAffinity, ::foundation::os::Errno>{::fixy::err(error)};
             })),
        1);

    may_competitor_stop.store_release(false);
    auto started =
        ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{.affinity = mask}, []() noexcept {
            while (!may_competitor_stop.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        });
    if (started.is_err()) {
        ::fixy::report(::fixy::Sink::Err, "perf::SenseHub: the start of the busy thread failed with the errno {}\n",
                       ::foundation::os::error_number_of(started));
        static_cast<void>(std::move(prior).restore());
        return 1;
    }
    ::fixy::thread::OwnedThread competitor = std::move(started).expect("the test above found the busy thread");

    // Each phase runs, so a failure reports each phase that it reaches.
    int const user_verdict = run_user_phase(hub);
    int const kernel_verdict = run_kernel_phase(hub);

    may_competitor_stop.store_release(true);
    std::move(competitor).join();
    if (std::move(prior).restore().is_err()) {
        return report_failure("the restore of the affinity mask of the loading thread failed");
    }
    return user_verdict != 0 || kernel_verdict != 0 ? 1 : 0;
}

// The sleep phase: each sleep of the thread is a voluntary switch.  A sleep
// makes no switch only when a preemption longer than the sleep falls between
// the arm of its timer and its block, so a rise of half the sleeps is a bound
// that holds on any load.
[[nodiscard]] int run_sleep_phase(crucible::perf::SenseHub const& hub) noexcept {
    ::fixy::TestRunnerCtx const sleep_ctx{::foundation::effects::testing::test()};
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kSleepNs>(sleep_ctx);
    CRUCIBLE_LET_ELSE(start, read_bracketed(hub), report_unread_status("sleep phase"));
    for (std::uint64_t sleep = 0; sleep < kSleeps; ++sleep) {
        if (sleeper.sleep_for(kSleepNs).is_err()) {
            ::fixy::report(::fixy::Sink::Err, "perf::SenseHub sleep phase: a sleep of the test failed\n");
            return 1;
        }
    }
    CRUCIBLE_LET_ELSE(end, read_bracketed(hub), report_unread_status("sleep phase"));
    std::uint64_t const slept_switches = end.hub_before.voluntary - start.hub_after.voluntary;
    if (slept_switches < kSleeps / 2) {
        ::fixy::report(::fixy::Sink::Err,
                       "perf::SenseHub sleep phase: the hub counted {} voluntary switches over {} sleeps\n",
                       slept_switches, kSleeps);
        return 1;
    }
    return does_window_agree("sleep phase", start, end) ? 0 : 1;
}

// The verdict of the three phases: 0 when the hub counts each switch of the
// loading thread in the class that the kernel gives it, and 1 otherwise.
[[nodiscard]] int check_switch_counts(crucible::perf::SenseHub const& hub) noexcept {
    int const busy_verdict = run_busy_phases(hub);
    int const sleep_verdict = run_sleep_phase(hub);
    return busy_verdict != 0 || sleep_verdict != 0 ? 1 : 0;
}

}  // namespace
#endif

namespace {

// These ordinals must match the enum the BPF program compiles against.
// Drift between the two sides silently mis-decodes every counter.

static_assert(crucible::perf::NET_TCP_ESTABLISHED == 0, "Idx 0 anchors the Network State cache line; cannot move");
static_assert(crucible::perf::SCHED_CTX_INVOL == 21, "SCHED_CTX_INVOL is the canonical 'preempt' counter — bench "
                                                     "harness reads slot 21 by name; ABI-stable");
static_assert(crucible::perf::FUTEX_WAIT_NS == 26, "FUTEX_WAIT_NS is read by the scheduler wiring; ABI-stable");
static_assert(crucible::perf::NUM_COUNTERS == 96, "Snapshot is committed at 96 u64 = 768 B = 12 cache lines; "
                                                  "growing this number breaks the mmap wire contract with the "
                                                  "BPF_F_MMAPABLE array map");

// The header asserts this too.  Repeating it means a break in the wire
// contract fails the test loudly.
static_assert(sizeof(crucible::perf::Snapshot) == crucible::perf::NUM_COUNTERS * sizeof(uint64_t));

static_assert(std::is_trivially_copyable_v<crucible::perf::Snapshot>,
              "Snapshot must memcpy cleanly so the bench harness can stash "
              "pre/post deltas into POD slots without a real copy ctor");

static_assert(!std::is_copy_constructible_v<crucible::perf::SenseHub>,
              "SenseHub owns a unique BPF object + mmap; copying would "
              "double-close — the deleted copy ctor is load-bearing");

static_assert(std::is_move_constructible_v<crucible::perf::SenseHub>,
              "SenseHub must be movable so the process-wide singleton can "
              "be constructed-then-emplaced into std::optional");

// The hub holds two opaque pointers and nothing else: the one to its state,
// and the one to the thread that still closes a refused form.
// Everything it owns lives behind them, off its own footprint.
// A field added without the no-unique-address attribute would inflate
// it, and every consumer holding one in static storage would quietly pay
// the cache footprint.
struct DummyState {};
static_assert(sizeof(crucible::perf::SenseHub) == 2 * sizeof(::fixy::Option<::fixy::Box<DummyState>>),
              "SenseHub must equal the size of two Options of a Box.  A larger size means that a "
              "field was added");

}  // namespace

int main() {
    // Two empty snapshots subtract to zero in every slot, with no
    // underflow and no garbage.
    crucible::perf::Snapshot before{};
    crucible::perf::Snapshot after{};
    auto identity_delta = after - before;
    for (::fixy::Index<crucible::perf::NUM_COUNTERS> const i : ::fixy::IndexRange<crucible::perf::NUM_COUNTERS>{}) {
        if (identity_delta.counters.at(i) != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::Snapshot::operator- — empty-empty delta non-zero "
                           "at slot {}\n",
                           i.raw());
            return 1;
        }
    }

    // A level has no growth, so the difference keeps its newer value, also
    // when the level fell or rose between the two reads.
    crucible::perf::Snapshot older{};
    crucible::perf::Snapshot newer{};
    older.counters.set(::fixy::index<crucible::perf::FD_CURRENT>(), 1024);
    newer.counters.set(::fixy::index<crucible::perf::FD_CURRENT>(), 7);  // closed FDs
    older.counters.set(::fixy::index<crucible::perf::RSS_ANON_BYTES>(), 4096);
    newer.counters.set(::fixy::index<crucible::perf::RSS_ANON_BYTES>(), 12288);
    auto level_delta = newer - older;
    if (level_delta[crucible::perf::FD_CURRENT] != 7u || level_delta[crucible::perf::RSS_ANON_BYTES] != 12288u) {
        ::fixy::report(::fixy::Sink::Err,
                       "perf::Snapshot::operator- — a level is not its newer "
                       "value: got {} (want 7) and {} (want 12288)\n",
                       level_delta[crucible::perf::FD_CURRENT], level_delta[crucible::perf::RSS_ANON_BYTES]);
        return 1;
    }

    // Most counters only rise, being kernel-side fetch-and-add, so the
    // subtraction must give back the exact difference without
    // saturating.  A refactor that swapped the operands or saturated in
    // both directions breaks here.
    crucible::perf::Snapshot run_pre{};
    crucible::perf::Snapshot run_post{};
    run_pre.counters.set(::fixy::index<crucible::perf::SCHED_CTX_INVOL>(), 1000);
    run_post.counters.set(::fixy::index<crucible::perf::SCHED_CTX_INVOL>(), 1042);
    run_pre.counters.set(::fixy::index<crucible::perf::NET_TX_BYTES>(), 8000000);
    run_post.counters.set(::fixy::index<crucible::perf::NET_TX_BYTES>(), 8000064);
    auto run_delta = run_post - run_pre;
    if (run_delta[crucible::perf::SCHED_CTX_INVOL] != 42u || run_delta[crucible::perf::NET_TX_BYTES] != 64u) {
        ::fixy::report(::fixy::Sink::Err,
                       "perf::Snapshot::operator- — monotonic forward delta wrong: "
                       "SCHED_CTX_INVOL got {} (want 42), NET_TX_BYTES got {} "
                       "(want 64)\n",
                       run_delta[crucible::perf::SCHED_CTX_INVOL], run_delta[crucible::perf::NET_TX_BYTES]);
        return 1;
    }

    // Without BPF support the loader symbol is genuinely absent, and
    // even an unreached call would fail to link, so the whole block is
    // compiled out.
    //
    // Whether the load succeeds depends on the process capabilities and
    // on the kernel's tracepoints, so only the link and the return type
    // are asserted.  The load takes kQuietLoad, because a failed load is
    // the common case in a restricted sandbox and its diagnostic would be
    // misleading here.
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    // The loader takes the startup load context, and main is a startup
    // frame.  The call site is also the check that the gated signature
    // compiles from an ordinary startup frame.  The probe of each
    // tracepoint reads beneath the sys root of a set of the host roots.
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    ::fixy::Option<crucible::perf::SenseHub> loaded =
        crucible::perf::load_sense_hub(startup, roots.ref(), crucible::perf::kQuietLoad);
    static_assert(std::is_same_v<decltype(loaded), ::fixy::Option<crucible::perf::SenseHub>>);
    // A start loads its programs on the caller, so it tells a refusal at once, and it has the
    // answer of a load.
    bool const has_started = crucible::perf::start_sense_hub(startup, roots.ref(), crucible::perf::kQuietLoad)
                                 .match(
                                     [](crucible::perf::StartingSenseHub starting) noexcept {
                                         std::move(starting).end().wait();
                                         return true;
                                     },
                                     []() noexcept { return false; });
    if (has_started != loaded.is_some()) {
        ::fixy::report(::fixy::Sink::Err, "perf::start_sense_hub() and perf::load_sense_hub() have two answers\n");
        return 1;
    }
    // A process with the BPF capabilities must load.  A process without them
    // skips.  A populated hub also carries counters that must agree with
    // each other.
    if (loaded.is_none()) return crucible::test::verdict_of_no_load("perf::load_sense_hub()");
    {
        crucible::perf::SenseHub hub = std::move(loaded).expect("the test above found the hub");
        // Both counters come back refined against an upper bound that
        // the implementation enforces at construction.  Pinning the
        // wrapper type first catches a later relaxation of that bound.
        const auto attached_refined = hub.attached_programs();
        const auto failures_refined = hub.attach_failures();
        static_assert(
            std::is_same_v<decltype(attached_refined), const ::fixy::Refined<::fixy::bounded_above<64>, std::size_t>>);
        static_assert(
            std::is_same_v<decltype(failures_refined), const ::fixy::Refined<::fixy::bounded_above<64>, std::size_t>>);
        const std::size_t attached = attached_refined.value();
        const std::size_t failures = failures_refined.value();
        // A hub with no programs at all is rejected by the loader, so a
        // populated one cannot report zero of both.
        if (attached == 0 && failures == 0) {
            ::fixy::report(::fixy::Sink::Err, "perf::load_sense_hub() returned populated hub with "
                                              "zero programs — should have been none\n");
            return 1;
        }
        // The refinement enforces this at construction under enforced
        // contracts.  Checking it again here catches a bound that is
        // relaxed without the consumer being updated.
        if (attached > 64 || failures > 64) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SenseHub: counter exceeded inplace_vector cap "
                           "(attached={} failures={})\n",
                           attached, failures);
            return 1;
        }
        // A successful load leaves the mapping live, so the view
        // borrows each word that all CPUs share.
        const auto view = hub.shared_words_view(::foundation::effects::testing::test().nondet);
        static_assert(
            std::is_same_v<
                decltype(view),
                const ::fixy::Option<::fixy::mmap::SharedView<std::uint64_t const, crucible::perf::NUM_COUNTERS>>>);
        // The words span exactly the whole counter array, and the type holds
        // the count.  A wrongly sized map would have been rejected by the
        // verifier.
        static_assert(::fixy::mmap::SharedView<std::uint64_t const, crucible::perf::NUM_COUNTERS>::extent
                      == crucible::perf::NUM_COUNTERS);
        if (view.is_none()) {
            ::fixy::report(::fixy::Sink::Err, "perf::SenseHub::shared_words_view() — the words should be "
                                              "present when the load gave a hub\n");
            return 1;
        }

        // The hub classes each switch of the loading thread as the kernel
        // does: a preemption in user mode, a preemption in kernel mode and a
        // sleep.
        if (int const verdict = check_switch_counts(hub); verdict != 0) return verdict;

        // Every public accessor returns a documented empty value when
        // the state pointer is null, which makes a moved-from hub safe
        // to query.  That matters because client code can outlive the
        // Option that held the hub.  This block drives the null branch
        // of each accessor, so a move that breaks the guard fails here
        // rather than dereferencing null in production.
        crucible::perf::SenseHub moved_into = std::move(hub);
        // The source now holds the moved-from state.
        const auto zeroed_snapshot = hub.read(::foundation::effects::testing::test().nondet);
        const auto empty_view = hub.shared_words_view(::foundation::effects::testing::test().nondet);
        const auto empty_row = hub.row_words_view(::fixy::index<0>(), ::foundation::effects::testing::test().nondet);
        const auto zeroed_counter =
            hub.read_counter(crucible::perf::IO_READ_OPS, ::foundation::effects::testing::test().nondet);
        const auto attached_after = hub.attached_programs();
        const auto failures_after = hub.attach_failures();
        const bool has_window = hub.begin_window(kTest).is_ok()
                             || hub.end_window(kTest, crucible::perf::HubWindowStart{}).is_ok()
                             || hub.system_call_form().is_some();
        if (has_window) return report_failure("a moved-from hub gave a window or a form");

        for (::fixy::Index<crucible::perf::NUM_COUNTERS> const i : ::fixy::IndexRange<crucible::perf::NUM_COUNTERS>{}) {
            if (zeroed_snapshot.counters.at(i) != 0u) {
                ::fixy::report(::fixy::Sink::Err,
                               "perf::SenseHub::read() on moved-from — slot {} "
                               "should be 0, got {}\n",
                               i.raw(), zeroed_snapshot.counters.at(i));
                return 1;
            }
        }
        if (empty_view.is_some() || empty_row.is_some() || zeroed_counter != 0) {
            ::fixy::report(::fixy::Sink::Err, "perf::SenseHub: a view or a counter of a moved-from hub — "
                                              "expected no words and zero\n");
            return 1;
        }
        if (attached_after.value() != 0u || failures_after.value() != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SenseHub::attached_programs/attach_failures "
                           "on moved-from — expected 0, got attached={} "
                           "failures={}\n",
                           attached_after.value(), failures_after.value());
            return 1;
        }
        // The symmetric witness: the recipient still holds the live
        // hub.
        if (moved_into.attached_programs().value() != attached) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SenseHub move semantics — recipient lost "
                           "attached count (was {}, now {})\n",
                           attached, moved_into.attached_programs().value());
            return 1;
        }
    }
    ::fixy::check::pass(kTest, "perf::SenseHub smoke OK\n");
    return 0;
#else
    return crucible::test::verdict_of_no_substrate("perf::load_sense_hub()");
#endif
}
