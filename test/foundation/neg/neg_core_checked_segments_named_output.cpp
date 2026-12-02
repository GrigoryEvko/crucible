// The checked segments are the one writer of their output.  A named output
// stays with its holder, so the holder would keep a second writer of the sums
// of the segments.  mint_checked_segments takes the output only by move.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Reduce.h>

#include <cstddef>
#include <utility>

int main() {
    namespace core = ::foundation::core;
    core::FixedArray<float, 6> const elements{1, 2, 3, 4, 5, 6};
    core::FixedArray<std::size_t, 3> const offsets{0, 2, 6};
    auto sums = core::mint_keyed(core::fixed_array_owner<float, 2>, core::FixedArray<float, 2>{});
    sums.with_mut([&elements, &offsets](auto out) noexcept {
        core::sum_segments_by_tree(core::mint_checked_segments(core::View<float const>{elements.view()},
                                                               core::View<std::size_t const>{offsets.view()}, out)
                                       .expect("two segments"));
    });
    return 0;
}
