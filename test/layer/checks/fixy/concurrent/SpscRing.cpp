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

// The lines of the ring: the head, the copies of the producer, the tail, the
// copies of the consumer, and then the cells to the end of their last line.
// Each pad names the bytes after the values of its line, so the ring holds no
// padding byte, and a list of many rings compiles.
template <class Ring>
inline constexpr bool has_no_padding_byte = ::foundation::core::PaddedListFits<Ring, 4096>;

// The cells end at the end of a line, so no tail pad follows them: 16 cells of
// a value whose size divides the line, and 16 cells of one whose size does not.
static_assert(sizeof(SpscRing<std::uint32_t, 16>) == 5 * 64 && has_no_padding_byte<SpscRing<std::uint32_t, 16>>);
static_assert(sizeof(SpscRing<Triple, 16>) == 7 * 64 && has_no_padding_byte<SpscRing<Triple, 16>>);
static_assert(sizeof(SpscRing<std::uint64_t, 256>) == 36 * 64 && has_no_padding_byte<SpscRing<std::uint64_t, 256>>);

// The cells end inside a line, so a tail pad fills it: 8 cells of a value whose
// size divides the line, and 4 cells of one whose size does not.
static_assert(sizeof(SpscRing<std::uint32_t, 8>) == 5 * 64 && has_no_padding_byte<SpscRing<std::uint32_t, 8>>);
static_assert(sizeof(SpscRing<Triple, 4>) == 5 * 64 && has_no_padding_byte<SpscRing<Triple, 4>>);
static_assert(sizeof(SpscRing<std::uint8_t, 1>) == 5 * 64 && has_no_padding_byte<SpscRing<std::uint8_t, 1>>);

}  // namespace detail::spsc_ring_checks

}  // namespace fixy::concurrent
