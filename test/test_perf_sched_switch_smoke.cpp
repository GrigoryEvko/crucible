#include <crucible/perf/SchedSwitch.h>

#include <cstdint>
#include <type_traits>
#include <utility>
#include "perf_capabilities.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

static_assert(sizeof(crucible::perf::TimelineSchedEvent) == 32,
              "TimelineSchedEvent must be 32 B = off_cpu_ns(8) + tid(4) + "
              "on_cpu(4) + ts_ns(8) + commit(8). Any other size means the "
              "kernel-side program writes a layout userspace does not read, "
              "producing garbage events. The size divides the 64-byte cache "
              "line, so no slot straddles two lines.");

// The wire contract is offset-sensitive, not only size-sensitive. Swapping
// off_cpu_ns and commit still yields a 32-byte struct, but a reader would
// then take a ticket from a time.
static_assert(offsetof(crucible::perf::TimelineSchedEvent, off_cpu_ns) == 0,
              "off_cpu_ns must be at offset 0 — the kernel writes it first");
static_assert(offsetof(crucible::perf::TimelineSchedEvent, tid) == 8,
              "tid must be at offset 8 — second u32 of the first u64-aligned half");
static_assert(offsetof(crucible::perf::TimelineSchedEvent, on_cpu) == 12,
              "on_cpu must be at offset 12 — packs with tid in the same u64 word");
static_assert(offsetof(crucible::perf::TimelineSchedEvent, ts_ns) == 16,
              "ts_ns must be at offset 16 — the third u64-aligned slot");
static_assert(offsetof(crucible::perf::TimelineSchedEvent, commit) == 24,
              "commit must be at offset 24. The program takes the slot through it "
              "before each other field and ends the write through it, so a reorder "
              "lets a reader take the ticket from another field");

// The events array starts at offset 64, right after the header, so slot N
// begins at byte 64 + 32*N.
static_assert(64 % sizeof(crucible::perf::TimelineSchedEvent) == 0,
              "the 64-byte cache line must divide evenly by the event size, "
              "otherwise events straddle cache-line boundaries and become "
              "torn-readable");

static_assert(sizeof(crucible::perf::TimelineHeader) == 64,
              "TimelineHeader must be exactly one cache line. The events array "
              "starts at offset 64 and the kernel-side layout pins that");

static_assert(crucible::perf::TIMELINE_MASK == 4095, "TIMELINE_MASK = TIMELINE_CAPACITY - 1 and assumes a power-of-two "
                                                     "capacity, so slot = idx & mask is one bitwise AND");

static_assert(!std::is_copy_constructible_v<crucible::perf::SchedSwitch>,
              "SchedSwitch owns a unique BPF object and mmap. Copying would "
              "double-close, so the deleted copy constructor is load-bearing");

static_assert(std::is_move_constructible_v<crucible::perf::SchedSwitch>,
              "SchedSwitch must be movable so it can be emplaced into a "
              "process-wide std::optional");

struct DummyState {};
static_assert(sizeof(crucible::perf::SchedSwitch) == sizeof(::fixy::Option<::fixy::Box<DummyState>>),
              "SchedSwitch must equal the size of an Option of a Box of its state.  A larger size "
              "means that a field was added");

}  // namespace

int main() {
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    // The probe of the tracepoint reads beneath the sys root of a set of the
    // host roots.
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    ::fixy::Option<crucible::perf::SchedSwitch> loaded =
        crucible::perf::load_sched_switch(startup, roots.ref(), crucible::perf::kQuietLoad);
    static_assert(std::is_same_v<decltype(loaded), ::fixy::Option<crucible::perf::SchedSwitch>>);
    if (loaded.is_none()) return crucible::test::verdict_of_no_load("perf::load_sched_switch()");

    {
        crucible::perf::SchedSwitch hub = std::move(loaded).expect("the test above found the hub");
        // The kernel-side program carries exactly one tracepoint, so attached
        // plus failed is in [0, 1] in practice. The type-level bound of 8 is
        // the structural cap on the backing container.
        const auto attached_refined = hub.attached_programs();
        const auto failures_refined = hub.attach_failures();
        static_assert(
            std::is_same_v<decltype(attached_refined), const ::fixy::Refined<::fixy::bounded_above<8>, std::size_t>>);
        static_assert(
            std::is_same_v<decltype(failures_refined), const ::fixy::Refined<::fixy::bounded_above<8>, std::size_t>>);
        static_assert(std::is_same_v<decltype(attached_refined), const ::fixy::MaxBounded<8, std::size_t>>);
        static_assert(std::is_same_v<decltype(failures_refined), const ::fixy::MaxBounded<8, std::size_t>>);
        const std::size_t attached = attached_refined.value();
        const std::size_t failures = failures_refined.value();
        if (attached == 0 && failures == 0) {
            ::fixy::report(::fixy::Sink::Err, "perf::load_sched_switch() returned populated hub "
                                              "with zero programs — should have been none\n");
            return 1;
        }
        if (attached > 8 || failures > 8) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch: counter exceeded inplace_vector "
                           "cap (attached={} failures={})\n",
                           attached, failures);
            return 1;
        }

        // No specific count is asserted, because the kernel need not have
        // logged a switch yet. The check is that the call links and yields
        // a u64.
        const uint64_t cs = hub.preemptions();
        static_assert(std::is_same_v<decltype(cs), const uint64_t>);

        // Each sleep of the loading thread is a voluntary switch, so the
        // count of its preemptions rises by fewer than the sleeps.  A count
        // of each switch of the process rose by one for each sleep at least.
        constexpr std::uint64_t kSleeps = 64;
        const ::fixy::TestRunnerCtx sleep_ctx{::foundation::effects::testing::test()};
        const auto sleeper = ::fixy::time::mint_bounded_sleep<1000000>(sleep_ctx);
        const uint64_t before_sleeps = hub.preemptions();
        const uint64_t before_records = hub.timeline_write_index();
        for (std::uint64_t sleep = 0; sleep < kSleeps; ++sleep) {
            if (sleeper.sleep_for(1000000).is_err()) {
                ::fixy::report(::fixy::Sink::Err, "perf::SchedSwitch: a sleep of the test failed\n");
                return 1;
            }
        }
        const uint64_t slept_preemptions = hub.preemptions() - before_sleeps;
        if (slept_preemptions >= kSleeps) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch::preemptions() counted {} switches over {} voluntary sleeps\n",
                           slept_preemptions, kSleeps);
            return 1;
        }

        // The return of the loading thread from a sleep gives a record.  A count
        // of zero means that the program does not see the ids of this thread.
        if (hub.timeline_write_index() == before_records) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch recorded no return of the loading thread over {} sleeps. "
                           "The program does not see its thread id\n",
                           kSleeps);
            return 1;
        }

        // The view spans the whole ring, not just the written prefix.
        // Readers pick out valid slots from timeline_write_index() and ts_ns.
        const auto timeline = hub.timeline_view();
        static_assert(std::is_same_v<decltype(timeline),
                                     const ::fixy::mmap::SharedView<const crucible::perf::TimelineSchedEvent>>);
        if (timeline.size() != crucible::perf::TIMELINE_CAPACITY) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch::timeline_view() — expected "
                           "TIMELINE_CAPACITY ({}) events, got {}\n",
                           crucible::perf::TIMELINE_CAPACITY, timeline.size());
            return 1;
        }
        if (timeline.size() == 0) {
            ::fixy::report(::fixy::Sink::Err, "perf::SchedSwitch::timeline_view() — view should be "
                                              "non-empty when the load gave a hub\n");
            return 1;
        }

        // The index is whatever the kernel has accumulated, so only the
        // return type is pinned.
        const uint64_t write_idx = hub.timeline_write_index();
        static_assert(std::is_same_v<decltype(write_idx), const uint64_t>);
        (void)write_idx;

        crucible::perf::SchedSwitch moved_into = std::move(hub);
        const uint64_t cs_after = hub.preemptions();
        const uint64_t write_idx_after = hub.timeline_write_index();
        const auto view_after = hub.timeline_view();
        const auto attached_after = hub.attached_programs();
        const auto failures_after = hub.attach_failures();

        if (cs_after != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch::preemptions() on moved-from "
                           "— expected 0, got {}\n",
                           cs_after);
            return 1;
        }
        if (write_idx_after != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch::timeline_write_index() on moved-from "
                           "— expected 0, got {}\n",
                           write_idx_after);
            return 1;
        }
        if (const uint64_t dropped_after = hub.timeline_dropped(); dropped_after != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch::timeline_dropped() on moved-from "
                           "— expected 0, got {}\n",
                           dropped_after);
            return 1;
        }
        if (view_after.size() != 0) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch::timeline_view() on moved-from — "
                           "expected an empty View, got size={}\n",
                           view_after.size());
            return 1;
        }
        if (attached_after.value() != 0u || failures_after.value() != 0u) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch::attached_programs/attach_failures "
                           "on moved-from — expected 0, got attached={} "
                           "failures={}\n",
                           attached_after.value(), failures_after.value());
            return 1;
        }
        if (moved_into.attached_programs().value() != attached) {
            ::fixy::report(::fixy::Sink::Err,
                           "perf::SchedSwitch move semantics — recipient lost "
                           "attached count (was {}, now {})\n",
                           attached, moved_into.attached_programs().value());
            return 1;
        }
    }
    ::fixy::check::pass(kTest, "perf::SchedSwitch smoke OK\n");
    return 0;
#else
    return crucible::test::verdict_of_no_substrate("perf::load_sched_switch()");
#endif
}
