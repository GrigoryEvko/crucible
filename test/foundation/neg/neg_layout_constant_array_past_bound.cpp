// Layout::of_array<T, Count>() takes at most kMostLayoutObjects<T> objects.
// One object more passes kMaxBlockBytes with the storage of the layout, so
// the constant layout does not compile.

#include <foundation/alloc/Layout.h>

#include <cstdint>

int main() {
    constexpr std::size_t kPastBound = ::foundation::alloc::kMostLayoutObjects<std::uint64_t> + 1;
    auto const layout = ::foundation::alloc::Layout::of_array<std::uint64_t, kPastBound>();
    return static_cast<int>(layout.bytes().raw());
}
