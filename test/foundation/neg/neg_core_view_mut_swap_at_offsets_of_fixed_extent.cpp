// A body gives two offsets to swap_at for a ViewMut of a fixed extent.  No
// type proves an offset below the extent, so that form takes two proven
// indexes, and a position from data takes the check of an Index first.

#include <foundation/core/Array.h>

int main() {
    auto [array, key] = ::foundation::core::mint_keyed_owner(::foundation::core::fixed_array_owner<int, 4>,
                                                             ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    array.with_mut(key, [](auto out) noexcept {
        swap_at(out, ::foundation::core::ElementCount{0}, ::foundation::core::ElementCount{3});
    });
    return 0;
}
