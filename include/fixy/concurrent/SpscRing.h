#pragma once

// One producer thread is the sole writer of head_, of own_head_, of
// cached_tail_ and of the slots in [tail, head).  One consumer thread is
// the sole writer of tail_, of own_tail_, of cached_head_ and of
// deferred_pops_, and the sole reader of those slots.  A second producer or
// a second consumer corrupts the ring, so each door of a side takes the proof
// of that side (the proofs).  A new owner of a side reads the copies of that
// side only after the last owner of the side ended, with a synchronization
// between the two, such as the claim of a role of
// fixy/concurrent/PermissionedChannel.h.
//
// Caches
//   Each side keeps the last value of the index of the other side that it
//   loaded, on a cache line that only it touches.  A push reads the tail
//   of the consumer only when the cached tail says that the ring is full,
//   and a pop reads the head of the producer only when the cached head says
//   that the ring is empty.  So while the ring has room and items, a push
//   and a pop move only the line of their own index and the lines of the
//   cells between the two cores.  A cache is never ahead of the index that
//   it copies, because each index only grows, so a stale cache can only
//   report less room or fewer items than the ring holds.  A side reports a
//   full ring or an empty ring only after a fresh acquire load of the index
//   of the other side.
//
// Reloads
//   The two reloads of a cache sit in different places, because their
//   common cases differ.  A producer finds the ring full only when the
//   consumer falls behind by Capacity items, which is rare.  So the reload
//   of the tail is a cold function out of line, and a push with room holds
//   no call.  A consumer that waits for an item spins on a pop that finds
//   the ring empty, so for that consumer the empty pop is the common case.
//   The reload of the head is thus in line, with no branch hint, and the
//   empty pop of a spin holds no call.  A cold call there puts a far jump,
//   a call and two spills on each empty pop.  In a probe of paced items on
//   one L3 cache, that call raises the one-way latency of an item from 30 to
//   40 ns to 60 to 70 ns, at the same rate of items.
//   test/shape/check_spsc_pop.py refuses a call on the empty pop of a spin.
//
// Own index
//   Each side also keeps its own index on the same private line, and it
//   reads its position there.  The other side polls the published index, so
//   each load of that line by its writer can wait for a transfer of the
//   line, and no door loads the published index of its own side.  The own
//   index is a wide count (the wide counter of fixy/Mutation.h): it starts at
//   zero, and each step adds at least one cell and at most Capacity cells.
//   The ring takes at most 2^32 cells (WideStepBound), so a step of the own
//   index is one add with no compare.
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
//   try_pop_deferred_proven moves only the copy of the tail of the consumer,
//   and it counts its pops on the private line of the consumer.  The pop
//   that makes the count reach or pass its Interval publishes the tail with
//   one release store, and publish_tail_proven publishes it at any time.  The
//   producer sees the free cells of a pop only after the publish of the tail.
//   When the ring is full, a pop with a publish moves the line of the tail
//   two times, and the push after it reads that line again.  So a consumer
//   that pops a full ring publishes one time for each Interval pops, and the
//   producer then reads the line of the tail one time for Interval free
//   cells.  This is the batch update of the read index of MCRingBuffer (Lee,
//   Bu and Chandranmenon, 2010).  A snapshot reads the published tail, so it
//   counts the deferred pops as items of the ring.  A pop of another form
//   publishes its own copy of the tail, and with it each deferred pop before
//   it, but it keeps the count.  So a consumer that mixes the forms runs
//   publish_tail_proven before each pop of another form.  A deferred pop can
//   follow a pop of another form.  The ring tells its consumer whether a pop
//   waits for its publish (has_deferred_pops_proven), and whether a pop gives
//   an item (has_item_proven).  So a consumer that wakes a parked producer
//   wakes it only after a publish, and one that parks publishes first.
//   try_pop_batch_deferred_proven is the batch form.  It counts each of its
//   items as a deferred pop, and it never publishes, so its caller publishes.
//   It takes the items that the cached head shows, and it reads the head only
//   when the cached head shows no item.  So a row of batches reads the head one
//   time for all the items that one read found.
//
// Visit in place
//   try_visit_deferred_proven lends the oldest items to a body in their cells,
//   with no copy, under the rules of the batch pop of the deferred tail.  The
//   tail moves only after the body returns, so the producer writes no cell that
//   the body reads.  A body that stores the View, or that reaches the ring, does
//   not compile (SpscRunBody).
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
// Empty line
//   One empty line lies between the published tail and the private line of the
//   consumer.  The producer polls the tail of a full ring.  In a bench of 7
//   full lanes with one consumer on an EPYC 9754, the private line of the
//   consumer beside the tail took 19 to 26% of the rate, and one empty line
//   between the two gave the rate back (bench/bench_merge_consumer.cpp, the
//   rows lines).  The cause is open.  Without the empty line, the counters gave
//   0.31 to 0.33 upgrades of a shared line of the consumer for each 64 items
//   against 0.06 to 0.08, and 0.54 to 0.62 prefetches of a producer against
//   0.27 to 0.39.  So another core takes a copy of the private line.  Two cores
//   with one word each show no such loss at 64 bytes (bench/
//   bench_line_interference.cpp), so the base keeps 64 bytes as the distance of
//   two shared words.

#include <fixy/Mutation.h>
#include <fixy/concurrent/RingValue.h>

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/TypeWalk.h>
#include <foundation/effects/Effect.h>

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

namespace detail {

// The body of a visit of a ring (the visit in place): the body of a lent run of
// cells that reaches no writer of the ring.  A pop of the body from the same
// ring would take the items of the visit a second time and free their cells
// while the body reads them.  The concept judges the body alone, and the value
// of the ring passes RingLendValue of foundation/core/RingCells.h.
template <class Body, class T, class Ring>
concept SpscRunBody =
    ::foundation::core::CellRunBody<Body, T> && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, Ring>;

// The bytes after the cells of a ring to the end of their last line, so the
// ring holds no padding byte.
template <std::size_t Bytes>
struct SpscCellsTail final {
    ::foundation::core::FixedArray<std::uint8_t, Bytes> const bytes{};
};

// The cells end at the end of a line, so no byte follows them.
template <>
struct SpscCellsTail<0> final {};

}  // namespace detail

// Capacity is at least one cell and at most 2^32 cells (WideStepBound of
// fixy/Mutation.h), so the own index of each side is a wide count.  Owner is
// a class, the one maker of the proofs (the proofs).
template <RingValue T, std::size_t Capacity, class Owner>
    requires ::fixy::WideStepBound<Capacity> && std::is_class_v<Owner>
class SpscRing : public ::foundation::Pinned<SpscRing<T, Capacity, Owner>> {
public:
    using value_type = T;
    static constexpr std::size_t channel_capacity = Capacity;
    using row_discipline = ::fixy::row_discipline::spsc_ring;
    using row_payload = T;
    using owner_type = Owner;
    // The proofs of the two sides, which only Owner makes (the proofs).
    using producer_proof = ::fixy::SoleWriterProof<Owner, SpscProducerRole>;
    using consumer_proof = ::fixy::SoleWriterProof<Owner, SpscConsumerRole>;
    // The most items that one visit in place lends (the visit in place).
    static constexpr std::size_t visit_bound = Capacity / 4 == 0 ? 1 : Capacity / 4 > 256 ? 256 : Capacity / 4;

    static_assert(std::has_single_bit(Capacity), "fixy::concurrent::SpscRing<T, Capacity>: Capacity must be a power "
                                                 "of two.  The position-to-slot map is a bitwise AND with "
                                                 "Capacity - 1, which is the index modulo Capacity only when "
                                                 "Capacity is a power of two.");

private:
    using cell_index = ::foundation::core::Index<Capacity>;

    // The cell of a position: its low bits, with one and and no compare.
    [[nodiscard]] static constexpr cell_index cell_of_(std::uint64_t position) noexcept {
        return cell_index::mask(static_cast<std::size_t>(position));
    }

public:
    SpscRing() noexcept = default;

    // The push of the one producer that the proof names.  The cell of
    // position h is free once h - t < Capacity holds: the consumer last read
    // that cell at tail position h - Capacity and has moved past it.  So the
    // cells of h and t are never one cell while both are in flight, and the
    // plain cell write races with nothing.  The cached tail is at most the
    // tail, so the test on the cached tail implies the test on the tail (the
    // caches).
    [[nodiscard]] CRUCIBLE_HOT bool try_push_proven(producer_proof const& /*proof*/, const T& item) noexcept {
        const std::uint64_t h = own_head_.get();
        if (h - cached_tail_.get() >= Capacity) [[unlikely]] {
            if (free_after_tail_load_() == 0) return false;
        }
        cells_.store(cell_of_(h), item);
        head_.advance_sole_writer_by_wide_step(prove_head_writer_(), own_head_, ::fixy::WideStep<Capacity>::one());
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
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T> try_pop_proven(consumer_proof const& /*proof*/) noexcept {
        const std::uint64_t t = own_tail_.get();
        if (cached_head_.get() <= t) {
            if (items_after_head_load_() == 0) return ::foundation::core::none;
        }
        const T result = cells_.load(cell_of_(t));
        tail_.advance_sole_writer_by_wide_step(prove_tail_writer_(), own_tail_, ::fixy::WideStep<Capacity>::one());
        return ::foundation::core::Option<T>::some(result);
    }

    // The pop of the deferred tail.  It reads the cell as try_pop_proven
    // does, and it moves only the copy of the tail.  It publishes the tail
    // when the count of the deferred pops reaches Interval or passes it, so
    // the producer waits for at most Interval - 1 pops that the consumer
    // took.  A count passes Interval only after pops with a larger Interval.
    // An Interval of 1 publishes at each pop, as try_pop_proven does.  Each
    // publish stores the tail from the copy and the count, and it loads
    // nothing from the published tail.  The reload of the head is in line,
    // with no branch hint, as in try_pop_proven (the reloads).
    template <std::size_t Interval>
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T>
    try_pop_deferred_proven(consumer_proof const& /*proof*/) noexcept {
        static_assert(Interval > 0 && Interval <= Capacity,
                      "fixy::concurrent::SpscRing::try_pop_deferred_proven: the interval of the publish is at least "
                      "one pop and at most the capacity.  A larger interval would hold free cells of a full ring "
                      "until the ring is empty.");
        const std::uint64_t t = own_tail_.get();
        if (cached_head_.get() <= t) {
            if (items_after_head_load_() == 0) return ::foundation::core::none;
        }
        const T result = cells_.load(cell_of_(t));
        own_tail_.bump();
        const std::uint64_t deferred = deferred_pops_ + 1;
        if (deferred >= Interval) [[unlikely]] {
            tail_.advance_sole_writer_by_proof_from(prove_tail_writer_(), t + 1 - deferred, t + 1);
            deferred_pops_ = 0;
        } else {
            deferred_pops_ = deferred;
        }
        return ::foundation::core::Option<T>::some(result);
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
    try_pop_batch_deferred_proven(consumer_proof const& /*proof*/,
                                  ::foundation::core::ViewMut<T, Brand, Extent> out) noexcept {
        const ::foundation::core::View<T> run{::foundation::core::detail::run_of_(out)};
        if (run.size() == 0) [[unlikely]]
            return 0;
        const std::uint64_t t = own_tail_.get();
        std::uint64_t available = cached_head_.get() - t;
        if (available == 0) {
            available = items_after_head_load_();
            if (available == 0) return 0;
        }
        const std::size_t count = available < run.size() ? available : run.size();
        // The check of the step comes before the copy, as in the batch push.
        const auto step = ::fixy::WideStep<Capacity>::check_within_bound(count);
        cells_.load_run(cell_of_(t), run.prefix_up_to(count));
        own_tail_.advance(step);
        deferred_pops_ += count;
        return count;
    }

    // Lends the oldest items to body in their cells, and gives their count (the
    // visit in place).  It lends at most `most` and at most visit_bound items,
    // no item past the copy of the head and no item past the end of the cells.
    // It reads the head again only when the copy shows no item, so only the
    // count zero of a visit with a `most` above zero says that the ring is
    // empty.  It counts its items as deferred pops after the body returned, so
    // the producer sees no free cell before the consumer runs
    // publish_tail_proven.  Complexity: the cost of body.
    template <class Body>
        requires ::foundation::core::RingLendValue<T> && detail::SpscRunBody<Body, T, SpscRing>
    [[nodiscard, gnu::always_inline]] std::size_t try_visit_deferred_proven(consumer_proof const& /*proof*/,
                                                                            std::size_t most, Body&& body) noexcept {
        const std::uint64_t t = own_tail_.get();
        std::uint64_t available = cached_head_.get() - t;
        if (available == 0) {
            available = items_after_head_load_();
            if (available == 0) return 0;
        }
        const std::size_t bound = most < visit_bound ? most : visit_bound;
        const std::size_t count =
            cells_.lend_run(cell_of_(t), available < bound ? available : bound, static_cast<Body&&>(body));
        if (count == 0) [[unlikely]]
            return 0;
        own_tail_.advance(::fixy::WideStep<Capacity>::check_within_bound(count));
        deferred_pops_ += count;
        return count;
    }

    // Publishes the copy of the tail, when a deferred pop moved it since the
    // last publish (the deferred tail).  The producer then sees each cell that
    // the consumer freed.
    void publish_tail_proven(consumer_proof const& /*proof*/) noexcept {
        if (deferred_pops_ == 0) return;
        const std::uint64_t t = own_tail_.get();
        tail_.advance_sole_writer_by_proof_from(prove_tail_writer_(), t - deferred_pops_, t);
        deferred_pops_ = 0;
    }

    // True when a deferred pop moved the copy of the tail since its last
    // publish (the deferred tail).  After a deferred pop that took an item, it
    // is false only when that pop published the tail.
    [[nodiscard, gnu::always_inline]] bool has_deferred_pops_proven(consumer_proof const& /*proof*/) const noexcept {
        return deferred_pops_ != 0;
    }

    // True when a pop of the one consumer that the proof names gives an item.
    // The cached head answers, and a cache at or behind the tail reads the
    // head again, as a pop does.
    [[nodiscard]] bool has_item_proven(consumer_proof const& /*proof*/) noexcept {
        return cached_head_.get() > own_tail_.get() || items_after_head_load_() != 0;
    }

    // The batch push of the one producer that the proof names.  The bulk
    // copies go through the run doors of the cells
    // (foundation/core/RingCells.h), which copy with memcpy rather than a
    // std::simd store loop.  The compiler lowers a bounded contiguous memcpy
    // to the widest store the target ISA offers, so the explicit vector form
    // buys nothing and adds a header dependency.  The push reads the tail
    // again only when the cached tail leaves less room than the batch asks,
    // so it takes the same count as a read of the tail at that point (the
    // caches).  The batch is visible to the consumer at the one release
    // store of the head.  Complexity: linear in the items.
    [[nodiscard, gnu::hot]] std::size_t try_push_batch_proven(producer_proof const& /*proof*/,
                                                              ::foundation::core::View<T const> items) noexcept {
        if (items.size() == 0) [[unlikely]]
            return 0;
        const std::uint64_t h = own_head_.get();
        std::uint64_t free_slots = Capacity - (h - cached_tail_.get());
        if (free_slots < items.size()) [[unlikely]] {
            free_slots = free_after_tail_load_();
        }
        if (free_slots == 0) [[unlikely]]
            return 0;
        const std::size_t count = free_slots < items.size() ? free_slots : items.size();
        // The check of the step comes before the copy, so it also proves the
        // bound of the run that the copy asks.
        const auto step = ::fixy::WideStep<Capacity>::check_within_bound(count);
        cells_.store_run(cell_of_(h), items.prefix_up_to(count));
        head_.advance_sole_writer_by_wide_step(prove_head_writer_(), own_head_, step);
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
    try_pop_batch_proven(consumer_proof const& /*proof*/, ::foundation::core::ViewMut<T, Brand, Extent> out) noexcept {
        return try_pop_batch_(::foundation::core::View<T>{::foundation::core::detail::run_of_(out)});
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

    // The body of the batch pop (try_pop_batch_proven).  The door of each
    // brand calls this one body, and out is the run of the frame of the door.
    // The reload of the head and the test of an empty ring are in line, with
    // no branch hint, as in try_pop_proven (the reloads).
    [[nodiscard, gnu::hot]] std::size_t try_pop_batch_(::foundation::core::View<T> out) noexcept {
        if (out.size() == 0) [[unlikely]]
            return 0;
        const std::uint64_t t = own_tail_.get();
        std::uint64_t available = cached_head_.get() - t;
        if (available < out.size()) {
            available = items_after_head_load_();
        }
        if (available == 0) return 0;
        const std::size_t count = available < out.size() ? available : out.size();
        // The check of the step comes before the copy, as in the batch push.
        const auto step = ::fixy::WideStep<Capacity>::check_within_bound(count);
        cells_.load_run(cell_of_(t), out.prefix_up_to(count));
        tail_.advance_sole_writer_by_wide_step(prove_tail_writer_(), own_tail_, step);
        return count;
    }

    // The free slots of the ring after a fresh acquire load of the tail into
    // the cached tail: the path of a push whose cache says that the ring has
    // too little room.  Only the producer calls it.  It is cold and out of
    // line, so the path of a push with room keeps the code of a push with no
    // cache.  A full ring is rare, so the cold call costs nearly no push (the
    // reloads).
    [[nodiscard]] CRUCIBLE_COLD std::uint64_t free_after_tail_load_() noexcept {
        cached_tail_.advance(tail_.get());
        return Capacity - (own_head_.get() - cached_tail_.get());
    }

    // The items of the ring after a fresh acquire load of the head into the
    // cached head: the path of a pop whose cache says that the ring has too
    // few items.  Only the consumer calls it.  It always inlines, and it is
    // not cold: a consumer that spins runs it on each empty pop, so a cold
    // call there would sit on the path that waits for the next item (the
    // reloads).
    [[nodiscard, gnu::always_inline]] std::uint64_t items_after_head_load_() noexcept {
        cached_head_.advance(head_.get());
        return cached_head_.get() - own_tail_.get();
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
    // The own index and the cache of each side are plain values on one line
    // of their own, next to the index of their side (the caches, the own
    // index).  Only their side reads and writes them, so the other core
    // never pulls that line.

    ::fixy::AtomicMonotonic<std::uint64_t, head_writer_> head_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, head_writer_>(0);
    // The producer is the one reader and the one writer of the two.
    alignas(64)::fixy::WideMonotonic<Capacity> own_head_ = ::fixy::mint_wide_monotonic<Capacity>();
    ::fixy::Monotonic<std::uint64_t> cached_tail_ = ::fixy::mint_monotonic<std::uint64_t>(0);
    // The lines of the ring: each pad holds the bytes after the values of its
    // line to the end of the line, so the ring holds no padding byte.  An
    // AtomicMonotonic fills its own line.  A list of more than
    // padded_list_limit holders of a ring, such as the lanes of a merge ring,
    // then compiles (foundation/core/Scalar.h).
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(::fixy::WideMonotonic<Capacity>)
                                                     - sizeof(::fixy::Monotonic<std::uint64_t>)> const producer_pad_{};
    ::fixy::AtomicMonotonic<std::uint64_t, tail_writer_> tail_ =
        ::fixy::mint_atomic_monotonic<std::uint64_t, tail_writer_>(0);
    // No side reads or writes this line (the empty line).
    alignas(64)::foundation::core::FixedArray<std::uint8_t, 64> const empty_line_{};
    // The consumer is the one reader and the one writer of the three.  The
    // count of the deferred pops is the copy of the tail minus the published
    // tail, while the consumer takes no pop of another form (the deferred
    // tail).
    alignas(64)::fixy::WideMonotonic<Capacity> own_tail_ = ::fixy::mint_wide_monotonic<Capacity>();
    ::fixy::Monotonic<std::uint64_t> cached_head_ = ::fixy::mint_monotonic<std::uint64_t>(0);
    std::uint64_t deferred_pops_ = 0;
    ::foundation::core::FixedArray<std::uint8_t, 64 - sizeof(::fixy::WideMonotonic<Capacity>)
                                                     - sizeof(::fixy::Monotonic<std::uint64_t>)
                                                     - sizeof(std::uint64_t)> const consumer_pad_{};

    // The plain cells, whose each access is a door of RingCells, so a model
    // check of the Atomic family records each access.
    alignas(64)::foundation::core::RingCells<T, Capacity> cells_{};
    // The bytes after the cells to the end of their last line, which exist
    // only when the cells do not end at the end of a line.
    [[no_unique_address]] detail::SpscCellsTail<(64 - sizeof(::foundation::core::RingCells<T, Capacity>) % 64)
                                                % 64> const cells_tail_{};
};

}  // namespace fixy::concurrent
