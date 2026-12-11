// The compile-time checks of foundation/alloc/ReservedRing.h.

#include <foundation/alloc/ReservedRing.h>

#include <cstdint>
#include <type_traits>

namespace foundation::alloc::reserved_ring_checks {

struct Owner {};

struct PlainRecord {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
};

struct CountedRecord {
    std::uint64_t value = 0;
    ~CountedRecord() { value = 0; }
};

struct alignas(8192) WideRecord {
    std::uint64_t value = 0;
};

// A record is a mutable object with no destructor, at most at the alignment
// of a page.
static_assert(ReservedRingElement<PlainRecord>);
static_assert(ReservedRingElement<std::uint64_t>);
static_assert(!ReservedRingElement<PlainRecord const>);
static_assert(!ReservedRingElement<CountedRecord>);
static_assert(!ReservedRingElement<WideRecord>);

// A ring moves, and does not copy.
using Ring = ReservedRing<PlainRecord, Owner>;
static_assert(std::is_nothrow_move_constructible_v<Ring>);
static_assert(!std::is_copy_constructible_v<Ring> && !std::is_copy_assignable_v<Ring>);
static_assert(!std::is_move_assignable_v<Ring>);

// No door gives a ring but the mint.
static_assert(!std::is_default_constructible_v<Ring>);

}  // namespace foundation::alloc::reserved_ring_checks
