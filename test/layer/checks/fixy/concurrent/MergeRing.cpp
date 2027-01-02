// The compile-time checks of fixy/concurrent/MergeRing.h.

#include <fixy/concurrent/MergeRing.h>

#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent {

namespace detail::merge_ring_checks {

struct MergeOwner final {};
using Ring = MergeRing<std::uint64_t, LaneCells{8}, LaneCount{4}, MergeOwner, LaneQuota{3}>;

// The ring states synchronized_by_proof{}, and the check of the mark holds on
// it: no door keeps a borrow that a caller gives it.
static_assert(::foundation::core::detail::synchronized_by_proof_check_v<Ring>);

// The memory of the ring: Lanes x Cells items, and the stated counts.
static_assert(Ring::capacity() == 32 && Ring::lane_count == 4 && Ring::lane_capacity == 8 && Ring::quota == 3);
static_assert(Ring::tail_interval == 2);
static_assert(MergeRing<std::uint64_t, LaneCells{1024}, LaneCount{1}, MergeOwner>::tail_interval == 64);
static_assert(MergeRing<std::uint64_t, LaneCells{2}, LaneCount{1}, MergeOwner>::tail_interval == 1);
static_assert(MergeRing<std::uint64_t, LaneCells{2}, LaneCount{1}, MergeOwner>::quota == 256);

// The mark holds on a ring with a lane block too, because its cursor holds no pointer.  So
// the compiler derives each fact but that of the writer, which binds its lane.  The ring
// has a line for the block, one for the opened lanes and one for the cursor.
using BlockRing = MergeRing<std::uint64_t, LaneCells{8}, lanes_of_the_mint, MergeOwner>;
static_assert(::foundation::core::detail::synchronized_by_proof_check_v<BlockRing>);
static_assert(::foundation::transfer::Sendable<detail::LaneBlockCursor>
              && ::foundation::transfer::SendableBeside<BlockRing::lane_writer>);
static_assert(!std::is_copy_constructible_v<BlockRing::lane_writer>
              && !std::is_default_constructible_v<BlockRing::lane_writer>);
// A writer is its lane and its position, and no bytes become one.
static_assert(sizeof(BlockRing::lane_writer) == 24 && !std::is_trivially_copyable_v<BlockRing::lane_writer>);
static_assert(sizeof(BlockRing) == 3 * 64);

// Each pop loads the address of the block and the cursor, and both stay in the first 8 bytes of
// their lines.  The start of a visit, which a pop can store, stays after the first 8 bytes of its
// line.  So no such load has the low bits of the address of a store of the consumer (the start of
// a position of fixy/concurrent/SpscRing.h).
using ::foundation::core::detail::member_offset_at;
static_assert(member_offset_at(^^BlockRing, 0) == 0 && member_offset_at(^^BlockRing, 2) == 2 * 64);
static_assert(sizeof(detail::LaneBlockCursor) == 8);
using BlockLane = detail::MergeLaneOf<std::uint64_t, 8, MergeOwner>;
static_assert(member_offset_at(^^BlockLane, 1) % 64 == 0 && member_offset_at(^^BlockLane, 2) % 64 >= 8);

// A lane holds no padding byte, so a ring of more lanes than padded_list_limit
// compiles (foundation/core/Scalar.h): one line of the set of the claimed
// lanes, one line of the cursor, and the lanes of six lines each.
using WideRing = MergeRing<std::uint64_t, LaneCells{8}, LaneCount{256}, MergeOwner>;
static_assert(sizeof(WideRing) == (256 * 6 + 1 + 1) * 64);

// A lease moves with its holder, and it does not copy or take an assignment:
// it names one lane of one ring for its life.  A lease and a proof do not
// cross a thread through a shared reference.
static_assert(std::is_nothrow_move_constructible_v<Ring::LaneLease>);
static_assert(!std::is_copy_constructible_v<Ring::LaneLease> && !std::is_copy_assignable_v<Ring::LaneLease>);
static_assert(!std::is_move_assignable_v<Ring::LaneLease>);
static_assert(!std::is_default_constructible_v<Ring::LaneLease>);
static_assert(!::foundation::transfer::Shareable<Ring::LaneLease>);
// The ring of a lease is a const member, so a wait can lend a lease to its condition
// (LentArgument of foundation/core/CaptureStore.h).
static_assert(::foundation::core::LentArgument<Ring::LaneLease&>);
// The end of a lease gives its lane back, as the end of a share of a pool
// gives the share back, so a lease is not linear, and neither is a holder that
// ends at the end of its scope.
static_assert(!::foundation::linear::is_linear_type(^^Ring::LaneLease));
static_assert(!std::is_default_constructible_v<Ring::ConsumerProof>
              && !std::is_copy_constructible_v<Ring::ConsumerProof>);
static_assert(!::foundation::transfer::Shareable<Ring::ConsumerProof>);

// A lease and a lane writer hold a const Ref, and their doors take no proof.  The check of
// synchronized{} (the nested classes of foundation/Transfer.h) reads the Ref: a lease can write
// the ring, and a writer can write a lane.  It admits both, because each one is itself a proof
// of the ring, which only the ring builds.
template <class Nested, class Owner>
consteval bool is_a_proof_that_writes() {
    namespace check = ::foundation::transfer::detail;
    return check::is_proof_type(^^Nested, ^^Owner)
        && (check::can_write_owner(^^Nested, ^^Owner) || check::holds_plain_borrow(^^Nested, ^^Owner));
}
static_assert(is_a_proof_that_writes<Ring::LaneLease, Ring>());
static_assert(is_a_proof_that_writes<BlockRing::lane_writer, BlockRing>());

// The ring is the one place of its lanes, and the counts of its type are enums,
// so a count of cells, of lanes and a quota cannot swap.
static_assert(!std::is_copy_constructible_v<Ring> && !std::is_move_constructible_v<Ring>);
static_assert(!std::is_convertible_v<LaneCells, LaneQuota> && !std::is_convertible_v<LaneQuota, LaneCount>);

// The facts of the ring as a part that holds items.  A ring whose constructor takes the count of its
// lanes has facts only for a count of lanes, so its type alone states none.
using MintedRing = MergeRing<std::uint64_t, LaneCells{8}, lanes_of_the_mint, MergeOwner, LaneQuota{3}>;
static_assert(::foundation::alloc::StatesPlaces<Ring> && !::foundation::alloc::StatesPlaces<MintedRing>);
static_assert(::foundation::alloc::StatesPlacesOfSize<MintedRing>);
// In the smallest lane, the consumer holds back no more than the ring has (StatesPlaces).
static_assert(
    ::foundation::alloc::StatesPlaces<MergeRing<std::uint64_t, LaneCells{1}, LaneCount{1}, MergeOwner, LaneQuota{1}>>);
static_assert(Ring::place_facts()
              == ::foundation::alloc::PlaceFacts{
                  .places = ::foundation::core::ElementCount{std::size_t{32}},
                  .starters = ::foundation::alloc::SideCount::many,
                  .order = ::foundation::alloc::EndOrder::first_in_first_out,
                  .held_by_ender = ::foundation::core::ElementCount{Ring::tail_interval - 1 + Ring::visit_bound},
                  .missed_by_starter = ::foundation::core::ElementCount{3 * 8 + Ring::tail_interval - 1}});
// The sure room is the same for each count of lanes, so a ring of the mint states it with its type.
static_assert(Ring::place_facts().sure_room().raw() == 8 - (Ring::tail_interval - 1)
              && Ring::place_facts().sure_room().raw() == Ring::sure_room);
static_assert(MintedRing::place_facts_of(LaneCount{1}).sure_room().raw() == MintedRing::sure_room
              && MintedRing::place_facts_of(LaneCount{9}).sure_room().raw() == MintedRing::sure_room);
static_assert(::foundation::alloc::StatesSureRoom<MintedRing>
              && ::foundation::alloc::sure_room_or<MintedRing>(MintedRing::channel_capacity) == MintedRing::sure_room
              && MintedRing::sure_room < MintedRing::channel_capacity);
static_assert(MintedRing::place_facts_of(LaneCount{4}).places == Ring::place_facts().places);
static_assert(MintedRing::place_facts_of(LaneCount{1}).starters == ::foundation::alloc::SideCount::one);

}  // namespace detail::merge_ring_checks

}  // namespace fixy::concurrent
