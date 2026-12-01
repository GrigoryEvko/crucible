// A View of a dynamic extent can hold no element, so the door of a cyclic
// cursor gives an Option of the cursor for it, and no cursor.  A cursor from
// such a View, with no test of the Option, does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/CyclicCursor.h>

#include <cstdint>

int main() {
    foundation::core::FixedArray<std::uint64_t, 2> storage{};
    foundation::core::View<std::uint64_t const> const words = storage.view();
    foundation::core::CyclicCursor<std::uint64_t const> cursor =
        foundation::core::CyclicCursor<std::uint64_t const>::cycle_from(words);
    return static_cast<int>(cursor.count());
}
