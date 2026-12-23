#pragma once

// The starts of the stores past the caches: the count of bytes from which a
// copy of two ranges apart writes to memory with no line in the caches
// (foundation/core/MemoryForms.h), and the count from which a clear does.
//
//   stream_start_of(vendor, level3)   the start of a copy, from the vendor of
//                                     the core and the facts of its cache of
//                                     level 3
//   clear_start_of(level3)            the start of a clear, from the facts of
//                                     that cache
//   decode_stream_starts(source)      the StreamStarts of a core from a source
//                                     of leaves
//   read_stream_starts()              the StreamStarts of the calling core
//
// StreamStarts and kNoStreamStart, the start that no copy and no clear gets to,
// are in foundation/core/MemoryForms.h, beside the object that holds the starts
// of the core.
//
// The two errors do not cost the same.  A start that is too late sends a long
// copy through the caches, which is slower at worst.  A start that is too
// early sends a short copy to memory, and a copy of some hundred bytes then
// takes many times longer.  So each fact that is missing or that names no real
// cache takes the later start.
//
// Rule
//   AMD and Hygon      three quarters of the cache of level 3.  The leaf gives
//                      the cache of one complex of cores
//   Intel, Centaur and Shanghai
//                      one half of the cache of level 3, and three quarters
//                      when one thread has the cache for itself
//   unknown vendor     three quarters, the latest start of the two arms
//   no count of threads
//                      three quarters, as for one thread
//   no cache of level 3, or a start below kLeastStreamStart
//                      kNoStreamStart
//
// Rule of glibc 2.43
//   sysdeps/x86/dl-cacheinfo.h (dl_init_cacheinfo) takes the larger one of a
//   fraction of the shared cache and of three quarters of the share of one
//   thread.  sysdeps/x86/cpu-features.c gives the fraction:
//     - one half for the Intel cores from Skylake on
//     - one eighth for the Intel cores from Nehalem to Broadwell
//     - one quarter for each other core, and one half for one model of
//       Shanghai
//   For AMD and Hygon the share of one thread is the cache of the whole
//   complex, so three quarters of it wins.  A share of two threads or more is
//   at most three eighths of the cache, so one half wins, and the count of the
//   threads matters only when it is one.  A start below 16448 bytes counts as
//   a failed read of the caches, and glibc then takes 64 MiB.  Its ceiling is
//   the largest count shifted right by 4, because its copy shifts the start
//   left by 4.
//
//   This rule reads no model, no other cache and no leaf of the topology, and
//   it starts later than glibc in these cases:
//     - an Intel core before Skylake starts at one half and not at one eighth
//     - an AMD core before family 0x17 starts at three quarters of its whole
//       cache, and not of the share of one thread with its cache of level 2
//     - a failed read gives no start and not 64 MiB, because a cache of level
//       3 can have more than 64 MiB
//   It starts earlier than glibc in these cases:
//     - an Intel core whose cache of level 3 does not hold the lines of its
//       level 2 starts one half of its cache of level 2 earlier, because glibc
//       adds that cache to the shared one
//     - an Intel guest of one thread whose cache leaf counts the threads of
//       the host starts at one half, and in glibc at three quarters.  Other
//       guests use that cache, so it is shared
//   The copy of the base shifts no start, so the rule has no ceiling.
//
// Rule of a clear
//   A clear writes zero into memory that its owner takes next, such as a span
//   that the allocator gives again (foundation/alloc/Spans.h).  The owner then
//   writes or reads the bytes, and a line that the clear stored past the
//   caches comes from the memory at that use.  So a clear starts later than a
//   copy: at two times the cache of level 3, where the caches cannot keep the
//   lines of the clear until their use.  The rule reads no vendor.
//
//   The times of a clear and one write of each byte after it, on a core of Zen
//   4 with a cache of 16 MiB whose lines hold the old bytes, past the caches
//   against through them, in three runs:
//     12 MiB    19% to 32% more, although a copy starts there
//     16 MiB    3% to 22% more
//     24 MiB    4% less to 13% more
//     32 MiB    6% to 10% less
//     1 GiB     20% to 22% less
//   A clear with a write of one sixteenth after it, or with a read of each
//   byte, gains more from 32 MiB on.  Several threads of one cache of level 3
//   share its way to the memory and gain little, so one thread clears.
//
// This header is in the layer F0_doors of utils/rule-table.txt.  On aarch64 a
// copy and a clear store through the caches, and the header declares nothing.

#include <foundation/Platform.h>
#include <foundation/core/MemoryForms.h>
#include <foundation/os/Cpuid.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

#if defined(__x86_64__)

// The least start that a real cache gives, the floor of glibc 2.43.
inline constexpr std::size_t kLeastStreamStart = 16448;

// The start of a copy of a core of vendor with the facts level3 of its cache
// of level 3 (the rule).  Each division comes before its product, so no product
// passes 64 bits.
[[nodiscard]] constexpr std::size_t stream_start_of(CpuVendor vendor, CacheFacts level3) noexcept {
    bool const is_half_vendor =
        vendor == CpuVendor::intel || vendor == CpuVendor::centaur || vendor == CpuVendor::shanghai;
    bool const starts_at_half = is_half_vendor && level3.threads > 1;
    std::size_t const start = starts_at_half ? level3.bytes / 2 : level3.bytes / 4 * 3;
    return start < kLeastStreamStart ? kNoStreamStart : start;
}

// The start of a clear of a core with the facts level3 of its cache of level 3
// (the rule of a clear).  A cache that names less than the least start names no
// real cache, and a product past 64 bits is past each clear.
[[nodiscard]] constexpr std::size_t clear_start_of(CacheFacts level3) noexcept {
    std::size_t start = 0;
    bool const has_wrapped = __builtin_mul_overflow(level3.bytes, 2, &start);
    if (has_wrapped) return kNoStreamStart;
    return level3.bytes < kLeastStreamStart ? kNoStreamStart : start;
}

// The starts of a core from the leaves of source.  The place of the function in
// its caller is a rule of the memory symbols (CoreLeaves of
// foundation/os/Cpuid.h).  Complexity: at most 20 reads of a leaf.
template <LeafSource Source>
[[nodiscard, gnu::always_inline]] constexpr StreamStarts decode_stream_starts(Source const& source) noexcept {
    CpuVendor const vendor = vendor_of(source.words(0, 0));
    CacheFacts const level3 = decode_cache_facts(source, CoreCache::Level3);
    return StreamStarts{.copy = stream_start_of(vendor, level3), .clear = clear_start_of(level3)};
}

// The starts of the calling core (decode_stream_starts).
[[nodiscard, gnu::always_inline]] inline StreamStarts read_stream_starts() noexcept {
    return decode_stream_starts(CoreLeaves{});
}

#endif

}  // namespace foundation::os
