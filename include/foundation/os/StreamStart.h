#pragma once

// The start of the stores past the caches: the count of bytes from which a
// copy of two ranges apart writes to memory with no line in the caches
// (foundation/core/MemoryForms.h).
//
//   stream_start_of(vendor, level3)   the start of a core, from its vendor and
//                                     the facts of its cache of level 3
//   decode_stream_start(source)       the start from a source of leaves
//   read_stream_start()               the start of the calling core
//   kNoStreamStart                    the start of a core that names no cache
//                                     of level 3: no copy gets to it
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
// This header is in the layer F0_doors of utils/rule-table.txt.  On aarch64 a
// copy stores through the caches, and the header declares only kNoStreamStart.

#include <foundation/Platform.h>
#include <foundation/os/Cpuid.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

// The start of a core that names no cache of level 3, and the start before the
// start step memory_facts: the largest count, so each copy stores through the
// caches.
inline constexpr std::size_t kNoStreamStart = ~std::size_t{0};

#if defined(__x86_64__)

// The least start that a real cache gives, the floor of glibc 2.43.
inline constexpr std::size_t kLeastStreamStart = 16448;

// The start of a core of vendor with the facts level3 of its cache of level 3
// (the rule).  Each division comes before its product, so no product passes
// 64 bits.
[[nodiscard]] constexpr std::size_t stream_start_of(CpuVendor vendor, CacheFacts level3) noexcept {
    bool const is_half_vendor =
        vendor == CpuVendor::intel || vendor == CpuVendor::centaur || vendor == CpuVendor::shanghai;
    bool const starts_at_half = is_half_vendor && level3.threads > 1;
    std::size_t const start = starts_at_half ? level3.bytes / 2 : level3.bytes / 4 * 3;
    return start < kLeastStreamStart ? kNoStreamStart : start;
}

// The start of a core from the leaves of source.  Complexity: at most 20 reads
// of a leaf.
template <LeafSource Source>
[[nodiscard]] CRUCIBLE_INLINE constexpr std::size_t decode_stream_start(Source const& source) noexcept {
    CpuVendor const vendor = vendor_of(source.words(0, 0));
    return stream_start_of(vendor, decode_cache_facts(source, CoreCache::Level3));
}

// The start of the calling core (decode_stream_start).
[[nodiscard]] CRUCIBLE_INLINE std::size_t read_stream_start() noexcept { return decode_stream_start(CoreLeaves{}); }

#endif

}  // namespace foundation::os
