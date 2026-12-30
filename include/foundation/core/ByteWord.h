#pragma once

// The word that a run of 1 to 8 bytes gives, and the store of the low bytes of a word.
//
//     std::uint64_t const word = read_word<ByteOrder::little>(tail);   // View<std::byte const, 7>
//     write_low_bytes<ByteOrder::big>(field, port);                    // ViewMut<std::byte, Brand, 2>
//
// The word is the smallest unsigned integer that holds the bytes.  In the little order the
// first byte is the lowest one, and in the big order the last byte is.  A byte of the word
// that the run does not give is zero, so no caller clears it.  write_low_bytes writes the low
// Count bytes of the word and drops the bits past them with no check, as its name says.
//
// Why no memcpy of a part of a word
//     A copy of 3, 5, 6 or 7 bytes into a zeroed word makes narrow stores to the stack and
//     then one wide load of the same bytes.  A load takes its bytes from one store only, so
//     the wide load waits until each narrow store is in the cache.  On an EPYC 9754 that is
//     about 15 ticks for a read that takes less than one tick here.  A byte image and a
//     bit_cast of the same count make the same code.  So the two doors move the bytes in
//     registers: one load or one store for each power of two in the count, and shifts.
//
// Why each byte is in one piece
//     Two pieces that overlap, such as two words of 4 bytes for a count of 7, take as few
//     instructions.  But a read right after a write then finds the bytes of one piece in two
//     stores, and it waits: about 17 ticks against 7 to 8 with pieces that share no byte.
//     So read_word and write_low_bytes use the same pieces, and a read right after a write
//     waits for no store.
//
// The count is in the type of the View.  A run with a count that only the run time knows has
// no door here: window<N>(offset) of the View gives a run of a fixed count, or no value.
//
// The bits of the word depend on no host, and both doors work in a constant evaluation.
// Complexity: at most three loads or stores.

#include <foundation/Platform.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Convert.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The place of the lowest byte of a word in a run of bytes: the first one or the last one.
enum class ByteOrder : std::uint8_t {
    little,
    big,
};

// An element that is one raw byte.
template <class T>
concept RawByte = std::same_as<T, std::byte> || std::same_as<T, std::uint8_t> || std::same_as<T, char>;

// A count of bytes that one word holds.
template <std::size_t Count>
concept WordByteCount = Count >= 1 && Count <= sizeof(std::uint64_t);

// The smallest unsigned integer that holds Count bytes.
template <std::size_t Count>
    requires WordByteCount<Count>
using word_of_bytes_t = typename ::foundation::os::detail::WordOfWidth<bit_floor(2 * Count - 1)>::type;

namespace detail {

// The word of a value whose lowest Count bytes are in the opposite order.
template <std::size_t Count>
[[nodiscard, gnu::always_inline]] constexpr word_of_bytes_t<Count>
reverse_low_bytes_(word_of_bytes_t<Count> word) noexcept {
    using Word = word_of_bytes_t<Count>;
    return static_cast<Word>(byteswap(word) >> (8 * (sizeof(Word) - Count)));
}

inline namespace CRUCIBLE_SIMD_TARGET {

// The word of Count bytes at an address, the lowest byte first: the largest power of two
// first, and then the pieces behind it.
template <std::size_t Count>
[[nodiscard, gnu::always_inline]] inline word_of_bytes_t<Count> load_low_bytes_(std::byte const* first) noexcept {
    constexpr std::size_t kPiece = bit_floor(Count);
    if constexpr (kPiece == Count) {
        return ::foundation::os::load_word<Count>(first);
    } else {
        using Word = word_of_bytes_t<Count>;
        Word const low = ::foundation::os::load_word<kPiece>(first);
        Word const high = load_low_bytes_<Count - kPiece>(first + kPiece);
        return static_cast<Word>(low | static_cast<Word>(high << (8 * kPiece)));
    }
}

// The store of the lowest Count bytes of a word, in the pieces of load_low_bytes_.
template <std::size_t Count>
[[gnu::always_inline]] inline void store_low_bytes_(std::byte* first, word_of_bytes_t<Count> word) noexcept {
    constexpr std::size_t kPiece = bit_floor(Count);
    ::foundation::os::store_word<kPiece>(first, wrapping_narrow<word_of_bytes_t<kPiece>>(word));
    if constexpr (kPiece != Count) {
        constexpr std::size_t kRest = Count - kPiece;
        store_low_bytes_<kRest>(first + kPiece, wrapping_narrow<word_of_bytes_t<kRest>>(word >> (8 * kPiece)));
    }
}

}  // namespace CRUCIBLE_SIMD_TARGET
}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The word of the bytes of a run in the given order, with zero in each byte that the run does
// not give.
template <ByteOrder Order, class T, std::size_t Count>
    requires RawByte<std::remove_const_t<T>> && WordByteCount<Count>
[[nodiscard, gnu::always_inline]] constexpr word_of_bytes_t<Count> read_word(View<T, Count> bytes) noexcept {
    using Word = word_of_bytes_t<Count>;
    T const* const first = first_of_(detail::BaseLayerRead{}, bytes);
    Word word{0};
    if consteval {
        for (std::size_t index = 0; index < Count; ++index) {
            Word const byte = __builtin_bit_cast(std::uint8_t, first[index]);
            word = static_cast<Word>(word | wrapping_narrow<Word>(byte << (8 * index)));
        }
    } else {
        word = detail::load_low_bytes_<Count>(static_cast<std::byte const*>(static_cast<void const*>(first)));
    }
    if constexpr (Order == ByteOrder::big) {
        return detail::reverse_low_bytes_<Count>(word);
    } else {
        return word;
    }
}

// Writes the low Count bytes of a word into a run in the given order.  The bits past them go
// with no check.
template <ByteOrder Order, class T, class Brand, std::size_t Count>
    requires RawByte<T> && WordByteCount<Count>
[[gnu::always_inline]] constexpr void write_low_bytes(ViewMut<T, Brand, Count> const& bytes,
                                                      std::type_identity_t<word_of_bytes_t<Count>> word) noexcept {
    detail::require_run_(bytes);
    T* const first = first_of_(detail::BaseLayerRead{}, bytes);
    if constexpr (Order == ByteOrder::big) word = detail::reverse_low_bytes_<Count>(word);
    if consteval {
        for (std::size_t index = 0; index < Count; ++index)
            first[index] = __builtin_bit_cast(T, wrapping_narrow<std::uint8_t>(word >> (8 * index)));
    } else {
        detail::store_low_bytes_<Count>(static_cast<std::byte*>(static_cast<void*>(first)), word);
    }
}

}  // namespace CRUCIBLE_SIMD_TARGET

// A run whose count is in no type, or whose count no word holds, binds to these overloads, so
// the refusal gives the cure.
template <ByteOrder Order, class T, std::size_t Count>
    requires RawByte<std::remove_const_t<T>> && (!WordByteCount<Count>)
void read_word(View<T, Count> bytes) = delete(
    "read_word takes a run of 1 to 8 bytes whose count is in the type: take window<N>(offset) of the View, which "
    "gives a run of N bytes or no value, and read each 8 bytes of a longer run by itself");

template <ByteOrder Order, class T, class Brand, std::size_t Count>
    requires RawByte<T> && (!WordByteCount<Count>)
void write_low_bytes(ViewMut<T, Brand, Count> const& bytes, std::uint64_t word) = delete(
    "write_low_bytes takes a run of 1 to 8 bytes whose count is in the type: take_window<N>(run, offset) gives a "
    "run of N bytes or no value");

}  // namespace foundation::core
