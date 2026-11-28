// A body asks swap_at to exchange two elements of a const ViewMut.  A const
// ViewMut writes nothing, so it exchanges no elements.

#include <foundation/core/Array.h>

int main() {
    auto [array, key] = ::foundation::core::mint_keyed_owner(::foundation::core::fixed_array_owner<int, 4>,
                                                             ::foundation::core::FixedArray<int, 4>{1, 2, 3, 4});
    array.with_mut(key, [](auto out) noexcept {
        auto const& reader = out;
        swap_at(reader, ::foundation::core::index<0>(), ::foundation::core::index<3>());
    });
    return 0;
}
