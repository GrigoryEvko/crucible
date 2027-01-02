#pragma once

// A ring of one producer and one consumer over lines of items, for a stream of
// small items between two cores.  It has the doors of SpscRing
// (fixy/concurrent/SpscRing.h), and the same proofs name its two sides.
//
//   ring.open_producer(proof), ring.open_consumer(proof)
//   ring.try_push_proven(proof, own, item)
//   ring.try_push_batch_proven(proof, own, items)
//   ring.try_pop_proven(proof, own)
//   ring.try_pop_batch_proven(proof, own, out)
//   ring.try_visit_proven(proof, own, body)
//   ring.end_consumer_proven(proof, own)
//
// Lines
//   The items lie in lines (foundation/core/StreamLines.h).  Each side holds a
//   cursor in one line and knows how many slots it can use there.  A push and a
//   pop test that count, move one item and step the cursor.  The refill runs one
//   time for each line: it goes on to the next line and looks at the other side.
//
// Place of the count
//   An item of at most 8 bytes leaves room for the count of the items in its
//   line, so one line carries both to the other core.  A larger item fills its
//   line better alone, so the count then has a line of its own.  The size of the
//   item picks the place (stream_count_place).
//
// Positions
//   The position of a side lives in the end that holds the side, as in SpscRing.
//   A session moves it at each step, so it is small.  The producer holds its span
//   and the count of its items (the stores of a push).  The consumer holds its span, and
//   the count of the items before its line with its flags in one word.  With a
//   count in its own line, the consumer also holds a copy of that count.  The line
//   of a side follows from its span.  So a side that finished a line stays at the
//   end of it, and it goes on when it needs the next one.
//   A position opens from the ring, for the holder of the proof of the side.  The
//   end of a consumer publishes its tail (end_consumer_proven).  The next consumer
//   starts there.
//   The type of a position names the owner of its ring.  Two rings of one owner
//   class, one item type and one capacity have one position type, so only the holder
//   pairs a position with its ring.  The end of a channel holds both together.
//
// Lazy tail
//   The consumer publishes its tail when it goes on to the next line, when it finds
//   the ring empty, after each visit and each batch, and at its end.  The position
//   knows whether its tail is published.  The consumer does not read the tail back
//   from the ring: such a load for each line halved the rate of its single pops.
//
// Room
//   The storage holds one line more than the capacity, and the producer can use it.
//   The pops that no publish showed are at most the items of one line.  So a
//   refused push means that at least Capacity items wait, and a push succeeds
//   whenever fewer than Capacity items wait.  No consumer can hold the room that the
//   producer needs, whatever the consumer waits for.
//
//   The room can end inside a line, and the slots after it stay empty: 6 slots with 512
//   cells of 8 bytes, 5 with 1024 and 3 with 2048.  A room of whole lines uses each slot,
//   but it is worse for a stream of batches.  With batches of 16 on both sides, one multiply
//   for each item and the positions in registers, the rate follows the slots of the room past
//   its last whole line.  505 to 520 cells give, between two cores of one L3 group of an EPYC
//   9754:
//     - 1 or 2 slots: 203 to 214 M items/s
//     - 3 slots: 194 to 197 M items/s
//     - 0 slots, and 4 to 6 slots: 182 to 190 M items/s
//   The room of 512 cells ends 1 slot past a line, and that of 1024 cells ends 2 past one.
//   There a room of whole lines gives 0.86 and 0.87 times the rate of these batches, and it
//   gains nothing.  With 2048 cells it gives 1.06 times the rate of single pushes.
//   The room of 256 and of 2048 cells ends 4 slots past a line, and that of 3584 cells at the
//   end of one.  No measure tells what a room with 1 or 2 slots gives them.
//   No measure shows the cause either.  One reading: with few empty slots, the producer of a
//   full ring writes into the line that the consumer still reads.
//
// Overlap
//   Each line comes from the other core, and a consumer is as fast as the count of
//   the lines that come at the same time.  So no address and no count of the common
//   path comes from a loaded count.  The loaded count decides a branch, and the core
//   predicts the branch.  In a loop of whole lines, an address from the loaded count
//   made each line wait for the one before it, for 5 times the time.
//
// Empty edge
//   A side of a dialog waits for one item, takes it, and finds the ring empty again.  So
//   its pops refill inside one line, and not at the end of a line.  That refill keeps the
//   line, and it takes the position apart as little as it can.  A stream comes there only
//   when the consumer is as far as the producer, so the hint of the branch favors the
//   stream.
//
// Rate
//   Single pushes of 8 bytes go at 630 M items/s with single pops and at 615 with visits,
//   between two cores of one L3 group of an EPYC 9754 with 1024 cells.  That is the rate at each
//   place of the ring in memory.  The SpscRing gives about 215 with pops and 120 to 150 with
//   visits there.  Pushes of 16 items with single pops go at 752 against 453, and batches of 16
//   items at 965 against 590 to 750.  Pushes of 64 items with visits go at 1880 to 1920.
//
//   The 630 of the single pushes is the best case, and 430 is the honest number for ordinary
//   code.  The best case needs two things:
//     - The position of the producer stays in registers.  Ordinary code reaches the end of a
//       channel through a reference.  When the compiler does not see through it, each push
//       loads and stores the position (the stores of a push).  Single pushes then go at 430 with
//       single pops and at 415 to 420 with visits.  A function that pushes one item for each call
//       gives 247.  The place of the position of the consumer changes 1 % or less there.
//     - The cells take at most 16 KB or little more.  With 4096 cells a single push gives 240,
//       and 120 with its position in memory.
//
//   The consumer of these rates adds its items up, and the one of the batches throws them away.
//   A consumer that works makes each ring slower.  Four loops show it with 4096 cells, pushes of
//   16 and the positions in registers.  The first loop does no read, and the second one adds the
//   first word of each item to a sum.  The third one also multiplies that sum one time for each
//   item, and the fourth one four times.  Each multiply waits for the one before it, so an item
//   of the fourth loop costs about 8 ns.  The four numbers of a row are in this order:
//     - 24 bytes with single pops: 366, 344, 315 and 128.  With no take: 181, 176, 177 and 128.
//     - 24 bytes with batches of 16: 271, 303, 258 and 108.  With no take: 182, 172, 167 and 108.
//     - 24 bytes with visits: 470 to 570, 440 to 560, 350 and 128.  With no take: 182, 182, 176
//       and 128.
//     - 8 bytes with visits: 750 to 810, 770 to 810, 436 and 129.  With no take: 419, 419, 435
//       and 129.
//   So at one multiply the takes give 24-byte items 1.5 to 2 times the rate, and 8-byte items
//   nothing.  In the fourth loop the consumer sets the rate, and the ring no longer matters.
//   The takes are those of the consumer (the lines that come back).
//
//   One thread that fills the ring and drains it has no second core, so a take and a request only
//   cost there.  One thread can drain a ring of 4096 items of 24 bytes and a ring of 1024 items
//   of 8 bytes in turns, with the positions in memory.  Beside the same ring with no take and no
//   request, it then needs 0.14 ns more for each item with single pops, and 0.08 ns more with
//   visits.  With batches of 16 as its pushes, a visit of 8-byte items in 1024 or 4096 cells needs
//   0.1 to 0.2 ns more for each item.  The request costs it (the lines ahead).
//
// Trip
//   A trip is one item to the other side and one item back (the trip of
//   fixy/concurrent/SpscRing.h).  The numbers are medians over four pairs of cores in one
//   L3 group of an EPYC 9754, with items of 8 bytes, 1024 cells and answers of changing
//   length.  They stand against the same trip over two SpscRings:
//     - The work of the answer starts from the item: 236 ns against 235 ns with a pause
//       after each empty pop, and 248 ns against 251 ns with no pause.
//     - The work does not need the item, so the core does it ahead: 189 ns against 169 ns
//       with a pause, and 247 ns against 213 ns with no pause.
//   With no work at all, a trip takes longer over this ring too.  So a wire takes this ring
//   only when its tag states a stream (the traffic of fixy/concurrent/WireRing.h), and a
//   dialog that speaks in turn has the wire of fixy/concurrent/TurnWire.h.
//
// Lines ahead
//   A consumer that pops single items does not ask for many lines at one time.  So
//   its refill asks the cache for the line that lies 8 lines ahead, or 4 lines in a
//   ring of 16 to 31 lines.  It asks only for a line that a look has seen full, because
//   a hint for a line that the producer still fills takes that line away from it.  A
//   batch asks for no line: the core holds many of its lines at one time already.  A
//   ring of fewer than 16 lines asks for none.
//
//   A visit of items of 8 bytes in 140 cells or more asks for the line that lies 4 lines ahead,
//   when it knows each item of that line.  A visit of a smaller ring lends at most 4 lines, so
//   it asks for none.  A visit of smaller items asks for none either, because no measure shows
//   a gain there.  A body that works fills the core with its own instructions, so few lines
//   come at one time without the request.  On an EPYC 9754, between two cores of one L3
//   group, with items of 8 bytes in 1024 cells, pushes of 64 and the positions in registers, a
//   visit then gives 126 M items/s and not 74 when the body does four multiplies for each item.
//   With 8 lines, a visit gives 4 % less when the body does one multiply, and 17 % more when it
//   does nothing.  Another processor can have another best distance.  The request costs 4 % when
//   single pushes meet a body that only adds its items up: 610 M items/s and not 637.
//
//   With one count for all lines, a visit asks for none, for the reason that the visit in place
//   gives.  With items of 16 bytes in 1024 cells, single pushes, one multiply for each item and
//   the positions in registers, a request took a stream from 322 M items/s to 129.
//
// Lines that come back
//   The producer writes each line again one lap later.  The consumer read the line in between,
//   so both caches hold a shared copy of it, and the store of the producer waits for a trip to
//   the core of the consumer.
//
//   So the consumer takes a line that it read, before its tail gives the line back.  It stores
//   one byte of each cache line that it just loaded (foundation/core/OwnLines.h).  That ends the
//   copy of the producer, and the producer then gets the whole line in one trip.
//     - A take writes only cells that no tail gave back.  The producer can have the other ones
//       again, also in the line where the consumer stands (the room).
//     - A batch takes its lines when it asks for more items than one line holds and for at most
//       visit_bound, and when the ring has them all.  Each other batch takes no line.
//     - A batch takes its lines after its last item, by one call.  With one count for all lines
//       a visit does so too.  With a count in each line, a visit takes each line behind the body
//       that ends it.  So the caller holds the body of a visit no more often than with no take.
//     - A line with its count in it is one cache line, so a store into its last item takes it.
//       With one count for all lines, a line can hold more cache lines.  A single pop then
//       leaves a line with an earlier tail inside it.
//
//   A take pays when the producer waits for the line.  It costs when the consumer is the slower
//   side, because the ring then stays full, and the producer waits for room and not for lines.
//   A look that finds more than half of the ring in wait shows the second case.
//     - With one count for all lines, a look keeps this answer until the next look that finds
//       enough items, and each door asks it.  A door that compares its copy of the count at each
//       line still takes half of the lines of a full ring, because the copy gets old.  With
//       24-byte items, 4096 cells and the positions in registers, single pops of a consumer that
//       needs 8 ns for each item then go at 0.85 of the rate with no take.
//     - With a count in each line, a pop asks its look ahead (the lines ahead).  A visit takes
//       its lines always, because it lost nothing in any loop.
//
//   The size of the item and of the ring picks the doors that take their lines.  The type
//   states the choice, so each other ring has none of this code:
//     - Items of 8 and of 24 bytes take them from 36 KB of lines on, an eighth more than the
//       first cache of a core, and up to 768 KB, three quarters of its second cache.  In a
//       larger ring the consumer loses its lines before the producer comes back, so the
//       producer often waits for nothing.  Batches of 16 items of 24 bytes lose 2 to 3 % with
//       takes in 43688 cells, with one multiply for each item and the positions in registers.
//     - Visits of 8-byte items take them only up to 128 KB, because they gain nothing above it.
//     - Batches of 8-byte items take none.  Batches of 16 lose 1 to 3 % with takes in 4096
//       cells, with one multiply for each item and the positions in memory.
//     - Items of another size take none, because no measure shows a gain with no loss.
//   Below 36 KB the answer of a look does not tell the two cases apart.  With 24-byte items, 256
//   cells and the positions in memory, batches of 16 go at 1.4 times the rate when the consumer
//   throws its items away, and at 0.86 of it when it does one multiply for each item.
//
// Stores of a push
//   On x86-64 the stores of a core leave it in their order.  The store of an item waits for its
//   line, and each later store waits behind it in a queue of fixed size.  So the count of the
//   stores of one push sets the rate of a stream of single pushes there.  No row measures it on
//   aarch64, where one store can pass another.  A position in the frame of a loop stays in
//   registers and stores nothing.  A position in memory takes two stores for each item: the
//   cursor of its span and the count of the items.
//
//   For items of 8 bytes in 512 cells or more, and up to 32 KB of lines, a push steps the cursor
//   alone, and the count follows from its place (CountedSpan of foundation/core/StreamLines.h).
//   The store of an item asks the other core for the line, and the count goes into the same line
//   after it.  So a push needs the place first, and the count can follow from it.
//
//   Rate against a push that steps both, between two cores of one L3 group of an EPYC 9754:
//     - Loop with the position in memory: 1.14 to 1.28 times with 512 and 1024 cells, and 1.08
//       to 1.17 times with 2048 and 3584.
//     - Function that pushes one item for each call: 1.19 to 1.20 times.
//     - Typed session: 1.03 to 1.05 times in a loop, and 1.07 to 1.11 times when each send is a
//       call.
//     - Loop with the position in registers: 0.92 to 1.00 times.
//     - Consumer with four multiplies for each item: level.
//     - Pushes of 16 and of 64 items: level, but 0.95 to 0.98 times in some rows with 512 and with
//       3584 cells.
//   Between two L3 groups, the loop with the position in memory goes at 1.05 to 1.10 times the
//   rate with 512 and 1024 cells.  The loop in registers with 2048 cells and single pops goes at
//   0.92 to 0.94 times it.
//
//   The mean trip of an item by single pops is level, as an average over twelve kinds of a trip.
//   By visits with the positions in memory it is 0.7 to 1.4 % longer.  By visits with the positions
//   in registers it is 1.1 % longer in one kind of a trip with 512 cells.
//
//   Two things make the loop in registers slower.  It has 14 instructions for each item and not
//   13, because the count is a sum of two numbers.  And the room behind a tail at the end of a line
//   ends inside a line (the room), with 4 slots of it for 2048 cells.  A push looks at the room for
//   each slot of such a short line, each time when the known room runs out.
//
//   One thread that fills a ring by single pushes and drains it by single pops needs 0.11 to
//   0.18 ns more for each item with the positions in registers, and at most 0.15 ns more in
//   memory.  One that fills it by batches of 16 items and drains it by visits needs 0.03 to 0.07
//   ns more with the positions in registers, which is 4 to 9 %, and at most 0.08 ns more in memory.
//   A session in a loop needs 0.4 to 0.5 ns more there, and no measure shows the cause.
//   A session with one call for each send needs 0.4 to 0.8 ns less, and a mix of batches and
//   single pushes 0.1 to 0.3 ns less.
//
//   Each other ring steps both words.  With 64 to 384 cells a push with one store less gives up to
//   1.39 times the rate with the positions in memory.  But visits of single pushes with the
//   positions in registers lose 4 to 10 % when the consumer only adds its items up.
//
// Visit in place
//   A visit lends the oldest items to a body in their cells, with no copy, and
//   publishes the tail after the last body.  It calls the body one time for each
//   line.  So a body gets the items of at most one line at one time: 7 items of 8
//   bytes, or 4 of 16 bytes.  A visit takes at most visit_bound items, about a
//   quarter of the cells and at most 256, so the producer of a full ring waits at
//   most for the bodies over that count.
//
//   With items of 8 bytes, and in a ring whose visits take their lines, the code of a visit
//   holds the body three times.  Each other ring holds it six times and needs more steps for a
//   line.  In a small ring, whose visits lend one line or less, it stands there two to four
//   times.  The shorter visit makes the consumer faster.  With one count for all lines, a faster
//   consumer comes closer to the producer, and each look then takes the line of the count away
//   from it.  Items of 16 bytes in 1024 cells show it, with single pushes, one multiply for each
//   item and the positions in memory.  Their stream went at 68 M items/s with three copies, and
//   at between 144 and 184 with six.
//
//   No body of a visit reaches a pop of the same ring.  The means, and the one way that
//   no type sees, stand in fixy/concurrent/SpscRing.h (the pop inside a visit).
//
// Orders
//   The publish of the count is a release store, and each look at it is an acquire
//   load.  The same holds for the tail, in the other direction.  The producer
//   publishes its lines in order, so the count of one line shows that each line
//   before it is full.
//
// Counts
//   The count of a ring starts at the items of one line and not at zero, so the
//   line before the first one has a count too.

#include <fixy/Mutation.h>
#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/SpscRing.h>

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/StreamLines.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

// The claim that the ring makes and that no lattice grades (fixy/concurrent/SpscRing.h).
namespace fixy::row_discipline {
struct stream_ring;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The place of the count for an item of type T (the place of the count).
template <class T>
inline constexpr ::foundation::core::CountPlace stream_count_place =
    sizeof(T) <= 8 ? ::foundation::core::CountPlace::in_the_line : ::foundation::core::CountPlace::in_its_own_line;

namespace detail {

// The copy of a count in its own line, which the position of a consumer holds.
struct SeenCount final {
    std::uint64_t count = 0;
};
struct NoSeenCount final {};

// The bytes of the first data cache of a core, 32 KB on an EPYC 9754 (the lines that come
// back).
inline constexpr std::size_t first_cache_bytes = 32 * 1024;
// The bytes of the second one, 1 MB there.
inline constexpr std::size_t second_cache_bytes = 1024 * 1024;
// The least and the most bytes of lines of a ring whose consumer takes them: an eighth more than
// the first cache, and three quarters of the second one.  And the least cells of a ring whose push
// steps its cursor alone (the stores of a push).  The model checker holds at most 64 atomic
// locations, and each byte that a take stores is one.  So its rings are small, and both limits
// are low there (CRUCIBLE_SPIN_PAUSE of foundation/Platform.h names the tests that define
// CRUCIBLE_MODEL_CHECK).
#if defined(CRUCIBLE_MODEL_CHECK)
inline constexpr std::size_t least_taken_bytes = 1024;
inline constexpr std::size_t least_counted_cells = 1;
#else
inline constexpr std::size_t least_taken_bytes = first_cache_bytes + first_cache_bytes / 8;
inline constexpr std::size_t least_counted_cells = 512;
#endif
inline constexpr std::size_t most_taken_bytes = second_cache_bytes / 4 * 3;

}  // namespace detail

// Capacity is at least one item and at most 2^32 items, as for SpscRing.  Owner is
// a class, the one maker of the proofs of the two sides.
template <RingValue T, std::size_t Capacity, class Owner, ::foundation::core::CountPlace Where = stream_count_place<T>>
    requires ::fixy::WideStepBound<Capacity> && std::is_class_v<Owner> && ::foundation::core::StreamLineValue<T, Where>
class StreamRing : public ::foundation::Pinned<StreamRing<T, Capacity, Owner, Where>> {
public:
    using value_type = T;
    static constexpr std::size_t channel_capacity = Capacity;
    using row_discipline = ::fixy::row_discipline::stream_ring;
    using row_payload = T;
    using owner_type = Owner;
    using producer_proof = ::fixy::SoleWriterProof<Owner, SpscProducerRole>;
    using consumer_proof = ::fixy::SoleWriterProof<Owner, SpscConsumerRole>;
    static constexpr ::foundation::core::CountPlace count_place = Where;

private:
    static constexpr bool is_count_in_line_ = Where == ::foundation::core::CountPlace::in_the_line;
    static constexpr std::uint64_t line_items_ = ::foundation::core::stream_line_items<T, Where>;
    // The items that the storage can hold (the room).
    static constexpr std::uint64_t room_ = Capacity + line_items_;
    static constexpr std::size_t line_count_ = (room_ + line_items_ - 1) / line_items_;

    using Lines = ::foundation::core::StreamLines<T, line_count_, Where>;
    using CellPlace = typename Lines::CellPlace;
    using LinePlace = typename Lines::LinePlace;
    using SlotIndex = typename Lines::SlotIndex;
    using Span = typename Lines::Span;
    using Head = ::fixy::WideMonotonic<Capacity>;

    static constexpr std::uint64_t quarter_ = Capacity / 4 == 0 ? 1 : Capacity / 4 > 256 ? 256 : Capacity / 4;
    static constexpr std::uint64_t visit_lines_ = quarter_ / line_items_;
    // The lines between the line of a refill and the line that it asks for, or
    // zero in a ring of few lines (the lines ahead).
    static constexpr std::uint64_t ahead_ = line_count_ >= 32 ? 8 : line_count_ >= 16 ? 4 : 0;
    // The lines between the line that a visit lends and the line that it asks for, and whether the
    // visit with three copies of its body asks for a line (the lines ahead).
    static constexpr std::uint64_t visit_ahead_ = 4;
    static constexpr bool is_visit_asking_ = is_count_in_line_ && visit_lines_ > visit_ahead_;
    // The bytes of the lines that hold Capacity items.
    static constexpr std::size_t lap_bytes_ = (line_count_ - 1) * Lines::line_bytes;

public:
    // The items of one line, the most that one body of a visit gets.
    static constexpr std::size_t line_items = line_items_;
    // The most items that wait in the ring at one time (the room).
    static constexpr std::size_t most_items = room_;
    // The most items that one visit in place lends (the visit in place).
    static constexpr std::size_t visit_bound = visit_lines_ == 0 ? quarter_ : visit_lines_ * line_items_;
    // The facts of the ring as a part that holds items (foundation/alloc/PlaceFacts.h).  A push of a
    // full ring leaves its item with the producer.  While the bodies of a visit run, the consumer holds
    // back the items of the visit, and the single pops of one line that no publish showed before it
    // (the lazy tail).  With no such body, a push succeeds while fewer than Capacity items wait (the
    // room).
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = ::foundation::core::ElementCount{most_items},
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
            .held_by_ender = ::foundation::core::ElementCount{visit_bound + line_items},
            .missed_by_starter = ::foundation::core::ElementCount{most_items - Capacity},
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    // The doors of the consumer that take the lines that they read: the single pops, the
    // batches and the visits (the lines that come back).
    static constexpr bool is_popped_line_taken = (sizeof(T) == 8 || sizeof(T) == 24)
                                              && lap_bytes_ >= detail::least_taken_bytes
                                              && lap_bytes_ <= detail::most_taken_bytes;
    static constexpr bool is_batched_line_taken = is_popped_line_taken && sizeof(T) == 24;
    static constexpr bool is_visited_line_taken =
        is_popped_line_taken && (sizeof(T) == 24 || lap_bytes_ <= 4 * detail::first_cache_bytes);

    // Whether a push steps the cursor of its span alone, and the count of the items follows from
    // it (the stores of a push).
    static constexpr bool is_cursor_stepped_alone = sizeof(T) == 8 && is_count_in_line_
                                                 && Capacity >= detail::least_counted_cells
                                                 && lap_bytes_ <= detail::first_cache_bytes;

private:
    // Whether a visit takes its lines by one call after its last body.  Another visit that takes
    // its lines takes each one behind the body that ends it (take_visited_line_).
    static constexpr bool is_visit_taken_at_its_end_ = is_visited_line_taken && !is_count_in_line_;
    // Whether the code of a visit holds its body three times and not six (the visit in place).
    static constexpr bool is_visit_short_ = (sizeof(T) == 8 && is_count_in_line_) || is_visited_line_taken;
    // Whether the consumer flags a tail inside a line.  A line with its count in it is one cache
    // line, and a store into its last item takes it.  No earlier tail gave that item back.
    static constexpr bool is_tail_flagged_ = is_popped_line_taken && !is_count_in_line_;

    // The slots of a producer whose push steps the cursor and the count, each in a word of its
    // own.  It has the doors of a CountedSpan (foundation/core/StreamLines.h) that a batch needs.
    struct SteppedSpan final {
        Span span = Span::over(Lines::line_of(0), 0, 1);
        Head head = ::fixy::mint_wide_monotonic<Capacity>();

        [[nodiscard]] static SteppedSpan behind(LinePlace line, std::uint64_t slot, std::uint64_t count) noexcept {
            auto const start = ::fixy::WideStart::check_below_limit(count);
            return SteppedSpan{.span = Span::over(line, slot, slot),
                               .head = ::fixy::mint_wide_monotonic<Capacity>(start)};
        }
        [[nodiscard, gnu::always_inline]] std::uint64_t count() const noexcept { return head.get(); }
        [[nodiscard, gnu::always_inline]] bool is_done() const noexcept { return span.is_done(); }
        [[nodiscard, gnu::always_inline]] LinePlace line() const noexcept { return span.line(); }
        [[nodiscard, gnu::always_inline]] std::uint64_t slot() const noexcept { return span.slot(); }
        [[nodiscard, gnu::always_inline]] ::foundation::core::Option<CellPlace> take_cell() noexcept {
            ::foundation::core::Option<CellPlace> const cell = span.take_cell();
            if (cell.is_some()) head.bump();
            return cell;
        }
        [[gnu::always_inline]] void go_on(std::uint64_t free) noexcept {
            LinePlace line = span.line();
            std::uint64_t slot = span.slot();
            if (slot == line_items_) [[likely]] {
                line = line.next();
                slot = 0;
            }
            // Room for the whole line: the end of the span is a constant (the overlap).
            if (free >= line_items_ - slot) [[likely]] {
                span = Span::over(line, slot, line_items_);
            } else {
                span = Span::over(line, slot, slot + free);
            }
        }
        // This span takes no slot after the items.  The next push looks at the room.
        [[gnu::always_inline]] void go_behind(LinePlace line, std::uint64_t slot, std::uint64_t items,
                                              std::uint64_t /*free*/) noexcept {
            head.advance(::fixy::WideStep<Capacity>::check_within_bound(items));
            span = Span::over(line, slot, slot);
        }
        [[nodiscard, gnu::always_inline]] SteppedSpan loaded_alone() const noexcept {
            return SteppedSpan{.span = span.loaded_alone(), .head = head};
        }
    };
    using ProducerSpan = std::conditional_t<is_cursor_stepped_alone, typename Lines::CountedSpan, SteppedSpan>;

public:
    // The position of the one producer (the positions).
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]] ProducerPosition final {
        ProducerSpan span_ = ProducerSpan::behind(Lines::line_of(0), line_items_, line_items_);

        // The position behind count items.  The last one lies before slot of line, and the first
        // push looks at the room.
        ProducerPosition(LinePlace line, std::uint64_t slot, std::uint64_t count) noexcept
            : span_{ProducerSpan::behind(line, slot, count)} {}
        friend class StreamRing;

    public:
        ProducerPosition(ProducerPosition const&) = delete("a ring has one producer, and a copy of its position is a "
                                                           "second");
        ProducerPosition&
        operator=(ProducerPosition const&) = delete("a ring has one producer, and a copy of its position is a second");
        // A send of a session moves the position before it pushes, and the send
        // before stored each word that it changed by itself.  So the move loads the
        // words one by one (take_word_alone of foundation/core/RingCells.h).
        ProducerPosition(ProducerPosition&& from) noexcept : span_{from.span_.loaded_alone()} {}
        ProducerPosition& operator=(ProducerPosition&&) = delete("a position belongs to one ring for its life");
        ~ProducerPosition() = default;
    };

    // The position of the one consumer (the positions).  No object of static or thread
    // storage holds it (the visit in place).
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]][[= ::foundation::core::loan_key_mark{}]]
        ConsumerPosition final {
        // The last look ahead saw full lines, so a refill can ask for them.
        static constexpr std::uint64_t may_ask_ = 1;
        // The last look that found enough items found the consumer behind (the lines that come
        // back).  It has the bit of may_ask_, because only a ring with one count for all lines
        // keeps this answer.
        static constexpr std::uint64_t was_behind_ = 1;
        // The last visit took as many items as a visit can.
        static constexpr std::uint64_t used_bound_ = 2;
        // The tail of this position is published (the lazy tail).
        static constexpr std::uint64_t is_published_ = 4;
        // A tail that this position published stands inside the line of the span, so the
        // producer can write the slots before that tail again (the lines that come back).
        static constexpr std::uint64_t is_tail_inside_ = 8;
        // The flags that a publish sets.  A consumer publishes inside a line while it waits.  So
        // both flags change there, and the item that ends the wait needs no step for them.
        static constexpr std::uint64_t published_flags_ = is_published_ | (is_tail_flagged_ ? is_tail_inside_ : 0);
        // The bits below the count, which hold the flags.  Only a ring that flags a tail inside
        // a line uses the last one.  Each other ring has three bits there, because one address
        // sum of the processor shifts by at most 3 and adds the flags too.
        static constexpr int flag_bits_ = is_tail_flagged_ ? 4 : 3;
        static constexpr std::uint64_t kept_flags_ = may_ask_ | used_bound_;

        Span span_ = Span::over(Lines::line_of(0), 0, 1);
        // The count of the items before the line of the span, and the flags in the bits below
        // it.
        std::uint64_t base_and_flags_ = 0;
        [[no_unique_address]] std::conditional_t<is_count_in_line_, detail::NoSeenCount, detail::SeenCount> seen_{};

        ConsumerPosition(Span span, std::uint64_t base, std::uint64_t tail) noexcept
            : span_{span}, base_and_flags_{base << flag_bits_ | published_flags_} {
            if constexpr (!is_count_in_line_) {
                seen_.count = tail;
            } else {
                static_cast<void>(tail);
            }
        }
        friend class StreamRing;

    public:
        ConsumerPosition(ConsumerPosition const&) = delete("a ring has one consumer, and a copy of its position is a "
                                                           "second");
        ConsumerPosition&
        operator=(ConsumerPosition const&) = delete("a ring has one consumer, and a copy of its position is a second");
        // A step of a session pops before it moves the position, so its words are in
        // registers at the move (fixy/concurrent/SpscRing.h).
        ConsumerPosition(ConsumerPosition&&) noexcept = default;
        ConsumerPosition& operator=(ConsumerPosition&&) = delete("a position belongs to one ring for its life");
        ~ConsumerPosition() = default;
    };

    StreamRing() noexcept = default;

    // The position of a producer that opens.  The producer before it published each
    // of its pushes, so the count of the lines is the count of the new one.  The
    // claim of the role orders the two.  The acquire load of the tail orders the
    // reads of the consumer before the pushes into the cells that it freed.
    // Complexity: linear in the lines with a count in each line.
    [[nodiscard]] ProducerPosition open_producer(producer_proof const& /*proof*/) noexcept {
        std::uint64_t const tail = tail_.load_acquire();
        cached_tail_.store(tail);
        std::uint64_t const head = count_from_(tail);
        Spot const spot = spot_of_(head);
        return ProducerPosition{spot.line, spot.slot, head};
    }

    // The position of a consumer that opens.  The consumer before it published its
    // tail at its end, and the claim of the role orders the two.
    [[nodiscard]] ConsumerPosition open_consumer(consumer_proof const& /*proof*/) const noexcept {
        std::uint64_t const tail = tail_.load_owned(prove_tail_writer_());
        Spot const spot = spot_of_(tail);
        return ConsumerPosition{Span::over(spot.line, spot.slot, spot.slot), spot.base, tail};
    }

    // The end of the consumer that the proof names: it publishes the pops that no
    // publish showed yet (the lazy tail).
    void end_consumer_proven(consumer_proof const& /*proof*/, ConsumerPosition&& own) noexcept {
        publish_(spot_(own).count());
    }

    // The push of the one producer that the proof names.  A push stores the item and
    // then publishes the count with release order.  The position steps before the
    // store of the item, because the compiler cannot know that the cell and the
    // position are two places.
    [[nodiscard]] CRUCIBLE_HOT bool try_push_proven(producer_proof const& /*proof*/, ProducerPosition& own,
                                                    T const& item) noexcept {
        // The span counts the item of a step already.
        if constexpr (is_cursor_stepped_alone) {
            if (own.span_.is_done()) return push_after_a_look_(own, item);
            for (auto const [cell, line] : own.span_.take_cell()) {
                std::uint64_t const count = own.span_.count();
                lines_.store_item(cell, item);
                lines_.publish(line, count);
                return true;
            }
        } else {
            // A refill that gives true leaves a free slot in the span.
            if (own.span_.is_done() && !refill_producer_(own)) return false;
            for (CellPlace const cell : own.span_.take_cell()) {
                std::uint64_t const count = own.span_.count();
                lines_.store_item(cell, item);
                lines_.publish(cell, count);
                return true;
            }
        }
        return false;
    }

    // The oldest item, or no value when the ring is empty, for the one consumer that
    // the proof names.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T> try_pop_proven(consumer_proof const& /*proof*/,
                                                                            ConsumerPosition& own) noexcept {
        if (own.span_.is_done()) {
            if (!refill_consumer_(own)) return ::foundation::core::none;
        }
        // A refill that gives true leaves an item in the span.
        for (CellPlace const cell : own.span_.take_cell())
            return ::foundation::core::Option<T>::some(lines_.load_item(cell));
        return ::foundation::core::none;
    }

    // The batch push of the one producer that the proof names: the first items that
    // the ring has room for.  It gives their count.  It reads the tail again only when
    // its copy shows less room than the batch asks.  A count in the line goes out with
    // each line, and a count in its own line goes out one time, after the last item.
    // Complexity: linear in the items.
    //
    // A batch of items of at most 16 bytes always stands in its caller.  As a call it gave 22 %
    // fewer items per second for pushes of 64 items of 8 bytes, and 27 % fewer for pushes of 16
    // items of 16 bytes (the rate).  It has about 215 instructions at each site for 8 bytes and
    // 400 for 24 bytes.  So GCC decides the place for the larger items.
    [[nodiscard, gnu::always_inline]] std::size_t
    try_push_batch_proven(producer_proof const& /*proof*/, ProducerPosition& own,
                          ::foundation::core::View<T const> items) noexcept
        requires(sizeof(T) <= 16)
    {
        return push_batch_(own, items);
    }
    [[nodiscard, gnu::hot]] std::size_t try_push_batch_proven(producer_proof const& /*proof*/, ProducerPosition& own,
                                                              ::foundation::core::View<T const> items) noexcept
        requires(sizeof(T) > 16)
    {
        return push_batch_(own, items);
    }

    // The batch pop of the one consumer that the proof names, into the run of a frame.
    // The door takes the ViewMut of the frame by value, so the pop is the one writer
    // of the run.  It takes the items that wait, at most the size of out, and gives
    // their count.  Complexity: linear in the items.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    [[nodiscard, gnu::always_inline]] std::size_t
    try_pop_batch_proven(consumer_proof const& /*proof*/, ConsumerPosition& own,
                         ::foundation::core::ViewMut<T, Brand, Extent> out) noexcept {
        return pop_batch_(own, ::foundation::core::View<T>{::foundation::core::detail::run_of_(out)});
    }

    // The visit in place of the one consumer that the proof names.  It gives the count
    // of the items that the bodies read, and zero for an empty ring.  Complexity: the
    // cost of the bodies.
    template <class Body>
        requires detail::SpscRunBody<Body, T, StreamRing, ConsumerPosition> && ::foundation::core::RingLendValue<T>
    [[nodiscard, gnu::always_inline]] std::size_t try_visit_proven(consumer_proof const& /*proof*/,
                                                                   ConsumerPosition& own, Body&& body) noexcept {
        if constexpr (is_visit_short_) {
            return visit_short_(own, body);
        } else {
            Spot spot = spot_(own);
            if constexpr (visit_lines_ > 1) {
                // After a visit that used its bound, one look at the last line of the next
                // bound decides for all its lines.
                if ((own.base_and_flags_ & ConsumerPosition::used_bound_) != 0 && spot.slot == line_items_) {
                    spot.go_on();
                    std::uint64_t const end = spot.base + visit_bound;
                    if (count_for_(own, spot.line.after(visit_lines_ - 1), end) >= end) {
                        LinePlace line = spot.line;
                        for (std::uint64_t each = 1; each < visit_lines_; ++each) {
                            lines_.lend_line(line, body);
                            line = line.next();
                        }
                        lines_.lend_line(line, body);
                        settle_(own, Spot{.line = line, .slot = line_items_, .base = end - line_items_});
                        return visit_bound;
                    }
                    spot = spot_(own);
                }
            }
            // The visit ends at the end of a line, so the next one starts at a line.
            std::size_t const bound = visit_bound - (visit_lines_ == 0 ? 0 : spot.slot % line_items_);
            auto const lend = [this, &body] [[gnu::always_inline]] (LinePlace line, std::uint64_t slot, std::size_t,
                                                                    std::size_t part) noexcept {
                if (part == line_items) [[likely]] {
                    lines_.lend_line(line, body);
                } else {
                    lines_.lend_part(line, slot_(slot), part, body);
                }
            };
            std::size_t const taken = take_(own, bound, 1, lend);
            if (taken == bound) {
                own.base_and_flags_ |= ConsumerPosition::used_bound_;
            } else {
                own.base_and_flags_ &= ~ConsumerPosition::used_bound_;
            }
            return taken;
        }
    }

    // True when no item waits, for a third thread, with the bare tag of Nondet.  The
    // answer can be old, and it can miss the pops that the consumer did not publish.
    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        std::uint64_t const tail = tail_.load_acquire();
        return lines_.published_count(Lines::line_of(tail)) <= tail;
    }

    // The count of the items that wait, for a third thread, at most Capacity.  The
    // answer can be old, and it can count the pops that the consumer did not publish:
    // at most the items of one line.  Complexity: linear in the lines with a count in
    // each line.
    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        std::uint64_t const tail = tail_.load_acquire();
        std::uint64_t const count = count_from_(tail) - tail;
        return count > Capacity ? Capacity : count;
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

private:
    // A line, the slot of a cursor in it from zero to the end of the line, and the
    // count of the items before the line.
    struct Spot final {
        LinePlace line;
        std::uint64_t slot = 0;
        std::uint64_t base = 0;

        [[nodiscard, gnu::always_inline]] std::uint64_t count() const noexcept { return base + slot; }
        // Goes on to the next line when this one is done.
        [[gnu::always_inline]] void go_on() noexcept {
            if (slot == line_items_) [[likely]] {
                line = line.next();
                base += line_items_;
                slot = 0;
            }
        }
    };

    using tail_writer_ = ::fixy::SoleWriterProof<StreamRing, SpscConsumerRole>;
    [[nodiscard]] static constexpr tail_writer_ prove_tail_writer_() noexcept { return {}; }

    [[nodiscard, gnu::always_inline]] static constexpr std::size_t min_(std::uint64_t left,
                                                                        std::size_t right) noexcept {
        return left < right ? left : right;
    }
    [[nodiscard, gnu::always_inline]] static SlotIndex slot_(std::uint64_t slot) noexcept {
        return SlotIndex::check(slot).expect("the cursor of a side is inside its line");
    }
    // The items of one whole line, from first on.
    template <class Item>
    [[nodiscard, gnu::always_inline]] static auto whole_line_(::foundation::core::View<Item> items,
                                                              std::size_t first) noexcept {
        return items.template window<line_items>(first).expect("a whole line is inside the batch");
    }

    // The spot after count items, at the end of the line of the last one.  count is
    // at least one line (the counts).
    [[nodiscard]] static Spot spot_of_(std::uint64_t count) noexcept {
        std::uint64_t const slot = (count - 1) % line_items_ + 1;
        return Spot{.line = Lines::line_of(count - slot), .slot = slot, .base = count - slot};
    }
    [[nodiscard, gnu::always_inline]] static Spot spot_(ConsumerPosition const& own) noexcept {
        return Spot{.line = own.span_.line(),
                    .slot = own.span_.slot(),
                    .base = own.base_and_flags_ >> ConsumerPosition::flag_bits_};
    }

    [[gnu::always_inline]] void publish_(std::uint64_t tail) noexcept {
        tail_.store_release(prove_tail_writer_(), tail);
    }
    // Publishes the tail of a position whose span is done, one time.  A consumer that
    // spins on an empty ring then stores nothing.  In a stream of pops each line has a
    // tail to publish.  The hint keeps that store in the row of the hot code: a jump out and
    // back for each line made the pops of an EPYC 9754 take 1.3 times as long.
    [[gnu::always_inline]] void publish_once_(ConsumerPosition& own, std::uint64_t tail) noexcept {
        if ((own.base_and_flags_ & ConsumerPosition::is_published_) == 0) [[likely]] {
            publish_(tail);
            own.base_and_flags_ |= ConsumerPosition::published_flags_;
        }
    }
    // Puts the cursor behind the items that a visit or a batch took, and publishes the
    // tail.  The slot of spot is at least one.
    [[gnu::always_inline]] void settle_(ConsumerPosition& own, Spot spot) noexcept {
        own.span_ = Span::over(spot.line, spot.slot, spot.slot);
        own.base_and_flags_ =
            spot.base << ConsumerPosition::flag_bits_ | kept_flags_of_(own) | ConsumerPosition::published_flags_;
        publish_(spot.count());
    }

    // The published count, as far as line can tell it and as far as wanted needs it.
    // One count for all lines stays in the position, so the consumer looks at its line
    // only when that copy is too small.
    [[nodiscard, gnu::always_inline]] std::uint64_t count_for_(ConsumerPosition& own, LinePlace line,
                                                               std::uint64_t wanted) const noexcept {
        if constexpr (is_count_in_line_) {
            static_cast<void>(own);
            static_cast<void>(wanted);
            return lines_.published_count(line);
        } else {
            if (own.seen_.count < wanted) {
                own.seen_.count = lines_.published_count(line);
                // A look that finds too little changes nothing, so a consumer that waits has no
                // step for the answer.
                if constexpr (is_popped_line_taken) {
                    if (own.seen_.count >= wanted) keep_answer_(own, wanted);
                }
            }
            return own.seen_.count;
        }
    }
    // Keeps the answer of a look that found wanted items: whether the consumer is behind.  It
    // stands until the next look that finds enough.  The position takes a store only when the
    // answer changes.
    [[gnu::always_inline]] static void keep_answer_(ConsumerPosition& own, std::uint64_t wanted) noexcept {
        bool const is_behind = own.seen_.count > wanted + Capacity / 2;
        if (is_behind != is_consumer_behind_(own)) [[unlikely]]
            own.base_and_flags_ ^= ConsumerPosition::was_behind_;
    }
    // The answer of the last look that found enough.
    [[nodiscard, gnu::always_inline]] static bool is_consumer_behind_(ConsumerPosition const& own) noexcept {
        return (own.base_and_flags_ & ConsumerPosition::was_behind_) != 0;
    }

    // Takes the line of a done span, whose last item a single pop took, before the tail gives
    // the line back.  One test leaves the line in two cases:
    //   - The consumer knows that it is behind.
    //   - The ring flags an earlier tail inside the line.  That tail gave the slots before it
    //     back, and the producer can write them again, so no store may touch the whole line.
    //     With 24-byte items in 1536 cells and the positions in registers, a take of the rest
    //     gave single pushes up to about a tenth more, and it made each pop larger.
    [[gnu::always_inline]] void take_popped_line_(ConsumerPosition const& own) noexcept {
        constexpr std::uint64_t is_behind =
            is_count_in_line_ ? ConsumerPosition::may_ask_ : ConsumerPosition::was_behind_;
        constexpr std::uint64_t is_inside = is_tail_flagged_ ? ConsumerPosition::is_tail_inside_ : 0;
        if ((own.base_and_flags_ & (is_behind | is_inside)) == 0) lines_.own_line(own.span_.line());
    }

    // Takes a line that a body of a visit read to its end, in a ring with a count in each line.
    // The store then runs beside the work of the next body.  With 8-byte items in 4096 cells,
    // pushes of 16 or of 64 and the positions in registers, one burst of the stores after the
    // last body cost 1 to 3 % when the consumer did one multiply or four for each item.
    [[gnu::always_inline]] void take_visited_line_(LinePlace line) noexcept {
        if constexpr (is_visited_line_taken && is_count_in_line_) lines_.own_line(line);
    }

    // Takes each line that a batch or a visit of count items read to its end, before the tail
    // gives them back.  The items reach the end of at least one line.  span is the one of the
    // position before the batch or the visit.  A visit runs its bodies before the take, so its
    // caller holds no body for each answer.  The take is a call, so a batch and a visit stay
    // small in their caller, also when they find no item.  It takes no reference to the
    // position, so the compiler can keep the position in registers.
    CRUCIBLE_NOINLINE void take_lines_(Span span, std::size_t count) noexcept {
        LinePlace line = span.line();
        std::uint64_t slot = span.slot();
        if (slot == line_items_) {
            line = line.next();
            slot = 0;
        }
        std::uint64_t lines = (slot + count) / line_items_;
        if (slot != 0) {
            lines_.own_from(line, slot_(slot));
            line = line.next();
            --lines;
        }
        for (; lines != 0; --lines) {
            lines_.own_line(line);
            line = line.next();
        }
    }

    // The free slots of the ring behind head items, for the producer.  It reads the tail again
    // only when its copy shows no free slot.
    [[nodiscard, gnu::always_inline]] std::uint64_t free_slots_(std::uint64_t head) noexcept {
        std::uint64_t const free = room_ - (head - cached_tail_.load());
        if (free == 0) [[unlikely]]
            return room_ - (head - load_tail_());
        return free;
    }

    // A new span for the producer whose span is done, or false when the ring is full.
    [[nodiscard, gnu::always_inline]] bool refill_producer_(ProducerPosition& own) noexcept
        requires(!is_cursor_stepped_alone)
    {
        std::uint64_t const free = free_slots_(own.span_.count());
        if (free == 0) return false;
        own.span_.go_on(free);
        return true;
    }

    // The push of a producer whose span is done, with a look at the room.  It has the stores of a
    // push in its own code.  So no register that lives across its call comes back into the short
    // path of a push, and a function that pushes one item saves none there.
    [[nodiscard, gnu::always_inline]] bool push_after_a_look_(ProducerPosition& own, T const& item) noexcept
        requires is_cursor_stepped_alone
    {
        ProducerSpan span = own.span_;
        std::uint64_t const free = free_slots_(span.count());
        if (free == 0) return false;
        CellPlace const cell = span.take_cell_after_a_look(free);
        own.span_ = span;
        lines_.store_item(cell, item);
        lines_.publish(cell, span.count());
        return true;
    }

    // The span on which a batch of the producer works.  A span that steps its cursor alone is a
    // copy: it stays in registers across the look at the tail and the stores of the items, so the
    // batch does not load the position again.
    using WorkingSpan = std::conditional_t<is_cursor_stepped_alone, ProducerSpan, ProducerSpan&>;

    // A new span for the consumer whose span is done, or false when the ring is empty.
    [[nodiscard, gnu::always_inline]] bool refill_consumer_(ConsumerPosition& own) noexcept {
        if (!own.span_.is_at_line_end()) [[unlikely]]
            return refill_in_line_(own);
        LinePlace const line = own.span_.line().next();
        std::uint64_t const base = (own.base_and_flags_ >> ConsumerPosition::flag_bits_) + line_items_;
        // A line that is done gives its room to the producer, one time.
        if constexpr (is_popped_line_taken) {
            if ((own.base_and_flags_ & ConsumerPosition::is_published_) == 0) [[likely]]
                take_popped_line_(own);
        }
        publish_once_(own, base);
        // One count for all lines changes at each push, and each look takes its line
        // from the producer.  So a consumer that knows an item takes it, and does not
        // look for a full line.
        std::uint64_t const count = count_for_(own, line, is_count_in_line_ ? base + line_items_ : base + 1);
        // A full line: the end of the span is a constant, and the loaded count decides
        // only a branch (the overlap).
        if (count >= base + line_items_) [[likely]] {
            own.span_ = Span::over(line, 0, line_items_);
            own.base_and_flags_ = base << ConsumerPosition::flag_bits_ | ask_ahead_(own, line, base);
            return true;
        }
        if (count <= base) return false;
        own.span_ = Span::over(line, 0, count - base);
        own.base_and_flags_ = base << ConsumerPosition::flag_bits_ | kept_flags_of_(own);
        return true;
    }

    // More slots of the same line for a consumer that took each item that it knew there
    // (the empty edge), or false when the ring is empty.
    [[nodiscard, gnu::always_inline]] bool refill_in_line_(ConsumerPosition& own) noexcept {
        Spot const spot = spot_(own);
        std::uint64_t const tail = spot.count();
        std::uint64_t const count = count_for_(own, spot.line, tail + 1);
        if (count <= tail) {
            publish_once_(own, tail);
            return false;
        }
        std::uint64_t const waiting = count - tail;
        std::uint64_t const left = line_items_ - spot.slot;
        own.span_.grow(waiting < left ? waiting : left);
        own.base_and_flags_ &= ~ConsumerPosition::is_published_;
        return true;
    }

    // The flags that stay when the tail of the position moves.  A refill reads them after
    // its look, so they take no register before it.
    [[nodiscard, gnu::always_inline]] static std::uint64_t kept_flags_of_(ConsumerPosition const& own) noexcept {
        return own.base_and_flags_ & ConsumerPosition::kept_flags_;
    }

    // Asks the cache for the line that lies ahead_ lines later, when a look has seen it
    // full (the lines ahead).  It gives the flags of the position.
    [[nodiscard, gnu::always_inline]] std::uint64_t ask_ahead_(ConsumerPosition const& own, LinePlace line,
                                                               std::uint64_t base) const noexcept {
        std::uint64_t flags = kept_flags_of_(own);
        if constexpr (ahead_ != 0) {
            static_assert(3 * ahead_ < line_count_, "StreamRing: a look ahead stays below one lap");
            bool is_far_line_full = false;
            if constexpr (is_count_in_line_) {
                if (line.template is_each<ahead_>()) [[unlikely]] {
                    std::uint64_t const far_end = base + (2 * ahead_ + 1) * line_items_;
                    if (lines_.published_count(line.after(2 * ahead_)) >= far_end) [[likely]] {
                        flags |= ConsumerPosition::may_ask_;
                    } else {
                        flags &= ~ConsumerPosition::may_ask_;
                    }
                    // The line of the next look.  A look at a line that is not in the
                    // cache holds back each instruction after it.
                    lines_.prefetch(line.after(3 * ahead_));
                }
                is_far_line_full = (flags & ConsumerPosition::may_ask_) != 0;
            } else {
                is_far_line_full = own.seen_.count >= base + (ahead_ + 1) * line_items_;
            }
            if (is_far_line_full) [[likely]]
                lines_.prefetch(line.after(ahead_));
        }
        return flags;
    }

    // Takes at most bound items, line by line, gives them to use, and publishes the
    // tail one time.  With a count in its own line it looks at that count one time, and
    // only when the consumer knows fewer than enough items.  use takes a line, a slot, the
    // count of the items before, and the count of its items.  Complexity: linear in the items.
    template <class Use>
    [[nodiscard, gnu::always_inline]] std::size_t take_(ConsumerPosition& own, std::size_t bound, std::size_t enough,
                                                        Use const& use) noexcept {
        Spot spot = spot_(own);
        std::uint64_t known = spot.count();
        std::size_t taken = 0;
        while (taken < bound) {
            Spot next = spot;
            next.go_on();
            std::uint64_t const at = next.count();
            // What this line can give and the caller can take.  No loaded count is part
            // of it (the overlap).
            std::size_t const part = min_(line_items_ - next.slot, bound - taken);
            if constexpr (is_count_in_line_) {
                if (known < at + part) known = count_for_(own, next.line, at + part);
            } else {
                if (taken == 0) known = count_for_(own, next.line, at + enough);
            }
            if (known < at + part) [[unlikely]] {
                // The line holds fewer items, so they are the last ones that wait.
                if (known <= at) break;
                std::size_t const rest = known - at;
                ::foundation::linear::call_lent(use, next.line, next.slot, taken, rest);
                taken += rest;
                next.slot += rest;
                spot = next;
                break;
            }
            ::foundation::linear::call_lent(use, next.line, next.slot, taken, part);
            taken += part;
            next.slot += part;
            spot = next;
        }
        // With no item taken, the position can still hold single pops that no publish
        // showed.
        if (taken != 0 || (own.base_and_flags_ & ConsumerPosition::is_published_) == 0) settle_(own, spot);
        return taken;
    }

    // The visit in place with three copies of the body (the visit in place).  Complexity: the
    // cost of the bodies.
    template <class Body>
    [[nodiscard, gnu::always_inline]] std::size_t visit_short_(ConsumerPosition& own, Body& body) noexcept {
        Spot spot = spot_(own);
        std::uint64_t const first = spot.count();
        bool const is_at_a_line = spot.slot == line_items_;
        // The visit ends at the end of a line, so the next one starts at a line.
        std::uint64_t const end = first + visit_bound - (visit_lines_ == 0 || is_at_a_line ? 0 : spot.slot);
        std::uint64_t known = known_to_a_visit_(own, spot, end);

        // The first copy of the body reads the rest of a line where an earlier tail stands, the
        // second one each whole line, and the third one the items of a line that is not full.
        if (!is_at_a_line) {
            std::size_t const part =
                visit_lines_ == 0 ? min_(line_items_ - spot.slot, visit_bound) : line_items_ - spot.slot;
            if (known >= first + part) {
                lines_.lend_part(spot.line, slot_(spot.slot), part, body);
                spot.slot += part;
                if (spot.slot == line_items_) take_visited_line_(spot.line);
            }
        }
        // A visit that starts at a line has the count of the next line already.  When that line is
        // not full, a second look at it would take it from the producer one more time.  With no
        // second look, single pushes in 1024 cells go at 610 M items/s and not at 525 (the rate).
        bool const is_next_line_short = is_count_in_line_ && is_at_a_line && known < first + line_items_;
        if constexpr (visit_lines_ != 0) {
            if (spot.slot == line_items_ && !is_next_line_short) {
                std::uint64_t at = spot.count();
                for (;;) {
                    // A step goes on to the next line first, so it needs one line and one count.
                    while (at + line_items_ <= known) {
                        spot.line = spot.line.next();
                        if constexpr (is_visit_asking_) {
                            // The consumer knows each item of the line that it asks for.
                            if (at + (visit_ahead_ + 1) * line_items_ <= known)
                                lines_.prefetch(spot.line.after(visit_ahead_));
                        }
                        lines_.lend_line(spot.line, body);
                        take_visited_line_(spot.line);
                        at += line_items_;
                    }
                    if (!is_count_in_line_ || at == end) break;
                    known = min_(lines_.published_count(spot.line.next()), end);
                    if (known < at + line_items_) break;
                }
                spot.base = at - line_items_;
            }
        } else if (is_count_in_line_ && spot.slot == line_items_ && !is_next_line_short) {
            known = min_(lines_.published_count(spot.line.next()), end);
        }
        Spot next = spot;
        next.go_on();
        if (std::uint64_t const at = next.count(); at < known) {
            lines_.lend_part(next.line, slot_(next.slot), known - at, body);
            next.slot += known - at;
            spot = next;
        }

        std::size_t const taken = spot.count() - first;
        if constexpr (is_visit_taken_at_its_end_) {
            // All items of the visit lie in one line, and it goes on after them: no line ended.
            bool const is_inside_a_line = taken <= spot.slot && spot.slot != line_items_;
            if (taken != 0 && !is_inside_a_line && !is_consumer_behind_(own)) take_lines_(own.span_, taken);
        }
        // With no item taken, the position can still hold single pops that no publish
        // showed.
        if (taken != 0 || (own.base_and_flags_ & ConsumerPosition::is_published_) == 0) settle_(own, spot);
        if (first + taken == end) {
            own.base_and_flags_ |= ConsumerPosition::used_bound_;
        } else {
            own.base_and_flags_ &= ~ConsumerPosition::used_bound_;
        }
        return taken;
    }

    // The count up to which a visit behind spot knows the items, and at most end.  After a
    // visit that used its bound, one look at the last line of the next bound decides for all
    // its lines.
    [[nodiscard, gnu::always_inline]] std::uint64_t known_to_a_visit_(ConsumerPosition& own, Spot spot,
                                                                      std::uint64_t end) const noexcept {
        spot.go_on();
        if constexpr (visit_lines_ > 1) {
            if ((own.base_and_flags_ & ConsumerPosition::used_bound_) != 0 && spot.slot == 0) {
                if (count_for_(own, spot.line.after(visit_lines_ - 1), end) >= end) return end;
            }
        }
        return min_(count_for_(own, spot.line, spot.count() + 1), end);
    }

    // The body of the batch push.
    [[nodiscard, gnu::always_inline]] std::size_t push_batch_(ProducerPosition& own,
                                                              ::foundation::core::View<T const> items) noexcept {
        WorkingSpan span = own.span_;
        std::uint64_t const head = span.count();
        std::uint64_t free = room_ - (head - cached_tail_.load());
        if (free < items.size()) [[unlikely]] {
            free = room_ - (head - load_tail_());
        }
        std::size_t const wanted = items.size() < Capacity ? items.size() : Capacity;
        std::size_t const count = free < wanted ? free : wanted;
        if (count == 0) [[unlikely]]
            return 0;

        LinePlace line = span.line();
        std::uint64_t slot = span.slot();
        std::size_t done = 0;
        auto const publish_line = [&] [[gnu::always_inline]] () noexcept {
            if constexpr (is_count_in_line_) lines_.publish(line, head + done);
        };
        if (slot != line_items_) {
            std::size_t const part = min_(line_items_ - slot, count);
            lines_.store_part(line, slot_(slot), items.prefix_up_to(part));
            done = part;
            slot += part;
            publish_line();
        }
        // The sum tells the compiler that a batch of fewer items than a line has no whole
        // line.  It does not see that count - done cannot wrap, and it would then refuse the
        // copy of a line out of a smaller array.
        while (done + line_items <= count) {
            line = line.next();
            slot = line_items_;
            lines_.store_line(line, whole_line_(items, done));
            done += line_items;
            publish_line();
        }
        if (std::size_t const rest = count - done; rest != 0) {
            line = line.next();
            slot = rest;
            lines_.store_part(line, slot_(0), items.suffix_after(done).prefix_up_to(rest));
            done = count;
            publish_line();
        }
        if constexpr (!is_count_in_line_) lines_.publish(line, head + count);
        span.go_behind(line, slot, count, free - count);
        if constexpr (is_cursor_stepped_alone) own.span_ = span;
        return count;
    }

    // The batch pop into a run.
    [[nodiscard, gnu::always_inline]] std::size_t pop_batch_(ConsumerPosition& own,
                                                             ::foundation::core::View<T> out) noexcept {
        std::size_t const wanted = out.size();
        if constexpr (line_count_ >= 8) {
            // The producer publishes its lines in order, so one look at the last line of
            // the batch decides for all its lines.
            if (wanted > line_items && wanted <= visit_bound) [[likely]] {
                Spot spot = spot_(own);
                spot.go_on();
                std::uint64_t const end = spot.count() + wanted;
                if (count_for_(own, spot.line.after((spot.slot + wanted - 1) / line_items_), end) >= end) [[likely]] {
                    std::size_t done = 0;
                    if (spot.slot != 0) {
                        done = line_items_ - spot.slot;
                        lines_.load_part(spot.line, slot_(spot.slot), out.prefix_up_to(done));
                        spot.line = spot.line.next();
                    }
                    // The batch holds more items than a line here, so the difference needs no
                    // other form.  With the sum of the push, batches of 16 items of 8 bytes
                    // gave 7 % fewer items per second.
                    for (; wanted - done > line_items; done += line_items) {
                        lines_.load_line(spot.line, whole_line_(out, done));
                        spot.line = spot.line.next();
                    }
                    std::size_t const rest = wanted - done;
                    if (rest == line_items) {
                        lines_.load_line(spot.line, whole_line_(out, done));
                    } else {
                        lines_.load_part(spot.line, slot_(0), out.suffix_after(done));
                    }
                    // Each store waits until its line comes, so no store stands between two
                    // loads of the batch.
                    if constexpr (is_batched_line_taken) {
                        if (!is_consumer_behind_(own)) take_lines_(own.span_, wanted);
                    }
                    settle_(own, Spot{.line = spot.line, .slot = rest, .base = end - rest});
                    return wanted;
                }
            }
        }
        std::size_t const bound = wanted < Capacity ? wanted : Capacity;
        auto const load = [this, &out] [[gnu::always_inline]] (LinePlace line, std::uint64_t slot, std::size_t taken,
                                                               std::size_t part) noexcept {
            if (part == line_items) {
                lines_.load_line(line, whole_line_(out, taken));
            } else {
                lines_.load_part(line, slot_(slot), out.suffix_after(taken).prefix_up_to(part));
            }
        };
        return take_(own, bound, bound, load);
    }

    // The count of the items that the producer published, from a count that a tail
    // gave.  With a count in each line it walks from line to line while a line is full.
    [[nodiscard]] std::uint64_t count_from_(std::uint64_t tail) const noexcept {
        LinePlace line = Lines::line_of(tail);
        if constexpr (is_count_in_line_) {
            std::uint64_t end = tail;
            for (std::size_t walked = 0; walked < line_count_; ++walked) {
                std::uint64_t const found = lines_.published_count(line);
                if (found <= end) break;
                end = found;
                if (found % line_items_ != 0) break;
                line = line.next();
            }
            return end;
        } else {
            // A ring that no producer used yet shows the count zero.
            std::uint64_t const found = lines_.published_count(line);
            return found < tail ? tail : found;
        }
    }

    // A fresh acquire load of the tail into the copy of the producer, for a push whose
    // copy says that the ring has too little room.  It is cold and out of line, because
    // a full ring is rare.  It takes no reference to the position, so the compiler can
    // keep the position in registers.
    [[nodiscard]] CRUCIBLE_COLD std::uint64_t load_tail_() noexcept {
        std::uint64_t const tail = tail_.load_acquire();
        cached_tail_.store(tail);
        return tail;
    }

    // The tail and the copy of the producer have a pair of lines each, because a core
    // can fetch the line beside the one that it reads.  Only the holder of the producer
    // role reads and writes the copy, one time for each line.
    alignas(128)::foundation::core::Atomic<std::uint64_t, tail_writer_> tail_{line_items_};
    alignas(128)::foundation::core::RingCell<std::uint64_t> cached_tail_{};
    Lines lines_{};
};

}  // namespace fixy::concurrent
