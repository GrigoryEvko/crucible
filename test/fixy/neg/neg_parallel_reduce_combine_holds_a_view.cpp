// The combine of reduce_by_tree_in_parallel holds a View of the partials, which
// the ranges write (rule 9 of foundation/Closure.h).  The combine is a capture
// of the body of the ranges, so the grain loop of the form refuses it.

#include "../parallel_loop_rig.h"

#include <fixy/concurrent/ParallelTree.h>

namespace {

namespace rig = ::parallel_loop_rig;

struct AddsTheFirstPartial {
    ::fixy::View<rig::Word const> partials;

    [[nodiscard]] rig::Word operator()(rig::Word const& left, rig::Word const& right) const noexcept {
        return left + right + *partials.get(0).expect("the run has an element");
    }
};

}  // namespace

int main() {
    rig::BgCtx const ctx{rig::eff::testing::bg()};
    ::fixy::HeapArray<rig::Word> const items = rig::make_items();
    ::fixy::View<rig::Word const> const elements{items.view()};
    ::fixy::HeapArray<rig::Word> slots =
        ::fixy::mint_heap_array(rig::eff::testing::test().alloc, ::fixy::ElementCount{1}, rig::Word{0});
    slots = ::fixy::with_region<rig::Written>(std::move(slots), [&ctx, elements](auto region) noexcept {
        ::fixy::spawn::WaitingParts const parts = ::fixy::spawn::waiting_parts();
        AddsTheFirstPartial const combine{::fixy::mint_borrowed(region)};
        auto reduced = ::fixy::concurrent::reduce_by_tree_in_parallel<rig::kShards>(ctx, parts, elements,
                                                                                    std::move(region), combine);
        static_cast<void>(reduced.value);
        return std::move(reduced.partials);
    });
    return 0;
}
