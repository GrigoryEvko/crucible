// The wait that names no policy, and the one setting of its spin
// (DefaultSpin and fix_default_spin of fixy/concurrent/EventCount.h).
//
// Before the setting, the default spin is kDefaultSpin, and kDozeSpin for a wait that
// dozes.  The first setting of the process wins for both, and a later one changes
// nothing.  A wait that states its time keeps that time.  The setting is a fact of the
// process, so this program tests nothing else that depends on it.  Each door of a
// channel that waits runs one time with no policy.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PairLatch.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ClockSource.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/os/WakeWord.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
namespace perm = ::foundation::permissions;
using cc::operator""_ms;
using cc::operator""_us;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

using WorkerCtx = ::fixy::BgLoadCtx;

// The default is a policy, and it asks for the context of each other policy.  Only a
// context of the start sets it.
static_assert(cc::WaitPolicy<cc::DefaultSpin> && cc::CtxFitsWaitPolicy<WorkerCtx, cc::DefaultSpin>);
static_assert(!cc::CtxFitsWaitPolicy<::fixy::HotFgCtx, cc::DefaultSpin>);
static_assert(cc::CtxSetsDefaultSpin<::fixy::ColdInitCtx> && !cc::CtxSetsDefaultSpin<WorkerCtx>);

// True when the default of the process spins for time.
[[nodiscard]] bool spins_by_default(cc::SpinTime time) noexcept {
    os::WaitBudget const stated = os::stated_budget_of_process(kNondet, time);
    return os::default_budget_of_process(kNondet) == stated && cc::wait_budget_of<cc::DefaultSpin>(kNondet) == stated;
}

// True when a wait that dozes, such as the one of a side of a conversation, sleeps after a
// spin of time.
[[nodiscard]] bool dozes_after(cc::SpinTime time) noexcept {
    return os::doze_budget_of_process(kNondet) == os::stated_budget_of_process(kNondet, time);
}

[[nodiscard]] ::fixy::futex::Deadline after_a_moment(WorkerCtx const& ctx) noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx);
    return ::fixy::futex::Deadline::after(clock, kNondet, 1000000).expect("the clock reads");
}

void test_the_first_setting_wins() {
    ::fixy::ColdInitCtx const start{eff::testing::init()};
    CRUCIBLE_TEST_ASSERT(kTest, spins_by_default(os::kDefaultSpin) && os::kDefaultSpin == 10_us);
    // This program has no conversation, so it holds no CPU allowance.
    CRUCIBLE_TEST_ASSERT(kTest, os::cpu_allowance_of_process(kNondet).is_none() && dozes_after(os::kDozeSpin));
    CRUCIBLE_TEST_ASSERT(kTest, cc::fix_default_spin(start, 20_us));
    CRUCIBLE_TEST_ASSERT(kTest, spins_by_default(20_us) && !spins_by_default(os::kDefaultSpin));
    CRUCIBLE_TEST_ASSERT(kTest, dozes_after(20_us) && !dozes_after(os::kDozeSpin));
    CRUCIBLE_TEST_ASSERT(kTest, !cc::fix_default_spin(start, 0_us) && spins_by_default(20_us) && dozes_after(20_us));
    // A doze on a word whose causes all came late spins too, because the program set its time.
    os::NapWord const word{};
    for (int wait = 0; wait < 20; ++wait)
        word.keep_guess(word.guess().after(os::CauseCame::after_the_spin));
    os::WaitGuess const all_late = word.guess();
    os::Doze doze{};
    static_cast<void>(
        doze.step_on(word, []() noexcept { return os::KeepsOutbox{"the test frees nothing before this step"}; }));
    CRUCIBLE_TEST_ASSERT(kTest, !all_late.should_spin() && !word.is_marked());
    doze.end_on(word);
    CRUCIBLE_TEST_ASSERT(kTest, word.guess() == all_late);
    CRUCIBLE_TEST_ASSERT(kTest,
                         cc::wait_budget_of<cc::SpinFor<2_ms>>(kNondet) == os::stated_budget_of_process(kNondet, 2_ms));
    CRUCIBLE_TEST_ASSERT(kTest, cc::wait_budget_of<cc::SpinFor<0_us>>(kNondet).spin_ticks().raw() == 0);
    ::fixy::check::pass(kTest, "  the first setting of the default spin wins, and a stated time keeps its value\n");
}

// The doors of a wire with a full ring, then with an item, then with an empty ring.
void test_the_doors_of_a_wire(WorkerCtx const& ctx) {
    struct WireTag final {};
    using Item = std::uint64_t;
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Parked = cc::ParkedChannel<cc::channel_t<Item, 2, decltype(root)>>;
    Parked channel{};
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Parked::producer_tag, Parked::consumer_tag>(std::move(root));
    cc::with_ends(
        channel, std::move(producer_perm), std::move(consumer_perm), [&ctx](auto producer, auto consumer) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, producer.push_waiting(ctx, Item{1}).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, producer.push_waiting_until(ctx, Item{2}, after_a_moment(ctx)).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, producer.push_waiting_until(ctx, Item{3}, after_a_moment(ctx)).is_err());
            CRUCIBLE_TEST_ASSERT(kTest, consumer.receive_waiting(ctx).template is<Item>());
            CRUCIBLE_TEST_ASSERT(kTest, consumer.receive_waiting_until(ctx, after_a_moment(ctx)).template is<Item>());
            CRUCIBLE_TEST_ASSERT(kTest, consumer.wait_for_item_until(ctx, after_a_moment(ctx))
                                            == cc::EventWaitEnd::deadline_passed);
            std::move(producer).close(ctx);
            CRUCIBLE_TEST_ASSERT(kTest, consumer.receive_waiting(ctx).template is<cc::StreamEnded>());
            std::move(consumer).close(ctx);
        });
    ::fixy::check::pass(kTest, "  each door of a wire waits with no policy\n");
}

// The doors of a merge, in the same way.
void test_the_doors_of_a_merge(WorkerCtx const& ctx) {
    using Item = std::uint64_t;
    using Shape = cc::ParkedMergeOf<Item, cc::LaneCells{2}, cc::LaneCount{2}>;
    auto body = [&ctx](auto& /*channel*/, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the channel has one producer");
        CRUCIBLE_TEST_ASSERT(kTest, producer.send_waiting(ctx, 1).template is<cc::ItemTaken>());
        CRUCIBLE_TEST_ASSERT(kTest, producer.send_waiting(ctx, 2).template is<cc::ItemTaken>());
        CRUCIBLE_TEST_ASSERT(kTest,
                             producer.send_waiting_until(ctx, 3, after_a_moment(ctx)).template is<cc::LaneFull>());
        CRUCIBLE_TEST_ASSERT(kTest, consumer.receive_waiting(ctx).template is<Item>());
        CRUCIBLE_TEST_ASSERT(kTest, consumer.receive_waiting_until(ctx, after_a_moment(ctx)).template is<Item>());
        CRUCIBLE_TEST_ASSERT(kTest, consumer.wait_for_item_until(ctx, after_a_moment(ctx))
                                        == cc::EventWaitEnd::deadline_passed);
        static_cast<void>(std::move(producer).close(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, consumer.receive_waiting(ctx).template is<cc::StreamEnded>());
        static_cast<void>(std::move(consumer).close(ctx));
        std::move(producers).expect_empty("the channel has one producer");
        return ::fixy::Unit{};
    };
    static_cast<void>(cc::mint_merge<Shape>(eff::testing::test().alloc, Shape::producer_count::constant<1>(), body));
    ::fixy::check::pass(kTest, "  each door of a merge waits with no policy\n");
}

// A waiter that parks on an event count and on a latch wakes at the notify and at
// the open of the other thread.
void test_a_wait_beside_its_waker(WorkerCtx const& ctx) {
    cc::EventCount events{};
    cc::PairLatch latch{};
    ::fixy::Atomic<bool> is_set{false};
    auto waits = [&events, &latch, &is_set](auto const& own) noexcept {
        cc::wait_for(own, events, [&is_set]() noexcept { return is_set.load_acquire(); });
        latch.wait(own, []() noexcept {});
    };
    auto wakes = [&events, &latch, &is_set, &ctx]() noexcept {
        while (!events.has_waiters(kNondet))
            CRUCIBLE_SPIN_PAUSE;
        is_set.store_release(true);
        events.notify_all(ctx);
        latch.open(ctx);
    };
    ::fixy::thread::run_beside(ctx, ::fixy::thread::ThreadOptions{}, std::move(waits), wakes)
        .expect("the host starts the thread of the waiter");
    auto const never = []() noexcept { return false; };
    CRUCIBLE_TEST_ASSERT(kTest,
                         cc::wait_for(ctx, events, never, after_a_moment(ctx)) == cc::EventWaitEnd::deadline_passed);
    ::fixy::check::pass(kTest, "  a wait with no policy parks and wakes\n");
}

}  // namespace

int main() {
    WorkerCtx const ctx{eff::testing::bg()};
    test_the_first_setting_wins();
    test_the_doors_of_a_wire(ctx);
    test_the_doors_of_a_merge(ctx);
    test_a_wait_beside_its_waker(ctx);
    return 0;
}
