// A SlotCount<T, Align> takes an alignment of at least the alignment of T.
// Slots of 8-byte words at an alignment of 4 would put a word off its
// alignment, so the count names no type, and a door that takes one does not
// compile.

#include <foundation/alloc/Layout.h>

#include <cstddef>
#include <cstdint>

[[nodiscard]] std::size_t raw_of(::foundation::alloc::SlotCount<std::uint64_t, 4> const& count) noexcept;

int main() { return 0; }
