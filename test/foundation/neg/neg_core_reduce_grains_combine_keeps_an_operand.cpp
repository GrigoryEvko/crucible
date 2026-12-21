// The combine of reduce_grains_by_tree keeps a Ref of an operand in a local of
// a helper that the frame body calls.  An operand can be a partial value of
// the tree of a grain, which ends in the door, so the kept Ref would name an
// object that no longer exists.  The store twin of the door
// (StoringTreeCombine of foundation/core/Reduce.h) refuses the combine with
// its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <utility>

namespace {

template <class Out>
bool reduce_and_keep(::foundation::core::View<int const> elements, Out out) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const keeping_combine = [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left + right;
    };
    ::foundation::core::reduce_grains_by_tree(
        ::foundation::core::mint_grain_range<2>(elements, ::foundation::core::GrainId{0}, std::move(out))
            .expect("the two grains of the elements"),
        keeping_combine);
    return kept.is_some();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<int, 4> const elements{1, 2, 3, 4};
    auto partials =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<2>(), 0);
    bool is_kept = false;
    partials = core::with_mut(std::move(partials), [&](auto out) noexcept {
        is_kept = reduce_and_keep(core::View<int const>{elements.view()}, std::move(out));
    });
    return is_kept ? 0 : 1;
}
