// The compile-time checks of foundation/os/RangeEnd.h.

#include <foundation/os/RangeEnd.h>

#include <foundation/Transfer.h>
#include <foundation/reflect/ZeroImage.h>

#include <cstdint>
#include <type_traits>

namespace foundation::os::detail::range_end_self_test {

// Two libraries of a process and each of its threads use one table.
using Table = RangeTable<kWaitingRanges, kFilePlaces>;
static_assert(!std::is_copy_constructible_v<Table> && !std::is_move_constructible_v<Table>);
static_assert(!std::is_copy_assignable_v<Table> && !std::is_move_assignable_v<Table>);
static_assert(::foundation::transfer::Synchronized<Table>);

// The word none is zero, and it is the empty place.
static_assert(WaitingRange{}.is_none() && ::foundation::reflect::ZeroImage<WaitingRange>);
static_assert(sizeof(WaitingRange) == sizeof(std::uint64_t));

// A range keeps its address and its bytes, also at the first page and at the last one below 2^48.
inline constexpr std::uint64_t kLastPage = (std::uint64_t{1} << 48) - kWaitingPageBytes;
static_assert(WaitingRange::of(0, kWaitingPageBytes).first() == 0);
static_assert(!WaitingRange::of(0, kWaitingPageBytes).is_none());
static_assert(WaitingRange::of(kLastPage, kWaitingPageBytes).first() == kLastPage);
static_assert(WaitingRange::of(kLastPage, kWaitingPageBytes).bytes() == kWaitingPageBytes);

// The bytes of a part of a page count as the whole page, as they do for the kernel.
static_assert(WaitingRange::of(kWaitingPageBytes, 1).bytes() == kWaitingPageBytes);
static_assert(WaitingRange::of(kWaitingPageBytes, kWaitingPageBytes + 1).bytes() == 2 * kWaitingPageBytes);

// No word names a range of no byte, of 1 TiB or more, or past 2^48.
inline constexpr std::uint64_t kTooManyBytes = std::uint64_t{1} << 40;
static_assert(WaitingRange::of(kWaitingPageBytes, 0).is_none());
static_assert(WaitingRange::of(kWaitingPageBytes, kTooManyBytes).is_none());
static_assert(WaitingRange::of(kWaitingPageBytes, kTooManyBytes - kWaitingPageBytes).bytes()
              == kTooManyBytes - kWaitingPageBytes);
static_assert(WaitingRange::of(std::uint64_t{1} << 48, kWaitingPageBytes).is_none());

// Two ranges side by side join in each order, and two ranges with a gap do not.
inline constexpr WaitingRange kLowRange = WaitingRange::of(4 * kWaitingPageBytes, 2 * kWaitingPageBytes);
inline constexpr WaitingRange kNextRange = WaitingRange::of(6 * kWaitingPageBytes, 3 * kWaitingPageBytes);
inline constexpr WaitingRange kFarRange = WaitingRange::of(10 * kWaitingPageBytes, kWaitingPageBytes);
inline constexpr WaitingRange kBothRanges = WaitingRange::of(4 * kWaitingPageBytes, 5 * kWaitingPageBytes);
static_assert(kLowRange.joined_with(kNextRange) == kBothRanges && kNextRange.joined_with(kLowRange) == kBothRanges);
static_assert(kNextRange.joined_with(kFarRange).is_none() && kFarRange.joined_with(kLowRange).is_none());
static_assert(WaitingRange{}.joined_with(kLowRange).is_none() && kLowRange.joined_with(WaitingRange{}).is_none());
static_assert(kLowRange.joined_with(kLowRange).is_none());

// No join makes a range that a word cannot name.
static_assert(WaitingRange::of(kWaitingPageBytes, kTooManyBytes - kWaitingPageBytes)
                  .joined_with(WaitingRange::of(kTooManyBytes, kWaitingPageBytes))
                  .is_none());

}  // namespace foundation::os::detail::range_end_self_test
