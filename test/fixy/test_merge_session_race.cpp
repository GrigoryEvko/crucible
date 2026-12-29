// Sessions over the ends of a merge channel, with each producer on a thread of its own (the exit of
// a merge channel of fixy/channels/SubstrateSessionBridge.h).  test_merge_session holds the walks on
// one thread.
//
//   race_to_the_exit   Each producer runs its session on a thread of its own.
//   race_the_joins     Each thread owns a pool and lets producers join in turn, each with a session.
//
// The consumer runs its session at the same time.  It gets each item one time, in the order of its
// producer, and then it takes its exit.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ProducerPool.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include "merge_session_rig.h"
#include "slot_rig.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::merge_session_rig::Item;
using ::merge_session_rig::kAlloc;
using ::merge_session_rig::kTest;
using ::merge_session_rig::receive_each;
using ::merge_session_rig::send_each;
using ::slot_rig::WorkerCtx;

// Counts the items of a race, and whether those of each producer come in their order.  An item holds
// its producer above kItemsEach and its place below.
constexpr Item kItemsEach = 200;
constexpr std::size_t kMostSenders = 64;
class Arrivals final {
    ::fixy::FixedArray<Item, kMostSenders> next_{};
    Item count_ = 0;

public:
    void take(Item item) noexcept {
        auto const sender = ::fixy::Index<kMostSenders>::check(item / kItemsEach).expect("an item names its sender");
        CRUCIBLE_TEST_ASSERT(kTest, item % kItemsEach == next_.at(sender));
        next_.set(sender, next_.at(sender) + 1);
        ++count_;
    }
    [[nodiscard]] Item count() const noexcept { return count_; }
};

// The body of the consumer of a race.
template <class Consumer>
[[nodiscard]] Item count_to_the_exit(WorkerCtx const& ctx, Consumer consumer) noexcept {
    Arrivals arrivals{};
    static_cast<void>(receive_each(ctx, std::move(consumer), [&arrivals](Item item) noexcept { arrivals.take(item); }));
    return arrivals.count();
}

void race_to_the_exit(std::uint32_t senders) noexcept {
    using Shape = c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{15}>;
    WorkerCtx const ctx{eff::testing::bg()};
    Item const count = c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::check(senders).expect("the race has 1 to 15 senders"),
        [&ctx](auto&, auto consumer, auto producers) noexcept {
            auto const send = [](::fixy::thread::BesideIndex index, auto producer, auto const& own_ctx) noexcept {
                return send_each(own_ctx, std::move(producer), index.raw() * kItemsEach, kItemsEach);
            };
            auto receive = [&ctx, own = std::move(consumer)]() mutable noexcept {
                return count_to_the_exit(ctx, std::move(own));
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(producers), send,
                                                     std::move(receive))
                .match([](Item received) noexcept { return received; },
                       [](auto /*refusal*/) noexcept -> Item { ::fixy::fatal("the door starts each sender"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, count == senders * kItemsEach);
}

// Four threads own a pool each and let eight producers join in turn, through two lanes.
void race_the_joins() noexcept {
    using Shape = c::Late<c::MergeOf<Item, c::LaneCells{4}, c::LaneCount{8}>>;
    constexpr std::size_t kThreads = 4;
    constexpr Item kJoins = 8;
    WorkerCtx const ctx{eff::testing::bg()};
    constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;
    Item const count = c::mint_merge<Shape>(
        kAlloc, Shape::producer_count::constant<0, 2>(),
        [&ctx](auto&, auto consumer, auto producers, auto pool) noexcept {
            std::move(producers).expect_empty("the channel starts with no producer");
            ::fixy::FixedList<std::remove_cvref_t<decltype(pool.split())>, kThreads> pools{};
            for (std::size_t thread = 0; thread < kThreads; ++thread)
                static_cast<void>(pools.append(pool.split()).expect("the list has a place for each thread"));
            static_cast<void>(std::move(pool).close());
            auto const join = [](::fixy::thread::BesideIndex index, auto own_pool, auto const& own_ctx) noexcept {
                for (Item joined = 0; joined < kJoins;) {
                    own_pool.open(kNondet).match(
                        [&own_ctx, &joined, index](auto producer) noexcept {
                            Item const sender = index.raw() * kJoins + joined;
                            static_cast<void>(send_each(own_ctx, std::move(producer), sender * kItemsEach, kItemsEach));
                            ++joined;
                        },
                        []() noexcept { CRUCIBLE_SPIN_PAUSE; });
                }
                return std::move(own_pool).close();
            };
            auto receive = [&ctx, own = std::move(consumer)]() mutable noexcept {
                return count_to_the_exit(ctx, std::move(own));
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(pools), join,
                                                     std::move(receive))
                .match([](Item received) noexcept { return received; },
                       [](auto /*refusal*/) noexcept -> Item { ::fixy::fatal("the door starts each thread"); });
        });
    CRUCIBLE_TEST_ASSERT(kTest, count == kThreads * kJoins * kItemsEach);
}

}  // namespace

int main() {
    for (std::uint32_t round = 0; round < 20; ++round) {
        for (std::uint32_t const senders : ::fixy::FixedArray<std::uint32_t, 3>{1, 3, 15})
            race_to_the_exit(senders);
        race_the_joins();
    }
    ::fixy::check::pass(kTest, "test_merge_session_race: PASSED\n");
    return 0;
}
