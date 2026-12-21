// The combine of reduce_segments_by_tree keeps a Ref of an operand in a local
// of a helper that the frame body calls.  An operand can be a partial value
// of the tree, which ends in the door, so the kept Ref would name an object
// that no longer exists.  The store twin of the door (StoringTreeCombine of
// foundation/core/Reduce.h) refuses the combine with its reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <utility>

namespace {

template <class Out>
bool reduce_and_keep(::foundation::core::View<int const> elements, ::foundation::core::View<std::size_t const> offsets,
                     Out out) noexcept {
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const keeping_combine = [&kept](int const& left, int const& right) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(left)));
        return left + right;
    };
    bool const is_reduced =
        ::foundation::core::reduce_segments_by_tree(elements, offsets, std::move(out), 0, keeping_combine).is_ok();
    return is_reduced && kept.is_some();
}

}  // namespace

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<int, 4> const elements{1, 2, 3, 4};
    core::FixedArray<std::size_t, 3> const offsets{0, 2, 4};
    auto sums =
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<2>(), 0);
    bool is_kept = false;
    sums = core::with_mut(std::move(sums), [&](auto out) noexcept {
        is_kept = reduce_and_keep(core::View<int const>{elements.view()}, core::View<std::size_t const>{offsets.view()},
                                  std::move(out));
    });
    return is_kept ? 0 : 1;
}
