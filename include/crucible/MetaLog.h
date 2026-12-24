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

#include <crucible/ScalarTail.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <crucible/warden/Registry.h>

#include <fixy/Aliases.h>
#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/Stale.h>
#include <fixy/concurrent/SpscEnds.h>
#include <fixy/os/Pages.h>
#include <foundation/Platform.h>
#include <foundation/alloc/ReservedRing.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Oracle.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>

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

// The largest count of the records of one append, and the capacity of a log
// of the default budget (MetaLog::DEFAULT_CAPACITY).
inline constexpr uint32_t kMetaLogCapacity = uint32_t{1} << 20;

// The largest capacity of a log of any budget (MetaLog::MAX_CAPACITY).  A run
// of published records holds at most so many.
inline constexpr uint32_t kMetaLogMaxCapacity = uint32_t{1} << 24;

// The extent of a View of records that the door of a fixed extent takes: at
// most the capacity of the log.  The dynamic extent is the largest word, so
// it fails the bound, and a View of the dynamic extent takes the checked door.
template <std::size_t Extent>
concept MetaRunFixedExtent = Extent <= kMetaLogCapacity;

// The extent of a View of records that the checked door takes: the dynamic
// extent.  A View of a fixed extent takes the door of a fixed extent, which
// checks nothing at run time.
template <std::size_t Extent>
concept MetaRunDynamicExtent = Extent == ::fixy::dynamic_extent;

namespace detail {
class ValidatedOpDoor;
}  // namespace detail

class MetaRun;

template <std::size_t Extent>
    requires MetaRunFixedExtent<Extent>
[[nodiscard]] constexpr MetaRun mint_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept;

template <std::size_t Extent>
    requires MetaRunDynamicExtent<Extent>
[[nodiscard]] constexpr MetaRun mint_checked_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept;

// A run of records that one append of the metadata log takes: a View of at
// most kMetaLogCapacity records.  The constructor is private, and three doors
// make a run:
//   - records of a ValidatedOp, through the door of an op (ValidatedOpDoor of
//     crucible/ValidatedOp.h).  The door gives an op only when the count of
//     its records is the input count plus the output count of the entry, two
//     counts of 16 bits, so at most 131070 records
//   - mint_meta_run, for a View of a fixed extent of at most the capacity,
//     with no check at run time
//   - mint_checked_meta_run, for a View of the dynamic extent, whose
//     precondition refuses more records than the capacity
// No member writes the run after its door.  So view() states the bound to the
// optimizer, and an append that reads the count needs no check of it.
class MetaRun {
public:
    MetaRun(MetaRun const&) = default;
    MetaRun& operator=(MetaRun const&) = delete("a run names its records from its door to its end");
    MetaRun& operator=(MetaRun&&) = delete("a run names its records from its door to its end");

    // The records.  O(1).
    [[nodiscard]] constexpr ::fixy::View<const TensorMeta> view() const noexcept {
        const ::fixy::View<const TensorMeta> records = records_;
        [[assume(records.size() <= kMetaLogCapacity)]];
        return records;
    }

private:
    constexpr explicit MetaRun(::fixy::View<const TensorMeta> records) noexcept : records_{records} {}

    friend class detail::ValidatedOpDoor;
    template <std::size_t Extent>
        requires MetaRunFixedExtent<Extent>
    friend constexpr MetaRun mint_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept;
    template <std::size_t Extent>
        requires MetaRunDynamicExtent<Extent>
    friend constexpr MetaRun mint_checked_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept;

    ::fixy::View<const TensorMeta> records_{};
};

// The run of the records of a View of a fixed extent.  The constraint bounds
// the extent by the capacity, so the door checks nothing.  O(1).
template <std::size_t Extent>
    requires MetaRunFixedExtent<Extent>
[[nodiscard]] constexpr MetaRun mint_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept {
    return MetaRun{::fixy::View<const TensorMeta>{records}};
}

// The run of the records of a View of the dynamic extent.  A View of more
// records than the log holds is a mistake of the caller, so the precondition
// ends the process for it.  O(1).
template <std::size_t Extent>
    requires MetaRunDynamicExtent<Extent>
[[nodiscard]] constexpr MetaRun mint_checked_meta_run(::fixy::View<const TensorMeta, Extent> records) noexcept {
    CRUCIBLE_PRE(records.size() <= kMetaLogCapacity);
    return MetaRun{records};
}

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
// after the build of that work.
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
// instead, and each ring slot carries the index of its block. An append that
// finds this buffer full yields no index: the operation is still recorded well
// enough to detect an iteration boundary, but the graph build does not skip
// that operation and carry on. build_trace_from returns no graph the moment
// it meets an operation that had tensors and no index, which discards the
// whole iteration. A full buffer costs the iteration, not one node.
struct CRUCIBLE_OWNER MetaLog {
    // The capacity of a log of the default budget: 2^20 records of 176
    // bytes, 176 MiB.
    static constexpr uint32_t DEFAULT_CAPACITY = kMetaLogCapacity;
    // The largest capacity of a log.  It bounds each step of the counters,
    // because a step is at most the capacity of its log.
    static constexpr uint32_t MAX_CAPACITY = kMetaLogMaxCapacity;
    // The records of one segment: the unit that the provisioner makes
    // resident (provision).  A segment of 176-byte records is 11 MiB, a
    // whole count of pages.
    static constexpr uint64_t SEGMENT_RECORDS = uint64_t{1} << 16;
    // The smallest capacity: two segments.
    static constexpr uint64_t MIN_CAPACITY = 2 * SEGMENT_RECORDS;
    // The lead of the provisioner: it makes resident each segment up to
    // PROVISION_LEAD segments past the segment of the head that it reads.
    static constexpr uint64_t PROVISION_LEAD = 2;
    // The segments past the segment of the head that a trim keeps.  It is at
    // least PROVISION_LEAD, so no populate reaches a segment that a trim takes
    // (trim).
    static constexpr uint64_t SPARE_SEGMENTS = 2;
    // The segments that the constructor makes resident: the segment of the
    // start.  The consumer runs the provisioner at its own start, and that
    // run makes the PROVISION_LEAD segments after it resident, off the thread
    // that creates the log.  A populate of a segment of 11 MiB takes about
    // 6 ms of 4 KiB faults.
    static constexpr uint64_t FIRST_SEGMENTS = 1;
    // The parts of a populate of the provisioner: each call of the kernel
    // makes at most about 2 MiB of a segment resident (provision_step).  A
    // part takes about 1 ms of 4 KiB faults, so a stop of the background that
    // the caller reads between two parts waits for at most about 1 ms.
    static constexpr uint64_t POPULATE_PART_BYTES = uint64_t{2} << 20;
    static constexpr uint64_t POPULATE_PARTS =
        (SEGMENT_RECORDS * sizeof(TensorMeta) + POPULATE_PART_BYTES - 1) / POPULATE_PART_BYTES;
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
    // The ring is a reservation of address space (ReservedRing of
    // foundation/alloc/ReservedRing.h), so the create of a log writes no byte
    // of it, and each page takes its frame at its first tail.  A model with
    // no tail costs no memory for the ring.  The first lap of the ring takes
    // one page fault for each 23 tails, on the cold path of a tail.
    static constexpr uint32_t TAIL_CAPACITY = 1u << 16;
    // The tails of one segment of the tail ring.  The ring makes no segment
    // resident ahead of its writer, so the size only gives the reservation
    // its shape.
    static constexpr uint32_t TAIL_SEGMENT = 1u << 10;

    // The writers of the five counters (the writer of a counter of
    // fixy/Mutation.h): the producer end writes head, the head of the tails
    // and the two counts of refusals, and the consumer end writes tail and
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

    // The state of the producer lives in its end (fixy/concurrent/SpscEnds.h),
    // on a cache line of its own.  So the line of the producer is never the
    // line of head_ or of tail_, and only the doors of the producer, which
    // take its end, write it.
    //
    // own_head is the copy of the head of the producer: the value of head_
    // after each publish.  It is a wide counter that starts at the start of
    // the log and steps by the records of one append, at most the capacity of
    // the log, so a publish moves it forward with no compare.  cached_tail is
    // the view of
    // the producer of tail_, refreshed only when it shows a full buffer.  A
    // stale view can only under-report free space, so acting on it is safe.
    // Monotonic holds the direction, because a view that moved backwards is a
    // lost acquire.
    //
    // own_tail_head and cached_tails_released are the same pair for the tail
    // ring.  The head of the tails steps by one tail.
    struct alignas(64) producer_state {
        ::fixy::WideMonotonic<MAX_CAPACITY> own_head = ::fixy::mint_wide_monotonic<MAX_CAPACITY>();
        ::fixy::Monotonic<uint64_t> cached_tail = ::fixy::mint_monotonic<uint64_t>(0);
        ::fixy::WideMonotonic<1> own_tail_head = ::fixy::mint_wide_monotonic<1>();
        ::fixy::Monotonic<uint64_t> cached_tails_released = ::fixy::mint_monotonic<uint64_t>(0);
    };
    // own_tail is the copy of the tail of the consumer: the value of tail_
    // after each release.  It is a wide counter that starts at the start of
    // the log and steps by the records of one release, at most the capacity
    // of the log, so a release moves it forward with no compare.  Only the two
    // writes of TailCell write tail_, each takes the consumer end, and each
    // writes the copy too.  So the copy holds the value of tail_.
    // own_tails_released is the same copy for the release of the tail ring.
    //
    // next_segment, next_part, stop_segment and trims_seen are the state of
    // the provisioner (provision), which the thread of the consumer runs.  The
    // provisioner makes resident each segment from next_segment up to
    // stop_segment, each a count of segments from the first record that the
    // log held, one part of POPULATE_PARTS at a time from next_part.  stop_segment is one lap of the ring past the first segment
    // that had no frame, so the provisioner stops when each slot is
    // resident.  trims_seen is the count of trims that the provisioner read.
    struct alignas(64) consumer_state {
        ::fixy::WideMonotonic<MAX_CAPACITY> own_tail = ::fixy::mint_wide_monotonic<MAX_CAPACITY>();
        ::fixy::WideMonotonic<TAIL_CAPACITY> own_tails_released = ::fixy::mint_wide_monotonic<TAIL_CAPACITY>();
        uint64_t next_segment = 0;
        uint64_t next_part = 0;
        uint64_t stop_segment = 0;
        uint64_t trims_seen = 0;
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
    // head fills bytes 0 through 63 by itself.  The line after it holds the
    // buffer owner with its base, which no thread writes after the
    // construction.  The consumer's counter sits alone on a later line, and
    // the state of the producer is in its end.  So neither thread ever
    // invalidates a line the other is reading.  The producer reads its
    // position from the own_head of its end, so an append stores to the line
    // of head and to the line of its end.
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
    // count in hours.  The slot of a record is its count modulo the capacity.
    alignas(64)::fixy::AtomicMonotonic<uint64_t, head_writer> head_ =
        ::fixy::mint_atomic_monotonic<uint64_t, head_writer>(0);

    // The start of the log, which the split gives to the producer end as the
    // start of its wide copy of the head (first_producer_state), and to the
    // consumer end as the start of its wide copy of the tail
    // (first_consumer_state).  No thread writes it after the construction.
    ::fixy::WideStart start_ = ::fixy::WideStart::zero();

    // The slots of the records: one reservation of the bytes of the capacity
    // (foundation/alloc/ReservedRing.h).  The producer copy-constructs each
    // record into its slot, and the consumer reads a window of the published
    // records.  The ring does not move, and it holds its range until the end
    // of the log.
    //
    // Residency and the hot path
    //   No page of the ring has a frame at the construction, apart from the
    //   segment of the start, which the constructor makes resident
    //   (FIRST_SEGMENTS).  The provisioner on the thread of the consumer
    //   makes each later segment resident before the producer reaches it
    //   (provision).  It runs at the start of the consumer, which makes the
    //   PROVISION_LEAD segments after the segment of the start resident, and
    //   at each commit marker of the background.  It keeps PROVISION_LEAD
    //   segments resident past the segment of the head.  When
    //   it is late, an append takes the first-touch fault of each new page of
    //   its run.  Such a fault is a stay in the kernel on the hot path: about
    //   0.6 us, and under the memory pressure of the host it can wait on the
    //   reclaim of pages.  The rule of the hot path forbids a wait that can
    //   block.  The log takes this exception for determinism: a log of fixed
    //   pages refuses records when a provisioner is late, so two runs of one
    //   program would record and compile different iterations.  This log
    //   refuses a record only at its capacity, which its budget gives.  So the
    //   records, and the regions that the background builds from them,
    //   follow from the program and the budget alone.  The provisioner counts
    //   each segment that the producer reached before it was resident
    //   (late_segments), so a report shows the cost.
    //
    //   No page goes back to the kernel at a release of the consumer: the
    //   producer can write each slot below the tail plus the capacity, so a
    //   decommit on the thread of the consumer races an append.  Only trim,
    //   which takes the producer end, gives frames back.  Without a trim the
    //   residency grows to the high-water mark of the log.
    ::foundation::alloc::ReservedRing<TensorMeta, MetaLog> records_;

    // The capacity of the ring, a power of two.  The append reads it from
    // this object, one load next to the load of the ring.
    uint64_t capacity_ = 0;

    // The count of the segments that the producer reached before the
    // provisioner made them resident.  The consumer thread is the one writer.
    alignas(64)::fixy::AtomicMonotonic<uint64_t> late_segments_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

    // The count of the populates that the kernel refused with an Errno, apart
    // from the kernel below 5.14, whose segments late_segments counts.  The
    // constructor and then the consumer thread write it.
    ::fixy::AtomicMonotonic<uint64_t> populate_refusals_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

    // The count of the appends that the log refused at its capacity, and of
    // their records.  The producer is the one writer, on the cold path of a
    // full log, and a report reads them.  A refusal follows from the budget
    // alone, so the counts tell how much the budget was too small.  Each
    // count has one writer, so a refusal stores with no locked instruction.
    alignas(64)::fixy::AtomicMonotonic<uint64_t, refusal_writer> refused_ops_ =
        ::fixy::mint_atomic_monotonic<uint64_t, refusal_writer>(0);
    ::fixy::AtomicMonotonic<uint64_t, refusal_writer> refused_records_ =
        ::fixy::mint_atomic_monotonic<uint64_t, refusal_writer>(0);

    // The count of the trims, and the first segment that the newest trim
    // took, as a count of segments from the first record that the log held.
    // The producer thread is the one writer of the two (trim), and the
    // provisioner reads them.
    alignas(64)::fixy::AtomicMonotonic<uint64_t> trims_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);
    ::fixy::AtomicMonotonic<uint64_t> trim_point_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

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
    ::foundation::alloc::ReservedRing<ScalarTail, MetaLog> tails_;
    // The key of the region of the records in the hot region registry
    // (crucible/warden/Registry.h), or no key when the full registry refused
    // the region.  The constructor writes it and the destructor reads it.
    ::fixy::Option<crucible::warden::HotRegionKey> hot_region_{};

public:
    // The caller gives the allocation capability of its context for the
    // records.  The log is empty, it holds the records of DEFAULT_BUDGET, and
    // its first record takes the index zero.
    explicit MetaLog(::foundation::effects::Alloc allocation)
        : MetaLog{allocation, ::fixy::WideStart::zero(), DEFAULT_BUDGET} {}

    // The log is empty, it holds the records of the budget (capacity_of), and
    // its first record takes the index start.  A test puts the counters near
    // the end of the ring, or near the wrap of 32 bits, with it.  A WideStart
    // is below 2^62, which its one door from a value checks one time, so each
    // append of the log steps with no compare.  The host that cannot reserve
    // the address space of the budget ends the process, as an allocation of
    // the records would.  The allocation capability proves that the context
    // can take the two reservations, the records and the tails.
    MetaLog(::foundation::effects::Alloc allocation, ::fixy::WideStart start, ::fixy::ByteCount budget = DEFAULT_BUDGET)
        : head_{::fixy::mint_atomic_monotonic<uint64_t, head_writer>(start.value())},
          start_{start},
          records_{::foundation::alloc::mint_reserved_ring<TensorMeta, MetaLog>(
                       allocation,
                       ::fixy::mint_power_of_two<::foundation::alloc::RingRecordsTag>(capacity_of(budget))
                           .expect("the capacity of the metadata log is a power of two"),
                       ::foundation::alloc::RingRecords{SEGMENT_RECORDS})
                       .expect("the host reserves the address space of the records of the metadata log")},
          capacity_{records_.capacity()},
          tail_{start},
          tails_{::foundation::alloc::mint_reserved_ring<ScalarTail, MetaLog>(
                     allocation, ::foundation::alloc::RingRecords{TAIL_CAPACITY},
                     ::foundation::alloc::RingRecords{TAIL_SEGMENT})
                     .expect("the host reserves the address space of the tail ring of the metadata log")} {
        // The segment of the start becomes resident here, before any
        // producer, so the first appends take no fault (residency and the hot
        // path).  The rest of the ring costs no frame until the provisioner
        // reaches it, and its first run comes at the start of the consumer.
        for (uint64_t offset = 0; offset < first_segments_(); ++offset) {
            for (uint64_t part = 0; part < POPULATE_PARTS; ++part)
                populate_(start.value() / SEGMENT_RECORDS + offset, part);
        }

        // Registering the region records it in a process-wide table, and it
        // issues no system call.  The log asks for no huge pages: with
        // defrag=madvise an advised region enters direct compaction at fault
        // time, and on a fragmented host that stalled for seconds.  A full
        // registry refuses the region, and the log then goes on with no
        // region, so no policy locks or faults in its records.
        hot_region_ = crucible::warden::register_hot_region(::fixy::pages::storage_of(records_.storage()),
                                                            crucible::warden::RegionShape::stable)
                          .ok();
    }

    ~MetaLog() {
        for (crucible::warden::HotRegionKey const key : hot_region_)
            crucible::warden::unregister_hot_region(key);
    }

    // The count of the records that the log holds.
    [[nodiscard]] uint64_t capacity() const noexcept { return capacity_; }

    // The count of the segments that the producer reached before the
    // provisioner made them resident.  The foreground reads it for a report.
    [[nodiscard]] uint64_t late_segments() const noexcept { return late_segments_.get(); }

    // The count of the populates that the kernel refused with an Errno.  A
    // kernel below 5.14 refuses none: its segments fault in at their first
    // touch, and late_segments counts them.
    [[nodiscard]] uint64_t populate_refusals() const noexcept { return populate_refusals_.get(); }

    // The count of the appends that the log refused at its capacity, and of
    // their records, from the start of the log.  A reset keeps them.
    [[nodiscard]] uint64_t refused_ops() const noexcept { return refused_ops_.get(); }
    [[nodiscard]] uint64_t refused_records() const noexcept { return refused_records_.get(); }

    // The provisioner: makes resident each segment from the segment of the
    // tail up to PROVISION_LEAD past the segment of the head, each segment
    // one time, and counts the segments that the producer reached first.  The
    // thread of the consumer runs it, at its start and at each commit marker
    // of the background.  It writes no slot, so it runs beside the producer
    // (residency and the hot path).  A segment before the segment of the tail
    // holds only released records, so the provisioner passes it with no
    // populate.  Complexity: the steps of provision_step until it finds no
    // work, at most POPULATE_PARTS for each segment of the ring for each lap.
    static void provision(Consumer& consumer) noexcept {
        while (provision_step(consumer)) {}
    }

    // One step of the provisioner: makes one part of POPULATE_PARTS of the
    // next segment resident, or passes it when it lies before the segment of
    // the tail.  True when the step found work, so a caller that loops until
    // false runs the whole provisioner, and a caller that reads a stop between
    // two steps waits for at most one part.  Each step reads the head and the
    // tail again, so each part keeps the two bounds that the trim relies on.
    // Complexity: one load of the head, and at most one call of the kernel.
    [[nodiscard]] static bool provision_step(Consumer& consumer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *consumer.owner_;
        consumer_state& state = consumer.state_;
        // A trim took the frames of the segments from its point back, so the
        // provisioner starts again there, for one more lap.  The acquire of
        // the count makes the point of that trim visible.
        uint64_t const trims = log.trims_.get();
        if (trims != state.trims_seen) {
            state.trims_seen = trims;
            state.next_segment = log.trim_point_.get();
            state.next_part = 0;
            state.stop_segment = state.next_segment + log.records_.segment_count();
        }
        // The thread of the consumer moves the tail, so its own copy is the
        // tail, and no release moves it during this step.
        uint64_t const tail_segment = state.own_tail.get() / SEGMENT_RECORDS;
        uint64_t const head = log.head_.get();
        uint64_t const head_segment = head / SEGMENT_RECORDS;
        if (state.next_segment >= state.stop_segment || state.next_segment > head_segment + PROVISION_LEAD) {
            return false;
        }
        // A head past the first record of the segment at its first part means
        // that the producer wrote into the segment before this populate.
        if (state.next_part == 0 && head > state.next_segment * SEGMENT_RECORDS) (void)log.late_segments_.bump();
        // The two bounds of the target that trim relies on: at or past the
        // segment of the tail, and at most PROVISION_LEAD past the head.
        if (state.next_segment >= tail_segment) log.populate_(state.next_segment, state.next_part);
        if (++state.next_part == POPULATE_PARTS) {
            state.next_part = 0;
            ++state.next_segment;
        }
        return true;
    }

    // The trim: gives the frames of each segment that holds no live record
    // back to the kernel, and gives the count of those segments.  A long log
    // keeps the residency of its largest burst otherwise, until its end.
    // The trim keeps the segments from the segment of the tail through the
    // segment of the head, and SPARE_SEGMENTS past it for the next appends.
    //
    // The two conditions of a decommit hold by the type and by the state that
    // the door reads, not by a rule for the caller:
    //   - No writer is in a segment of the trim.  The door takes the producer
    //     end, which the one producer holds, so no append runs during the
    //     trim.  Each later append writes at the head, in a kept segment.
    //   - No reader holds a record of a segment of the trim.  A reader reads
    //     slots only through a PublishedRun, which mint_published_run gives
    //     only for a run at or after the tail, and the consumer moves the
    //     tail past a run only after its copy (release_to).  The door loads
    //     the tail with an acquire, so each run that a reader still reads
    //     lies at or after that tail, in a kept segment, and each copy of a
    //     released run happened before the decommit.
    //
    // No populate of the provisioner meets a decommit of the trim in one
    // segment.  The trim takes the segments from H + SPARE_SEGMENTS + 1 up to
    // T + segment_count(), where H and T are the segments of the head and of
    // the tail that it reads.  These segments go round the ring, so a slot of
    // one of them is also the slot of a segment below T.  The provisioner
    // populates a segment s only from the segment of its own tail C up to
    // the segment of the head that it reads plus PROVISION_LEAD:
    //   - The head stays at H during the trim, because the trim holds the
    //     producer end.  A head that the provisioner reads before the trim is
    //     at most H too.  So s <= H + PROVISION_LEAD, which is below the
    //     first trimmed segment, because SPARE_SEGMENTS >= PROVISION_LEAD.
    //   - The consumer moves the tail only between two calls of the
    //     provisioner, and the trim reads a tail that the consumer stored.  So
    //     T <= C <= s, and s is no segment below T.
    // A populate that runs before the trim only gives frames that the trim
    // takes back, and one that runs after it makes a trimmed segment
    // resident again.  The provisioner then starts again at the point of the
    // trim (provision).  The result counts the segments that went back to the
    // kernel.  Complexity: one call of the kernel for each trimmed segment, at
    // most segment_count() calls.
    [[nodiscard]] static uint64_t trim(Producer& producer) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *producer.owner_;
        uint64_t const head = producer.state_.own_head.get();
        uint64_t const tail = log.tail_.get();
        uint64_t const segments = log.records_.segment_count();
        uint64_t const first_kept = tail / SEGMENT_RECORDS;
        uint64_t const first_trimmed = head / SEGMENT_RECORDS + SPARE_SEGMENTS + 1;
        if (first_trimmed - first_kept >= segments) return 0;
        // A segment that the kernel refused keeps its frames and its bytes, and
        // counts in no trim.
        uint64_t trimmed = 0;
        for (uint64_t segment = first_trimmed; segment < first_kept + segments; ++segment) {
            ::fixy::Result<uint64_t, ::foundation::os::DecommitRefusal> const released =
                log.records_.decommit_segment(log.segment_slot_(segment));
            trimmed +=
                released.match([](uint64_t /*bytes*/) noexcept { return uint64_t{1}; },
                               [](::foundation::os::DecommitRefusal /*refusal*/) noexcept { return uint64_t{0}; });
        }
        // The point goes out before the count, and the release of the count
        // carries it to the provisioner.
        static_cast<void>(log.trim_point_.try_advance(first_trimmed));
        static_cast<void>(log.trims_.bump());
        return trimmed;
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
                              .cached_tail = ::fixy::mint_monotonic<uint64_t>(log.start_.value())};
    }

    // The first state of the consumer end: the start of the log, where the
    // constructor put the tail.
    [[nodiscard]] static consumer_state first_consumer_state(MetaLog const& log) noexcept {
        // The constructor made the first segments resident (first_segments_).
        uint64_t const first = log.start_.value() / SEGMENT_RECORDS;
        return consumer_state{.own_tail = ::fixy::mint_wide_monotonic<MAX_CAPACITY>(log.start_),
                              .next_segment = first + log.first_segments_(),
                              .stop_segment = first + log.records_.segment_count()};
    }

    // Appends a run of metadata records and returns the index of the first,
    // or no index if the log is full or the run is empty.  The producer end
    // proves the one writer of the counter and of the slots it is about to
    // fill, which the thread-safety analysis cannot express, so it is
    // suppressed here.  The publish loads nothing from the head.  A run longer
    // than the capacity of the log fails the test of the room, so the log
    // refuses it.
    [[nodiscard]] CRUCIBLE_INLINE static MetaIndex try_append(Producer& producer, MetaRun metas)
        CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *producer.owner_;
        producer_state& state = producer.state_;
        return log.fill_run_(state, metas)
            .match(
                [&](FilledRun run) noexcept {
                    // This release publishes the copy of fill_run_ to the
                    // consumer.  The step of the run proves the order of the
                    // publish (the wide counter of fixy/Mutation.h).
                    log.head_.advance_sole_writer_by_wide_step(prove_head_writer_(), state.own_head, run.step);
                    return run.start;
                },
                [] noexcept { return MetaIndex::none(); });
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

    // A free record of the tail ring, which try_reserve_tail found.  The token
    // holds the head of the tails at the reservation.  Only commit_tail moves
    // the head, so a token that the producer drops leaves the ring as it was.
    class [[nodiscard]] TailReservation {
    public:
        TailReservation(TailReservation const&) = delete("one reservation fills one record of the tail ring");
        TailReservation&
        operator=(TailReservation const&) = delete("one reservation fills one record of the tail ring");
        TailReservation(TailReservation&&) noexcept = default;
        TailReservation& operator=(TailReservation&&) noexcept = default;
        ~TailReservation() = default;

    private:
        explicit constexpr TailReservation(uint64_t head) noexcept : head_{head} {}
        friend struct MetaLog;

        uint64_t head_ = 0;
    };

    // Reserves the record at the head of the tail ring, or gives no token
    // when the ring is full.  The ring does not change: the head moves in
    // commit_tail.  A stale view of the release can only under-report free
    // room, so only a full view reads the counter of the consumer.  O(1).
    [[nodiscard]] static ::fixy::Option<TailReservation> try_reserve_tail(Producer& producer) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *producer.owner_;
        producer_state& state = producer.state_;
        const uint64_t head = state.own_tail_head.get();
        if (head - state.cached_tails_released.get() >= TAIL_CAPACITY) [[unlikely]] {
            state.cached_tails_released.advance(log.tails_released_.get());
            if (head - state.cached_tails_released.get() >= TAIL_CAPACITY) [[unlikely]]
                return ::fixy::none;
        }
        return ::fixy::Option<TailReservation>::some(TailReservation{head});
    }

    // Writes the tail into the reserved record with the position of its op in
    // the trace ring, and publishes the head of the tails past it.  The
    // record is the one copy of the tail, so the caller keeps its own tail
    // as it was.  The release of the publish carries the record to the
    // consumer.  O(1).
    static void commit_tail(Producer& producer, TailReservation reserved, ScalarTail const& tail,
                            TracePosition position) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *producer.owner_;
        ::fixy::FixedArray<ScalarTail, 1> record{tail};
        record.update(::fixy::index<0>(),
                      [position](ScalarTail& written) noexcept { written.set_trace_position(position); });
        log.tails_.put_run(reserved.head_, record.view());
        log.tail_head_.advance_sole_writer_by_wide_step(prove_tail_head_writer_(), producer.state_.own_tail_head,
                                                        ::fixy::WideStep<1>::one());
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
    static void release_tails_to(Consumer& consumer, TailRecord floor) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        MetaLog& log = *consumer.owner_;
        const uint64_t released = consumer.state_.own_tails_released.get();
        const uint64_t target = ::fixy::bit_cast<uint64_t>(floor);
        if (target <= released) return;
        CRUCIBLE_FATAL_INVARIANT(target <= log.tail_head_.get());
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
    // checks it against MAX_CAPACITY, one compare.  Complexity: O(1).
    static void release_to(Consumer& consumer, MetaIndex floor) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        const MetaIndex tail = released(consumer);
        if (is_at_or_after(tail, floor)) return;
        CRUCIBLE_FATAL_INVARIANT(is_at_or_after(produced(consumer), floor));
        advance_tail_(consumer, ::fixy::WideStep<MAX_CAPACITY>::check_within_bound(floor.raw() - tail.raw()));
    }

    // Empties the log: each counter and each copy of a counter go back to
    // zero.  Every counter here moves backwards, which the monotonicity
    // contract otherwise forbids.  The door takes the pair of the two ends of
    // the log, so the thread is in the frame of the two sides of the log, and
    // no other thread is in a frame of it.  Only a pair door builds a pair,
    // from the two ends of one split, so two frames of two logs give no pair
    // (neg_metalog_nested_frames_of_two_logs).  A reset of a log whose
    // consumer another thread can hold thus does not compile.
    static void reset(EndPair& ends) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        Producer& producer = ends.producer();
        Consumer& consumer = ends.consumer();
        MetaLog& log = *producer.owner_;
        producer_state& state = producer.state_;
        log.head_.reset_under_quiescence(prove_head_writer_());
        log.tail_.rewind(consumer);
        state.cached_tail.reset_under_quiescence();
        state.own_head.reset_under_quiescence(::fixy::WideStart::zero());
        log.tail_head_.reset_under_quiescence(prove_tail_head_writer_());
        log.tails_released_.reset_under_quiescence(prove_tail_release_writer_());
        state.own_tail_head.reset_under_quiescence(::fixy::WideStart::zero());
        state.cached_tails_released.reset_under_quiescence();
        consumer.state_.own_tails_released.reset_under_quiescence(::fixy::WideStart::zero());
        // The head goes back to zero, and a trim can have taken the frames of
        // any segment, so the provisioner starts again at the first segment,
        // for one lap.  The count of trims stays, and trims_seen keeps it.
        log.trim_point_.reset_under_quiescence();
        consumer.state_.trims_seen = log.trims_.get();
        consumer.state_.next_segment = 0;
        consumer.state_.stop_segment = log.records_.segment_count();
        // The resets above state each counter, so the check is an oracle of
        // the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        log.head_.get() == 0 && log.tail_.get() == 0 && consumer.state_.own_tail.get() == 0
                            && state.cached_tail.get() == 0 && state.own_head.get() == 0);
    }

    // Copies the published run into dst, one record for each element of dst,
    // so dst holds the count of the run.  A run that passes the end of the
    // buffer takes two copies.  The tail moves past a run when the consumer
    // releases it.  The producer then writes new records over those slots.  A
    // reader that keeps the records after the release keeps this copy, and no
    // reference into the buffer.  The run comes from mint_published_run, so
    // the producer published each record of it, and no release freed one.
    void copy_run(PublishedRun run, ::fixy::View<TensorMeta> dst) const CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(dst.size() == run.count());
        if (dst.size() == 0) return;
        const MetaIndex start = run.start();
        const uint64_t count = dst.size();
        const uint64_t first_chunk = first_part_(start.raw(), count);
        ::fixy::copy(dst.window(0, first_chunk).expect("the records fit in the destination of the copy"),
                     records_.window(start.raw(), first_chunk))
            .expect("the two windows of the copy hold the same count");
        ::fixy::copy(
            dst.window(first_chunk, count - first_chunk).expect("the records fit in the destination of the copy"),
            records_.window(start.raw() + first_chunk, count - first_chunk))
            .expect("the two windows of the copy hold the same count");
        // The first and the last record of the copy are the records at the
        // two ends of the run.  A start without the mask, or a split of the
        // run at the wrong slot, puts a different record at one end.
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
        const uint64_t first_chunk = first_part_(start.raw(), count);
        dst = ::fixy::reborrow(std::move(dst), [this, start, first_chunk, count](auto lent) noexcept {
            auto [front, back] = ::fixy::split_at(std::move(lent), first_chunk).expect("the first part fits the run");
            ::fixy::copy(std::move(front), records_.window(start.raw(), first_chunk))
                .expect("the two windows of the copy hold the same count");
            ::fixy::copy(std::move(back), records_.window(start.raw() + first_chunk, count - first_chunk))
                .expect("the two windows of the copy hold the same count");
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
    void copy_run(PublishedRun run, ::fixy::ArenaWriteLease<TensorMeta>& dst) const CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(dst.remaining() == run.count());
        const uint64_t count = run.count();
        if (count == 0) return;
        const uint64_t start = run.start().raw();
        const uint64_t first_chunk = first_part_(start, count);
        dst.put_run(records_.window(start, first_chunk));
        dst.put_run(records_.window(start + first_chunk, count - first_chunk));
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
        return ::fixy::Stale<uint32_t>::at_infinity(static_cast<uint32_t>(live < capacity_ ? live : capacity_));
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

    // Only count_refusal_ makes the proof of the counts of refusals, and only
    // fill_run_ of the producer end calls it.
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

    // A run that fill_run_ wrote: the index of its first record, and its
    // count as the step of the wide copy of the head.  fill_run_ is the one
    // place that makes such a step, from a count that its test of zero and
    // the type of its run (MetaRun) bound to 1 thru kMetaLogCapacity.
    struct FilledRun {
        MetaIndex start{};
        ::fixy::WideStep<MAX_CAPACITY> step = ::fixy::WideStep<MAX_CAPACITY>::one();
    };

    // Writes the run of records at the head, and gives its run, or no value
    // if the buffer is full or the run is empty.  The append then publishes
    // the head past the run.  An Option and not the index none, so the
    // optimizer folds the test of the append into the branch that wrote the
    // run.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<FilledRun> fill_run_(producer_state& state, MetaRun run)
        CRUCIBLE_NO_THREAD_SAFETY {
        // The run holds at most kMetaLogCapacity records (MetaRun).  The
        // assume states that bound on the count that the step below reads, so
        // the optimizer folds its check.
        const ::fixy::View<const TensorMeta> metas = run.view();
        const uint64_t n = metas.size();
        [[assume(n <= kMetaLogCapacity)]];
        if (n == 0) [[unlikely]]
            return ::fixy::none;

        const uint64_t h = state.own_head.get();

        // A private view that says there is room is always right, because the
        // real counter only ever frees more. Only the other answer needs the
        // cross-core read.  A run longer than the capacity fails both tests.
        if (h - state.cached_tail.get() + n > capacity_) [[unlikely]] {
            state.cached_tail.advance(tail_.get());
            if (h - state.cached_tail.get() + n > capacity_) [[unlikely]] {
                count_refusal_(n);
                return ::fixy::none;
            }
        }

        // The ring copy-constructs each record into its slot, and a run past
        // the end of the slots wraps to the first slot.
        records_.put_run(h, metas);

        // A record spans three cache lines, so the ring asks for each line of
        // the next slot.  Issuing them before the publishing store rather than
        // after gives them the whole of the caller's remaining work to
        // complete in.  The prefetch itself has no bearing on when the copy
        // above becomes visible.  It asks to read, for the reason that the
        // prefetches of the TraceRing state.
        records_.prefetch_slot<::fixy::PrefetchAccess::read>(h + n);

        const MetaIndex result{h};
        // The index is the one from before the publish. The one after it
        // would name the slot past the block just written, and every reader
        // would skip the block.  The construction states it, so the check is
        // an oracle of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, result.raw() == h);
        // n is at least one after the test of zero and at most
        // kMetaLogCapacity by the type of the run, so the check of the step
        // folds away.
        return ::fixy::Option<FilledRun>::some(
            FilledRun{.start = result, .step = ::fixy::WideStep<MAX_CAPACITY>::check_within_bound(n)});
    }

    // The record in the slot of index, which a published run holds.
    [[nodiscard]] TensorMeta const& record_at_(uint64_t index) const noexcept { return records_.at(index); }

    // The count of the records of a run of count records from start that lie
    // before the end of the slots: the first part of a copy of the run.
    [[nodiscard]] uint64_t first_part_(uint64_t start, uint64_t count) const noexcept {
        const uint64_t room = capacity_ - (start & (capacity_ - 1));
        return count <= room ? count : room;
    }

    // Counts one append of records records that the log refused at its
    // capacity.  Cold: only a full log reaches it.  The producer is the one
    // writer, so each count steps from its own value with a release store.
    // records is at least one (the test of zero in fill_run_), so each step
    // moves forward.
    CRUCIBLE_COLD void count_refusal_(uint64_t records) noexcept {
        uint64_t const ops = refused_ops_.peek_relaxed(prove_refusal_writer_());
        refused_ops_.advance_sole_writer_by_proof_from(prove_refusal_writer_(), ops, ops + 1);
        uint64_t const refused = refused_records_.peek_relaxed(prove_refusal_writer_());
        refused_records_.advance_sole_writer_by_proof_from(prove_refusal_writer_(), refused, refused + records);
    }

    // Makes one part of POPULATE_PARTS of the segment resident, the segment
    // as a count of segments from the first record that the log held, and
    // counts a refusal of the kernel.
    void populate_(uint64_t segment, uint64_t part) noexcept {
        ::fixy::Result<::foundation::os::PopulateKind, ::foundation::os::Errno> const answer =
            records_.populate_segment_part(segment_slot_(segment), part, POPULATE_PARTS);
        answer.match([](::foundation::os::PopulateKind /*kind*/) noexcept {},
                     [&refusals = populate_refusals_](::foundation::os::Errno /*refusal*/) noexcept {
                         static_cast<void>(refusals.bump());
                     });
    }

    // The segment of the ring that holds the records of the segment count
    // segment from the first record that the log held.
    [[nodiscard]] uint64_t segment_slot_(uint64_t segment) const noexcept {
        return segment & (records_.segment_count() - 1);
    }

    // The count of the segments that the constructor makes resident:
    // FIRST_SEGMENTS, at most the segments of the ring.
    [[nodiscard]] uint64_t first_segments_() const noexcept {
        uint64_t const segments = records_.segment_count();
        return FIRST_SEGMENTS < segments ? FIRST_SEGMENTS : segments;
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
// one append (kMetaLogCapacity). Asking for more records than that is not a
// transient failure that a retry clears: no state of the consumer can ever
// satisfy it, so the request is refused rather than looping. A caller that
// establishes the bound once at a boundary can carry this instead of
// re-checking at every layer.
using ValidMetaAppendCount = ::fixy::Refined<::fixy::bounded_above<kMetaLogCapacity>, uint32_t>;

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
