// The compile-time checks of foundation/RegionMoves.h.

#include <foundation/RegionMoves.h>

#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>

#include <type_traits>
#include <utility>

namespace foundation {

namespace {

using Region = AnyAlignedBytes<256>;
using Unmoved = UnmovedRegion<256>;

// A region that did not move is linear, because the next region still reads some of its bytes.
// It is the error of a Result, and its one way out gives the block.
static_assert(sizeof(Unmoved) == sizeof(Region) && ::foundation::linear::is_linear_type(^^Unmoved));
static_assert(core::ErrorValue<Unmoved> && ::foundation::transfer::Sendable<Unmoved>);
static_assert(std::is_nothrow_move_constructible_v<Unmoved> && !std::is_copy_constructible_v<Unmoved>
              && !std::is_default_constructible_v<Unmoved> && !std::is_convertible_v<Region, Unmoved>);
static_assert(std::is_same_v<decltype(std::declval<Unmoved>().into_block()), Region>);

// A move takes its count at the least alignment of the block or at a larger one, and it gives
// the block of the next region or the unmoved one.
template <std::size_t Align>
using MovedAt = decltype(move_region(std::declval<core::Alloc>(), std::declval<Region>(),
                                     std::declval<::foundation::alloc::BlockBytes<Align>>(),
                                     std::declval<core::View<ByteMove const>>()));
static_assert(std::is_same_v<MovedAt<256>, core::Result<Region, Unmoved>>
              && std::is_same_v<MovedAt<4096>, core::Result<Region, Unmoved>>);

// A move names its range and its target, and no call can give the two counts in a wrong order.
static_assert(!std::is_constructible_v<ByteMove, ByteWindow, core::ByteCount> && sizeof(ByteMove) == 24);

}  // namespace

}  // namespace foundation
