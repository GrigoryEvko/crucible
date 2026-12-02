// The first grain of a range is a GrainId, the number of a grain in its run.
// A plain integer gives no range, so a count of elements, which a caller
// could give in its place, does not pass for the number of a grain.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Product.h>

#include <cstddef>
#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<float, 6> const left{1, 2, 3, 4, 5, 6};
    core::FixedArray<float, 6> const right{6, 5, 4, 3, 2, 1};
    auto partials = core::mint_keyed(core::fixed_array_owner<float, 3>, core::FixedArray<float, 3>{});
    partials.with_mut([&left, &right](auto out) noexcept {
        core::sum_product_grains_by_tree(core::mint_product_grain_range<2>(core::View<float const>{left.view()},
                                                                           core::View<float const>{right.view()},
                                                                           std::size_t{0}, std::move(out))
                                             .expect("the three grains"));
    });
    return 0;
}
