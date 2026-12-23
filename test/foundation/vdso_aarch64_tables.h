#pragma once

// The tables of the vDSO of an aarch64 kernel, for a test of the reader of
// foundation/os/Vdso.h.
//
// The words are the bytes of the vDSO of the kernel 7.2.15-200.fc44.aarch64 at two
// places: the start of the image with the ELF header, the program headers, the hash
// table, the symbols, the strings and the versions, and the dynamic section.  The
// linker of the kernel wrote them, so they are a witness that no code of the test
// built.  The image names a table of DT_GNU_HASH and none of DT_HASH.  The bytes
// between the two places are the notes and the code of the kernel.  The reader does
// not read them, so an image of the test holds zeros there.
//
//   readelf --dyn-syms gives seven symbols, from 0 to 6:
//     1  __kernel_clock_getres    at 0x8a0, a function
//     2  __kernel_rt_sigreturn    at 0x948, a symbol with no kind
//     5  __kernel_gettimeofday    at 0x880, a function
//     6  __kernel_clock_gettime   at 0x860, a function, the last symbol
//   Each one has the version LINUX_2.6.39.

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::vdso_aarch64 {

// The bytes of the one loaded segment, and the place of the dynamic section.
inline constexpr std::size_t kImageBytes = 0xf60;
inline constexpr std::size_t kDynamicOffset = 0xe30;

inline constexpr ::foundation::core::FixedArray<std::uint64_t, 84> kFirstWords{
    0x00010102464c457f, 0x0000000000000000, 0x0000000100b70003, 0x0000000000000000, 0x0000000000000040,
    0x0000000000000ff8, 0x0038004000000000, 0x000c000d00400003, 0x0000000500000001, 0x0000000000000000,
    0x0000000000000000, 0x0000000000000000, 0x0000000000000f60, 0x0000000000000f60, 0x0000000000000020,
    0x0000000400000002, 0x0000000000000e30, 0x0000000000000e30, 0x0000000000000e30, 0x0000000000000110,
    0x0000000000000110, 0x0000000000000008, 0x0000000400000004, 0x00000000000002a0, 0x00000000000002a0,
    0x00000000000002a0, 0x0000000000000068, 0x0000000000000068, 0x0000000000000004, 0x0000000100000003,
    0x0000000600000001, 0xa1000810014000ba, 0x0000000200000001, 0xd83b659900000004, 0x540d4e2591788fea,
    0x2026a044105a60c4, 0x00000000dfa941fd, 0x0000000000000000, 0x0000000000000000, 0x0000000000000000,
    0x000700120000002e, 0x00000000000008a0, 0x0000000000000078, 0x0007001000000044, 0x0000000000000948,
    0x0000000000000008, 0x000700120000005a, 0x0000000000000960, 0x0000000000000350, 0xfff100110000007d,
    0x0000000000000000, 0x0000000000000000, 0x0007001200000018, 0x0000000000000880, 0x000000000000001c,
    0x0007001200000001, 0x0000000000000860, 0x000000000000001c, 0x656e72656b5f5f00, 0x5f6b636f6c635f6c,
    0x00656d6974746567, 0x6c656e72656b5f5f, 0x656d69747465675f, 0x5f5f00796164666f, 0x635f6c656e72656b,
    0x7465675f6b636f6c, 0x656b5f5f00736572, 0x5f74725f6c656e72, 0x7275746572676973, 0x6e72656b5f5f006e,
    0x61727465675f6c65, 0x6e696c006d6f646e, 0x2e6f7364762d7875, 0x4e494c00312e6f73, 0x332e362e325f5855,
    0x0002000200000039, 0x0002000200020002, 0x0001000100010001, 0x000000140deebfa1, 0x0000006d0000001c,
    0x0000000100000000, 0x075fcb8900010002, 0x0000000000000014, 0x000000000000007d,
};

inline constexpr ::foundation::core::FixedArray<std::uint64_t, 34> kDynamicWords{
    0x000000000000000e, 0x000000000000006d, 0x0000000000000010, 0x0000000000000000, 0x000000006ffffef5,
    0x00000000000000e8, 0x0000000000000005, 0x00000000000001d0, 0x0000000000000006, 0x0000000000000128,
    0x000000000000000a, 0x000000000000008a, 0x000000000000000b, 0x0000000000000018, 0x000000006ffffffc,
    0x0000000000000268, 0x000000006ffffffd, 0x0000000000000002, 0x000000000000001e, 0x0000000000000002,
    0x000000006ffffff0, 0x000000000000025a, 0x0000000000000000, 0x0000000000000000, 0x0000000000000000,
    0x0000000000000000, 0x0000000000000000, 0x0000000000000000, 0x0000000000000000, 0x0000000000000000,
    0x0000000000000000, 0x0000000000000000, 0x0000000000000000, 0x0000000000000000,
};

// The image: the words at their two places, and zeros between them.
[[nodiscard]] constexpr ::foundation::core::FixedArray<std::uint8_t, kImageBytes> build_image() noexcept {
    ::foundation::core::FixedArray<std::uint8_t, kImageBytes> image{};
    auto const put_words = [&image](auto const& words, std::size_t first) noexcept {
        std::size_t place = first;
        for (std::uint64_t const word : words) {
            for (std::size_t shift = 0; shift < 64; shift += 8) {
                image.set(::foundation::core::Index<kImageBytes>::check(place).expect("the words lie in the image"),
                          static_cast<std::uint8_t>((word >> shift) & 0xffU));
                ++place;
            }
        }
    };
    put_words(kFirstWords, 0);
    put_words(kDynamicWords, kDynamicOffset);
    return image;
}

}  // namespace crucible::test::vdso_aarch64
