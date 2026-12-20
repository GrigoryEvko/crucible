// Negative-compile test. This file must fail to compile.
//
// A body of mint_parallel_for_n keeps the run of its shard in an Option of its
// caller, through a capture by reference.  A second shard runs at the same
// time, and the caller would hold a writer of the run after the loop, so
// rule 9 of foundation/Closure.h refuses the capture before any call.
//
// Expected diagnostic: the closure check of the body refuses the capture of
// kept.

#include "../parallel_loop_rig.h"

namespace rig = parallel_loop_rig;

int main() {
    rig::BgCtx const ctx{rig::eff::testing::bg()};
    ::fixy::HeapArray<rig::Word> items = rig::make_items();
    items = ::fixy::with_region<rig::Written>(std::move(items), [&ctx](auto region) noexcept {
        ::fixy::Option<::fixy::View<rig::Word>> kept{::fixy::none};
        return ::fixy::spawn::mint_parallel_for_n(
            ctx, ::fixy::spawn::waiting_parts(), ::fixy::concurrent::WorkBudget{.read_bytes = 64}, std::move(region),
            ::fixy::spawn::ShardCount{2}, ::fixy::spawn::reads(), [&kept](auto shard, auto spot) noexcept {
                static_cast<void>(spot);
                static_cast<void>(shard);
                kept = ::fixy::Option<::fixy::View<rig::Word>>{::fixy::none};
            });
    });
    return 0;
}
