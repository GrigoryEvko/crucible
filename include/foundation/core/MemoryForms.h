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
//   fill_words_(to, count, word)      word in each of the count words of to
//   compare_bytes_(left, right, size) the difference of the first two
//                                     different bytes as unsigned char, as an
//                                     int, or 0 for equal ranges
//   find_byte_(text, size, byte)      the position of the first byte equal to byte,
//                                     or size when the range holds none
//   find_bytes_(text, size, needle, needle_size)
//                                     the position of the first run equal to the
//                                     needle, or size when the range holds none
//   copy_by_builtin_<Relation>(to, from, size)
//   fill_by_builtin_(to, value, size) the builtin of GCC, for a typed entry in
//                                     its caller
//
// Size classes
//   A class of at most 16 bytes takes two words of 8, 4 or 2 bytes, one at
//   each end of the range, or one byte.  The copy of 2 or 3 bytes takes three
//   loads of one byte (copy_small_).  A class of at most eight chunks takes
//   two, four or eight registers of the widest width that fits, half at each
//   end.  The registers of the two ends overlap in the middle when the
//   size is no multiple of the width.  Each such class of the copy loads each
//   byte before it stores one, so an overlap of the two ranges gives the
//   bytes of the source.  A longer copy runs up from the start or down from
//   the end, as the memmove of glibc: one chunk stands at the end where it
//   starts, four at the end where it stops, and a loop of four chunks with
//   aligned stores covers the bytes between them.  Only the first and the last
//   chunk of the target are not aligned.  An overlap
//   runs in the direction that reads each byte before a store covers it, and
//   two ranges apart take the way that waits for no older store
//   (way_of_copy_).
//
//   The overlap in the middle has a cost for a reader.  A load that crosses it
//   right after the copy needs the bytes of two stores, and it waits some 12
//   cycles on Zen 4c until both reach the cache.  A class keeps the overlap,
//   because the program knows its count only at run time, and pieces with no
//   overlap would take a branch for each bit of the count.  A copy of a constant
//   count has no class.  It takes each byte in one piece (CopyPiece).
//
//   The compare of at most 16 bytes takes the words at the two ends.  On
//   x86-64 a longer compare takes the mask of the bytes that differ in one
//   vector: 16 bytes with SSE2, and 32 bytes with AVX2 and with AVX-512BW.
//   With AVX-512BW, a compare of at most 32 bytes is one masked load of each
//   range in a build with no AddressSanitizer and no ThreadSanitizer
//   (MemoryProfile).  Up to two vectors take one at each end, up to four
//   vectors take two at each end, up to eight vectors take four at each end,
//   and a longer range takes a loop of four vectors with one test, then the
//   four vectors at its end.  The first set bit of a mask is the first byte
//   that differs.  On aarch64 a loop of words takes a longer compare.
//
//   A search tests the starts of one unit at a time.  A unit has 32 bytes with
//   AVX2, 16 bytes with SSE2 and 8 bytes on aarch64.  The last unit ends at the last
//   start, so it shares some starts with the unit before it.  A range with fewer
//   starts takes the next narrower unit, and fewer than eight starts take one byte
//   at a time.  A long search of a byte takes four units with one test.
//   The search of a run loads two units for the same starts: the bytes at the first
//   character of the needle and the ones at its last character.  Only a start where
//   both are equal takes a compare of the bytes between them.
//
// A chunk is the widest register of the level (CRUCIBLE_SIMD_TARGET of
// foundation/Platform.h): 64 bytes with AVX-512F, 32 bytes with AVX, and 16
// bytes with SSE2 and on aarch64.  Each load and each store is one scalar or
// one vector register, through the type of MemoryUnit of its width, with an
// alignment of 1 and may_alias.  The helpers name that type through its
// width.  GCC gives a template the canonical type of a type argument, which
// drops the alignment of 1 and may_alias of a typedef.  A helper over a type
// argument then gives an aligned move, which faults at an address that is
// no multiple of the width.  No form of a C symbol copies an aggregate or calls
// a builtin of the copy, so GCC cannot turn a form into a call of the C symbol
// that it implements.  The unit of the symbols also compiles with -ffreestanding and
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
#include <foundation/core/BuiltinAccess.h>
#include <foundation/core/MemoryFacts.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The start that no copy and no clear gets to: the one of a core that names no
// cache of level 3, and the one before the start step memory_facts.  Each copy
// and each clear then stores through the caches.
inline constexpr std::size_t kNoStreamStart = ~std::size_t{0};

// The starts of the stores past the caches of one core, each a count of bytes:
// the start of a copy of two ranges apart, and the start of a clear of memory
// that its owner takes next (the two rules of foundation/os/StreamStart.h).
struct StreamStarts final {
    std::size_t copy = kNoStreamStart;
    std::size_t clear = kNoStreamStart;
};

}  // namespace foundation::os

namespace foundation::os::detail {

// The stores of the loop of a long form.  The stores past the caches are
// weakly ordered, so past_caches ends them with a fence before the stores of
// the ends.  With past_caches_unfenced, the caller fences them, as a batch of
// runs does.
enum class LoopStores : std::uint8_t {
    through_caches,
    past_caches,
    past_caches_unfenced,
};

// The starts of the stores past the caches of this core, the start fact of the
// memory forms.  The vendor of the core and its cache of level 3 give the start
// of a copy: three quarters of the cache on AMD, and one half of a cache that
// threads share on Intel.  The cache alone gives the start of a clear, two
// times its bytes (foundation/os/StreamStart.h, which states the two rules and
// the one of glibc).  The start step memory_facts of
// src/foundation/os/Memory.cpp writes the two counts one time, at the load of
// the library, and each copy reads its own with an acquire load.  A copy before
// the step reads the largest count, so it stores through the caches, which
// gives the same bytes.  The symbol is hidden, so each library has its own copy.
[[gnu::visibility("hidden")]] extern StreamStarts memory_starts_;

// The checks that the C symbols of a build make, and the arms that its forms
// take.  Each member is a constant of the build, and each arm that reads it
// is an if constexpr, so the lean build, a build with no sanitizer, compiles
// no branch of a check.
//
//   checks_overlap    memcpy ends the process when its two ranges overlap,
//                     with two equal ranges allowed: GCC emits memcpy(p, p,
//                     n) for a struct copied onto itself
//   checks_shadow     each symbol compares each whole range with the shadow
//                     of AddressSanitizer before its first access, so a
//                     range past a block gives a report of its first bad
//                     byte, also when memcmp stops at an earlier difference
//   checks_object     a typed entry compares each run with the size that GCC
//                     knows of its object, also when GCC knows the size only
//                     at run time (foundation/core/MemoryRuns.h)
//   uses_masked_arms  the forms take the masked loads and stores of
//                     AVX-512BW.  A sanitizer does not see a masked access,
//                     so a build under AddressSanitizer or ThreadSanitizer
//                     takes the arms of a level without them
struct MemoryProfile {
    bool checks_overlap = false;
    bool checks_shadow = false;
    bool checks_object = false;
    bool uses_masked_arms = true;

    [[nodiscard]] friend constexpr bool operator==(MemoryProfile const&, MemoryProfile const&) noexcept = default;
};

// The facts of a build that pick its profile: its sanitizers, and the test
// oracles of foundation/Platform.h, which each build with a sanitizer runs,
// also the build of the full UBSan, whose sanitizer has no macro.
struct MemoryBuild {
    bool has_address_sanitizer = false;
    bool has_thread_sanitizer = false;
    bool has_test_oracles = false;
};

[[nodiscard]] consteval MemoryProfile memory_profile_of(MemoryBuild build) noexcept {
    return MemoryProfile{.checks_overlap = build.has_test_oracles,
                         .checks_shadow = build.has_address_sanitizer,
                         .checks_object = build.has_test_oracles,
                         .uses_masked_arms = !build.has_address_sanitizer && !build.has_thread_sanitizer};
}

inline constexpr MemoryBuild kMemoryBuild{
#if defined(__SANITIZE_ADDRESS__)
    .has_address_sanitizer = true,
#endif
#if defined(__SANITIZE_THREAD__)
    .has_thread_sanitizer = true,
#endif
    .has_test_oracles = ::foundation::has_test_oracles,
};
inline constexpr MemoryProfile kMemoryProfile = memory_profile_of(kMemoryBuild);

// True when two ranges of size bytes overlap and do not start at the same
// byte.  Each difference of the two addresses wraps, so one of them is the
// distance and the other is a number past each size of a range.
[[nodiscard, gnu::always_inline]] inline bool overlaps_(unsigned char const* to, unsigned char const* from,
                                                        std::size_t size) noexcept {
    std::uintptr_t const forward = __builtin_bit_cast(std::uintptr_t, to) - __builtin_bit_cast(std::uintptr_t, from);
    std::uintptr_t const backward = __builtin_bit_cast(std::uintptr_t, from) - __builtin_bit_cast(std::uintptr_t, to);
    return forward != 0 && (forward < size || backward < size);
}

// Ends the process with a report of two ranges of size bytes that overlap in
// a copy whose contract is two ranges apart (src/foundation/os/MemoryReport.cpp).
[[noreturn, gnu::cold, gnu::noinline]] void refuse_overlap_(unsigned char const* to, unsigned char const* from,
                                                            std::size_t size) noexcept;

// Ends the process with a report of a run of size bytes that starts at first
// and goes past the end of its object, which holds held bytes from there
// (src/foundation/os/MemoryReport.cpp).
[[noreturn, gnu::cold, gnu::noinline]] void refuse_past_object_(void const* first, std::size_t size,
                                                                std::size_t held) noexcept;

// Ends the process with a report of a short run of count elements whose type
// gives at most most elements (src/foundation/os/MemoryReport.cpp).
[[noreturn, gnu::cold, gnu::noinline]] void refuse_past_most_(std::size_t count, std::size_t most) noexcept;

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
struct MemoryUnit<1> final {
    typedef std::uint8_t type __attribute__((aligned(1), may_alias));
};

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
// The type of a store past the caches, whose builtin takes lanes of long
// long.
typedef long long MemoryStreamChunk __attribute__((vector_size(kMemoryChunkBytes), may_alias));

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

// The store of a chunk at an address that is a multiple of the width, past
// the caches: a non-temporal store, which writes the line to memory through a
// buffer of write combining and reads no line first.  The stores of a copy
// are weakly ordered, so the copy ends them with a fence.  GCC gives no check
// of a sanitizer to the store, because it is a builtin of the target, so the
// helper gives the chunk to the sanitizer first (BuiltinAccess.h).  On
// aarch64 no copy stores past the caches, and the helper stores through them.
[[gnu::always_inline]] inline void stream_aligned_chunk_(unsigned char* at, MemoryChunk value) noexcept {
#if defined(__x86_64__)
    ::foundation::core::check_builtin_write(at, kMemoryChunkBytes);
    MemoryStreamChunk* const target = static_cast<MemoryStreamChunk*>(static_cast<void*>(at));
    MemoryStreamChunk const lanes = __builtin_bit_cast(MemoryStreamChunk, value);
#if defined(__AVX512F__)
    __builtin_ia32_movntdq512(target, lanes);
#elif defined(__AVX__)
    __builtin_ia32_movntdq256(target, lanes);
#else
    __builtin_ia32_movntdq(target, lanes);
#endif
#else
    store_aligned_chunk_(at, value);
#endif
}

// The fence after the stores past the caches of a copy or of a run of lines.
// The fence orders each of them before each later store.  On aarch64 no
// store goes past the caches, and the fence is nothing.
[[gnu::always_inline]] inline void fence_stores_past_caches_() noexcept {
#if defined(__x86_64__)
    __builtin_ia32_sfence();
#endif
}

// The store of the line of eight words at from to the line at to, past the
// caches.  Each line starts at an address that is a multiple of 64.
[[gnu::always_inline]] inline void stream_line_(std::uint64_t* to, std::uint64_t const* from) noexcept {
    unsigned char* const target = static_cast<unsigned char*>(static_cast<void*>(to));
    unsigned char const* const source = static_cast<unsigned char const*>(static_cast<void const*>(from));
    for (std::size_t offset = 0; offset < 64; offset += kMemoryChunkBytes) {
        stream_aligned_chunk_(target + offset, load_chunk_(source + offset));
    }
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
// to three bytes.  Each load comes before each store.  Each test of a word
// jumps out of the path, as in the memmove of glibc, so the copy of one byte
// takes no jump and each other count takes one.
[[gnu::always_inline]] inline void copy_small_(unsigned char* to, unsigned char const* from,
                                               std::size_t size) noexcept {
    if (size >= 8) [[unlikely]] {
        copy_two_<8>(to, from, size);
    } else if (size >= 4) [[unlikely]] {
        copy_two_<4>(to, from, size);
    } else if (size >= 2) [[unlikely]] {
        // The first byte, the byte at 1 of a size of 3, and the last byte.  A
        // size of 2 copies its first byte two times.  The core forwards a load
        // from the store buffer only when one store holds each byte of it.  A
        // move by 1 byte, again and again, loads what the move before it
        // stored.  Each split with a word of 2 bytes then loads a word whose
        // bytes come from two stores, or from a store and the cache, and that
        // load waits until the stores reach the cache.  A load of one byte
        // forwards at each distance.
        std::size_t const second = size & 1;
        unsigned char const first_byte = from[0];
        unsigned char const second_byte = from[second];
        unsigned char const last_byte = from[size - 1];
        to[0] = first_byte;
        to[second] = second_byte;
        to[size - 1] = last_byte;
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

// The place of the three aligned chunks at the end of a long copy up and of a
// long fill: three chunks before the last address of the target that is a
// multiple of the width.
[[nodiscard, gnu::always_inline]] inline std::size_t aligned_tail_of_(unsigned char const* to,
                                                                      std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    std::uintptr_t const target = address_of_(to);
    return ((target + size - 1) & ~std::uintptr_t{width - 1}) - target - 3 * width;
}

// The copy of more than eight chunks up from the start, as in the memmove of
// glibc.  The first chunk, the three aligned chunks at the end
// (aligned_tail_of_) and the last chunk are loaded first.  A loop then copies
// blocks of four chunks, from the first address of the target that is a
// multiple of the width, with aligned stores, while its block starts more than
// four chunks before the end.  At most four chunks stay, and the chunks at the
// end, then the first chunk, take them.  Each load of the loop reads bytes that
// no store has covered yet, also when the target is below an overlapping source.
//
// Only the first and the last chunk are not aligned.  A store that crosses a
// page costs some 20 ns on Zen 4c, as much as 1 KiB of a copy.  With four
// chunks at any address at one end, as in the memmove of glibc, a copy whose
// target ends up to 255 bytes past a page has such a store at x86-64-v4.  Here
// it is a target that ends up to 63 bytes past a page.
//
// With past_caches, the loop stores past the caches, for
// two ranges apart only, and a store fence ends the stores of the loop
// before the stores of the ends.  A store past the caches is weakly ordered:
// with no fence, a later store of the caller could reach another thread
// before it.  The fence orders each of them before each later store, so a
// release store of the caller after the copy publishes its bytes, and the
// copy keeps the memory model of a plain copy
// (test/fixy/test_os_memory_publish.cpp).
template <LoopStores Stores>
[[gnu::always_inline]] inline void copy_up_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    constexpr bool is_streaming = Stores != LoopStores::through_caches;
    constexpr std::size_t width = kMemoryChunkBytes;
    constexpr std::size_t block = 4 * width;
    std::size_t const end = size - block;
    std::size_t const tail = aligned_tail_of_(to, size);
    MemoryChunk const head = load_chunk_(from);
    MemoryChunk const tail_first = load_chunk_(from + tail);
    MemoryChunk const tail_second = load_chunk_(from + tail + width);
    MemoryChunk const tail_third = load_chunk_(from + tail + 2 * width);
    MemoryChunk const last = load_chunk_(from + size - width);
    std::size_t offset = width - (address_of_(to) & (width - 1));
    do {
        MemoryChunk const first = load_chunk_(from + offset);
        MemoryChunk const second = load_chunk_(from + offset + width);
        MemoryChunk const third = load_chunk_(from + offset + 2 * width);
        MemoryChunk const fourth = load_chunk_(from + offset + 3 * width);
        if constexpr (is_streaming) {
            stream_aligned_chunk_(to + offset, first);
            stream_aligned_chunk_(to + offset + width, second);
            stream_aligned_chunk_(to + offset + 2 * width, third);
            stream_aligned_chunk_(to + offset + 3 * width, fourth);
        } else {
            store_aligned_chunk_(to + offset, first);
            store_aligned_chunk_(to + offset + width, second);
            store_aligned_chunk_(to + offset + 2 * width, third);
            store_aligned_chunk_(to + offset + 3 * width, fourth);
        }
        offset += block;
    } while (offset < end);
    if constexpr (Stores == LoopStores::past_caches) fence_stores_past_caches_();
    store_aligned_chunk_(to + tail, tail_first);
    store_aligned_chunk_(to + tail + width, tail_second);
    store_aligned_chunk_(to + tail + 2 * width, tail_third);
    store_chunk_(to + size - width, last);
    store_chunk_(to, head);
}

// The copy of a page or more up from the start, whose loads run two blocks of
// four chunks ahead of its stores.  It loads the first chunk and the first two
// blocks, and it stores the first chunk.  Each turn loads the third block, and
// then stores the first one of the three.  After the loop it loads the chunks at
// the end, which are those of copy_up_, and it stores the last two blocks and
// these chunks.
//
// A core compares low bits of the address of a load with those of its older
// stores (the match of way_of_copy_).  A load of the loop comes before the store
// of each byte that lies less than two blocks before it.  So a target less than
// two blocks past the source in these bits gives no load of the loop a match.
//
// The order at the two ends has these reasons, measured on Zen 4c with 4 KiB
//   - The loads of the end come after the loop.  In front of it they delay the
//     first store, and a copy between two alignments takes 2 ns more.
//   - The first chunk comes before the loop.  Beside the last chunk it costs 10 ns
//     more when both cross a page.
//
// The form copies two ranges apart.  Its loads also give the bytes of the source
// for these overlaps: each one with the target below the source, and one with
// the target at most five chunks above the source.  memmove does not use that: an
// overlap takes copy_up_ or copy_down_.
[[gnu::always_inline]] inline void copy_up_ahead_(unsigned char* to, unsigned char const* from,
                                                  std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    constexpr std::size_t block = 4 * width;
    constexpr std::size_t lead = 2 * block;
    // The bound of the loop does not change in it, so it stays in a register.
    std::size_t const stop = size - lead - block;
    std::size_t const tail = aligned_tail_of_(to, size);
    MemoryChunk const head = load_chunk_(from);
    std::size_t offset = width - (address_of_(to) & (width - 1));
    MemoryChunk first = load_chunk_(from + offset);
    MemoryChunk second = load_chunk_(from + offset + width);
    MemoryChunk third = load_chunk_(from + offset + 2 * width);
    MemoryChunk fourth = load_chunk_(from + offset + 3 * width);
    MemoryChunk next_first = load_chunk_(from + offset + block);
    MemoryChunk next_second = load_chunk_(from + offset + block + width);
    MemoryChunk next_third = load_chunk_(from + offset + block + 2 * width);
    MemoryChunk next_fourth = load_chunk_(from + offset + block + 3 * width);
    store_chunk_(to, head);
    while (offset < stop) {
        MemoryChunk const ahead_first = load_chunk_(from + offset + lead);
        MemoryChunk const ahead_second = load_chunk_(from + offset + lead + width);
        MemoryChunk const ahead_third = load_chunk_(from + offset + lead + 2 * width);
        MemoryChunk const ahead_fourth = load_chunk_(from + offset + lead + 3 * width);
        store_aligned_chunk_(to + offset, first);
        store_aligned_chunk_(to + offset + width, second);
        store_aligned_chunk_(to + offset + 2 * width, third);
        store_aligned_chunk_(to + offset + 3 * width, fourth);
        first = next_first;
        second = next_second;
        third = next_third;
        fourth = next_fourth;
        next_first = ahead_first;
        next_second = ahead_second;
        next_third = ahead_third;
        next_fourth = ahead_fourth;
        offset += block;
    }
    MemoryChunk const tail_first = load_chunk_(from + tail);
    MemoryChunk const tail_second = load_chunk_(from + tail + width);
    MemoryChunk const tail_third = load_chunk_(from + tail + 2 * width);
    MemoryChunk const last = load_chunk_(from + size - width);
    store_aligned_chunk_(to + offset, first);
    store_aligned_chunk_(to + offset + width, second);
    store_aligned_chunk_(to + offset + 2 * width, third);
    store_aligned_chunk_(to + offset + 3 * width, fourth);
    store_aligned_chunk_(to + offset + block, next_first);
    store_aligned_chunk_(to + offset + block + width, next_second);
    store_aligned_chunk_(to + offset + block + 2 * width, next_third);
    store_aligned_chunk_(to + offset + block + 3 * width, next_fourth);
    store_aligned_chunk_(to + tail, tail_first);
    store_aligned_chunk_(to + tail + width, tail_second);
    store_aligned_chunk_(to + tail + 2 * width, tail_third);
    store_chunk_(to + size - width, last);
}

// The copy of more than eight chunks down from the end, as in the memmove of
// glibc.  The first chunk, the three aligned chunks after it (the ends of
// copy_up_) and the last chunk are loaded first.  A loop then copies blocks of
// four chunks down, from the last address of the target that is a multiple of
// the width and that starts a block before the last chunk, with aligned stores,
// while its block starts after the start of the target.  At most four chunks
// stay, and the chunks at the start, then the last chunk, take them.  Each load
// of the loop reads bytes that no store has covered yet, also when the target is
// above an overlapping source.
[[gnu::always_inline]] inline void copy_down_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    constexpr std::size_t block = 4 * width;
    std::uintptr_t const target = address_of_(to);
    std::size_t const start = width - (target & (width - 1));
    MemoryChunk const head = load_chunk_(from);
    MemoryChunk const start_first = load_chunk_(from + start);
    MemoryChunk const start_second = load_chunk_(from + start + width);
    MemoryChunk const start_third = load_chunk_(from + start + 2 * width);
    MemoryChunk const last = load_chunk_(from + size - width);
    std::size_t offset = ((target + size - block - 1) & ~std::uintptr_t{width - 1}) - target;
    while (true) {
        MemoryChunk const fourth = load_chunk_(from + offset + 3 * width);
        MemoryChunk const third = load_chunk_(from + offset + 2 * width);
        MemoryChunk const second = load_chunk_(from + offset + width);
        MemoryChunk const first = load_chunk_(from + offset);
        store_aligned_chunk_(to + offset + 3 * width, fourth);
        store_aligned_chunk_(to + offset + 2 * width, third);
        store_aligned_chunk_(to + offset + width, second);
        store_aligned_chunk_(to + offset, first);
        if (offset <= block) break;
        offset -= block;
    }
    store_chunk_(to, head);
    store_aligned_chunk_(to + start, start_first);
    store_aligned_chunk_(to + start + width, start_second);
    store_aligned_chunk_(to + start + 2 * width, start_third);
    store_chunk_(to + size - width, last);
}

// The way of a copy of more than eight chunks: copy_up_, copy_up_ahead_ or
// copy_down_.
enum class CopyWay : std::uint8_t {
    up,
    up_ahead,
    down,
};

// The way of a copy of size bytes of two ranges apart.  distance is the target
// less the source.  Each way gives the same bytes, so a wrong one costs speed
// only.
//
// Match
//   A core compares the low bits of the physical address of a load with those of
//   its older stores.  copy_up_ loads each block after it stores the block before
//   it.  When the target lies a small distance past the source in these bits,
//   each load waits for a store that it does not need.  copy_down_ loads each
//   block below its stores, and copy_up_ahead_ loads two blocks ahead of them, so
//   neither gets a match at a distance below eight chunks.  Zen 4c compares 16
//   bits.  A program knows only the low 12, the place in the page, so a copy at a
//   small distance in the page gets the match in one of 16 pages.
//
// Rule
//   less than a page   down below eight chunks in the page and up from there, as
//                      in the memmove of glibc
//   a page or more     up_ahead at 1 byte to eight chunks less 1 byte in the
//                      page, and up at each other distance
//   aarch64            the rule of less than a page for each size, because no way
//                      is measured there
//
// Measured on Zen 4c, with 4 KiB at x86-64-v4 where no other size or level stands
//   - Into a target that no cache holds, each way up is faster than the way down
//     from one page on.  From page to page it takes 262 ns up and 362 ns down in
//     pages of 4 KiB.  Below a page the ways are level there.
//   - Below a page, a warm copy of 257 to 640 bytes takes 5 to 20 percent less
//     time down at x86-64-v3.
//   - At the distance 0 the physical distance is a multiple of a page, and each
//     load of copy_up_ reads ahead of each store, so no load gets a match.
//   - Warm at the distance 256 with a match, up_ahead copies 67 bytes in one ns,
//     up 18 and down 68.  With no match each way copies 68.
//   - The loads of the end of up_ahead come after the loop, so they get a match
//     above five chunks.  At the distance 511 it takes 76 ns and down 68 ns.
//   - Two blocks move the match of up_ahead to the distances after them, so it
//     ends at eight chunks.  With a match at the distance 640, up_ahead copies 21
//     bytes in one ns, up 40 and down 69, and at 1024 they copy 37, 58 and 69.
//   - Where the source and the target together fill the cache of level 1, at 28 to
//     36 KiB, a warm up_ahead takes from 10 percent less to 15 percent more time
//     than down, by the distance.  Below and above that they are level.
[[nodiscard, gnu::always_inline]] constexpr CopyWay way_of_copy_(std::uintptr_t distance,
                                                                 [[maybe_unused]] std::size_t size) noexcept {
    constexpr std::size_t page = 4096;
    constexpr std::size_t band = 8 * kMemoryChunkBytes;
    std::uintptr_t const page_distance = distance & (page - 1);
#if defined(__x86_64__)
    if (size >= page) return page_distance != 0 && page_distance < band ? CopyWay::up_ahead : CopyWay::up;
#endif
    return page_distance < band ? CopyWay::down : CopyWay::up;
}

// The copy of more than eight chunks in a way, with stores through the caches.
[[gnu::always_inline]] inline void copy_in_way_(unsigned char* to, unsigned char const* from, std::size_t size,
                                                CopyWay way) noexcept {
    if (way == CopyWay::up) {
        copy_up_<LoopStores::through_caches>(to, from, size);
    } else if (way == CopyWay::up_ahead) {
        copy_up_ahead_(to, from, size);
    } else {
        copy_down_(to, from, size);
    }
}

// The copy of more than eight chunks.  An overlap with the target above the
// source runs down from the end, and an overlap with the target below the
// source runs up from the start, so each load reads bytes that no store has
// covered yet.  Two ranges apart take the way of way_of_copy_.
// On x86-64, two ranges apart of at least stream_bytes run up with stores
// past the caches, as in the memmove of glibc: a store past the caches reads
// no line of the target, and it leaves the caches to the other data of the
// program.  The threshold comes by reference, so the form reads the start fact
// only for two ranges apart, and the harness of the forms gives its own one
// (test/foundation/memory_harness.h).  Each other target stores through the
// caches and reads no threshold.
[[gnu::always_inline]] inline void copy_long_(unsigned char* to, unsigned char const* from, std::size_t size,
                                              [[maybe_unused]] std::size_t const& stream_bytes) noexcept {
    std::uintptr_t const target = address_of_(to);
    std::uintptr_t const source = address_of_(from);
    bool const is_apart = target - source >= size && source - target >= size;
#if defined(__x86_64__)
    if (is_apart && size >= __atomic_load_n(&stream_bytes, __ATOMIC_ACQUIRE)) [[unlikely]] {
        copy_up_<LoopStores::past_caches>(to, from, size);
        return;
    }
#endif
    CopyWay const overlap_way = target < source ? CopyWay::up : CopyWay::down;
    copy_in_way_(to, from, size, is_apart ? way_of_copy_(target - source, size) : overlap_way);
}

// The copy of more than eight chunks of two ranges apart, with the stores of
// the class.  The caller proves that the ranges share no byte, so the copy
// tests no overlap.  It takes the way of way_of_copy_, as copy_long_ does.
template <StoreClass Store>
[[gnu::always_inline]] inline void copy_apart_long_(unsigned char* to, unsigned char const* from, std::size_t size,
                                                    [[maybe_unused]] std::size_t const& stream_bytes) noexcept {
    if constexpr (Store == StoreClass::past_caches) {
        copy_up_<LoopStores::past_caches>(to, from, size);
        return;
    }
#if defined(__x86_64__)
    if constexpr (Store == StoreClass::by_start_fact) {
        if (size >= __atomic_load_n(&stream_bytes, __ATOMIC_ACQUIRE)) [[unlikely]] {
            copy_up_<LoopStores::past_caches>(to, from, size);
            return;
        }
    }
#endif
    copy_in_way_(to, from, size, way_of_copy_(address_of_(to) - address_of_(from), size));
}

// The copy of fewer bytes than one chunk: two units of 32 or 16 bytes, one at
// each end, or the words of copy_small_.
[[gnu::always_inline]] inline void copy_less_than_chunk_(unsigned char* to, unsigned char const* from,
                                                         std::size_t size) noexcept {
#if defined(__AVX512F__)
    if (size >= 32) [[unlikely]] {
        copy_two_<32>(to, from, size);
        return;
    }
#endif
#if defined(__AVX__)
    if (size >= 16) [[unlikely]] {
        copy_two_<16>(to, from, size);
        return;
    }
#endif
    copy_small_(to, from, size);
}

// The classes of the copy come in the order of the memmove of glibc: a copy of
// one to two chunks tests two counts and takes no jump, a shorter copy jumps
// to the units of its count, and a longer copy jumps to four, eight or more
// chunks.  A copy of more than eight chunks takes the stream threshold of the
// start fact, or the one of the caller.
[[gnu::always_inline]] inline void copy_bytes_(unsigned char* to, unsigned char const* from, std::size_t size,
                                               std::size_t const& stream_bytes = memory_starts_.copy) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    if (size < width) [[unlikely]] {
        copy_less_than_chunk_(to, from, size);
    } else if (size <= 2 * width) [[likely]] {
        copy_two_<width>(to, from, size);
    } else if (size <= 4 * width) {
        copy_four_(to, from, size);
    } else if (size <= 8 * width) {
        copy_eight_(to, from, size);
    } else {
        copy_long_(to, from, size, stream_bytes);
    }
}

// The copy of two ranges apart, with the classes of copy_bytes_ and the stores
// of the class Store.
template <StoreClass Store>
[[gnu::always_inline]] inline void copy_apart_bytes_(unsigned char* to, unsigned char const* from, std::size_t size,
                                                     std::size_t const& stream_bytes = memory_starts_.copy) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    if (size < width) [[unlikely]] {
        copy_less_than_chunk_(to, from, size);
    } else if (size <= 2 * width) [[likely]] {
        copy_two_<width>(to, from, size);
    } else if (size <= 4 * width) {
        copy_four_(to, from, size);
    } else if (size <= 8 * width) {
        copy_eight_(to, from, size);
    } else {
        copy_apart_long_<Store>(to, from, size, stream_bytes);
    }
}

// The pieces of a copy of a constant count
//   Each byte is in one piece, and the widest piece comes first: each whole
//   chunk, then one piece for each bit of the rest.  A copy of 24 bytes takes
//   one piece of 16 bytes and one of 8.  No two pieces overlap, because an overlap
//   makes a reader wait.  A core forwards a load from its store buffer only when
//   one store holds each byte of it.  A reader that takes the same bytes with
//   the same pieces then finds each load in one store.  At an overlap, one of its
//   loads needs the bytes of two stores, so it waits until both reach the cache.
//
//   A piece starts at a multiple of its width in the run.  So a field of at most
//   one chunk that lies at a multiple of its own width is in one piece too.
//
//   Measures on a core of Zen 4c, at some counts from 7 to 248 bytes:
//   - In a chain, where each copy reads what the copy before it stored, a copy
//     with an overlap takes 19 to 31 cycles at x86-64-v3.  A copy with these
//     pieces takes 2 to 12.
//   - An overlap saves moves when the rest of the count has more than two bits:
//     one for 28 bytes, and four for 63 bytes at x86-64-v4.  A copy whose bytes
//     no load reads soon then takes up to two cycles more with these pieces.
struct CopyPiece final {
    std::size_t offset = 0;
    std::size_t width = 0;
};

// The count of the pieces of a copy of bytes.
[[nodiscard]] consteval std::size_t count_copy_pieces_(std::size_t bytes) noexcept {
    std::size_t count = bytes / kMemoryChunkBytes;
    for (std::size_t rest = bytes % kMemoryChunkBytes; rest != 0; rest &= rest - 1)
        ++count;
    return count;
}

// The piece at a place, for a place below the count of the pieces of bytes.
[[nodiscard]] consteval CopyPiece copy_piece_at_(std::size_t bytes, std::size_t place) noexcept {
    CopyPiece piece{};
    for (std::size_t at = 0; at <= place; ++at) {
        piece.offset += piece.width;
        std::size_t const rest = bytes - piece.offset;
        piece.width = kMemoryChunkBytes;
        while (piece.width > rest)
            piece.width /= 2;
    }
    return piece;
}

// The places of Count pieces as a pack.
template <std::size_t... Places>
struct CopyPlaces final {};
template <std::size_t Count>
using copy_places_t = CopyPlaces<__integer_pack(Count)...>;

// The load and the store of the piece at a place of a copy of Bytes bytes.
template <std::size_t Bytes, std::size_t Place>
[[nodiscard, gnu::always_inline]] inline auto load_piece_(unsigned char const* from) noexcept {
    constexpr CopyPiece piece = copy_piece_at_(Bytes, Place);
    return load_unit_<piece.width>(from + piece.offset);
}
template <std::size_t Bytes, std::size_t Place>
[[gnu::always_inline]] inline void
store_piece_(unsigned char* to, typename MemoryUnit<copy_piece_at_(Bytes, Place).width>::type value) noexcept {
    constexpr CopyPiece piece = copy_piece_at_(Bytes, Place);
    store_unit_<piece.width>(to + piece.offset, value);
}

// The stores of the pieces at Places, whose loads are done.  A function holds the
// values and no generic lambda.  GCC counts the generic parameters of a unit and gives
// the count in its messages, so a lambda here would change the message of each later
// one in each unit that includes this header.
template <std::size_t Bytes, std::size_t... Places, class... Held>
[[gnu::always_inline]] inline void store_pieces_(unsigned char* to, CopyPlaces<Places...>,
                                                 Held const... held) noexcept {
    (store_piece_<Bytes, Places>(to, held), ...);
}

// The copy of the pieces at Places: with each load before the first store, and
// with each load right before its store.
template <std::size_t Bytes, std::size_t... Places>
[[gnu::always_inline]] inline void copy_held_pieces_(unsigned char* to, unsigned char const* from,
                                                     CopyPlaces<Places...>) noexcept {
    store_pieces_<Bytes>(to, CopyPlaces<Places...>{}, load_piece_<Bytes, Places>(from)...);
}
template <std::size_t Bytes, std::size_t... Places>
[[gnu::always_inline]] inline void copy_pieces_in_turn_(unsigned char* to, unsigned char const* from,
                                                        CopyPlaces<Places...>) noexcept {
    (store_piece_<Bytes, Places>(to, load_piece_<Bytes, Places>(from)), ...);
}

// The copy of Bytes bytes, a constant count of at most eight chunks, in its
// pieces.  It holds also when the two ranges overlap, because each load comes
// before the first store.
template <std::size_t Bytes>
    requires(Bytes > 0 && Bytes <= 8 * kMemoryChunkBytes)
[[gnu::always_inline]] inline void copy_constant_(unsigned char* to, unsigned char const* from) noexcept {
    copy_held_pieces_<Bytes>(to, from, copy_places_t<count_copy_pieces_(Bytes)>{});
}

// The same copy of two ranges apart.  It stores each piece before it loads the
// next one, so it holds one register at a time.
template <std::size_t Bytes>
    requires(Bytes > 0 && Bytes <= 8 * kMemoryChunkBytes)
[[gnu::always_inline]] inline void copy_apart_constant_(unsigned char* to, unsigned char const* from) noexcept {
    copy_pieces_in_turn_<Bytes>(to, from, copy_places_t<count_copy_pieces_(Bytes)>{});
}

// The most bytes of a short run.  It is at most eight chunks at each level.
inline constexpr std::size_t kShortRunBytes = 128;

// The width of the words of a short run whose elements have a size: 8 or 4
// bytes, or 0 for elements that hold no whole number of such words.
[[nodiscard]] consteval std::size_t short_word_bytes_(std::size_t element) noexcept {
    return element % 8 == 0 ? 8 : element % 4 == 0 ? 4 : 0;
}

// The move of Count words, each one through a general register, with no loop.
// Count is a power of two.  The empty asm statement hides the word from GCC,
// which else joins the moves of neighbor words into one wide load.  A core
// forwards a load from its store buffer only when one store holds each byte of
// it.  So a wide load of words that single stores wrote a moment before waits
// until those stores reach the cache, and a load of one word does not wait.  A
// word that two stores of its halves wrote still waits.
template <std::size_t Width, std::size_t Count>
[[gnu::always_inline]] inline void move_words_(unsigned char* to, unsigned char const* from) noexcept {
    if constexpr (Count == 1) {
        auto word = load_unit_<Width>(from);
        asm("" : "+r"(word));
        store_unit_<Width>(to, word);
    } else {
        move_words_<Width, Count / 2>(to, from);
        move_words_<Width, Count / 2>(to + Count / 2 * Width, from + Count / 2 * Width);
    }
}

// The copy of the parts of size of at most Part words: one part for each bit of
// the count of words, the largest first.  A run has at most Most words, so the
// largest part starts at its first byte.  Each count is a multiple of Least
// words, so a part below the lowest bit of Least does not occur.
template <std::size_t Width, std::size_t Part, std::size_t Most, std::size_t Least>
[[gnu::always_inline]] inline void copy_parts_(unsigned char* to, unsigned char const* from,
                                               std::size_t size) noexcept {
    constexpr std::size_t bytes = Part * Width;
    if ((size & bytes) != 0) {
        // The bytes of the larger parts, which come first in the run.
        std::size_t const larger = 2 * Part > Most ? 0 : size & ~(2 * bytes - 1);
        move_words_<Width, Part>(to + larger, from + larger);
    }
    if constexpr (Part > 1 && Least % Part != 0) copy_parts_<Width, Part / 2, Most, Least>(to, from, size);
}

// The copy of a size of at most two units of Width bytes with two units, one at
// each end, and of a smaller size with smaller units.  A width that no size
// from Least to Most takes has no test.
template <std::size_t Width, std::size_t Most, std::size_t Least>
[[gnu::always_inline]] inline void copy_ends_(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    if constexpr (Width == 8 && Least == 1) {
        copy_small_(to, from, size);
    } else if constexpr (Width > Most) {
        copy_ends_<Width / 2, Most, Least>(to, from, size);
    } else if constexpr (2 * Width > Least) {
        if (size >= Width) {
            copy_two_<Width>(to, from, size);
        } else {
            copy_ends_<Width / 2, Most, Least>(to, from, size);
        }
    }
}

// The copy of two ranges apart of at most Most bytes, a whole number of
// elements of Least bytes, with no call and no loop.  Elements of whole words
// move word by word.  Smaller elements take wide units at both ends, because a
// move for each element would be up to 128 moves.  Such a copy of elements that
// single stores wrote a moment before waits for those stores.  A size of 0
// writes nothing.
template <std::size_t Most, std::size_t Least>
    requires(Least > 0 && Least <= Most && Most <= kShortRunBytes)
[[gnu::always_inline]] inline void copy_short_(unsigned char* to, unsigned char const* from,
                                               std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    if constexpr (constexpr std::size_t word = short_word_bytes_(Least); word != 0) {
        // The largest part is the largest power of two in the most words.
        constexpr std::size_t largest = std::size_t{1} << (63 - __builtin_clzll(Most / word));
        copy_parts_<word, largest, Most / word, Least / word>(to, from, size);
    } else {
        if constexpr (Most > 4 * width) {
            if (size > 4 * width) {
                copy_eight_(to, from, size);
                return;
            }
        }
        if constexpr (Most > 2 * width) {
            if (size > 2 * width) {
                copy_four_(to, from, size);
                return;
            }
        }
        copy_ends_<width, Most, Least>(to, from, size);
    }
}

// A chunk with the value in each byte or in each word, through one broadcast and
// no multiply.
template <class Value>
[[nodiscard, gnu::always_inline]] inline MemoryChunk spread_chunk_(Value value) noexcept {
    typedef Value Values __attribute__((vector_size(kMemoryChunkBytes)));
    Values const values = Values{} + value;
    return __builtin_bit_cast(MemoryChunk, values);
}

// The low Width bytes of a chunk, as a unit of Width bytes.  A unit of 16 or
// 32 bytes is the low part of the register of the chunk, so it costs no
// instruction.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline typename MemoryUnit<Width>::type low_unit_(MemoryChunk chunk) noexcept {
    if constexpr (Width == kMemoryChunkBytes) {
        return chunk;
    } else if constexpr (Width == 32) {
        return __builtin_shufflevector(chunk, chunk, 0, 1, 2, 3);
    } else if constexpr (Width == 16) {
        return __builtin_shufflevector(chunk, chunk, 0, 1);
    } else if constexpr (Width == 8) {
        return chunk[0];
    } else if constexpr (Width == 4) {
        return static_cast<std::uint32_t>(chunk[0] & 0xFFFFFFFFU);
    } else {
        return static_cast<std::uint16_t>(chunk[0] & 0xFFFFU);
    }
}

// The fill of more than half and at most all of two units of Width bytes:
// one at each end.
template <std::size_t Width>
[[gnu::always_inline]] inline void fill_two_(unsigned char* to, MemoryChunk chunk, std::size_t size) noexcept {
    typename MemoryUnit<Width>::type const unit = low_unit_<Width>(chunk);
    store_unit_<Width>(to, unit);
    store_unit_<Width>(to + size - Width, unit);
}

// The fill of fewer than 16 bytes: two words, one at each end, or one byte.
// Each test of a word jumps out of the path, as in the memset of glibc.
[[gnu::always_inline]] inline void fill_small_(unsigned char* to, MemoryChunk chunk, std::size_t size) noexcept {
    if (size >= 8) [[unlikely]] {
        fill_two_<8>(to, chunk, size);
    } else if (size >= 4) [[unlikely]] {
        fill_two_<4>(to, chunk, size);
    } else if (size >= 2) [[unlikely]] {
        fill_two_<2>(to, chunk, size);
    } else if (size == 1) {
        to[0] = static_cast<unsigned char>(chunk[0] & 0xFFU);
    }
}

// The fill of fewer bytes than one chunk.  With AVX-512BW it is one masked
// store of the chunk, as in the memset of glibc: the mask keeps the bytes of
// the range, and a masked store writes no byte that its mask drops, so it
// faults on no byte past the range.  A masked store that crosses a page costs
// four times more, also for the bytes that its mask drops, so a target in the
// last 63 bytes of a page of 4096 bytes takes the stores of a level with no
// AVX-512BW, as glibc does.  A sanitizer sees no access of a masked store, so
// a build under one takes no masked store (MemoryProfile).  Without the
// masked store, two units of 32 or 16 bytes at the two ends, or the words of
// fill_small_, take it.
[[gnu::always_inline]] inline void fill_less_than_chunk_(unsigned char* to, MemoryChunk chunk,
                                                         std::size_t size) noexcept {
#if defined(__AVX512BW__) && defined(__BMI2__)
    if constexpr (kMemoryProfile.uses_masked_arms) {
        if ((address_of_(to) & 4095U) <= 4096U - 64U) [[likely]] {
            typedef char Chars __attribute__((vector_size(64)));
            unsigned long long const keep = __builtin_ia32_bzhi_di(~0ULL, size);
            __builtin_ia32_storedquqi512_mask(static_cast<char*>(static_cast<void*>(to)),
                                              __builtin_bit_cast(Chars, chunk), keep);
            return;
        }
    }
#endif
#if defined(__AVX512F__)
    if (size >= 32) [[unlikely]] {
        fill_two_<32>(to, chunk, size);
        return;
    }
#endif
#if defined(__AVX__)
    if (size >= 16) [[unlikely]] {
        fill_two_<16>(to, chunk, size);
        return;
    }
#endif
    fill_small_(to, chunk, size);
}

// The fill of more than eight chunks: an unaligned chunk at the start, a
// loop of four aligned chunks up to the block of the end, and the chunks at the
// end of copy_up_, of which only the last one is not aligned.  It stands in the
// body of the fill, so the value stays in
// its vector register and a long fill makes no call.  With past_caches, the
// loop stores past the caches, and a store fence ends its stores before the
// stores of the end.
template <LoopStores Stores>
[[gnu::always_inline]] inline void fill_long_(unsigned char* to, MemoryChunk chunk, std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    constexpr std::size_t block = 4 * width;
    store_chunk_(to, chunk);
    for (std::size_t offset = width - (address_of_(to) & (width - 1)); offset < size - block; offset += block) {
        if constexpr (Stores == LoopStores::through_caches) {
            store_aligned_chunk_(to + offset, chunk);
            store_aligned_chunk_(to + offset + width, chunk);
            store_aligned_chunk_(to + offset + 2 * width, chunk);
            store_aligned_chunk_(to + offset + 3 * width, chunk);
        } else {
            stream_aligned_chunk_(to + offset, chunk);
            stream_aligned_chunk_(to + offset + width, chunk);
            stream_aligned_chunk_(to + offset + 2 * width, chunk);
            stream_aligned_chunk_(to + offset + 3 * width, chunk);
        }
    }
    if constexpr (Stores == LoopStores::past_caches) fence_stores_past_caches_();
    std::size_t const tail = aligned_tail_of_(to, size);
    store_aligned_chunk_(to + tail, chunk);
    store_aligned_chunk_(to + tail + width, chunk);
    store_aligned_chunk_(to + tail + 2 * width, chunk);
    store_chunk_(to + size - width, chunk);
}

// The fill with a chunk that holds the value.  The classes come in the order of
// the memset of glibc: a fill of one to two chunks tests two counts and takes no
// jump, a shorter fill jumps to fill_less_than_chunk_, and a longer fill jumps to
// four, eight or more chunks.  A fill of more than eight chunks takes the stores
// of the class Store.
template <StoreClass Store>
[[gnu::always_inline]] inline void fill_with_chunk_(unsigned char* to, MemoryChunk chunk, std::size_t size) noexcept {
    constexpr std::size_t width = kMemoryChunkBytes;
    if (size < width) {
        fill_less_than_chunk_(to, chunk, size);
    } else if (size <= 2 * width) [[likely]] {
        store_chunk_(to, chunk);
        store_chunk_(to + size - width, chunk);
    } else if (size <= 4 * width) {
        store_chunk_(to, chunk);
        store_chunk_(to + width, chunk);
        store_chunk_(to + size - 2 * width, chunk);
        store_chunk_(to + size - width, chunk);
    } else if (size <= 8 * width) {
        // The four chunks at the start, then the four at the end, in the
        // order of the addresses, as in the memset of glibc.
        unsigned char* const target_end = to + size - 4 * width;
        store_chunk_(to, chunk);
        store_chunk_(to + width, chunk);
        store_chunk_(to + 2 * width, chunk);
        store_chunk_(to + 3 * width, chunk);
        store_chunk_(target_end, chunk);
        store_chunk_(target_end + width, chunk);
        store_chunk_(target_end + 2 * width, chunk);
        store_chunk_(target_end + 3 * width, chunk);
    } else {
        fill_long_<Store == StoreClass::past_caches ? LoopStores::past_caches : LoopStores::through_caches>(to, chunk,
                                                                                                            size);
    }
}

// The fill of bytes.
template <StoreClass Store = StoreClass::by_start_fact>
[[gnu::always_inline]] inline void fill_bytes_(unsigned char* to, unsigned char value, std::size_t size) noexcept {
    fill_with_chunk_<Store>(to, spread_chunk_(value), size);
}

// The fill of count words of 2, 4 or 8 bytes.  The target is a multiple of the
// width of a word.  Each store of the classes then starts a whole number of words
// after the first word, so each word of the chunk lands on a word of the run.
template <class Word>
    requires(sizeof(Word) == 2 || sizeof(Word) == 4 || sizeof(Word) == 8)
[[gnu::always_inline]] inline void fill_words_(unsigned char* to, std::size_t count, Word word) noexcept {
    fill_with_chunk_<StoreClass::by_start_fact>(to, spread_chunk_(word), count * sizeof(Word));
}

// The builtins of a typed entry
//
// GCC knows each builtin: it gives its target back, it writes only its target,
// and it keeps no address.  So the caller of a builtin saves fewer registers than
// the caller of a body that GCC does not know.  GCC can also learn the count of a
// run after it inlines a door, such as the count of a window of a fixed extent.
// It then expands the builtin into units in line: up to 16 chunks for a copy of
// two runs apart and for a fill, and up to 256 bytes for a copy of two runs that
// can overlap.  Each other builtin is a call of the C symbol.  The symbol memmove
// runs copy_bytes_ and the symbol memset runs fill_bytes_, so a copy of two runs
// that can overlap and a fill through the caches always take the builtin.  No form
// of a C symbol calls these functions.

// The most bytes of a run of a known count that takes the builtin although a body
// exists for its facts: a copy of two runs apart, and a fill past the caches.  A
// run past the caches of more than eight chunks keeps the stores of its class.
template <StoreClass Store>
inline constexpr std::size_t kKnownRunBytes = (Store == StoreClass::past_caches ? 8 : 16) * kMemoryChunkBytes;

// The most bytes of a constant count whose copy takes its pieces in line
// (CopyPiece): eight chunks, and at most 256 bytes for two runs that can
// overlap, as the builtin.  The copy of such runs loads each piece before the
// first store, so a longer one would fill the registers of its caller.
template <RunRelation Relation>
inline constexpr std::size_t kConstantRunBytes =
    Relation == RunRelation::may_overlap && 8 * kMemoryChunkBytes > 256 ? 256 : 8 * kMemoryChunkBytes;

// The copy of size bytes with the builtin of the relation of its two runs.
template <RunRelation Relation>
[[gnu::always_inline]] inline void copy_by_builtin_(unsigned char* to, unsigned char const* from,
                                                    std::size_t size) noexcept {
    if constexpr (Relation == RunRelation::apart) {
        __builtin_memcpy(to, from, size);
    } else {
        __builtin_memmove(to, from, size);
    }
}

[[gnu::always_inline]] inline void fill_by_builtin_(unsigned char* to, unsigned char value, std::size_t size) noexcept {
    __builtin_memset(to, value, size);
}

// The difference of two bytes as unsigned char.
[[nodiscard, gnu::always_inline]] constexpr int byte_difference_(unsigned char left, unsigned char right) noexcept {
    return static_cast<int>(left) - static_cast<int>(right);
}

// The difference of the first different byte of two words of 8 bytes that
// differ.  The lowest address is the lowest byte on each target of the base.
[[nodiscard, gnu::always_inline]] inline int word_difference_(std::uint64_t left, std::uint64_t right) noexcept {
    int const shift = __builtin_ctzll(left ^ right) & ~7;
    return byte_difference_(static_cast<unsigned char>((left >> shift) & 0xFFU),
                            static_cast<unsigned char>((right >> shift) & 0xFFU));
}

// The compare of at most 16 bytes.  A size of 8 or more takes the word of 8
// bytes at each end.  A size of 2 to 7 joins the two words of 4 or 2 bytes at
// the two ends into one word, the start in its low half.  The lowest byte
// that differs in that word is the first byte that differs in the range,
// because the bytes that the two words share are in the low half too.
[[nodiscard, gnu::always_inline]] inline int compare_short_(unsigned char const* left, unsigned char const* right,
                                                            std::size_t size) noexcept {
    if (size >= 8) {
        std::uint64_t const left_head = load_unit_<8>(left);
        std::uint64_t const right_head = load_unit_<8>(right);
        std::uint64_t const left_tail = load_unit_<8>(left + size - 8);
        std::uint64_t const right_tail = load_unit_<8>(right + size - 8);
        if (((left_head ^ right_head) | (left_tail ^ right_tail)) == 0) [[likely]]
            return 0;
        if (left_head != right_head) return word_difference_(left_head, right_head);
        return word_difference_(left_tail, right_tail);
    }
    if (size >= 4) {
        std::uint64_t const left_word =
            std::uint64_t{load_unit_<4>(left)} | (std::uint64_t{load_unit_<4>(left + size - 4)} << 32);
        std::uint64_t const right_word =
            std::uint64_t{load_unit_<4>(right)} | (std::uint64_t{load_unit_<4>(right + size - 4)} << 32);
        return left_word == right_word ? 0 : word_difference_(left_word, right_word);
    }
    if (size >= 2) {
        std::uint64_t const left_word =
            std::uint64_t{load_unit_<2>(left)} | (std::uint64_t{load_unit_<2>(left + size - 2)} << 16);
        std::uint64_t const right_word =
            std::uint64_t{load_unit_<2>(right)} | (std::uint64_t{load_unit_<2>(right + size - 2)} << 16);
        return left_word == right_word ? 0 : word_difference_(left_word, right_word);
    }
    if (size == 1) return byte_difference_(left[0], right[0]);
    return 0;
}

// The largest constant count of an equal compare in line: eight words of each
// range.
inline constexpr std::size_t kEqualConstantBytes = 64;

// The width of the units of an equal compare of a constant count of at least 8
// bytes: the widest one that fits, up to 32 bytes with AVX and 16 bytes with
// SSE2.  A core of Zen 4 runs a load of 64 bytes as two loads of 32 bytes.  On
// aarch64 the widest unit is a word, because the test of a vector for zero
// moves it to the general registers.
[[nodiscard]] consteval std::size_t equal_unit_bytes_([[maybe_unused]] std::size_t size) noexcept {
#if defined(__AVX__)
    if (size >= 32) return 32;
#endif
#if defined(__x86_64__)
    if (size >= 16) return 16;
#endif
    return 8;
}

// True when each byte of a unit of equal_unit_bytes_ is zero.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline bool is_zero_unit_(typename MemoryUnit<Width>::type unit) noexcept {
    if constexpr (Width == 8) {
        return unit == 0;
    }
#if defined(__AVX__)
    else if constexpr (Width == 32) {
        typedef long long Lanes __attribute__((vector_size(32)));
        Lanes const lanes = __builtin_bit_cast(Lanes, unit);
        return __builtin_ia32_ptestz256(lanes, lanes) != 0;
    }
#endif
#if defined(__SSE4_1__)
    else if constexpr (Width == 16) {
        typedef long long Lanes __attribute__((vector_size(16)));
        Lanes const lanes = __builtin_bit_cast(Lanes, unit);
        return __builtin_ia32_ptestz128(lanes, lanes) != 0;
    }
#elif defined(__x86_64__)
    else if constexpr (Width == 16) {
        typedef char Bytes __attribute__((vector_size(16)));
        Bytes const zero_bytes = __builtin_bit_cast(Bytes, __builtin_bit_cast(Bytes, unit) == Bytes{});
        return __builtin_ia32_pmovmskb128(zero_bytes) == 0xFFFF;
    }
#endif
}

// True when the Bytes bytes of two ranges are the same, a constant count.  The
// units of the ranges are the widest ones that fit (equal_unit_bytes_), and a
// last unit ends at the end of the range.  The form joins the bits that differ
// in each pair of units, so it takes one test.
template <std::size_t Bytes>
    requires(Bytes > 0 && Bytes <= kEqualConstantBytes)
[[nodiscard, gnu::always_inline]] inline bool equal_constant_(unsigned char const* left,
                                                              unsigned char const* right) noexcept {
    if constexpr (Bytes == 1) {
        return left[0] == right[0];
    } else if constexpr (Bytes < 8) {
        constexpr std::size_t width = Bytes >= 4 ? 4 : 2;
        std::uint64_t const head = std::uint64_t{load_unit_<width>(left)} ^ std::uint64_t{load_unit_<width>(right)};
        std::uint64_t const tail = std::uint64_t{load_unit_<width>(left + Bytes - width)}
                                 ^ std::uint64_t{load_unit_<width>(right + Bytes - width)};
        return (head | tail) == 0;
    } else {
        constexpr std::size_t width = equal_unit_bytes_(Bytes);
        typename MemoryUnit<width>::type difference{};
#pragma GCC unroll 8
        for (std::size_t offset = 0; offset + width <= Bytes; offset += width) {
            difference |= load_unit_<width>(left + offset) ^ load_unit_<width>(right + offset);
        }
        if constexpr (Bytes % width != 0) {
            difference |= load_unit_<width>(left + Bytes - width) ^ load_unit_<width>(right + Bytes - width);
        }
        return is_zero_unit_<width>(difference);
    }
}

#if defined(__x86_64__)

// The unit of a compare of more than 64 bytes: 32 bytes with AVX2 and 16
// bytes with SSE2.  A level with AVX-512BW takes units of 32 bytes too, as the
// evex memcmp of glibc does.  A core of Zen 4 runs a load of 64 bytes as two
// loads of 32 bytes, so a unit of 64 bytes reads no faster, and an unaligned
// one splits more cache lines: the bench of record measures the classes of
// 129 to 512 bytes up to two times slower with units of 64 bytes.
#if defined(__AVX2__)
inline constexpr std::size_t kCompareBytes = 32;
#else
inline constexpr std::size_t kCompareBytes = 16;
#endif

// The mask of the bytes that differ in the Width bytes at left and right:
// bit i for byte i.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline std::uint64_t difference_mask_(unsigned char const* left,
                                                                        unsigned char const* right) noexcept {
    typedef char Bytes __attribute__((vector_size(Width)));
    Bytes const left_bytes = __builtin_bit_cast(Bytes, load_unit_<Width>(left));
    Bytes const right_bytes = __builtin_bit_cast(Bytes, load_unit_<Width>(right));
    if constexpr (Width == 16) {
        Bytes const equal_bytes = __builtin_bit_cast(Bytes, left_bytes == right_bytes);
        unsigned const equal = __builtin_bit_cast(unsigned, __builtin_ia32_pmovmskb128(equal_bytes));
        return ~equal & 0xFFFFU;
    }
#if defined(__AVX2__)
    else if constexpr (Width == 32) {
        Bytes const equal_bytes = __builtin_bit_cast(Bytes, left_bytes == right_bytes);
        unsigned const equal = __builtin_bit_cast(unsigned, __builtin_ia32_pmovmskb256(equal_bytes));
        return ~equal & 0xFFFFFFFFU;
    }
#endif
}

// The difference of the bytes at the first set bit of a mask of the bytes
// from offset that differ.
[[nodiscard, gnu::always_inline]] inline int masked_difference_(unsigned char const* left, unsigned char const* right,
                                                                std::size_t offset, std::uint64_t mask) noexcept {
    unsigned const zeros = __builtin_bit_cast(unsigned, __builtin_ctzll(mask));
    std::size_t const at = offset + zeros;
    return byte_difference_(left[at], right[at]);
}

// The compare of more than one and at most two units of Width bytes: one at
// each end, with one test for two equal ranges.  The tail unit shares only
// equal bytes with the head unit when the head unit holds no difference.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline int compare_two_(unsigned char const* left, unsigned char const* right,
                                                          std::size_t size) noexcept {
    std::uint64_t const head = difference_mask_<Width>(left, right);
    std::uint64_t const tail = difference_mask_<Width>(left + size - Width, right + size - Width);
    if ((head | tail) == 0) [[likely]]
        return 0;
    if (head != 0) return masked_difference_(left, right, 0, head);
    return masked_difference_(left, right, size - Width, tail);
}

// The bytes of left xor the bytes of right in one unit of Width bytes.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline typename MemoryUnit<Width>::type
difference_of_(unsigned char const* left, unsigned char const* right) noexcept {
    return load_unit_<Width>(left) ^ load_unit_<Width>(right);
}

// The mask of the bytes of a unit that are not zero: bit i for byte i.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline std::uint64_t nonzero_mask_(typename MemoryUnit<Width>::type unit) noexcept {
    typedef char Bytes __attribute__((vector_size(Width)));
    Bytes const bytes = __builtin_bit_cast(Bytes, unit);
    Bytes const zero{};
    if constexpr (Width == 16) {
        Bytes const zero_bytes = __builtin_bit_cast(Bytes, bytes == zero);
        unsigned const zeros = __builtin_bit_cast(unsigned, __builtin_ia32_pmovmskb128(zero_bytes));
        return ~zeros & 0xFFFFU;
    }
#if defined(__AVX2__)
    else if constexpr (Width == 32) {
        Bytes const zero_bytes = __builtin_bit_cast(Bytes, bytes == zero);
        unsigned const zeros = __builtin_bit_cast(unsigned, __builtin_ia32_pmovmskb256(zero_bytes));
        return ~zeros & 0xFFFFFFFFU;
    }
#endif
}

// Four units of Width bytes are two pairs: the units at low and at low plus
// the width, and the units at high and at high plus the width, with low at
// most high.  The two offsets pass in registers, so no frame of a form holds
// an aggregate whose address the stack protector guards.

// The bits that differ in any of four units of Width bytes.  The four differences
// join one after the other.  With AVX-512 each step after the first one is then one
// operation, which takes the xor and the or together.  GCC can turn the chain into a
// tree with one operation more, as it does with the generic tuning of a level, so a
// barrier keeps the order of each step.  A compare of 65 to 128 bytes then takes
// 5.0 ns and not 5.4 ns.
//
// The second step reads a unit of the high pair, before the second unit of the low
// pair.  With units of 32 bytes the two pairs of a turn are two lines, so a turn
// asks for both lines at once.  On Zen 4c a compare of 1 to 4 MiB takes 9 to 16
// percent more time at some places when both units of the first line come first.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline typename MemoryUnit<Width>::type
difference_of_four_(unsigned char const* left, unsigned char const* right, std::size_t low, std::size_t high) noexcept {
    typename MemoryUnit<Width>::type any = difference_of_<Width>(left + low, right + low);
    any = __builtin_assoc_barrier(any | difference_of_<Width>(left + high, right + high));
    any = __builtin_assoc_barrier(any | difference_of_<Width>(left + low + Width, right + low + Width));
    return __builtin_assoc_barrier(any | difference_of_<Width>(left + high + Width, right + high + Width));
}

// True when one of four units of Width bytes holds a byte that differs: one
// test for the four units.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline bool differs_in_four_(unsigned char const* left, unsigned char const* right,
                                                               std::size_t low, std::size_t high) noexcept {
    return nonzero_mask_<Width>(difference_of_four_<Width>(left, right, low, high)) != 0;
}

// The difference of the first byte that differs in four units of Width
// bytes, of which one or more holds a difference.  Each unit shares only
// equal bytes with the units before it when those hold no difference, so the
// first set bit of the first unit with a difference is the first byte that
// differs.  The search loads the four units again.  An empty asm hides the
// two addresses from GCC first, so GCC keeps no load of the test of the four
// units for the search: each load of the test then has one use, and GCC
// folds it into the xor of the test, as the memcmp of glibc does.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline int first_difference_in_four_(unsigned char const* left,
                                                                       unsigned char const* right, std::size_t low,
                                                                       std::size_t high) noexcept {
    asm("" : "+r"(left), "+r"(right));
    std::uint64_t mask = difference_mask_<Width>(left + low, right + low);
    if (mask != 0) return masked_difference_(left, right, low, mask);
    mask = difference_mask_<Width>(left + low + Width, right + low + Width);
    if (mask != 0) return masked_difference_(left, right, low + Width, mask);
    mask = difference_mask_<Width>(left + high, right + high);
    if (mask != 0) return masked_difference_(left, right, high, mask);
    return masked_difference_(left, right, high + Width,
                              difference_mask_<Width>(left + high + Width, right + high + Width));
}

// The compare of more than two and at most four units of Width bytes: two at
// each end, with one test for two equal ranges.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline int compare_four_(unsigned char const* left, unsigned char const* right,
                                                           std::size_t size) noexcept {
    std::size_t const high = size - 2 * Width;
    if (!differs_in_four_<Width>(left, right, 0, high)) [[likely]]
        return 0;
    return first_difference_in_four_<Width>(left, right, 0, high);
}

// The compare of more than four and at most eight units of Width bytes: four
// at each end.  The first four units come one after the other, each with a mask of
// its own, because two ranges in an order often differ early.  On Zen 4c a compare of
// 256 bytes then finds a difference at byte 32 in 5.5 to 5.9 ns.  One test for the
// eight units and a search after it take 7.3 ns.  Two equal ranges take the same
// time, or one cycle more.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline int compare_eight_(unsigned char const* left, unsigned char const* right,
                                                            std::size_t size) noexcept {
#pragma GCC unroll 4
    for (std::size_t at = 0; at < 4 * Width; at += Width) {
        std::uint64_t const mask = difference_mask_<Width>(left + at, right + at);
        if (mask != 0) [[unlikely]]
            return masked_difference_(left, right, at, mask);
    }
    std::size_t const tail = size - 4 * Width;
    if (!differs_in_four_<Width>(left, right, tail, tail + 2 * Width)) [[likely]]
        return 0;
    return first_difference_in_four_<Width>(left, right, tail, tail + 2 * Width);
}

// The compare of more than eight units of kCompareBytes.  The first four
// units come first.  A loop then takes four units with one test, from an
// address of left that is a multiple of the width, so each load of left reads
// one cache line, while its block ends before the end of the range.  One, two
// or four units that end at the end of the range take the rest, and they
// share only equal bytes with the units before them.  The loop starts at most
// four units in, so no byte between the first block and the loop goes by.
// The form is a function of its own, so GCC shares no load of it with the
// shorter classes, which would add jumps to their paths.
//
// The turns with aligned loads of unequal_aligned_ do not serve this form.  Two
// ranges in an order often differ early, and the start of the turns then costs more
// than it saves.  A start after 512, 1024 or 2048 equal bytes takes 9 to 32 percent
// more time when the difference comes right after it.  A start after 4096 bytes
// gives no gain at 4 KiB.
[[nodiscard, gnu::noinline]] inline int compare_long_(unsigned char const* left, unsigned char const* right,
                                                      std::size_t size) noexcept {
    constexpr std::size_t width = kCompareBytes;
    if (differs_in_four_<width>(left, right, 0, 2 * width)) [[unlikely]]
        return first_difference_in_four_<width>(left, right, 0, 2 * width);
    std::size_t offset = 4 * width - (address_of_(left) & (width - 1));
    for (; offset + 4 * width < size; offset += 4 * width) {
        if (differs_in_four_<width>(left, right, offset, offset + 2 * width)) [[unlikely]]
            return first_difference_in_four_<width>(left, right, offset, offset + 2 * width);
    }
    // The rest after the loop is 1 to 4 units: one, two or four units that
    // end at the end of the range take it.  The four units come first, because an
    // aligned range of a multiple of four units has them.  They take one test: the
    // units one after the other find a difference there 2 to 3 ns earlier, and two
    // equal ranges of 257 to 4096 bytes then take 1 to 2 percent more time.
    std::size_t const rest = size - offset;
    if (rest > 2 * width) [[likely]] {
        std::size_t const end = size - 4 * width;
        if (!differs_in_four_<width>(left, right, end, end + 2 * width)) [[likely]]
            return 0;
        return first_difference_in_four_<width>(left, right, end, end + 2 * width);
    }
    if (rest > width) return compare_two_<width>(left + size - 2 * width, right + size - 2 * width, 2 * width);
    std::uint64_t const mask = difference_mask_<width>(left + size - width, right + size - width);
    if (mask == 0) [[likely]]
        return 0;
    return masked_difference_(left, right, size - width, mask);
}

#if defined(__AVX512BW__) && defined(__AVX512VL__) && defined(__BMI2__)

// The mask of the bytes that differ in two ranges of at most 32 bytes: bit i for
// byte i.  One masked load takes 32 bytes of each range, as the evex memcmp of glibc
// does.  The mask keeps the bytes of the range, and a masked load reads no byte that
// its mask drops, so it faults on no byte past the range.  The bench of record
// measures a masked load that crosses a page at the cost of one that does not.
[[nodiscard, gnu::always_inline]] inline std::uint32_t
masked_bytes_that_differ_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept {
    typedef char Bytes __attribute__((vector_size(32)));
    char const* const left_chars = static_cast<char const*>(static_cast<void const*>(left));
    char const* const right_chars = static_cast<char const*>(static_cast<void const*>(right));
    unsigned const lanes = __builtin_ia32_bzhi_si(~0U, static_cast<unsigned>(size & 0xFFU));
    Bytes const left_bytes = __builtin_ia32_loaddquqi256_mask(left_chars, Bytes{}, lanes);
    Bytes const right_bytes = __builtin_ia32_loaddquqi256_mask(right_chars, Bytes{}, lanes);
    return __builtin_ia32_cmpb256_mask(left_bytes, right_bytes, 4, lanes);
}

// The compare of at most 32 bytes (masked_bytes_that_differ_).
[[nodiscard, gnu::always_inline]] inline int compare_masked_(unsigned char const* left, unsigned char const* right,
                                                             std::size_t size) noexcept {
    std::uint64_t const mask = masked_bytes_that_differ_(left, right, size);
    if (mask == 0) [[likely]]
        return 0;
    return masked_difference_(left, right, 0, mask);
}

#endif

[[nodiscard, gnu::always_inline]] inline int compare_bytes_(unsigned char const* left, unsigned char const* right,
                                                            std::size_t size) noexcept {
    constexpr std::size_t width = kCompareBytes;
#if defined(__AVX512BW__) && defined(__AVX512VL__) && defined(__BMI2__)
    if constexpr (kMemoryProfile.uses_masked_arms) {
        if (size <= 32) return compare_masked_(left, right, size);
    } else
#endif
    {
        if (size <= 16) return compare_short_(left, right, size);
        if (size <= 32) return compare_two_<16>(left, right, size);
    }
    // Each class falls through after its own test, so a class takes one more
    // taken branch than the class before it, and the shortest classes take
    // the fewest.
    if (size <= 2 * width) [[likely]]
        return compare_two_<width>(left, right, size);
    if (size <= 4 * width) [[likely]]
        return compare_four_<width>(left, right, size);
    if (size <= 8 * width) [[likely]]
        return compare_eight_<width>(left, right, size);
    return compare_long_(left, right, size);
}

// The equality of two ranges, from unequal_rest_ to unequal_bytes_.  It needs no
// order, so it searches no difference: each block that differs ends it.  A caller that
// asks for equality mostly has two equal ranges, so the forms are for that case.
//
// Each form gives bits that are 0 for two equal ranges.  Other bits give no order.  The
// body of the library gives them to its caller as a RunEquality
// (foundation/core/MemoryCalls.h).

// The last units of two long ranges whose bytes before offset are the same: two units
// when no more than two are left, and else four.  They end at the end of the range.
[[nodiscard, gnu::always_inline]] inline std::uint64_t
unequal_rest_(unsigned char const* left, unsigned char const* right, std::size_t size, std::size_t offset) noexcept {
    constexpr std::size_t width = kCompareBytes;
    std::size_t const last = size - 2 * width;
    typename MemoryUnit<width>::type any = difference_of_<width>(left + last, right + last);
    any = __builtin_assoc_barrier(any | difference_of_<width>(left + last + width, right + last + width));
    if (offset < last) {
        std::size_t const end = size - 4 * width;
        any = __builtin_assoc_barrier(any | difference_of_<width>(left + end, right + end));
        any = __builtin_assoc_barrier(any | difference_of_<width>(left + end + width, right + end + width));
    }
    return nonzero_mask_<width>(any);
}

#if defined(__AVX512F__) && defined(__AVX512BW__)

// The bytes of a line, and of a turn of the equality with aligned loads.
inline constexpr std::size_t kEqualLineBytes = 64;
inline constexpr std::size_t kEqualTurnBytes = 4 * kEqualLineBytes;

// The counts of the equality with aligned loads, from the least one to the largest
// one.  Each end has its reason, and the numbers are of Zen 4c.
//
// The least count: the start of the turns costs more than a short range saves.  It
// makes the places of the permute and loads one line of right before the first
// turn.  The time is more at 640 bytes, the same at 768 bytes, 5 percent less at
// 1024 bytes and 17 percent less at 16 KiB.
//
// The largest count: past the first cache the lines come from further away, and the
// loads wait for them and not for a place in the core.  Two ranges of more than 16
// KiB each do not fit the first cache of 32 KiB, so the gain is gone at 32 KiB.  Two
// ranges that come from memory take more time: 12 percent at 8 MiB and 40 percent at
// 32 MiB.
inline constexpr std::size_t kAlignedEqualFrom = 1024;
inline constexpr std::size_t kAlignedEqualTo = std::size_t{32} << 10;

// The word at a position of a vector whose lanes of the type Lane hold their own
// numbers, 0 for the first lane.
template <class Lane>
[[nodiscard]] consteval unsigned long long lane_numbers_(unsigned position) noexcept {
    constexpr unsigned lanes = sizeof(unsigned long long) / sizeof(Lane);
    unsigned long long word = 0;
    for (unsigned lane = 0; lane < lanes; ++lane) {
        word |= static_cast<unsigned long long>(position * lanes + lane) << (lane * sizeof(Lane) * 8);
    }
    return word;
}

// The equality of two ranges with different places in a line, whose bytes before
// offset are the same.  A loop takes turns of 256 bytes.  Blocks of four units and
// unequal_rest_ then take the rest.  Each load of a turn is aligned on both sides.  The
// lines of right lie shift bytes before the bytes that stand beside the lines of left.
// So a permute takes the 64 bytes for one line of left out of two lines of right, in
// lanes of the type Lane.  The distance of the two ranges is a multiple of the lane.
// The offset is at least one line, and left + offset starts a line.
//
// Each line lies wholly inside its range.  The first line of right starts at right
// + offset - shift, after the start of right.  A turn runs only when five lines
// from offset on end in the range.
template <class Lane>
[[nodiscard, gnu::always_inline]] inline std::uint64_t
unequal_turns_(unsigned char const* left, unsigned char const* right, std::size_t size, std::size_t offset) noexcept {
    constexpr std::size_t line = kEqualLineBytes;
    typedef Lane Lanes __attribute__((vector_size(kEqualLineBytes)));
    typedef long long Words __attribute__((vector_size(kEqualLineBytes)));
    auto const line_at = [](unsigned char const* at) noexcept {
        return __builtin_bit_cast(Lanes, load_unit_<kEqualLineBytes>(at));
    };
    std::size_t const shift = address_of_(right + offset) & (line - 1);
    unsigned char const* const lines = right - shift;
    // Each lane holds its own number, and the shift moves all lanes by one count.  A loop
    // that writes the lanes one by one takes the address of a local vector, and a build
    // with a stack protector then guards the frame, which imports __stack_chk_fail.
    typedef unsigned long long Numbers __attribute__((vector_size(kEqualLineBytes)));
    constexpr Numbers numbers{lane_numbers_<Lane>(0), lane_numbers_<Lane>(1), lane_numbers_<Lane>(2),
                              lane_numbers_<Lane>(3), lane_numbers_<Lane>(4), lane_numbers_<Lane>(5),
                              lane_numbers_<Lane>(6), lane_numbers_<Lane>(7)};
    Lanes const places = __builtin_bit_cast(Lanes, numbers) + static_cast<Lane>(shift / sizeof(Lane));
    Lanes before = line_at(lines + offset);
    while (offset + kEqualTurnBytes + line <= size) {
        Lanes const first = line_at(lines + offset + line);
        Lanes const second = line_at(lines + offset + 2 * line);
        Lanes const third = line_at(lines + offset + 3 * line);
        Lanes const fourth = line_at(lines + offset + 4 * line);
        Lanes const difference = (__builtin_shuffle(before, first, places) ^ line_at(left + offset))
                               | (__builtin_shuffle(first, second, places) ^ line_at(left + offset + line))
                               | (__builtin_shuffle(second, third, places) ^ line_at(left + offset + 2 * line))
                               | (__builtin_shuffle(third, fourth, places) ^ line_at(left + offset + 3 * line));
        Words const words = __builtin_bit_cast(Words, difference);
        if (__builtin_ia32_ptestmq512(words, words, 0xFF) != 0) [[unlikely]]
            return 1;
        before = fourth;
        offset += kEqualTurnBytes;
    }
    constexpr std::size_t width = kCompareBytes;
    for (; offset < size - 4 * width; offset += 4 * width) {
        if (differs_in_four_<width>(left, right, offset, offset + 2 * width)) [[unlikely]]
            return 1;
    }
    return unequal_rest_(left, right, size, offset);
}

// True when unequal_aligned_ takes less time than the loop of unequal_long_ for two
// equal ranges: a count from kAlignedEqualFrom to kAlignedEqualTo, and an even
// distance in a unit that is not 0.
//
// The question takes two compares, each with a branch.  Compares that && joins become
// bool values, and a build with -fharden-compares makes each of them two times.  A
// count below the least one wraps past the largest one.  The rotation puts the low bit
// of an odd distance at the top, so half is from 1 to 15 only for an even distance.
[[nodiscard, gnu::always_inline]] inline bool
should_load_aligned_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept {
    if (size - kAlignedEqualFrom > kAlignedEqualTo - kAlignedEqualFrom) return false;
    std::uint64_t const distance = (address_of_(right) - address_of_(left)) & (kCompareBytes - 1);
    std::uint64_t const half = distance >> 1U | distance << 63U;
    return half - 1 < kCompareBytes / 2 - 1;
}

// The equality of two ranges whose first four units are the same, with aligned loads
// on both sides (unequal_turns_).
//
// A core loads two units of 32 bytes in one cycle, and a load across a line takes
// two places.  With two places in a line, every second load of right crosses a
// line, so 64 bytes take five places.  With aligned loads they take four.
//
// The distance of the two ranges selects the permute of the turns:
//   0 or 32 past a multiple of 64   no turn, because no load crosses a line
//   another multiple of 4           vpermi2d, one operation on each core.  Typed
//                                   data is here
//   another even one                vpermi2w, one operation on Zen 4 and on Zen 5,
//                                   and three on the Intel cores
//   an odd one                      no turn.  Two vpermi2w and two shifts take 28
//                                   to 66 percent more time on Zen 4c
// AVX2 has no permute with two sources and places in a register, so a build with
// chunks of 32 bytes has no such form.
//
// Two ranges with an early difference pay for the start of the turns.  On Zen 4c
// such an equality takes 2.7 ns more than the loop with a difference at byte 128, and
// it takes less time from about 512 equal bytes on.
//
// The form is a function of its own, and unequal_long_ leaves to it after its first
// four units.  So the shorter counts pay for one compare, and not for its registers.
[[nodiscard, gnu::noinline]] inline std::uint64_t
unequal_aligned_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept {
    std::size_t const start = 2 * kEqualLineBytes - (address_of_(left) & (kEqualLineBytes - 1));
    if (((address_of_(right) - address_of_(left)) & 3U) == 0) {
        return unequal_turns_<std::uint32_t>(left, right, size, start);
    }
    return unequal_turns_<std::uint16_t>(left, right, size, start);
}

#endif

// The equality of more than eight units of kCompareBytes.  The first four units come
// first.  A loop then takes four units with one test, from an address of left that is
// a multiple of the width.  More than four units follow that address, so the loop has
// a first block without a test of the count.  The form is a function of its own, as
// compare_long_ is.
[[nodiscard, gnu::noinline]] inline std::uint64_t unequal_long_(unsigned char const* left, unsigned char const* right,
                                                                std::size_t size) noexcept {
    constexpr std::size_t width = kCompareBytes;
    if (differs_in_four_<width>(left, right, 0, 2 * width)) [[unlikely]]
        return 1;
#if defined(__AVX512F__) && defined(__AVX512BW__)
    if (should_load_aligned_(left, right, size)) return unequal_aligned_(left, right, size);
#endif
    std::size_t offset = 4 * width - (address_of_(left) & (width - 1));
    do {
        if (differs_in_four_<width>(left, right, offset, offset + 2 * width)) [[unlikely]]
            return 1;
        offset += 4 * width;
    } while (offset < size - 4 * width);
    return unequal_rest_(left, right, size, offset);
}

// The equality of more than one and at most two units of Width bytes: one at each end.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline std::uint64_t
unequal_two_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept {
    std::size_t const tail = size - Width;
    return nonzero_mask_<Width>(difference_of_<Width>(left, right) | difference_of_<Width>(left + tail, right + tail));
}

// 0 when the size bytes of the two ranges are the same, and else another value.  The
// classes are the ones of compare_bytes_.
[[nodiscard, gnu::always_inline]] inline std::uint64_t
unequal_bytes_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept {
    constexpr std::size_t width = kCompareBytes;
#if defined(__AVX512BW__) && defined(__AVX512VL__) && defined(__BMI2__)
    if constexpr (kMemoryProfile.uses_masked_arms) {
        if (size <= 32) return masked_bytes_that_differ_(left, right, size);
    } else
#endif
    {
        if (size <= 16) return __builtin_bit_cast(unsigned, compare_short_(left, right, size));
        if (size <= 32) return unequal_two_<16>(left, right, size);
    }
    if (size <= 2 * width) [[likely]]
        return unequal_two_<width>(left, right, size);
    if (size <= 4 * width) [[likely]]
        return nonzero_mask_<width>(difference_of_four_<width>(left, right, 0, size - 2 * width));
    if (size <= 8 * width) [[likely]] {
        std::size_t const tail = size - 4 * width;
        return nonzero_mask_<width>(difference_of_four_<width>(left, right, 0, 2 * width)
                                    | difference_of_four_<width>(left, right, tail, tail + 2 * width));
    }
    return unequal_long_(left, right, size);
}

#else

// The compare of more than 16 bytes on a target with no mask of the bytes
// that differ.  The words that hold the same bytes go by in a loop, and the
// word that ends at the end of the range takes the rest.
[[nodiscard, gnu::noinline]] inline int compare_words_(unsigned char const* left, unsigned char const* right,
                                                       std::size_t size) noexcept {
    std::size_t offset = 0;
    for (; offset + 8 <= size; offset += 8) {
        std::uint64_t const left_word = load_unit_<8>(left + offset);
        std::uint64_t const right_word = load_unit_<8>(right + offset);
        if (left_word != right_word) return word_difference_(left_word, right_word);
    }
    if (offset == size) return 0;
    std::uint64_t const left_word = load_unit_<8>(left + size - 8);
    std::uint64_t const right_word = load_unit_<8>(right + size - 8);
    return left_word == right_word ? 0 : word_difference_(left_word, right_word);
}

[[nodiscard, gnu::always_inline]] inline int compare_bytes_(unsigned char const* left, unsigned char const* right,
                                                            std::size_t size) noexcept {
    if (size <= 16) return compare_short_(left, right, size);
    return compare_words_(left, right, size);
}

// 0 when the size bytes of the two ranges are the same, and else another value.  A
// target with no mask of the bytes that differ takes the loop of the compare.
[[nodiscard, gnu::always_inline]] inline std::uint64_t
unequal_bytes_(unsigned char const* left, unsigned char const* right, std::size_t size) noexcept {
    return __builtin_bit_cast(unsigned, compare_bytes_(left, right, size));
}

#endif

// The widest unit of a search (the size classes).
#if defined(__x86_64__)
inline constexpr std::size_t kSearchBytes = kCompareBytes;
#else
inline constexpr std::size_t kSearchBytes = 8;
#endif

// The bytes of a word that are zero: the top bit of each one.  No sum of two parts of 7 bits
// carries into the next byte, so each bit is exact.
[[nodiscard, gnu::always_inline]] inline std::uint64_t zero_bytes_of_word_(std::uint64_t word) noexcept {
    constexpr std::uint64_t low_bits = 0x7F7F7F7F7F7F7F7FU;
    return ~(((word & low_bits) + low_bits) | word | low_bits);
}

// The bytes of a unit that are equal to the byte of a second unit, in the order of the
// addresses: one bit for each byte on x86-64, and the top bit of each byte of a word on
// aarch64.  On x86-64 a unit of 8 bytes stands in the low half of a vector.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline std::uint64_t
equal_bytes_mask_(unsigned char const* at, typename MemoryUnit<Width>::type wanted) noexcept {
    typename MemoryUnit<Width>::type const difference = load_unit_<Width>(at) ^ wanted;
#if defined(__x86_64__)
    if constexpr (Width == 8) {
        return ~nonzero_mask_<16>(typename MemoryUnit<16>::type{difference, 0}) & 0xFFU;
    } else {
        return ~nonzero_mask_<Width>(difference) & (Width == 16 ? 0xFFFFU : 0xFFFFFFFFU);
    }
#else
    return zero_bytes_of_word_(difference);
#endif
}

// A unit whose bytes are all byte.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline typename MemoryUnit<Width>::type unit_of_byte_(unsigned char byte) noexcept {
    return typename MemoryUnit<Width>::type{} + 0x0101010101010101U * byte;
}

// The place of the first byte of a mask of equal_bytes_mask_.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline std::size_t first_place_(std::uint64_t mask) noexcept {
    std::size_t const zeros = __builtin_bit_cast(unsigned, __builtin_ctzll(mask));
#if defined(__x86_64__)
    return zeros;
#else
    return zeros / 8;
#endif
}

// The search of a byte from the place at on, in a text of at least one unit of Width bytes.  The
// last unit ends with the text, so it can share bytes with the unit before it, or with the bytes
// before at, which hold no wanted byte.  Each caller picks Width by the size of its text, so the
// text always holds a unit.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline std::size_t find_byte_in_units_(unsigned char const* text, std::size_t size,
                                                                         unsigned char byte, std::size_t at) noexcept {
    typename MemoryUnit<Width>::type const wanted = unit_of_byte_<Width>(byte);
    for (; at + Width < size; at += Width) {
        std::uint64_t const mask = equal_bytes_mask_<Width>(text + at, wanted);
        if (mask != 0) return at + first_place_<Width>(mask);
    }
    std::size_t const last = size - Width;
    std::uint64_t const mask = equal_bytes_mask_<Width>(text + last, wanted);
    return mask == 0 ? size : last + first_place_<Width>(mask);
}

// The bytes of a unit that differ from wanted, as bytes whose least one is zero when the unit
// holds wanted.
#if defined(__x86_64__)
typedef unsigned char SearchUnit __attribute__((vector_size(kSearchBytes)));

[[nodiscard, gnu::always_inline]] inline SearchUnit search_difference_(unsigned char const* at,
                                                                       SearchUnit wanted) noexcept {
    return __builtin_bit_cast(SearchUnit, load_unit_<kSearchBytes>(at)) ^ wanted;
}

[[nodiscard, gnu::always_inline]] inline SearchUnit least_bytes_(SearchUnit left, SearchUnit right) noexcept {
    return left < right ? left : right;
}
#endif

// True when one of the four units from at on holds the byte of wanted.  On x86-64 the four
// take one test: the least byte of their differences is zero then.
[[nodiscard, gnu::always_inline]] inline bool
is_byte_in_four_(unsigned char const* at, typename MemoryUnit<kSearchBytes>::type wanted) noexcept {
    constexpr std::size_t width = kSearchBytes;
#if defined(__x86_64__)
    SearchUnit const bytes = __builtin_bit_cast(SearchUnit, wanted);
    SearchUnit const low = least_bytes_(search_difference_(at, bytes), search_difference_(at + width, bytes));
    SearchUnit const high =
        least_bytes_(search_difference_(at + 2 * width, bytes), search_difference_(at + 3 * width, bytes));
    std::uint64_t const held =
        nonzero_mask_<width>(__builtin_bit_cast(typename MemoryUnit<width>::type, least_bytes_(low, high)));
    return held != (width == 16 ? 0xFFFFU : 0xFFFFFFFFU);
#else
    return (equal_bytes_mask_<width>(at, wanted) | equal_bytes_mask_<width>(at + width, wanted)
            | equal_bytes_mask_<width>(at + 2 * width, wanted) | equal_bytes_mask_<width>(at + 3 * width, wanted))
        != 0;
#endif
}

// The search of a byte in more than four units, in turns of four units.  The units after the
// last turn, or those of the turn that holds the byte, take one test each.
[[nodiscard, gnu::noinline]] inline std::size_t find_byte_long_(unsigned char const* text, std::size_t size,
                                                                unsigned char byte) noexcept {
    constexpr std::size_t width = kSearchBytes;
    typename MemoryUnit<width>::type const wanted = unit_of_byte_<width>(byte);
    std::size_t at = 0;
    while (at + 4 * width < size && !is_byte_in_four_(text + at, wanted)) {
        at += 4 * width;
    }
    return find_byte_in_units_<width>(text, size, byte, at);
}

// The shortest classes come first, as in compare_bytes_, because most texts are short.
[[nodiscard, gnu::always_inline]] inline std::size_t find_byte_(unsigned char const* text, std::size_t size,
                                                                unsigned char byte) noexcept {
    if (size < 8) {
        std::size_t at = 0;
        while (at < size && text[at] != byte)
            ++at;
        return at;
    }
#if defined(__x86_64__)
    if (size < 16) return find_byte_in_units_<8>(text, size, byte, 0);
#endif
#if defined(__AVX2__)
    if (size < 32) return find_byte_in_units_<16>(text, size, byte, 0);
#endif
    if (size <= 4 * kSearchBytes) return find_byte_in_units_<kSearchBytes>(text, size, byte, 0);
    return find_byte_long_(text, size, byte);
}

// True when the two words of Width bytes at the ends of two runs of size bytes are equal.  Two
// runs of Width to 2 * Width bytes are then the same.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline bool has_equal_ends_(unsigned char const* left, unsigned char const* right,
                                                              std::size_t size) noexcept {
    return load_unit_<Width>(left) == load_unit_<Width>(right)
        && load_unit_<Width>(left + size - Width) == load_unit_<Width>(right + size - Width);
}

// True when the needle stands at a place whose first and last byte are those of the needle.
// Most needles are short, and a text of repeated characters asks this at each place.  So a
// needle of at most 16 bytes takes two words and not the general compare.
[[nodiscard, gnu::always_inline]] inline bool is_needle_at_(unsigned char const* place, unsigned char const* needle,
                                                            std::size_t needle_size) noexcept {
    if (needle_size <= 2) return true;
    if (needle_size < 4) return has_equal_ends_<2>(place, needle, needle_size);
    if (needle_size <= 8) return has_equal_ends_<4>(place, needle, needle_size);
    if (needle_size <= 16) return has_equal_ends_<8>(place, needle, needle_size);
    return unequal_bytes_(place + 1, needle + 1, needle_size - 2) == 0;
}

// The search of a needle of two bytes or more with at least one unit of starts.  The
// range has starts places where the needle can begin, so both loads of a unit of starts
// end inside the range.
template <std::size_t Width>
[[nodiscard, gnu::always_inline]] inline std::size_t find_bytes_in_units_(unsigned char const* text, std::size_t size,
                                                                          unsigned char const* needle,
                                                                          std::size_t needle_size) noexcept {
    std::size_t const starts = size - needle_size + 1;
    std::size_t const last_byte = needle_size - 1;
    typename MemoryUnit<Width>::type const first_wanted = unit_of_byte_<Width>(needle[0]);
    typename MemoryUnit<Width>::type const last_wanted = unit_of_byte_<Width>(needle[last_byte]);
    for (std::size_t at = 0;; at = at + 2 * Width < starts ? at + Width : starts - Width) {
        std::uint64_t mask = equal_bytes_mask_<Width>(text + at, first_wanted)
                           & equal_bytes_mask_<Width>(text + at + last_byte, last_wanted);
        for (; mask != 0; mask &= mask - 1) {
            std::size_t const start = at + first_place_<Width>(mask);
            if (is_needle_at_(text + start, needle, needle_size)) return start;
        }
        if (at + Width >= starts) return size;
    }
}

// The needle has from one byte to size bytes.  Complexity: linear in size for a needle whose
// two ends are rare in the text, and size times needle_size at most.
[[nodiscard, gnu::always_inline]] inline std::size_t find_bytes_(unsigned char const* text, std::size_t size,
                                                                 unsigned char const* needle,
                                                                 std::size_t needle_size) noexcept {
    if (needle_size == 1) return find_byte_(text, size, needle[0]);
    std::size_t const starts = size - needle_size + 1;
    if (starts < 8) {
        for (std::size_t start = 0; start < starts; ++start) {
            if (text[start] == needle[0] && text[start + needle_size - 1] == needle[needle_size - 1]
                && is_needle_at_(text + start, needle, needle_size))
                return start;
        }
        return size;
    }
#if defined(__x86_64__)
    if (starts < 16) return find_bytes_in_units_<8>(text, size, needle, needle_size);
#endif
#if defined(__AVX2__)
    if (starts < 32) return find_bytes_in_units_<16>(text, size, needle, needle_size);
#endif
    return find_bytes_in_units_<kSearchBytes>(text, size, needle, needle_size);
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace foundation::os::detail
