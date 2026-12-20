// SlotCount<T, Align>::constant<Count>() takes a count of at least one slot.
// No slot has no layout, so the constant count of zero does not compile.

#include <foundation/alloc/Layout.h>

#include <cstdint>

int main() {
    auto const count = ::foundation::alloc::SlotCount<std::uint64_t>::constant<0>();
    return static_cast<int>(count.raw());
}
