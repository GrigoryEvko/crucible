#pragma once

// The Scalar family: the bit operations of an unsigned value.
//
//   popcount(v)                     the number of one bits
//   countl_zero(v), countr_zero(v)  the zero bits above the highest one bit,
//                                   and the zero bits below the lowest one
//                                   bit.  For 0 each count is the width
//   countl_one(v), countr_one(v)    the same counts of the one bits
//   bit_width(v)                    the number of bits that hold v: 0 for 0
//   has_single_bit(v)               true when v is a power of two
//   bit_floor(v)                    the largest power of two that is not
//                                   more than v, and 0 for 0
//   bit_ceil(v)                     the smallest power of two that is not
//                                   less than v, or no value when T cannot
//                                   hold it
//   ilog2(v)                        the floor of the base-2 logarithm of
//                                   v, or no value for 0
//   align_up(v, a)                  the smallest multiple of a that is not
//                                   less than v, or no value when a is not
//                                   a power of two or T cannot hold it
//   strict_align_up(v, a)           the same multiple.  An a that is not a
//                                   power of two, and a multiple that T
//                                   cannot hold, end the process with a
//                                   report of v and a (the strict forms of
//                                   foundation/core/Arithmetic.h)
//   rotl(v, n), rotr(v, n)          the rotation by n modulo the width.  A
//                                   negative n turns the other way
//   low_mask<T>(n)                  the n low bits: 0 for n <= 0, and each
//                                   bit for n >= the width
//   byteswap(v)                     the bytes of an Integer in the opposite
//                                   sequence
//
// popcount is the POPCNT instruction from the level x86-64-v2 on and the CNT
// instruction on aarch64, and an inline SWAR form on each level below, with
// the same count, so no level calls the support library of GCC.  Its body
// reads the target, so it is in the target namespace of foundation/Platform.h.
//
// Each operation other than byteswap takes an UnsignedInteger, because the
// sign bit of a signed value has no meaning in a count or a rotation.  Each
// count is an int, as each count of the family, and no input gives an
// undefined result.  The zero counts use the builtins with a second
// argument, which is the result for 0, so the count of 0 has no branch.
//
// std::bit_ceil is undefined when T cannot hold the power.  bit_ceil gives
// no value in its place.  The logarithm of 0 has no value, so ilog2 of 0
// gives no value, and the count of each other value is an int.  align_up
// adds a - 1 and clears the low bits.  The add is checked, so a value near
// the maximum gives no value and not the small wrapped value that
// (v + a - 1) & ~(a - 1) gives.  std::rotl takes the count modulo the width
// too, and rotl here gives the same result for each count, also for the
// minimum of int.

#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Number.h>

#include <type_traits>

namespace foundation::core {

namespace detail {

// The count of the one bits of a word of 64 bits with no instruction for it
// (the popcount of a level with no POPCNT): the count of each pair of bits,
// of each nibble and of each byte in place, and one multiply that adds the
// eight counts of the bytes into the top byte.  It gives the count of the
// instruction for each word, so each level gives the same bits.
[[nodiscard]] constexpr int popcount_of_word_(std::uint64_t value) noexcept {
    std::uint64_t const pairs = value - ((value >> 1U) & 0x5555555555555555ULL);
    std::uint64_t const nibbles = (pairs & 0x3333333333333333ULL) + ((pairs >> 2U) & 0x3333333333333333ULL);
    std::uint64_t const bytes = (nibbles + (nibbles >> 4U)) & 0x0F0F0F0F0F0F0F0FULL;
    return static_cast<int>((bytes * 0x0101010101010101ULL) >> 56U);
}

}  // namespace detail

// The source of popcount reads the target, so it is in the target namespace
// of foundation/Platform.h, and a unit of each level keeps its own body.
inline namespace CRUCIBLE_SIMD_TARGET {

// The count of the one bits.  The step sse42 of the ladder of
// foundation/Platform.h, x86-64-v2, brings the POPCNT instruction, and each
// aarch64 target has its CNT instruction, so the builtin is one instruction
// there.  Each level below the step, such as x86-64 and the parse build of
// x86-64, takes the SWAR form of detail::popcount_of_word_, so no level calls
// __popcountdi2 of the support library of GCC.
template <UnsignedInteger T>
[[nodiscard]] constexpr int popcount(T value) noexcept {
#if defined(__SSE4_2__) || defined(__aarch64__)
    return __builtin_popcountg(value);
#else
    return detail::popcount_of_word_(static_cast<std::uint64_t>(value));
#endif
}

}  // namespace CRUCIBLE_SIMD_TARGET

template <UnsignedInteger T>
[[nodiscard]] constexpr int countl_zero(T value) noexcept {
    return __builtin_clzg(value, bits_of<T>);
}

template <UnsignedInteger T>
[[nodiscard]] constexpr int countr_zero(T value) noexcept {
    return __builtin_ctzg(value, bits_of<T>);
}

template <UnsignedInteger T>
[[nodiscard]] constexpr int countl_one(T value) noexcept {
    return countl_zero(static_cast<T>(~value));
}

template <UnsignedInteger T>
[[nodiscard]] constexpr int countr_one(T value) noexcept {
    return countr_zero(static_cast<T>(~value));
}

template <UnsignedInteger T>
[[nodiscard]] constexpr int bit_width(T value) noexcept {
    return bits_of<T> - countl_zero(value);
}

// The lowest one bit of a power of two is its only one bit, so v & (v - 1)
// is 0.  The test needs no count instruction.
template <UnsignedInteger T>
[[nodiscard]] constexpr bool has_single_bit(T value) noexcept {
    return value != T{0} && static_cast<T>(value & static_cast<T>(value - T{1})) == T{0};
}

template <UnsignedInteger T>
[[nodiscard]] constexpr T bit_floor(T value) noexcept {
    if (value == T{0}) return T{0};
    return static_cast<T>(T{1} << (bit_width(value) - 1));
}

// The range test comes first: each value past the top bit has no ceiling
// that T holds.  Each other value has a ceiling, so the shift has no test.
// For 0, value - 1 is the maximum, whose width is the width of T, and the
// mask makes that shift 0.  So the ceiling of 0 and of 1 is 1 with no branch.
template <UnsignedInteger T>
[[nodiscard]] constexpr Option<T> bit_ceil(T value) noexcept {
    constexpr T top_bit = static_cast<T>(T{1} << (bits_of<T> - 1));
    if (value > top_bit) return none;
    int const shift = bit_width(static_cast<T>(value - T{1})) & (bits_of<T> - 1);
    return Option<T>::some(static_cast<T>(T{1} << shift));
}

template <UnsignedInteger T>
[[nodiscard]] constexpr Option<int> ilog2(T value) noexcept {
    if (value == T{0}) return none;
    return Option<int>::some(bit_width(value) - 1);
}

template <UnsignedInteger T>
[[nodiscard]] constexpr Option<T> align_up(T value, T alignment) noexcept {
    if (!has_single_bit(alignment)) return none;
    auto const low_bits = static_cast<T>(alignment - T{1});
    T sum{};
    if (__builtin_add_overflow(value, low_bits, &sum)) return none;
    return Option<T>::some(static_cast<T>(sum & static_cast<T>(~low_bits)));
}

// A constant alignment folds the test of the power, so the hot path keeps
// the test of the flag of the add and one branch.  For an alignment that is
// not a power of two, the report takes the value.  For a sum that does not
// fit, it takes the sum modulo 2^bits and computes the value from it, as for
// a strict add (StrictOperands of foundation/core/Arithmetic.h).
template <UnsignedInteger T>
[[nodiscard]] constexpr T strict_align_up(T value, T alignment, Site site = Site{}) noexcept {
    if (!has_single_bit(alignment)) [[unlikely]] {
        detail::refuse_strict_(detail::StrictOperation::align_up, value, alignment, site);
    }
    auto const low_bits = static_cast<T>(alignment - T{1});
    T sum{};
    if (__builtin_add_overflow(value, low_bits, &sum)) [[unlikely]] {
        detail::refuse_strict_(detail::StrictOperation::align_up, sum, alignment, site);
    }
    return static_cast<T>(sum & static_cast<T>(~low_bits));
}

// The step of each direction is the count modulo the width, and the step of
// the other direction is its negation modulo the width.  So a step of 0
// shifts by 0 in the two directions, and no shift is by the width.  GCC
// gives one rotate instruction for this form.
template <UnsignedInteger T>
[[nodiscard]] constexpr T rotl(T value, int count) noexcept {
    unsigned const step = detail::shift_step_of<T>(count);
    unsigned const back = (0u - step) & static_cast<unsigned>(bits_of<T> - 1);
    return static_cast<T>(static_cast<T>(value << step) | static_cast<T>(value >> back));
}

template <UnsignedInteger T>
[[nodiscard]] constexpr T rotr(T value, int count) noexcept {
    unsigned const step = detail::shift_step_of<T>(count);
    unsigned const back = (0u - step) & static_cast<unsigned>(bits_of<T> - 1);
    return static_cast<T>(static_cast<T>(value >> step) | static_cast<T>(value << back));
}

template <UnsignedInteger T>
[[nodiscard]] constexpr T low_mask(int count) noexcept {
    if (count <= 0) return T{0};
    if (count >= bits_of<T>) return max_of<T>;
    return static_cast<T>(static_cast<T>(T{1} << count) - T{1});
}

template <Integer T>
[[nodiscard]] constexpr T byteswap(T value) noexcept {
    if constexpr (sizeof(T) == 1) {
        return value;
    } else {
        using Word = std::make_unsigned_t<T>;
        Word const word = static_cast<Word>(value);
        if constexpr (sizeof(T) == 2) {
            return static_cast<T>(__builtin_bswap16(word));
        } else if constexpr (sizeof(T) == 4) {
            return static_cast<T>(__builtin_bswap32(word));
        } else {
            static_assert(sizeof(T) == 8, "byteswap: an Integer of more than 8 bytes needs its own arm");
            return static_cast<T>(__builtin_bswap64(word));
        }
    }
}

}  // namespace foundation::core
