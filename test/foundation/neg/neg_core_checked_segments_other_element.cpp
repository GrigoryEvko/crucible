// The output of the checked segments holds values of the elements of their
// run.  A run of float with sums of double gives no segments, because the tree
// of a segment is a float, and a wider output would hide the rounding of the
// tree.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Reduce.h>

#include <cstddef>
#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<float, 6> const elements{1, 2, 3, 4, 5, 6};
    core::FixedArray<std::size_t, 3> const offsets{0, 2, 6};
    auto sums = core::mint_keyed(core::fixed_array_owner<double, 2>, core::FixedArray<double, 2>{});
    sums.with_mut([&elements, &offsets](auto out) noexcept {
        core::sum_segments_by_tree(core::mint_checked_segments(core::View<float const>{elements.view()},
                                                               core::View<std::size_t const>{offsets.view()},
                                                               std::move(out))
                                       .expect("two segments"));
    });
    return 0;
}
