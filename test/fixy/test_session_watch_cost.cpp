// The cost of the watch of fixy/session/Watch.h on a declared read and a
// declared write.  Under check::Off the handle keeps no record, so the
// scope that it opens for a declared call has no endpoint: the scope counts
// no trace point, and its poll only pauses or sleeps.  Under check::Enforced
// the scope is tracked, and it counts its first trace point at its first sleep.
// The check file of Watch.h holds the size of the scope, so a scope holds no
// wait-for chain to clear.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Watch.h>

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

namespace s = ::fixy::session;

struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int value = 0;
};

// What a declared call saw of the scope that the handle gave it: the count
// of its trace points at the entry and after its first sleep, and its polls
// until then.
struct Seen {
    std::uint64_t at_entry = 0;
    std::uint64_t after_polls = 0;
    std::uint32_t polls = 0;
};

// What the declared write and the declared read of one session saw.
struct SeenByCalls {
    Seen write{};
    Seen read{};
};

// Polls the scope through its spin and one sleep, and records the count of its
// trace points before and after.  A sleep stands for more pauses than a trace
// point has, so a tracked scope passes one there.
void note_scope(s::watch::wait_scope& wait, Seen& seen) noexcept {
    seen.at_entry = wait.trace_points();
    while (wait.sleeps() == 0) {
        wait.poll(kTest);
        ++seen.polls;
    }
    seen.after_polls = wait.trace_points();
}

template <typename Policy>
[[nodiscard]] SeenByCalls run_declared_calls() {
    using Echo = s::Send<int, s::Recv<int, s::End>>;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    SeenByCalls seen{};
    int echoed = 0;
    auto head = s::mint_session<Echo, Policy>(ctx, Wire{});
    auto reads = std::move(head).send(7, [&seen](Wire& wire, int&& value, s::watch::wait_scope& wait) noexcept {
        note_scope(wait, seen.write);
        wire.value = value;
    });
    auto [received, at_end] = std::move(reads).recv([&seen, &echoed](Wire& wire, s::watch::wait_scope& wait) noexcept {
        note_scope(wait, seen.read);
        echoed = wire.value;
        return wire.value;
    });
    static_cast<void>(received);
    static_cast<void>(std::move(at_end).close());
    CRUCIBLE_TEST_ASSERT(kTest, echoed == 7);
    return seen;
}

void off_counts_no_trace_point() {
    const SeenByCalls seen = run_declared_calls<s::check::Off>();
    CRUCIBLE_TEST_ASSERT(kTest, seen.write.at_entry == 0);
    CRUCIBLE_TEST_ASSERT(kTest, seen.write.after_polls == 0);
    CRUCIBLE_TEST_ASSERT(kTest, seen.read.at_entry == 0);
    CRUCIBLE_TEST_ASSERT(kTest, seen.read.after_polls == 0);
}

// The positive control: the same calls under check::Enforced count the
// first trace point, and not before it.
void enforced_counts_the_trace_point() {
    const SeenByCalls seen = run_declared_calls<s::check::Enforced>();
    CRUCIBLE_TEST_ASSERT(kTest, seen.write.at_entry == 0);
    CRUCIBLE_TEST_ASSERT(kTest, seen.read.at_entry == 0);
    CRUCIBLE_TEST_ASSERT(kTest, seen.write.after_polls >= 1);
    CRUCIBLE_TEST_ASSERT(kTest, seen.read.after_polls >= 1);
}

// A wait spins first and then sleeps, with and without the check.  Each call ends
// at its first sleep (note_scope), so a wait that only pauses never ends here.
void each_wait_sleeps_after_its_spin() {
    const SeenByCalls checked = run_declared_calls<s::check::Enforced>();
    const SeenByCalls unchecked = run_declared_calls<s::check::Off>();
    CRUCIBLE_TEST_ASSERT(kTest, checked.write.polls >= 2 && checked.read.polls >= 2);
    CRUCIBLE_TEST_ASSERT(kTest, unchecked.write.polls >= 2 && unchecked.read.polls >= 2);
}

}  // namespace

int main() {
    off_counts_no_trace_point();
    enforced_counts_the_trace_point();
    each_wait_sleeps_after_its_spin();
    ::fixy::check::pass(kTest, "test_session_watch_cost: OK\n");
    return 0;
}
