// The element door with arguments of a FixedArray gives each argument to the
// body.  The caller gives the same array as an argument, and the body opens a
// second door of it for the same element.  The gate of the arguments judges by
// type, so it refuses an argument that is a writer of an array of the type of
// the receiver.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>

using Counter = ::foundation::core::Atomic<int>;
using Counters = ::foundation::core::FixedArray<Counter, 4>;

int main() {
    Counters array{};
    array.with_element(
        ::foundation::core::index<0>(),
        [](Counter& first, Counters& again) noexcept {
            again.with_element(::foundation::core::index<0>(),
                               [](Counter& second) noexcept { second.store_release(1); });
            first.store_release(2);
        },
        array);
    return array.at(::foundation::core::index<0>()).load_acquire();
}
