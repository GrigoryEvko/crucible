// The element door with arguments of a FixedArray gives each argument to the
// body.  A local closure captures the array and opens a door of it, the
// caller gives that closure as an argument, and the body calls it.  The gate
// of the arguments walks into the closure and refuses the call.

#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>

using Counter = ::foundation::core::Atomic<int>;
using Counters = ::foundation::core::FixedArray<Counter, 4>;

int main() {
    Counters array{};
    auto touch = [&array]() noexcept {
        array.with_element(::foundation::core::index<1>(), [](Counter& other) noexcept { other.store_release(3); });
    };
    array.with_element(
        ::foundation::core::index<0>(),
        [](Counter& first, auto& again) noexcept {
            again();
            first.store_release(2);
        },
        touch);
    return array.at(::foundation::core::index<0>()).load_acquire();
}
