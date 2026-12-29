// Tests of the parked word of fixy/concurrent/ParkWord.h.
//
// The race: one consumer parks with no deadline, and three notifiers race its
// park.  Two notifiers store a count and run notify(), as a stage that pushes
// and an owner that posts a job do.  The third stores a count and runs wake(),
// as a stop does.  The consumer reads the sum of the three counts, and it
// parks only while the sum equals what it read last.  No wake may be lost: a
// lost wake leaves the consumer parked after the last store, and the test
// then waits for ever, which the timeout of ctest reports.  The test runs the
// race on the kind of fence of the host and on the fenced kind.
//
// The restart: the same word serves a second run after the first ends, with
// no stale parked mark, as the word of a pipeline that starts again does.
//
// The sleeps: a park whose test finds work counts no sleep, and a park with
// no work counts one sleep before its wait, so a notify after the rise of the
// count issues one wake.
//
// The raced wake: a notify between the parked mark and the test of the
// consumer pays one wake, and the park reports it as raced_a_wake.
//
// The position: a notify at a position wakes a park at that position or before
// it, also past the wrap of the bits that the word holds, and a notify before
// the position issues no wake.
//
// The deadline: a park with no notify ends at its deadline and leaves the
// word running, a park whose condition holds ends at once, and a notify ends
// a park before a deadline far away.  The race runs again with a consumer
// that parks with a short deadline each time, so some parks end at the
// deadline while a notifier races the take back of the word.  A last race parks
// briefly.  A notify of the expedited kind can miss such a park, and the deadline
// then ends it.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using ::foundation::core::Atomic;

// The context of the test, which the checks of the Check family take.
constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

// A context of a background thread that can block, which may use the futex
// and the membarrier call.
using RaceCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::uint64_t kStoresEach = 20000;
constexpr std::uint64_t kMillisecond = 1000000U;
constexpr std::uint64_t kMinute = 60000U * kMillisecond;

using ::fixy::concurrent::ParkEnd;
using ::foundation::os::WakePosition;

// The deadline BOUND_NANOS after now.
[[nodiscard]] ::fixy::futex::Deadline deadline_after(RaceCtx const& ctx, std::uint64_t bound_nanos) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
    return ::fixy::futex::Deadline::after(clock, eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx), bound_nanos)
        .expect("the monotonic clock gives a reading");
}

// A brief deadline of the longest bound after now.
[[nodiscard]] ::fixy::concurrent::BriefDeadline brief_deadline(RaceCtx const& ctx) noexcept {
    using ::fixy::concurrent::BriefDeadline;
    return BriefDeadline::after(::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx),
                                eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx),
                                BriefDeadline::Bound::constant<BriefDeadline::kMostNanos>())
        .expect("the monotonic clock gives a reading");
}

// How the consumer of a race parks: with no deadline, or with a deadline of
// one millisecond at each park.
enum class ParkForm : std::uint8_t {
    no_deadline,
    short_deadline,
    brief,  // a brief park, whose deadline ends a park that a notify missed
};

// A pause of a fixed length that grows and falls with the index of a store,
// so the consumer often reaches its park between two stores, and some stores
// race the park.  The pattern is the same in each run.
void pause_before(std::uint64_t index) noexcept {
    for (std::uint64_t spin = 0; spin < (index % 64) * 16; ++spin)
        CRUCIBLE_SPIN_PAUSE;
}

// The three counts of the notifiers.
struct Counts {
    Atomic<std::uint64_t> pushes{0};
    Atomic<std::uint64_t> jobs{0};
    Atomic<std::uint64_t> stops{0};

    [[nodiscard]] std::uint64_t sum() const noexcept {
        return pushes.load_acquire() + jobs.load_acquire() + stops.load_acquire();
    }
};

// One park of the consumer of a race in its form.  True when the park waited.
[[nodiscard]] bool park_once(::fixy::concurrent::ParkWord const& word, RaceCtx const& ctx, ParkForm form,
                             Counts const& counts, std::uint64_t seen) noexcept {
    auto const has_work = [&counts, seen]() noexcept { return counts.sum() != seen; };
    if (form == ParkForm::no_deadline) return word.park_unless(ctx, has_work) == ParkEnd::woken;
    ParkEnd const end = form == ParkForm::brief
                          ? word.park_at_briefly(ctx, WakePosition{0}, brief_deadline(ctx), has_work)
                          : word.park_unless_until(ctx, deadline_after(ctx, kMillisecond), has_work);
    return end == ParkEnd::woken || end == ParkEnd::deadline_passed;
}

// Runs one race of the consumer and the three notifiers on the word, and gives
// the count of the parks that waited.  The consumer returns when it read each
// store of the three notifiers.
[[nodiscard]] std::uint64_t run_race(::fixy::concurrent::ParkWord const& word, ParkForm form) {
    Counts counts{};
    Atomic<std::uint64_t> waited{0};
    auto consumer = [&counts, &word, &waited, form]() noexcept {
        const RaceCtx ctx{eff::testing::bg()};
        std::uint64_t seen = 0;
        while (seen < 3 * kStoresEach) {
            std::uint64_t const now = counts.sum();
            if (now != seen) {
                seen = now;
                continue;
            }
            if (park_once(word, ctx, form, counts, seen)) static_cast<void>(waited.fetch_add_acq_rel(1));
        }
    };
    // Each notifier writes its own count alone, with a plain release store and
    // no read-modify-write, so the store is ordered against the load of the
    // word only by the fence of the word.
    auto pusher = [&counts, &word]() noexcept {
        for (std::uint64_t index = 0; index < kStoresEach; ++index) {
            pause_before(index);
            counts.pushes.store_release(index + 1);
            word.notify();
        }
    };
    auto poster = [&counts, &word]() noexcept {
        for (std::uint64_t index = 0; index < kStoresEach; ++index) {
            pause_before(index + 21);
            counts.jobs.store_release(index + 1);
            word.notify();
        }
    };
    auto stopper = [&counts, &word]() noexcept {
        for (std::uint64_t index = 0; index < kStoresEach; ++index) {
            pause_before(index + 42);
            counts.stops.store_release(index + 1);
            word.wake();
        }
    };
    ::fixy::thread::run_joined(RaceCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, std::move(consumer),
                               std::move(pusher), std::move(poster), std::move(stopper))
        .expect("the test starts the four threads of the race");
    return waited.load_acquire();
}

// The race on a word of the given fence, two runs on the same word: the second
// run starts on the word that the first left, as a pipeline that starts again
// does.  A third run parks with a short deadline on the word that the second
// left, and a fourth one parks briefly.
void race_on(::fixy::concurrent::AsymmetricFence fence) {
    const RaceCtx ctx{eff::testing::bg()};
    ::fixy::concurrent::ParkWord const word{::fixy::concurrent::mint_park_seed(ctx, fence)};
    std::uint64_t const first = run_race(word, ParkForm::no_deadline);
    std::uint64_t const second = run_race(word, ParkForm::no_deadline);
    std::uint64_t const third = run_race(word, ParkForm::short_deadline);
    std::uint64_t const fourth = run_race(word, ParkForm::brief);
    ::fixy::check::pass(kTestRunner,
                        "four runs of three notifiers racing one park lose no store ({}, {}, {} and {} parks)\n", first,
                        second, third, fourth);
}

// A brief park ends as the other parks do: at its deadline with no notify, with no wait when
// its test finds work, as a raced wake when a notify comes in the window of its test, and at
// a wake from a second thread.  The word holds running after each of them.
void test_a_brief_park_ends_as_the_others(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    WakePosition const position{8};
    ParkEnd const passed = word.park_at_briefly(ctx, position, brief_deadline(ctx), [&word]() noexcept {
        word.notify_at(WakePosition{7});
        return false;
    });
    CRUCIBLE_TEST_ASSERT(kTestRunner, passed == ParkEnd::deadline_passed && word.count_wakes() == 0U);
    ParkEnd const calm = word.park_at_briefly(ctx, position, brief_deadline(ctx), []() noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(kTestRunner, calm == ParkEnd::had_work && word.count_wakes() == 0U);
    ParkEnd const raced = word.park_at_briefly(ctx, position, brief_deadline(ctx), [&word]() noexcept {
        word.notify_at(WakePosition{8});
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTestRunner, raced == ParkEnd::raced_a_wake && word.count_wakes() == 1U);
    ParkEnd const woken = word.park_at_briefly(ctx, position, brief_deadline(ctx), [&word]() noexcept {
        word.wake();
        return false;
    });
    CRUCIBLE_TEST_ASSERT(kTestRunner, woken == ParkEnd::woken && word.count_wakes() == 2U);
    ::fixy::check::pass(kTestRunner, "a brief park ends at its deadline, at its work and at a wake\n");
}

// A park with no notify ends at its deadline, and the word then holds
// running: the next park whose condition holds returns at once, and a notify
// after it takes no cold wake.
void test_deadline_ends_a_park_with_no_notify(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_fenced_fence(ctx))};
    ParkEnd const end = word.park_unless_until(ctx, deadline_after(ctx, kMillisecond), []() noexcept { return false; });
    CRUCIBLE_TEST_ASSERT(kTestRunner, end == ParkEnd::deadline_passed);
    ParkEnd const next = word.park_unless_until(ctx, deadline_after(ctx, kMinute), []() noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(kTestRunner, next == ParkEnd::had_work);
    word.notify();
    CRUCIBLE_TEST_ASSERT(kTestRunner, word.count_wakes() == 0U);
    ::fixy::check::pass(kTestRunner, "a park with no notify ends at its deadline and leaves the word running\n");
}

// A notifier that finds the word running issues no futex wake: many notifies
// and a wake from any thread of a word that no consumer parks on leave the
// count of the wakes of the word at zero.
void test_notify_of_a_running_word_issues_no_wake(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    for (std::uint64_t round = 0; round < kStoresEach; ++round)
        word.notify();
    word.wake();
    CRUCIBLE_TEST_ASSERT(kTestRunner, word.count_wakes() == 0U);
    ::fixy::check::pass(kTestRunner, "a notify of a word that no consumer parks on issues no futex wake\n");
}

// A consumer parks on a wake word of another owner through a WordParker, and a
// notifier with no fence of its own, such as a take of the allocator, wakes it
// through the word alone.  The park ends before its deadline of one minute,
// and the notifier issues at most one futex wake.
void test_parker_on_a_word_of_another_owner(RaceCtx const& ctx) {
    ::foundation::os::WakeWord const word{};
    ::fixy::concurrent::WordParker const parker{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    Atomic<bool> is_stored{false};
    Atomic<bool> has_reached_deadline{false};
    auto consumer = [&word, &parker, &is_stored, &has_reached_deadline]() noexcept {
        const RaceCtx own{eff::testing::bg()};
        ParkEnd const end = parker.park_unless_until(own, word, deadline_after(own, kMinute),
                                                     [&is_stored]() noexcept { return is_stored.load_acquire(); });
        has_reached_deadline.store_release(end == ParkEnd::deadline_passed);
    };
    auto notifier = [&word, &is_stored]() noexcept {
        is_stored.store_release(true);
        word.wake();
    };
    ::fixy::thread::run_joined(RaceCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, std::move(consumer),
                               std::move(notifier))
        .expect("the test starts the consumer and the notifier");
    CRUCIBLE_TEST_ASSERT(kTestRunner, !has_reached_deadline.load_acquire() && word.count_wakes() <= 1U);
    ::fixy::check::pass(kTestRunner, "a wake of a word of another owner ends the park of its parker\n");
}

// A notify from a second thread ends a park before a deadline of one minute.
// The consumer reads the condition after the heavy side, or the notifier
// wakes it, and the park never reaches its deadline.
void test_notify_ends_a_park_before_its_deadline(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    Atomic<bool> is_stored{false};
    Atomic<bool> has_reached_deadline{false};
    auto consumer = [&word, &is_stored, &has_reached_deadline]() noexcept {
        const RaceCtx own{eff::testing::bg()};
        ParkEnd const end = word.park_unless_until(own, deadline_after(own, kMinute),
                                                   [&is_stored]() noexcept { return is_stored.load_acquire(); });
        has_reached_deadline.store_release(end == ParkEnd::deadline_passed);
    };
    auto notifier = [&word, &is_stored]() noexcept {
        is_stored.store_release(true);
        word.notify();
    };
    ::fixy::thread::run_joined(RaceCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, std::move(consumer),
                               std::move(notifier))
        .expect("the test starts the consumer and the notifier");
    CRUCIBLE_TEST_ASSERT(kTestRunner, !has_reached_deadline.load_acquire());
    ::fixy::check::pass(kTestRunner, "a notify ends a park before its deadline\n");
}

// A park whose test finds work marks the word parked and counts no sleep: the
// consumer runs on with no wait.  So the parked mark tells no test that the
// consumer waits, and the count of the sleeps does not move.
void test_park_with_work_counts_no_sleep(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    std::uint32_t const sleeps = word.count_sleeps();
    ParkEnd const first = word.park_unless(ctx, []() noexcept { return true; });
    ParkEnd const end = word.park_unless_until(ctx, deadline_after(ctx, kMinute), []() noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(kTestRunner, first == ParkEnd::had_work && end == ParkEnd::had_work);
    CRUCIBLE_TEST_ASSERT(kTestRunner, word.count_sleeps() == sleeps && word.count_wakes() == 0U);
    ::fixy::check::pass(kTestRunner, "a park whose test finds work counts no sleep\n");
}

// A notifier that runs between the parked mark and the test of the consumer
// reads parked and pays one futex wake, although the consumer finds the work
// and does not sleep (the race of a wake).  The test makes that notifier the
// test itself: it notifies, and then it finds the work.  Each form of the
// park ends with raced_a_wake, counts one wake and no sleep, and leaves the
// word running, so the next park with work ends with had_work.
void test_a_notify_in_the_window_is_a_raced_wake(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    std::uint32_t const sleeps = word.count_sleeps();
    auto const notifies_then_holds = [&word]() noexcept {
        word.notify();
        return true;
    };
    ParkEnd const first = word.park_unless(ctx, notifies_then_holds);
    CRUCIBLE_TEST_ASSERT(kTestRunner, first == ParkEnd::raced_a_wake && word.count_wakes() == 1U);
    ParkEnd const second = word.park_unless_until(ctx, deadline_after(ctx, kMinute), notifies_then_holds);
    CRUCIBLE_TEST_ASSERT(kTestRunner, second == ParkEnd::raced_a_wake && word.count_wakes() == 2U);
    ParkEnd const calm = word.park_unless(ctx, []() noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(kTestRunner, calm == ParkEnd::had_work && word.count_wakes() == 2U);
    CRUCIBLE_TEST_ASSERT(kTestRunner, word.count_sleeps() == sleeps);
    ::fixy::check::pass(kTestRunner, "a notify in the window of the test is a raced wake\n");
}

// The futex wakes that a notify at the position reached issues for a park at the
// position parked.  The notify runs in the window of the test of the consumer, as
// in the raced wake, so one thread decides each case.
[[nodiscard]] std::uint32_t wakes_at(RaceCtx const& ctx, WakePosition parked, WakePosition reached) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    ParkEnd const end = word.park_at(ctx, parked, ::foundation::core::none, [&word, reached]() noexcept {
        word.notify_at(reached);
        return true;
    });
    CRUCIBLE_TEST_ASSERT(kTestRunner, (end == ParkEnd::raced_a_wake) == (word.count_wakes() == 1U));
    return word.count_wakes();
}

// A notify at a position wakes a park at that position or before it, and no park
// at a later one.  The word holds 31 bits of a position, so the cases cross the
// wrap of those bits, and they go to the longest distance of two positions.
void test_a_notify_wakes_a_park_that_its_position_reached(RaceCtx const& ctx) {
    constexpr std::uint64_t kFar = ::foundation::os::WakeWord::kMostDistance;
    constexpr std::uint64_t kWrap = std::uint64_t{1} << 31;
    using ::foundation::core::FixedArray;
    constexpr FixedArray<std::uint64_t, 7> kPositions{kFar + 1,      kWrap - 1, kWrap,    kWrap + 1,
                                                      2 * kWrap - 1, 2 * kWrap, 9 * kWrap};
    for (std::uint64_t const position : kPositions) {
        WakePosition const parked{position};
        for (std::uint64_t const distance : FixedArray<std::uint64_t, 3>{1, 4096, kFar}) {
            CRUCIBLE_TEST_ASSERT(kTestRunner, wakes_at(ctx, parked, WakePosition{position - distance}) == 0U);
            CRUCIBLE_TEST_ASSERT(kTestRunner, wakes_at(ctx, parked, WakePosition{position + distance}) == 1U);
        }
        CRUCIBLE_TEST_ASSERT(kTestRunner, wakes_at(ctx, parked, parked) == 1U);
    }
    ::fixy::check::pass(kTestRunner, "a notify wakes a park that its position reached, and no later park\n");
}

// A notify before the position leaves the park to its deadline, and a wake from
// any thread ends a park at each position.
void test_a_park_at_a_position_ends_at_its_deadline_or_a_wake(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    auto const deadline = ::foundation::core::some(deadline_after(ctx, kMillisecond));
    ParkEnd const passed = word.park_at(ctx, WakePosition{8}, deadline, [&word]() noexcept {
        word.notify_at(WakePosition{7});
        return false;
    });
    CRUCIBLE_TEST_ASSERT(kTestRunner, passed == ParkEnd::deadline_passed && word.count_wakes() == 0U);
    ParkEnd const woken = word.park_at(ctx, WakePosition{8}, ::foundation::core::none, [&word]() noexcept {
        word.wake();
        return false;
    });
    CRUCIBLE_TEST_ASSERT(kTestRunner, woken == ParkEnd::woken && word.count_wakes() == 1U);
    ::fixy::check::pass(kTestRunner, "a park at a position ends at its deadline or at a wake\n");
}

// A park with no work counts one sleep before its wait.  A notifier that
// waits for the rise of the count finds the word parked, and its notify
// issues exactly one futex wake, which ends the park before its deadline.
void test_park_with_no_work_counts_one_sleep(RaceCtx const& ctx) {
    ::fixy::concurrent::ParkWord const word{
        ::fixy::concurrent::mint_park_seed(ctx, ::fixy::concurrent::mint_asymmetric_fence(ctx))};
    std::uint32_t const sleeps = word.count_sleeps();
    Atomic<bool> has_reached_deadline{false};
    auto consumer = [&word, &has_reached_deadline]() noexcept {
        const RaceCtx own{eff::testing::bg()};
        ParkEnd const end = word.park_unless_until(own, deadline_after(own, kMinute), []() noexcept { return false; });
        has_reached_deadline.store_release(end == ParkEnd::deadline_passed);
    };
    auto notifier = [&word, sleeps]() noexcept {
        while (word.count_sleeps() == sleeps)
            CRUCIBLE_SPIN_PAUSE;
        word.notify();
    };
    ::fixy::thread::run_joined(RaceCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, std::move(consumer),
                               std::move(notifier))
        .expect("the test starts the consumer and the notifier");
    CRUCIBLE_TEST_ASSERT(kTestRunner, !has_reached_deadline.load_acquire());
    CRUCIBLE_TEST_ASSERT(kTestRunner, word.count_sleeps() == sleeps + 1U && word.count_wakes() == 1U);
    ::fixy::check::pass(kTestRunner, "a park with no work counts one sleep, and the notify after it issues one wake\n");
}

}  // namespace

int main() {
    const RaceCtx ctx{eff::testing::bg()};
    test_park_with_work_counts_no_sleep(ctx);
    test_a_notify_in_the_window_is_a_raced_wake(ctx);
    test_a_notify_wakes_a_park_that_its_position_reached(ctx);
    test_a_park_at_a_position_ends_at_its_deadline_or_a_wake(ctx);
    test_a_brief_park_ends_as_the_others(ctx);
    test_park_with_no_work_counts_one_sleep(ctx);
    test_deadline_ends_a_park_with_no_notify(ctx);
    test_notify_ends_a_park_before_its_deadline(ctx);
    test_notify_of_a_running_word_issues_no_wake(ctx);
    test_parker_on_a_word_of_another_owner(ctx);
    race_on(::fixy::concurrent::mint_asymmetric_fence(ctx));
    race_on(::fixy::concurrent::mint_fenced_fence(ctx));
    // A second word of an owner takes a fence on both sides, whatever the kind of the first word is.
    ::fixy::concurrent::AsymmetricFence const first = ::fixy::concurrent::mint_asymmetric_fence(ctx);
    ::fixy::concurrent::ParkWord const second{::fixy::concurrent::mint_park_seed(ctx, first).with_fenced_sides()};
    CRUCIBLE_TEST_ASSERT(kTestRunner, second.fence_kind() == ::fixy::concurrent::FenceKind::fenced);
    race_on(first.as_fenced());
    return 0;
}
