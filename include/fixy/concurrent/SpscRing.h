#pragma once

// One producer thread is the sole writer of head_ and of the slots in
// [tail, head).  One consumer thread is the sole writer of tail_, and the sole
// reader of those slots.  A second producer or a second consumer corrupts the
// ring, so each door of a side takes the proof of that side (the proofs) and the
// position of that side (the positions).
//
// Positions
//   The position of a side is its own index and its copy of the index of the
//   other side.  It lives with the holder of the side, such as the end of a
//   channel, and not in the ring.  So a push that inlines keeps its position in
//   registers.  Each store of a push takes an entry of the store queue, and that
//   queue limits a producer of small pushes.  On an EPYC 9754 with one producer
//   and one consumer in one L3 group, a position in the ring gave about half of
//   the rate for single pushes with single pops.
//
//   open_producer and open_consumer give the position of a side from the two
//   published indexes.  At rest, the own index of a side equals its published
//   index: a push publishes its head, and each door that takes a
//   ConsumerPosition publishes its tail before it returns.  So a side gives
//   nothing back when it ends, and no path can forget to.  The next holder of the
//   side opens it after the last one ended, with a synchronization between the
//   two, such as the claim of a role of fixy/concurrent/PermissionedChannel.h.
//   Its load then sees the last publish.
//
//   A consumer that defers the publish of its tail holds a DeferredPosition.  Its
//   own tail can lie ahead of the published one, so no door builds such a
//   position from a ring: it starts at zero with the ring, and it stays beside
//   the ring for the life of the ring.
//
// Caches
//   Each side keeps the last value of the index of the other side that it
//   loaded, in its position.  A push reads the tail of the consumer only when the
//   cached tail says that the ring is full, and a pop reads the head of the
//   producer only when the cached head says that the ring is empty.  So while the
//   ring has room and items, a push and a pop move only the line of their own
//   index and the lines of the cells between the two cores.  A cache is never
//   ahead of the index that it copies, because each index only grows, so a stale
//   cache can only report less room or fewer items than the ring holds.  A side
//   reports a full ring or an empty ring only after a fresh acquire load of the
//   index of the other side.
//
// Reloads
//   The two reloads of a cache sit in different places, because their
//   common cases differ.  A producer finds the ring full only when the
//   consumer falls behind by Capacity items, which is rare.  So the reload
//   of the tail is a cold function out of line, and a push with room holds
//   no call.  The function gives the tail and takes no reference to the
//   position, because a position whose address leaves the push does not stay
//   in registers.  A consumer that waits for an item spins on a pop that finds
//   the ring empty, so for that consumer the empty pop is the common case.
//   The reload of the head is thus in line, with no branch hint, and the
//   empty pop of a spin holds no call.  A cold call there puts a far jump,
//   a call and two spills on each empty pop.  In a probe of paced items on
//   one L3 cache, that call raises the one-way latency of an item from 30 to
//   40 ns to 60 to 70 ns, at the same rate of items.
//   test/shape/check_spsc_pop.py refuses a call on the empty pop of a spin.
//
// Own index
//   Each side reads its own index in its position, and no door loads the
//   published index of its own side.  The other side polls the published index,
//   so each load of that line by its writer can wait for a transfer of the line.
//   The own index is a wide count (the wide counter of fixy/Mutation.h): it
//   starts at the published index, and each step adds at least one cell and at
//   most Capacity cells.  The ring takes at most 2^32 cells (WideStepBound), so
//   a step of the own index is one add with no compare.
//
// Proofs
//   Owner is the class that makes the proof of each side, so each ring names
//   one.  Each push takes the SoleWriterProof of the producer
//   (foundation/SoleWriterProof.h), and each pop, publish and query of the
//   consumer takes the SoleWriterProof of the consumer.  Only Owner makes a
//   proof, and the ring has no door without one: the type proves the one
//   writer of each side, at compile time.  So a publish loads nothing from
//   the published index, and the type of the own index proves the order of
//   the step, so the publish holds no compare
//   (advance_sole_writer_by_wide_step).  A publish that loaded the published
//   index for a check of a second writer would wait for the line that the
//   other side polls.  Near empty, the consumer polls the head, and in the
//   scaling bench that load missed on nearly each push.  The single doors
//   always inline into their caller.  In the producer loop of the scaling
//   bench, GCC kept the push as an out-of-line call, and that call decreased
//   the throughput in one L3 cache by approximately 14%.
//
// Deferred tail
//   try_pop_deferred_proven moves only the own tail of a DeferredPosition.  The
//   position also keeps the tail of the last publish, so the distance of the two
//   is the count of the deferred pops.  The pop that makes the count reach or pass
//   its Interval publishes the tail with one release store, and publish_tail_proven
//   publishes it at any time.  The producer sees the free cells of a pop only
//   after the publish of the tail.  When the ring is full, a pop with a publish
//   moves the line of the tail two times, and the push after it reads that line
//   again.  So a consumer that pops a full ring publishes one time for each
//   Interval pops, and the producer then reads the line of the tail one time for
//   Interval free cells.  This is the batch update of the read index of
//   MCRingBuffer (Lee, Bu and Chandranmenon, 2010).  A snapshot reads the
//   published tail, so it counts the deferred pops as items of the ring.  The
//   doors that defer take no ConsumerPosition, and the other pops take no
//   DeferredPosition, so no consumer mixes the two.  The ring tells its consumer
//   whether a pop waits for its publish (has_deferred_pops_proven), and whether
//   a pop gives an item (has_item_proven).  So a consumer that wakes a parked
//   producer wakes it only after a publish, and one that parks publishes first.
//   try_pop_batch_deferred_proven is the batch form.  It counts each of its
//   items as a deferred pop, and it never publishes, so its caller publishes.
//   It takes the items that the cached head shows, and it reads the head only
//   when the cached head shows no item.  So a row of batches reads the head one
//   time for all the items that one read found.
//
//   A pop with no publish stores one word, its own tail.  A count that each pop raises is a
//   load, a step and a store of one word, and each pop then waits for the store of the pop
//   before it.  So no holder of a DeferredPosition counts pops in a word of its own: it keeps
//   the position of a start, and it takes the distance (next_position_proven).  A merge of seven
//   producers in one L3 group of an EPYC 9754 gives 480 million items a second in that form, and
//   430 million with two such counts.
//
// Start of a position
//   The core compares the low 12 bits of the address of a load with those of the stores before
//   it.  When they are equal, the load waits, also when the two addresses lie in two pages.  A
//   deferred pop stores words of its position, and the next pop loads the words of its holder,
//   such as the cursor of a merge.  Such words stand at the start of their lines, and a holder on
//   the stack lies at another place in each run.  With the own tail at the start of the position,
//   21 of 100 runs of a merge of seven producers had such a pair.  They lost 3 to 5 %, and five of
//   them lost 17 to 40 %.  No other run lost so much.
//
//   So the first word of a DeferredPosition is one that no pop stores, and a holder keeps the
//   words that each pop loads in the first 8 bytes of their lines.  No load and no store of the
//   two then have the same low bits, wherever the two objects lie.  In that form, 44 of 200 runs
//   had the two objects at such places, and they lost nothing.
//
// Lines ahead
//   In a full ring, the cells of the next pops lie in the cache of the producer, which wrote
//   them one turn of the ring before.  The prefetcher of the core brings only some of these
//   lines in time.  So a pop of the first item of a line often waited for its line, for 40 to
//   50 ns on an EPYC 9754.
//
//   try_pop_deferred_proven of LinesAhead::by_request asks for the lines itself, in the pop
//   that publishes the tail.  It asks for the cells of one Interval, and these cells start one
//   Interval after the next item.  So each line has the time of Interval pops to arrive, and
//   the next publish asks for the lines after them.  A pop with no publish has no new
//   instruction.
//     - The pop asks only when the cached head shows visit_bound items or more, and each cell
//       that the last of these lines can touch.  The Interval holds as many cells as a line can
//       touch, so the first line touches no cell that the consumer gave back.  So the producer
//       writes no cell of a line that the pop asks for.
//     - So a message, a burst and a stream ask for nothing, because the ring holds fewer items
//       there.  With a lower bound, only some publishes of a stream asked, and the pop of a
//       stream was 1.6 % slower.
//     - An Interval of more than ahead_bytes asks for nothing, so no pop runs a long row of
//       requests.
//
// Rest of a stream
//   A consumer that is faster than its producer uses up its cached head again and again.
//   Each reload takes the line of the head from the producer, so the next push waits until
//   the line comes back.  The reload then gives one line of cells, or no item, and both
//   sides pay for two ways of the line of the head for about 12 items.  So a faster pop can
//   give a slower stream.
//
//   try_pop_deferred_proven of a StreamRest rests before such a reload: it pauses one time for
//   each items_for_a_pause items that the last reload gave.  The next reload then gives more
//   items, and the line of the head moves rarely.  The rest is shorter than the time in
//   which these items came, so the consumer keeps the rate of the producer.
//     - Only the consumer of this ring alone rests.  A consumer of some rings reads the
//       other ones in that time (fixy/concurrent/MergeRing.h).  Its position says which of
//       the two it is (ConsumerReads).
//     - A reload of items_for_a_pause items or more starts a stream.  A long burst is a stream too.
//     - A consumer that waits ends the stream: an empty answer with no deferred pop is the second
//       one in a row, or the first one after a pop that published the tail.  Inside a stream an
//       empty answer comes alone.
//     - Each later reload of so many items gives a rest.  The first one does not, because in a
//       short burst the next items are the last ones, and they would wait for the rest.
//     - A reload of fewer items gives no rest.  So the items of a slow producer arrive as fast as
//       with no rest.
//     - One rest belongs to one reload.  So the end of a stream costs one rest, and the pop
//       after an empty answer reads the head at once.
//     - A reload of more than visit_bound items says that the producer is far ahead.  One
//       way of the line then serves many items, so the consumer does not rest.
//
//   A pop that finds its item in the cached head has no new instruction.  The position holds
//   the stream in one word, which is zero outside of a stream.  So a reload has one test of
//   that word before it, and one test after it, whether it gave a long run.  The
//   pop of a consumer that waits has the first test alone, and it writes nothing for the rest.
//   A short run writes nothing either, because a push and a pop of one thread, or a message,
//   reload the head on each pop.  A batch and a visit take all the items that one reload shows,
//   and they do not rest.
//
//   The rows of bench/bench_merge_pair.cpp hold both sides of this rule: the rate of a
//   stream, and the time of a message, of a burst and of an empty pop.  On an EPYC 9754 in one
//   L3 group, the rest takes a pop of a stream from 8.3 to 6.1 ns, and a push from 10.2 to
//   7.9 ns.
//
// Cells of a stream
//   A reload waits for the line of the head.  In a stream the core predicts that an item comes,
//   and it loads the cell of that item in the same time.  But the producer still writes that
//   line of cells, so the early load takes the line from it, and the next push waits.
//
//   So in a stream of a StreamRest, the pop computes its position from the loaded head: the head
//   less the items that the reload found.  This is the own tail, but the core can start the load
//   of the cell only when it has the head.  A burst of 64 items takes 1,010 ns with the early load
//   on one pair of cores of an L3 group of an EPYC 9754, and 890 ns without it.  A pop outside of
//   a stream keeps the early load, because it gives a single message 29 ns sooner.
//
// Visit in place
//   A visit lends the oldest items to a body in their cells, with no copy.
//   try_visit_proven publishes the tail after the body returned.
//   try_visit_deferred_proven counts its items as deferred pops, so its caller
//   publishes.  The tail moves only after the body returns, so the producer
//   writes no cell that the body reads.  A body that stores the View does not
//   compile (SpscRunBody).
//
//   A visit calls the body one time, with one View.  The View ends at the end
//   of the cells, so a visit of items that wrap gives the items up to that end,
//   and the next visit gives the rest.
//
//   A visit lends at most visit_bound items: a quarter of the cells, at least
//   one item and at most 256.  The producer sees none of those cells as free
//   before the body returns.  So the producer of a full ring waits at most for
//   one body over visit_bound items, and no item is lost while it waits.
//
//   The body reads the lines of the producer with no copy between.  The copy of
//   a batch pop, its loop and the read of the copy take about 25 instructions
//   for each line of cells in the bench of the merge consumer.  The window of
//   the core then holds few lines, and few misses on the lines of the producer
//   overlap.
//
// Pop inside a visit
//   A visit moves the position of the consumer only after its body returned.  So a
//   pop of the body from the same ring takes the items of the visit a second time.
//   The end of the visit then moves the tail over them again, past the head, and
//   the next visits give cells that no push wrote.
//   So no body of a visit reaches such a pop:
//     - A body that reaches the ring, a position of its consumer or an erased
//       object does not compile (SpscRunBody).
//     - A position in static or thread storage does not compile, because a body
//       with no capture reaches it.  A position states loan_key_mark{}
//       (foundation/core/LoanKeyTrait.h) for this.
//   One way stays open: a program can give the address of a position to a function
//   that keeps it in static storage as a pointer to void, and no type sees that.
//   The author of such code calls no pop behind that address in a body of a visit.
//
// Choice of the capacity
//   A ring whose cells take as many bytes as the first cache of a core, or more,
//   costs more for each item of a visit and of a batch.  On an EPYC 9754 the first
//   cache has 32 KB.  With items of 8 and of 16 bytes, a ring of 32 or 64 KB takes
//   1.8 to 2.6 times as long for an item as a ring of 16 KB, and a ring of 8 KB
//   takes as long as one of 16 KB.  Single pops do not follow this: they take 0.64
//   to 0.83 of the time in the larger rings.  So give a ring that serves visits or
//   batches the smallest capacity that holds a burst of its producer.
//
// Trip
//   In a trip, each side waits for one item and answers with one item.  The numbers
//   are from pairs of cores in one L3 group of an EPYC 9754, for the positions of
//   this ring against positions in the ring.  With a pause after each empty pop and
//   answers that take a fixed time, a trip took 174 ns against 129 ns.  A pause takes
//   about 29 ns, so each side can win or lose whole pauses at the same place of each
//   trip, and that row shows the place.  With answers of changing length whose work
//   starts from the item, a trip took 232 ns against 238 ns.  When that work does not
//   need the item, the core does it ahead, and a trip took 167 ns against 172 ns.  With
//   no pause this ring is slower: 275 ns against 261 ns, and 236 ns against 221 ns.  The
//   row "spsc trip" of bench/bench_thread_scaling.cpp has a pause and answers whose work
//   starts from the item.
//
// Empty lines
//   One empty line lies after the published head and one after the published
//   tail.  The line after the head is necessary: without it, single pops against
//   single pushes keep 0.46 of their rate, and visits of single pushes 0.74.  The
//   line after the tail is a trade.  It gives 18% at single pops, and it costs
//   10 to 17% at visits of pushes of 8 to 64 items.  The measure is one producer
//   and one consumer in one L3 group of an EPYC 9754, with items of eight bytes.
//   Its best gain is as large as its worst loss, so the ring keeps it.  An open
//   point is a ring that serves only merges and larger items, where a visit
//   counts more than a single pop.  The check file of this header states the
//   offsets of the lines.  Two cores with one word each show no such loss at 64
//   bytes (bench/bench_line_interference.cpp), so the base keeps 64 bytes as the
//   distance of two shared words.
//
// Start of a page
//   With items of at most 8 bytes, single pushes are slow when the published head is the
//   first line of a page of 4 KB.  At such a place the prefetcher of the second cache of the
//   producer takes nearly each next line of cells as a shared copy.  The store into that line
//   then needs a second trip to the other core, and the store queue stays full.  Why the
//   start of a page wakes that prefetcher is not known, and the size of the page has no
//   part in it.
//
//   Many blocks of the base allocator start at a page: about 1 of 6 for a ring of 256 cells of
//   8 bytes, 1 of 2 for one of 1024 cells, and each block for 2048 cells or more.  So a ring of
//   such items puts its tail first, and its head stands two lines after its start.  No block
//   of more than 896 bytes starts two lines before a page, so the head of such a ring in a Box
//   never stands at that place.  A ring inside a larger object still can.
//
//   The numbers are single pushes of 8 bytes between two cores of one L3 group of an EPYC
//   9754, in M items/s, with the head first and with the tail first:
//     - 1024 cells in a block that starts at a page: 115 and 203 with single pops, 92 and 138
//       with visits.
//     - 256 cells at the start of a page: 85 and 185 with single pops, 88 and 137 with visits.
//     - 64 cells, and pushes of 16 or 64 items: level.
//   The four trips with work of changing length differ by less than 1 % between the two orders.
//
//   Larger items keep the head first, because no other order gains without a loss.  Three
//   builds with different alignment of the code gave these numbers for 1024 cells of 16 bytes
//   in a block that starts at a page.  Two empty lines before the head gain 5 to 8 % for
//   visits of single pushes and 1 to 4 % for single pops.  They lose 12 to 18 % of the batches
//   in one of the builds, and up to 7 % of the visits of pushes of 64 items.  At 24 bytes the
//   start of a page is the fastest place for single pops.  At 32 bytes the tail first loses a
//   tenth of the visits of single pushes.

#include <fixy/Mutation.h>
#include <fixy/concurrent/RingValue.h>

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/WaitReach.h>
#include <foundation/os/WaitBudget.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// The claims the carriers in this header make that no lattice grades.
// foundation/diag/RowHash.h folds each identity, so every carrier here
// takes a cache slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct spsc_ring;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The roles of the two proofs of the one writer of a ring (the proofs).
struct SpscProducerRole final {};
struct SpscConsumerRole final {};

// What a consumer that defers its tail reads (the rest of a stream): some rings, such as the
// lanes of a merge, or one ring alone.  It takes a whole word, so a position has no padding.
enum class ConsumerReads : std::uint64_t {
    some_rings,
    one_ring,
};

// Whether a pop holds the code of a rest: never, or for a consumer that can read one ring
// alone.  The position then decides.
enum class StreamRest : std::uint8_t {
    never,
    of_one_ring,
};

// Who brings the lines of the next cells of a deep ring to the consumer (the lines ahead): the
// prefetcher of the core alone, or also a request of the pop that publishes the tail.
enum class LinesAhead : std::uint8_t {
    by_the_core,
    by_request,
};

namespace detail {

// The body of a visit of a ring (the visit in place): the body of a lent run of
// cells that reaches no way to a pop of the same ring (the pop inside a visit).
// It reaches no writer of the ring and no writer of a position of its consumer.
// It also reaches no erased object, such as a pointer to void or a CallRef,
// because no gate sees what stands behind it (foundation/core/Frame.h).
// It reaches no context that can wait (foundation/effects/WaitReach.h): the consumer
// holds the places of the items until the body returns, so a body that waits for the
// producer can wait for a thread that waits for these places.
// Positions are the types of the positions with which a consumer pops.  A ring
// that holds the position of its consumer, such as a MergeRing, names none.  The
// concept judges the body alone, and the value of the ring passes RingLendValue
// of foundation/core/RingCells.h.
template <class Body, class T, class Ring, class... Positions>
concept SpscRunBody =
    ::foundation::core::CellRunBody<Body, T> && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, Ring>
    && (::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, Positions> && ...)
    && ::foundation::core::ReachesNoErasedObject<Body> && ::foundation::effects::ReachesNoWaitContext<Body>;

// The bytes after the cells of a ring to the end of their last line, so the
// ring holds no padding byte.
template <std::size_t Bytes>
struct SpscCellsTail final {
    ::foundation::core::FixedArray<std::uint8_t, Bytes> const bytes{};
};

// The cells end at the end of a line, so no byte follows them.
template <>
struct SpscCellsTail<0> final {};

// True for an item so small that its ring puts the published tail before the published
// head (the start of a page).
template <class T>
inline constexpr bool is_tail_first = sizeof(T) <= 8;

// The two published indexes of a ring, each with the empty line after it (the empty
// lines).  No side reads or writes such a line.
template <class HeadWriter, class TailWriter, bool IsTailFirst>
struct SpscIndexes {
    ::fixy::AtomicMonotonic<std::uint64_t, HeadWriter> head_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, HeadWriter>(0);
    alignas(64)::foundation::core::FixedArray<std::uint8_t, 64> const line_after_head_{};
    ::fixy::AtomicMonotonic<std::uint64_t, TailWriter> tail_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, TailWriter>(0);
    alignas(64)::foundation::core::FixedArray<std::uint8_t, 64> const line_after_tail_{};
};
template <class HeadWriter, class TailWriter>
struct SpscIndexes<HeadWriter, TailWriter, true> {
    ::fixy::AtomicMonotonic<std::uint64_t, TailWriter> tail_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, TailWriter>(0);
    alignas(64)::foundation::core::FixedArray<std::uint8_t, 64> const line_after_tail_{};
    ::fixy::AtomicMonotonic<std::uint64_t, HeadWriter> head_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, HeadWriter>(0);
    alignas(64)::foundation::core::FixedArray<std::uint8_t, 64> const line_after_head_{};
};

}  // namespace detail

// Capacity is at least one cell and at most 2^32 cells (WideStepBound of
// fixy/Mutation.h), so the own index of each side is a wide count.  Owner is
// a class, the one maker of the proofs (the proofs).
template <RingValue T, std::size_t Capacity, class Owner>
    requires ::fixy::WideStepBound<Capacity> && std::is_class_v<Owner>
class SpscRing : public ::foundation::Pinned<SpscRing<T, Capacity, Owner>>,
                 detail::SpscIndexes<::fixy::SoleWriterProof<SpscRing<T, Capacity, Owner>, SpscProducerRole>,
                                     ::fixy::SoleWriterProof<SpscRing<T, Capacity, Owner>, SpscConsumerRole>,
                                     detail::is_tail_first<T>> {
public:
    using value_type = T;
    static constexpr std::size_t channel_capacity = Capacity;
    // The most items that wait in the ring at one time.
    static constexpr std::size_t most_items = Capacity;
    using row_discipline = ::fixy::row_discipline::spsc_ring;
    using row_payload = T;
    using owner_type = Owner;
    // The proofs of the two sides, which only Owner makes (the proofs).
    using producer_proof = ::fixy::SoleWriterProof<Owner, SpscProducerRole>;
    using consumer_proof = ::fixy::SoleWriterProof<Owner, SpscConsumerRole>;
    // The most items that one visit in place lends (the visit in place).
    static constexpr std::size_t visit_bound = Capacity / 4 == 0 ? 1 : Capacity / 4 > 256 ? 256 : Capacity / 4;
    // The facts of the ring as a part that holds items (foundation/alloc/PlaceFacts.h).  A push of a
    // full ring leaves its item with the producer.  The consumer holds back the items that a visit
    // lends to its body.  An owner that defers the publish of its pops counts them in its own facts.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ::foundation::alloc::PlaceFacts{
            .places = ::foundation::core::ElementCount{most_items},
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
            .held_by_ender = ::foundation::core::ElementCount{visit_bound},
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    // The items of the last reload for one pause of a rest (the rest of a stream).
    static constexpr std::uint64_t items_for_a_pause = 8;
    // The most bytes of cells that one publish asks for: 16 lines (the lines ahead).
    static constexpr std::size_t ahead_bytes = 1024;

    static_assert(std::has_single_bit(Capacity), "fixy::concurrent::SpscRing<T, Capacity>: Capacity must be a power "
                                                 "of two.  The position-to-slot map is a bitwise AND with "
                                                 "Capacity - 1, which is the index modulo Capacity only when "
                                                 "Capacity is a power of two.");

private:
    using cell_index = ::foundation::core::Index<Capacity>;
    using cells_type = ::foundation::core::RingCells<T, Capacity>;

    // The cell of a position: its low bits, with one and and no compare.
    [[nodiscard]] static constexpr cell_index cell_of_(std::uint64_t position) noexcept {
        return cell_index::mask(static_cast<std::size_t>(position));
    }

public:
    // The position of the one producer (the positions): its own head, and its
    // copy of the tail.  Only the ring makes one, for the holder of the proof
    // of the producer, and it moves with that holder.
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]] ProducerPosition final {
        ::fixy::WideMonotonic<Capacity> own_head_;
        ::fixy::Monotonic<std::uint64_t> cached_tail_;

        ProducerPosition(std::uint64_t head, std::uint64_t tail) noexcept
            : own_head_{::fixy::mint_wide_monotonic<Capacity>(::fixy::WideStart::check_below_limit(head))},
              cached_tail_{::fixy::mint_monotonic<std::uint64_t>(tail)} {}
        friend class SpscRing;

    public:
        ProducerPosition(ProducerPosition const&) = delete("a ring has one producer, and a copy of its position is a "
                                                           "second");
        ProducerPosition&
        operator=(ProducerPosition const&) = delete("a ring has one producer, and a copy of its position is a second");
        ProducerPosition(ProducerPosition&& from) noexcept
            : own_head_{from.own_head_},
              cached_tail_{::fixy::mint_monotonic<std::uint64_t>(
                  ::foundation::core::detail::take_word_alone(from.cached_tail_.get()))} {}
        ProducerPosition& operator=(ProducerPosition&&) = delete("a position belongs to one ring for its life");
        ~ProducerPosition() = default;

        // Gives the position to the next holder of the side.  A live position shows at
        // most Capacity items between its head and its copy of the tail.  This one shows
        // more after the call, so is_given_away() finds it.
        [[nodiscard]] ProducerPosition hand_over(producer_proof const& /*proof*/) noexcept {
            ProducerPosition next{own_head_.get(), cached_tail_.get()};
            cached_tail_.advance(own_head_.get() + 1);
            return next;
        }

        // True for a position that hand_over gave away.  Each live position with room
        // fails the first test, which a push makes too, so a push that finds room pays
        // nothing for it.
        [[nodiscard]] bool is_given_away() const noexcept {
            std::uint64_t const items = own_head_.get() - cached_tail_.get();
            if (items >= Capacity) [[unlikely]] {
                return items > Capacity;
            }
            return false;
        }
    };

    // The position of the one consumer (the positions): its own tail and its copy
    // of the head.  Each door that takes it publishes the tail before it returns,
    // so the published tail is always the tail of the position.  The next
    // consumer can then start from the published tail on each path.  No object of
    // static or thread storage holds it (the pop inside a visit).
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]][[= ::foundation::core::loan_key_mark{}]]
        ConsumerPosition final {
        ::fixy::WideMonotonic<Capacity> own_tail_;
        ::fixy::Monotonic<std::uint64_t> cached_head_;

        ConsumerPosition(std::uint64_t tail, std::uint64_t head) noexcept
            : own_tail_{::fixy::mint_wide_monotonic<Capacity>(::fixy::WideStart::check_below_limit(tail))},
              cached_head_{::fixy::mint_monotonic<std::uint64_t>(head)} {}
        friend class SpscRing;

    public:
        ConsumerPosition(ConsumerPosition const&) = delete("a ring has one consumer, and a copy of its position is a "
                                                           "second");
        ConsumerPosition&
        operator=(ConsumerPosition const&) = delete("a ring has one consumer, and a copy of its position is a second");
        // A step of a session pops before it moves the position, so its two words are
        // in registers at the move, and the move loads nothing.
        ConsumerPosition(ConsumerPosition&&) noexcept = default;
        ConsumerPosition& operator=(ConsumerPosition&&) = delete("a position belongs to one ring for its life");
        ~ConsumerPosition() = default;
    };

    // The position of a consumer that defers the publish of its tail (the
    // deferred tail): the consumer of some lanes, each with a ring of its own.
    // Its own tail can lie ahead of the published tail by the count of its
    // deferred pops, so no consumer can start from the published tail after it.
    // The position therefore stays beside its ring for the life of the ring, and
    // it starts at zero with the ring.  It does not move or copy, and no door
    // builds one from a ring.  No object of static or thread storage holds it
    // (the pop inside a visit).
    class[[= ::foundation::transfer::not_shareable{}]][[= ::foundation::core::loan_key_mark{}]] DeferredPosition final
        : ::foundation::Pinned<DeferredPosition> {
        // The first word of the position is the one that no pop stores (the start of a position).
        ConsumerReads const reads_ = ConsumerReads::some_rings;
        ::fixy::WideMonotonic<Capacity> own_tail_ = ::fixy::mint_wide_monotonic<Capacity>();
        ::fixy::Monotonic<std::uint64_t> cached_head_ = ::fixy::mint_monotonic<std::uint64_t>(0);
        // The tail of the last publish.
        ::fixy::Monotonic<std::uint64_t> published_tail_ = ::fixy::mint_monotonic<std::uint64_t>(0);
        // The stream of the consumer in one word, so a reload has one test for all of it (the rest
        // of a stream).  The word is zero outside of a stream, and always for a consumer that reads
        // some rings.  In a stream it is one more than the pauses before the next reload.
        std::uint64_t stream_ = 0;
        friend class SpscRing;

        // True when a pop moved the own tail since the last publish.
        [[nodiscard, gnu::always_inline]] bool has_deferred_pops_() const noexcept {
            return own_tail_.get() != published_tail_.get();
        }
        // Starts a stream, after its first reload of items_for_a_pause items or more.
        [[gnu::always_inline]] void start_stream_() noexcept {
            if (reads_ == ConsumerReads::one_ring) stream_ = 1;
        }

        // Plans the rest of a stream, after a later reload of so many items.
        [[gnu::always_inline]] void plan_rest_(std::uint64_t items) noexcept {
            if (items <= visit_bound) stream_ = 1 + items / items_for_a_pause;
        }

        // Makes the pauses of the rest.  The stream goes on.
        [[gnu::always_inline]] void take_rest_() noexcept {
            for (std::uint64_t left = stream_; left != 1; --left)
                CRUCIBLE_SPIN_PAUSE;
            stream_ = 1;
        }

    public:
        DeferredPosition() noexcept = default;
        explicit DeferredPosition(ConsumerReads reads) noexcept : reads_{reads} {}
    };

    SpscRing() noexcept = default;

    // The position of a producer that opens (the positions).  The producer
    // before it published each of its pushes, so the published head is the head
    // of the new one.  The claim of the role orders the two, so the relaxed read of
    // the own index sees the last publish.  The acquire load of the tail orders the
    // reads of the consumer before the pushes into the cells that it freed.
    [[nodiscard]] ProducerPosition open_producer(producer_proof const& /*proof*/) const noexcept {
        std::uint64_t const tail = tail_.get();
        return ProducerPosition{head_.peek_relaxed(prove_head_writer_()), tail};
    }

    // The position of a consumer that opens (the positions).  The consumer before
    // it published each of its pops, so the published tail is the tail of the new
    // one, and the claim of the role orders the two.  The copy of the head starts at
    // the tail, so the first pop loads the head.
    [[nodiscard]] ConsumerPosition open_consumer(consumer_proof const& /*proof*/) const noexcept {
        std::uint64_t const tail = tail_.peek_relaxed(prove_tail_writer_());
        return ConsumerPosition{tail, tail};
    }

    // The end of the consumer that the proof names.  Each of its pops published the
    // tail, so nothing is left to publish.  A holder of the ring of a wire calls it for
    // each layout (fixy/concurrent/WireRing.h).
    void end_consumer_proven(consumer_proof const& /*proof*/, ConsumerPosition&& /*own*/) noexcept {}

    // The push of the one producer that the proof names.  The cell of
    // position h is free once h - t < Capacity holds: the consumer last read
    // that cell at tail position h - Capacity and has moved past it.  So the
    // cells of h and t are never one cell while both are in flight, and the
    // plain cell write races with nothing.  The cached tail is at most the
    // tail, so the test on the cached tail implies the test on the tail (the
    // caches).
    [[nodiscard]] CRUCIBLE_HOT bool try_push_proven(producer_proof const& /*proof*/, ProducerPosition& own,
                                                    const T& item) noexcept {
        const std::uint64_t h = own.own_head_.get();
        if (h - own.cached_tail_.get() >= Capacity) [[unlikely]] {
            own.cached_tail_.advance(load_tail_());
            if (h - own.cached_tail_.get() >= Capacity) return false;
        }
        // The own head steps before the store of the item, and the publish takes a
        // copy in a register.  The compiler cannot know that the cell and the
        // position are two places, so a read of the position after the store of the
        // item would load it again.
        ::fixy::WideMonotonic<Capacity> head = own.own_head_;
        own.own_head_.advance(::fixy::WideStep<Capacity>::one());
        cells_.store(cell_of_(h), item);
        head_.advance_sole_writer_by_wide_step(prove_head_writer_(), head, ::fixy::WideStep<Capacity>::one());
        return true;
    }

    // The oldest item, or no value when the ring is empty, for the one
    // consumer that the proof names.  The cached head is at least the tail,
    // and the compare is ordered, so a cache at or behind the tail reads the
    // head again.  The acquire load that gave the cached head synchronizes
    // with the release of the producer that published the cell, so the cell
    // read below sees the item.  The reload of the head is in line and the
    // test has no branch hint: for a consumer that spins, the empty pop is the
    // common case (the reloads).
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T> try_pop_proven(consumer_proof const& /*proof*/,
                                                                            ConsumerPosition& own) noexcept {
        const std::uint64_t t = own.own_tail_.get();
        if (own.cached_head_.get() <= t) {
            if (items_after_head_load_(own) == 0) return ::foundation::core::none;
        }
        const T result = cells_.load(cell_of_(t));
        tail_.advance_sole_writer_by_wide_step(prove_tail_writer_(), own.own_tail_, ::fixy::WideStep<Capacity>::one());
        return ::foundation::core::Option<T>::some(result);
    }

    // The pop of the deferred tail.  It reads the cell as try_pop_proven
    // does, and it moves only the copy of the tail.  It publishes the tail
    // when the count of the deferred pops reaches Interval or passes it, so
    // the producer waits for at most Interval - 1 pops that the consumer
    // took.  A count passes Interval only after pops with a larger Interval.
    // An Interval of 1 publishes at each pop, as try_pop_proven does.  Each
    // publish stores the tail from the copy, and it loads nothing from the
    // published tail.  The reload of the head is in line, with no branch hint,
    // as in try_pop_proven (the reloads).  With a Rest of one ring, the consumer
    // of this ring alone rests before it in a stream (the rest of a stream).
    // With an Ahead by request, the publish asks for the cells of later pops
    // (the lines ahead).
    template <std::size_t Interval, StreamRest Rest = StreamRest::never, LinesAhead Ahead = LinesAhead::by_the_core>
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T> try_pop_deferred_proven(consumer_proof const& /*proof*/,
                                                                                     DeferredPosition& own) noexcept {
        static_assert(Interval > 0 && Interval <= Capacity,
                      "fixy::concurrent::SpscRing::try_pop_deferred_proven: the interval of the publish is at least "
                      "one pop and at most the capacity.  A larger interval would hold free cells of a full ring "
                      "until the ring is empty.");
        std::uint64_t t = own.own_tail_.get();
        if (own.cached_head_.get() <= t) {
            if constexpr (Rest == StreamRest::of_one_ring) {
                if (own.stream_ != 0) [[unlikely]]
                    return pop_in_a_stream_<Interval, Ahead>(own);
            }
            const std::uint64_t items = items_after_head_load_(own);
            if (items == 0) return ::foundation::core::none;
            if constexpr (Rest == StreamRest::of_one_ring) {
                if (items >= items_for_a_pause) own.start_stream_();
            }
            // The acquire load of the head ends what the compiler knows about the position, so it
            // reads the tail again for the step below.  With the read here, the pop has one copy of
            // the tail, and a pop from the cached head has no jump to join the two.
            t = own.own_tail_.get();
        }
        return take_item_at_<Interval, Ahead>(own, t);
    }

    // The batch pop of the deferred tail, into the run of a frame.  It takes at
    // most the items that the cached head shows, and it reads the head again
    // only when the cached head shows no item.  So a count below the run does
    // not say that the ring is empty, and only the count zero of a run with
    // room does.  It moves only the copy of the tail, and it counts its items
    // as deferred pops, so the producer sees no cell before the consumer runs
    // publish_tail_proven.  Complexity: linear in the items.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    [[nodiscard, gnu::hot]] std::size_t
    try_pop_batch_deferred_proven(consumer_proof const& /*proof*/, DeferredPosition& own,
                                  ::foundation::core::ViewMut<T, Brand, Extent> out) noexcept {
        const ::foundation::core::View<T> run{::foundation::core::detail::run_of_(out)};
        if (run.size() == 0) [[unlikely]]
            return 0;
        const std::uint64_t t = own.own_tail_.get();
        std::uint64_t available = own.cached_head_.get() - t;
        if (available == 0) {
            available = items_after_head_load_(own);
            if (available == 0) return 0;
        }
        const std::size_t count = available < run.size() ? available : run.size();
        // The check of the step comes before the copy, as in the batch push.
        const auto step = ::fixy::WideStep<Capacity>::check_within_bound(count);
        cells_.load_run(cell_of_(t), run.prefix_up_to(count));
        own.own_tail_.advance(step);
        return count;
    }

    // Lends the oldest items to body in their cells, publishes the tail after the
    // body returned, and gives the count of the items (the visit in place).  Only
    // the count zero says that the ring is empty.  Complexity: the cost of body.
    template <class Body>
        requires ::foundation::core::RingLendValue<T>
              && detail::SpscRunBody<Body, T, SpscRing, ConsumerPosition, DeferredPosition>
    [[nodiscard, gnu::always_inline]] std::size_t try_visit_proven(consumer_proof const& /*proof*/,
                                                                   ConsumerPosition& own, Body&& body) noexcept {
        const std::size_t count = lend_oldest_(own, visit_bound, body);
        if (count == 0) return 0;
        tail_.advance_sole_writer_by_wide_step(prove_tail_writer_(), own.own_tail_,
                                               ::fixy::WideStep<Capacity>::check_within_bound(count));
        return count;
    }

    // The visit in place of a consumer that defers.  It lends at most `most` and
    // at most visit_bound items, so only the count zero of a visit with a `most`
    // above zero says that the ring is empty.  It counts its items as deferred
    // pops after the body returned, so the producer sees no free cell before the
    // consumer runs publish_tail_proven.  Complexity: the cost of body.
    template <class Body>
        requires ::foundation::core::RingLendValue<T>
              && detail::SpscRunBody<Body, T, SpscRing, ConsumerPosition, DeferredPosition>
    [[nodiscard, gnu::always_inline]] std::size_t try_visit_deferred_proven(consumer_proof const& /*proof*/,
                                                                            DeferredPosition& own, std::size_t most,
                                                                            Body&& body) noexcept {
        const std::size_t count = lend_oldest_(own, most < visit_bound ? most : visit_bound, body);
        if (count == 0) return 0;
        own.own_tail_.advance(::fixy::WideStep<Capacity>::check_within_bound(count));
        return count;
    }

    // Publishes the copy of the tail, when a deferred pop moved it since the
    // last publish (the deferred tail).  The producer then sees each cell that
    // the consumer freed.
    void publish_tail_proven(consumer_proof const& /*proof*/, DeferredPosition& own) noexcept {
        const std::uint64_t t = own.own_tail_.get();
        if (t != own.published_tail_.get()) publish_tail_from_(own, t);
    }

    // The position of the next item: the count of the items that the consumer took since the ring
    // began.  A holder that bounds a run of pops keeps the position of its start, and the distance
    // of the two is the count of the run (the deferred tail).
    [[nodiscard, gnu::always_inline]] std::uint64_t next_position_proven(consumer_proof const& /*proof*/,
                                                                         DeferredPosition const& own) const noexcept {
        return own.own_tail_.get();
    }

    // True when a deferred pop moved the copy of the tail since its last
    // publish (the deferred tail).  After a deferred pop that took an item, it
    // is false only when that pop published the tail.
    [[nodiscard, gnu::always_inline]] bool has_deferred_pops_proven(consumer_proof const& /*proof*/,
                                                                    DeferredPosition const& own) const noexcept {
        return own.has_deferred_pops_();
    }

    // True when a pop of the one consumer that the proof names gives an item.
    // The cached head answers, and a cache at or behind the tail reads the
    // head again, as a pop does.
    [[nodiscard]] bool has_item_proven(consumer_proof const& /*proof*/, DeferredPosition& own) noexcept {
        return own.cached_head_.get() > own.own_tail_.get() || items_after_head_load_(own) != 0;
    }

    // The pauses that the next try_pop_deferred_proven with the rest of one ring makes before
    // it reads the head again (the rest of a stream).
    [[nodiscard]] ::foundation::os::SpinPauses count_rest_pauses_proven(consumer_proof const& /*proof*/,
                                                                        DeferredPosition const& own) const noexcept {
        bool const has_rest = own.stream_ != 0 && own.cached_head_.get() <= own.own_tail_.get();
        return ::foundation::os::SpinPauses{
            has_rest ? ::foundation::core::wrapping_narrow<std::uint32_t>(own.stream_ - 1) : std::uint32_t{0}};
    }

    // The batch push of the one producer that the proof names.  The copies go
    // through the run doors of the cells (foundation/core/RingCells.h): word by word
    // in line for at most two lines of items, and with memcpy for more.  The compiler
    // lowers a memcpy to the widest store that the target ISA offers, so an explicit
    // vector form buys nothing and adds a header dependency.  The push reads the tail
    // again only when the cached tail leaves less room than the batch asks,
    // so it takes the same count as a read of the tail at that point (the
    // caches).  The batch is visible to the consumer at the one release
    // store of the head.  Complexity: linear in the items.
    [[nodiscard, gnu::hot]] std::size_t try_push_batch_proven(producer_proof const& /*proof*/, ProducerPosition& own,
                                                              ::foundation::core::View<T const> items) noexcept {
        if (items.size() == 0) [[unlikely]]
            return 0;
        const std::uint64_t h = own.own_head_.get();
        std::uint64_t free_slots = Capacity - (h - own.cached_tail_.get());
        if (free_slots < items.size()) [[unlikely]] {
            own.cached_tail_.advance(load_tail_());
            free_slots = Capacity - (h - own.cached_tail_.get());
        }
        if (free_slots == 0) [[unlikely]]
            return 0;
        const std::size_t count = free_slots < items.size() ? free_slots : items.size();
        // The check of the step comes before the copy, so it also proves the
        // bound of the run that the copy asks.
        const auto step = ::fixy::WideStep<Capacity>::check_within_bound(count);
        cells_.store_run(cell_of_(h), items.prefix_up_to(count));
        head_.advance_sole_writer_by_wide_step(prove_head_writer_(), own.own_head_, step);
        return count;
    }

    // The batch pop of the one consumer that the proof names, into the run
    // of a frame.  The door takes the ViewMut of the frame by value, as fill
    // does, so the pop is the one writer of the run.  The pop reads the head
    // again only when the cached head gives fewer items than the run holds,
    // for the reason of the push.  The cells are free for the producer at the
    // one release store of the tail.  The door of each brand calls one body
    // (try_pop_batch_).  Complexity: linear in the items.
    template <::foundation::brand::IsBrand Brand, std::size_t Extent>
    [[nodiscard, gnu::hot]] std::size_t
    try_pop_batch_proven(consumer_proof const& /*proof*/, ConsumerPosition& own,
                         ::foundation::core::ViewMut<T, Brand, Extent> out) noexcept {
        return try_pop_batch_(own, ::foundation::core::View<T>{::foundation::core::detail::run_of_(out)});
    }

    // A snapshot reads the index of the other side, and the schedule decides
    // when that side moves it.  So two runs with the same inputs can read two
    // values, and each snapshot takes the bare tag of Nondet.
    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet) const noexcept {
        return head_.get() == tail_.get();
    }

    // The count of items between a head and a tail that a reader loaded in
    // that order.  A reader on a third thread can load a tail that is newer
    // than its head, because the consumer can pop past that head between
    // the two loads.  The unsigned difference then wraps to a value near
    // 2^64, so the count is zero when the tail passed the head.  The clamp
    // to Capacity keeps the bound of each other order of the two loads.
    // size_t and uint64_t are the same type on every supported platform, so
    // the return converts exactly, and an explicit cast would trip
    // -Werror=useless-cast.
    [[nodiscard]] static constexpr std::size_t count_between(std::uint64_t head, std::uint64_t tail) noexcept {
        if (tail >= head) return 0;
        const std::uint64_t count = head - tail;
        return count > Capacity ? Capacity : count;
    }

    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet) const noexcept {
        const std::uint64_t h = head_.get();
        const std::uint64_t t = tail_.get();
        return count_between(h, t);
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

private:
    // The writers of the two published indexes (the writer of a counter of
    // fixy/Mutation.h).  The ring is the owner of each proof, so only the ring
    // publishes an index.  Each door of a side makes the proof of that side
    // after its Owner gave the proof of the side (the proofs).
    using head_writer_ = ::fixy::SoleWriterProof<SpscRing, SpscProducerRole>;
    using tail_writer_ = ::fixy::SoleWriterProof<SpscRing, SpscConsumerRole>;

    [[nodiscard]] static constexpr head_writer_ prove_head_writer_() noexcept { return {}; }

    [[nodiscard]] static constexpr tail_writer_ prove_tail_writer_() noexcept { return {}; }

    // The lend of the two visits: at most bound items, no item past the copy of
    // the head and no item past the end of the cells.  It reads the head again
    // only when the copy shows no item.  It gives the count of the items and
    // moves no index.
    template <class Position, class Body>
    [[nodiscard, gnu::always_inline]] std::size_t lend_oldest_(Position& own, std::size_t bound, Body& body) noexcept {
        const std::uint64_t t = own.own_tail_.get();
        std::uint64_t available = own.cached_head_.get() - t;
        if (available == 0) {
            available = items_after_head_load_(own);
            if (available == 0) return 0;
        }
        return cells_.lend_run(cell_of_(t), available < bound ? available : bound, body);
    }

    // The body of the batch pop (try_pop_batch_proven).  The door of each
    // brand calls this one body, and out is the run of the frame of the door.
    // The reload of the head and the test of an empty ring are in line, with
    // no branch hint, as in try_pop_proven (the reloads).
    [[nodiscard, gnu::hot]] std::size_t try_pop_batch_(ConsumerPosition& own,
                                                       ::foundation::core::View<T> out) noexcept {
        if (out.size() == 0) [[unlikely]]
            return 0;
        const std::uint64_t t = own.own_tail_.get();
        std::uint64_t available = own.cached_head_.get() - t;
        if (available < out.size()) {
            available = items_after_head_load_(own);
        }
        if (available == 0) return 0;
        const std::size_t count = available < out.size() ? available : out.size();
        // The check of the step comes before the copy, as in the batch push.
        const auto step = ::fixy::WideStep<Capacity>::check_within_bound(count);
        cells_.load_run(cell_of_(t), out.prefix_up_to(count));
        tail_.advance_sole_writer_by_wide_step(prove_tail_writer_(), own.own_tail_, step);
        return count;
    }

    // A fresh acquire load of the tail: the path of a push whose copy says that
    // the ring has too little room.  It is cold and out of line, because a full
    // ring is rare (the reloads).  It takes no reference to the position, so the
    // compiler can keep the position of a producer in registers (the positions).
    [[nodiscard]] CRUCIBLE_COLD std::uint64_t load_tail_() const noexcept { return tail_.get(); }

    // The items of the ring after a fresh acquire load of the head into the
    // cached head: the path of a pop whose cache says that the ring has too
    // few items.  Only the consumer calls it.  It always inlines, and it is
    // not cold: a consumer that spins runs it on each empty pop, so a cold
    // call there would sit on the path that waits for the next item (the
    // reloads).
    template <class Position>
    [[nodiscard, gnu::always_inline]] std::uint64_t items_after_head_load_(Position& own) const noexcept {
        own.cached_head_.advance(head_.get());
        return own.cached_head_.get() - own.own_tail_.get();
    }

    // True for a publish that asks for the cells ahead: its Interval holds as many cells as one
    // line can touch, and at most ahead_bytes.  So the first line touches no cell before the next
    // item (the lines ahead).
    template <std::size_t Interval>
    static constexpr bool has_lines_ahead =
        Interval >= cells_type::most_cells_of_a_line && Interval * sizeof(T) <= ahead_bytes;

    // The least items that the cached head shows before a publish asks: the producer wrote each
    // cell that the last line touches, and it is far ahead (the lines ahead).
    template <std::size_t Interval>
    static constexpr std::uint64_t least_items_ahead = ::foundation::core::max(
        std::uint64_t{2 * Interval + cells_type::most_cells_of_a_line}, std::uint64_t{visit_bound});

    // Asks for the cells of Interval items, one Interval after the item next (the lines ahead).
    template <std::size_t Interval>
    [[gnu::always_inline]] void prefetch_ahead_(DeferredPosition const& own, std::uint64_t next) const noexcept {
        if constexpr (has_lines_ahead<Interval>) {
            if (own.cached_head_.get() - next >= least_items_ahead<Interval>) {
                cells_.template prefetch_run<Interval>(cell_of_(next + Interval));
            }
        }
    }

    // The end of a deferred pop that found an item: it takes the item at the own tail t, and it
    // publishes when the count of the deferred pops reaches Interval.
    template <std::size_t Interval, LinesAhead Ahead>
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T> take_item_at_(DeferredPosition& own,
                                                                                  std::uint64_t t) noexcept {
        const T result = cells_.load(cell_of_(t));
        own.own_tail_.bump();
        if (t + 1 - own.published_tail_.get() >= Interval) [[unlikely]] {
            publish_tail_from_(own, t + 1);
            if constexpr (Ahead == LinesAhead::by_request) prefetch_ahead_<Interval>(own, t + 1);
        }
        return ::foundation::core::Option<T>::some(result);
    }

    // The deferred pop that reads the head again in a stream.  It rests first (the rest of a
    // stream), and it computes its position from the loaded head (the cells of a stream).  An empty
    // answer with no deferred pop ends the stream.
    //
    // It is no part of the pop, because a second way to the tail would give each pop from the
    // cached head one more jump.  In that form, a merge of seven producers gave 357 million items a
    // second in place of 466 million.  It is cold, so the compiler keeps no register for the call
    // in the loop of a consumer: an empty pop over four lanes takes 12.1 ns, and 12.9 ns with a
    // call that is not cold.
    template <std::size_t Interval, LinesAhead Ahead>
    [[nodiscard]] CRUCIBLE_COLD ::foundation::core::Option<T> pop_in_a_stream_(DeferredPosition& own) noexcept {
        own.take_rest_();
        const std::uint64_t items = items_after_head_load_(own);
        if (items == 0) {
            if (!own.has_deferred_pops_()) own.stream_ = 0;
            return ::foundation::core::none;
        }
        if (items >= items_for_a_pause) own.plan_rest_(items);
        return take_item_at_<Interval, Ahead>(own, ::foundation::core::detail::take_word_alone(own.cached_head_.get())
                                                       - items);
    }

    // Publishes next as the tail, from the tail of the last publish (the deferred tail).
    [[gnu::always_inline]] void publish_tail_from_(DeferredPosition& own, std::uint64_t next) noexcept {
        tail_.advance_sole_writer_by_proof_from(prove_tail_writer_(), own.published_tail_.get(), next);
        own.published_tail_.advance(next);
    }

    // head_ and tail_ occupy separate cache lines.  On one shared line
    // every push would invalidate the consumer's copy and every pop the
    // producer's.  The separation is carried by AtomicMonotonic, which
    // is alignas(64) and at least a line in size and asserts both in
    // its own header; repeating alignas(64) here would read as though
    // the ring were what establishes it.
    //
    // The other side's index is read with get, which acquires, and
    // published with advance_sole_writer_by_wide_step or
    // advance_sole_writer_by_proof_from, which release.  That pair is what
    // carries the cell contents across.  Each index has one writer, so the
    // publish is a plain store and not a locked instruction.  A publish
    // stores the own index after its step, and the type of the own index
    // proves the order (own index).
    //
    // The own index and the cache of each side live in the position of the side
    // (the positions), so the ring holds only what both sides read.
    using indexes_ = detail::SpscIndexes<head_writer_, tail_writer_, detail::is_tail_first<T>>;
    using indexes_::head_;
    using indexes_::tail_;

    // The plain cells, whose each access is a door of RingCells, so a model
    // check of the Atomic family records each access.
    alignas(64) cells_type cells_{};
    // The bytes after the cells to the end of their last line, which exist
    // only when the cells do not end at the end of a line.
    [[no_unique_address]] detail::SpscCellsTail<(64 - sizeof(::foundation::core::RingCells<T, Capacity>) % 64)
                                                % 64> const cells_tail_{};
};

}  // namespace fixy::concurrent
