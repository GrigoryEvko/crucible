// The compile-time checks of foundation/alloc/Spans.h.

#include <foundation/alloc/Spans.h>

#include <foundation/core/Domain.h>
#include <foundation/core/Index.h>
#include <foundation/core/NonZeroCount.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/PageSource.h>
#include <foundation/reflect/NamedBytes.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::alloc {

// A record is two cache lines, and each byte is a named member: the link,
// the stacks, the first byte, the mapped bytes, the reservation, the huge
// units, the lease cell and the spare bytes.
static_assert(sizeof(SpanRecord) == kSpanRecordBytes && alignof(SpanRecord) == 64);
static_assert(::foundation::reflect::NamedBytes<SpanRecord>);
// A span record counts its lives, so a span gives a proof of its record.
static_assert(CountsLives<SpanRecord> && sizeof(SpanChecked) == 8);

// The lives of a span: a record is a leased record of two states, which
// starts idle.  A life starts from idle to live and ends from live to idle,
// and the tag admits no other edge, so no take starts a second life of a
// live record and no give skips the end of a life.
static_assert(LeaseTag<SpanRegistryTag> && LeasedRecord<SpanRecord, SpanRegistryTag>);
static_assert(std::is_same_v<lease_start_t<SpanRegistryTag>, SpanIdle>);
static_assert(MintsRecordLease<SpanLive, SpanRecord, SpanRegistryTag>);
static_assert(!MintsRecordLease<SpanIdle, SpanRecord, SpanRegistryTag>);
static_assert(is_lease_edge_v<SpanRegistryTag, SpanLive, SpanIdle>);
static_assert(!is_lease_edge_v<SpanRegistryTag, SpanLive, SpanLive>
              && !is_lease_edge_v<SpanRegistryTag, SpanIdle, SpanIdle>);
static_assert(sizeof(LeaseCell<SpanRegistryTag>) == 8);

// The classes: 2 MiB times 2^k for k of 0 to 9.  A span of a whole power of
// two of units takes its own class, one unit more takes the next class, and
// a span past 1 GiB takes none.
static_assert(core::kHugePageBytes.raw() == std::size_t{2} << 20 && kLargestClassedSpanBytes == std::size_t{1} << 30);
static_assert(span_class_of(core::NonZeroCount::of<1>()).expect("one unit").raw() == 0
              && span_class_of(core::NonZeroCount::of<2>()).expect("two units").raw() == 1);
static_assert(span_class_of(core::NonZeroCount::of<3>()).expect("three units").raw() == 2
              && span_class_of(core::NonZeroCount::of<4>()).expect("four units").raw() == 2);
static_assert(span_class_of(core::NonZeroCount::of<512>()).expect("1 GiB").raw() == 9
              && span_class_of(core::NonZeroCount::of<513>()).is_none());
static_assert(span_class_bytes(SpanClass{core::StaticIndex<9>{}}).raw() == kLargestClassedSpanBytes);

// The class of each count of units of 1 to 1024: the power of two at or
// above the count up to 512 units, which is 1 GiB, and no class past it.
// The predicate holds at each other value of the domain with no call, so
// the proof costs the calls of 1024 counts.
inline constexpr auto takes_the_class_of_its_units = [](std::uint16_t units) noexcept {
    if (units == 0 || units > 1024) return true;
    core::Option<SpanClass> const span_class =
        span_class_of(core::NonZeroCount::check(core::ElementCount{units}).expect("a count above zero"));
    if (units > 512) return span_class.is_none();
    return span_class.match(
        [units](SpanClass chosen) noexcept {
            std::size_t const fit = std::size_t{1} << chosen.raw();
            // The class holds the count, and the class below it does not.
            return units <= fit && (chosen.raw() == 0 || units > fit / 2);
        },
        []() noexcept { return false; });
};
constexpr auto each_count_of_units = core::for_each_value<std::uint16_t, takes_the_class_of_its_units, 32>();
static_assert(each_count_of_units.holds(), each_count_of_units.report());

// Each class: its bytes are 2 MiB times 2^k, the count of its own units
// takes it again, and the classes of 1 to 64 units are its huge classes.
// The demand cap of each huge class holds the spans of 64 MiB, and at least
// one span.
inline constexpr auto holds_at_each_class = [](std::uint8_t raw) noexcept {
    return SpanClass::check(raw).match(
        [raw](SpanClass span_class) noexcept {
            std::size_t const units = std::size_t{1} << raw;
            bool const is_own_class =
                span_class_of(core::NonZeroCount::check(core::ElementCount{units}).expect("a count above zero"))
                    .match([raw](SpanClass found) noexcept { return found.raw() == raw; },
                           []() noexcept { return false; });
            bool const has_bytes = span_class_bytes(span_class).raw() == core::kHugePageBytes.raw() * units;
            bool const is_huge_when_small =
                huge_class_of(span_class)
                    .match(
                        [units](HugeSpanClass huge) noexcept {
                            std::size_t const spans = kHugeDemandBytes / (core::kHugePageBytes.raw() * units);
                            return units <= os::kMaxSpanUnits && huge_demand_cap(huge) == (spans == 0 ? 1U : spans);
                        },
                        [units]() noexcept { return units > os::kMaxSpanUnits; });
            return is_own_class && has_bytes && is_huge_when_small;
        },
        [raw]() noexcept { return raw >= kSpanClassCount; });
};
constexpr auto each_class = core::for_each_value<std::uint8_t, holds_at_each_class>();
static_assert(each_class.holds(), each_class.report());

// A NodeSpan owns its span alone: it moves and does not copy.
static_assert(!std::is_copy_constructible_v<NodeSpan> && !std::is_copy_assignable_v<NodeSpan>);
static_assert(std::is_nothrow_move_constructible_v<NodeSpan> && std::is_nothrow_move_assignable_v<NodeSpan>);

// An UnwrittenSpan owns its span alone too.  It lends no byte, and only its door
// zeroed(), on an rvalue, turns it into a NodeSpan.
template <class Span>
concept GivesAView = requires(Span& span) { span.view(); };
template <class Span>
concept GivesZeroedByRvalue = requires(Span&& span) {
    { static_cast<Span&&>(span).zeroed() } -> std::same_as<NodeSpan>;
};
template <class Span>
concept GivesZeroedByLvalue = requires(Span& span) { span.zeroed(); };
static_assert(!std::is_copy_constructible_v<UnwrittenSpan> && !std::is_copy_assignable_v<UnwrittenSpan>);
static_assert(std::is_nothrow_move_constructible_v<UnwrittenSpan> && std::is_nothrow_move_assignable_v<UnwrittenSpan>);
static_assert(GivesAView<NodeSpan> && !GivesAView<UnwrittenSpan>);
static_assert(GivesZeroedByRvalue<UnwrittenSpan> && !GivesZeroedByLvalue<UnwrittenSpan>);
static_assert(!std::is_convertible_v<UnwrittenSpan&&, NodeSpan> && !std::is_constructible_v<NodeSpan, UnwrittenSpan&&>);
static_assert(!std::is_constructible_v<UnwrittenSpan, NodeSpan&&>);

// A source holds atomic words that other threads reach at their address.
static_assert(!std::is_copy_constructible_v<SpanSource> && !std::is_move_constructible_v<SpanSource>);

// A source takes only a registry, and only reserve_span_registry makes one:
// no plain reservation becomes a registry or a source.  A registry owns its
// reservation alone, so it moves and does not copy.
static_assert(std::is_constructible_v<SpanSource, SpanRegistry&&>);
static_assert(!std::is_constructible_v<SpanSource, os::Reservation&&>);
static_assert(!std::is_constructible_v<SpanRegistry, os::Reservation&&>);
static_assert(!std::is_copy_constructible_v<SpanRegistry> && std::is_nothrow_move_constructible_v<SpanRegistry>);

// The records of a registry: one for each 128 bytes, and at most the records
// that a link of 32 bits names.  A page of 4 KiB holds 32 records, and a
// reserve of the most records rounds up to 2^39 bytes, which would hold
// 2^32 records.
static_assert(span_registry_records(core::ByteCount{std::size_t{4096}}).raw() == 32);
static_assert(span_registry_records(core::ByteCount{std::size_t{127}}).raw() == 0);
static_assert(span_registry_records(core::ByteCount{kMostSpanRecords * kSpanRecordBytes}).raw() == kMostSpanRecords);
static_assert(span_registry_records(core::ByteCount{std::size_t{1} << 39}).raw() == kMostSpanRecords);

// The unit table: one entry of 4 bytes for each huge page of the address
// space that a mapping with no hint can get.
static_assert(std::size_t{1} << kAddressUnitShift == core::kHugePageBytes.raw());
static_assert(kAddressUnitCount << kAddressUnitShift == std::size_t{1} << kUserAddressBits);
static_assert(kSpanUnitTableBytes == 4 * kAddressUnitCount);
static_assert(!std::is_copy_constructible_v<SpanUnitTable> && !std::is_move_constructible_v<SpanUnitTable>);

// The bytes of a source.  The start of the root writes each of them, so a longer source can cost
// each process a page.
static_assert(sizeof(SpanSource) == 12736);

// One step of the purge gives back whole units, so the bytes that a span keeps are whole units too.
static_assert(kSpanPurgeBytesPerStep.raw() % core::kHugePageBytes.raw() == 0 && kSpanPurgeBytesPerStep.raw() != 0);

// The mint takes only the allocation capability.
static_assert(CanMintNodeSpan<core::Alloc> && !CanMintNodeSpan<int>);

}  // namespace foundation::alloc
