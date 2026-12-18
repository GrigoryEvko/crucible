// The compile-time checks of foundation/alloc/Spans.h.

#include <foundation/alloc/Spans.h>

#include <foundation/core/Index.h>
#include <foundation/reflect/NamedBytes.h>

#include <cstddef>
#include <type_traits>

namespace foundation::alloc {

// A record is two cache lines, and each byte is a named member: the link,
// the node, the class, the state, the first byte, the mapped bytes, the
// reservation, the huge units, the generation and the spare bytes.
static_assert(sizeof(SpanRecord) == kSpanRecordBytes && alignof(SpanRecord) == 64);
static_assert(::foundation::reflect::NamedBytes<SpanRecord>);
// A span record counts its lives, so a span gives a proof of its record.
static_assert(CountsLives<SpanRecord> && sizeof(SpanChecked) == 8);

// The classes: 2 MiB times 2^k for k of 0 to 9.  A span of a whole power of
// two of units takes its own class, one unit more takes the next class, and
// a span past 1 GiB takes none.
static_assert(core::kHugePageBytes.raw() == std::size_t{2} << 20 && kLargestClassedSpanBytes == std::size_t{1} << 30);
static_assert(span_class_of(1).expect("one unit").raw() == 0 && span_class_of(2).expect("two units").raw() == 1);
static_assert(span_class_of(3).expect("three units").raw() == 2 && span_class_of(4).expect("four units").raw() == 2);
static_assert(span_class_of(512).expect("1 GiB").raw() == 9 && span_class_of(513).is_none());
static_assert(span_class_bytes(SpanClass{core::StaticIndex<9>{}}).raw() == kLargestClassedSpanBytes);

// A NodeSpan owns its span alone: it moves and does not copy.
static_assert(!std::is_copy_constructible_v<NodeSpan> && !std::is_copy_assignable_v<NodeSpan>);
static_assert(std::is_nothrow_move_constructible_v<NodeSpan> && std::is_nothrow_move_assignable_v<NodeSpan>);

// A source holds atomic words that other threads reach at their address.
static_assert(!std::is_copy_constructible_v<SpanSource> && !std::is_move_constructible_v<SpanSource>);

// The mint takes only the allocation capability.
static_assert(CanMintNodeSpan<core::Alloc> && !CanMintNodeSpan<int>);

}  // namespace foundation::alloc
