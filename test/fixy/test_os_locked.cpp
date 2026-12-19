// Locks that own their data (Locked of fixy/os/SpinLock.h).  A body gets the
// data only inside the lock, a body that takes two arguments gets the held
// context first, a try runs no body while another holder has the lock, and
// four threads that add to one count under the lock lose no step, and a
// waiter of a blocking lock sleeps on the futex past its spin.  A held
// context takes a lock of a deeper level: a chain of three levels, and a
// blocking lock that narrows its context to take a spin lock.
//
// The cells that prove a door is closed cannot live here: a private member
// access is a compile error.  They are the fixtures neg_locked_*.

#include <fixy/os/SpinLock.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace spin = ::fixy::spin;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// A context that may spin: it owns Div, and neither IO nor Block.
using SpinnerCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Div>>;

struct CountTag final {};
struct MiddleTag final {};
struct DeepTag final {};

inline constexpr ::fixy::GateLevel kCountLevel{1};
inline constexpr ::fixy::GateLevel kMiddleLevel{2};
inline constexpr ::fixy::GateLevel kDeepLevel{3};

// The data of a lock in the tests: a count and the count of the bodies.
struct Counts {
    std::uint64_t added = 0;
    std::uint64_t bodies = 0;
};

// The doors of one lock with the context that its strategy admits.
template <class Lock, class CtxT>
void check_doors(CtxT const& ctx) {
    Lock locked{};

    // with lends the data, and gives the value of the body.
    locked.with(ctx, [](Counts& counts) noexcept { counts.added += 2; });
    std::uint64_t const added = locked.with(ctx, [](Counts const& counts) noexcept { return counts.added; });
    CRUCIBLE_TEST_ASSERT(kTest, added == 2);

    // A body that takes two arguments gets the held context first: the
    // context of the caller with the level of the lock.
    locked.with(ctx, [](auto const& held, Counts& counts) noexcept {
        static_assert(std::remove_cvref_t<decltype(held)>::cap_type::level == kCountLevel);
        static_assert(std::is_same_v<typename std::remove_cvref_t<decltype(held)>::row_type, typename CtxT::row_type>);
        ++counts.bodies;
    });

    // A try gives the value of the body, and Unit for a body that gives void.
    ::fixy::Option<std::uint64_t> const bodies =
        locked.try_with(ctx, [](Counts const& counts) noexcept { return counts.bodies; });
    CRUCIBLE_TEST_ASSERT(kTest, bodies.match([](std::uint64_t count) noexcept { return count; },
                                             []() noexcept { return std::uint64_t{0}; })
                                    == 1);
    CRUCIBLE_TEST_ASSERT(kTest, locked.try_with(ctx, [](Counts& counts) noexcept { ++counts.bodies; }).is_some());

    // A const lock lends the data as const, through each door.
    Lock const& view = locked;
    CRUCIBLE_TEST_ASSERT(kTest, view.with(ctx, [](Counts const& counts) noexcept { return counts.bodies; }) == 2);
    CRUCIBLE_TEST_ASSERT(
        kTest, view.try_with(ctx, [](auto const&, Counts const& counts) noexcept { return counts.added; }).is_some());
}

// Three locks of three levels, one inside the other.  Each body takes the
// next lock with its held context, so the order of the levels holds.
template <spin::WaitStrategy Strategy, class CtxT>
void check_chain_of_three_levels(CtxT const& ctx) {
    spin::Locked<Counts, CountTag, Strategy, kCountLevel> outer{};
    spin::Locked<Counts, MiddleTag, Strategy, kMiddleLevel> middle{};
    spin::Locked<Counts, DeepTag, Strategy, kDeepLevel> deep{};
    std::uint64_t const total = outer.with(ctx, [&middle, &deep](auto const& outer_held, Counts& first) noexcept {
        ++first.added;
        return middle.with(outer_held, [&deep, &first](auto const& middle_held, Counts& second) noexcept {
            ++second.added;
            return deep.with(middle_held, [&first, &second](Counts& third) noexcept {
                ++third.added;
                return first.added + second.added + third.added;
            });
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, total == 3);
}

// A body of a blocking lock holds a context with Block, which a spin lock
// refuses.  The body narrows its held context to a row with Div and no Block,
// and the narrowed context keeps the level, so it takes a spin lock of a
// deeper level.
void check_blocking_lock_narrows_to_a_spin_lock() {
    spin::BlockingLocked<Counts, CountTag, kCountLevel> blocking{};
    spin::SpinLocked<Counts, DeepTag, kDeepLevel> spinning{};
    std::uint64_t const added = blocking.with(kTest, [&spinning](auto const& held, Counts& outer) noexcept {
        ++outer.added;
        auto const narrowed = held.template in_row<eff::Row<eff::Effect::Test, eff::Effect::Div>>();
        static_assert(std::remove_cvref_t<decltype(narrowed)>::cap_type::level == kCountLevel);
        return spinning.with(narrowed, [](Counts& inner) noexcept {
            ++inner.added;
            return inner.added;
        });
    });
    CRUCIBLE_TEST_ASSERT(kTest, added == 1);
}

// A holder takes the lock and waits in its body until a second thread tried
// the lock.  The try gives no value and runs no body.
void check_try_of_a_held_lock_runs_no_body(::fixy::BgLoadCtx const& bg) {
    spin::BlockingLocked<Counts, CountTag, kCountLevel> locked{};
    ::fixy::Atomic<bool> is_held{false};
    ::fixy::Atomic<bool> is_tried{false};
    auto holder = [&locked, &is_held, &is_tried](auto const& ctx) noexcept {
        locked.with(ctx, [&is_held, &is_tried](Counts& counts) noexcept {
            ++counts.added;
            is_held.store_release(true);
            while (!is_tried.load_acquire()) {
                CRUCIBLE_SPIN_PAUSE;
            }
        });
    };
    auto trier = [&locked, &is_held, &is_tried](auto const& ctx) noexcept {
        while (!is_held.load_acquire()) {
            CRUCIBLE_SPIN_PAUSE;
        }
        bool const is_taken = locked.try_with(ctx, [](Counts& counts) noexcept { ++counts.bodies; }).is_some();
        CRUCIBLE_TEST_ASSERT(kTest, !is_taken);
        is_tried.store_release(true);
    };
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the holder and the trier take one lock on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(holder), std::move(trier))
        .expect("the thread door starts the holder and the trier");
    CRUCIBLE_TEST_ASSERT(
        kTest, locked.with(bg, [](Counts const& counts) noexcept { return counts.added == 1 && counts.bodies == 0; }));
}

// Four threads add to one count under a blocking lock.  The count is plain,
// so a torn step would show as a short total.  Four threads against one
// holder put waiters to sleep, so the release that wakes a sleeper runs too.
void check_blocking_lock_excludes(::fixy::BgLoadCtx const& bg) {
    constexpr std::uint64_t per_thread = 20000;
    spin::BlockingLocked<Counts, CountTag, kCountLevel> locked{};
    auto adder = [&locked](auto const& ctx) noexcept {
        for (std::uint64_t step = 0; step < per_thread; ++step) {
            locked.with(ctx, [](Counts& counts) noexcept { ++counts.added; });
        }
    };
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the four threads add to one count of one lock on purpose",
                                         ::fixy::thread::ThreadOptions{}, auto{adder}, auto{adder}, auto{adder},
                                         std::move(adder))
        .expect("the thread door starts each adder");
    CRUCIBLE_TEST_ASSERT(kTest,
                         locked.with(bg, [](Counts const& counts) noexcept { return counts.added; }) == 4 * per_thread);
}

// A holder that keeps a blocking lock past the spin of each waiter makes the
// waiters sleep on the futex.  The holder keeps the lock until it reads a
// futex sleep of a waiter, so the test does not depend on the time of a spin:
// with no futex path, the holder keeps the lock for ever and the timeout of
// ctest ends the test.  Each waiter then takes the lock after the release,
// and no step is lost.
void check_blocking_lock_sleeps_past_its_spin(::fixy::BgLoadCtx const& bg) {
    spin::BlockingLocked<Counts, CountTag, kCountLevel> locked{};
    ::fixy::Atomic<bool> is_holding{false};
    auto holder = [&locked, &is_holding](auto const& ctx) noexcept {
        locked.with(ctx, [&locked, &is_holding](Counts& counts) noexcept {
            is_holding.store_release(true);
            while (locked.count_sleeps_for_test(kTest) == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
            ++counts.added;
        });
    };
    auto waiter = [&locked, &is_holding](auto const& ctx) noexcept {
        while (!is_holding.load_acquire()) {
            CRUCIBLE_SPIN_PAUSE;
        }
        locked.with(ctx, [](Counts& counts) noexcept { ++counts.added; });
    };
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "a holder keeps one lock until a waiter sleeps on purpose",
                                         ::fixy::thread::ThreadOptions{}, std::move(holder), auto{waiter},
                                         std::move(waiter))
        .expect("the thread door starts the holder and the waiters");
    CRUCIBLE_TEST_ASSERT(kTest, locked.count_sleeps_for_test(kTest) >= 1);
    CRUCIBLE_TEST_ASSERT(kTest, locked.with(bg, [](Counts const& counts) noexcept { return counts.added; }) == 3);
}

// The same for a spin lock.  Each thread makes a context that may spin, and
// a body of the thread door holds no context.
void check_spin_lock_excludes(::fixy::BgLoadCtx const& bg) {
    constexpr std::uint64_t per_thread = 20000;
    spin::SpinLocked<Counts, CountTag, kCountLevel> locked{};
    auto adder = [&locked]() noexcept {
        SpinnerCtx const spinner{eff::testing::test()};
        for (std::uint64_t step = 0; step < per_thread; ++step) {
            locked.with(spinner, [](Counts& counts) noexcept { ++counts.added; });
        }
    };
    ::fixy::thread::run_joined_raw_probe(bg, kTest, "the four threads add to one count of one lock on purpose",
                                         ::fixy::thread::ThreadOptions{}, auto{adder}, auto{adder}, auto{adder},
                                         std::move(adder))
        .expect("the thread door starts each adder");
    SpinnerCtx const spinner{eff::testing::test()};
    CRUCIBLE_TEST_ASSERT(kTest, locked.with(spinner, [](Counts const& counts) noexcept { return counts.added; })
                                    == 4 * per_thread);
}

}  // namespace

int main() {
    ::fixy::BgLoadCtx const bg{eff::testing::bg()};
    check_doors<spin::SpinLocked<Counts, CountTag, kCountLevel>>(SpinnerCtx{eff::testing::test()});
    check_doors<spin::BlockingLocked<Counts, CountTag, kCountLevel>>(bg);
    check_chain_of_three_levels<spin::WaitStrategy::BoundedSpin>(SpinnerCtx{eff::testing::test()});
    check_chain_of_three_levels<spin::WaitStrategy::AcquireWait>(bg);
    check_blocking_lock_narrows_to_a_spin_lock();
    check_try_of_a_held_lock_runs_no_body(bg);
    check_blocking_lock_excludes(bg);
    check_blocking_lock_sleeps_past_its_spin(bg);
    check_spin_lock_excludes(bg);
    ::fixy::check::pass(kTest, "test_os_locked: PASSED\n");
    return 0;
}
