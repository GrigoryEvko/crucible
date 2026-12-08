// A body of the element door with_element of a FixedArray calls the door of
// the same array again, for the same element.  The door with no key gives an
// element that two threads can write at the same time, and it calls its body
// through the arm gate call_arm.  So a body that reaches a writer of the array
// does not compile.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>

using Counter = ::foundation::core::Atomic<int>;

int main() {
    ::foundation::core::FixedArray<Counter, 4> array{};
    array.with_element(::foundation::core::index<0>(), [&array](Counter& first) noexcept {
        array.with_element(::foundation::core::index<0>(),
                           [&first](Counter& second) noexcept { second.store_release(first.load_acquire() + 1); });
        first.store_release(2);
    });
    return array.at(::foundation::core::index<0>()).load_acquire();
}
