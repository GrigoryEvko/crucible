#pragma once

// The trace ring and the metadata log of a test that drives a
// BackgroundThread with no Vigil.  The rig holds each in a held split
// (fixy/concurrent/SpscEnds.h), as the Vigil does.  The producer sides open
// with the proof of the rig, which only the rig builds, and the consumer
// sides open with the proofs of the drain stage and of the publish stage.  So
// the rig gives the constructor of a BackgroundThread the two consumer sides
// that it holds, and the test writes each op through the doors of the rig on
// one thread.
//
// RigRing holds a ring, RigLog holds a log, and TraceRig holds one of each.
// A test that runs some pipelines one after the other can give one RigLog to
// each of them, so it holds one log of 176 MiB and not one for each case.
//
// A rig must live longer than each BackgroundThread that holds its sides: a
// test declares the rig before the BackgroundThread.  The plugin refuses a
// static that reaches a loan key, so a rig is a static only in the PROBE
// region of a death test, as in test_transaction_owner.
//
// Local holds a ring or a log whose two sides open with the proofs of the
// test, for a test or a bench with no BackgroundThread.  OpenRing and OpenLog
// wrap a Local with one door for each door of the owner, and each door opens
// the side that the owner door takes.  record_local records an op through a
// local ring and a local log, as the Vigil does.

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceRing.h>
#include <crucible/ValidatedOp.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkWord.h>
#include <fixy/concurrent/SpscEnds.h>
#include <fixy/os/Pages.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace crucible::test {

// A descriptor of the sizes [128, 256], whose data pointer is the synthetic
// address.  No code reads through the pointer.
[[nodiscard]] inline TensorMeta synthetic_meta(SyntheticAddress address) {
    TensorMeta meta{};
    meta.data_ptr = mint_synthetic_data_ptr(address);
    const ::fixy::FixedArray<TensorDim, 2> dims{::crucible::tensor_dim(128), ::crucible::tensor_dim(256)};
    meta.set_shape(contiguous_tensor_shape(TensorSizes{dims.view()}).expect("a contiguous shape of rank 2"));
    meta.dtype = ScalarType::Float;
    meta.device_type = DeviceType::CUDA;
    meta.device_idx = 0;
    return meta;
}

// The pages that a Vigil gives its log on this host (log_pages_of).
[[nodiscard]] inline LogPages log_pages_of_host() noexcept {
    return log_pages_of(::fixy::pages::read_thp_defrag(::fixy::TestRunnerCtx{::foundation::effects::testing::test()}));
}

class TraceRig;
class RigRing;
class RigLog;
template <class Owner>
class Local;

// The ring takes only an entry that passed the trust ladder.  The append
// doors of a rig seal a copy of the entry that a test built field by field,
// and give it the run-time door of the ladder (validate_entry), as an entry
// from outside the process takes.  body gets the validated entry for the
// life of the seal.  An entry that the ladder refuses is a broken fixture,
// and the process ends.
template <class Body>
decltype(auto) with_test_entry(TraceRing::Entry const& entry, Body&& body) noexcept {
    TraceRing::SealedEntry const sealed{::fixy::build_sealed, [&entry]() noexcept { return entry; }};
    return static_cast<Body&&>(body)(
        validate_entry(mint_ffi_entry(sealed)).expect("the entry of a test passes the trust ladder"));
}

// The end of a record of a test that gives no op again: true, or false when a buffer had no
// room.  The recording then goes on without the op (give_up_op of crucible/ValidatedOp.h).
[[nodiscard]] inline bool keep_or_give_up(TraceRing::Producer& ring, MetaLog::Producer& log, ValidatedOp const& op,
                                          RecordAnswer const& answer) noexcept {
    return answer.match([](::fixy::Unit) noexcept { return true; },
                        [&ring, &log, &op](FullBuffer full) noexcept {
                            give_up_op(ring, log, op, full);
                            return false;
                        });
}

// Records one op through the producer ends of a local ring and a local log
// (try_record of crucible/ValidatedOp.h).  Returns false when a buffer is full.
// The definition follows the class Local.
[[nodiscard]] inline bool record_local(Local<TraceRing>& ring, Local<MetaLog>& log, ValidatedOp const& op,
                                       ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {},
                                       OpDepth depth = {}) noexcept;

// The same for a test that can give the op again: it gives the answer of the record, and a
// refusal changes nothing.
[[nodiscard]] inline RecordAnswer try_record_local(Local<TraceRing>& ring, Local<MetaLog>& log,
                                                   ValidatedOp const& op) noexcept;

// The body gets the producer ends of a local ring and of a local log in one frame.
template <class Body>
auto with_local_producers(Local<TraceRing>& ring, Local<MetaLog>& log, Body&& body) noexcept;

// The proof of the producer of a rig.  Only the rig builds one, for the frame
// of one write.  The destructor is user-provided, so no byte route builds one.
class RigProducerProof final {
    RigProducerProof() noexcept {}
    friend class RigRing;
    friend class RigLog;
    friend class TraceRig;

public:
    RigProducerProof(RigProducerProof const&) = delete("a proof of a side lives for the call that made it");
    ~RigProducerProof() {}
};

// The two sides of the ring and of the log of a rig.
struct RigRingSides final {
    using producer_proof = RigProducerProof;
    using consumer_proof = BackgroundThread::DrainStage;
};
struct RigLogSides final {
    using producer_proof = RigProducerProof;
    using consumer_proof = BackgroundThread::PublishStage;
};

// The seed of the parked word of a test ring, from the background load
// context of the test witness, which may use the futex and the barrier.
[[nodiscard]] inline ::fixy::concurrent::ParkSeed make_test_ring_seed() noexcept {
    return TraceRing::make_park_seed(::fixy::BgLoadCtx{::foundation::effects::testing::bg()});
}

// The trace ring of a rig.
class RigRing final {
public:
    RigRing() noexcept
        : ring_{::fixy::concurrent::mint_held_spsc_split<TraceRing, RigRingSides>(
              ::foundation::effects::testing::test().alloc, ::foundation::effects::testing::test().alloc,
              make_test_ring_seed())} {}

    RigRing(RigRing const&) = delete("a BackgroundThread holds the side of a ring, so the ring does not copy");
    RigRing(RigRing&&) = delete("a BackgroundThread holds the side of a ring, so the ring does not move");

    // Appends one entry, with a meta start that the test gives.  Returns
    // false when the ring is full.
    [[nodiscard]] bool append_entry(TraceRing::Entry const& entry, MetaIndex meta_start = MetaIndex::none(),
                                    ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {},
                                    OpDepth depth = {}) noexcept {
        return with_test_entry(entry, [&](TraceRing::ValidatedEntry validated) noexcept {
            return ring_.producer_side().with_end(RigProducerProof{}, [validated, meta_start, scope_hash, callsite_hash,
                                                                       depth](TraceRing::Producer& ring) noexcept {
                return TraceRing::try_append(ring, validated, meta_start, scope_hash, callsite_hash, depth);
            });
        });
    }

    // The consumer side, which a BackgroundThread holds.
    [[nodiscard]] BackgroundThread::TraceRingSide& side() & noexcept { return ring_.consumer_side(); }

    // The counters, which any thread reads.
    [[nodiscard]] uint64_t total_produced() const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.total_produced(); });
    }
    [[nodiscard]] ::fixy::Stale<uint32_t> size() const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.size(); });
    }
    [[nodiscard]] uint32_t consumer_sleeps() const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.consumer_sleeps(); });
    }
    [[nodiscard]] uint32_t consumer_wakes() const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.consumer_wakes(); });
    }

private:
    friend class TraceRig;

    ::fixy::concurrent::SpscHeldSplit<TraceRing, RigRingSides> ring_;
};

// The metadata log of a rig.
class RigLog final {
public:
    // The log starts at the index start, so a test puts its first record near
    // the end of the buffer, or near the wrap of 32 bits.  A test that fills
    // the log can give it a small budget (MetaLog::capacity_of).  The log takes
    // the pages of a Vigil on this host, or the ones that a test states.
    explicit RigLog(MetaIndex start = MetaIndex{0}, ::fixy::ByteCount budget = MetaLog::DEFAULT_BUDGET,
                    LogPages pages = log_pages_of_host()) noexcept
        : log_{::fixy::concurrent::mint_held_spsc_split<MetaLog, RigLogSides>(
              ::foundation::effects::testing::test().alloc, ::foundation::effects::testing::test().alloc,
              ::fixy::WideStart::check_below_limit(start.raw()), budget, pages)} {}

    RigLog(RigLog const&) = delete("a BackgroundThread holds the side of a log, so the log does not copy");
    RigLog(RigLog&&) = delete("a BackgroundThread holds the side of a log, so the log does not move");

    // Appends a run of records, and gives the index of the first, or no
    // index when the log is full or the run is empty.
    [[nodiscard]] MetaIndex append_metas(::fixy::View<const TensorMeta> metas) noexcept {
        return log_.producer_side().with_end(RigProducerProof{},
                                             [run = mint_checked_meta_run(metas)](MetaLog::Producer& log) noexcept {
                                                 return MetaLog::try_append(log, run);
                                             });
    }

    // The consumer side, which a BackgroundThread holds.
    [[nodiscard]] BackgroundThread::MetaLogSide& side() & noexcept { return log_.consumer_side(); }

    // The counters, which any thread reads.
    [[nodiscard]] MetaIndex total_produced() const noexcept {
        return log_.with_owner([](MetaLog const& log) noexcept { return log.total_produced(); });
    }
    [[nodiscard]] MetaIndex total_released() const noexcept {
        return log_.with_owner([](MetaLog const& log) noexcept { return log.total_released(); });
    }
    [[nodiscard]] ::fixy::Stale<uint32_t> size() const noexcept {
        return log_.with_owner([](MetaLog const& log) noexcept { return log.size(); });
    }
    [[nodiscard]] std::size_t ready_segments() const noexcept {
        return log_.with_owner([](MetaLog const& log) noexcept { return log.ready_segments(); });
    }

    // The log as const, for a test that reads its records or builds a trace
    // from it.  The test reads only records that it appended.
    [[nodiscard]] ::fixy::Ref<MetaLog const, ::fixy::concurrent::SpscSplitBrand<MetaLog>> view() & noexcept {
        return log_.consumer_side().owner_view();
    }

private:
    friend class TraceRig;

    ::fixy::concurrent::SpscHeldSplit<MetaLog, RigLogSides> log_;
};

// A ring or a log whose two sides the test opens itself, with no
// BackgroundThread.  It holds the owner in a held split whose two proofs only
// the doors of this header build, so each door below opens one side for its
// body, and with_ends opens the two sides in one frame, as for a reset.  A
// test that drives the two sides from two threads gives each thread its own
// door calls, and it states the reason with run_joined_raw_probe.
class LocalProducerProof final {
    LocalProducerProof() noexcept {}
    template <class>
    friend class Local;
    template <class Body>
    friend auto with_local_producers(Local<TraceRing>&, Local<MetaLog>&, Body&&) noexcept;

public:
    LocalProducerProof(LocalProducerProof const&) = delete("a proof of a side lives for the call that made it");
    ~LocalProducerProof() {}
};
class LocalConsumerProof final {
    LocalConsumerProof() noexcept {}
    template <class>
    friend class Local;

public:
    LocalConsumerProof(LocalConsumerProof const&) = delete("a proof of a side lives for the call that made it");
    ~LocalConsumerProof() {}
};
struct LocalSides final {
    using producer_proof = LocalProducerProof;
    using consumer_proof = LocalConsumerProof;
};

template <class Owner>
class Local final {
public:
    // The arguments after the allocation capability build the owner, such as
    // the start index of a log.
    template <class... Args>
    explicit Local(Args&&... args) noexcept
        : split_{::fixy::concurrent::mint_held_spsc_split<Owner, LocalSides>(
              ::foundation::effects::testing::test().alloc, static_cast<Args&&>(args)...)} {}

    Local(Local const&) = delete("a local owner holds the one owner of its test");
    Local(Local&&) = delete("a local owner holds the one owner of its test");

    // The body gets the producer end, the consumer end, or the two.
    template <class Body>
    auto with_producer(Body&& body) noexcept {
        return split_.producer_side().with_end(LocalProducerProof{}, static_cast<Body&&>(body));
    }
    template <class Body>
    auto with_consumer(Body&& body) noexcept {
        return split_.consumer_side().with_end(LocalConsumerProof{}, static_cast<Body&&>(body));
    }
    template <class Body>
    auto with_ends(Body&& body) noexcept {
        LocalProducerProof const producer{};
        LocalConsumerProof const consumer{};
        return ::fixy::concurrent::with_held_ends(split_.producer_side(), producer, split_.consumer_side(), consumer,
                                                  static_cast<Body&&>(body));
    }

    // The body gets the pair of the two ends, as for a reset.
    template <class Body>
    auto with_end_pair(Body&& body) noexcept {
        LocalProducerProof const producer{};
        LocalConsumerProof const consumer{};
        return split_.with_end_pair(producer, consumer, static_cast<Body&&>(body));
    }

    // The body gets the owner as const.
    template <class Body>
    auto with_owner(Body&& body) const noexcept {
        return split_.with_owner(static_cast<Body&&>(body));
    }

    // The owner as const, for a test that builds a trace from a log: the
    // view of the consumer side (owner_view of fixy/concurrent/SpscEnds.h).
    [[nodiscard]] ::fixy::Ref<Owner const, ::fixy::concurrent::SpscSplitBrand<Owner>> owner_view() & noexcept {
        return split_.consumer_side().owner_view();
    }

private:
    template <class Body>
    friend auto with_local_producers(Local<TraceRing>&, Local<MetaLog>&, Body&&) noexcept;

    ::fixy::concurrent::SpscHeldSplit<Owner, LocalSides> split_;
};

using LocalRing = Local<TraceRing>;
using LocalLog = Local<MetaLog>;

template <class Body>
auto with_local_producers(LocalRing& ring, LocalLog& log, Body&& body) noexcept {
    LocalProducerProof const proof{};
    return ::fixy::concurrent::with_held_ends(ring.split_.producer_side(), proof, log.split_.producer_side(), proof,
                                              static_cast<Body&&>(body));
}

inline bool record_local(LocalRing& ring, LocalLog& log, ValidatedOp const& op, ScopeHash scope_hash,
                         CallsiteHash callsite_hash, OpDepth depth) noexcept {
    return with_local_producers(
        ring, log,
        [&op, scope_hash, callsite_hash, depth](TraceRing::Producer& ring_end, MetaLog::Producer& log_end) noexcept {
            return keep_or_give_up(ring_end, log_end, op,
                                   try_record(ring_end, log_end, op, scope_hash, callsite_hash, depth));
        });
}

inline RecordAnswer try_record_local(LocalRing& ring, LocalLog& log, ValidatedOp const& op) noexcept {
    return with_local_producers(ring, log, [&op](TraceRing::Producer& ring_end, MetaLog::Producer& log_end) noexcept {
        return try_record(ring_end, log_end, op, ScopeHash{}, CallsiteHash{}, OpDepth{});
    });
}

// A local ring with a door of the test for each door of a side: each door
// opens the side for one call.  A test that drives a ring with no pipeline
// holds one of these in a Box, because the ring is 6 MiB.
class OpenRing final {
public:
    OpenRing() noexcept = default;

    [[nodiscard]] bool try_append(TraceRing::Entry const& entry, MetaIndex meta_start = MetaIndex::none(),
                                  ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {},
                                  OpDepth depth = {}) noexcept {
        return with_test_entry(entry, [&](TraceRing::ValidatedEntry validated) noexcept {
            return try_append(validated, meta_start, scope_hash, callsite_hash, depth);
        });
    }

    // The append of an entry that passed the ladder, for a bench that
    // validates its entry one time before its loop.
    [[nodiscard]] bool try_append(TraceRing::ValidatedEntry validated, MetaIndex meta_start = MetaIndex::none(),
                                  ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {},
                                  OpDepth depth = {}) noexcept {
        return local_.with_producer(
            [validated, meta_start, scope_hash, callsite_hash, depth](TraceRing::Producer& end) noexcept {
                return TraceRing::try_append(end, validated, meta_start, scope_hash, callsite_hash, depth);
            });
    }

    // The append that builds its entry in its slot
    // (TraceRing::with_reserved_entry): body keeps the slot or drops it.
    template <class Build, class Body>
    [[nodiscard]] TraceRing::ReservedEnd with_reserved_entry(Build const& build, Body const& body) noexcept {
        return local_.with_producer([&build, &body](TraceRing::Producer& end) noexcept {
            return TraceRing::with_reserved_entry(end, build, body);
        });
    }

    template <class Ctx>
    [[nodiscard]] bool try_append_pure(Ctx const& ctx, TraceRing::Entry const& entry,
                                       MetaIndex meta_start = MetaIndex::none(), ScopeHash scope_hash = {},
                                       CallsiteHash callsite_hash = {}, OpDepth depth = {}) noexcept {
        return with_test_entry(entry, [&](TraceRing::ValidatedEntry validated) noexcept {
            return local_.with_producer([&ctx, validated, meta_start, scope_hash, callsite_hash,
                                         depth](TraceRing::Producer& end) noexcept {
                return TraceRing::try_append_pure(ctx, end, validated, meta_start, scope_hash, callsite_hash, depth);
            });
        });
    }

    // The runs are the runs of the frames of the caller, which the drain
    // takes by move.  Each door erases the brand and the fixed extent of each
    // run before it opens the frame of the consumer side (erase_brand of
    // foundation/core/Region.h).  So the frame and the flattened body of the
    // drain are one instance for each set of element types, and not one for
    // each frame of a caller.
    template <class... Runs>
    [[nodiscard]] uint32_t drain(Runs... runs) noexcept {
        return drain_erased_(erased_run_(std::move(runs))...);
    }

    template <class Ctx, class... Runs>
    [[nodiscard]] uint32_t drain_pure(Ctx const& ctx, Runs... runs) noexcept {
        return drain_pure_erased_(ctx, erased_run_(std::move(runs))...);
    }

    template <class... Runs>
    [[nodiscard]] uint32_t try_pop_batch(Runs... runs) noexcept {
        return pop_batch_erased_(erased_run_(std::move(runs))...);
    }

    [[nodiscard]] ::fixy::Result<TraceRing::OpColumns, ::fixy::AllocError>
    try_pop_columns(TraceRing::ParkEntries most) noexcept {
        return local_.with_consumer([most](TraceRing::Consumer& end) noexcept {
            return TraceRing::try_pop_columns(end, ::foundation::effects::testing::test().alloc, most);
        });
    }
    [[nodiscard]] TraceRing::OpColumns pop_columns(TraceRing::ParkEntries most) noexcept {
        return try_pop_columns(most).expect("the host has memory for the columns of a pop");
    }

    // Empties the ring, with the pair of its two ends.
    void reset() noexcept {
        local_.with_end_pair([](TraceRing::EndPair& ends) noexcept { TraceRing::reset(ends); });
    }

    [[nodiscard]] ::fixy::Stale<uint32_t> size() const noexcept {
        return local_.with_owner([](TraceRing const& ring) noexcept { return ring.size(); });
    }
    [[nodiscard]] uint64_t total_produced() const noexcept {
        return local_.with_owner([](TraceRing const& ring) noexcept { return ring.total_produced(); });
    }
    [[nodiscard]] uint64_t drops() const noexcept {
        return local_.with_owner([](TraceRing const& ring) noexcept { return ring.drops(); });
    }
    [[nodiscard]] bool has_gap_from(TracePosition position) const noexcept {
        return local_.with_owner([position](TraceRing const& ring) noexcept { return ring.has_gap_from(position); });
    }

private:
    // The run on the erased identity with a dynamic extent.
    template <class T, class Brand, std::size_t Extent>
    [[nodiscard]] static auto erased_run_(::fixy::ViewMut<T, Brand, Extent>&& run) noexcept {
        auto erased = ::fixy::erase_brand(std::move(run));
        if constexpr (Extent == ::fixy::dynamic_extent) {
            return erased;
        } else {
            return ::fixy::ViewMut<T, typename decltype(erased)::brand_type>{std::move(erased)};
        }
    }

    // The frames of the three drains, on the erased runs.  The body holds
    // each erased run by value: the store check refuses a body that writes an
    // erased run of its caller, because each erased run has one type.
    template <class... Erased>
    [[nodiscard]] uint32_t drain_erased_(Erased... runs) noexcept {
        return local_.with_consumer([... held = std::move(runs)](TraceRing::Consumer& end) mutable noexcept {
            return TraceRing::drain(end, std::move(held)...);
        });
    }

    template <class Ctx, class... Erased>
    [[nodiscard]] uint32_t drain_pure_erased_(Ctx const& ctx, Erased... runs) noexcept {
        return local_.with_consumer([&ctx, ... held = std::move(runs)](TraceRing::Consumer& end) mutable noexcept {
            return TraceRing::drain_pure(ctx, end, std::move(held)...);
        });
    }

    // The batch pop gives the filled prefix of the entries, and the body gives
    // the count of that prefix.  A drain fills at most the count of its runs,
    // so the count fits 32 bits.
    template <class... Erased>
    [[nodiscard]] uint32_t pop_batch_erased_(Erased... runs) noexcept {
        return local_.with_consumer([... held = std::move(runs)](TraceRing::Consumer& end) mutable noexcept {
            return ::fixy::narrow<uint32_t>(TraceRing::try_pop_batch(end, std::move(held)...).size())
                .expect("a drain fills at most the count of its runs");
        });
    }

    Local<TraceRing> local_{::foundation::effects::testing::test().alloc, make_test_ring_seed()};
};

// A local log with a door of the test for each door of a side and each read
// of the owner, as for OpenRing.
class OpenLog final {
public:
    // The log starts at the index start, and holds the records of the budget.  Its pages are the ones
    // of a rig (RigLog).
    explicit OpenLog(MetaIndex start = MetaIndex{0}, ::fixy::ByteCount budget = MetaLog::DEFAULT_BUDGET,
                     LogPages pages = log_pages_of_host()) noexcept
        : local_{::foundation::effects::testing::test().alloc, ::fixy::WideStart::check_below_limit(start.raw()),
                 budget, pages} {}

    // The provisioner of the log, on the side of the consumer.
    void provision() noexcept {
        local_.with_consumer([](MetaLog::Consumer& end) noexcept { MetaLog::provision(end); });
    }
    // One step of the provisioner: true when the step found work.
    [[nodiscard]] bool provision_step(ProvisionerLoad load = ProvisionerLoad::idle) noexcept {
        return local_.with_consumer(
            [load](MetaLog::Consumer& end) noexcept { return MetaLog::provision_step(end, load); });
    }
    // One turn of the provisioner beside other work: true when it made a segment resident.
    [[nodiscard]] bool provision_beside() noexcept {
        return local_.with_consumer([](MetaLog::Consumer& end) noexcept { return MetaLog::provision_beside(end); });
    }
    // True when the kernel gave small pages to the last segments, on the side of the consumer.
    [[nodiscard]] bool has_small_pages() noexcept {
        return local_.with_consumer([](MetaLog::Consumer& end) noexcept { return MetaLog::has_small_pages(end); });
    }
    // One step of a log at rest, on the side of the consumer: true when the pages of a
    // segment went back.
    [[nodiscard]] bool give_back_step() noexcept {
        return local_.with_consumer([](MetaLog::Consumer& end) noexcept { return MetaLog::give_back_step(end); });
    }
    [[nodiscard]] uint64_t refused_ops() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.refused_ops(); });
    }
    [[nodiscard]] uint64_t refused_records() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.refused_records(); });
    }
    [[nodiscard]] uint64_t populate_refusals() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.populate_refusals(); });
    }
    [[nodiscard]] uint64_t late_segments() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.late_segments(); });
    }
    [[nodiscard]] std::size_t ready_segments() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.ready_segments(); });
    }
    [[nodiscard]] uint64_t capacity() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.capacity(); });
    }

    [[nodiscard]] MetaIndex try_append(MetaRun metas) noexcept {
        return local_.with_producer(
            [metas](MetaLog::Producer& end) noexcept { return MetaLog::try_append(end, metas); });
    }

    template <class Ctx>
    [[nodiscard]] MetaIndex try_append_pure(Ctx const& ctx, MetaRun metas) noexcept {
        return local_.with_producer(
            [&ctx, metas](MetaLog::Producer& end) noexcept { return MetaLog::try_append_pure(ctx, end, metas); });
    }

    void release_to(MetaIndex floor) noexcept {
        local_.with_consumer([floor](MetaLog::Consumer& end) noexcept { MetaLog::release_to(end, floor); });
    }

    // Appends one tail to the tail ring, or gives false when the ring is full.
    [[nodiscard]] bool try_append_tail(ScalarTail const& tail) noexcept {
        return local_.with_producer([&tail](MetaLog::Producer& end) noexcept {
            return MetaLog::try_put_tail(end, tail, tail.trace_position());
        });
    }

    void release_tails_to(TailRecord floor) noexcept {
        local_.with_consumer([floor](MetaLog::Consumer& end) noexcept { MetaLog::release_tails_to(end, floor); });
    }

    [[nodiscard]] ScalarTail copy_tail(TailRecord index) const noexcept { return view_->copy_tail(index); }
    [[nodiscard]] TailRecord tails_produced() const noexcept { return view_->tails_produced(); }
    [[nodiscard]] TailRecord tails_released() const noexcept { return view_->tails_released(); }

    // Empties the log, with the pair of its two ends.
    void reset() noexcept {
        local_.with_end_pair([](MetaLog::EndPair& ends) noexcept { MetaLog::reset(ends); });
    }

    // A record holds the data pointer of its tensor, and no frame gives such
    // a value out or writes it into a run of the caller, so each copy of a
    // record goes through the view of the consumer side.  Each copy mints the
    // run that it reads, and a run that the log does not hold ends the test.
    [[nodiscard]] TensorMeta copy_record(MetaIndex index) const noexcept {
        return view_->copy_record(published_(index, 1), index);
    }
    void copy_run(MetaIndex start, ::fixy::View<TensorMeta> dst) const noexcept {
        view_->copy_run(published_(start, dst.size()), dst);
    }
    template <class Brand, std::size_t Extent>
    void copy_run(MetaIndex start, ::fixy::ViewMut<TensorMeta, Brand, Extent> dst) const noexcept {
        const PublishedRun run = published_(start, dst.size());
        view_->copy_run(run, std::move(dst));
    }

    // Copies count records from start into a new run of arena, through the
    // write lease of the run, and gives the run.  The copy calls tell with each position that it
    // is through with.
    template <class Arena, class Tell>
    [[nodiscard]] auto copy_run_written(Arena& arena, MetaIndex start, uint32_t count,
                                        Tell const& tell) const noexcept {
        const PublishedRun run = published_(start, count);
        return arena.template write_array<TensorMeta>(
            ::foundation::effects::testing::test().alloc, ::fixy::ElementCount{count},
            [this, run, &tell](::fixy::ArenaWriteLease<TensorMeta>& lease) noexcept {
                view_->copy_run(run, lease, tell);
            });
    }
    [[nodiscard]] bool holds_record(TensorMeta const& record) const noexcept {
        return local_.with_owner([&record](MetaLog const& log) noexcept { return log.holds_record(record); });
    }
    [[nodiscard]] ::fixy::Stale<uint32_t> size() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.size(); });
    }
    [[nodiscard]] MetaIndex total_produced() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.total_produced(); });
    }
    [[nodiscard]] MetaIndex total_released() const noexcept {
        return local_.with_owner([](MetaLog const& log) noexcept { return log.total_released(); });
    }

    // The log as const, for a bench that builds a trace from it.
    [[nodiscard]] ::fixy::Ref<MetaLog const, ::fixy::concurrent::SpscSplitBrand<MetaLog>> view() const noexcept {
        return view_;
    }

private:
    // The run of count records from start, which the log must hold.
    [[nodiscard]] PublishedRun published_(MetaIndex start, uint64_t count) const noexcept {
        return mint_published_run(view_, start, MetaIndex{start.raw() + count})
            .expect("a test reads only records that the log holds");
    }

    Local<MetaLog> local_;
    // The view of the consumer side, which lives as long as local_.  A body
    // of a frame captures the log by a const reference, so the Ref gives no
    // slot that a body writes.
    ::fixy::Ref<MetaLog const, ::fixy::concurrent::SpscSplitBrand<MetaLog>> const view_{local_.owner_view()};
};

// A ring and a log.
class TraceRig final {
public:
    explicit TraceRig(MetaIndex log_start = MetaIndex{0}, ::fixy::ByteCount log_budget = MetaLog::DEFAULT_BUDGET,
                      LogPages log_pages = log_pages_of_host()) noexcept
        : log_{log_start, log_budget, log_pages} {}

    TraceRig(TraceRig const&) = delete("a rig holds the one ring and the one log of its test");
    TraceRig(TraceRig&&) = delete("a BackgroundThread holds the sides of a rig, so the rig does not move");

    // Records one op through the producer sides of the ring and of the log
    // (try_record of crucible/ValidatedOp.h).  Returns false when the ring is full.
    [[nodiscard]] bool record(ValidatedOp const& op, ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {},
                              OpDepth depth = {}) noexcept {
        RigProducerProof const proof{};
        return ::fixy::concurrent::with_held_ends(
            ring_.ring_.producer_side(), proof, log_.log_.producer_side(), proof,
            [&op, scope_hash, callsite_hash, depth](TraceRing::Producer& ring, MetaLog::Producer& log) noexcept {
                return keep_or_give_up(ring, log, op, try_record(ring, log, op, scope_hash, callsite_hash, depth));
            });
    }

    // Records one op with its tail (try_record_tailed of
    // crucible/ValidatedOp.h).  Returns false when the ring or the tail ring
    // is full.
    [[nodiscard]] bool record_tailed(ValidatedOp const& op, ScalarTail const& tail, ScopeHash scope_hash = {},
                                     CallsiteHash callsite_hash = {}, OpDepth depth = {}) noexcept {
        RigProducerProof const proof{};
        return ::fixy::concurrent::with_held_ends(
            ring_.ring_.producer_side(), proof, log_.log_.producer_side(), proof,
            [&op, &tail, scope_hash, callsite_hash, depth](TraceRing::Producer& ring, MetaLog::Producer& log) noexcept {
                return keep_or_give_up(ring, log, op,
                                       try_record_tailed(ring, log, op, scope_hash, callsite_hash, depth, tail));
            });
    }

    // Records one op, with its tail when the tail holds a scalar, and gives the answer.  A
    // refusal changes nothing, so the test can record the same op again.
    [[nodiscard]] RecordAnswer try_record_op(ValidatedOp const& op, ScalarTail const& tail) noexcept {
        RigProducerProof const proof{};
        return ::fixy::concurrent::with_held_ends(
            ring_.ring_.producer_side(), proof, log_.log_.producer_side(), proof,
            [&op, &tail](TraceRing::Producer& ring, MetaLog::Producer& log) noexcept {
                return tail.empty() ? try_record(ring, log, op, ScopeHash{}, CallsiteHash{}, OpDepth{})
                                    : try_record_tailed(ring, log, op, ScopeHash{}, CallsiteHash{}, OpDepth{}, tail);
            });
    }

    [[nodiscard]] bool append_entry(TraceRing::Entry const& entry, MetaIndex meta_start = MetaIndex::none(),
                                    ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {},
                                    OpDepth depth = {}) noexcept {
        return ring_.append_entry(entry, meta_start, scope_hash, callsite_hash, depth);
    }
    [[nodiscard]] MetaIndex append_metas(::fixy::View<const TensorMeta> metas) noexcept {
        return log_.append_metas(metas);
    }

    // Appends one tail to the tail ring of the log, with the position that it
    // holds, and no entry.  A test that pairs a tail with no op, or two
    // tails out of order, takes it.  Returns false when the ring is full.
    [[nodiscard]] bool append_tail(ScalarTail const& tail) noexcept {
        return log_.log_.producer_side().with_end(RigProducerProof{}, [&tail](MetaLog::Producer& log) noexcept {
            return MetaLog::try_put_tail(log, tail, tail.trace_position());
        });
    }

    // The counters of the tail ring.
    [[nodiscard]] TailRecord tails_produced() & noexcept { return log_.view()->tails_produced(); }
    [[nodiscard]] TailRecord tails_released() & noexcept { return log_.view()->tails_released(); }

    [[nodiscard]] BackgroundThread::TraceRingSide& ring_side() & noexcept { return ring_.side(); }
    [[nodiscard]] BackgroundThread::MetaLogSide& log_side() & noexcept { return log_.side(); }

    [[nodiscard]] uint64_t ring_total_produced() const noexcept { return ring_.total_produced(); }
    [[nodiscard]] ::fixy::Stale<uint32_t> ring_size() const noexcept { return ring_.size(); }
    // True when the ring takes the next op of the producer.  Only the producer fills the
    // ring, so the answer stays true until its append.  A producer that loses no op waits
    // for it, because each refused append leaves a gap in the stream, also when the
    // producer gives the op again (TraceRing::has_gap_from).
    [[nodiscard]] bool has_room() const noexcept { return ring_size().peek() < TraceRing::CAPACITY; }
    [[nodiscard]] uint32_t ring_consumer_sleeps() const noexcept { return ring_.consumer_sleeps(); }
    [[nodiscard]] uint32_t ring_consumer_wakes() const noexcept { return ring_.consumer_wakes(); }
    [[nodiscard]] MetaIndex log_total_produced() const noexcept { return log_.total_produced(); }
    [[nodiscard]] MetaIndex log_total_released() const noexcept { return log_.total_released(); }
    [[nodiscard]] ::fixy::Stale<uint32_t> log_size() const noexcept { return log_.size(); }
    [[nodiscard]] ::fixy::Ref<MetaLog const, ::fixy::concurrent::SpscSplitBrand<MetaLog>> log_view() & noexcept {
        return log_.view();
    }

private:
    RigRing ring_;
    RigLog log_;
};

}  // namespace crucible::test
