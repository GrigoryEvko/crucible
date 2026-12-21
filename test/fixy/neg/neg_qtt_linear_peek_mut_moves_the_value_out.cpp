// A caller takes a mutable reference to the value of a Linear, and moves the
// value out through it with no consume.  The Linear would then hold a
// moved-from value, its tracker would read it as live, and its consume would
// give that value out.  So a Linear has no mutable door: the value leaves
// only through consume.
//
// The payload is a HeapArray, an owner that moves and does not copy, so the
// move would leave the array of the Linear with no element.

#include <fixy/Qtt.h>

#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

int main() {
    namespace core = ::foundation::core;
    using Words = core::HeapArray<int>;
    auto held = ::fixy::mint_linear<Words>(
        core::mint_heap_array(::foundation::effects::testing::test().alloc, core::HeapCount<int>::constant<4>(), 1));
    Words taken = static_cast<Words&&>(held.peek_mut());
    Words hollow = static_cast<::fixy::Linear<Words>&&>(held).consume();
    return taken.size() == 4 && hollow.size() == 0 ? 0 : 1;
}
