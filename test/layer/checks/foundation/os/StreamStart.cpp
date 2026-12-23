// The compile-time checks of foundation/os/StreamStart.h.

#include <foundation/os/StreamStart.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

#if defined(__x86_64__)

// The cache of level 3 of one complex of Zen 4c: 16 MiB for 16 threads.  AMD
// and Hygon start at three quarters of it, for each count of threads.
inline constexpr CacheFacts kZen4cLevel3ForCheck{.bytes = std::uint64_t{16} << 20, .threads = 16};
static_assert(stream_start_of(CpuVendor::amd, kZen4cLevel3ForCheck) == std::size_t{12} << 20);
static_assert(stream_start_of(CpuVendor::hygon, kZen4cLevel3ForCheck) == std::size_t{12} << 20);

// Intel, Centaur and Shanghai start at one half of a cache that threads share.
static_assert(stream_start_of(CpuVendor::intel, kZen4cLevel3ForCheck) == std::size_t{8} << 20);
static_assert(stream_start_of(CpuVendor::centaur, kZen4cLevel3ForCheck) == std::size_t{8} << 20);
static_assert(stream_start_of(CpuVendor::shanghai, kZen4cLevel3ForCheck) == std::size_t{8} << 20);

// One half is more than three quarters of the share of one of two threads, so
// two threads already take it.  One thread, and no count of threads, take the
// later start.
static_assert(stream_start_of(CpuVendor::intel, CacheFacts{.bytes = 1048576, .threads = 2}) == 524288);
static_assert(stream_start_of(CpuVendor::intel, CacheFacts{.bytes = 1048576, .threads = 1}) == 786432);
static_assert(stream_start_of(CpuVendor::intel, CacheFacts{.bytes = 1048576, .threads = 0}) == 786432);

// An unknown vendor takes the latest start of each vendor.
static_assert(stream_start_of(CpuVendor::unknown, kZen4cLevel3ForCheck) == std::size_t{12} << 20);

// The floor: a cache whose start is the floor gives it, and a cache with one
// line less gives no start.  A cache of no bytes gives none.
static_assert(stream_start_of(CpuVendor::intel, CacheFacts{.bytes = 32896, .threads = 2}) == kLeastStreamStart);
static_assert(stream_start_of(CpuVendor::intel, CacheFacts{.bytes = 32832, .threads = 2}) == kNoStreamStart);
static_assert(stream_start_of(CpuVendor::amd, CacheFacts{}) == kNoStreamStart);

// The largest cache that 64 bits hold gives a start with no overflow.
static_assert(stream_start_of(CpuVendor::amd, CacheFacts{.bytes = ~std::uint64_t{0}, .threads = 1})
              == ~std::uint64_t{0} / 4 * 3);

// A clear starts at two times the cache, whatever threads share it.  A cache
// below the least start gives none, and neither does a product past 64 bits.
static_assert(clear_start_of(kZen4cLevel3ForCheck) == std::size_t{32} << 20);
static_assert(clear_start_of(CacheFacts{.bytes = 1048576, .threads = 1}) == 2097152);
static_assert(clear_start_of(CacheFacts{.bytes = kLeastStreamStart, .threads = 1}) == 2 * kLeastStreamStart);
static_assert(clear_start_of(CacheFacts{.bytes = kLeastStreamStart - 1, .threads = 1}) == kNoStreamStart);
static_assert(clear_start_of(CacheFacts{}) == kNoStreamStart);
static_assert(clear_start_of(CacheFacts{.bytes = std::uint64_t{1} << 63, .threads = 1}) == kNoStreamStart);

#endif

}  // namespace foundation::os
