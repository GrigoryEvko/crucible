// A range of grains of a dot product is the one writer of its output.  A
// named output stays with its holder, so the holder would keep a second
// writer of the partials.  mint_product_grain_range takes the output only by
// move.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Product.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<float, 6> const left{1, 2, 3, 4, 5, 6};
    core::FixedArray<float, 6> const right{6, 5, 4, 3, 2, 1};
    auto partials = core::mint_keyed(core::fixed_array_owner<float, 3>, core::FixedArray<float, 3>{});
    partials.with_mut([&left, &right](auto out) noexcept {
        core::sum_product_grains_by_tree(core::mint_product_grain_range<2>(core::View<float const>{left.view()},
                                                                           core::View<float const>{right.view()},
                                                                           core::GrainId{0}, out)
                                             .expect("the three grains"));
    });
    return 0;
}
