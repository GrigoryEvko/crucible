// The event count of fixy/concurrent/EventCount.h: the entry in the count,
// the wait that a notify ends, the deadline, the gate of the wait policy, and
// no lost wake under random delays.
//
// The stress test gives each wait a deadline of 10 s.  A lost wake ends that
// wait at its deadline, and the test then fails before the timeout of the
// test preset.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Ctx.h>

#include "../foundation/philox_stream.h"
#include "../padding_bytes.h"
#include "deadline_spin.h"

#include <cstdint>
#include <type_traits>

namespace {

namespace eff = ::foundation::effects;
namespace core = ::foundation::core;
namespace cc = ::fixy::concurrent;
using cc::EventCount;
using cc::EventWait;
using cc::EventWaitEnd;
using ::fixy::futex::Deadline;

// A background context that owns Block and no Nondet.
using BlockOnlyCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

constexpr std::uint64_t kMillisecond = 1000000U;
constexpr std::uint64_t kLongDeadlineNanos = 10000U * kMillisecond;

// The policy of the stress test that parks at once, and the policy that
// spins for 2 microseconds first.
using cc::operator""_ns;
using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;
using SpinFirst = cc::SpinFor<2_us>;

[[nodiscard]] Deadline deadline_after(auto const& ctx, std::uint64_t bound_nanos) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
    return Deadline::after(clock, eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx), bound_nanos)
        .expect("the monotonic clock gives a reading");
}

[[nodiscard]] bool has_waiters(auto const& ctx, EventCount const& events) noexcept {
    return events.has_waiters(eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx));
}

// The gate: only a context that owns Block, Nondet and Alloc waits, whatever the
// time of the policy is.  So the hot path never waits here.
struct AlwaysHolds {
    [[nodiscard]] bool operator()() const noexcept { return true; }
};
static_assert(!cc::CtxFitsWaitPolicy<::fixy::HotFgCtx, SpinFirst>);
static_assert(!cc::CtxFitsWaitPolicy<::fixy::HotFgCtx, ParkAtOnce>);
static_assert(!cc::CtxFitsWaitPolicy<BlockOnlyCtx, ParkAtOnce>);
static_assert(!cc::CtxFitsWaitPolicy<::fixy::BgObserveCtx, ParkAtOnce>);
static_assert(cc::CtxFitsWaitPolicy<::fixy::BgLoadCtx, ParkAtOnce>);
static_assert(cc::CtxFitsWaitPolicy<::fixy::BgLoadCtx, SpinFirst>);
static_assert(!cc::WaitPolicy<int> && !cc::WaitPolicy<cc::SpinTime>);

// The time is a part of the type, so two times are two policies, and the unit of
// the literal does not matter.
static_assert(!std::is_same_v<SpinFirst, ParkAtOnce>);
static_assert(std::is_same_v<SpinFirst, cc::SpinFor<2000_ns>> && SpinFirst::time == 2_us);

// The entry is in the count for its scope, and it leaves at the end.
void test_the_entry_leaves_at_its_end(::fixy::BgLoadCtx const& ctx) {
    EventCount events{};
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
    {
        EventWait const entry = events.prepare_wait();
        CRUCIBLE_FATAL_INVARIANT(has_waiters(ctx, events));
    }
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
}

// A notify after the entry changes the epoch, so the wait ends at once.  A
// wait with no notify ends at its deadline.
void test_a_notify_and_a_deadline_end_the_wait(::fixy::BgLoadCtx const& ctx) {
    EventCount events{};
    {
        EventWait const entry = events.prepare_wait();
        events.notify_one(ctx);
        CRUCIBLE_FATAL_INVARIANT(entry.commit_wait(ctx, core::none) == EventWaitEnd::notified);
    }
    {
        EventWait const entry = events.prepare_wait();
        events.notify_all(ctx);
        CRUCIBLE_FATAL_INVARIANT(entry.commit_wait(ctx, core::none) == EventWaitEnd::notified);
    }
    {
        EventWait const entry = events.prepare_wait();
        auto const deadline = core::Option<Deadline>::some(deadline_after(ctx, kMillisecond));
        CRUCIBLE_FATAL_INVARIANT(entry.commit_wait(ctx, deadline) == EventWaitEnd::deadline_passed);
    }
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
    // A notify with no waiter makes no call of the kernel and changes nothing.
    events.notify_all(ctx);
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
}

// The row: each index names its own event count, so a notify of one index ends
// no wait of another one.  notify_each ends the wait of each index.
void test_each_index_of_a_row_is_its_own_count(::fixy::BgLoadCtx const& ctx) {
    using Row = cc::EventCountRow<3>;
    static_assert(Row::size() == 3 && sizeof(Row) == 3 * sizeof(EventCount));
    static_assert(!std::is_move_constructible_v<Row> && !std::is_copy_constructible_v<Row>);
    Row row{};
    Row const& const_row = row;
    constexpr core::Index<3> kFirst{core::index<0>()};
    constexpr core::Index<3> kSecond{core::index<1>()};
    constexpr core::Index<3> kThird{core::index<2>()};
    auto const soon = [&ctx]() noexcept { return core::Option<Deadline>::some(deadline_after(ctx, kMillisecond)); };
    {
        EventWait const second_wait = row.at(kSecond).prepare_wait();
        CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, const_row.at(kFirst)) && has_waiters(ctx, const_row.at(kSecond))
                                 && !has_waiters(ctx, const_row.at(kThird)));
        row.at(kFirst).notify_one(ctx);
        row.at(kThird).notify_all(ctx);
        CRUCIBLE_FATAL_INVARIANT(second_wait.commit_wait(ctx, soon()) == EventWaitEnd::deadline_passed);
        row.at(kSecond).notify_one(ctx);
        CRUCIBLE_FATAL_INVARIANT(second_wait.commit_wait(ctx, soon()) == EventWaitEnd::notified);
    }
    EventWait const first_wait = row.at(kFirst).prepare_wait();
    EventWait const second_wait = row.at(kSecond).prepare_wait();
    EventWait const third_wait = row.at(kThird).prepare_wait();
    row.notify_each(ctx);
    CRUCIBLE_FATAL_INVARIANT(first_wait.commit_wait(ctx, soon()) == EventWaitEnd::notified);
    CRUCIBLE_FATAL_INVARIANT(second_wait.commit_wait(ctx, soon()) == EventWaitEnd::notified);
    CRUCIBLE_FATAL_INVARIANT(third_wait.commit_wait(ctx, soon()) == EventWaitEnd::notified);
}

// An event count fills its line with no padding byte, so a row of 64 counts,
// one for each lane of a merge ring of 64 lanes, compiles and holds 64 lines.
// The last count of such a row is its own count, as the first one is.
void test_a_row_of_64_counts_holds_one_line_each(::fixy::BgLoadCtx const& ctx) {
    crucible::test::expect_no_padding_byte<^^cc::EventCount>(::fixy::TestRunnerCtx{eff::testing::test()});
    using Row = cc::EventCountRow<64>;
    static_assert(sizeof(EventCount) == 64 && sizeof(Row) == 64 * sizeof(EventCount));
    Row row{};
    constexpr core::Index<64> kFirst{core::index<0>()};
    constexpr core::Index<64> kLast{core::index<63>()};
    EventWait const last_wait = row.at(kLast).prepare_wait();
    CRUCIBLE_FATAL_INVARIANT(has_waiters(ctx, row.at(kLast)) && !has_waiters(ctx, row.at(kFirst)));
    row.at(kLast).notify_one(ctx);
    CRUCIBLE_FATAL_INVARIANT(last_wait.commit_wait(ctx, core::Option<Deadline>::some(deadline_after(ctx, kMillisecond)))
                             == EventWaitEnd::notified);
}

// A condition that holds ends each wait at once.
void test_a_condition_that_holds_ends_each_wait(::fixy::BgLoadCtx const& ctx) {
    EventCount events{};
    cc::wait_for<SpinFirst>(ctx, events, AlwaysHolds{});
    cc::wait_for<ParkAtOnce>(ctx, events, AlwaysHolds{});
    CRUCIBLE_FATAL_INVARIANT(cc::wait_for<ParkAtOnce>(ctx, events, AlwaysHolds{}, deadline_after(ctx, 0))
                             == EventWaitEnd::notified);
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
}

// The object that a wait lends to its condition.  Each call counts one turn.
struct Turns {
    std::uint32_t count = 0;
};

// Gives true at the second call with the same lent object.  A policy that
// parks at once calls the condition one time in its spin and one time after
// the entry of the park, so no wait parks.
struct HoldsAtTheSecondTurn {
    [[nodiscard]] bool operator()(Turns& turns) const noexcept { return ++turns.count == 2U; }
};

// A wait gives the lent object to each call of its condition, and it ends
// when the condition holds, with each policy.
void test_a_lent_object_reaches_each_call(::fixy::BgLoadCtx const& ctx) {
    EventCount events{};
    Turns parked{};
    cc::wait_for<ParkAtOnce>(ctx, events, parked, HoldsAtTheSecondTurn{});
    CRUCIBLE_FATAL_INVARIANT(parked.count == 2U);
    Turns spun_first{};
    cc::wait_for<SpinFirst>(ctx, events, spun_first, HoldsAtTheSecondTurn{});
    CRUCIBLE_FATAL_INVARIANT(spun_first.count == 2U);
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
}

// A condition that never holds ends a wait with a deadline at the deadline.
void test_a_wait_ends_at_its_deadline(::fixy::BgLoadCtx const& ctx) {
    EventCount events{};
    auto const never = []() noexcept { return false; };
    CRUCIBLE_FATAL_INVARIANT(cc::wait_for<SpinFirst>(ctx, events, never, deadline_after(ctx, kMillisecond))
                             == EventWaitEnd::deadline_passed);
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));

    // A spin that is longer than the deadline ends there.
    CRUCIBLE_FATAL_INVARIANT(
        deadline_spin::ends_at_the_deadline(ctx, [&ctx, &events, &never](Deadline const& soon) noexcept {
            CRUCIBLE_FATAL_INVARIANT(cc::wait_for<deadline_spin::LongestSpin>(ctx, events, never, soon)
                                     == EventWaitEnd::deadline_passed);
        }));
}

// No wake is lost.  A producer publishes the rounds 1 to kRounds, each after
// a random delay of the Philox stream of the seed, and it notifies after each
// store.  Some delays are long, so the consumer parks after its budget.  The
// consumer waits for each round with a deadline of 10 s.
template <class Policy>
void expect_no_lost_wake(::fixy::BgLoadCtx const& ctx, std::uint64_t seed) {
    constexpr std::uint32_t kRounds = 3000;
    EventCount events{};
    core::Atomic<std::uint32_t> published{0};
    core::Atomic<std::uint32_t> late_rounds{0};
    auto producer = [&published, &events, seed](auto const& thread_ctx) noexcept {
        ::crucible::test::PhiloxStream delays{seed};
        for (std::uint32_t round = 1; round <= kRounds; ++round) {
            std::uint64_t const draw = delays.below(100);
            std::uint64_t const turns = draw < 90 ? delays.below(500) : 2000 + delays.below(20000);
            for (std::uint64_t turn = 0; turn < turns; ++turn) {
                CRUCIBLE_SPIN_PAUSE;
            }
            published.store_release(round);
            events.notify_one(thread_ctx);
        }
    };
    auto consumer = [&](auto const& thread_ctx) noexcept {
        for (std::uint32_t round = 1; round <= kRounds; ++round) {
            auto const is_published = [&published, round]() noexcept { return published.load_acquire() >= round; };
            if (cc::wait_for<Policy>(thread_ctx, events, is_published, deadline_after(thread_ctx, kLongDeadlineNanos))
                != EventWaitEnd::notified) {
                static_cast<void>(late_rounds.fetch_add_acq_rel(1));
                return;
            }
        }
    };
    CRUCIBLE_FATAL_INVARIANT(
        ::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
            .is_ok());
    CRUCIBLE_FATAL_INVARIANT(late_rounds.load_acquire() == 0);
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
}

// No wake is lost with two consumers that wait on one count for the same
// rounds, and a producer that wakes each waiter.
void expect_no_lost_wake_of_two_waiters(::fixy::BgLoadCtx const& ctx, std::uint64_t seed) {
    constexpr std::uint32_t kRounds = 2000;
    EventCount events{};
    core::Atomic<std::uint32_t> published{0};
    core::Atomic<std::uint32_t> late_rounds{0};
    auto producer = [&published, &events, seed](auto const& thread_ctx) noexcept {
        ::crucible::test::PhiloxStream delays{seed};
        for (std::uint32_t round = 1; round <= kRounds; ++round) {
            for (std::uint64_t turn = delays.below(3000); turn > 0; --turn) {
                CRUCIBLE_SPIN_PAUSE;
            }
            published.store_release(round);
            events.notify_all(thread_ctx);
        }
    };
    auto consumer = [&](auto const& thread_ctx) noexcept {
        for (std::uint32_t round = 1; round <= kRounds; ++round) {
            auto const is_published = [&published, round]() noexcept { return published.load_acquire() >= round; };
            if (cc::wait_for<ParkAtOnce>(thread_ctx, events, is_published,
                                         deadline_after(thread_ctx, kLongDeadlineNanos))
                != EventWaitEnd::notified) {
                static_cast<void>(late_rounds.fetch_add_acq_rel(1));
                return;
            }
        }
    };
    auto second_consumer = consumer;
    CRUCIBLE_FATAL_INVARIANT(::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, std::move(producer),
                                                        std::move(consumer), std::move(second_consumer))
                                 .is_ok());
    CRUCIBLE_FATAL_INVARIANT(late_rounds.load_acquire() == 0);
    CRUCIBLE_FATAL_INVARIANT(!has_waiters(ctx, events));
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    test_the_entry_leaves_at_its_end(ctx);
    test_a_notify_and_a_deadline_end_the_wait(ctx);
    test_each_index_of_a_row_is_its_own_count(ctx);
    test_a_row_of_64_counts_holds_one_line_each(ctx);
    test_a_condition_that_holds_ends_each_wait(ctx);
    test_a_lent_object_reaches_each_call(ctx);
    test_a_wait_ends_at_its_deadline(ctx);
    expect_no_lost_wake<ParkAtOnce>(ctx, 0xE7E47C0U);
    expect_no_lost_wake<SpinFirst>(ctx, 0xE7E47C1U);
    expect_no_lost_wake_of_two_waiters(ctx, 0xE7E47C2U);
    return 0;
}
