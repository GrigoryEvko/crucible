// A scan range of grains is the one writer of its output.  A named output
// stays with its holder, so the holder would keep a second writer of the
// outputs of the grains.  mint_scan_grain_range takes the output only by
// move.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Scan.h>

#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<float, 6> const in{1, 2, 3, 4, 5, 6};
    core::FixedArray<float, 3> const carries{0, 3, 10};
    auto outputs = core::mint_keyed(core::fixed_array_owner<float, 6>, core::FixedArray<float, 6>{});
    outputs.with_mut([&in, &carries](auto out) noexcept {
        core::scan_inclusive_sum_grains(
            core::mint_scan_grain_range<2>(core::View<float const>{in.view()}, core::GrainId{0},
                                           core::side_as<core::side::Carries>(core::View<float const>{carries.view()}),
                                           out)
                .expect("the three grains"));
    });
    return 0;
}
