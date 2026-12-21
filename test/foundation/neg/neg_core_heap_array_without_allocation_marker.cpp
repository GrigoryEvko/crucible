// mint_heap_array takes the allocation capability first, so each heap
// allocation shows at its call.  A different capability tag fails the gate.

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

int main() {
    auto numbers = ::foundation::core::mint_heap_array(::foundation::effects::testing::test().io,
                                                       ::foundation::core::HeapCount<int>::constant<4>(), 1);
    return static_cast<int>(numbers.size());
}
