// Layout::of_array<T, Count>() takes a count of at least one object.  Zero
// objects have no bytes, so the constant layout of none does not compile.

#include <foundation/alloc/Layout.h>

#include <cstdint>

int main() {
    auto const layout = ::foundation::alloc::Layout::of_array<std::uint64_t, 0>();
    return static_cast<int>(layout.bytes().raw());
}
