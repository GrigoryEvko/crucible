// The compile-time checks of fixy/concurrent/SpscRing.h.

#include <fixy/concurrent/SpscRing.h>

#include <foundation/core/Scalar.h>

#include <cstdint>

namespace fixy::concurrent {

namespace detail::spsc_ring_checks {

// A value of 12 bytes, whose size does not divide the line.
struct Triple final {
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t third = 0;
};

// The owner of the rings of the checks (the proofs).  Each ring names an owner
// class, so a ring of a void owner names no type.
struct CheckOwner final {};
template <class Owner>
concept NamesSpscRingOf = requires { typename SpscRing<int, 8, Owner>; };
static_assert(NamesSpscRingOf<CheckOwner> && !NamesSpscRingOf<void> && !NamesSpscRingOf<int>);

// The lines of the ring: the head, the copies of the producer, the tail, one
// empty line, the copies of the consumer, and then the cells to the end of
// their last line.  Each pad names the bytes after the values of its line, so
// the ring holds no padding byte, and a list of many rings compiles.
template <class T, std::size_t Capacity>
using Ring = SpscRing<T, Capacity, CheckOwner>;
template <class R>
inline constexpr bool has_no_padding_byte = ::foundation::core::PaddedListFits<R, 4096>;

// The cells end at the end of a line, so no tail pad follows them: 16 cells of
// a value whose size divides the line, and 16 cells of one whose size does not.
static_assert(sizeof(Ring<std::uint32_t, 16>) == 6 * 64 && has_no_padding_byte<Ring<std::uint32_t, 16>>);
static_assert(sizeof(Ring<Triple, 16>) == 8 * 64 && has_no_padding_byte<Ring<Triple, 16>>);
static_assert(sizeof(Ring<std::uint64_t, 256>) == 37 * 64 && has_no_padding_byte<Ring<std::uint64_t, 256>>);

// The cells end inside a line, so a tail pad fills it: 8 cells of a value whose
// size divides the line, and 4 cells of one whose size does not.
static_assert(sizeof(Ring<std::uint32_t, 8>) == 6 * 64 && has_no_padding_byte<Ring<std::uint32_t, 8>>);
static_assert(sizeof(Ring<Triple, 4>) == 6 * 64 && has_no_padding_byte<Ring<Triple, 4>>);
static_assert(sizeof(Ring<std::uint8_t, 1>) == 6 * 64 && has_no_padding_byte<Ring<std::uint8_t, 1>>);

}  // namespace detail::spsc_ring_checks

}  // namespace fixy::concurrent
