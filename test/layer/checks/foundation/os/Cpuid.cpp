// The compile-time checks of foundation/os/Cpuid.h.

#include <foundation/os/Cpuid.h>

namespace foundation::os {

#if defined(__x86_64__)

// A subleaf of no cache gives no bytes, whatever its other words hold.
static_assert(cache_bytes_of(CpuidWords{.eax = 0, .ebx = ~0U, .ecx = ~0U, .edx = 0}) == 0);

// The words of the cache of level 3 of one complex of Zen 4: data and code
// (kind 3) at level 3, 16 ways, 1 partition, lines of 64 bytes and 16384
// sets, which give 16 MiB.
inline constexpr CpuidWords kZen4Level3ForCheck{
    .eax = (3U << 5) | 3U, .ebx = (15U << 22) | (0U << 12) | 63U, .ecx = 16383U, .edx = 0};
static_assert(cache_kind_of(kZen4Level3ForCheck) == 3);
static_assert(cache_level_of(kZen4Level3ForCheck) == 3);
static_assert(cache_bytes_of(kZen4Level3ForCheck) == std::uint64_t{16} << 20);

// The largest count of each field gives 2^64 bytes, which names no real
// cache, so the subleaf gives 0 and not a product that wraps.
inline constexpr CpuidWords kLargestCountsForCheck{.eax = 3U, .ebx = ~0U, .ecx = ~0U, .edx = 0};
static_assert(cache_bytes_of(kLargestCountsForCheck) == 0);

// The largest counts with one set less give 2^63 bytes, which fit.
inline constexpr CpuidWords kHalfLargestForCheck{.eax = 3U, .ebx = ~0U, .ecx = 0x7FFFFFFFU, .edx = 0};
static_assert(cache_bytes_of(kHalfLargestForCheck) == std::uint64_t{1} << 63);

// The data cache of level 1 is the subleaf of level 1 and kind 1, and the
// caches of level 2 and 3 are the subleaves of kind 3 for data and code.
static_assert(cache_level_of(CoreCache::Level1Data) == 1 && cache_kind_of(CoreCache::Level1Data) == 1);
static_assert(cache_level_of(CoreCache::Level2) == 2 && cache_kind_of(CoreCache::Level2) == 3);
static_assert(cache_level_of(CoreCache::Level3) == 3 && cache_kind_of(CoreCache::Level3) == 3);
static_assert(cache_level_of(kZen4Level3ForCheck) == cache_level_of(CoreCache::Level3)
              && cache_kind_of(kZen4Level3ForCheck) == cache_kind_of(CoreCache::Level3));

#endif

}  // namespace foundation::os
