#pragma once

// The memory forms of the base: the copy, the fill and the compare of bytes,
// for each ISA level.  src/foundation/os/Memory.cpp defines the C symbols
// memcpy, memmove, memset and memcmp of each program and each shared library
// of the base on these forms.  So each call of the base, and each call that
// GCC emits for the copy of a struct, runs them, and no such call reaches
// glibc.
//
// Forms
//   copy_bytes_(to, from, size)       the size bytes of from in to, also when
//                                     the two ranges overlap
//   fill_bytes_(to, value, size)      value in each of the size bytes of to
//   compare_bytes_(left, right, size) the difference of the first two
//                                     different bytes as unsigned char, as an
//                                     int, or 0 for equal ranges
//
// Size classes
//   A class of at most 16 bytes takes two words of 8, 4 or 2 bytes, one at
//   each end of the range, or one byte.  A class of at most eight chunks
//   takes two, four or eight registers of the widest width that fits, half at
//   each end.  The registers of the two ends overlap in the middle when the
//   size is no multiple of the width.  Each such class of the copy loads each
//   byte before it stores one, so an overlap of the two ranges gives the
//   bytes of the source.  A longer copy loads the block of four chunks at each
//   end first, and a loop of four chunks covers the bytes between them.  With
//   no overlap, the loop stores at aligned addresses of the target.  With an
//   overlap, it runs in the direction that reads each byte before a store
//   covers it.
//
// A chunk is the widest register of the level (CRUCIBLE_SIMD_TARGET of
// foundation/Platform.h): 64 bytes with AVX-512F, 32 bytes with AVX, and 16
// bytes with SSE2 and on aarch64.  Each load and each store is one scalar or
// one vector register, through the type of MemoryUnit of its width, with an
// alignment of 1 and may_alias.  The helpers name that type through its
// width.  GCC gives a template the canonical type of a type argument, which
// drops the alignment of 1 and may_alias of a typedef.  A helper over a type
// argument then gives an aligned move, which faults at an address that is
// no multiple of the width.  No form copies an aggregate or calls a builtin
// of the copy, so GCC cannot turn a form into a call of the C symbol that it
// implements.  The unit of the symbols also compiles with -ffreestanding and
// -fno-tree-loop-distribute-patterns (CMakeLists.txt), so no loop becomes
// such a call either.
//
// Each form reads and writes only the bytes of its ranges, so a sanitizer
// that checks each access of a form never sees a byte outside them.  Each
// form gives the bytes of the loop of one byte at each level, and
// compare_bytes_ gives the same int at each level.
//
// The body of each form reads the width of the target, so the forms are in
// the inline namespace CRUCIBLE_SIMD_TARGET, and a unit of each level keeps
// its own body.  Complexity: linear in the size.

#include <foundation/Platform.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

inline namespace CRUCIBLE_SIMD_TARGET {

#if defined(__AVX512F__)
inline constexpr std::size_t kMemoryChunkBytes = 64;
#elif defined(__AVX__)
inline constexpr std::size_t kMemoryChunkBytes = 32;
#else
inline constexpr std::size_t kMemoryChunkBytes = 16;
#endif

// The type of an access of Width bytes: one scalar or one vector register,
// with an alignment of 1 and may_alias, so an access through it is one
// access at any address.
template <std::size_t Width>
struct MemoryUnit;

template <>
struct MemoryUnit<2> final {
    typedef std::uint16_t type __attribute__((aligned(1), may_alias));
};

template <>
struct MemoryUnit<4> final {
    typedef std::uint32_t type __attribute__((aligned(1), may_alias));
};

template <>
struct MemoryUnit<8> final {
    typedef std::uint64_t type __attribute__((aligned(1), may_alias));
};

template <>
struct MemoryUnit<16> final {
    typedef std::uint64_t type __attribute__((vector_size(16), aligned(1), may_alias));
};

#if defined(__AVX__)
template <>
struct MemoryUnit<32> final {
    typedef std::uint64_t type __attribute__((vector_size(32), aligned(1), may_alias));
};
#endif

#if defined(__AVX512F__)
template <>
struct MemoryUnit<64> final {
    typedef std::uint64_t type __attribute__((vector_size(64), aligned(1), may_alias));
};
#endif

// A chunk of the level, and the type of its store at an address that is a
// multiple of the width.
using MemoryChunk = MemoryUnit<kMemoryChunkBytes>::type;
typedef std::uint64_t MemoryAlignedChunk __attribute__((vector_size(kMemoryChunkBytes), may_alias));

// The load and the store of Width bytes at any address.  Each helper names
// the type of MemoryUnit through its width, and never takes the type as a
// template argument.  GCC gives a template the canonical type of a type
// argument, with no alignment of 1 and no may_alias, and the helper then
// gives an aligned move, which faults at an address that is no multiple of
// the width.  The type has may_alias, so the access through the pointer from
// void reads or writes the bytes of each object, as a byte type does (the
// admit rows of the rule banned).
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline typename MemoryUnit<Width>::type load_unit_(unsigned char const* at) noexcept {
    return *static_cast<typename MemoryUnit<Width>::type const*>(static_cast<void const*>(at));
}

template <std::size_t Width>
[[gnu::always_inline]] inline void store_unit_(unsigned char* at, typename MemoryUnit<Width>::type value) noexcept {
    *static_cast<typename MemoryUnit<Width>::type*>(static_cast<void*>(at)) = value;
}

[[nodiscard, gnu::always_inline]] inline MemoryChunk load_chunk_(unsigned char const* at) noexcept {
    return load_unit_<kMemoryChunkBytes>(at);
}

[[gnu::always_inline]] inline void store_chunk_(unsigned char* at, MemoryChunk value) noexcept {
    store_unit_<kMemoryChunkBytes>(at, value);
}

// The store of a chunk at an address that is a multiple of the width.
[[gnu::always_inline]] inline void store_aligned_chunk_(unsigned char* at, MemoryChunk value) noexcept {
    *static_cast<MemoryAlignedChunk*>(static_cast<void*>(at)) = value;
}

// The address of a byte as an integer, for the test of an overlap and for
// the alignment of the loop.
[[nodiscard, gnu::always_inline]] inline std::uintptr_t address_of_(unsigned char const* at) noexcept {
    return __builtin_bit_cast(std::uintptr_t, at);
}

// The copy of more than half and at most all of two units of Width bytes:
// one at each end, each load before each store.
template <std::size_t Width>
[[gnu::always_inline]] inline void copy_two_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    typename MemoryUnit<Width>::type const head = load_unit_<Width>(from);
    typename MemoryUnit<Width>::type const tail = load_unit_<Width>(from + size - Width);
    store_unit_<Width>(to, head);
    store_unit_<Width>(to + size - Width, tail);
}

// The copy of a size of at most 16 bytes: two words, one at each end, or one
// byte.  Each load comes before each store.
[[gnu::always_inline]] inline void copy_small_(unsigned char* to, unsigned char const* from,
                                               std::size_t size) noexcept {
    if (size >= 8) {
        copy_two_<8>(to, from, size);
    } else if (size >= 4) {
        copy_two_<4>(to, from, size);
    } else if (size >= 2) {
        copy_two_<2>(to, from, size);
    } else if (size == 1) {
        to[0] = from[0];
    }
}

// The copy of more than two and at most four chunks: two at each end.
[[gnu::always_inline]] inline void copy_four_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    MemoryChunk const first = load_chunk_(from);
    MemoryChunk const second = load_chunk_(from + width);
    MemoryChunk const third = load_chunk_(from + size - 2 * width);
    MemoryChunk const fourth = load_chunk_(from + size - width);
    store_chunk_(to, first);
    store_chunk_(to + width, second);
    store_chunk_(to + size - 2 * width, third);
    store_chunk_(to + size - width, fourth);
}

// The copy of one block of four chunks at an offset, loads first.
[[gnu::always_inline]] inline void copy_block_(unsigned char* to, unsigned char const* from) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    MemoryChunk const first = load_chunk_(from);
    MemoryChunk const second = load_chunk_(from + width);
    MemoryChunk const third = load_chunk_(from + 2 * width);
    MemoryChunk const fourth = load_chunk_(from + 3 * width);
    store_chunk_(to, first);
    store_chunk_(to + width, second);
    store_chunk_(to + 2 * width, third);
    store_chunk_(to + 3 * width, fourth);
}

// The copy of more than four and at most eight chunks: four at each end, each
// load before each store.
[[gnu::always_inline]] inline void copy_eight_(unsigned char* to, unsigned char const* from,
                                               std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    unsigned char const* const end = from + size - 4 * width;
    MemoryChunk const first = load_chunk_(from);
    MemoryChunk const second = load_chunk_(from + width);
    MemoryChunk const third = load_chunk_(from + 2 * width);
    MemoryChunk const fourth = load_chunk_(from + 3 * width);
    MemoryChunk const fifth = load_chunk_(end);
    MemoryChunk const sixth = load_chunk_(end + width);
    MemoryChunk const seventh = load_chunk_(end + 2 * width);
    MemoryChunk const eighth = load_chunk_(end + 3 * width);
    unsigned char* const target_end = to + size - 4 * width;
    store_chunk_(to, first);
    store_chunk_(to + width, second);
    store_chunk_(to + 2 * width, third);
    store_chunk_(to + 3 * width, fourth);
    store_chunk_(target_end, fifth);
    store_chunk_(target_end + width, sixth);
    store_chunk_(target_end + 2 * width, seventh);
    store_chunk_(target_end + 3 * width, eighth);
}

// The copy of more than eight chunks.  The block of four chunks at each end
// is loaded first, and a loop copies the blocks between them.  Each step of
// a loop stores a block below the end of the range, and the loop stops when
// its blocks reach the block of the other end, so the stores cover each
// byte.  With no overlap, the loop stores at aligned addresses after the
// first chunk.  An overlap with the target below the source runs the loop up
// from the start, and an overlap with the target above it runs the loop down
// from the end.  In each direction each load of the loop reads bytes that no
// store of the copy has covered yet.
[[gnu::noinline]] inline void copy_long_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    constexpr std::size_t block = 4 * width;
    unsigned char const* const end = from + size - block;
    MemoryChunk const head_first = load_chunk_(from);
    MemoryChunk const head_second = load_chunk_(from + width);
    MemoryChunk const head_third = load_chunk_(from + 2 * width);
    MemoryChunk const head_fourth = load_chunk_(from + 3 * width);
    MemoryChunk const tail_first = load_chunk_(end);
    MemoryChunk const tail_second = load_chunk_(end + width);
    MemoryChunk const tail_third = load_chunk_(end + 2 * width);
    MemoryChunk const tail_fourth = load_chunk_(end + 3 * width);
    std::uintptr_t const target = address_of_(to);
    std::uintptr_t const source = address_of_(from);
    bool const is_apart = target - source >= size && source - target >= size;
    if (is_apart) {
        for (std::size_t offset = width - (target & (width - 1)); offset < size - block; offset += block) {
            MemoryChunk const first = load_chunk_(from + offset);
            MemoryChunk const second = load_chunk_(from + offset + width);
            MemoryChunk const third = load_chunk_(from + offset + 2 * width);
            MemoryChunk const fourth = load_chunk_(from + offset + 3 * width);
            store_aligned_chunk_(to + offset, first);
            store_aligned_chunk_(to + offset + width, second);
            store_aligned_chunk_(to + offset + 2 * width, third);
            store_aligned_chunk_(to + offset + 3 * width, fourth);
        }
    } else if (target < source) {
        for (std::size_t offset = block; offset < size - block; offset += block) {
            copy_block_(to + offset, from + offset);
        }
    } else {
        for (std::size_t offset = size - block; offset > block;) {
            offset -= block;
            copy_block_(to + offset, from + offset);
        }
    }
    store_chunk_(to, head_first);
    store_chunk_(to + width, head_second);
    store_chunk_(to + 2 * width, head_third);
    store_chunk_(to + 3 * width, head_fourth);
    unsigned char* const target_end = to + size - block;
    store_chunk_(target_end, tail_first);
    store_chunk_(target_end + width, tail_second);
    store_chunk_(target_end + 2 * width, tail_third);
    store_chunk_(target_end + 3 * width, tail_fourth);
}

[[gnu::always_inline]] inline void copy_bytes_(unsigned char* to, unsigned char const* from,
                                               std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    if (size <= 16) {
        copy_small_(to, from, size);
    } else if (size <= 32) {
        copy_two_<16>(to, from, size);
#if defined(__AVX__)
    } else if (size <= 64) {
        copy_two_<32>(to, from, size);
#endif
#if defined(__AVX512F__)
    } else if (size <= 128) {
        copy_two_<64>(to, from, size);
#endif
    } else if (size <= 4 * width) {
        copy_four_(to, from, size);
    } else if (size <= 8 * width) {
        copy_eight_(to, from, size);
    } else {
        copy_long_(to, from, size);
    }
}

// A word of 8 bytes, each byte the value.
[[nodiscard, gnu::always_inline]] inline std::uint64_t spread_byte_(unsigned char value) noexcept {
    return std::uint64_t{value} * 0x0101010101010101ULL;
}

// The fill of more than half and at most all of two units of Width bytes of
// 16 or more: one at each end.
template <std::size_t Width>
[[gnu::always_inline]] inline void fill_two_(unsigned char* to, std::uint64_t word, std::size_t size) noexcept {
    typename MemoryUnit<Width>::type chunk{};
    chunk += word;
    store_unit_<Width>(to, chunk);
    store_unit_<Width>(to + size - Width, chunk);
}

// The fill of more than eight chunks: an unaligned chunk at the start, a
// loop of four aligned chunks up to the block of the end, and four unaligned
// chunks at the end.
[[gnu::noinline]] inline void fill_long_(unsigned char* to, MemoryChunk chunk, std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    constexpr std::size_t block = 4 * width;
    store_chunk_(to, chunk);
    for (std::size_t offset = width - (address_of_(to) & (width - 1)); offset < size - block; offset += block) {
        store_aligned_chunk_(to + offset, chunk);
        store_aligned_chunk_(to + offset + width, chunk);
        store_aligned_chunk_(to + offset + 2 * width, chunk);
        store_aligned_chunk_(to + offset + 3 * width, chunk);
    }
    unsigned char* const target_end = to + size - block;
    store_chunk_(target_end, chunk);
    store_chunk_(target_end + width, chunk);
    store_chunk_(target_end + 2 * width, chunk);
    store_chunk_(target_end + 3 * width, chunk);
}

[[gnu::always_inline]] inline void fill_bytes_(unsigned char* to, unsigned char value, std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    std::uint64_t const word = spread_byte_(value);
    if (size >= 8 && size <= 16) {
        store_unit_<8>(to, word);
        store_unit_<8>(to + size - 8, word);
    } else if (size >= 4 && size < 8) {
        auto const half = static_cast<std::uint32_t>(word & 0xFFFFFFFFU);
        store_unit_<4>(to, half);
        store_unit_<4>(to + size - 4, half);
    } else if (size >= 2 && size < 4) {
        auto const quarter = static_cast<std::uint16_t>(word & 0xFFFFU);
        store_unit_<2>(to, quarter);
        store_unit_<2>(to + size - 2, quarter);
    } else if (size == 1) {
        to[0] = value;
    } else if (size == 0) {
        return;
    } else if (size <= 32) {
        fill_two_<16>(to, word, size);
#if defined(__AVX__)
    } else if (size <= 64) {
        fill_two_<32>(to, word, size);
#endif
#if defined(__AVX512F__)
    } else if (size <= 128) {
        fill_two_<64>(to, word, size);
#endif
    } else {
        MemoryChunk chunk{};
        chunk += word;
        if (size <= 4 * width) {
            store_chunk_(to, chunk);
            store_chunk_(to + width, chunk);
            store_chunk_(to + size - 2 * width, chunk);
            store_chunk_(to + size - width, chunk);
        } else if (size <= 8 * width) {
            unsigned char* const target_end = to + size - 4 * width;
            for (std::size_t chunk_index = 0; chunk_index < 4; ++chunk_index) {
                store_chunk_(to + chunk_index * width, chunk);
                store_chunk_(target_end + chunk_index * width, chunk);
            }
        } else {
            fill_long_(to, chunk, size);
        }
    }
}

// The difference of two bytes as unsigned char.
[[nodiscard, gnu::always_inline]] inline int byte_difference_(unsigned char left, unsigned char right) noexcept {
    return static_cast<int>(left) - static_cast<int>(right);
}

// The difference of the first different byte of two words of 8 bytes that
// differ.  The lowest address is the lowest byte on each target of the base.
[[nodiscard, gnu::always_inline]] inline int word_difference_(std::uint64_t left, std::uint64_t right) noexcept {
    int const shift = __builtin_ctzll(left ^ right) & ~7;
    return byte_difference_(static_cast<unsigned char>((left >> shift) & 0xFFU),
                            static_cast<unsigned char>((right >> shift) & 0xFFU));
}

// True when a chunk holds a set bit.  Each lane has a constant index, so the
// chunk stays in a register.  A lane of a variable index puts the chunk on
// the stack, the stack protector then guards the frame, and the library of
// the symbols imports __stack_chk_fail of glibc.
[[nodiscard, gnu::always_inline]] inline bool has_set_bit_(MemoryChunk chunk) noexcept {
    std::uint64_t any = chunk[0] | chunk[1];
#if defined(__AVX__)
    any |= chunk[2] | chunk[3];
#endif
#if defined(__AVX512F__)
    any |= chunk[4] | chunk[5] | chunk[6] | chunk[7];
#endif
    return any != 0;
}

// The chunks that hold the same bytes go by in a loop of chunks.  The loop of
// words then starts at the first chunk that differs, or at the rest of the
// range, and gives the difference of the first word that differs.  The loop
// of bytes takes the last bytes.
[[nodiscard, gnu::noinline]] inline int compare_bytes_(unsigned char const* left, unsigned char const* right,
                                                       std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    std::size_t offset = 0;
    for (; offset + width <= size; offset += width) {
        if (has_set_bit_(load_chunk_(left + offset) ^ load_chunk_(right + offset))) break;
    }
    for (; offset + 8 <= size; offset += 8) {
        std::uint64_t const left_word = load_unit_<8>(left + offset);
        std::uint64_t const right_word = load_unit_<8>(right + offset);
        if (left_word != right_word) return word_difference_(left_word, right_word);
    }
    for (; offset < size; ++offset) {
        if (left[offset] != right[offset]) return byte_difference_(left[offset], right[offset]);
    }
    return 0;
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace foundation::os::detail
