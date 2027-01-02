#pragma once

// A ring of one producer whose items go to each of its consumers.
//
// A slow consumer stops the producer: a cell takes the next item only after each consumer
// passed it, so no consumer loses an item.  A consumer that ended does not stop it.  When
// each consumer ended, a push that finds no room says so for ever.
//
//   ring.try_push_proven(proof, own, item)          the push of the producer
//   ring.try_push_batch_proven(proof, own, items)   the same for many items, one publish
//   ring.try_visit_proven(proof, own, body)         the items that one consumer did not read
//   ring.try_read_proven(proof, own)                a copy of the next one
//   ring.end_producer_proven(proof, std::move(own))
//   ring.end_consumer_proven(proof, std::move(own))
//
// Counts
//   The producer publishes the count of its items in the cursor, and each consumer the
//   count of the items that it passed on a line of its own.  Each of these words is a
//   StreamCount of fixy/concurrent/StreamCount.h: a count, and whether that side ended.  So a
//   consumer that reads the end reads the count of the last item with it.
//
// Protocol
//     1. A push writes the cell and then stores the cursor with release order.  A visit
//        loads the cursor with acquire order before it reads a cell.
//     2. A visit stores the count of its consumer with release order after its body
//        returned.  The producer loads that count with acquire order before it writes a
//        cell again.
//     3. The end of the producer stores the cursor with its end, with release order.
//     4. The end of a consumer stores its count with its end, with release order and after
//        its last visit.
//   No step is a read-modify-write.  A count only grows, and an ended word is larger than
//   each running one.  So a producer that reads the counts beside a step or an end of a
//   consumer can find too little room, and never too much.
//
// Room
//   The producer keeps the first position that has no room, and a push compares its own
//   position with it.  A push that finds room makes no other test and reads no line of
//   another thread.  At that position the producer walks the counts of the consumers for
//   the least one.
//   The walk names the slowest consumer.  While the count of that consumer holds the
//   producer back, each next try reads that one line and no other.  When it moved, the next
//   try walks each count again, so the producer waits only for a consumer that did not pass
//   the cell.  A walk comes only when the named consumer does not hold the position, and the
//   name goes on from one position to the next.  So a producer walks at one position at most
//   one time for each consumer.  A new producer at the same position can add one walk,
//   because it starts with no name of a walk.
//
// Limit of the count
//   A count takes 63 bits, and the end the last one.  The walk ends the process at
//   broadcast_item_limit, which is 2^61 items: 73 years at 10^9 items in one second.  The
//   producer walks at least one time for each Capacity items, and Capacity is at most 2^32.
//   So no count comes near the bit of the end, and no consumer reads an end that is none.
//
// Consumers
//   The constructor takes their count, and their counts stand in one block of the heap of
//   exactly that size.  Each count starts at zero with the ring, so a consumer reads from
//   the first item, also when it opens after some pushes.  The producer waits for a consumer
//   that did not open, so the owner opens each one.
//
// Place of a count
//   Each read stores the count of its consumer, and the next read loads the cursor and the address
//   of the counts.  A load waits for a store before it whose address has the same low 12 bits (the
//   start of a position of fixy/concurrent/SpscRing.h).  The two loaded words stand in the first 8
//   bytes of their lines.  So a count is the last word of its line, and no read waits for it at
//   these two, wherever the ring and the block of the counts lie.
//   With the counts in the first words of their lines, 21 of 599 runs of single reads lost 20 to
//   69 %.  A holder of a position whose binding starts a line adds a third such word.  In this form,
//   no run of 600 lost more than 10 %.
//
// Positions
//   The position of a side lives with its holder and not in the ring, as in fixy/concurrent/
//   SpscRing.h.  A move gives it to the next holder and empties the source, and the end of a
//   side empties its position too.  An emptied position of the producer looks like one of a
//   full ring, and one of a consumer like one of an empty ring.  So the path with no room or
//   no item finds it and ends the process.  No push with room and no visit with an item pays
//   a test for it.
//   The owner gives a position only to the ring that opened it, and no door tests that.  Two
//   rings of one type can have different counts of consumers, so the index of a position of
//   the larger ring can name a line past the counts of the smaller one.
//   The owner opens a second producer only after the position of the first one ended its
//   life.  With two live positions the cursor can go back, and a consumer loses an item.
//   The owner ends each side.  A position of a consumer that dies with no end stops the
//   producer for ever, and one of the last producer leaves each consumer with an empty ring.
//
// Visit in place
//   A visit lends the items to a body in their cells: each item up to the cursor, and none
//   past the end of the cells.  The body keeps no borrow of them.  The producer writes none
//   of these cells before the body returned, so it can wait for one body over Capacity items.
//   Each consumer reads the same object, so an item is Shareable (foundation/Transfer.h).
//
// Costs
//   A consumer that waits for an item needs two transfers of a line: the cursor, and then
//   the cell.  Each publish takes the line of the cursor from each consumer.  So a stream of
//   single small items is slow, and this ring is for rare items, such as an update of
//   weights.  For a dense stream, push batches.  With the count in each line of items, such a
//   stream would need fewer transfers, but the last consumer would get a rare item later.
//   The table has the millions of items that each consumer got in one second, from bench/
//   bench_broadcast_ring.cpp on an EPYC 9754 with 1024 cells of 8 bytes.  Beside the ring
//   stands one SPSC channel for each consumer (the wires).  Each number is the median of 17
//   runs, and one run was up to 20 % from it.  Two rows spread more: the batches into the ring
//   gave 342 to 596 with 2 consumers, and 226 to 562 with 4.
//
//       consumers                   1     2     4     8    15
//       single items, ring         86    28    15   7.6   4.8
//       single items, wires        84    15   7.3   3.1   1.4
//       batches of 16, ring       595   376   268    70    63
//       batches of 16, wires      579   259   113    26   8.1

#include <fixy/Mutation.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/StreamCount.h>

#include <foundation/ByteSeal.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

// The claim of the carrier of this header that no lattice grades
// (foundation/diag/RowHash.h).
namespace fixy::row_discipline {
struct broadcast_ring;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The roles of the two proofs of a writer of the ring (the positions).
struct BroadcastProducerRole final {};
struct BroadcastConsumerRole final {};

// The count of the consumers of a ring.
using BroadcastConsumerCount = ::foundation::core::Ranged<1, 0xFFFFFFFF>;

// The items after which a producer ends the process (the limit of the count).
inline constexpr std::uint64_t broadcast_item_limit = std::uint64_t{1} << 61;

template <RingValue T, std::size_t Capacity, class Owner>
    requires ::fixy::WideStepBound<Capacity> && std::is_class_v<Owner>
class BroadcastRing;

}  // namespace fixy::concurrent

namespace foundation::core {

// The door of a broadcast ring to the key of the frame doors (the doors of the owners above
// foundation/core/Frame.h).  Its one member is private, and BroadcastRing is its one friend.
// The invariant: each consumer writes only the line of its own index, and the producer only
// reads the lines.  A home owner row of utils/rule-table.txt keeps this definition in this
// header.
class BroadcastRingFrameKeyDoor final : ::foundation::NoObject<BroadcastRingFrameKeyDoor> {
    template <::fixy::concurrent::RingValue T, std::size_t Capacity, class Owner>
        requires ::fixy::WideStepBound<Capacity> && std::is_class_v<Owner>
    friend class ::fixy::concurrent::BroadcastRing;

    // The key of the frame doors, for the run of the counts of a ring.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

}  // namespace foundation::core

namespace fixy::concurrent {

namespace detail {

// What the last walk of a producer found (the room).
enum class WalkFound : std::uint32_t {
    slowest = 0,
    no_consumer = 1,
    // The position has no holder: a move or its end emptied it.
    no_holder = 2,
};

// The answer of a walk: the first position with no room, and the slowest consumer.
struct BroadcastWalk final {
    std::uint64_t limit = 0;
    std::uint32_t slowest = 0;
    WalkFound found = WalkFound::slowest;
};

// The count of one consumer of the class Ring, in the last word of its line (the place of a
// count).  It stands beside the ring, because a channel puts the brand of its mint into the type
// of its ring, and a named class inside the ring would then hold a member with that brand.
template <class Ring>
struct CountAtLineEnd final {
    ::foundation::core::FixedArray<std::uint8_t, 56> const words_before{};
    ::foundation::core::Atomic<StreamCount, ::fixy::SoleWriterProof<Ring, BroadcastConsumerRole>> count{};
};

}  // namespace detail

// Capacity is a power of two and at most 2^32 cells (WideStepBound of fixy/Mutation.h).
// Owner is a class, the one maker of the proofs of the sides, as for the SPSC ring.
template <RingValue T, std::size_t Capacity, class Owner>
    requires ::fixy::WideStepBound<Capacity> && std::is_class_v<Owner>
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::synchronized_by_proof{}]] BroadcastRing
    : public ::foundation::Pinned<BroadcastRing<T, Capacity, Owner>> {
public:
    using value_type = T;
    static constexpr std::size_t channel_capacity = Capacity;
    using row_discipline = ::fixy::row_discipline::broadcast_ring;
    using row_payload = T;
    using owner_type = Owner;

    // The facts of the ring as a part that holds items (foundation/alloc/PlaceFacts.h).  A push
    // publishes its items before it returns, and a full ring leaves the item with the producer.  Each
    // consumer reads each item, and a visit lends up to all cells to its body.  The places are the
    // cells for each count of consumers.  Only the lines of the counts grow with that count.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = ::foundation::core::ElementCount{Capacity},
            .enders = ::foundation::alloc::SideCount::each,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
            .held_by_ender = ::foundation::core::ElementCount{Capacity},
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    // The proof of one side of the ring.  Only Owner makes one, for the call of the holder of
    // that side, and it does not copy or move.
    template <class Role>
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] SideProof final {
        // The seal refuses each byte route, such as std::bit_cast, so no bytes become a proof.
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        constexpr SideProof() noexcept {}
        friend Owner;

    public:
        SideProof(SideProof const&) = delete("a proof of a side lives for the call of its owner");
        SideProof& operator=(SideProof const&) = delete("a proof of a side lives for the call of its owner");
        ~SideProof() = default;
    };
    using producer_proof = SideProof<BroadcastProducerRole>;
    using consumer_proof = SideProof<BroadcastConsumerRole>;

    static_assert(::foundation::core::has_single_bit(Capacity),
                  "fixy::concurrent::BroadcastRing: the count of the cells is a power of two, because the cell of a "
                  "position is its low bits.");
    static_assert(::foundation::core::RingLendValue<T> && ::foundation::transfer::Shareable<T>,
                  "fixy::concurrent::BroadcastRing: each consumer reads the same object in its cell, so an item is "
                  "Shareable and holds no address that a copy would give to a second holder.");

private:
    using cell_index = ::foundation::core::Index<Capacity>;
    using cursor_writer_ = ::fixy::SoleWriterProof<BroadcastRing, BroadcastProducerRole>;
    using line_writer_ = ::fixy::SoleWriterProof<BroadcastRing, BroadcastConsumerRole>;
    // The count of one consumer, on a line of its own.
    using count_line_ = ::foundation::core::CacheLine<detail::CountAtLineEnd<BroadcastRing>>;
    static_assert(sizeof(detail::CountAtLineEnd<BroadcastRing>) == 64 && sizeof(count_line_) == 64,
                  "fixy::concurrent::BroadcastRing: the count of a consumer is the last word of its one line.");

    // A count that no consumer reaches (the limit of the count): the count of an emptied
    // position.
    static constexpr std::uint64_t no_holder_ = ::fixy::wide_start_limit - 1;

    [[nodiscard]] static constexpr cell_index cell_of_(std::uint64_t position) noexcept {
        return cell_index::mask(static_cast<std::size_t>(position));
    }

public:
    // The position of the one producer (the positions): the count of its items, and the
    // answer of its last walk.  Only the ring makes one.
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]] ProducerPosition final {
        ::fixy::WideMonotonic<Capacity> head_;
        detail::BroadcastWalk walk_;

        ProducerPosition(::fixy::WideMonotonic<Capacity> head, detail::BroadcastWalk walk) noexcept
            : head_{head}, walk_{walk} {}
        friend class BroadcastRing;

    public:
        ProducerPosition(ProducerPosition const&) = delete("a ring has one producer, and a copy of its position is a "
                                                           "second");
        ProducerPosition&
        operator=(ProducerPosition const&) = delete("a ring has one producer, and a copy of its position is a second");
        // A move is a hand over to the next holder.
        ProducerPosition(ProducerPosition&& from) noexcept : head_{from.head_}, walk_{from.walk_} { from.empty_(); }
        ProducerPosition& operator=(ProducerPosition&&) = delete("a position belongs to one ring for its life");
        ~ProducerPosition() = default;

        // True after a push that found no room because each consumer ended.  It stays true.
        [[nodiscard]] bool has_no_consumer() const noexcept { return walk_.found == detail::WalkFound::no_consumer; }

    private:
        void empty_() noexcept { walk_ = {.limit = head_.get(), .slowest = 0, .found = detail::WalkFound::no_holder}; }
    };

    // The position of one consumer (the positions): the count of the items that it passed,
    // and its index.  No object of static or thread storage holds it, because a visit whose
    // body visits again would give the items two times (the pop inside a visit of
    // fixy/concurrent/SpscRing.h).
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]][[= ::foundation::core::loan_key_mark{}]]
        ConsumerPosition final {
        ::fixy::WideMonotonic<Capacity> passed_ = ::fixy::mint_wide_monotonic<Capacity>();
        std::uint32_t index_;
        std::uint32_t pad_ = 0;

        explicit ConsumerPosition(std::uint32_t index) noexcept : index_{index} {}
        friend class BroadcastRing;

    public:
        ConsumerPosition(ConsumerPosition const&) = delete("a consumer has one position, and a copy would free the "
                                                           "cells that the first one still reads");
        ConsumerPosition& operator=(ConsumerPosition const&) = delete("a consumer has one position");
        // A move is a hand over to the next holder.
        ConsumerPosition(ConsumerPosition&& from) noexcept : passed_{from.passed_}, index_{from.index_} {
            from.empty_();
        }
        ConsumerPosition& operator=(ConsumerPosition&&) = delete("a position belongs to one ring for its life");
        ~ConsumerPosition() = default;

    private:
        void empty_() noexcept { passed_.reset_under_quiescence(::fixy::WideStart::check_below_limit(no_holder_)); }
    };

    // A ring of empty cells for that many consumers.  Complexity: one allocation, and
    // linear in the cells and in the consumers.
    BroadcastRing(::foundation::effects::Alloc alloc, BroadcastConsumerCount consumers) noexcept
        : counts_{::foundation::core::mint_heap_array_with<count_line_>(
              alloc,
              ::foundation::core::HeapCount<count_line_>::expect_fits(static_cast<std::size_t>(consumers.raw()),
                                                                      "the counts of the consumers fit no block"),
              [](std::size_t /*consumer*/) noexcept { return count_line_{}; })} {}

    // The position of the one producer.  Its first push walks.  A producer after another
    // one goes on at the published count, and the handoff between the two orders them.
    [[nodiscard]] ProducerPosition open_producer(producer_proof const& /*proof*/) const noexcept {
        StreamCount const published = cursor_->load_owned(prove_cursor_writer_());
        CRUCIBLE_FATAL_INVARIANT(!published.has_ended());
        return ProducerPosition{
            ::fixy::mint_wide_monotonic<Capacity>(::fixy::WideStart::check_below_limit(published.count())),
            detail::BroadcastWalk{.limit = published.count()}};
    }

    // The position of the next consumer that did not open.  The ring counts the opened ones,
    // so no count gets two writers.  A call with no consumer left ends the process.  The
    // owner opens each consumer before it hands the ring to a second thread.
    [[nodiscard]] ConsumerPosition open_next_consumer(consumer_proof const& /*proof*/) noexcept {
        std::uint32_t const consumer = opened_;
        if (consumer >= counts_.size()) [[unlikely]] {
            ::foundation::core::fatal("each consumer of the broadcast ring is open");
        }
        ++opened_;
        return ConsumerPosition{consumer};
    }

    // The push of the one producer.  False when the ring has no room: a consumer did not
    // pass the cell, or no consumer is left (has_no_consumer of the position).
    [[nodiscard]] CRUCIBLE_HOT bool try_push_proven(producer_proof const& /*proof*/, ProducerPosition& own,
                                                    T const& item) noexcept {
        std::uint64_t const head = own.head_.get();
        if (head == own.walk_.limit) [[unlikely]] {
            if (!finds_room_(own, head)) return false;
        }
        // The publish takes a copy of the stepped count from before the store of the item, for
        // the reason of the push of the SPSC ring.
        own.head_.bump();
        ::fixy::WideMonotonic<Capacity> const next = own.head_;
        cells_.store(cell_of_(head), item);
        cursor_->store_release(prove_cursor_writer_(), StreamCount::running(next));
        return true;
    }

    // The batch push of the one producer: the first items that the known room holds, with
    // one publish, and their count.  It walks only when the known room is empty.
    // Complexity: linear in the items.
    [[nodiscard, gnu::hot]] std::size_t try_push_batch_proven(producer_proof const& /*proof*/, ProducerPosition& own,
                                                              ::foundation::core::View<T const> items) noexcept {
        if (items.size() == 0) [[unlikely]]
            return 0;
        std::uint64_t const head = own.head_.get();
        if (head == own.walk_.limit) [[unlikely]] {
            if (!finds_room_(own, head)) return 0;
        }
        std::uint64_t const room = own.walk_.limit - head;
        std::size_t const count = room < items.size() ? room : items.size();
        // The check of the step comes before the copy, so it also proves the bound of the
        // run that the copy asks.
        auto const step = ::fixy::WideStep<Capacity>::check_within_bound(count);
        cells_.store_run(cell_of_(head), items.prefix_up_to(count));
        own.head_.advance(step);
        cursor_->store_release(prove_cursor_writer_(), StreamCount::running(own.head_));
        return count;
    }

    // Lends the items that this consumer did not read to body, in their cells, and gives
    // their count (the visit in place).  RingEmpty says that the producer can still push, and
    // StreamEnded that this consumer read each item of the stream.
    // Complexity: the cost of body.
    template <class Body>
        requires detail::SpscRunBody<Body, T, BroadcastRing, ConsumerPosition>
    [[nodiscard, gnu::always_inline]] Received<std::size_t>
    try_visit_proven(consumer_proof const& /*proof*/, ConsumerPosition& own, Body&& body) noexcept {
        std::uint64_t const passed = own.passed_.get();
        StreamCount const published = cursor_->load_acquire();
        if (published.count() <= passed) return no_item_<std::size_t>(published, own);
        std::size_t const count = cells_.lend_run(cell_of_(passed), published.count() - passed, body);
        own.passed_.advance(::fixy::WideStep<Capacity>::check_within_bound(count));
        count_of_(own.index_).store_release(prove_line_writer_(), StreamCount::running(own.passed_));
        return Received<std::size_t>{count};
    }

    // Gives a copy of the next item of this consumer, with the answers of a visit.  Each read
    // publishes the count of the consumer, so a visit is cheaper for a dense stream.
    // Complexity: constant.
    [[nodiscard]] CRUCIBLE_HOT Received<T> try_read_proven(consumer_proof const& /*proof*/,
                                                           ConsumerPosition& own) noexcept {
        std::uint64_t const passed = own.passed_.get();
        StreamCount const published = cursor_->load_acquire();
        if (published.count() <= passed) return no_item_<T>(published, own);
        T const item = cells_.load(cell_of_(passed));
        own.passed_.bump();
        count_of_(own.index_).store_release(prove_line_writer_(), StreamCount::running(own.passed_));
        return Received<T>{item};
    }

    // Ends the stream after the last item.  Each push published its item.
    void end_producer_proven(producer_proof const& /*proof*/, ProducerPosition&& own) noexcept {
        if (own.walk_.found == detail::WalkFound::no_holder) [[unlikely]] {
            emptied_position_abort_();
        }
        cursor_->store_release(prove_cursor_writer_(), StreamCount::ended(own.head_));
        own.empty_();
    }

    // Ends one consumer.  The producer does not wait for it after this call.
    void end_consumer_proven(consumer_proof const& /*proof*/, ConsumerPosition&& own) noexcept {
        if (own.passed_.get() == no_holder_) [[unlikely]] {
            emptied_position_abort_();
        }
        count_of_(own.index_).store_release(prove_line_writer_(), StreamCount::ended(own.passed_));
        own.empty_();
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }
    // The count of the consumers that the constructor took.
    [[nodiscard]] std::size_t count_consumers() const noexcept { return counts_.size(); }

    // True when the producer and each consumer ended.  It stays true.  Each read has acquire
    // order, so a true answer comes after the last touch of each side.  Complexity: linear in
    // the consumers.
    [[nodiscard]] bool has_each_side_ended() const noexcept {
        if (!cursor_->load_acquire().has_ended()) return false;
        for (count_line_ const& line : counts_)
            if (!line->count.load_acquire().has_ended()) return false;
        return true;
    }

private:
    // The writers of the cursor and of the counts.  The ring is the owner of each proof, and
    // each door of a side makes one after its Owner gave the proof of the side.
    [[nodiscard]] static constexpr cursor_writer_ prove_cursor_writer_() noexcept { return {}; }
    [[nodiscard]] static constexpr line_writer_ prove_line_writer_() noexcept { return {}; }

    // The count of one consumer.  Its index comes from a position, so it is in the block.
    [[nodiscard, gnu::always_inline]] ::foundation::core::Atomic<StreamCount, line_writer_>&
    count_of_(std::uint32_t consumer) noexcept {
        return first_of_(::foundation::core::detail::BaseLayerRead{},
                         frame_run_(::foundation::core::BroadcastRingFrameKeyDoor::key_(), counts_))[consumer]
            ->count;
    }

    // Why a consumer finds no item.  A consumer that waits runs this path, so it stands in line.
    // An emptied position passed more items than each producer pushes.
    template <class Value>
    [[nodiscard, gnu::always_inline]] static Received<Value> no_item_(StreamCount published,
                                                                      ConsumerPosition const& own) noexcept {
        if (published == StreamCount::ended(own.passed_)) return Received<Value>{StreamEnded{}};
        if (own.passed_.get() == no_holder_) [[unlikely]] {
            emptied_position_abort_();
        }
        return Received<Value>{RingEmpty{}};
    }

    // The walk of a producer with no known room, and whether it found some.  The call takes
    // and gives the walk by value, so the position stays in the registers of the push.
    [[nodiscard, gnu::always_inline]] bool finds_room_(ProducerPosition& own, std::uint64_t head) noexcept {
        own.walk_ = walk_(head, own.walk_);
        return own.walk_.limit != head;
    }

    // The walk (the room).  Complexity: one load while the slowest consumer holds the
    // producer back, and else linear in the consumers.
    [[nodiscard]] CRUCIBLE_COLD detail::BroadcastWalk walk_(std::uint64_t head, detail::BroadcastWalk last) noexcept {
        if (last.found == detail::WalkFound::no_holder) emptied_position_abort_();
        if (last.found == detail::WalkFound::no_consumer) return last;
        // This look only decides whether to walk, and the walk loads the count again.  So it
        // needs no order, but Atomic has no read with less than acquire order.
        StreamCount const slowest = count_of_(last.slowest).load_acquire();
        if (!slowest.has_ended() && slowest.count() + Capacity == head) return last;
        CRUCIBLE_FATAL_INVARIANT(head < broadcast_item_limit);
        std::uint32_t const consumers = static_cast<std::uint32_t>(counts_.size());
        StreamCount least{};
        std::uint32_t named = 0;
        for (std::uint32_t consumer = 0; consumer < consumers; ++consumer) {
            StreamCount const seen = count_of_(consumer).load_acquire();
            if (consumer == 0 || seen < least) {
                least = seen;
                named = consumer;
            }
        }
        if (least.has_ended()) {
            return detail::BroadcastWalk{.limit = head, .slowest = named, .found = detail::WalkFound::no_consumer};
        }
        return detail::BroadcastWalk{.limit = least.count() + Capacity, .slowest = named};
    }

    [[noreturn]] CRUCIBLE_COLD static void emptied_position_abort_() noexcept {
        ::foundation::core::fatal("a door of a broadcast ring got a position that a move or its end emptied");
    }

    // The count of the producer, with one empty line after it, for the reason of the empty
    // lines of the SPSC ring.
    ::foundation::core::CacheLine<::foundation::core::Atomic<StreamCount, cursor_writer_>> cursor_{};
    alignas(64)::foundation::core::FixedArray<std::uint8_t, 64> const line_after_cursor_{};

    alignas(64)::foundation::core::RingCells<T, Capacity> cells_{};

    // The counts of the consumers, and how many of them are open.  No thread writes these
    // words while the ring runs, so each consumer keeps the line.
    alignas(64)::foundation::core::HeapArray<count_line_, ::foundation::core::WithHolder> counts_;
    std::uint32_t opened_ = 0;
    std::uint32_t pad_ = 0;
};

}  // namespace fixy::concurrent
