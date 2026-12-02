// A range of grains is the one writer of its output.  A named output stays
// with its holder, so the holder would keep a second writer of the partials
// of the range.  mint_grain_range takes the output only by move.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Reduce.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<float, 6> const elements{1, 2, 3, 4, 5, 6};
    auto partials = core::mint_keyed(core::fixed_array_owner<float, 3>, core::FixedArray<float, 3>{});
    partials.with_mut([&elements](auto out) noexcept {
        core::sum_grains_by_tree(
            core::mint_grain_range<2>(core::View<float const>{elements.view()}, core::GrainId{0}, out)
                .expect("the three grains"));
    });
    return 0;
}
