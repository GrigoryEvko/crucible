#pragma once

// The damage of a run of bytes from outside, for a test of its reader.
//
//   for_each_cut(alloc, whole, body)
//       body(bytes) for each cut of whole: its first 0 bytes, its first byte,
//       and so on to all bytes but the last
//   for_each_damaged_word(alloc, whole, body)
//       body(bytes) for whole with one word of 32 bits in place of its bytes
//       at each offset, for each word of kDamagedWords and for the sizes
//       around the size of whole
//
// Each call gets a copy in heap storage of the exact size, so AddressSanitizer
// reports a read of one byte past the end.  A window of a larger buffer would
// hide that read.  The order of the calls is fixed, so a test is
// deterministic.  Complexity: a copy of whole for each call.

#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test {

// The words that a damaged offset, size, count or id holds: the small ones,
// the ends of the signed and of the unsigned range, and a kind word of each
// bit.
inline constexpr ::foundation::core::FixedArray<std::uint32_t, 8> kDamagedWords{
    0U, 1U, 2U, 0xFFU, 0x7FFFFFFFU, 0x80000000U, 0xFFFFFFFEU, 0xFFFFFFFFU};

template <class Body>
void for_each_cut(::foundation::core::Alloc alloc, ::foundation::core::View<std::uint8_t const> whole,
                  Body body) noexcept {
    for (std::size_t kept = 0; kept < whole.size(); ++kept) {
        ::foundation::core::HeapArray<std::uint8_t> const cut = ::foundation::core::mint_heap_array_copy<std::uint8_t>(
            alloc, whole.window(0, kept).expect("a cut keeps the first bytes of the whole"));
        body(cut.view());
    }
}

template <class Body>
void for_each_damaged_word(::foundation::core::Alloc alloc, ::foundation::core::View<std::uint8_t const> whole,
                           Body body) noexcept {
    auto const damage = [alloc, whole, &body](std::size_t offset, std::uint32_t word) noexcept {
        ::foundation::core::HeapArray<std::uint8_t> bytes =
            ::foundation::core::mint_heap_array_copy<std::uint8_t>(alloc, whole);
        for (std::size_t index = 0; index < sizeof(word); ++index) {
            bytes.set(offset + index, ::foundation::core::wrapping_narrow<std::uint8_t>(word >> (8 * index)));
        }
        body(bytes.view());
    };
    auto const size = ::foundation::core::wrapping_narrow<std::uint32_t>(whole.size());
    for (std::size_t offset = 0; offset + sizeof(std::uint32_t) <= whole.size(); ++offset) {
        for (std::uint32_t const word : kDamagedWords.view())
            damage(offset, word);
        damage(offset, size - 1);
        damage(offset, size);
        damage(offset, size + 1);
    }
}

}  // namespace crucible::test
