// The output of a range of grains holds values of the elements of its run.
// A run of float with partials of double gives no range, because the tree of
// a grain is a float, and a wider output would hide the rounding of the tree.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Reduce.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<float, 6> const elements{1, 2, 3, 4, 5, 6};
    auto partials = core::mint_keyed(core::fixed_array_owner<double, 3>, core::FixedArray<double, 3>{});
    partials.with_mut([&elements](auto out) noexcept {
        core::sum_grains_by_tree(
            core::mint_grain_range<2>(core::View<float const>{elements.view()}, core::GrainId{0}, std::move(out))
                .expect("the three grains"));
    });
    return 0;
}
