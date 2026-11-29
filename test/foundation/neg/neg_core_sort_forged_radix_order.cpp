// sort_stably takes the radix sort of the keys for an order that the concept
// RadixKeyOrder admits: a KeyOrder whose key has at most eight bytes.  The
// comparator of this file orders the values from the largest, and it states a
// key and a direction that give the order from the smallest.  It is not a
// KeyOrder, so the answer of the concept is no.  This file states the answer
// yes in an explicit specialization of the concept, in the form of a variable
// template.  A concept has no specialization, so the language refuses it.

#include <foundation/core/Sort.h>

#include <cstdint>

struct LargestFirstOrder {
    static constexpr foundation::core::KeyDirection direction = foundation::core::KeyDirection::ascending;
    [[nodiscard]] constexpr bool operator()(std::uint32_t const& left, std::uint32_t const& right) const noexcept {
        return left > right;
    }
    [[nodiscard]] constexpr std::uint32_t key_of(std::uint32_t const& element) const noexcept { return element; }
};

template <>
inline constexpr bool foundation::core::RadixKeyOrder<LargestFirstOrder, std::uint32_t> = true;

int main() { return 0; }
