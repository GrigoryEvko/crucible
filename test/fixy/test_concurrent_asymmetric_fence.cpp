// Tests of the asymmetric fence of fixy/concurrent/AsymmetricFence.h and of the
// membarrier door of fixy/os/Membarrier.h.
//
// The race: the light thread stores A, runs light() and loads B, and the heavy
// thread stores B, runs heavy() and loads A, in each of many rounds.  A round
// in which both loads read zero breaks the order of the fence.  The test runs
// the race on the two kinds: the kind that the host gives to
// mint_asymmetric_fence, expedited on a kernel that registers the process, and
// the fenced kind of mint_fenced_fence.  The tsan preset runs the same binary.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/AsymmetricFence.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Membarrier.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
using ::foundation::core::Atomic;

// The context of the test, which the checks of the Check family take.
constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};

// A context of a background thread that can block, which admits the
// membarrier call of a mint.  The threads of the race start from a
// BgLoadCtx, whose Nondet and Alloc the waits of the race take.
using RaceCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

constexpr std::uint32_t kRounds = 20000;

// A thread that waits for a step of its peer spins for 20 microseconds, and
// then parks on the event count that the peer notifies after the step.  The
// spin is longer than a round when each thread has a core, so the threads
// race with no park.  A thread whose peer has no core parks, and its core
// runs the peer.
using ::fixy::concurrent::operator""_us;
using WaitPolicy = ::fixy::concurrent::SpinFor<20_us>;

// The words of the race, and the handshake of its rounds.  The heavy thread
// clears A and B, then opens the round, and the light thread runs the round
// that it sees open.  Each round reports the load of the light thread, and
// the heavy thread compares it with its own load.  The open and the report
// each notify an event count.  The fence of a notify or of a wait comes
// before the store of a thread or after its load, so it hides no lost order.
struct Race {
    Atomic<std::uint32_t> first{0};
    Atomic<std::uint32_t> second{0};
    Atomic<std::uint32_t> open_round{0};
    Atomic<std::uint32_t> light_round{0};
    Atomic<std::uint32_t> light_saw{0};
    Atomic<std::uint32_t> lost{0};
    ::fixy::concurrent::EventCount opened{};
    ::fixy::concurrent::EventCount reported{};
};

// The count of the rounds in which both loads read zero, over kRounds rounds
// of the race on the fence.
[[nodiscard]] std::uint32_t lost_orders(::fixy::concurrent::AsymmetricFence const& fence) {
    Race race{};
    auto light = [&race, &fence](auto const& thread_ctx) noexcept {
        for (std::uint32_t round = 1; round <= kRounds; ++round) {
            ::fixy::concurrent::wait_for<WaitPolicy>(
                thread_ctx, race.opened, [&race, round]() noexcept { return race.open_round.load_acquire() == round; });
            race.first.store_release(1);
            fence.light();
            race.light_saw.store_release(race.second.load_acquire());
            race.light_round.store_release(round);
            race.reported.notify_one(thread_ctx);
        }
    };
    auto heavy = [&race, &fence](auto const& thread_ctx) noexcept {
        for (std::uint32_t round = 1; round <= kRounds; ++round) {
            race.first.store_release(0);
            race.second.store_release(0);
            race.open_round.store_release(round);
            race.opened.notify_one(thread_ctx);
            race.second.store_release(1);
            fence.heavy();
            std::uint32_t const heavy_saw = race.first.load_acquire();
            ::fixy::concurrent::wait_for<WaitPolicy>(thread_ctx, race.reported, [&race, round]() noexcept {
                return race.light_round.load_acquire() == round;
            });
            if (heavy_saw == 0 && race.light_saw.load_acquire() == 0) static_cast<void>(race.lost.fetch_add_acq_rel(1));
        }
    };
    ::fixy::thread::run_joined(::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, std::move(light),
                               std::move(heavy))
        .expect("the test starts the two threads of the race");
    return race.lost.load_acquire();
}

// A late fence mints with no registration, so its expedited kind is not ready and
// its heavy side ends the process.  A registration makes each copy of it ready,
// and the heavy side then runs.  The fenced kind is ready at once.  This is the
// first test of the process, because a registration holds for its whole life.
void test_a_late_fence_waits_for_the_registration() {
    const RaceCtx ctx{eff::testing::bg()};
    CRUCIBLE_FATAL_INVARIANT(::fixy::concurrent::mint_fenced_fence(ctx).is_ready());
    ::fixy::concurrent::AsymmetricFence const late = ::fixy::concurrent::mint_late_asymmetric_fence(ctx);
    if (late.kind() == ::fixy::concurrent::FenceKind::fenced) {
        CRUCIBLE_FATAL_INVARIANT(late.is_ready());
        ::fixy::check::pass(kTestRunner, "the host has no expedited barrier, so a late fence is fenced and ready\n");
        return;
    }
    CRUCIBLE_FATAL_INVARIANT(!late.is_ready());
    late.light();
    ::fixy::check::expect_dies(
        kTestRunner, [&late]() noexcept { late.heavy(); }, "runs after the registration of the process");
    CRUCIBLE_FATAL_INVARIANT(::fixy::membarrier::mint_expedited_barrier(ctx).is_ok());
    CRUCIBLE_FATAL_INVARIANT(late.is_ready());
    late.heavy();
    CRUCIBLE_FATAL_INVARIANT(::fixy::concurrent::mint_late_asymmetric_fence(ctx).is_ready());
    CRUCIBLE_FATAL_INVARIANT(lost_orders(late) == 0);
    ::fixy::check::pass(kTestRunner, "a late fence is ready after the registration, and its race keeps the order\n");
}

// The mint gives the expedited kind on a kernel that registers the process,
// and the barrier runs.  A second mint registers no more and gives the same
// kind.
void test_the_host_gives_a_kind() {
    const RaceCtx ctx{eff::testing::bg()};
    ::fixy::concurrent::AsymmetricFence const first = ::fixy::concurrent::mint_asymmetric_fence(ctx);
    ::fixy::concurrent::AsymmetricFence const second = ::fixy::concurrent::mint_asymmetric_fence(ctx);
    CRUCIBLE_FATAL_INVARIANT(first.kind() == second.kind());
    first.heavy();
    second.heavy();
    if (first.kind() == ::fixy::concurrent::FenceKind::expedited) {
        ::fixy::check::pass(kTestRunner, "the host gives the expedited kind to each mint, and its heavy side runs\n");
    } else {
        ::fixy::check::pass(kTestRunner, "the host gives the fenced kind to each mint, and its heavy side runs\n");
    }
}

// No round of the race on the kind of the host loses the order.
void test_the_kind_of_the_host_keeps_the_order() {
    const RaceCtx ctx{eff::testing::bg()};
    ::fixy::concurrent::AsymmetricFence const fence = ::fixy::concurrent::mint_asymmetric_fence(ctx);
    CRUCIBLE_FATAL_INVARIANT(lost_orders(fence) == 0);
    ::fixy::check::pass(kTestRunner, "{} rounds of the race on the kind of the host keep the order\n", kRounds);
}

// No round of the race on the fenced kind loses the order.
void test_the_fenced_kind_keeps_the_order() {
    const RaceCtx ctx{eff::testing::bg()};
    ::fixy::concurrent::AsymmetricFence const fence = ::fixy::concurrent::mint_fenced_fence(ctx);
    CRUCIBLE_FATAL_INVARIANT(fence.kind() == ::fixy::concurrent::FenceKind::fenced);
    CRUCIBLE_FATAL_INVARIANT(lost_orders(fence) == 0);
    ::fixy::check::pass(kTestRunner, "{} rounds of the race on the fenced kind keep the order\n", kRounds);
}

}  // namespace

int main() {
    test_a_late_fence_waits_for_the_registration();
    test_the_host_gives_a_kind();
    test_the_kind_of_the_host_keeps_the_order();
    test_the_fenced_kind_keeps_the_order();
    return 0;
}
