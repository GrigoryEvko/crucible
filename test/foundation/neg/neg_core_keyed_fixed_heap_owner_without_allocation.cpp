// The maker of a FixedHeapArray takes the allocation capability first of its
// arguments.  Another capability is no allocation marker, so the maker builds
// no owner for a holder, and the mint of a holder has no match for it.

#include <foundation/core/FixedHeapArray.h>
#include <foundation/core/Keyed.h>
#include <foundation/effects/Effect.h>

int main() {
    auto words = ::foundation::core::mint_keyed(::foundation::core::fixed_heap_array_owner<int, 4>,
                                                ::foundation::effects::testing::test().io, 3);
    return words.read(::foundation::core::index<0>());
}
