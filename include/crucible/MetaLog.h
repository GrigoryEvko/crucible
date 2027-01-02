#pragma once

// The tensor-metadata side channel of the trace ring, and single-producer
// single-consumer for the same reason and under the same rule.
//
// try_append reserves a run of slots by reading the head and advancing it,
// which is not one atomic operation, so two threads reserve the same run and
// write over each other. A ring entry then names a metadata index whose
// contents belong to a different op.
//
// So the log splits into two ends, as the ring does, and TraceRing.h states
// the rule in full.  Each door of a side takes the end of its side, and the
// end proves the one writer, so no publish loads the counter that its own
// side writes (the two publishes of TraceRing.h).

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <utility>

#include <crucible/LogRows.h>
#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>

#include <fixy/Aliases.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/Stale.h>
#include <fixy/concurrent/SpscEnds.h>
#include <foundation/Platform.h>
#include <foundation/alloc/ReservedRing.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Oracle.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/PageSource.h>

namespace crucible {

// The order of two positions of the log, the one place that compares their
// raw values.  A position passes 2^32 with no wrap, so the order of the raw
// values is the order of the records.  Complexity: one compare.
[[nodiscard]] constexpr bool is_before(MetaIndex earlier, MetaIndex later) noexcept {
    return earlier.raw() < later.raw();
}

[[nodiscard]] constexpr bool is_at_or_after(MetaIndex position, MetaIndex bound) noexcept {
    return position.raw() >= bound.raw();
}

// The capacity of a log of the default budget (MetaLog::DEFAULT_CAPACITY).
inline constexpr uint32_t kMetaLogCapacity = uint32_t{1} << 20;

// The largest count of the records of one append.  An op has at most 131070
// records, the sum of two counts of 16 bits, and the smallest log holds one
// run of this count (MetaLog::MIN_CAPACITY).
inline constexpr uint32_t kMostMetaRunRecords = uint32_t{1} << 17;

// The largest capacity of a log of any budget (MetaLog::MAX_CAPACITY).  A run
// of published records holds at most so many.
inline constexpr uint32_t kMetaLogMaxCapacity = uint32_t{1} << 24;

// The records of one segment of the log (MetaLog::SEGMENT_RECORDS), and the tails of the
// tail ring and of one segment of it (MetaLog::TAIL_CAPACITY, MetaLog::TAIL_SEGMENT).
inline constexpr uint64_t kMetaLogSegment = uint64_t{1} << 12;
inline constexpr uint32_t kTailRingCapacity = uint32_t{1} << 16;
inline constexpr uint32_t kTailRingSegment = uint32_t{1} << 10;

namespace detail {

// The buffers of the records and of the tails of the log (crucible/LogRows.h).  The records take the
// lowest segment, so a log at rest gives its huge pages back whole.  The tails have small pages only,
// so they take their segments in turn.  A write into a segment that the stages read a short time ago
// costs an op with a tail about 25 ns more.
using MetaRecordRows = LogRows<TensorMeta, kMetaLogSegment, kMostMetaRunRecords, kMetaLogMaxCapacity>;
using MetaTailRows = LogRows<ScalarTail, kTailRingSegment, 1, kTailRingCapacity, TakeOrder::in_turn>;

// The step of the producer into the next segment of each buffer (LogRows::enter).  The bodies
// are in src/MetaLog.cpp, so a unit that records holds none of their code.  They take no
// record, so each unit that records sees the whole life of the records of an op.
void enter_next_turn(MetaRecordRows& rows, MetaRecordRows::Cursor& cursor) noexcept;
void enter_next_turn(MetaTailRows& rows, MetaTailRows::Cursor& cursor) noexcept;

}  // namespace detail

// The extent of a View of records that the door of a fixed extent takes: at
// most the largest run.  The dynamic extent is the largest word, so it fails
// the bound, and a View of the dynamic extent takes the checked door.
template <std::size_t Extent>
concept MetaRunFixedExtent = Extent <= kMostMetaRunRecords;

// The extent of a View of records that the checked door takes: the dynamic
// extent.  A View of a fixed extent takes the door of a fixed extent, which
// checks nothing at run time.
template <std::size_t Extent>
concept MetaRunDynamicExtent = Extent == ::fixy::dynamic_extent;

// A run of records that one append of the metadata log takes: at most
// kMostMetaRunRecords records by its type (RingRun of
// foundation/alloc/ReservedRing.h).  Each log has at least so many slots, so
// an append tests its room one time, and its write tests no count.  A
// ValidatedOp holds the run of its records, and two doors make one from a
// View:
//   - mint_meta_run, for a View of a fixed extent, with no check at run time
//   - mint_checked_meta_run, for a View of the dynamic extent, with one check
using MetaRun = ::foundation::alloc::RingRun<TensorMeta, kMostMetaRunRecords>;

// The run of the records of a View of a fixed extent.  The constraint bounds
// the extent, so the door checks nothing.  O(1).
template <std::size_t Extent>
    requires MetaRunFixedExtent<Extent>
[[nodiscard]] constexpr MetaRun mint_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept {
    return MetaRun::of(records);
}

// The run of the records of a View of the dynamic extent.  A View of more
// records than one append takes is a mistake of the caller, so it ends the
// process.  O(1).
template <std::size_t Extent>
    requires MetaRunDynamicExtent<Extent>
[[nodiscard]] constexpr MetaRun mint_checked_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept {
    return MetaRun::check(records).expect("one append of the log takes at most kMostMetaRunRecords records");
}

// The other work of the thread that runs the provisioner of a log (MetaLog::provision_step).
//   idle   none, so the steps go on to the whole count
//   busy   a message or a region waits for the thread
enum class ProvisionerLoad : uint8_t {
    idle,
    busy,
};

struct MetaLog;

// The view of a log that only the consumer side of its split gives
// (owner_view of fixy/concurrent/SpscEnds.h).  The producer side has no such
// door, and a with_owner frame gives the log as a plain const reference, so
// a holder of this view holds the consumer side.
using MetaLogConsumerView = ::fixy::Ref<MetaLog const, ::fixy::concurrent::SpscSplitBrand<MetaLog>>;

// The argument of mint_published_run: the view of the consumer side, and no
// other reference to a log.
template <class View>
concept MetaLogConsumerViewArg = std::is_same_v<View, MetaLogConsumerView>;

// A run of records that the producer published and that the consumer did
// not release when its mint read the two counters: each position from start
// up to the end of the run.  Only mint_published_run makes a run, so each
// door that reads a slot of the log takes one, and no raw index reads a slot
// past the head or before the tail.  The run holds at most the capacity of
// the log, which is at most MetaLog::MAX_CAPACITY records.
//
// The mint reads the tail at one instant.  Only the consumer moves the tail,
// so the run stays unreleased while the consumer thread holds it.  A stage
// that holds the consumer side and is not the thread of the releases (the
// build stage of the background thread) keeps the run unreleased by the
// order of its stages: the publish stage releases the records of a work only
// after the build stage told that it copied them (crucible/CopyNotice.h).  So
// the run of a work is dead from that tell on, also while its build goes on.
class PublishedRun {
public:
    PublishedRun(PublishedRun const&) = default;
    PublishedRun& operator=(PublishedRun const&) = default;

    // The run of no record.  It holds no position, so no door reads a slot
    // through it, and a copy of it copies nothing.  O(1).
    [[nodiscard]] static constexpr PublishedRun empty() noexcept { return PublishedRun{MetaIndex{}, MetaIndex{}}; }

    // The position of the first record.  O(1).
    [[nodiscard]] constexpr MetaIndex start() const noexcept { return start_; }

    // The position past the last record.  O(1).
    [[nodiscard]] constexpr MetaIndex end() const noexcept { return end_; }

    // The count of the records, at most the capacity of the log.  O(1).
    [[nodiscard]] constexpr uint32_t count() const noexcept {
        const uint64_t records = end_.raw() - start_.raw();
        [[assume(records <= kMetaLogMaxCapacity)]];
        return ::fixy::narrow<uint32_t>(records).expect("a published run holds at most MAX_CAPACITY records");
    }

    // True when the position names a record of the run.  O(1).
    [[nodiscard]] constexpr bool holds(MetaIndex position) const noexcept {
        return !is_before(position, start_) && is_before(position, end_);
    }

private:
    constexpr PublishedRun(MetaIndex start, MetaIndex end) noexcept : start_{start}, end_{end} {}

    // The log builds a run only in the body of mint_published_run, its
    // friend (MetaLog::run_of_).
    friend struct MetaLog;

    MetaIndex start_{};
    MetaIndex end_{};
};

// The side channel for tensor metadata.
//
// The recording ring keeps one cache line per operation, which is far too
// small for a tensor's sizes, strides, type and device. That data lives here
// instead, and each ring slot carries the index of its block. A full buffer
// takes no block, and the record path then keeps the operation out of the ring
// too (try_record of crucible/ValidatedOp.h). An operation in the ring with
// tensors and no index would cost its whole iteration, because
// build_trace_from returns no graph the moment it meets one. The program waits
// for room and records the operation again, or it goes on without it.
struct CRUCIBLE_OWNER MetaLog {
    // The capacity of a log of the default budget: 2^20 records of 176
    // bytes, 176 MiB.
    static constexpr uint32_t DEFAULT_CAPACITY = kMetaLogCapacity;
    // The largest capacity of a log.  It bounds each step of the counters,
    // because a step is at most the capacity of its log.
    static constexpr uint32_t MAX_CAPACITY = kMetaLogMaxCapacity;
    // The records of one segment, the unit of the memory of the log
    // (crucible/LogRows.h).  A segment of 176-byte records is 704 KiB, a whole
    // count of pages.
    static constexpr uint64_t SEGMENT_RECORDS = kMetaLogSegment;
    // The segments of one part of a copy that tells its position (copy_run): 16,384 ops with four
    // records each.  The stage that releases them can park, and each part wakes it at most one
    // time.  With parts of 8 segments, a build of 250,000 such ops took 1 % longer.
    static constexpr uint64_t COPY_SEGMENTS = 16;
    // The smallest capacity: the largest run of one append.
    static constexpr uint64_t MIN_CAPACITY = kMostMetaRunRecords;
    // The free segments with pages that the provisioner holds ahead of the
    // producer (provision_step):
    //   START_READY  a new log, from its constructor on: 11 MiB.  A log with no
    //                provisioner has no other pages, and the provisioner hears of
    //                a first burst only after some hundred microseconds
    //   REST_READY   a log whose consumer got no message for some seconds.  The
    //                producer also holds the segment of its last record.  A thread of
    //                the kernel can fill the unit of a held segment to 2 MiB again
    //                (ReservedRing)
    //   RECORD_READY a log whose producer appends.  A producer with no pause fills
    //                them in about 1 ms, and the stages wake in less than that
    //   MOST_READY   the most, 30 MiB, for a producer that is faster than the steps
    //                of the provisioner.  A host that gives no huge page always has
    //                such a producer, so its log holds them from the first fill on.
    //                There a burst of 57,000 ops with 4 records each takes 56 segments,
    //                and it needs about 40 of them before its start to go at its full pace
    //   BESIDE_READY a log with small pages, for a step of the consumer thread beside
    //                other work.  The producer fills them in 8 ms at 1 us an op, and the
    //                thread takes a step after each millisecond of a packing
    static constexpr std::size_t START_READY = 16;
    static constexpr std::size_t REST_READY = 1;
    static constexpr std::size_t BESIDE_READY = 8;
    static constexpr std::size_t RECORD_READY = START_READY;
    static constexpr std::size_t MOST_READY = 44;
    // The most segments that one turn of a thread with other work makes (provision_beside): a quarter
    // of the ready ones.
    static constexpr std::size_t BESIDE_STEPS = RECORD_READY / 4;
    // The first segments of the log, which keep small pages, so a log at rest gives each huge
    // page back.
    static constexpr ::foundation::alloc::RingSegments SMALL_SEGMENTS{2};
    // The budget of a log that names none: the bytes of DEFAULT_CAPACITY
    // records.
    static constexpr ::fixy::ByteCount DEFAULT_BUDGET{uint64_t{DEFAULT_CAPACITY} * sizeof(TensorMeta)};

    // The capacity of a log of a budget: the largest power of two of records
    // whose bytes fit the budget, at least MIN_CAPACITY and at most
    // MAX_CAPACITY.  The log refuses each record past it, so a refusal follows
    // from the budget alone.
    [[nodiscard]] static constexpr uint64_t capacity_of(::fixy::ByteCount budget) noexcept {
        uint64_t const floor = ::fixy::bit_floor(budget.raw() / sizeof(TensorMeta));
        return ::fixy::clamp(floor, ::fixy::bounds<MIN_CAPACITY, uint64_t{MAX_CAPACITY}>());
    }

    // The count of the records of the tail ring (crucible/ScalarTail.h): the
    // data scalars of an op past its inline slots, and the lengths of its
    // lists.  Only an op of more than five scalars with a data scalar past
    // them, such as a fused optimizer step, or an op with two or more lists,
    // such as a convolution, takes a record.  A model of convolutions gives a
    // tail to about one op of three, so the ring has the capacity of the trace
    // ring (TraceRing::CAPACITY, the check file of crucible/TraceRing.h), and
    // each op of a full trace ring can hold a tail.
    //
    // The memory of the ring follows its use, as the one of the records does
    // (crucible/LogRows.h).  The provisioner starts at the first tail, so a model with
    // no tail costs no memory for the ring.  A producer that passes the ready segments
    // takes one page fault for each 23 tails, on the cold path of a tail.
    static constexpr uint32_t TAIL_CAPACITY = kTailRingCapacity;
    // The tails of one segment of the tail ring.
    static constexpr uint32_t TAIL_SEGMENT = kTailRingSegment;

    // The writers of the counters (the writer of a counter of
    // fixy/Mutation.h): the producer end writes head, the head of the tails
    // and the three counts of refusals, and the consumer end writes tail and
    // the release of the tails.  The log is the owner of each proof, so only
    // the side doors of the log publish a counter.
    struct HeadWriter final {};
    struct TailWriter final {};
    struct TailHeadWriter final {};
    struct TailReleaseWriter final {};
    struct RefusalWriter final {};
    using head_writer = ::fixy::SoleWriterProof<MetaLog, HeadWriter>;
    using tail_writer = ::fixy::SoleWriterProof<MetaLog, TailWriter>;
    using tail_head_writer = ::fixy::SoleWriterProof<MetaLog, TailHeadWriter>;
    using tail_release_writer = ::fixy::SoleWriterProof<MetaLog, TailReleaseWriter>;
    using refusal_writer = ::fixy::SoleWriterProof<MetaLog, RefusalWriter>;

    // The buffers of the records and of the tails (crucible/LogRows.h).
    using RecordRows = detail::MetaRecordRows;
    using TailRows = detail::MetaTailRows;

    // The facts of a log of the budget as a part that holds records (foundation/alloc/PlaceFacts.h).
    // The producer records an op again that the full log refused, or it leaves the op out, and
    // refused_ops counts it.
    using value_type = TensorMeta;
    using place_size = ::fixy::ByteCount;
    [[nodiscard]] static constexpr ::foundation::alloc::PlaceFacts place_facts_of(::fixy::ByteCount budget) noexcept {
        return RecordRows::place_facts_of(::fixy::ElementCount{size_t{capacity_of(budget)}});
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = RecordRows::no_loss;

    // The most memory of a log of the budget: the buffer of its records and the one of its tails.
    [[nodiscard]] static constexpr ::foundation::alloc::MemoryBound
    most_memory_of_budget(::fixy::ByteCount budget) noexcept {
        return RecordRows::most_memory_of_capacity(::fixy::ElementCount{size_t{capacity_of(budget)}})
             + TailRows::most_memory_of_capacity(::fixy::ElementCount{size_t{TAIL_CAPACITY}});
    }

    // The state of the producer lives in its end (fixy/concurrent/SpscEnds.h),
    // on a cache line of its own.  So the line of the producer is never the
    // line of head_ or of tail_, and only the doors of the producer, which
    // take its end, write it.
    //
    // own_head is the copy of the head of the producer: the value of head_
    // after each publish.  It is a wide counter that starts at the start of
    // the log and steps by the records of one append, at most the capacity of
    // the log, so a publish moves it forward with no compare.  own_tail_head is
    // the same copy for the tail ring, whose head steps by one tail.
    //
    // records_at and tails_at are the places of the producer in the two buffers
    // (LogRows::Cursor of crucible/LogRows.h).  The stop of a place holds what
    // the producer knows of tail_ and of tails_released_, so it reads the
    // counter of the consumer only at the stop: one time for each turn, and at
    // each write that finds no room.
    struct alignas(64) producer_state {
        ::fixy::WideMonotonic<MAX_CAPACITY> own_head = ::fixy::mint_wide_monotonic<MAX_CAPACITY>();
        RecordRows::Cursor records_at{};
        ::fixy::WideMonotonic<1> own_tail_head = ::fixy::mint_wide_monotonic<1>();
        TailRows::Cursor tails_at{};
    };
    // own_tail is the copy of the tail of the consumer: the value of tail_
    // after each release.  It is a wide counter that starts at the start of
    // the log and steps by the records of one release, at most the capacity
    // of the log, so a release moves it forward with no compare.  Only the two
    // writes of TailCell write tail_, each takes the consumer end, and each
    // writes the copy too.  So the copy holds the value of tail_.
    // own_tails_released is the same copy for the release of the tail ring.
    //
    // The other members are the state of the provisioner (provision_step), which
    // the thread of the consumer runs: the count of the free segments with pages
    // that it holds, the head that it read last, and its copy of held_ahead_.
    struct alignas(64) consumer_state {
        ::fixy::WideMonotonic<MAX_CAPACITY> own_tail = ::fixy::mint_wide_monotonic<MAX_CAPACITY>();
        ::fixy::WideMonotonic<TAIL_CAPACITY> own_tails_released = ::fixy::mint_wide_monotonic<TAIL_CAPACITY>();
        std::size_t ready = RECORD_READY;
        uint64_t head_seen = 0;
        std::size_t told_ahead = RECORD_READY;
    };

    // The two ends of a log.  The side doors below are the only doors that
    // write a side of the log, and each takes the end of its side.  A door
    // that writes the two sides takes the pair of the two ends of one log.
    using Producer = ::fixy::concurrent::ProducerEnd<MetaLog>;
    using Consumer = ::fixy::concurrent::ConsumerEnd<MetaLog>;
    using EndPair = ::fixy::concurrent::SpscEndPair<MetaLog>;

private:
    // The counter of the tail.  Its two writes take the consumer end, and
    // each one moves the copy of the tail of that end with the counter:
    // publish steps the copy and stores it, and rewind puts the two back to
    // zero.  No other code writes the counter, so the copy holds its value.
    // The test builds check that before and after each release, as an oracle
    // (has_test_oracles of foundation/Platform.h).  The product build holds
    // no such check.
    class TailCell {
    public:
        explicit TailCell(::fixy::WideStart start) noexcept
            : value_{::fixy::mint_atomic_monotonic<uint64_t, tail_writer>(start.value())} {}

        // The tail, with the acquire that pairs with the release store of
        // each write.
        [[nodiscard]] uint64_t get() const noexcept { return value_.get(); }

        // The release of step records: the copy steps by the step, and the
        // counter takes the copy with a release store, with no compare.
        void publish(Consumer& consumer, ::fixy::WideStep<MAX_CAPACITY> step) noexcept CRUCIBLE_NO_THREAD_SAFETY {
            check_copy_(consumer);
            value_.advance_sole_writer_by_wide_step(prove_tail_writer_(), consumer.state_.own_tail, step);
            check_copy_(consumer);
        }

        // The rewind of a reset: the counter and the copy go back to zero.
        void rewind(Consumer& consumer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
            value_.reset_under_quiescence(prove_tail_writer_());
            consumer.state_.own_tail.reset_under_quiescence(::fixy::WideStart::zero());
        }

    private:
        // The oracle: the copy of the consumer end holds the value of the
        // counter.  A write of the counter that does not move the copy, or a
        // second writer, fails it.  The consumer reads its own last store.
        void check_copy_(Consumer const& consumer) const noexcept CRUCIBLE_NO_THREAD_SAFETY {
            if constexpr (::foundation::has_test_oracles) {
                CRUCIBLE_FATAL_INVARIANT(value_.peek_relaxed(prove_tail_writer_()) == consumer.state_.own_tail.get());
            }
        }

        ::fixy::AtomicMonotonic<uint64_t, tail_writer> value_;
    };

    // AtomicMonotonic carries its own alignas(64) and is 64 bytes wide, so
    // head fills bytes 0 through 63 by itself.  The lines after it hold the
    // start, the capacity and the base of the buffer of the records, which no
    // thread writes after the construction.  The sets of the free segments,
    // which both threads write one time for each segment, stand on lines of
    // their own (foundation/alloc/SegmentTurns.h).  The consumer's counter
    // sits alone on a later line, and the state of the producer is in its end.
    // So within a segment, neither thread invalidates a line that the other
    // one reads.  The producer reads its position from the own_head of its end,
    // so an append stores to the line of head and to the line of its end.
    //
    // A thread reading its own counter needs no ordering, because coherence
    // already orders its own accesses. Publishing the counter with a release
    // is what makes the preceding copy visible: a consumer that acquires it
    // sees the entries. That also reaches a consumer that only acquires the
    // recording ring's counter, since this one is released first in program
    // order.
    //
    // Each counter counts the records that passed it from the first record
    // that the log held, and a MetaIndex is such a count.  The counters have
    // 64 bits.  At 2^32 records a 32-bit counter wraps to zero, and the
    // contract of the counter stops the process.  A large model reaches that
    // count in hours.  The turn of a record is its count divided by
    // SEGMENT_RECORDS, and the turn names the segment that holds its slot
    // (crucible/LogRows.h).
    alignas(64)::fixy::AtomicMonotonic<uint64_t, head_writer> head_ =
        ::fixy::mint_atomic_monotonic<uint64_t, head_writer>(0);

    // The start of the log, which the split gives to the producer end as the
    // start of its wide copy of the head (first_producer_state), and to the
    // consumer end as the start of its wide copy of the tail
    // (first_consumer_state).  No thread writes it after the construction.
    ::fixy::WideStart start_ = ::fixy::WideStart::zero();

    // The slots of the records (crucible/LogRows.h).  The producer copy-constructs
    // each record into its slot, and the consumer reads the parts of a published
    // run.
    //
    // Memory
    //   The constructor makes START_READY free segments resident, so the first appends
    //   take no fault.  The provisioner on the thread of the consumer then holds some
    //   free segments with pages ahead of the producer (provision_step).  It runs at the
    //   start of the consumer and when the drain stage tells of a producer that took
    //   some segments (crucible/LogRest.h).
    //   The producer takes the free segments with pages again after their release, so
    //   the memory follows the records that the background still needs.  When no
    //   message comes for some seconds, the consumer gives back each free segment past
    //   REST_READY (give_back_step).
    //
    //   When the provisioner is late, an append takes a page fault for each new page
    //   of its run (residency and the hot path of crucible/LogRows.h).
    //
    // The log puts its range into no registry of hot regions (crucible/warden/Registry.h).
    // A policy fills or locks a whole region, and most of this range has no page on
    // purpose.
    RecordRows records_;

    // Binds the two buffers to the memory node where the producer stays (LogRows::writer_home).  tail is the
    // position of the consumer, and only the provisioner calls it.  The body is in src/MetaLog.cpp.
    void follow_producer_(MetaIndex tail) noexcept;

    // One step toward free segments with pages for the tails: as many as the producer holds, and one
    // more.  So a burst that is at most two times as deep as each one before takes no page fault, and a
    // program with no tail costs no memory.  True when it made a segment resident.
    [[nodiscard]] bool provide_tails_step_(consumer_state const& state, SegmentLines lines) noexcept {
        uint64_t const written = tail_head_.get();
        if (written == 0) return false;
        uint64_t const held = (written - state.own_tails_released.get()) / TAIL_SEGMENT + 1;
        uint64_t const room = ::fixy::saturating_sub(uint64_t{TAIL_CAPACITY / TAIL_SEGMENT}, held);
        return tails_.provide_step(::fixy::min(held + 1, room), populate_refusals_,
                                   ::foundation::alloc::RingSegments{0}, lines);
    }

    // The count of the populates that the kernel refused with an Errno.  The
    // constructor and then the consumer thread write it.
    alignas(64)::fixy::AtomicMonotonic<uint64_t> populate_refusals_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

    // The free segments with pages that the last idle step of the provisioner wanted, for
    // wants_pages.  A rest leaves it.  The thread of the consumer writes it, some times in a run.
    ::fixy::Atomic<std::size_t> held_ahead_{RECORD_READY};

    // The count of the appends that the log refused at its capacity, and of
    // their records.  The producer is the one writer, on the cold path of a
    // full log, and a report reads them.  A refusal follows from the budget
    // alone, so the counts tell how much the budget was too small.  Each
    // count has one writer, so a refusal stores with no locked instruction.
    alignas(64)::fixy::AtomicMonotonic<uint64_t, refusal_writer> refused_ops_ =
        ::fixy::mint_atomic_monotonic<uint64_t, refusal_writer>(0);
    ::fixy::AtomicMonotonic<uint64_t, refusal_writer> refused_records_ =
        ::fixy::mint_atomic_monotonic<uint64_t, refusal_writer>(0);

    // The count of the tails that the full tail ring refused.  The record path
    // drops the op of such a tail (try_record_tailed of crucible/ValidatedOp.h), so
    // this is a count of lost ops.  The producer is the one writer, as for the two
    // counts before it.
    ::fixy::AtomicMonotonic<uint64_t, refusal_writer> refused_tails_ =
        ::fixy::mint_atomic_monotonic<uint64_t, refusal_writer>(0);

    alignas(64) TailCell tail_{::fixy::WideStart::zero()};

    // The tail ring (crucible/ScalarTail.h): its head, which the producer
    // publishes past each tail, its release, which the consumer publishes,
    // and its records.  Each counter counts the tails from the first tail of
    // the log, as head_ and tail_ count the records.  The head is released
    // before the head of the trace ring in the program order of the record
    // path, so a background stage that acquires the head of the trace ring
    // sees each tail of the ops before it.
    alignas(64)::fixy::AtomicMonotonic<uint64_t, tail_head_writer> tail_head_ =
        ::fixy::mint_atomic_monotonic<uint64_t, tail_head_writer>(0);
    alignas(64)::fixy::AtomicMonotonic<uint64_t, tail_release_writer> tails_released_ =
        ::fixy::mint_atomic_monotonic<uint64_t, tail_release_writer>(0);
    TailRows tails_;

public:
    // The caller gives the allocation capability of its context for the
    // records.  The log is empty, it holds the records of DEFAULT_BUDGET, and
    // its first record takes the index zero.
    explicit MetaLog(::foundation::effects::Alloc allocation)
        : MetaLog{allocation, ::fixy::WideStart::zero(), DEFAULT_BUDGET} {}

    // The address space of one log, which no log holds yet: the records and the tails.
    class MappedLog final {
    private:
        friend struct MetaLog;

        MappedLog(RecordRows::MappedRows records, TailRows::MappedRows tails) noexcept
            : records_{std::move(records)}, tails_{std::move(tails)} {}

        RecordRows::MappedRows records_;
        TailRows::MappedRows tails_;
    };

    // Reserves the address space of a log that holds the records of the budget
    // (capacity_of), or gives the error number of the host.  The allocation capability
    // proves that the context can take the two reservations.  The caller asks for huge
    // pages only with the setting of its host in hand (log_pages_of).
    [[nodiscard]] static ::fixy::Result<MappedLog, ::foundation::os::Errno>
    try_map(::foundation::effects::Alloc allocation, ::fixy::ByteCount budget, LogPages pages) noexcept {
        CRUCIBLE_TRY(records,
                     RecordRows::try_map(allocation, capacity_of(budget), ::fixy::some(SMALL_SEGMENTS), pages));
        CRUCIBLE_TRY(tails, TailRows::try_map(allocation, TAIL_CAPACITY));
        return MappedLog{std::move(records), std::move(tails)};
    }

    // The log is empty, and its first record takes the index start.  A test puts the
    // counters near the end of a segment, or near the wrap of 32 bits, with it.  A
    // WideStart is below 2^62, which its one door from a value checks one time, so each
    // append of the log steps with no compare.
    //
    // The constructor makes the START_READY segments resident, before any
    // producer, so the first appends take no fault at each pace.  That takes about
    // 1 ms with huge pages, and about 5 ms with small ones.
    MetaLog(::foundation::effects::Alloc allocation, MappedLog mapped, ::fixy::WideStart start)
        : head_{::fixy::mint_atomic_monotonic<uint64_t, head_writer>(start.value())},
          start_{start},
          records_{allocation, std::move(mapped.records_)},
          tail_{start},
          tails_{allocation, std::move(mapped.tails_)} {
        // The small segments come first, so the producer starts in them.
        while (records_.provide_step(START_READY, populate_refusals_, ::foundation::alloc::RingSegments{0})) {}
    }

    // The same for a caller that cannot go on without the log.  A host that cannot reserve the
    // address space ends the process, as an allocation of the records would.
    MetaLog(::foundation::effects::Alloc allocation, ::fixy::WideStart start, ::fixy::ByteCount budget = DEFAULT_BUDGET,
            LogPages pages = LogPages::small)
        : MetaLog{allocation,
                  try_map(allocation, budget, pages).expect("the host reserves the address space of a metadata log"),
                  start} {}

    ~MetaLog() = default;

    // The count of the records that the log holds.
    [[nodiscard]] uint64_t capacity() const noexcept { return records_.capacity(); }

    // The count of the segments of the records that the producer reached before the
    // provisioner made them resident.  The foreground reads it for a report.
    [[nodiscard]] uint64_t late_segments() const noexcept { return records_.cold_takes(); }

    // The count of the segments of the records whose lines the consumer wrote to the memory, because
    // the producer ran in another L3 group (SegmentLines).  Any thread can read it for a report.
    [[nodiscard]] uint64_t evicted_segments() const noexcept { return records_.evicted_segments(); }

    // The count of the free segments of the records with pages, for a report or a test.
    // Any thread can read it, and the count can change after the read.
    [[nodiscard]] std::size_t ready_segments() const noexcept { return records_.ready_segments(); }

    // True when fewer free segments have pages than the last idle step of the provisioner wanted.  A
    // step of the provisioner then finds work.  Any thread can read it.  A thread that
    // follows the producer asks, so it wakes no provisioner for a log that uses its segments again.
    // O(1).
    [[nodiscard]] bool wants_pages() const noexcept { return ready_segments() < held_ahead_.load_acquire(); }

    // The count of the populates that the kernel refused with an Errno.  A
    // kernel below 5.14 refuses none: its segments fault in at their first
    // touch, and late_segments counts them.
    [[nodiscard]] uint64_t populate_refusals() const noexcept { return populate_refusals_.get(); }

    // The count of the appends that the log refused at its capacity, and of
    // their records, from the start of the log.  A reset keeps them.
    [[nodiscard]] uint64_t refused_ops() const noexcept { return refused_ops_.get(); }
    [[nodiscard]] uint64_t refused_records() const noexcept { return refused_records_.get(); }

    // The count of the tails that the full tail ring refused, each with its op, from
    // the start of the log.  A reset keeps it.
    [[nodiscard]] uint64_t refused_tails() const noexcept { return refused_tails_.get(); }

    // The provisioner: the steps of provision_step until none finds work.  Only the
    // thread of the consumer runs it.
    static void provision(Consumer& consumer) noexcept {
        while (provision_step(consumer, ProvisionerLoad::idle)) {}
    }

    // One step of the provisioner: makes one free segment resident when fewer than
    // the wanted count have pages.  The count is RECORD_READY for a producer that appends.
    // When a step finds less than half of the wanted segments left, the producer is faster
    // than the steps, and the count doubles, up to MOST_READY.  It falls only at a rest,
    // because the segments of a burst come back ready.  While the kernel gives small pages,
    // a step takes longer than the producer needs for a segment, so the count is MOST_READY,
    // also before the first record.  The step writes only into a free segment that it
    // took, so it runs beside the producer.  True when it made a segment resident.  So a
    // caller that reads a stop between two steps waits for at most one segment, about
    // 0.4 ms.  Complexity: one load of the head, and the calls and the faults of one
    // segment at most (LogRows::kFillParts).
    //
    // A step of a thread with other work wants at most RECORD_READY segments.  The
    // thread takes the other steps when it has no work.
    //
    // A segment of small pages takes about 0.4 ms.  When the pipeline is behind the program, each
    // region waits for that time, and the program then waits at the full trace ring.  So a step beside
    // other work wants only BESIDE_READY segments there.
    //
    // lines tells where the lines of the new pages go (SegmentLines), as for release_to.
    //
    // The new pages come from the memory node of the producer.  After the producer moved to another node
    // and stayed there for some segments, the step first binds the two buffers to that node, with at most
    // three calls of the kernel for each (LogRows::bind_to).
    [[nodiscard]] static bool provision_step(Consumer& consumer, ProvisionerLoad load,
                                             SegmentLines lines = SegmentLines::in_caches) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *consumer.owner_;
        consumer_state& state = consumer.state_;
        uint64_t const head = log.head_.get();
        bool const has_moved = head != state.head_seen;
        if (has_moved) {
            state.head_seen = head;
            // A log that comes from a rest has few segments, and that tells no pace.
            if (state.ready < RECORD_READY)
                state.ready = RECORD_READY;
            else if (2 * log.records_.ready_segments() < state.ready)
                state.ready = ::fixy::min(2 * state.ready, MOST_READY);
        }
        log.follow_producer_(released(consumer));
        // A log at rest stays small on each host.
        bool const has_small_pages = log.records_.has_small_pages();
        if (state.ready >= RECORD_READY && has_small_pages) state.ready = MOST_READY;
        bool const is_idle = load == ProvisionerLoad::idle;
        if (is_idle && state.ready != state.told_ahead) {
            state.told_ahead = state.ready;
            log.held_ahead_.store_release(state.ready);
        }
        std::size_t const wanted =
            is_idle ? state.ready : ::fixy::min(state.ready, has_small_pages ? BESIDE_READY : RECORD_READY);
        // After a rest, a huge page gives the first segments in less time than small pages.
        return log.records_.provide_step(wanted, log.populate_refusals_, SMALL_SEGMENTS, lines)
            || (is_idle && state.ready >= RECORD_READY && log.provide_tails_step_(state, lines));
    }

    // The steps of one turn of a thread with other work: at most BESIDE_STEPS of them, up to the first
    // one that finds no work.  A producer with no pause takes more than one segment between two turns.
    // A segment of small pages takes about 0.4 ms, so the turn ends after the first one of them.  With
    // huge pages, BESIDE_STEPS segments take about 0.1 ms.  True when a step made a segment resident.
    [[nodiscard]] static bool provision_beside(Consumer& consumer,
                                               SegmentLines lines = SegmentLines::in_caches) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        std::size_t made = 0;
        while (made < BESIDE_STEPS && provision_step(consumer, ProvisionerLoad::busy, lines)) {
            ++made;
            // A kernel that has no huge page left gives the first small ones in this turn.
            if (has_small_pages(consumer)) break;
        }
        return made != 0;
    }

    // True when the kernel gave small pages to the last segments, so the log holds
    // MOST_READY free segments while its producer appends (LogRows).
    [[nodiscard]] static bool has_small_pages(Consumer const& consumer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return consumer.owner_->records_.has_small_pages();
    }

    // One step of a log at rest: gives the pages of one free segment back to the
    // kernel, down to REST_READY free segments of the records and none of the tails.
    // True when a segment went back.  The thread of the consumer calls it when no
    // message came for some time.  The producer can append beside it: a step takes
    // only a segment that no turn holds.  Complexity: three calls of the kernel for a
    // unit of a huge page, and one for each cold segment of a unit with a live one.
    [[nodiscard]] static bool give_back_step(Consumer& consumer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *consumer.owner_;
        consumer.state_.ready = REST_READY;
        return log.records_.give_back_step(REST_READY) || log.tails_.give_back_step(0);
    }

    MetaLog(const MetaLog&) = delete("SPSC buffer is pinned to producer/consumer thread pair");
    MetaLog& operator=(const MetaLog&) = delete("SPSC buffer is pinned to producer/consumer thread pair");
    MetaLog(MetaLog&&) = delete("SPSC buffer is pinned to producer/consumer thread pair");
    MetaLog& operator=(MetaLog&&) = delete("SPSC buffer is pinned to producer/consumer thread pair");

    // The first state of the producer end: the start of the log, where the
    // constructor put the head and the tail, so a log that starts at an index
    // gives its producer that position.  The split of a log runs one time,
    // after its construction and before either end goes to its thread.
    [[nodiscard]] static producer_state first_producer_state(MetaLog const& log) noexcept {
        return producer_state{.own_head = ::fixy::mint_wide_monotonic<MAX_CAPACITY>(log.start_),
                              .records_at = RecordRows::cursor_at(log.start_.value())};
    }

    // The first state of the consumer end: the start of the log, where the
    // constructor put the tail.
    [[nodiscard]] static consumer_state first_consumer_state(MetaLog const& log) noexcept {
        return consumer_state{.own_tail = ::fixy::mint_wide_monotonic<MAX_CAPACITY>(log.start_),
                              .head_seen = log.start_.value()};
    }

    // A run of records whose places at the head are free (try_reserve_records).  The token holds
    // the run itself, so the put writes the records that the reservation counted and no others.
    // It has no destructor work, and it only moves.  A token that the producer drops leaves the
    // log as it was.  The producer puts or drops one token before it asks for the next one.
    class [[nodiscard]] ReservedRecords {
    public:
        ReservedRecords(ReservedRecords const&) = delete("one reservation takes the places of one run");
        ReservedRecords& operator=(ReservedRecords const&) = delete("one reservation takes the places of one run");
        ReservedRecords(ReservedRecords&&) noexcept = default;
        ReservedRecords& operator=(ReservedRecords&&) noexcept = default;
        ~ReservedRecords() = default;

    private:
        explicit constexpr ReservedRecords(MetaRun const& run) noexcept : run_{run} {}
        friend struct MetaLog;

        MetaRun run_;
    };

    // Reserves the places of a run at the head, or gives no token when the log is full.  An empty
    // run finds room in each log.  The log does not change, and a refusal counts nothing, because
    // the caller can wait for room and ask again.  A caller that gives the op of the run up says
    // so (count_refused_op).  Only the producer fills the log, so the places stay free until the
    // put.  O(1).
    [[nodiscard, gnu::hot]] CRUCIBLE_INLINE static ::fixy::Option<ReservedRecords>
    try_reserve_records(Producer& producer, MetaRun metas) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        if (!has_places_up_to_(producer, producer.state_.own_head.get() + metas.view().size())) [[unlikely]]
            return ::fixy::none;
        return ::fixy::Option<ReservedRecords>::some(ReservedRecords{metas});
    }

    // Appends the run of a token and gives the index of its first record, or the index none for an
    // empty run, which writes nothing.  O(1) for each record.
    [[nodiscard, gnu::hot]] CRUCIBLE_INLINE static MetaIndex put_records(Producer& producer,
                                                                         ReservedRecords&& reserved) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_LET_ELSE(records, reserved.run_.count(), MetaIndex::none());
        return write_run_(producer, reserved.run_, records);
    }

    // Appends a run, for a caller that never gives a run again.  Gives the index of the first
    // record, or the index none for an empty run.  A full log counts the op of the run as refused and
    // gives the index none too.  The append needs no token, because nothing stands between the test and
    // the write.  O(1) for each record.
    [[nodiscard]] CRUCIBLE_INLINE static MetaIndex try_append(Producer& producer, MetaRun metas)
        CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_LET_ELSE(records, metas.count(), MetaIndex::none());
        if (!has_places_up_to_(producer, producer.state_.own_head.get() + records.raw())) [[unlikely]] {
            count_refused_op(producer, records.raw());
            return MetaIndex::none();
        }
        return write_run_(producer, metas, records);
    }

    // Counts one op that the producer gives up, because the log has no room for its records,
    // at least one, or for its tail.  Cold: only a full log or a full tail ring reaches it.
    CRUCIBLE_COLD static void count_refused_op(Producer& producer, uint64_t records) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        producer.owner_->count_refusal_(records);
    }
    CRUCIBLE_COLD static void count_refused_tail(Producer& producer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        producer.owner_->count_refused_tail_();
    }

    // A free place at the head of the tail ring (try_reserve_tail), with the rules of
    // ReservedRecords.
    class [[nodiscard]] ReservedTail {
    public:
        ReservedTail(ReservedTail const&) = delete("one reservation takes the place of one tail");
        ReservedTail& operator=(ReservedTail const&) = delete("one reservation takes the place of one tail");
        ReservedTail(ReservedTail&&) noexcept = default;
        ReservedTail& operator=(ReservedTail&&) noexcept = default;
        ~ReservedTail() = default;

    private:
        explicit constexpr ReservedTail() noexcept = default;
        friend struct MetaLog;
    };

    // Reserves the place of one more tail, or gives no token when the tail ring is full.  The ring
    // does not change, and a refusal counts nothing.  Only the producer fills the ring, so the place
    // stays free until the put.  Only a tail past the stop of the place reads the counter of the
    // consumer.  O(1).
    [[nodiscard]] CRUCIBLE_INLINE static ::fixy::Option<ReservedTail>
    try_reserve_tail(Producer const& producer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog const& log = *producer.owner_;
        producer_state const& state = producer.state_;
        if (!log.tails_.has_room(state.tails_at, state.own_tail_head.get() + 1,
                                 [&log] noexcept { return log.tails_released_.get(); })) [[unlikely]]
            return ::fixy::none;
        return ::fixy::Option<ReservedTail>::some(ReservedTail{});
    }

    // The append of a pure caller, with the gate of TraceRing::try_append_pure:
    // the row of the context of the caller is empty, and its source permits no
    // atom.  A context narrowed with in_row keeps its source, so a narrowed
    // context of a test, an init step or a background stage fails the gate.
    template <::foundation::effects::IsCtx Ctx>
        requires ::fixy::IsPure<::foundation::effects::row_type_of_t<Ctx>>
              && ::foundation::effects::CtxHasPureSource<Ctx>
    [[nodiscard]] CRUCIBLE_INLINE static MetaIndex try_append_pure(Ctx const&, Producer& producer, MetaRun metas)
        CRUCIBLE_NO_THREAD_SAFETY {
        return try_append(producer, metas);
    }

    // Puts a copy of the tail, with the position of its op in the trace ring,
    // into the reserved place at the head of the tail ring, and publishes the
    // head past it.  The write and the publish are one call, so each published
    // tail is a written one.  The caller keeps its own tail as it was.  The
    // release of the publish carries the record to the consumer.  O(1).
    static void put_tail(Producer& producer, ReservedTail&& /*reserved*/, ScalarTail const& tail,
                         TracePosition position) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *producer.owner_;
        producer_state& state = producer.state_;
        ::fixy::FixedArray<ScalarTail, 1> record{tail};
        record.update(::fixy::index<0>(),
                      [position](ScalarTail& written) noexcept { written.set_trace_position(position); });
        log.tails_.put(state.tails_at, state.own_tail_head.get(), TailRows::Run::of(record.view()),
                       [&log] noexcept { return log.tails_released_.get(); });
        log.tail_head_.advance_sole_writer_by_wide_step(prove_tail_head_writer_(), state.own_tail_head,
                                                        ::fixy::WideStep<1>::one());
    }

    // Puts a tail, for a caller that never gives it again: false when the ring is full, which then
    // stays as it was and counts the op of the tail as refused.
    [[nodiscard]] static bool try_put_tail(Producer& producer, ScalarTail const& tail, TracePosition position) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_LET_ELSE(place, try_reserve_tail(producer), (count_refused_tail(producer), false));
        put_tail(producer, std::move(place), tail, position);
        return true;
    }

    // The position past the last tail that the producer published, with the
    // acquire that makes each tail before it visible, and the position past
    // the last tail that the consumer released.
    [[nodiscard]] TailRecord tails_produced() const noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return TailRecord{tail_head_.get()};
    }
    [[nodiscard]] TailRecord tails_released() const noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return TailRecord{tails_released_.get()};
    }

    // Copies the published tail at index, which the consumer has not
    // released.  A reader that keeps the tail after the release keeps this
    // copy, and no reference into the ring.  The index comes from a stage
    // that read the head of the tails, so the door checks it against the two
    // counters in each build: a tail past the head is not written yet, and a
    // released one can hold the tail of a later op.  O(1).
    [[nodiscard]] ScalarTail copy_tail(TailRecord index) const noexcept CRUCIBLE_NO_THREAD_SAFETY {
        const uint64_t raw = ::fixy::bit_cast<uint64_t>(index);
        CRUCIBLE_FATAL_INVARIANT(raw < tail_head_.get() && raw >= tails_released_.get());
        return tails_.at(raw);
    }

    // Releases each tail before floor, so the producer can write new tails
    // over their records.  A floor at or before the release releases
    // nothing, and a floor past the head ends the process, as release_to
    // does for the records.  Complexity: O(1).
    static void release_tails_to(Consumer& consumer, TailRecord floor,
                                 SegmentLines lines = SegmentLines::in_caches) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *consumer.owner_;
        const uint64_t released = consumer.state_.own_tails_released.get();
        const uint64_t target = ::fixy::bit_cast<uint64_t>(floor);
        if (target <= released) return;
        CRUCIBLE_FATAL_INVARIANT(target <= log.tail_head_.get());
        log.tails_.leave_turns(released, target, lines);
        log.tails_released_.advance_sole_writer_by_wide_step(
            prove_tail_release_writer_(), consumer.state_.own_tails_released,
            ::fixy::WideStep<TAIL_CAPACITY>::check_within_bound(target - released));
    }

    // The tail as the consumer end last stored it: the copy of its end, with
    // no load.
    [[nodiscard]] static MetaIndex released(Consumer const& consumer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return MetaIndex{consumer.state_.own_tail.get()};
    }

    // The head that the producer published, with the acquire that makes each
    // record before it visible to the consumer.
    [[nodiscard]] static MetaIndex produced(Consumer const& consumer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return MetaIndex{consumer.owner_->head_.get()};
    }

    // Releases each record before floor, so the producer can write new
    // records over their slots.  This is the one door that moves the tail.
    // A floor at or before the tail releases nothing.  The floor is a
    // position that another stage or a drain computed, such as the floor of
    // a commit marker, so the door checks it against the head in each build:
    // a tail past the head would give the producer slots that it did not
    // write, and the next drain would read slots that no producer published.
    // The step from the tail to the
    // floor is then at least one, and at most the capacity, because the log
    // holds at most its capacity of records from the tail to the head.  No
    // load shows that second bound to the compiler, so the door of the step
    // checks it against MAX_CAPACITY, one compare.  lines tells where the lines
    // of each segment go that ends before the floor (SegmentLines), and the
    // write of them to the memory comes before the release.  Complexity: O(1)
    // for each segment that ends, beside that write.
    static void release_to(Consumer& consumer, MetaIndex floor, SegmentLines lines = SegmentLines::in_caches) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        const MetaIndex tail = released(consumer);
        if (is_at_or_after(tail, floor)) return;
        CRUCIBLE_FATAL_INVARIANT(is_at_or_after(produced(consumer), floor));
        // The turns end before the publish, so a producer that sees the new tail sees their
        // segments free.
        consumer.owner_->records_.leave_turns(tail.raw(), floor.raw(), lines);
        advance_tail_(consumer, ::fixy::WideStep<MAX_CAPACITY>::check_within_bound(floor.raw() - tail.raw()));
    }

    // The end of the segment that holds the tail.  A release up to it gives one segment back to the
    // producer, and a release up to an earlier floor gives none.  O(1).
    [[nodiscard]] static MetaIndex next_segment_end(Consumer const& consumer) noexcept {
        return MetaIndex{(released(consumer).raw() / SEGMENT_RECORDS + 1) * SEGMENT_RECORDS};
    }

    // The CPU of the producer when it took its last segment, or none before the first record.  It is
    // a hint: Linux can move the producer at each moment (LogRows::writer_cpu).
    [[nodiscard]] static ::fixy::Option<::foundation::algebra::lattices::CpuIndex>
    producer_cpu(Consumer const& consumer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        return consumer.owner_->records_.writer_cpu();
    }

    // Empties the log: each counter and each copy of a counter go back to
    // zero.  Every counter here moves backwards, which the monotonicity
    // contract otherwise forbids.  The door takes the pair of the two ends of
    // the log, so the thread is in the frame of the two sides of the log, and
    // no other thread is in a frame of it.  Only a pair door builds a pair,
    // from the two ends of one split, so two frames of two logs give no pair
    // (neg_metalog_nested_frames_of_two_logs).  A reset of a log whose
    // consumer another thread can hold thus does not compile.
    //
    // Only a test and a bench reset a log.  The turn of the last record can end
    // before its last row, and its pages then stay past each give_back_step, until
    // a record takes the segment again (SegmentTurns::leave_unfilled).
    static void reset(EndPair& ends) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        Producer& producer = ends.producer();
        Consumer& consumer = ends.consumer();
        MetaLog& log = *producer.owner_;
        producer_state& state = producer.state_;
        log.records_.leave_each_turn(state.records_at, consumer.state_.own_tail.get(), state.own_head.get());
        log.tails_.leave_each_turn(state.tails_at, consumer.state_.own_tails_released.get(), state.own_tail_head.get());
        log.head_.reset_under_quiescence(prove_head_writer_());
        log.tail_.rewind(consumer);
        state.own_head.reset_under_quiescence(::fixy::WideStart::zero());
        log.tail_head_.reset_under_quiescence(prove_tail_head_writer_());
        log.tails_released_.reset_under_quiescence(prove_tail_release_writer_());
        state.own_tail_head.reset_under_quiescence(::fixy::WideStart::zero());
        consumer.state_.own_tails_released.reset_under_quiescence(::fixy::WideStart::zero());
        consumer.state_.head_seen = 0;
        // The resets above state each counter, so the check is an oracle of
        // the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        log.head_.get() == 0 && log.tail_.get() == 0 && consumer.state_.own_tail.get() == 0
                            && state.records_at.stop == 0 && state.own_head.get() == 0);
    }

    // Copies the published run into dst, one record for each element of dst,
    // so dst holds the count of the run.  The copy takes one part for each
    // row of neighbor segments of the run.  The tail moves past a run when the
    // consumer releases it.  The producer then writes new records over those slots.  A
    // reader that keeps the records after the release keeps this copy, and no
    // reference into the buffer.  The run comes from mint_published_run, so
    // the producer published each record of it, and no release freed one.
    void copy_run(PublishedRun run, ::fixy::View<TensorMeta> dst) const CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(dst.size() == run.count());
        if (dst.size() == 0) return;
        const MetaIndex start = run.start();
        const uint64_t count = dst.size();
        uint64_t copied = 0;
        records_.visit_parts(start.raw(), count, [&copied, dst](::fixy::View<const TensorMeta> part) noexcept {
            ::fixy::copy(dst.window(copied, part.size()).expect("the records fit in the destination of the copy"), part)
                .expect("the two windows of the copy hold the same count");
            copied += part.size();
        });
        // The first and the last record of the copy are the records at the
        // two ends of the run.  A split of the run at the wrong slot puts a
        // different record at one end.
        CRUCIBLE_POST(0, *dst.get(0).expect("the copy holds its first record") == record_at_(start.raw()));
        CRUCIBLE_POST(0, *dst.get(count - 1).expect("the copy holds its last record")
                             == record_at_(start.raw() + count - 1));
    }

    // The same copy into the run of a frame.  The copy takes the ViewMut of
    // the frame, so it is the one writer of the run.  The form above takes
    // the plain View of an arena run, which no frame lends.
    template <class Brand, std::size_t Extent>
    void copy_run(PublishedRun run, ::fixy::ViewMut<TensorMeta, Brand, Extent> dst) const CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(dst.size() == run.count());
        if (dst.size() == 0) return;
        const MetaIndex start = run.start();
        const uint64_t count = dst.size();
        dst = ::fixy::reborrow(std::move(dst), [this, start, count](auto lent) noexcept {
            // The rest of the run gets a dynamic extent, which each split keeps.
            auto [none_yet, rest] = ::fixy::split_at(std::move(lent), 0).expect("no record fits each run");
            static_cast<void>(::fixy::copy(std::move(none_yet), ::fixy::View<const TensorMeta>{}));
            records_.visit_parts(start.raw(), count, [&rest](::fixy::View<const TensorMeta> part) noexcept {
                auto [front, back] = ::fixy::split_at(std::move(rest), part.size()).expect("a part fits the run");
                ::fixy::copy(std::move(front), part).expect("the two windows of the copy hold the same count");
                rest = std::move(back);
            });
        });
        // The checks of the form above, through a read of the run.
        const ::fixy::View<TensorMeta const> copied = dst.view();
        CRUCIBLE_POST(0, *copied.get(0).expect("the copy holds its first record") == record_at_(start.raw()));
        CRUCIBLE_POST(0, *copied.get(count - 1).expect("the copy holds its last record")
                             == record_at_(start.raw() + count - 1));
    }

    // The same copy through the write lease of a new run of an arena
    // (ArenaWriteLease of foundation/core/BumpArena.h).  The arena gives the
    // run no fill, so each element takes one write, the copy of its record.
    // Each element starts in the copy constructor of TensorMeta from the
    // record of the buffer, and never over bytes.  The lease holds the count
    // of the run, and the door of the lease ends the process when an element
    // has no write.
    //
    // The copy calls tell with a position after each COPY_SEGMENTS segments and at the end of the
    // run.  It is through with each record of the run before that position, and it reads none of
    // them again.  So the consumer can release them while the copy goes on.  The positions only
    // grow, and the last one is the end of the run.  A run with no record makes no call.
    template <class Tell>
        requires std::is_nothrow_invocable_r_v<void, Tell const&, MetaIndex>
    void copy_run(PublishedRun run, ::fixy::ArenaWriteLease<TensorMeta>& dst, Tell const& tell) const
        CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(dst.remaining() == run.count());
        constexpr uint64_t kPart = COPY_SEGMENTS * SEGMENT_RECORDS;
        uint64_t const end = run.start().raw() + run.count();
        for (uint64_t start = run.start().raw(); start < end;) {
            uint64_t const next = ::fixy::min(end, (start / kPart + 1) * kPart);
            records_.visit_parts(start, next - start,
                                 [&dst](::fixy::View<const TensorMeta> part) noexcept { dst.put_run(part); });
            tell(MetaIndex{next});
            start = next;
        }
    }

    // Lends the records of the published run to body in their place, and copies none.  body
    // gets a View of const of each part of the run, one for each row of neighbor segments that
    // holds records of it, in the order of the run.  A run with no record makes no call.  body
    // gives true to go on, and the walk ends at the first false, which is also the answer.
    //
    // The records stay while the consumer releases none of them, so the caller keeps the rule
    // of a published run up to the end of the call.  The View ends with the call of body.
    // Complexity: O(the segments of the run) beside the calls.
    template <class Body>
        requires std::is_nothrow_invocable_r_v<bool, Body&, ::fixy::View<TensorMeta const>>
    [[nodiscard]] bool walk_run(PublishedRun run, Body&& body) const CRUCIBLE_NO_THREAD_SAFETY {
        return records_.walk_parts(run.start().raw(), run.count(), body);
    }

    // Copies the record at the position index of the published run, with the
    // rule of copy_run.
    [[nodiscard]] TensorMeta copy_record(PublishedRun run, MetaIndex index) const CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(run.holds(index));
        return record_at_(index.raw());
    }

    // True when the record lies in a slot of the log, such as for a test that
    // no op of a built graph points into the log.  The test compares
    // addresses only, and it gives no reference into a slot, because the
    // producer writes a new record into a slot after its release.
    [[nodiscard]] bool holds_record(TensorMeta const& record) const noexcept { return records_.holds(record); }

    // The two counters are read at different instants while both threads run,
    // so the difference is a snapshot of a value that was never simultaneously
    // true. The return type says so and forces the caller to acknowledge it.
    //
    // The function reads the tail first.  The head that it reads next is at
    // least that tail, and the difference does not wrap.  The tail can move
    // between the two reads, and the difference is then larger than the log
    // holds.  The result stops at the capacity, which is at most
    // MAX_CAPACITY, so it fits 32 bits.
    [[nodiscard]] ::fixy::Stale<uint32_t> size() const CRUCIBLE_NO_THREAD_SAFETY {
        const uint64_t tail_seen = tail_.get();
        const uint64_t live = head_.get() - tail_seen;
        return ::fixy::Stale<uint32_t>::at_infinity(static_cast<uint32_t>(live < capacity() ? live : capacity()));
    }

    // The position past the last record that the producer published, with
    // the acquire that makes each record before it visible.
    [[nodiscard]] MetaIndex total_produced() const noexcept CRUCIBLE_NO_THREAD_SAFETY { return MetaIndex{head_.get()}; }

    // The position past the last record that the consumer released.
    [[nodiscard]] MetaIndex total_released() const noexcept CRUCIBLE_NO_THREAD_SAFETY { return MetaIndex{tail_.get()}; }

private:
    // The proofs of the writers of the counters.  The doors of a side make
    // the proof of its side, and the end of the side that each door takes
    // proves the one writer.  Only the two writes of TailCell make the proof
    // of the tail, and each takes the consumer end.
    [[nodiscard]] static constexpr head_writer prove_head_writer_() noexcept { return {}; }

    [[nodiscard]] static constexpr tail_writer prove_tail_writer_() noexcept { return {}; }

    [[nodiscard]] static constexpr tail_head_writer prove_tail_head_writer_() noexcept { return {}; }

    [[nodiscard]] static constexpr tail_release_writer prove_tail_release_writer_() noexcept { return {}; }

    // Only count_refusal_ and count_refused_tail_ make the proof of the counts of
    // refusals, and only doors of the producer end call them.
    [[nodiscard]] static constexpr refusal_writer prove_refusal_writer_() noexcept { return {}; }

    // The run from start up to end, for mint_published_run, which checked it
    // against the two counters.
    [[nodiscard]] static constexpr PublishedRun run_of_(MetaIndex start, MetaIndex end) noexcept {
        return PublishedRun{start, end};
    }
    template <class View>
        requires MetaLogConsumerViewArg<View>
    friend ::fixy::Option<PublishedRun> mint_published_run(View view, MetaIndex start, MetaIndex end) noexcept;

    // Releases the step records after the tail.  The step is at least one
    // record and at most MAX_CAPACITY, so the release moves the tail forward
    // with no compare, and it loads nothing from tail (the wide counter of
    // fixy/Mutation.h).  The door is private, because a step compares
    // nothing with the head: release_to checks the floor and then calls it.
    // A release of a run follows the copy of the run in the program order of
    // the consumer, and the release store of tail carries that order to the
    // producer.
    static void advance_tail_(Consumer& consumer, ::fixy::WideStep<MAX_CAPACITY> step) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        consumer.owner_->tail_.publish(consumer, step);
    }

    // The count of the records of a run that is not empty (RingRun::count).
    using RunRecords = ::fixy::Ranged<1, kMostMetaRunRecords>;

    // True when each place before the end is free, from the head on.  A stop that says there is room is
    // always right, because the real counter only ever frees more.  Only a run past the stop needs the
    // cross-core read.
    [[nodiscard]] CRUCIBLE_INLINE static bool has_places_up_to_(Producer const& producer, uint64_t end) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog const& log = *producer.owner_;
        return log.records_.has_room(producer.state_.records_at, end, [&log] noexcept { return log.tail_.get(); });
    }

    // Writes a run into the free places at the head, publishes it, and gives the index of its first
    // record.  The producer end proves the one writer of the counter and of the slots it is about to
    // fill, which the thread-safety analysis cannot express, so it is suppressed here.  The publish
    // loads nothing from the head.  O(1) for each record.
    [[nodiscard]] CRUCIBLE_INLINE static MetaIndex write_run_(Producer& producer, MetaRun const& metas,
                                                              RunRecords records) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *producer.owner_;
        producer_state& state = producer.state_;
        const uint64_t head = state.own_head.get();
        // The buffer copies each record into its slot, and a run past the end of a segment
        // goes on in the segment of the next turn.
        log.records_.put(state.records_at, head, metas, [&log] noexcept { return log.tail_.get(); });
        // A record spans three cache lines, so the buffer asks for each line of the next
        // slot.  Issuing them before the publishing store rather than after gives them
        // the whole of the caller's remaining work to complete in.  The prefetch itself has
        // no bearing on when the copy above becomes visible.  It asks to read, for the
        // reason that the prefetches of the TraceRing state.
        log.records_.prefetch(state.records_at, head + records.raw());
        // This release publishes the copy to the consumer.  The step of the run proves
        // the order of the publish (the wide counter of fixy/Mutation.h).
        log.head_.advance_sole_writer_by_wide_step(prove_head_writer_(), state.own_head,
                                                   ::fixy::WideStep<MAX_CAPACITY>::of(records));
        // The index is the one from before the publish.  The one after it names the slot past
        // the run, and every reader would skip the run.
        return MetaIndex{head};
    }

    // The record in the slot of index, which a published run holds.
    [[nodiscard]] TensorMeta const& record_at_(uint64_t index) const noexcept { return records_.at(index); }

    // Counts one append of records records that the log refused at its
    // capacity.  Cold: only a full log reaches it.  The producer is the one
    // writer, so each count steps from its own value with a release store.
    // records is at least one (an empty run finds room in each log), so each step
    // moves forward.
    CRUCIBLE_COLD void count_refusal_(uint64_t records) noexcept {
        uint64_t const ops = refused_ops_.peek_relaxed(prove_refusal_writer_());
        refused_ops_.advance_sole_writer_by_proof_from(prove_refusal_writer_(), ops, ops + 1);
        uint64_t const refused = refused_records_.peek_relaxed(prove_refusal_writer_());
        refused_records_.advance_sole_writer_by_proof_from(prove_refusal_writer_(), refused, refused + records);
    }

    // Counts one tail that the full tail ring refused.  Cold: only a full tail ring
    // reaches it.
    CRUCIBLE_COLD void count_refused_tail_() noexcept {
        uint64_t const refused = refused_tails_.peek_relaxed(prove_refusal_writer_());
        refused_tails_.advance_sole_writer_by_proof_from(prove_refusal_writer_(), refused, refused + 1);
    }
};

// The run of the records from start up to end, when the producer published
// each one and the consumer released none, or no value.  The mint reads the
// head first and the tail next, each with an acquire.  The head only grows,
// so each record before the head that it read stays published.  The tail
// that it reads next is at most the head at that instant, so the run holds
// at most the capacity of the log.  The two counters move on other threads, so the
// check runs at run time, one time for each run.  Complexity: O(1).
template <class View>
    requires MetaLogConsumerViewArg<View>
[[nodiscard]] ::fixy::Option<PublishedRun> mint_published_run(View view, MetaIndex start, MetaIndex end) noexcept {
    const MetaIndex head = view->total_produced();
    const MetaIndex tail = view->total_released();
    if (is_before(start, tail) || is_before(end, start) || is_before(head, end)) return ::fixy::none;
    return ::fixy::some(MetaLog::run_of_(start, end));
}

// An append count that has already been checked against the largest run of
// one append (kMostMetaRunRecords). Asking for more records than that is not a
// transient failure that a retry clears: no state of the consumer can ever
// satisfy it, so the request is refused rather than looping. A caller that
// establishes the bound once at a boundary can carry this instead of
// re-checking at every layer.
using ValidMetaAppendCount = ::fixy::Refined<::fixy::bounded_above<kMostMetaRunRecords>, uint32_t>;

[[nodiscard, gnu::pure]] inline constexpr uint32_t make_meta_append_count(ValidMetaAppendCount raw) noexcept {
    return raw.value();
}

// The position past a run of count records that starts at start: the
// position of the record that follows the run.  start names a position, not
// the index none.  The add is checked, and the process ends when the sum does
// not fit or is the index none.  So each position of the log comes from a
// position of the log and a count of records.  Complexity: one checked add.
[[nodiscard]] constexpr MetaIndex advance_meta_index(MetaIndex start, ValidMetaAppendCount count) noexcept {
    CRUCIBLE_PRE(start.is_valid());
    MetaIndex const next{::fixy::strict_add(start.raw(), uint64_t{count.value()})};
    CRUCIBLE_POST(next, next.is_valid());
    return next;
}

}  // namespace crucible
