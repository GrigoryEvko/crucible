#pragma once

// A ring of many producers and one consumer: one SPSC lane for each live
// producer, which a producer claims for its life, and a consumer that takes
// the items of the lanes greedily, in a fixed rotation with a quota.
//
// Bound
//   The ring holds Lanes lanes, so at most Lanes producers hold a lane at one
//   time.  A claim past the bound gives no lease, and the caller sees the
//   refusal.  The owner chose this bound for the merge form of a channel, for
//   two reasons: no producer degrades in silence to a slower shared path, and
//   the bound is in the type.  A set of producers with no bound takes the
//   MPSC ring of fixy/concurrent/MpscRing.h, whose producers share one head.
//
// Lane block
//   A ring of the count lanes_of_the_mint has no bound in its type and no claim.
//   Its constructor takes the count, and the ring holds exactly that count of
//   lanes in one block of the heap.  open_next_lane gives its owner the LaneWriter of
//   the next lane, so each lane has one writer.  A writer binds its lane, so a push
//   computes no address.
//   A move and the end of a writer give its position away, and such a position looks
//   like one of a full lane.  So a push of the source of a move ends the process in the
//   cold test of a full lane, and no push that finds room pays a test for it.
//
// Memory
//   The lanes hold Lanes x Cells items.  Each lane is one SPSC ring of
//   fixy/concurrent/SpscRing.h: four lines of its indexes, one empty line and
//   the lines of its cells, which are its own, so no two lanes share a line.
//   The set of the claimed lanes takes a line, and the state of the consumer
//   takes a line.
//
// Lanes
//   claim_lane() takes the first free lane of the set of the claimed lanes
//   with a read-modify-write of acquire and release order, and gives a
//   LaneLease.  The lease names its ring and its lane, so it pushes only into
//   that lane of that ring: the push doors are members of the lease, and the
//   ring has no push door.  release() of the lease gives the lane back with
//   a read-modify-write of the same order.  The next claim of the lane reads
//   that write, so the next producer of the lane opens its position from the
//   last head that the last producer published (the positions of
//   fixy/concurrent/SpscRing.h).  The items that the last producer left in the
//   lane stay ahead of the items of the next one.
//   A lease names its ring, so no lease outlives the ring: the rule
//   view-escape refuses a use of a lease after the end of its ring, and the
//   end of a ring with a claimed lane ends the process.
//
// Order of a receive
//   The consumer pops the lane of its cursor until the lane is empty or until
//   it took Quota items in one visit of the lane.  Then it publishes the tail
//   of that lane and moves the cursor to the next lane in the order of the
//   lane indexes, and from the last lane to the first.  A walk of each lane
//   that finds no item gives no item.  So:
//     - the items of one lane come in the order of their pushes, across the
//       producers of the lane, and
//     - each lane waits at most (Lanes - 1) x Quota items for its next visit.
//   Which lane holds an item when the walk reaches it depends on the
//   schedule, so the merged stream of two runs with the same inputs can
//   differ.  So each pop takes the bare tag of Nondet, and in the net of a
//   program the ring is a merge agent.  The multiset of the items does not
//   depend on the schedule.
//   A batch receive (try_pop_batch) takes the items of the same rule, and the
//   batch pop of the deferred tail of the SPSC ring takes the items of each
//   visit.  A visit takes the items that the copy of the head shows, and it
//   reads the head again when they are used up, as a row of single pops does.
//   So the batch is a prefix of the items that a row of single pops would give
//   at the same time, in the same order.  It visits each lane at most one time.
//   A visit in place (try_visit) lends the items of one lane to a body, with no
//   copy.  It takes the items of the same rule: the first lane from the cursor
//   that holds an item, and at most the rest of its quota.  The run ends at the
//   end of the cells of the lane, and the next visit then goes on at their
//   start.  So a row of visits gives the items of a row of single pops, in the
//   same order.
//
// Rest
//   A single pop from a lane block of one lane rests before it reads the head of its lane
//   again in a stream or in a burst (the rest of a stream of fixy/concurrent/SpscRing.h).
//   The consumer of one lane has no other work in that time, and without the rest it takes
//   the line of the head from the producer for each line of cells.  In a block of more lanes
//   the walk takes the items of the next lane in that time, so it does not rest.  A batch and
//   a visit take all the items that one read of the head shows, so they do not rest either.
//   The code of the rest gives an empty pop one test of a word for each lane.  A ring with a
//   fixed count of lanes does not hold it: its producer pushes through a lease and is the
//   slower side, so a rest gains little there.
//
// Lines of a full lane
//   A single pop from a lane block asks for the lines of later pops when its lane is deep (the
//   lines ahead of fixy/concurrent/SpscRing.h).  The producers of a lane block push with no
//   lease and share one consumer, so they often fill their lanes, and the cells of the next pops
//   then lie in their caches.  A ring with a fixed count of lanes leaves these lines to the
//   prefetcher of the core.
//
// Room
//   The consumer keeps a DeferredPosition beside each lane (the positions of
//   fixy/concurrent/SpscRing.h).  It stays there when a consumer ends in the
//   middle of a walk, so the next consumer goes on after the pops of the last
//   one.  A pop moves only the position of its lane, and it publishes the tail
//   at each tail_interval pops of the lane and when the cursor leaves the lane.
//   So only the lane of the cursor can hold deferred pops, and an answer with no
//   item comes after the publish of each tail.  A door that parks producers
//   takes try_pop_freeing, which calls its callable with the index of each lane
//   after it published the tail of that lane.
//   A batch publishes the tail of a lane one time, at the end of its visit of
//   the lane, and it publishes the tail of the lane of the cursor before it
//   returns.  So no batch returns with a cell that its producer cannot see,
//   after a short run and after a full run.  A consumer that takes a batch and
//   then waits for the producer of a full lane thus holds no cell back.
//   During a visit, the producer of the lane sees no free cell for at most
//   Quota items.  In the bench of the merge consumer, a tail for each 256 items
//   in place of 64 costs a push of 16 items up to 10 ns at p50 and 20 ns at p99
//   (the rows push of bench/bench_merge_consumer.cpp).
//   A visit in place publishes the tail of its lane after its body returned, so
//   it returns with no cell that the producer cannot see.  A visit lends at most
//   the visit_bound of the SPSC ring of the lane.  So the producer of that lane
//   can meet a full lane for the time of one body over that count of items.
//   The producers of the other lanes see each cell that the consumer freed.
//
// Writers
//   Each part of the ring has its writer in a type, so two threads can write
//   the ring at the same time, and the ring states synchronized{}
//   (foundation/Transfer.h).  No door keeps a borrow that a caller gives it,
//   so the ring states synchronized_by_proof{} too (foundation/core/
//   TypeParts.h).  The holder of a lease writes the producer side of the SPSC
//   ring of its lane, and the set holds the lane for that lease alone.  The lease
//   holds the position of the producer, which the claim opens from the published
//   indexes of the lane.  The consumer writes the consumer side of each SPSC
//   ring, its position beside each lane and the state of the cursor.  Each pop
//   takes the ConsumerProof, which only Owner mints for its one consumer.
//
// End of a stream
//   The ring tells no end of a stream: a lane serves many producers.  The
//   owner tells the end, such as the roster of the producers of
//   fixy/concurrent/ChannelEnd.h, and it walks the lanes one more time after
//   it read the end.
//
// Costs
//   A push is the push of one SPSC ring.  A pop is the deferred pop of one
//   SPSC ring.  A visit of a batch is one deferred batch pop of one SPSC ring
//   for each read of its head, with one publish of its tail.  So a run of Quota
//   items stores one tail for each visit, and a shorter run stores one tail for
//   each run.  A run of Quota items is thus the fast size: with 7 full lanes in
//   one L3 group, a run of 256 items gave 2074 to 2172 million items in one
//   second, and a run of 64 items gave 1636 to 1702 (the rows tails of
//   bench/bench_merge_consumer.cpp).  A change of lane publishes one tail.  A
//   walk that finds no item reads the head of each lane, so it is linear in the
//   lanes.  A claim and a release are one read-modify-write each on the line of
//   the set.

#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/SpscRing.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/AtomicBitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/WaitBudget.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

// The claims the carriers in this header make that no lattice grades.
// foundation/diag/RowHash.h folds each identity, so every carrier here
// takes a cache slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct merge_ring;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The count of the cells of one lane.  It is an enum, so a count of cells, a
// count of lanes and a quota cannot swap in a list of template arguments.
enum class LaneCells : std::size_t {
};

// The count of the items that the consumer takes from one lane in one visit
// (the order of a receive).
enum class LaneQuota : std::size_t {
};

// The count of the lanes of a ring whose constructor takes the count (the lane
// block).
inline constexpr LaneCount lanes_of_the_mint{0};

// A lane of such a ring, and the count that its constructor takes.  A count of a
// smaller range converts to it with no test.
using MintedLane = ::foundation::core::Id<struct MintedLaneTag, std::uint32_t>;
using MintedLaneCount = ::foundation::core::Ranged<1, 0xFFFFFFFF>;

namespace detail {

// The run of the lanes of a merge ring, the cursor of the consumer and the record of the
// lanes with a producer: the lanes inside the ring with a set of the claimed ones, or one
// block of the heap with the count of the opened ones (the lane block).
template <class Lane, LaneCount Lanes>
struct MergeLaneRun {
    using run_type = ::foundation::core::FixedArray<Lane, static_cast<std::size_t>(Lanes)>;
    using cursor_type = LaneIndex<Lanes>;
    using claims_type = ::foundation::core::AtomicBitSet<static_cast<std::size_t>(Lanes), cursor_type>;
};
// The cursor of a lane block: the position of a lane, always below the count of the lanes.
// It holds no pointer, so the compiler derives its transfer facts.
class LaneBlockCursor final {
    std::uint32_t at_ = 0;
    std::uint32_t count_;

public:
    explicit constexpr LaneBlockCursor(MintedLaneCount count) noexcept : count_{count.raw()} {}

    [[nodiscard]] constexpr std::uint32_t position() const noexcept { return at_; }
    [[nodiscard]] constexpr std::uint32_t count() const noexcept { return count_; }
    constexpr void step() noexcept {
        ++at_;
        if (at_ == count_) at_ = 0;
    }
    constexpr void rewind() noexcept { at_ = 0; }
};
// The lanes of a lane block that have a writer: the first of them.
struct OpenedLanes final {
    std::uint32_t count = 0;
    std::uint32_t pad = 0;
};
template <class Lane>
struct MergeLaneRun<Lane, lanes_of_the_mint> {
    using run_type = ::foundation::core::HeapArray<Lane, ::foundation::core::WithHolder>;
    using cursor_type = LaneBlockCursor;
    using claims_type = OpenedLanes;
};

// One lane of a merge ring: its SPSC ring.  The class is outside the ring, so
// the array of the ring reads the default constructor of a complete class
// (foundation/core/Array.h).
template <RingValue T, std::size_t Capacity, class RingOwner>
struct MergeLaneOf {
    using ring_type = SpscRing<T, Capacity, RingOwner>;
    using position_type = typename ring_type::DeferredPosition;
    ring_type ring{};
    // The position of the consumer in this lane.  The consumer walks the lanes,
    // so its positions stay beside them, on lines that only it touches.
    alignas(64) position_type consumer{};
    // The position of the consumer at the start of its visit of this lane.  The visit took the
    // items from there to its next one, so a pop writes no count of the visit (the deferred tail
    // of fixy/concurrent/SpscRing.h).
    std::uint64_t visit_start = 0;
    // The bytes after them to the end of their line, so a lane holds no padding
    // byte.
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(position_type) - sizeof(std::uint64_t)> const pad{};
};

}  // namespace detail

// The merge ring (the definition below).  MergeRingFrameKeyDoor and
// MergeRingRefDoor name it as a friend, so this declaration stands before the
// doors.
template <RingValue T, LaneCells Cells, LaneCount Lanes, class Owner, LaneQuota Quota>
class MergeRing;

// The brand of the Ref of the ring that each lease of a ring of the type Ring
// holds (the lanes), and of the Ref of a lane that its writer holds (the lane
// block).
template <class Ring>
struct LeaseBrand final {};

}  // namespace fixy::concurrent

namespace foundation::core {

// The door of a merge ring to the door of a Ref (the lanes).  Its one member is
// private, and MergeRing of fixy/concurrent/MergeRing.h is its one friend.  The
// invariant: the ring lends itself only to the leases that its claims make,
// and the end of the ring ends the process while a lease holds a lane, so no
// Ref of the ring outlives it.  The ring lends a lane only to the one writer of
// the lane, whose owner ends it before the ring (the lane block).  A home owner
// row of utils/rule-table.txt keeps this definition in this header.
class MergeRingRefDoor final : ::foundation::NoObject<MergeRingRefDoor> {
    template <::fixy::concurrent::RingValue T, ::fixy::concurrent::LaneCells Cells, ::fixy::concurrent::LaneCount Lanes,
              class Owner, ::fixy::concurrent::LaneQuota Quota>
    friend class ::fixy::concurrent::MergeRing;

    // The ring, as a Ref of the brand of its leases.
    template <::foundation::brand::IsBrand Brand, RefTarget T>
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Ref<T, Brand> lend_(T& object) noexcept {
        return detail::RefDoor::lend<Brand>(object);
    }
};

// The door of a merge ring to the key of the frame doors (the doors of the
// owners above foundation/core/Frame.h).  Its one member is private, and
// MergeRing of fixy/concurrent/MergeRing.h is its one friend.  The invariant:
// the one consumer of the ring reaches each lane of the run of the FixedArray
// of its lanes, and the holder of a lease reaches only the lane of its lease.
// A producer writes only the producer side of the SPSC ring of its lane.  A
// home owner row of utils/rule-table.txt keeps this definition in this header.
class MergeRingFrameKeyDoor final : ::foundation::NoObject<MergeRingFrameKeyDoor> {
    template <::fixy::concurrent::RingValue T, ::fixy::concurrent::LaneCells Cells, ::fixy::concurrent::LaneCount Lanes,
              class Owner, ::fixy::concurrent::LaneQuota Quota>
    friend class ::fixy::concurrent::MergeRing;

    // The key of the frame doors, for the run of the lanes of a ring.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

}  // namespace foundation::core

namespace fixy::concurrent {

// A drop of the drain of a merge ring: an empty class that takes each item
// and does not throw.  The order of the drain reads the claims of the lanes,
// so the drop holds no state.
template <class Drop, class T>
concept MergeDrainDrop = std::is_empty_v<std::remove_cvref_t<Drop>> && ::foundation::linear::LentNothrowCall<Drop&, T>;

// A callable that the consumer gives for the lanes whose tail it publishes
// (the room): it takes the index of the lane and does not throw.  One receive
// can call it for each lane, so it passes the gates of a body that a door calls
// many times (RepeatGates of foundation/core/DoorGates.h), and the ring calls it
// as repeat_body_t of that header.  The ring keeps the index as a local, and the
// callable stores no borrow of it outside the call or for its next call.
template <class Freed, class Index>
concept MergeFreedCall =
    ::foundation::linear::LentNothrowCall<Freed&, Index> && ::foundation::core::RepeatGates<Freed, Index>;

template <RingValue T, LaneCells Cells, LaneCount Lanes, class Owner, LaneQuota Quota = LaneQuota{256}>
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::synchronized_by_proof{}]] MergeRing
    : public ::foundation::Pinned<MergeRing<T, Cells, Lanes, Owner, Quota>> {
public:
    static constexpr std::size_t lane_count = static_cast<std::size_t>(Lanes);
    static constexpr std::size_t lane_capacity = static_cast<std::size_t>(Cells);
    static constexpr std::size_t quota = static_cast<std::size_t>(Quota);
    // True for a ring whose constructor takes the count of its lanes (the lane block).
    static constexpr bool has_lane_block = Lanes == lanes_of_the_mint;

    static_assert(quota > 0, "fixy::concurrent::MergeRing: a visit of a lane takes at least one item.");
    static_assert(has_lane_block || lane_capacity <= ~std::size_t{0} / (has_lane_block ? 1 : lane_count),
                  "fixy::concurrent::MergeRing: the lanes hold more items than a size_t counts.");

private:
    using lane_type = detail::MergeLaneOf<T, lane_capacity, MergeRing>;
    using lane_run = detail::MergeLaneRun<lane_type, Lanes>;

public:
    using value_type = T;
    // The type names no member of the lane run, because the gate of a callable reads it.
    using lane_index = std::conditional_t<has_lane_block, MintedLane, LaneIndex<has_lane_block ? LaneCount{1} : Lanes>>;
    using owner_type = Owner;
    // The items that the ring always has room for.  A ring with a lane block has at
    // least one lane.
    static constexpr std::size_t channel_capacity = lane_capacity * (has_lane_block ? 1 : lane_count);
    using row_discipline = ::fixy::row_discipline::merge_ring;
    using row_payload = T;

    // The deferred pops of a lane between two publishes of its tail (the
    // room): a quarter of the lane, and at most 64 cells, as in a ring of
    // lanes of fixy/concurrent/LaneRing.h.
    static constexpr std::size_t tail_interval = lane_capacity / 4 == 0 ? 1
                                               : lane_capacity / 4 > 64 ? 64
                                                                        : lane_capacity / 4;
    // The most items that one visit in place lends (the room).
    static constexpr std::size_t visit_bound = SpscRing<T, lane_capacity, Owner>::visit_bound;

    // The items that one producer always gets into the ring: its lane without the pops that the
    // consumer defers.  It is the same for each count of lanes, so a ring whose constructor takes the
    // count states it too.
    static constexpr std::size_t sure_room = lane_capacity - (tail_interval - 1);

    // The facts of a ring of so many lanes as a part that holds items (foundation/alloc/
    // PlaceFacts.h).  A push of a full lane leaves its item with the producer.  The consumer holds
    // back the pops of a lane before the publish of its tail, and the items that a batch receive
    // lends to its body.  The items of one lane end in their order.  A producer has one lane, so it
    // misses the cells of the others.
    using place_size = LaneCount;
    [[nodiscard]] static constexpr ::foundation::alloc::PlaceFacts place_facts_of(LaneCount lanes) noexcept {
        using ::foundation::alloc::SideCount;
        std::size_t const places = ::foundation::core::strict_mul(lane_capacity, static_cast<std::size_t>(lanes));
        std::size_t const held = tail_interval - 1 + visit_bound;
        return ::foundation::alloc::PlaceFacts{
            .places = ::foundation::core::ElementCount{places},
            .starters = lanes == LaneCount{1} ? SideCount::one : SideCount::many,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
            .held_by_ender = ::foundation::core::ElementCount{::foundation::core::min(held, channel_capacity)},
            .missed_by_starter = ::foundation::core::ElementCount{places - sure_room},
        };
    }
    // A ring whose constructor takes the count of its lanes states no facts of its type alone.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept
        requires(!has_lane_block)
    {
        return place_facts_of(Lanes);
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    // The lease of one lane of one ring (the lanes).  It names the ring and
    // the lane, so its pushes reach only that lane of that ring.  Only a claim
    // of the ring makes one.  It moves with its holder and does not copy.  A
    // move empties the source, and a push of an empty lease ends the process.
    // release() gives the lane back, and the end of a lease that still holds
    // its lane gives it back too, so no lane stays claimed with no lease.
    // The lease guards its claim as the share of a pool of foundation/
    // permissions guards a lend: its end is the release.  So the lease is not
    // linear, and a holder that ends at the end of its scope, such as the
    // producer handle of a merge channel, stays not linear.
    class [[nodiscard]][[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
        LaneLease final {
        // The ring, with the brand of the leases of its type (LeaseBrand).
        using ring_ref = ::foundation::core::Ref<MergeRing, LeaseBrand<MergeRing>>;

        // No code binds a lease to a second ring, so the member is const.
        ring_ref const ring_;
        ::foundation::core::Option<lane_index> lane_{};
        // The position of the producer in its lane (the positions of
        // fixy/concurrent/SpscRing.h).
        typename lane_type::ring_type::ProducerPosition position_;

        // The seal refuses each byte route, such as std::bit_cast, so no bytes
        // become a lease.
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        LaneLease(ring_ref ring, lane_index lane) noexcept
            : ring_{ring},
              lane_{::foundation::core::Option<lane_index>::some(lane)},
              position_{ring->lane_of_(lane).ring.open_producer(prove_lane_producer_())} {}
        friend class MergeRing;

        // The lane of a lease that holds one.  A lease that a move emptied ends
        // the process here.
        [[nodiscard]] lane_index held_lane_() const noexcept {
            return ::foundation::core::Option<lane_index>{lane_}.expect("a lease that a move emptied holds no lane");
        }

    public:
        LaneLease(LaneLease const&) = delete("a lane has one producer, and a copy of its lease is a second");
        LaneLease& operator=(LaneLease const&) = delete("a lane has one producer, and a copy of its lease is a second");
        LaneLease(LaneLease&& other) noexcept
            : ring_{other.ring_},
              lane_{other.lane_},
              position_{static_cast<typename lane_type::ring_type::ProducerPosition&&>(other.position_)} {
            other.lane_ = ::foundation::core::none;
        }
        LaneLease& operator=(LaneLease&&) = delete("a lease names one lane of one ring for its life");
        ~LaneLease() {
            for (lane_index const lane : lane_)
                ring_->release_lane_(lane);
        }

        // The push of the holder of the lane.  It gives false when the lane is
        // full.  The lease names the one producer of its lane, so the SPSC
        // ring of the lane takes the proven push.
        [[nodiscard]] CRUCIBLE_HOT bool try_push(T const& item) noexcept {
            return ring_->lane_of_(held_lane_()).ring.try_push_proven(prove_lane_producer_(), position_, item);
        }

        // Pushes the first items of rest that the free cells of the lane hold,
        // and drops them from rest.  It gives the count of the pushed items,
        // and 0 when the lane is full.  rest then holds only the items that
        // the lane did not take, so a push of rest again sends no item two
        // times, and a batch of more items than the lane holds goes in over
        // some pushes.  rest is a variable of the caller, so a temporary View,
        // whose rest no caller could read, does not compile.  Complexity:
        // linear in the pushed items.
        [[nodiscard, gnu::hot]] std::size_t try_push_batch(::foundation::core::View<T const>& rest) noexcept {
            std::size_t const count =
                ring_->lane_of_(held_lane_()).ring.try_push_batch_proven(prove_lane_producer_(), position_, rest);
            rest = rest.suffix_after(count);
            return count;
        }

        // The lane of the lease.
        [[nodiscard]] lane_index lane() const noexcept { return held_lane_(); }

        // Gives the lane back to the set of the ring, and ends the lease (the
        // lanes).
        void release() && noexcept {
            for (lane_index const lane : lane_)
                ring_->release_lane_(lane);
            lane_ = ::foundation::core::none;
        }
    };

    // The producer side of one lane of a lane block (the lane block).  Only
    // open_next_lane makes one, so a lane has one writer for the life of the ring.
    // It states sendable{}, because it binds its lane by a reference.  It writes only
    // the producer side of that lane, and the consumer writes only the other side
    // (the writers).  The class is a template that names the owner of the ring, so a
    // closure can hold it: the check of a member of foundation/core/TypeParts.h
    // refuses a nested class with a scope brand that is no template.
    template <class Named>
    class [[nodiscard]][[= ::foundation::linear::authority{}]][[= ::foundation::transfer::sendable{}]]
                       [[= ::foundation::transfer::not_shareable{}]] LaneWriter final {
        // The lane, and the position of its producer, which a move and the end give away.  The lane
        // stands in a Ref.  The borrow checks read a bare reference in an end as a lane that the end
        // owns, so an end that left a list would count as a borrow of the list.  The Ref holds a
        // byte_seal, which refuses each byte route to the writer too.  A second one takes 8 bytes,
        // because two empty members of one type have two addresses.
        ::foundation::core::Ref<lane_type, LeaseBrand<MergeRing>> const lane_;
        typename lane_type::ring_type::ProducerPosition position_;

        explicit LaneWriter(lane_type& lane) noexcept
            : lane_{::foundation::core::MergeRingRefDoor::lend_<LeaseBrand<MergeRing>>(lane)},
              position_{lane.ring.open_producer(prove_lane_producer_())} {}
        friend class MergeRing;

        // Ends the process for an emptied writer (the lane block).
        [[gnu::always_inline]] void expect_position_() const noexcept {
            if (position_.is_given_away()) [[unlikely]] {
                emptied_writer_abort_();
            }
        }
        [[noreturn]] CRUCIBLE_COLD static void emptied_writer_abort_() noexcept {
            ::foundation::core::fatal("a push went through a lane writer that a move or its end emptied");
        }

    public:
        LaneWriter(LaneWriter const&) = delete("a lane has one producer, and a copy of its writer is a second");
        LaneWriter& operator=(LaneWriter const&) = delete("a lane has one producer, and a copy of its writer is a "
                                                          "second");
        LaneWriter(LaneWriter&& other) noexcept
            : lane_{other.lane_}, position_{other.position_.hand_over(prove_lane_producer_())} {}
        LaneWriter& operator=(LaneWriter&&) = delete("a writer names one lane for its life");
        ~LaneWriter() = default;

        // The push and the batch push of a LaneLease, into the lane of the writer.
        [[nodiscard]] CRUCIBLE_HOT bool try_push(T const& item) noexcept {
            expect_position_();
            return lane_->ring.try_push_proven(prove_lane_producer_(), position_, item);
        }
        [[nodiscard, gnu::hot]] std::size_t try_push_batch(::foundation::core::View<T const>& rest) noexcept {
            expect_position_();
            std::size_t const count = lane_->ring.try_push_batch_proven(prove_lane_producer_(), position_, rest);
            rest = rest.suffix_after(count);
            return count;
        }

        // Ends the writer.  Each push published its item, so nothing is left to
        // publish.
        void end() && noexcept { static_cast<void>(position_.hand_over(prove_lane_producer_())); }
    };
    using lane_writer = LaneWriter<Owner>;

    // The proof of the one consumer (the writers).  Only Owner mints one, for
    // the call of its consumer, and it does not copy or move.
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] ConsumerProof final {
        // The seal refuses each byte route, such as std::bit_cast, so no bytes
        // become a proof.
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        constexpr ConsumerProof() noexcept {}
        friend Owner;

    public:
        ConsumerProof(ConsumerProof const&) = delete("a proof of the consumer lives for the call of its owner");
        ConsumerProof(ConsumerProof&&) = delete("a proof of the consumer lives for the call of its owner");
        ConsumerProof&
        operator=(ConsumerProof const&) = delete("a proof of the consumer lives for the call of its owner");
        ConsumerProof& operator=(ConsumerProof&&) = delete("a proof of the consumer lives for the call of its owner");
        ~ConsumerProof() = default;
    };
    using consumer_proof = ConsumerProof;

    // Each lane is free and empty, and the cursor is at lane 0.
    MergeRing() noexcept
        requires(!has_lane_block)
    = default;

    // A ring of lanes empty lanes in one block (the lane block).  The type of the
    // count proves one lane or more.  Complexity: one allocation, and linear in the
    // cells.
    MergeRing(::foundation::effects::Alloc alloc, MintedLaneCount lanes) noexcept
        requires has_lane_block
        : lanes_{::foundation::core::mint_heap_array_with<lane_type>(
              alloc,
              ::foundation::core::HeapCount<lane_type>::expect_fits(static_cast<std::size_t>(lanes.raw()),
                                                                    "the lanes of a merge ring fit no block"),
              // The consumer of a block of one lane reads one ring alone (the rest).
              [reads = lanes.raw() == 1 ? ConsumerReads::one_ring
                                        : ConsumerReads::some_rings](std::size_t /*lane*/) noexcept {
                  return lane_type{.consumer{typename lane_type::position_type{reads}}};
              })},
          cursor_{lanes} {}

    // A lease names its ring, so no lease outlives the ring.  The end of a ring
    // that holds a claimed lane ends the process in each build, because the
    // lease of that lane would reach a ring that no longer exists.
    ~MergeRing()
        requires(!has_lane_block)
    {
        CRUCIBLE_FATAL_INVARIANT(claimed_.snapshot().is_empty());
    }
    ~MergeRing() = default;

    // The writer of the first lane of a lane block that has none.  Only the owner makes
    // the proof, and it opens the lanes before the ring has a consumer.  The ring
    // counts the opened lanes, so no lane gets a second writer.  A call with no lane
    // left ends the process.
    [[nodiscard]] lane_writer open_next_lane(ConsumerProof const& proof) noexcept
        requires has_lane_block
    {
        std::uint32_t const lane = claimed_.count;
        ++claimed_.count;
        return open_lane(proof, lane_index{lane});
    }

    // The writer of one lane of a lane block, for an owner that knows which lanes have none, such
    // as one that gives a lane to a second producer after the first one ended.  The end of the
    // writer before it comes before this call.  So the new writer opens its position from the last
    // head that the old one published, and the items that the old one left stay ahead.  A lane past
    // the count ends the process.  This door does not change the count of open_next_lane.
    [[nodiscard]] lane_writer open_lane(ConsumerProof const& /*proof*/, lane_index lane) noexcept
        requires has_lane_block
    {
        return lane_writer{*frame_run_(::foundation::core::MergeRingFrameKeyDoor::key_(), lanes_)
                                .get(lane.raw())
                                .expect("each lane of the merge ring has its writer")};
    }

    // Claims the first free lane, and gives its lease, or no value when each
    // lane is claimed (the bound).  A claim door (the doors of a synchronized
    // class of foundation/Transfer.h): one compare-and-swap of the set makes
    // the lease, and the claim writes nothing after it.  Which lane a claim
    // takes depends on the schedule, so the door takes the tag of Nondet.
    // Complexity: one read-modify-write of the set, and a scan of its words.
    [[nodiscard]] ::foundation::core::Option<LaneLease> claim_lane(::foundation::effects::cap::Nondet) noexcept
        requires(!has_lane_block)
    {
        for (lane_index const lane : claimed_.claim_first_absent()) {
            return ::foundation::core::Option<LaneLease>::some(
                LaneLease{::foundation::core::MergeRingRefDoor::lend_<LeaseBrand<MergeRing>>(*this), lane});
        }
        return ::foundation::core::none;
    }

    // The next item of the merged stream (the order of a receive), or no value
    // when a walk of each lane finds no item.  The proof names the one
    // consumer.
    [[nodiscard, gnu::hot]] ::foundation::core::Option<T> try_pop(ConsumerProof const& proof,
                                                                  ::foundation::effects::cap::Nondet nondet) noexcept {
        return try_pop_freeing(proof, nondet, NoFreedCall{});
    }

    // As try_pop, and it calls freed with the index of each lane after it
    // published the tail of that lane (the room).  A door of a channel that
    // parks its producers wakes the producer of the lane there.  The receive
    // borrows the callable (MergeFreedCall).
    template <class Freed>
        requires MergeFreedCall<Freed, lane_index>
    [[nodiscard, gnu::hot]] ::foundation::core::Option<T>
    try_pop_freeing(ConsumerProof const& /*proof*/, ::foundation::effects::cap::Nondet, Freed&& freed) noexcept {
        // A ring has at least one lane, so the first visit needs no test of the count.
        std::size_t visits = 0;
        do {
            lane_type& lane = cursor_lane_();
            ::foundation::core::Option<T> item = pop_cursor_lane_(lane);
            if (item.is_some()) [[likely]] {
                call_if_published_(lane, freed);
                if (count_taken_(lane) >= quota) [[unlikely]]
                    leave_cursor_lane_(lane, freed);
                return item;
            }
            leave_cursor_lane_(lane, freed);
        } while (++visits < count_lanes_());
        return ::foundation::core::none;
    }

    // The pauses that the next try_pop makes before it reads the head of its lane (the rest).
    [[nodiscard]] ::foundation::os::SpinPauses count_rest_pauses(ConsumerProof const& /*proof*/) noexcept {
        lane_type const& lane = cursor_lane_();
        return lane.ring.count_rest_pauses_proven(prove_lane_consumer_(), lane.consumer);
    }

    // Whether the next try_pop gives an item.  It walks the lanes as try_pop does and takes no
    // item.  After a true answer the cursor stands at the lane of that item, and after a false
    // one no lane holds a deferred pop.  Complexity: linear in the lanes.
    [[nodiscard]] bool find_item(ConsumerProof const& /*proof*/, ::foundation::effects::cap::Nondet) noexcept {
        NoFreedCall no_call{};
        std::size_t visits = 0;
        do {
            lane_type& lane = cursor_lane_();
            if (lane.ring.has_item_proven(prove_lane_consumer_(), lane.consumer)) return true;
            leave_cursor_lane_(lane, no_call);
        } while (++visits < count_lanes_());
        return false;
    }

    // The greedy batch of the merged stream, into the front of the run of a
    // frame (the order of a receive).  It gives the count of the items that it
    // wrote.  The items are a prefix of the items that a row of try_pop calls
    // would give at the same time, in the same order.  The batch visits each
    // lane at most one time, so it can stop before the run is full.  The door
    // takes the ViewMut of the frame by value, as fill does, so the receive is
    // the one writer of the run.  The proof names the one consumer.  A call
    // deduces the brand and the extent from its run.  The default of the
    // extent serves the probe of the doors of a synchronized class
    // (foundation/Transfer.h), which gives the first parameter alone.
    // Complexity: linear in the items and in the lanes.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent = ::foundation::core::dynamic_extent>
    [[nodiscard, gnu::hot]] std::size_t try_pop_batch(ConsumerProof const& proof,
                                                      ::foundation::effects::cap::Nondet nondet,
                                                      ::foundation::core::ViewMut<T, Brand, Extent> out) noexcept {
        return try_pop_batch_freeing(proof, nondet, static_cast<::foundation::core::ViewMut<T, Brand, Extent>&&>(out),
                                     NoFreedCall{});
    }

    // As try_pop_batch, and it calls freed with the index of each lane after it
    // published the tail of that lane (the room), at most one time for each
    // visit.  A visit takes at most the rest of the quota of the lane of the
    // cursor through the deferred batch pop of the SPSC ring of the lane, and
    // it ends when the lane gives no item, when the quota is used or when the
    // run is full.  Each visit ends with a publish of the tail, so the batch
    // leaves no deferred pop.  The cursor moves to the next lane after a visit
    // that found the lane empty or that used the quota.  When the run is full
    // first, the cursor stays on its lane, and the next receive continues
    // there.  The callable has the limits of the callable of try_pop_freeing.
    // The defaults of the brand and of the extent serve the probe, as in
    // try_pop_batch.
    template <class Freed, ::foundation::brand::IsBrand Brand = ::foundation::brand::DefaultBrand,
              std::size_t Extent = ::foundation::core::dynamic_extent>
        requires MergeFreedCall<Freed, lane_index>
    [[nodiscard, gnu::hot]] std::size_t
    try_pop_batch_freeing(ConsumerProof const& /*proof*/, ::foundation::effects::cap::Nondet,
                          ::foundation::core::ViewMut<T, Brand, Extent> out, Freed&& freed) noexcept {
        using run_type = ::foundation::core::ViewMut<T, Brand>;
        run_type rest{static_cast<::foundation::core::ViewMut<T, Brand, Extent>&&>(out)};
        std::size_t written = 0;
        for (std::size_t visit = 0; visit < count_lanes_() && rest.size() != 0; ++visit) {
            lane_type& lane = cursor_lane_();
            bool is_visit_over = false;
            while (!is_visit_over && rest.size() != 0) {
                std::size_t const left_of_quota = quota - count_taken_(lane);
                std::size_t const room = left_of_quota < rest.size() ? left_of_quota : rest.size();
                // The lane writes a prefix of at most room cells of the rest, and
                // the rest then starts after the cells that the lane wrote.
                std::size_t count = 0;
                run_type back = ::foundation::core::reborrow(
                    static_cast<run_type&&>(rest), [&lane, room, &count](run_type lent) noexcept {
                        count = lane.ring.try_pop_batch_deferred_proven(
                            prove_lane_consumer_(), lane.consumer,
                            ::foundation::core::take_prefix_up_to(static_cast<run_type&&>(lent), room));
                    });
                std::size_t const left = back.size() - count;
                rest = ::foundation::core::take_window(static_cast<run_type&&>(back), count, left)
                           .expect("a lane writes at most the room of its visit");
                written += count;
                is_visit_over = count == 0 || count_taken_(lane) >= quota;
            }
            if (is_visit_over) {
                leave_cursor_lane_(lane, freed);
            } else {
                publish_cursor_lane_(lane, freed);
            }
        }
        return written;
    }

    // Lends the next items of the merged stream to body in their cells, and
    // gives their count (the order of a receive and the room).  The items are
    // of one lane, at most the rest of the quota of its visit.  The count is
    // zero, with no call of the body, when a walk of each lane finds no item.
    // The body has the limits of the body of a visit of the SPSC ring, and it
    // reaches no writer of the ring.  The proof names the one consumer.
    // Complexity: the cost of body, and linear in the lanes.
    template <class Body>
        requires detail::SpscRunBody<Body, T, MergeRing>
    [[nodiscard, gnu::hot]] std::size_t try_visit(ConsumerProof const& proof, ::foundation::effects::cap::Nondet nondet,
                                                  Body&& body) noexcept {
        return try_visit_freeing(proof, nondet, static_cast<Body&&>(body), NoFreedCall{});
    }

    // As try_visit, and it calls freed with the index of each lane after it
    // published the tail of that lane (the room): after the body returned, and
    // for a lane that held deferred pops when the cursor left it.  The callable
    // has the limits of the callable of try_pop_freeing.  A call deduces the two
    // types.  The default of the callable serves the probe, as in try_pop_batch.
    template <class Body, class Freed = Body>
        requires detail::SpscRunBody<Body, T, MergeRing> && MergeFreedCall<Freed, lane_index>
    [[nodiscard, gnu::hot]] std::size_t try_visit_freeing(ConsumerProof const& /*proof*/,
                                                          ::foundation::effects::cap::Nondet, Body&& body,
                                                          Freed&& freed) noexcept {
        // The door check of a synchronized class builds this door for a probe
        // body and for each value (foundation/Transfer.h).  So a value that no
        // ring lends stops the build here, for each body but the probe.
        constexpr bool is_lent = ::foundation::core::RingLendValue<T>;
        static_assert(
            is_lent || std::is_same_v<std::remove_cvref_t<Body>, ::foundation::transfer::detail::door_probe_body>,
            "fixy::concurrent::MergeRing::try_visit: a body can copy each cell that it reads, and a copy of a "
            "value that holds an address, such as the word of a Box, is a second holder of the address.  "
            "Take such a value with a pop.");
        if constexpr (is_lent) {
            std::size_t visits = 0;
            do {
                lane_type& lane = cursor_lane_();
                std::size_t const count = lane.ring.try_visit_deferred_proven(prove_lane_consumer_(), lane.consumer,
                                                                              quota - count_taken_(lane), body);
                if (count != 0) [[likely]] {
                    if (count_taken_(lane) >= quota) {
                        leave_cursor_lane_(lane, freed);
                    } else {
                        publish_cursor_lane_(lane, freed);
                    }
                    return count;
                }
                leave_cursor_lane_(lane, freed);
            } while (++visits < count_lanes_());
        }
        return 0;
    }

    // Gives each item that the lanes hold to drop, lane by lane in the order
    // of the lane indexes, and the items of each lane in the order of their
    // pushes.  The order reads the claims of the lanes, so the drop holds no
    // state (MergeDrainDrop).  Each lane publishes its tail, so the drain ends
    // with no deferred pop, and the cursor is at lane 0 again.  The proof names
    // the one consumer, and the caller holds the ring alone: no push runs at
    // the same time.  Complexity: linear in the items and in the lanes.
    template <typename Drop>
        requires MergeDrainDrop<Drop, T> && ::foundation::linear::HoldsNoLinearValue<Drop>
              && ::foundation::core::LentArmStoresNoBorrow<Drop, T>
    void drain(ConsumerProof const& /*proof*/, Drop&& drop) noexcept {
        for (lane_type& held : frame_run_(::foundation::core::MergeRingFrameKeyDoor::key_(), lanes_)) {
            bool is_popped = true;
            while (is_popped) {
                is_popped =
                    held.ring.template try_pop_deferred_proven<tail_interval>(prove_lane_consumer_(), held.consumer)
                        .match(
                            [&drop](T item) noexcept {
                                ::foundation::linear::call_lent(drop, static_cast<T&&>(item));
                                return true;
                            },
                            [] noexcept { return false; });
            }
            held.ring.publish_tail_proven(prove_lane_consumer_(), held.consumer);
            start_next_visit_(held);
        }
        if constexpr (has_lane_block) {
            cursor_.rewind();
        } else {
            cursor_ = ::foundation::core::index<0>();
        }
    }

    // Snapshots.  Each one reads the indexes or the set that the producers
    // write, and the schedule decides when the producers write them, so each
    // one takes the bare tag of Nondet.  Each one counts the deferred pops of
    // the lane of the cursor as items (the room).  Complexity: linear in the
    // lanes.
    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        for (lane_type const& lane : lanes_) {
            if (!lane.ring.empty_approx(nondet)) return false;
        }
        return true;
    }

    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        std::size_t count = 0;
        for (lane_type const& lane : lanes_) {
            count += lane.ring.size_approx(nondet);
        }
        return count;
    }

    // The count of the lanes of a lane block, which the constructor fixes.
    [[nodiscard]] std::size_t count_minted_lanes() const noexcept
        requires has_lane_block
    {
        return lanes_.size();
    }

    // The count of the claimed lanes.
    [[nodiscard]] std::size_t claimed_lanes_approx(::foundation::effects::cap::Nondet) const noexcept
        requires(!has_lane_block)
    {
        return claimed_.snapshot().size();
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return channel_capacity; }

private:
    // The callable of a receive that wakes no producer.
    struct NoFreedCall final {
        constexpr void operator()(lane_index /*lane*/) const noexcept {}
    };

    // A lane of the ring.  The one consumer calls it for each lane, and the
    // holder of a lease for the lane of its lease.  The producers write only
    // the producer side of the SPSC ring of their lanes.  The ring reaches its
    // own lane through the keyed run of a frame, because a FixedArray gives no
    // other reference that writes an element.  The read of the run writes no
    // state of the array, so two threads can call it at the same time.
    [[nodiscard, gnu::always_inline]] lane_type& lane_of_(lane_index lane) noexcept {
        return frame_run_(::foundation::core::MergeRingFrameKeyDoor::key_(), lanes_).at(lane);
    }

    // The count of the lanes, the lane of the cursor, and the index of that lane.  Only
    // these helpers and the step of leave_cursor_lane_ tell the two lane runs apart.
    [[nodiscard, gnu::always_inline]] std::size_t count_lanes_() const noexcept {
        if constexpr (has_lane_block) {
            return cursor_.count();
        } else {
            return lane_count;
        }
    }
    [[nodiscard, gnu::always_inline]] lane_type& cursor_lane_() noexcept {
        if constexpr (has_lane_block) {
            // The cursor is below the count of the lanes, so the read has no test.
            return first_of_(::foundation::core::detail::BaseLayerRead{},
                             frame_run_(::foundation::core::MergeRingFrameKeyDoor::key_(), lanes_))[cursor_.position()];
        } else {
            return lane_of_(cursor_);
        }
    }
    [[nodiscard, gnu::always_inline]] lane_index cursor_index_() const noexcept {
        if constexpr (has_lane_block) {
            return lane_index{cursor_.position()};
        } else {
            return cursor_;
        }
    }

    // Gives the lane back to the set with a read-modify-write of acquire and
    // release order (the lanes).  Only the end and the release of a lease call
    // it.
    void release_lane_(lane_index lane) noexcept { claimed_.reset(lane); }

    // The proof of the one producer of the SPSC ring of a lane.  The ring
    // names this ring as its owner, so only this ring makes it, and only a push
    // of a lease calls it (the writers).
    [[nodiscard, gnu::always_inline]] static constexpr typename lane_type::ring_type::producer_proof
    prove_lane_producer_() noexcept {
        return typename lane_type::ring_type::producer_proof{};
    }

    // The proof of the one consumer of the SPSC ring of each lane.  Only this
    // ring makes it, and only a door that takes the proof of the consumer
    // calls it (the writers).
    [[nodiscard, gnu::always_inline]] static constexpr typename lane_type::ring_type::consumer_proof
    prove_lane_consumer_() noexcept {
        return typename lane_type::ring_type::consumer_proof{};
    }

    // Whether a pop of a lane holds the code of a rest: only in a ring with a lane block (the
    // rest).
    static constexpr StreamRest lane_rest = has_lane_block ? StreamRest::of_one_ring : StreamRest::never;
    // Whether a pop of a lane asks for the lines of later pops: also only in a ring with a lane
    // block (the lines of a full lane).
    static constexpr LinesAhead lane_lines = has_lane_block ? LinesAhead::by_request : LinesAhead::by_the_core;

    // The four steps of a visit take the lane of the cursor from their caller, so a visit
    // computes the address of the lane one time.  An empty pop of a consumer that waits is
    // short enough for a second time to show.

    // The deferred pop of the lane of the cursor (the room).
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T> pop_cursor_lane_(lane_type& lane) noexcept {
        return lane.ring.template try_pop_deferred_proven<tail_interval, lane_rest, lane_lines>(prove_lane_consumer_(),
                                                                                                lane.consumer);
    }

    // Calls freed with the lane of the cursor when the deferred pop before the
    // call published its tail (the room).
    template <class Freed>
    [[gnu::always_inline]] void call_if_published_(lane_type const& lane, Freed& freed) noexcept {
        if (!lane.ring.has_deferred_pops_proven(prove_lane_consumer_(), lane.consumer)) {
            ::foundation::linear::call_lent(static_cast<::foundation::core::repeat_body_t<Freed, lane_index>&>(freed),
                                            cursor_index_());
        }
    }

    // The lane of the cursor publishes its tail when it holds deferred pops, and
    // freed then takes the lane (the room).
    template <class Freed>
    [[gnu::always_inline]] void publish_cursor_lane_(lane_type& lane, Freed& freed) noexcept {
        if (lane.ring.has_deferred_pops_proven(prove_lane_consumer_(), lane.consumer)) {
            lane.ring.publish_tail_proven(prove_lane_consumer_(), lane.consumer);
            ::foundation::linear::call_lent(static_cast<::foundation::core::repeat_body_t<Freed, lane_index>&>(freed),
                                            cursor_index_());
        }
    }

    // The cursor leaves its lane: the lane publishes its tail, and the cursor
    // moves to the next lane with no item of the visit taken (the order of a
    // receive).
    template <class Freed>
    void leave_cursor_lane_(lane_type& lane, Freed& freed) noexcept {
        // A visit starts with each pop published, so a visit that took no item has no deferred pop.
        // An empty pop thus makes one test here, and it stores nothing in the lane.
        if (count_taken_(lane) != 0) {
            publish_cursor_lane_(lane, freed);
            start_next_visit_(lane);
        }
        if constexpr (has_lane_block) {
            cursor_.step();
        } else {
            cursor_ = cursor_.next_cyclic();
        }
    }

    // The items that the visit of a lane took so far.  Only a visit takes items of a lane, so the
    // position at the end of one visit is the start of the next one.
    [[nodiscard, gnu::always_inline]] static std::size_t count_taken_(lane_type const& lane) noexcept {
        return lane.ring.next_position_proven(prove_lane_consumer_(), lane.consumer) - lane.visit_start;
    }
    [[gnu::always_inline]] static void start_next_visit_(lane_type& lane) noexcept {
        lane.visit_start = lane.ring.next_position_proven(prove_lane_consumer_(), lane.consumer);
    }

    // The lanes.  Each one holds the lines of its SPSC ring, so no two lanes
    // share a line.  A lease admits each write of the producer side of the
    // SPSC ring of its lane, and the proof of the consumer admits each write
    // of the consumer side (the writers).
    typename lane_run::run_type lanes_{};

    // The claimed lanes (the lanes), on a line of their own, which the claims
    // and the releases write.  A ring with a lane block keeps the count of its opened
    // lanes here.
    alignas(64) typename lane_run::claims_type claimed_{};

    // The consumer is the one reader and the one writer of the cursor.  The
    // proof of the consumer admits each write of it.  It has a line of its own,
    // so a push or a claim never reads it.
    alignas(64) typename lane_run::cursor_type cursor_{::foundation::core::index<0>()};
};

}  // namespace fixy::concurrent
