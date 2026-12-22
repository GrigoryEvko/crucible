#pragma once

// The bits of a float as an unsigned word, and back.

#include <fixy/Core.h>

#include <cstdint>

namespace crucible::test::order {

// The unsigned word of the bits of an element type.
template <class T>
struct WordOf;
template <>
struct WordOf<float> {
    using type = std::uint32_t;
};
template <>
struct WordOf<double> {
    using type = std::uint64_t;
};

template <class T>
[[nodiscard]] constexpr std::uint64_t word_of(T value) noexcept {
    return ::fixy::bit_cast<typename WordOf<T>::type>(value);
}

// The float whose bits are the low bits of a word.
template <class T>
[[nodiscard]] constexpr T float_of(std::uint64_t word) noexcept {
    return ::fixy::bit_cast<T>(::fixy::wrapping_narrow<typename WordOf<T>::type>(word));
}

}  // namespace crucible::test::order
