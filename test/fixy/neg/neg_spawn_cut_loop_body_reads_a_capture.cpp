// A body of for_each_cut reads a run of its caller through a capture by a
// const reference.  A second range can write that run while the body reads
// it, so rule 9 of foundation/Closure.h refuses the capture before any call,
// and the text tells the caller to give the run in windows() (design note 8
// of fixy/concurrent/Spawn.h).

#include "../parallel_loop_rig.h"

#include <foundation/core/Quantity.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <utility>

namespace rig = ::parallel_loop_rig;

int main() {
    rig::BgCtx const ctx{rig::eff::testing::bg()};
    ::fixy::HeapArray<rig::Word> const items = rig::make_items();
    ::fixy::View<rig::Word const> const read{items.view()};
    ::fixy::HeapArray<rig::Word> written = rig::make_items();
    written = ::fixy::with_mut(std::move(written), [&ctx, &read](auto out) noexcept {
        std::size_t const units = out.size();
        static_cast<void>(::fixy::spawn::for_each_cut(
            ctx, ::fixy::spawn::waiting_parts(::fixy::concurrent::RangeCount{2}),
            ::fixy::concurrent::WorkBudget{.read_bytes = 64},
            ::foundation::core::GrainPlan<1>{::foundation::core::ElementCount{units}},
            ::fixy::spawn::cuts(std::move(out)), ::fixy::spawn::windows(), [&read](auto part) noexcept {
                static_cast<void>(part);
                static_cast<void>(read);
            }));
    });
    return 0;
}
