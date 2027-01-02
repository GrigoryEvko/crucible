#pragma once

// The next region of bytes in the block of the one before it, when it still reads some
// ranges of the old region.
//
//   ByteMove                    a range of the old region, and the offset of its first byte
//                               in the next one
//   can_hold_region(block, bytes)
//                               true when the next region of the count fits in the block by
//                               the counts and the alignment, for a caller that did not
//                               build its list of moves yet
//   move_region(alloc, block, bytes, moves)
//                               takes the block of the old region, and gives the same block
//                               with the next one.  Each range stands at its target, and
//                               each other byte reads zero
//   UnmovedRegion               the block of an old region that did not move, with each
//                               byte as it was
//
// A change with two blocks copies the ranges from the old block into a new one, so the two
// stand at one time.  This door needs the one block, and a waiting room for a cycle.
//
// Waiting room
//   Ranges can wait for each other in a cycle, such as two ranges that change places.  Then
//   the shortest range of the cycle waits outside of the block until its target is free.  The
//   room is one block of the host.  The cycles use the same bytes of it one after the other, and
//   two ranges stand in it at one time only when their cycles hold each other.  The room of one
//   cycle of two ranges has at most half of their bytes.
//
// When the region does not move
//   UnmovedRegion comes before the first write, and the caller then copies from its block
//   into another one:
//     - The next region does not fit in the block (the fit).
//     - The host gives no waiting room.
//     - A range ends past its region, or two ranges share a byte of the old region or of the
//       next one.  The moves come from a plan, and a file can hold the plan.
//
// Fit
//   A region fits in a block when each of these holds:
//     - Its bytes need no more storage than the block has, in the same size class of the
//       allocator.
//     - The first byte of the block has the alignment of the region.
//     - A span has the units of 2 MiB of the region, and no unit more.  The old region can
//       have written each page of its span, and the next one holds them for its whole life.
//       So it holds less than one unit more than in a block of its own.
//     - The first page of a span stands on the memory node of the calling thread.  A region
//       on a far node would pay for the distance at each access.  A page with no frame has no
//       node, and a host can refuse the query.  The region does not fit then.
//   A block of a slab class takes the same slot for each count of its class.  It comes from the
//   heap of the thread, whose node stays the same from its first claim on
//   (foundation/alloc/HeapState.h).  So a new block would stand no nearer, and the door asks for
//   no node.
//
// Order of the moves
//   The order and the reason why no move writes over a range that still waits stand beside
//   the loop in src/foundation/RegionMoves.cpp.

#include <foundation/AlignedBytes.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Side.h>
#include <foundation/core/Storage.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation {

namespace core::side {

// The role of the offset that a range takes in the next region.
struct MoveTarget final {};

// The roles of the counts of the two regions of a move.
struct EndedRegion final {};
struct NextRegion final {};

// The roles of the two counts of the fit: the bytes of the storage, and the bytes that the next
// region takes.  Each count is rounded up to its alignment.
struct HeldStorage final {};
struct AskedStorage final {};

}  // namespace core::side

// A range of the old region that the next region still reads, and the offset of its first
// byte in the next region.
class ByteMove final {
public:
    constexpr ByteMove(ByteWindow source, core::Side<core::side::MoveTarget, core::ByteCount> target) noexcept
        : source_{source}, target_{target.value()} {}

    [[nodiscard]] constexpr ByteWindow source() const noexcept { return source_; }
    [[nodiscard]] constexpr core::ByteCount target() const noexcept { return target_; }

private:
    ByteWindow source_;
    core::ByteCount target_;
};

// The old region of a move_region that did not move it, with each byte as it was.  The next
// region still reads some of them, so the value is linear: into_block() is its one way out.
// sendable{}: a move-only owner of bytes that the free of the process takes from each thread (its check file).
template <std::size_t Align>
    requires detail::BlockAlignment<Align>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::transfer::sendable{}]] UnmovedRegion final {
public:
    explicit UnmovedRegion(AnyAlignedBytes<Align> block) noexcept : block_{std::move(block)} {}

    [[nodiscard]] UnmovedRegion(UnmovedRegion&&) noexcept = default;
    UnmovedRegion& operator=(UnmovedRegion&&) noexcept = default;
    UnmovedRegion(UnmovedRegion const&) = delete("the region owns its block alone");
    UnmovedRegion& operator=(UnmovedRegion const&) = delete("the region owns its block alone");
    ~UnmovedRegion() = default;

    // The block of the region, for a copy into another block.
    [[nodiscard]] AnyAlignedBytes<Align> into_block() && noexcept { return std::move(block_); }

private:
    AnyAlignedBytes<Align, core::HandedOn> block_;
};

namespace detail {

// What the two counts tell of the fit.
enum class CountFit : std::uint8_t {
    misfits,
    fits,
    fits_on_near_node,  // the storage is a span, so its node decides
};

// The fit of a region that takes the asked bytes in the held storage, by the two counts alone.
// Complexity: O(1).
[[nodiscard]] CountFit judge_counts_(core::Side<core::side::HeldStorage, core::ByteCount> held,
                                     core::Side<core::side::AskedStorage, core::ByteCount> asked) noexcept;

// The fit of a region of the count in the block, by the alignment and the two counts.
// Complexity: O(1).
template <std::size_t Align, std::size_t BlockAlign>
[[nodiscard]] CountFit judge_block_(AnyAlignedBytes<Align> const& block,
                                    ::foundation::alloc::BlockBytes<BlockAlign> bytes) noexcept {
    using Facts = typename core::detail::owner::AlignedBytesState<BlockAlign, core::Alloc>::facts;
    if (!block.template is_aligned<BlockAlign>()) return CountFit::misfits;
    return judge_counts_(core::side_as<core::side::HeldStorage>(block.storage_bytes()),
                         core::side_as<core::side::AskedStorage>(Facts::bytes_of(core::ElementCount{bytes.raw()})));
}

// Moves each range to its target in the block, and writes zero over each other byte that the
// two regions share.  The block holds the two regions, and each byte past the old one reads
// zero.  False for a list that breaks its rules and for a refused waiting room: no byte of the
// block changed then.  Complexity: O(moves log moves), O(moves) more for each range that waits
// in the room, the bytes of the ranges, and the clear of the rest.
[[nodiscard]] bool move_ranges_(core::Alloc alloc, core::View<std::uint8_t> block, core::View<ByteMove const> moves,
                                core::Side<core::side::EndedRegion, core::ByteCount> ended,
                                core::Side<core::side::NextRegion, core::ByteCount> next) noexcept;

}  // namespace detail

// True when a region of the count fits in the block by its alignment and the two counts (the
// fit).  A caller asks this before it builds a list of moves.  The node of a span stays for
// move_region, because that question costs two calls of the kernel.  Complexity: O(1).
template <std::size_t Align, std::size_t BlockAlign>
    requires(BlockAlign >= Align)
[[nodiscard]] bool can_hold_region(AnyAlignedBytes<Align> const& block,
                                   ::foundation::alloc::BlockBytes<BlockAlign> bytes) noexcept {
    return detail::judge_block_(block, bytes) != detail::CountFit::misfits;
}

// Ends the region of the block, and starts the next one of the count in the same block.  Each
// range of the moves stands at its target, and each other byte reads zero.  UnmovedRegion gives
// the block back as it was (when the region does not move).  Complexity: that of
// detail::move_ranges_, and two calls of the kernel for a span.
template <std::size_t Align, std::size_t BlockAlign>
    requires(BlockAlign >= Align)
[[nodiscard]] core::Result<AnyAlignedBytes<Align>, UnmovedRegion<Align>>
move_region(core::Alloc alloc, AnyAlignedBytes<Align> block, ::foundation::alloc::BlockBytes<BlockAlign> bytes,
            core::View<ByteMove const> moves) noexcept {
    using Moved = core::Result<AnyAlignedBytes<Align>, UnmovedRegion<Align>>;
    detail::CountFit const fit = detail::judge_block_(block, bytes);
    bool const is_held =
        fit == detail::CountFit::fits || (fit == detail::CountFit::fits_on_near_node && block.is_on_near_node());
    if (!is_held) return Moved{core::err(UnmovedRegion<Align>{std::move(block)})};
    core::ByteCount const ended{block.view().size()};
    core::ByteCount const next{bytes.raw()};
    AnyAlignedBytes<Align> both = std::move(block).recounted(core::ByteCount{core::max(ended.raw(), next.raw())});
    bool const is_moved = detail::move_ranges_(alloc, both.view(), moves, core::side_as<core::side::EndedRegion>(ended),
                                               core::side_as<core::side::NextRegion>(next));
    if (!is_moved) return Moved{core::err(UnmovedRegion<Align>{std::move(both).recounted(ended)})};
    return Moved{std::move(both).recounted(next)};
}

}  // namespace foundation
