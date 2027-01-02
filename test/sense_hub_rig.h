#pragma once

// The loads and the windows of the sense hub for a test that counts events.
//
// A test loads one hub in each form that the kernel has (SystemCallForm), makes a known
// number of events inside of a window, and holds the range of the window to that number.
// The kernel can skip a run of a program while threads share a CPU, so a test compares the
// range, and not one number.

#include <crucible/perf/SenseHub.h>
#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Btf.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Effect.h>

#include "bpf_object_model.h"

#include <cstdint>
#include <utility>

namespace crucible::test {

// The context of the test, which each check of the Check family takes.
inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The startup context of a load of a facade.
[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// The most events of a process that waits for its child or for a thread.  The start and the
// wait are system calls and switches of the process itself, and the sense is right to count
// them: on Linux 7.2, 8 system calls, and 1 or 2 switches.
inline constexpr std::uint64_t kMostEventsOfAWait = 100;

// True when this kernel has the programs of the system calls in form.  Each kernel has the
// tracepoints.
[[nodiscard]] inline bool has_form(perf::detail::LoadFacts const& facts, perf::SystemCallForm form) noexcept {
    if (form == perf::SystemCallForm::tracepoints) return true;
    perf::detail::ObjectModel const model = model_of("sense_hub", perf::detail::sense_hub_bpf_object());
    return (*facts.kernel)
        .match(
            [&model, form](::fixy::btf::TargetRecords const& records) noexcept {
                return perf::detail::attaches_many_functions(model, records, form);
            },
            [](::fixy::btf::KernelRecordsError const&) noexcept { return false; });
}

// The hub of a load that asks for form, which the kernel has.  Each of its programs counts.
[[nodiscard]] inline perf::SenseHub load_hub(perf::detail::LoadFacts const& facts, perf::SystemCallForm form) noexcept {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(grant_startup(), ::fixy::fs::RootPlan{});
    perf::LoadOptions const options{.reports = perf::LoadReports::none, .system_calls = form};
    perf::SenseHub hub =
        perf::detail::load_sense_hub_against(grant_startup(), roots.ref(), facts, options).expect("the hub loads");
    CRUCIBLE_TEST_ASSERT(kTest, hub.system_call_form() == ::fixy::some(form));
    CRUCIBLE_TEST_ASSERT(kTest, hub.attach_failures().value() == 0);
    ::fixy::report(::fixy::Sink::Out, "  the hub with {} has {} programs\n",
                   ::fixy::enumerator_name_text(form).expect("each form has a name"), hub.attached_programs().value());
    return hub;
}

// The runs of the programs of group that the kernel skipped, in a window or since the load.
[[nodiscard]] inline std::uint64_t skipped_of(perf::SkippedRuns const& skipped, perf::HubGroup group) noexcept {
    return *skipped.get(std::to_underlying(group)).expect("each group has a place");
}

// The window of hub over a call of work.  The hub makes its own calls of a window outside of
// the two reads of the counters.
[[nodiscard]] inline perf::HubWindow count_over_call(perf::SenseHub const& hub,
                                                     ::fixy::CallRef<void() noexcept> const& work) noexcept {
    perf::HubWindowStart const start = hub.begin_window(kTest).expect("the window starts");
    work();
    return hub.end_window(kTest, start).expect("the window ends");
}

// The window of hub over work, a body of any type.
template <class Work>
[[nodiscard]] perf::HubWindow count_over(perf::SenseHub const& hub, Work work) noexcept {
    ::fixy::CallRef<void() noexcept> const call{work};
    return count_over_call(hub, call);
}

// The events that the test made of one counter: at least low, and at most high.
struct Made final {
    perf::Idx counter = perf::NUM_COUNTERS;
    std::uint64_t low = 0;
    std::uint64_t high = 0;
};

// Holds the range of made in window, a window of hub, to the events of the test.  The range
// of the tracepoints and of the traced functions can be wide.  The probed functions lose no
// call to a thread that shares its CPU, so their range has at most kMostEventsOfAWait more,
// for the loads and the map calls of other programs of the host.
inline void expect_made(::fixy::TextView name, perf::SenseHub const& hub, perf::HubWindow const& window,
                        Made const& made) noexcept {
    perf::CountRange const range = window.range_of(made.counter);
    ::fixy::report(::fixy::Sink::Out, "  {}: made {} to {}, range {} to {}\n", name, made.low, made.high, range.low,
                   range.high);
    CRUCIBLE_TEST_ASSERT(kTest, range.low <= made.high && range.high >= made.low);
    bool const is_probed = hub.system_call_form() == ::fixy::some(perf::SystemCallForm::probed_functions);
    CRUCIBLE_TEST_ASSERT(kTest, !is_probed || range.high - range.low <= kMostEventsOfAWait);
}

}  // namespace crucible::test
