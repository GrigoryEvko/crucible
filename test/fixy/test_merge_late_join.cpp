// Tests of the pool of a plain merge channel (fixy/concurrent/ProducerPool.h), for values and for
// Boxes.  late_join_rig.h names its walks and its race.  Beside them, each door of a pool ends the
// process after the close of the pool, so no producer and no second pool comes from it.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include "late_join_rig.h"

#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace rig = ::late_join_rig;

enum class SpentPoolUse : std::uint8_t {
    split,
    open,
    withdraw,
    second_close,
};

// A holder of a pool that uses the pool after its close.  No rule reads the member of a holder, so
// the pool is its own guard.
template <class Pool>
struct SpentPoolHolder final {
    Pool pool;

    void close_the_pool() && noexcept { static_cast<void>(std::move(pool).close()); }

    template <SpentPoolUse Attack>
    void use_the_spent_pool() && noexcept {
        std::move(*this).close_the_pool();
        if constexpr (Attack == SpentPoolUse::split) {
            auto child = pool.split();
            static_cast<void>(std::move(child).close());
        } else if constexpr (Attack == SpentPoolUse::open) {
            pool.open(rig::kNondet).expect_none("the pool is spent");
        } else if constexpr (Attack == SpentPoolUse::withdraw) {
            std::move(pool).withdraw().match(
                [](typename Pool::AtRest rest) noexcept { static_cast<void>(std::move(rest).give_back().close()); },
                [](Pool same) noexcept { static_cast<void>(std::move(same).close()); });
        } else {
            static_cast<void>(std::move(pool).close());
        }
    }
};

template <SpentPoolUse Attack>
void use_a_spent_pool() {
    using Shape = c::Late<c::MergeOf<int, c::LaneCells{4}, c::LaneCount{1}>>;
    auto attack = [](auto&, auto consumer, auto producers, auto pool) noexcept {
        std::move(producers).expect_empty("the channel starts with no producer");
        static_cast<void>(std::move(consumer).close());
        SpentPoolHolder holder{std::move(pool)};
        std::move(holder).template use_the_spent_pool<Attack>();
    };
    static_cast<void>(c::mint_merge<Shape>(::foundation::effects::testing::test().alloc,
                                           Shape::producer_count::constant<0, 1>(), attack));
}

}  // namespace

int main() {
    // The children start while the test has one thread.
    constexpr ::fixy::TextView kNoChannel{"foundation: fatal invariant failed: channel_ != nullptr"};
    ::fixy::check::expect_dies(rig::kTest, use_a_spent_pool<SpentPoolUse::split>, kNoChannel);
    ::fixy::check::expect_dies(rig::kTest, use_a_spent_pool<SpentPoolUse::open>, kNoChannel);
    ::fixy::check::expect_dies(rig::kTest, use_a_spent_pool<SpentPoolUse::withdraw>, kNoChannel);
    ::fixy::check::expect_dies(rig::kTest, use_a_spent_pool<SpentPoolUse::second_close>, kNoChannel);
    rig::run_each_test<c::Late<c::MergeOf<rig::Item, rig::kCells, rig::kMostLanes>>,
                       c::Late<c::MergeOf<rig::Box, rig::kCells, rig::kMostLanes>>>();
    ::fixy::check::pass(rig::kTest, "test_merge_late_join: PASSED\n");
    return 0;
}
