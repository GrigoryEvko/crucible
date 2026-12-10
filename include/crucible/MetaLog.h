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

// The count of the records that the metadata log holds (MetaLog::CAPACITY).
inline constexpr uint32_t kMetaLogCapacity = uint32_t{1} << 20;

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
// past the head or before the tail.  The run holds at most CAPACITY records.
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
        [[assume(records <= kMetaLogCapacity)]];
        return ::fixy::narrow<uint32_t>(records).expect("a published run holds at most CAPACITY records");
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
    static constexpr uint32_t CAPACITY = kMetaLogCapacity;
    static constexpr uint32_t MASK = CAPACITY - 1;

    // The count of the records of the tail ring (crucible/ScalarTail.h): the
    // data scalars of an op past its inline slots.  Only an op of more than
    // five scalars with a data scalar past them takes a record, such as a
    // fused optimizer step, so the ring is small.
    static constexpr uint32_t TAIL_CAPACITY = 1u << 14;
    static constexpr uint32_t TAIL_MASK = TAIL_CAPACITY - 1;

    // The writers of the four counters (the writer of a counter of
    // fixy/Mutation.h): the producer end writes head and the head of the
    // tails, and the consumer end writes tail and the release of the tails.
    // The log is the owner of each proof, so only the side doors of the log
    // publish a counter.
    struct HeadWriter final {};
    struct TailWriter final {};
    struct TailHeadWriter final {};
    struct TailReleaseWriter final {};
    using head_writer = ::fixy::SoleWriterProof<MetaLog, HeadWriter>;
    using tail_writer = ::fixy::SoleWriterProof<MetaLog, TailWriter>;
    using tail_head_writer = ::fixy::SoleWriterProof<MetaLog, TailHeadWriter>;
    using tail_release_writer = ::fixy::SoleWriterProof<MetaLog, TailReleaseWriter>;

    // The state of the producer lives in its end (fixy/concurrent/SpscEnds.h),
    // on a cache line of its own.  So the line of the producer is never the
    // line of head_ or of tail_, and only the doors of the producer, which
    // take its end, write it.
    //
    // own_head is the copy of the head of the producer: the value of head_
    // after each publish.  It is a wide counter that starts at the start of
    // the log and steps by the records of one append, at most CAPACITY, so a
    // publish moves it forward with no compare.  cached_tail is the view of
    // the producer of tail_, refreshed only when it shows a full buffer.  A
    // stale view can only under-report free space, so acting on it is safe.
    // Monotonic holds the direction, because a view that moved backwards is a
    // lost acquire.
    //
    // own_tail_head and cached_tails_released are the same pair for the tail
    // ring.  The head of the tails steps by one tail.
    struct alignas(64) producer_state {
        ::fixy::WideMonotonic<CAPACITY> own_head = ::fixy::mint_wide_monotonic<CAPACITY>();
        ::fixy::Monotonic<uint64_t> cached_tail = ::fixy::mint_monotonic<uint64_t>(0);
        ::fixy::WideMonotonic<1> own_tail_head = ::fixy::mint_wide_monotonic<1>();
        ::fixy::Monotonic<uint64_t> cached_tails_released = ::fixy::mint_monotonic<uint64_t>(0);
    };
    // own_tail is the copy of the tail of the consumer: the value of tail_
    // after each release.  It is a wide counter that starts at the start of
    // the log and steps by the records of one release, at most CAPACITY, so a
    // release moves it forward with no compare.  Only the two writes of
    // TailCell write tail_, each takes the consumer end, and each writes the
    // copy too.  So the copy holds the value of tail_.
    // own_tails_released is the same copy for the release of the tail ring.
    struct alignas(64) consumer_state {
        ::fixy::WideMonotonic<CAPACITY> own_tail = ::fixy::mint_wide_monotonic<CAPACITY>();
        ::fixy::WideMonotonic<TAIL_CAPACITY> own_tails_released = ::fixy::mint_wide_monotonic<TAIL_CAPACITY>();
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
        void publish(Consumer& consumer, ::fixy::WideStep<CAPACITY> step) noexcept CRUCIBLE_NO_THREAD_SAFETY {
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
    // count in hours.  The slot of a record is its count masked by MASK.
    alignas(64)::fixy::AtomicMonotonic<uint64_t, head_writer> head_ =
        ::fixy::mint_atomic_monotonic<uint64_t, head_writer>(0);

    // The start of the log, which the split gives to the producer end as the
    // start of its wide copy of the head (first_producer_state), and to the
    // consumer end as the start of its wide copy of the tail
    // (first_consumer_state).  No thread writes it after the construction.
    ::fixy::WideStart start_ = ::fixy::WideStart::zero();

    // The buffer of the CAPACITY records, at the alignment of a huge page.
    // Its count is in its type, so a masked slot and the window of a run of
    // an append have no check that the optimizer keeps.  An indexed access on
    // the hot path is one load of the base of the buffer from this object.
    // The producer writes a run through the frame door of the buffer, and the
    // consumer reads through its View of the const records.  The buffer does
    // not move, and it holds its storage until the end of the log.
    ::fixy::FixedHeapArray<TensorMeta, CAPACITY, crucible::warden::kHugePageBytes> records_;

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
    ::fixy::FixedHeapArray<ScalarTail, TAIL_CAPACITY> tails_;

public:
    // The caller gives the allocation capability of its context for the
    // buffer of the records.  The log is empty, and its first record takes
    // the index zero.
    explicit MetaLog(::foundation::effects::Alloc allocation) : MetaLog{allocation, ::fixy::WideStart::zero()} {}

    // The log is empty, and its first record takes the index start.  A test
    // puts the counters near the end of the buffer, or near the wrap of 32
    // bits, with it.  A WideStart is below 2^62, which its one door from a
    // value checks one time, so each append of the log steps with no compare.
    MetaLog(::foundation::effects::Alloc allocation, ::fixy::WideStart start)
        : head_{::fixy::mint_atomic_monotonic<uint64_t, head_writer>(start.value())},
          start_{start},
          records_{::fixy::mint_fixed_heap_array<TensorMeta, CAPACITY, crucible::warden::kHugePageBytes>(allocation,
                                                                                                         TensorMeta{})},
          tail_{start},
          tails_{::fixy::mint_fixed_heap_array<ScalarTail, TAIL_CAPACITY>(allocation, ScalarTail{})} {
        // The allocation faults the whole buffer in here rather than one page
        // at a time under the recording thread.
        //
        // TensorMeta is 176 bytes and CAPACITY is 1<<20, so this is
        // 184,549,376 bytes, or 45,056 pages of 4 KiB. Left untouched, every
        // one of them is a first-touch fault taken by whichever append
        // reaches it. Measured on this buffer: an append on the first lap
        // costs 25-31 ns against 5.1-5.6 ns once the page is resident, the
        // faulting 4.1% of appends put the first lap's p99 at 534-703 ns,
        // and each fault runs about 580 ns.
        //
        // The first lap is not a startup transient. SD 1.5's U-Net appends
        // 81,532 records for each iteration, which is 7.78% of CAPACITY, so
        // the lap spans roughly 13 iterations — exactly the window in which
        // the detector is deciding whether to compile and the phase timings
        // are being taken. Paying it here costs 28.6-30.6 ms in a
        // constructor that is already cold and already asks the allocator
        // for 176 MiB, and it makes the first recorded op cost the same as
        // the millionth.
        //
        // Measured end to end: constructing a Vigil, which builds one of
        // these, goes from 0.9 ms to 37.8 ms.
        //
        // Each record is a copy of TensorMeta{}, not a zero byte. TensorMeta
        // is trivially copyable, which is what lets try_append copy its
        // bytes, but it carries member initializers, so a zero byte is not
        // its default value.

        // Registering the region records it in a process-wide table. It
        // issues no system call, so despite the flag below nothing here
        // asks for huge pages, and on a host with
        // transparent_hugepage=madvise — the common setting, and this
        // one — the buffer gets 4 KiB pages: measured AnonHugePages is 0 kB
        // and THPeligible is 0, so khugepaged will not collapse it later
        // either. The huge-page alignment of the buffer is necessary for the
        // advice and not sufficient on its own.
        //
        // The advice itself lives in warden::Hardening::hint_hugepage, which
        // only a benchmark that opts into a hardening policy ever reaches.
        // It is deliberately not called here: with defrag=madvise an advised
        // region enters direct compaction at fault time, and on a fragmented
        // host that turned this construction into a 2,724 ms stall in
        // measurement. Trading a bounded 30 ms for an unbounded multi-second
        // one is not a trade a runtime constructor can make. MADV_COLLAPSE,
        // which puts the stall where the caller chooses, is the shape to
        // reach for if huge pages are wanted later.
        crucible::warden::register_hot_region(::fixy::pages::storage_of(records_.view()),
                                              crucible::warden::RegionShape::stable);
    }

    ~MetaLog() { crucible::warden::unregister_hot_region(::fixy::pages::storage_of(records_.view())); }

    MetaLog(const MetaLog&) = delete("SPSC buffer is pinned to producer/consumer thread pair");
    MetaLog& operator=(const MetaLog&) = delete("SPSC buffer is pinned to producer/consumer thread pair");
    MetaLog(MetaLog&&) = delete("SPSC buffer is pinned to producer/consumer thread pair");
    MetaLog& operator=(MetaLog&&) = delete("SPSC buffer is pinned to producer/consumer thread pair");

    // The first state of the producer end: the start of the log, where the
    // constructor put the head and the tail, so a log that starts at an index
    // gives its producer that position.  The split of a log runs one time,
    // after its construction and before either end goes to its thread.
    [[nodiscard]] static producer_state first_producer_state(MetaLog const& log) noexcept {
        return producer_state{.own_head = ::fixy::mint_wide_monotonic<CAPACITY>(log.start_),
                              .cached_tail = ::fixy::mint_monotonic<uint64_t>(log.start_.value())};
    }

    // The first state of the consumer end: the start of the log, where the
    // constructor put the tail.
    [[nodiscard]] static consumer_state first_consumer_state(MetaLog const& log) noexcept {
        return consumer_state{.own_tail = ::fixy::mint_wide_monotonic<CAPACITY>(log.start_)};
    }

    // Appends a run of metadata records and returns the index of the first,
    // or no index if the buffer is full or the run is empty.  The producer
    // end proves the one writer of the counter and of the slots it is about
    // to fill, which the thread-safety analysis cannot express, so it is
    // suppressed here.  The publish loads nothing from the head.  The run
    // holds at most CAPACITY records (MetaRun), so the append checks no count.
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
    template <::foundation::effects::IsExecCtx Ctx>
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
        log.tails_.update(tail_slot_(reserved.head_), [&tail, position](ScalarTail& record) noexcept {
            record = tail;
            record.set_trace_position(position);
        });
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
        return tails_.at(tail_slot_(raw));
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
    // floor is then at least one, and at most CAPACITY, because the log
    // holds at most CAPACITY records from the tail to the head.  No load
    // shows that second bound to the compiler, so the door of the step
    // checks it, one compare.  Complexity: O(1).
    static void release_to(Consumer& consumer, MetaIndex floor) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        const MetaIndex tail = released(consumer);
        if (is_at_or_after(tail, floor)) return;
        CRUCIBLE_FATAL_INVARIANT(is_at_or_after(produced(consumer), floor));
        advance_tail_(consumer, ::fixy::WideStep<CAPACITY>::check_within_bound(floor.raw() - tail.raw()));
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
        const uint32_t count = static_cast<uint32_t>(dst.size());
        const ::fixy::View<TensorMeta const> ring = records_.view();
        const uint32_t start_pos = static_cast<uint32_t>(start.raw() & MASK);
        const uint32_t first_chunk = (count <= CAPACITY - start_pos) ? count : CAPACITY - start_pos;
        copy_records_(dst, 0, ring, start_pos, first_chunk);
        copy_records_(dst, first_chunk, ring, 0, count - first_chunk);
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
        const uint32_t count = static_cast<uint32_t>(dst.size());
        const uint32_t start_pos = static_cast<uint32_t>(start.raw() & MASK);
        const uint32_t first_chunk = (count <= CAPACITY - start_pos) ? count : CAPACITY - start_pos;
        dst = ::fixy::reborrow(std::move(dst), [this, start_pos, first_chunk, count](auto lent) noexcept {
            const ::fixy::View<TensorMeta const> ring = records_.view();
            auto [front, back] = ::fixy::split_at(std::move(lent), first_chunk).expect("the first part fits the run");
            ::fixy::copy(std::move(front),
                         ring.window(start_pos, first_chunk).expect("the records of the copy are slots of the buffer"))
                .expect("the two windows of the copy hold the same count");
            ::fixy::copy(std::move(back),
                         ring.window(0, count - first_chunk).expect("the records of the copy are slots of the buffer"))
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
        const uint32_t count = run.count();
        if (count == 0) return;
        const uint32_t start_pos =
            ::fixy::narrow<uint32_t>(run.start().raw() & MASK).expect("a masked slot is below the capacity");
        const uint32_t first_chunk = (count <= CAPACITY - start_pos) ? count : CAPACITY - start_pos;
        const ::fixy::View<TensorMeta const> ring = records_.view();
        dst.put_run(ring.window(start_pos, first_chunk).expect("the records of the copy are slots of the buffer"));
        dst.put_run(ring.window(0, count - first_chunk).expect("the records of the copy are slots of the buffer"));
    }

    // Copies the record at the position index of the published run, with the
    // rule of copy_run.
    [[nodiscard]] TensorMeta copy_record(PublishedRun run, MetaIndex index) const CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(run.holds(index));
        return record_at_(index.raw());
    }

    // True when the record lies in the buffer of the log, such as for a test
    // that no op of a built graph points into the log.  The test compares
    // addresses only (offset_of of foundation/core/Region.h), and it gives no
    // reference into a slot, because the producer writes a new record into a
    // slot after its release.
    [[nodiscard]] bool holds_record(TensorMeta const& record) const noexcept {
        const ::fixy::View<TensorMeta const> ring = records_.view();
        return ::foundation::core::offset_of(ring, record).is_some();
    }

    // The two counters are read at different instants while both threads run,
    // so the difference is a snapshot of a value that was never simultaneously
    // true. The return type says so and forces the caller to acknowledge it.
    //
    // The function reads the tail first.  The head that it reads next is at
    // least that tail, and the difference does not wrap.  The tail can move
    // between the two reads, and the difference is then larger than the log
    // holds.  The result stops at CAPACITY.
    [[nodiscard]] ::fixy::Stale<uint32_t> size() const CRUCIBLE_NO_THREAD_SAFETY {
        const uint64_t tail_seen = tail_.get();
        const uint64_t live = head_.get() - tail_seen;
        return ::fixy::Stale<uint32_t>::at_infinity(static_cast<uint32_t>(live < CAPACITY ? live : CAPACITY));
    }

    // The position past the last record that the producer published, with
    // the acquire that makes each record before it visible.
    [[nodiscard]] MetaIndex total_produced() const noexcept CRUCIBLE_NO_THREAD_SAFETY { return MetaIndex{head_.get()}; }

    // The position past the last record that the consumer released.
    [[nodiscard]] MetaIndex total_released() const noexcept CRUCIBLE_NO_THREAD_SAFETY { return MetaIndex{tail_.get()}; }

private:
    // The proofs of the writers of the two counters.  The doors of a side
    // make the proof of its side, and the end of the side that each door
    // takes proves the one writer.  Only the two writes of TailCell make the
    // proof of the tail, and each takes the consumer end.
    [[nodiscard]] static constexpr head_writer prove_head_writer_() noexcept { return {}; }

    [[nodiscard]] static constexpr tail_writer prove_tail_writer_() noexcept { return {}; }

    [[nodiscard]] static constexpr tail_head_writer prove_tail_head_writer_() noexcept { return {}; }

    [[nodiscard]] static constexpr tail_release_writer prove_tail_release_writer_() noexcept { return {}; }

    // The record of the tail ring of a tail index: the index masked by
    // TAIL_MASK.  The mask keeps the record below TAIL_CAPACITY, so the check
    // folds away.
    [[nodiscard]] static ::fixy::Index<TAIL_CAPACITY> tail_slot_(uint64_t index) noexcept {
        return ::fixy::Index<TAIL_CAPACITY>::check(index & TAIL_MASK).expect("a masked tail is below the capacity");
    }

    // The run from start up to end, for mint_published_run, which checked it
    // against the two counters.
    [[nodiscard]] static constexpr PublishedRun run_of_(MetaIndex start, MetaIndex end) noexcept {
        return PublishedRun{start, end};
    }
    template <class View>
        requires MetaLogConsumerViewArg<View>
    friend ::fixy::Option<PublishedRun> mint_published_run(View view, MetaIndex start, MetaIndex end) noexcept;

    // Releases the step records after the tail.  The step is at least one
    // record and at most CAPACITY, so the release moves the tail forward with
    // no compare, and it loads nothing from tail (the wide counter of
    // fixy/Mutation.h).  The door is private, because a step compares
    // nothing with the head: release_to checks the floor and then calls it.
    // A release of a run follows the copy of the run in the program order of
    // the consumer, and the release store of tail carries that order to the
    // producer.
    static void advance_tail_(Consumer& consumer, ::fixy::WideStep<CAPACITY> step) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        consumer.owner_->tail_.publish(consumer, step);
    }

    // A run that fill_run_ wrote: the index of its first record, and its
    // count as the step of the wide copy of the head.  fill_run_ is the one
    // place that makes such a step, from a count that its test of zero and
    // the type of its run (MetaRun) bound to 1 thru CAPACITY.
    struct FilledRun {
        MetaIndex start{};
        ::fixy::WideStep<CAPACITY> step = ::fixy::WideStep<CAPACITY>::one();
    };

    // Writes the run of records at the head, and gives its run, or no value
    // if the buffer is full or the run is empty.  The append then publishes
    // the head past the run.  An Option and not the index none, so the
    // optimizer folds the test of the append into the branch that wrote the
    // run.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<FilledRun> fill_run_(producer_state& state, MetaRun run)
        CRUCIBLE_NO_THREAD_SAFETY {
        // The count and the positions below have the width of a View count
        // (64 bits on each supported platform), so the test of the run and
        // the check of each window compare the same values, and the
        // optimizer removes the checks.  The run holds at most CAPACITY
        // records (MetaRun), so the window of the second run of a wrap fits.
        // The assume states that bound on the count that the windows and the
        // step below read, so the optimizer folds their checks.
        const ::fixy::View<const TensorMeta> metas = run.view();
        const uint64_t n = metas.size();
        [[assume(n <= CAPACITY)]];
        if (n == 0) [[unlikely]]
            return ::fixy::none;

        const uint64_t h = state.own_head.get();

        // A private view that says there is room is always right, because the
        // real counter only ever frees more. Only the other answer needs the
        // cross-core read.
        if (h - state.cached_tail.get() + n > CAPACITY) [[unlikely]] {
            state.cached_tail.advance(tail_.get());
            if (h - state.cached_tail.get() + n > CAPACITY) [[unlikely]] {
                return ::fixy::none;
            }
        }

        const uint64_t start_pos = h & MASK;

        if (n <= CAPACITY - start_pos) [[likely]] {
            write_records_(start_pos, metas, 0, n);
        } else {
            // The run wraps the end of the buffer, so it splits in two.
            const uint64_t first_chunk = CAPACITY - start_pos;
            write_records_(start_pos, metas, 0, first_chunk);
            write_records_(0, metas, first_chunk, n - first_chunk);
        }

        // One record spans three cache lines, hence three prefetches. The
        // sizes, the strides and the data pointer start at the offsets 0, 64
        // and 128 of a record. Issuing them before the publishing store
        // rather than after gives them the whole of the caller's remaining
        // work to complete in. The prefetch itself has no bearing on when
        // the copy above becomes visible.  Each prefetch prepares a write, and
        // the locality 3 keeps the line in each level of the cache.
        {
            const TensorMeta& next_record = record_at_(h + n);
            constexpr ::fixy::PrefetchAccess write_access = ::fixy::PrefetchAccess::write;
            ::fixy::prefetch<write_access, 3>(next_record.sizes);
            ::fixy::prefetch<write_access, 3>(next_record.strides);
            ::fixy::prefetch<write_access, 3>(next_record.data_ptr);
        }

        const MetaIndex result{h};
        // The index is the one from before the publish. The one after it
        // would name the slot past the block just written, and every reader
        // would skip the block.  The construction states it, so the check is
        // an oracle of the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, result.raw() == h);
        // n is at least one after the test of zero and at most CAPACITY by
        // the type of the run, so the check of the step folds away.
        return ::fixy::Option<FilledRun>::some(
            FilledRun{.start = result, .step = ::fixy::WideStep<CAPACITY>::check_within_bound(n)});
    }

    // The record in the slot of index: the index masked by MASK.  The mask
    // keeps the slot below CAPACITY, so the check of the slot folds away.
    [[nodiscard]] TensorMeta const& record_at_(uint64_t index) const noexcept {
        return records_.at(::fixy::Index<CAPACITY>::check(index & MASK).expect("a masked slot is below the capacity"));
    }

    // Copies the count records of src from src_at into the buffer from at,
    // through the value door of the buffer.  The caller gives two windows that
    // fit, and the count of the buffer is in its type, so the optimizer
    // removes each check of a window.
    CRUCIBLE_INLINE void write_records_(uint64_t at, ::fixy::View<TensorMeta const> src, uint64_t src_at,
                                        uint64_t count) noexcept {
        records_.copy_window(at, src.window(src_at, count).expect("the records of the copy are records of the run"))
            .expect("the records fit in the buffer");
    }

    // Copies the count records of src from src_at into dst from dst_at.  Each
    // caller gives two windows that fit.
    static void copy_records_(::fixy::View<TensorMeta> dst, uint32_t dst_at, ::fixy::View<TensorMeta const> src,
                              uint32_t src_at, uint32_t count) noexcept {
        ::fixy::copy(dst.window(dst_at, count).expect("the records fit in the destination of the copy"),
                     src.window(src_at, count).expect("the records of the copy are slots of the buffer"))
            .expect("the two windows of the copy hold the same count");
    }
};

// The run of the records from start up to end, when the producer published
// each one and the consumer released none, or no value.  The mint reads the
// head first and the tail next, each with an acquire.  The head only grows,
// so each record before the head that it read stays published.  The tail
// that it reads next is at most the head at that instant, so the run holds
// at most CAPACITY records.  The two counters move on other threads, so the
// check runs at run time, one time for each run.  Complexity: O(1).
template <class View>
    requires MetaLogConsumerViewArg<View>
[[nodiscard]] ::fixy::Option<PublishedRun> mint_published_run(View view, MetaIndex start, MetaIndex end) noexcept {
    const MetaIndex head = view->total_produced();
    const MetaIndex tail = view->total_released();
    if (is_before(start, tail) || is_before(end, start) || is_before(head, end)) return ::fixy::none;
    return ::fixy::some(MetaLog::run_of_(start, end));
}

// An append count that has already been checked against the capacity. Asking
// for more records than the buffer holds is not a transient failure that a
// retry clears: no state of the consumer can ever satisfy it, so the request
// is refused rather than looping. A caller that establishes the bound once at
// a boundary can carry this instead of re-checking at every layer.
using ValidMetaAppendCount = ::fixy::Refined<::fixy::bounded_above<MetaLog::CAPACITY>, uint32_t>;

[[nodiscard, gnu::const]] inline constexpr uint32_t make_meta_append_count(ValidMetaAppendCount raw) noexcept {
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
