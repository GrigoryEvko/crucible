// A body of for_each_grain_range keeps the lent range of its grains in an
// Option of its caller, through a capture by reference.  The type of the
// range names the brand of the slots of the caller, so the caller can spell
// it, and the caller would hold a second writer of the slots after the loop.
// Rule 9 of foundation/Closure.h refuses the capture of the body before any
// call (design note 7 of fixy/concurrent/Spawn.h).

#include "../parallel_loop_rig.h"

#include <foundation/core/Choice.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>

#include <type_traits>
#include <utility>

namespace rig = ::parallel_loop_rig;

int main() {
    rig::BgCtx const ctx{rig::eff::testing::bg()};
    ::fixy::HeapArray<rig::Word> const items = rig::make_items();
    ::fixy::View<rig::Word const> const run{items.view()};
    ::fixy::HeapArray<rig::Word> slots =
        ::fixy::mint_heap_array(rig::eff::testing::test().alloc, ::fixy::ElementCount{1}, rig::Word{0});
    slots = ::fixy::with_mut(std::move(slots), [&ctx, run](auto out) noexcept {
        using Range =
            ::foundation::core::GrainRange<::foundation::core::GrainInputs::Run, rig::kCount, rig::Word,
                                           ::foundation::core::ViewMut<rig::Word, typename decltype(out)::brand_type>>;
        ::foundation::core::Option<Range> kept{::foundation::core::none};
        static_cast<void>(::fixy::spawn::for_each_grain_range<::fixy::spawn::BodyCoupling::Independent, rig::kShards,
                                                              ::foundation::core::GrainInputs::Run>(
            ctx, ::fixy::concurrent::WorkBudget{.read_bytes = 64},
            ::foundation::core::GrainPlan<rig::kCount>{::foundation::core::ElementCount{run.size()}}, run,
            std::move(out), ::fixy::spawn::cuts(), [&kept](auto range) noexcept {
                if constexpr (std::is_same_v<decltype(range), Range>) {
                    kept = ::foundation::core::Option<Range>::some(std::move(range));
                }
            }));
    });
    return 0;
}
