// The compile-time checks of fixy/concurrent/HugePageBroker.h.

#include <fixy/concurrent/HugePageBroker.h>

#include <type_traits>

namespace fixy::concurrent::detail::huge_page_broker_self_test {

// A span of huge pages has one owner: it moves to the thread that takes it,
// and it neither copies nor builds from nothing.
static_assert(std::is_nothrow_move_constructible_v<HugeSpan> && !std::is_copy_constructible_v<HugeSpan>);
static_assert(!std::is_default_constructible_v<HugeSpan> && !std::is_move_assignable_v<HugeSpan>);
static_assert(!std::is_constructible_v<HugeSpan, ::foundation::os::BookedSpan&&, ::foundation::os::SpanCensus>);
static_assert(::foundation::transfer::Sendable<HugeSpan>);

// The admitted span carries the tier Huge of the page backing, which a gate
// reads as evidence, and its band costs the size of the span.
static_assert(::fixy::EvidenceBand<BackedHugeSpan>);
static_assert(::fixy::band_tier_v<BackedHugeSpan> == ::fixy::PageBackingTag_v::Huge);
static_assert(sizeof(BackedHugeSpan) == sizeof(HugeSpan));

// No caller builds the key of the band or of a booking.
static_assert(!std::is_default_constructible_v<::fixy::PageBackingKeyDoor>);
static_assert(!std::is_default_constructible_v<::foundation::os::BookingDoor>);

}  // namespace fixy::concurrent::detail::huge_page_broker_self_test
