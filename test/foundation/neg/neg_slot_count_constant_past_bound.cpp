// SlotCount<T, Align>::constant<Count>() takes at most kMostSlots slots.  One
// slot more passes kMaxBlockBytes with the storage of the layout, so the
// constant count does not compile.

#include <foundation/alloc/Layout.h>

#include <cstdint>

int main() {
    using Words = ::foundation::alloc::SlotCount<std::uint64_t>;
    auto const count = Words::constant<Words::kMostSlots + 1>();
    return static_cast<int>(count.raw());
}
