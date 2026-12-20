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

// No caller outside a broker builds or copies the key of a source, so only
// the thread of a broker books through a source.  The kernel source is a
// source.  It holds only the borrow of a root set, which the owner gives at
// the make of the source, because the context of the thread of the broker
// gives each booking its tags.  So no source exists without a set, and the
// source moves into its broker.
static_assert(!std::is_default_constructible_v<SourceKey> && !std::is_copy_constructible_v<SourceKey>);
static_assert(HugePageSource<KernelHugePageSource>);
static_assert(sizeof(KernelHugePageSource) == sizeof(::foundation::os::RootSetRef));
static_assert(!std::is_default_constructible_v<KernelHugePageSource>);
static_assert(std::is_nothrow_move_constructible_v<KernelHugePageSource>);

// A source whose doors take no key is no source.
struct KeylessSource {
    ::foundation::core::Result<::foundation::os::BookedSpan, ::foundation::os::Errno>
    book(::foundation::os::SpanUnits units, ::foundation::os::Placement placement) noexcept;
    ::foundation::core::Result<::foundation::os::SpanCensus, ::foundation::os::Errno>
    census_of(::foundation::os::BookedSpan const& span) noexcept;
};
static_assert(!HugePageSource<KeylessSource>);

// The cells of the stash read zero at T{}, so a child of fork() reads each
// slot empty and each demand at zero.
static_assert(::foundation::os::WipeOnForkCells<StashCells>);

// Only a broker makes the proof of the filler of a stash.
static_assert(!std::is_default_constructible_v<StashFiller>);
static_assert(!std::is_constructible_v<::foundation::SoleWriterProof<StashFiller, StashRole>>);

// A lease of a demand holds its count until it ends: it moves, and it does
// not copy, assign or build from nothing.
static_assert(std::is_nothrow_move_constructible_v<DemandLease> && !std::is_copy_constructible_v<DemandLease>);
static_assert(!std::is_move_assignable_v<DemandLease> && !std::is_default_constructible_v<DemandLease>);

// The broker stays at the address of its Box: its thread borrows it.  Two
// threads write it, so it is Synchronized.
static_assert(!std::is_copy_constructible_v<HugePageBroker<KernelHugePageSource>>);
static_assert(!std::is_move_constructible_v<HugePageBroker<KernelHugePageSource>>);
static_assert(::foundation::transfer::Synchronized<HugePageBroker<KernelHugePageSource>>);

// The gate of the mint asks a context that starts a thread.  The broker
// context is a background context of the load row.
namespace eff = ::foundation::effects;
static_assert(CtxStartsBroker<::fixy::BgLoadCtx>);
static_assert(!CtxStartsBroker<eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO,
                                                            eff::Effect::Block, eff::Effect::Nondet>>>);

}  // namespace fixy::concurrent::detail::huge_page_broker_self_test
