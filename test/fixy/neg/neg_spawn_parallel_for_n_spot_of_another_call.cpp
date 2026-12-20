// Negative-compile test. This file must fail to compile.
//
// The ShardSpot of a shard of mint_parallel_for_n names the split of its call,
// so the place of a shard of one call is no place of a shard of another split.
// A body that takes the place of its shard as the place of a shard of another
// split does not compile.
//
// Expected diagnostic: no conversion from the ShardSpot of the split of the
// call to the ShardSpot of the other split.

#include "../parallel_loop_rig.h"

namespace rig = parallel_loop_rig;

namespace {

// The name of another split.
struct OtherSplit final {};

}  // namespace

int main() {
    rig::BgCtx const ctx{rig::eff::testing::bg()};
    ::fixy::HeapArray<rig::Word> items = rig::make_items();
    items = ::fixy::with_region<rig::Written>(std::move(items), [&ctx](auto region) noexcept {
        return ::fixy::spawn::mint_parallel_for_n(
            ctx, ::fixy::spawn::waiting_parts(), ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
            ::fixy::spawn::ShardCount{2}, ::fixy::spawn::reads(), [](auto shard, auto spot) noexcept {
                ::fixy::spawn::ShardSpot<OtherSplit> const other = spot;
                static_cast<void>(other);
                static_cast<void>(shard);
            });
    });
    return 0;
}
