// HeapCount<T, Align>::constant<Count>() takes at most the most objects of T
// that a layout at the alignment holds: 2^37 - 1 words of eight bytes in the
// largest layout of 1 TiB.  The constant count of 2^40 words does not
// compile.

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>

int main() {
    auto const count = ::foundation::core::HeapCount<std::uint64_t>::constant<std::size_t{1} << 40>();
    return static_cast<int>(count.raw());
}
