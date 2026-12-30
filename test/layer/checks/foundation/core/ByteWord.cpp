// The compile-time checks of foundation/core/ByteWord.h.

#include <foundation/core/ByteWord.h>

#include <foundation/core/Array.h>
#include <foundation/core/Scalar.h>

#include <concepts>
#include <cstddef>
#include <cstdint>

namespace foundation::core::byte_word_checks {

// The word is the smallest one that holds the bytes.
static_assert(std::same_as<word_of_bytes_t<1>, std::uint8_t> && std::same_as<word_of_bytes_t<2>, std::uint16_t>);
static_assert(std::same_as<word_of_bytes_t<3>, std::uint32_t> && std::same_as<word_of_bytes_t<4>, std::uint32_t>);
static_assert(std::same_as<word_of_bytes_t<5>, std::uint64_t> && std::same_as<word_of_bytes_t<8>, std::uint64_t>);

// The bytes 0x81, 0x82 and so on, so each byte has its own value and its highest bit.
inline constexpr std::uint64_t kLittleImage = 0x8887868584838281ULL;

// The low bytes of a word go into a run and come back in the same order, the opposite order
// reverses them, and the bits past the run are zero.
template <class Byte, std::size_t Count>
[[nodiscard]] consteval bool keeps_each_byte() noexcept {
    using Word = word_of_bytes_t<Count>;
    std::uint64_t const mask = Count == 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * Count)) - 1;
    std::uint64_t reversed = 0;
    for (std::size_t index = 0; index < Count; ++index)
        reversed = (reversed << 8) | ((kLittleImage >> (8 * index)) & 0xff);
    auto const word = wrapping_narrow<Word>(kLittleImage);
    auto const little =
        build_fixed_array<Byte, Count>([word](auto run) noexcept { write_low_bytes<ByteOrder::little>(run, word); });
    auto const big =
        build_fixed_array<Byte, Count>([word](auto run) noexcept { write_low_bytes<ByteOrder::big>(run, word); });
    return read_word<ByteOrder::little>(little.view()) == (kLittleImage & mask)
        && read_word<ByteOrder::big>(little.view()) == reversed
        && read_word<ByteOrder::big>(big.view()) == (kLittleImage & mask)
        && read_word<ByteOrder::little>(big.view()) == reversed
        && ::foundation::core::bit_cast<std::uint8_t>(little.at(index<0>())) == 0x81
        && ::foundation::core::bit_cast<std::uint8_t>(big.at(index<Count - 1>())) == 0x81;
}

template <class Byte>
[[nodiscard]] consteval bool keeps_each_count() noexcept {
    return keeps_each_byte<Byte, 1>() && keeps_each_byte<Byte, 2>() && keeps_each_byte<Byte, 3>()
        && keeps_each_byte<Byte, 4>() && keeps_each_byte<Byte, 5>() && keeps_each_byte<Byte, 6>()
        && keeps_each_byte<Byte, 7>() && keeps_each_byte<Byte, 8>();
}
static_assert(keeps_each_count<std::byte>() && keeps_each_count<std::uint8_t>() && keeps_each_count<char>());

// bit_cast and decode refuse a word from a run of narrower elements, at each depth of the
// classes around the run, and they take each other pair of the same size.
enum class Kind : std::uint32_t {
    first = 1
};
struct Pair {
    std::uint32_t left = 0;
    std::uint32_t right = 0;
};
struct Tag {
    FixedArray<std::uint8_t, 8> bytes{};
};
using Bytes = FixedArray<std::byte, 8>;
static_assert(WordFromNarrowRun<std::uint64_t, Bytes> && WordFromNarrowRun<double, Bytes>);
static_assert(WordFromNarrowRun<std::uint64_t, std::byte[8]> && WordFromNarrowRun<std::uint64_t, Tag>);
static_assert(WordFromNarrowRun<Kind, FixedArray<std::byte, 4>>);
static_assert(WordFromNarrowRun<std::uint64_t, FixedArray<std::uint32_t, 2>>);
static_assert(!WordFromNarrowRun<std::uint64_t, FixedArray<std::uint64_t, 1>>);
static_assert(!WordFromNarrowRun<std::uint8_t, FixedArray<std::byte, 1>>);
static_assert(!WordFromNarrowRun<std::uint64_t, Pair> && !WordFromNarrowRun<std::uint64_t, double>);
static_assert(!WordFromNarrowRun<Pair, Bytes> && !WordFromNarrowRun<Bytes, std::uint64_t>);
template <class To, class From>
concept CastsTo = requires(From const& source) { ::foundation::core::bit_cast<To>(source); };
static_assert(CastsTo<Pair, Bytes> && !CastsTo<std::uint64_t, Bytes> && CastsTo<Bytes, std::uint64_t>);
static_assert(decode<Pair>(Bytes{}).is_some() && decode<Bytes>(std::uint64_t{1}).is_some());

}  // namespace foundation::core::byte_word_checks
