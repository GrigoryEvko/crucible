// The bodies of the cold and background members of crucible/BackgroundThread.h:
// the start and the stop of the pipeline thread, the thread body, the
// channels and the four pipeline stages.  The trace graph build is in
// src/BackgroundThreadTraceBuild.cpp, the memory plan and the publish of a region
// are in src/BackgroundThreadMemoryPlan.cpp, and the turns of the purge of the
// host are in src/BackgroundThreadPurge.cpp.  The cut of the held ops and the
// messages of the detect stage are in src/PendingOps.cpp.
//
// Only this translation unit instantiates the pipeline: run_pipeline_ holds
// the body of run_in_row, over fixy::BgLoadCtx, the one context that admits
// the row of the pipeline.

#include <crucible/BackgroundThread.h>

#include "PlanPacking.h"

#include <crucible/CKernel.h>
#include <crucible/CommitMarkers.h>
#include <crucible/HostPurgeTurn.h>
#include <crucible/LogRest.h>
#include <crucible/LogPlaces.h>
#include <crucible/SchemaTable.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/PermissionedBoxChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/Pipeline.h>
#include <fixy/concurrent/Stage.h>
#include <fixy/concurrent/StageNet.h>
#include <fixy/concurrent/ThreadPlaces.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Membarrier.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/SpinBudget.h>
#include <fixy/os/Time.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/alloc/Demand.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/os/Errno.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/permissions/Permission.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

namespace crucible {

namespace detail::bg_pipeline {

// The user tags of the four channels of the background pipeline.
struct StartTag {};
struct TraceBatchTag {};
struct BuildWorkTag {};
struct GraphPublishTag {};

// One call site for the root of each channel.  Each run of the pipeline
// mints its four roots here, so the type of each channel names the brand
// of one site, and the stage functions can name the channel types.
[[nodiscard]] inline auto start_root() noexcept {
    return ::foundation::permissions::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, StartTag>>();
}
[[nodiscard]] inline auto trace_batch_root() noexcept {
    return ::foundation::permissions::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, TraceBatchTag>>();
}
[[nodiscard]] inline auto build_work_root() noexcept {
    return ::foundation::permissions::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, BuildWorkTag>>();
}
[[nodiscard]] inline auto graph_publish_root() noexcept {
    return ::foundation::permissions::mint_permission_root<
        ::fixy::concurrent::channel_tag::Whole<::fixy::concurrent::ChannelForm::wire, GraphPublishTag>>();
}

// The idle wait of a stage.  The publish stage with no work polls for
// SPIN_BUDGET, and then it parks until work comes.  The budget is a time, so it
// is the same on each core: a PAUSE takes from about 10 cycles to about 140
// cycles across x86_64 cores.  80 microseconds are about 2048 pauses of an AMD
// Zen 4 core.  The detect stage and the build stage spin for the time of
// StagePolicy, and the drain stage by a budget of its own.  The end of the spin
// decides only when the stage parks, and each item comes out of its channel in
// the same order.  Only the drain stage waits with a deadline:
//   - The drain stage spins kRecordPathWakeWeight wake costs on the engine of
//     foundation/os/WaitEngine.h, and then it parks on the word of the trace
//     ring (TraceRing::park_consumer, fixy/concurrent/ParkWord.h).  While ops
//     come, it parks for kWaitOps ops with a deadline, and an idle drain parks
//     for one op with none (DrainWait).  Each park has a deadline before the
//     registration of the process.  The record of each op reads the word
//     with one load after its publish.  One record at or past the position of
//     the park makes a system call, which wakes the stage: the record that
//     reaches the position, or a later one when that record misses the park.
//     The drain counts such wakes (BackgroundThread::drain_record_wakes).
//   - After a pop of few ops, a drain stage with a CPU of its own rests on
//     drain_rest_park_ of BackgroundThread for kDrainRest, with no spin.  A flush
//     and a stop end the rest at once.
//   - After a refusal of memory for one op, the drain stage rests on the same word for
//     kRefusalRest, and a detect stage whose marker got no memory rests on detect_park_
//     (rest_after_refusal).
//   - The exit of a forward and a flush ask the drain stage for the ops of the
//     ring, and they wake a stage that parks on the ring at once
//     (BackgroundThread::ask_drain_).  An exit wakes no stage that rests, so it
//     makes no call of the kernel then, and the stage reads the ask after the rest.
//   - The detect stage and the build stage receive with receive_waiting of
//     StagePolicy, so they park until the stage before them pushes or closes.
//   - A detect stage that keeps a marker or a work with no room parks on
//     detect_park_ of BackgroundThread, because it waits on the stage before it
//     and on the stage after it (BgGraphCommit, RowsInFlight).  The drain stage
//     notifies the word after each push and after its close, and the build stage
//     after each receive and after it gives the rows of a work back.
//   - A build stage whose next region has no room parks on build_park_ of
//     BackgroundThread (RegionRowLimit).  The publish stage notifies the word when
//     it takes a region out of the channel.
//   - The publish stage parks on publish_park_ of BackgroundThread.  The build
//     stage notifies the word after each push, after its close, and after it
//     stored the floors of a work (crucible/CopiedFloors.h).  The post of an
//     owner job notifies it after the post.  The drain stage notifies it when a
//     producer needs segments of the log (BackgroundThread::log_tells_).
//   - A stop wakes the drain stage (BackgroundThread::signal_stop), and the
//     close of each stage wakes the stage after it.
// A producer stage that finds its output channel full parks by StagePolicy
// until the next stage receives.  The drain stage parks there in parts of
// kFullChannelLook, and it looks at the metadata log between two of them
// (push_some_and_look).
//
// Each channel of the pipeline is a parked channel (fixy/concurrent/
// ParkedChannel.h).  It owns the counts of its waits, and each door of its ends
// notifies the count that its change can end a wait of, so no stage can wait on
// a count that no notify reaches.  Each door takes the context of its stage,
// which the stage gives to its body (fixy/concurrent/StageShape.h).
//
// A steady stream of records wakes the drain stage at most one time for
// kWaitOps ops.  A burst wakes the stage at one of its first kWaitOps
// records, and it fills the ring only for the time of the wake of a thread.  A
// foreground that records one op in each 10 ns puts 6500 ops into the ring in
// 65 microseconds, a tenth of the CAPACITY of the ring.  But the scheduler can
// run the drain stage late when each core has work.  A burst of more than
// CAPACITY ops then meets a full ring, and the program sleeps until the stage gives
// slots back (crucible/RoomWait.h).  The ring refuses an op only when the setting permits
// no pause, or after a pause that ended at its limit.
// A refused op is the degrade path of the record.  The op leaves no mark in the
// ring, so the stream that the detect stage reads has a gap.  The pipeline
// builds no region that holds the gap, and the whole iterations after it give
// regions again (test_background_thread_refused_ops).
//
// The wait policy of a stage: a spin of 10 microseconds, then a park.  The
// load context of each stage owns Block and Nondet, so it takes the policy.
using StagePolicy = ::fixy::concurrent::SpinFor<10_us>;
static_assert(::fixy::concurrent::CtxFitsWaitPolicy<::fixy::BgLoadCtx, StagePolicy>,
              "a stage of the pipeline spins and then parks, so its context must own Block and Nondet");

// The time that the publish stage polls with no work (StageIdle).
inline constexpr ::fixy::time::SpinBudget SPIN_BUDGET{80000};

// The time that the detect stage polls while it keeps a marker or a work
// (wait_on_word): the time of its receive.
inline constexpr ::fixy::time::SpinBudget KEPT_SPIN_BUDGET{StagePolicy::time.nanoseconds};

// The publish stage releases the records of a region that still waits for it
// (crucible/CopiedFloors.h).
static_assert(NamesNoLogPlace<BgGraphPublish> && NamesNoLogPlace<TraceEntry>,
              "a message to the publish stage or an op of a region names a record of the metadata log, and the "
              "producer can write over that record before the publish stage reads it");

// The wait policy of a receive with no spin, for a stage that may share its
// CPU with another thread.
using ParkAtOnce = ::fixy::concurrent::SpinFor<0_us>;

// The spin of one stage with no work: the end of the spin since the last work.
// A stage that may share its CPU with another thread
// (BackgroundThread::can_stages_spin_) skips the spin and parks at once.
class StageIdle {
public:
    StageIdle(bool can_spin, ::fixy::time::SpinBudget budget) noexcept : budget_{budget}, can_spin_{can_spin} {}

    // The stage found work.
    void reset() noexcept { is_spinning_ = false; }

    // A poll found no work.  True while the spin budget lasts, after one pause:
    // the stage polls again.  False after the budget: the stage parks.  The
    // first empty poll after work starts the budget.
    [[nodiscard]] bool spins(auto const& ctx) noexcept {
        if (!can_spin_) return false;
        const ::foundation::effects::cap::Nondet nondet =
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx);
        if (!is_spinning_) {
            spin_end_ = ::fixy::time::SpinDeadline::after(nondet, budget_);
            is_spinning_ = true;
        }
        if (spin_end_.has_passed(nondet)) return false;
        CRUCIBLE_SPIN_PAUSE;
        return true;
    }

private:
    ::fixy::time::SpinDeadline spin_end_ = ::fixy::time::SpinDeadline::passed();
    ::fixy::time::SpinBudget budget_{0};
    bool is_spinning_ = false;
    bool can_spin_ = false;
};

namespace {

// The weight of the record path in the spin of the drain stage (the wake
// weight of foundation/os/WaitBudget.h).  A drain with a core of its own takes
// each op at once while it spins, and the ops of PyTorch come 5 to 20
// microseconds apart.  A spin of one wake cost, about 3 microseconds, would end
// between most such ops.  So the drain spins 32 wake costs, about 96
// microseconds at the default wake cost, before it parks for kWaitOps ops.  The
// drain counts the wakes of the records
// (BackgroundThread::drain_record_wakes), so a measure can set the weight
// again.
inline constexpr ::foundation::os::WakeWeight kRecordPathWakeWeight{std::uint32_t{32}};

// The budget of the spin of the drain stage: the budget that a test fixed
// (BackgroundThread::Stopped::fix_drain_budget), or, when the stage has a
// CPU of its own, kRecordPathWakeWeight wake costs at the rate of the
// counter.  A stage that can share its CPU spins no tick and parks at once.
// The process holds no measured fact of a wait, so the facts are the
// defaults of WaitFacts.
[[nodiscard]] ::foundation::os::WaitBudget drain_budget_of(::fixy::Option<::foundation::os::WaitBudget> const& fixed,
                                                           bool can_spin,
                                                           ::foundation::effects::cap::Nondet nondet) noexcept {
    return fixed.match([](::foundation::os::WaitBudget const& budget) noexcept { return budget; },
                       [can_spin, nondet]() noexcept {
                           if (!can_spin) return ::foundation::os::WaitBudget::zero();
                           return ::foundation::os::wait_budget_of(
                               ::foundation::os::weighted_by(::foundation::os::WaitFacts{}, kRecordPathWakeWeight),
                               ::foundation::os::tick_rate_of_process(nondet));
                       });
}

// The deadline of an op that waits in the ring for more ops.  Each end of a park
// costs one round of wakes through the four stages, some tens of microseconds
// of processor time, so one round in each millisecond is some percent of a
// core.  A program with no exit of a forward gets its region later by this time
// and the wake of the drain, which the kernel can delay on a loaded host.
inline constexpr uint64_t kOpAgeLimitNanos = 1000000;

// The ops for which a drain that takes ops parks.  When a record misses the park,
// the ops up to the next record that ends it wait too.  This count of ops that all
// fill their frame, and the wide ops up to the next ask (Vigil::note_wide_records_), fill
// at most three quarters of the smallest metadata log, so the log keeps room for
// the ops of a missed park.  Ops of a usual size fill less than one
// segment of it.  A larger count saves no wake at a pace of 2 microseconds an op or
// more, because the age limit ends the wait first, and a fast program gets its
// regions later, because the stages start later.
inline constexpr uint32_t kWaitOps = 512;
static_assert(uint64_t{kWaitOps} * kStackRecords + BackgroundThread::kRecordsOfAnAsk + kMaxOpRecords
                  <= uint64_t{MetaLog::MIN_CAPACITY} / 4 * 3,
              "the ops of one wait of the drain fill at most three quarters of the smallest metadata log");

// The ops of a pop that is not a small one, and the rest after a small one.  A drain with a CPU
// of its own rests after it took fewer ops, and then it takes each op that came.  A region needs
// some hundred microseconds or more, so nothing waits for one op.  With no rest, a program that
// records an op each microsecond gives one batch for each op, and the drain stage and the detect
// stage then use two whole CPUs.  Each look of the drain also reads a line of the ring that the
// record of an op writes.  A fast program fills a pop, so it gets no rest.  The kernel ends the
// rest some microseconds late, and at 10 ns an op that time gives some thousand ops.
inline constexpr size_t kFewOps = 64;
inline constexpr ::fixy::Quantity<::fixy::unit::Nanosecond, uint64_t> kDrainRest{uint64_t{30000}};

// The rest of a stage after the host refused it memory (rest_after_refusal).  A refused take makes
// some calls of the kernel, and a stage with no rest would use a whole CPU for them.  With this rest,
// it uses less than one percent of one.  A program that records an op each microsecond fills a sixth of the
// trace ring in this time, so a host that has memory again soon costs the program no op.
inline constexpr ::fixy::Quantity<::fixy::unit::Nanosecond, uint64_t> kRefusalRest{uint64_t{10000000}};

// The records and the ops of a region, added, that make its build a large one (has_large_build_ of
// BackgroundThread): half of the records that the metadata log holds ready.  A build takes about
// 0.25 us for each record and for each op.  The fastest programs of PyTorch give a record in about
// 150 ns.  So during a smaller build, a program takes fewer records than the ready segments have.
inline constexpr uint64_t kLargeBuildSize = MetaLog::RECORD_READY / 2 * MetaLog::SEGMENT_RECORDS;

// The records after which the drain stage asks if the metadata log wants pages (MetaLog::wants_pages)
// and tells the publish stage then (log_tells_ of BackgroundThread): a quarter of the ready segments.
inline constexpr uint64_t kToldRecords = MetaLog::RECORD_READY / 4 * MetaLog::SEGMENT_RECORDS;

// The time between two looks of the drain stage at the metadata log while the channel of the detect
// stage is full (push_some_and_look).  A program with 4 records an op and 400 ns an op takes about
// 2.5 segments in this time, so the ready segments last for some looks.
inline constexpr ::fixy::Quantity<::fixy::unit::Nanosecond, uint64_t> kFullChannelLook{uint64_t{1000000}};

// The position in the metadata log of the last op of a batch that has records, or none.  The drain
// stage follows the producer by it.  The count of the log itself stands on a line that the producer
// writes at each op, so a read of it at each batch would take that line from the producer.
// Complexity: O(k) for the k last ops with no record.
[[nodiscard]] inline ::fixy::Option<MetaIndex> last_records_of(TraceRing::OpColumns const& ops) noexcept {
    for (MetaIndex const& start : ops.view().column(::fixy::index<1>()).reverse())
        if (start.is_valid()) return ::fixy::some(start);
    return ::fixy::none;
}

// The wait of the drain stage after a pop.
//   ops come    kWaitOps ops, or kOpAgeLimitNanos.  A slow program then pays one
//               round of the four stages for many ops, and its records pay no
//               wake.  A burst wakes the stage at its kWaitOps-th op, so the ring
//               keeps the rest of its room for the time of that wake.  The park
//               interrupts no thread of the program.  The record of that op can
//               miss the park, and then a later record or the deadline ends it.
//               The ring keeps the ops until then, and each later record reads
//               the word, so a late end of the park loses no op
//   idle        one op, with no deadline.  A drain is idle when its last pop
//               found no op and no ask, so a program that pauses for longer
//               than the age limit pays one wake at its next op, and a program
//               that records nothing costs no processor time.  No record can
//               miss this park, so it interrupts each running thread one time
//   idle, and the process is not registered yet for the barrier of the ring
//               one op, or kOpAgeLimitNanos.  The pipeline thread registers the
//               process in the first 10 to 50 ms of its first run.  Up to then a
//               record can miss the park, and the deadline bounds its delay.  A
//               drain with no op then wakes one time in each such time
class DrainWait {
public:
    // A test that fixes the budget of the drain gets waits with no deadline, so
    // no clock ends a wait of that test.
    explicit DrainWait(bool has_deadline) noexcept : has_deadline_{has_deadline} {}

    // The entries that end a wait.
    [[nodiscard]] static TraceRing::ParkEntries entries(bool takes_one) noexcept {
        return takes_one ? TraceRing::ParkEntries::constant<1>() : TraceRing::ParkEntries::constant<kWaitOps>();
    }

    // The bound of one park.  A clock that does not read gives a park for one
    // op, so no op waits with no bound.  can_park_for_ever is false up to the
    // registration of the process for the barrier of the ring
    // (TraceRing::can_park_with_no_deadline), and each park then has a deadline.
    // With no clock there is no deadline, so the stage registers the process
    // itself and waits for it.  When the kernel refuses that registration too,
    // the park ends the process with its message.  Complexity: one read of the
    // clock.
    [[nodiscard]] TraceRing::ParkBound bound(auto const& ctx, bool is_idle, bool can_park_for_ever) const noexcept {
        if (can_park_for_ever && (is_idle || !has_deadline_))
            return {.entries = entries(is_idle), .deadline = ::fixy::none};
        return ::fixy::concurrent::BriefDeadline::after(
                   ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx),
                   ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
                   ::fixy::concurrent::BriefDeadline::Bound::constant<kOpAgeLimitNanos>())
            .match(
                [is_idle](::fixy::concurrent::BriefDeadline deadline) noexcept {
                    return TraceRing::ParkBound{.entries = entries(is_idle), .deadline = ::fixy::some(deadline)};
                },
                [&ctx](::foundation::os::Errno) noexcept {
                    static_cast<void>(::fixy::membarrier::mint_expedited_barrier(ctx).is_ok());
                    return TraceRing::ParkBound{};
                });
    }

private:
    bool has_deadline_ = true;
};

// The time of one step of a packing on the publish stage.  Between two steps the
// stage serves the jobs of the owner, so no job waits for the whole packing of a
// large region.  It also gives pages to some segments of the metadata log there
// (MetaLog::provision_beside), so a program that records in the time of a packing finds
// ready segments.
inline constexpr ::fixy::time::SpinBudget kPackingStep{1000000};

// The region whose packing the publish stage has in hand, with the point and the
// model of its work.
struct RunningPacking {
    PlanPacking packing;
    StreamPoint reset_point{};
    IterationDetector::ForwardOwner forward{};
};

// The last region that came to the publish stage and that the stage did not publish, because a
// reset made it stale, the store was full or the host refused a block of its packing.  The build
// stage can still compare iterations with it, so its memory stays here until a later region comes
// (crucible/RegionBase.h).  An iteration that is equal to it goes on from what is here: the parts
// of its build, a packing that is not finished, or its offsets.  A refused packing gives the parts
// back, so the packing of that region begins again.  The stage has a packing in hand or a dropped
// region, and never both, so it has the memory of one region at most.
using DroppedRegion = ::fixy::OneOf<BuiltRegion::Parts, PlanPacking, PlannedRegion>;

// What each stage has in hand of the contents of its channels: the message that it received,
// and the message that it made and did not push.  A stage keeps such a message only in its
// class, so the slots of the class bound the messages outside of the channels (count_slots_of
// of foundation/alloc/Demand.h).
struct DrainHand {
    ::fixy::Option<::fixy::Box<BgTraceBatch, ::fixy::HandedOn>> made{};

    // The count of the ops of the message, or zero with none.
    [[nodiscard]] size_t count_ops() const noexcept {
        return made.match([](::fixy::Box<BgTraceBatch> const& batch) noexcept { return batch->ops.size(); },
                          []() noexcept { return size_t{0}; });
    }
    // The position in the metadata log of the last op with records, or none (last_records_of).
    [[nodiscard]] ::fixy::Option<MetaIndex> last_records() const noexcept {
        return made.match([](::fixy::Box<BgTraceBatch> const& batch) noexcept { return last_records_of(batch->ops); },
                          []() noexcept { return ::fixy::Option<MetaIndex>{::fixy::none}; });
    }
};
struct DetectHand {
    ::fixy::Box<BgTraceBatch, ::fixy::WithHolder> batch;
    ::fixy::Option<::fixy::Box<BgBuildWork, ::fixy::HandedOn>> made{};
};
struct BuildHand {
    ::fixy::Box<BgBuildWork, ::fixy::HandedOn> work;
    ::fixy::Option<::fixy::Box<BgGraphPublish, ::fixy::HandedOn>> made{};
};
// The columns that the build stage makes from the rows of its work.  The chunks of the rows end
// one by one while the columns fill, so the work and the columns stand at one time.
struct GatheredHand {
    static constexpr ::fixy::ElementCount most_rows = BgBuildWork::most_rows;
    GatheredOps columns{};
};
// The publish stage can hold a second message: a receive in the check of a park, or in a turn
// with a packing in hand.  Received is the result of a receive.
template <class Received>
struct PublishHand {
    ::fixy::Option<Received> received{};
    ::fixy::Option<Received> stashed{};
};

// The most ops that the detect stage holds for a later iteration.  It drops the ops that no iteration
// can claim after each op, so the newest op stands beside the most of them for a moment
// (DetectState::drop_unclaimable_ops).
struct HeldOpLimit {
    static constexpr ::fixy::ElementCount most_rows{
        ::fixy::strict_add(size_t{IterationDetector::MAX_HELD_OPS}, size_t{1})};
};

}  // namespace

// Receives one item for a stage, or no value at the end of its stream: with the
// spin of StagePolicy when the stage has a CPU of its own, and with a park at
// once when it can share one.
template <class Input>
[[nodiscard]] auto receive_for_stage(auto const& ctx, Input& input, bool can_spin) noexcept {
    if (can_spin) return ::fixy::concurrent::item_before_the_end(input.template receive_waiting<StagePolicy>(ctx));
    return ::fixy::concurrent::item_before_the_end(input.template receive_waiting<ParkAtOnce>(ctx));
}

// Loop of the Vigil.  The foreground records each op into the trace ring,
// the four stages make the regions of the ops, and the publish stage counts
// the ops that it processed.  A flush of the foreground waits on that count.
// A job of the foreground waits for a free owner mailbox, and then for its
// done mark.  run_pipeline_ states this loop over the graph of the pipeline
// that it mints, and the door ensure_loop_live of fixy/concurrent/StageNet.h
// checks the loop at compile time (the loop).  The loop takes the ends of the
// four stages from that graph (pipeline_graph_t and StageEdges), so the
// channels between the stages are the channels that the gate of the pipeline
// reads.
//
// The publish stage serves the mailbox before each receive and after each
// park, and it goes on when the mailbox is empty.  So a job is a branch of the
// stage, and the door ensure_arms_live checks each arm and the arms together.
// In the flush arm, the stage serves no job.  In the job arm, the foreground
// records, posts a job, waits on its done mark and then flushes, and the
// stage serves the job before its receive.  A job that comes after the
// receive of the stage waits for the next serve, after the count of that
// period: the late job arm.  With that third arm, the foreground and the
// stage take one arm together in each period.  The door checks that the
// three arms agree on each channel: a process holds the same sides in each
// arm, and the ends of each channel state one capacity.  So a run that takes
// the arms in any sequence is live (the arms).
//
// Each channel of the loop states its capacity.  The ring holds
// TraceRing::CAPACITY ops.  The loop has one period with fewer ops than that, so its
// record never waits on the drain stage.  The count holds each bump, so the
// publish stage never waits on it.  The mailbox holds one job, and the done
// mark of a job is one flag.  The handles of the three channels between the
// stages state the capacities of those channels.
//
// Two stages also wait on the stage after them for rows (RowsInFlight): the detect stage
// on the build stage, for the works before a long one, and the build stage on the
// publish stage, for the regions before a long one.  The loop states each wait as a
// channel of its own, against the way of the messages.  In the loop, a stage waits after
// each message until the next stage is through with it.  The code waits less: only for
// enough rows, and the next stage gives them back before it goes on.  So a loop that is
// live with these waits is live with those of the code.  The count of the rows holds each
// give-back, so the next stage never waits on it.  A kept marker adds no wait, because
// the next batch ends the wait for it too (settle_marker).
//
// A proof of the base holds some ends at each call: RecordProof the publish
// of the head of the ring, DrainStage each pop of the drain end of the ring
// (DrainTraceRingFn), and PublishStage the bump of the count, the serve of
// the mailbox and the region callback.
//
// A flush also waits for the exit of the last forward.  One marker brings the count of
// the ops and the look at the exit (BgGraphCommit), and the flush asks the drain stage
// for it.  So the wait for the exit is the wait on the count, which the loop holds.
//
// The loop does not hold the pause of the program at a full buffer (crucible/RoomWait.h):
// the ring, the metadata log, the tail ring and the marks of the forwards each can stop the
// record until a stage gives room back.  ensure_arms_live proves nothing about these waits.
// RoomWait.h states why each of them ends: no stage waits for the program, the program also goes
// on when the pipeline is through with each op, and each pause has a limit.
// test/model/test_model_record_room.cpp searches the two sides of the wait.
//
// These cells wait on nothing, so the loop holds no end of them: the metadata
// log, whose release moves its tail with no wait, the publication slot, which
// keeps the newest region, the regions of the foreground, which the marks call of the publish stage
// reads one time and takes none of while the foreground writes them
// (crucible/HeldRegions.h), and the stop signal, which the drain stage reads
// before each poll and in the check of each park.

// The names of the processes of the loop.
struct ForegroundName {
    static constexpr ::foundation::algebra::net::NetName process_name{"foreground"};
};
struct DrainName {
    static constexpr ::foundation::algebra::net::NetName process_name{"drain"};
};
struct DetectName {
    static constexpr ::foundation::algebra::net::NetName process_name{"detect"};
};
struct BuildName {
    static constexpr ::foundation::algebra::net::NetName process_name{"build"};
};
struct PublishName {
    static constexpr ::foundation::algebra::net::NetName process_name{"publish"};
};

// The names of the cells of the loop around the stages.  run_pipeline_ binds each name to the type of
// the object that holds the contents of the cell (LoopCell of fixy/concurrent/StageNet.h).  The limits
// of the rows in flight name the two cells on which a stage waits for room (crucible/RowsInFlight.h).
struct RingCell {};
struct ProcessedCountCell {};
struct OwnerMailboxCell {};
struct JobDoneCell {};

namespace {

// Posts the open envelopes of the thread of a stage at the end of a batch, so
// the remote frees of the batch reach their owner heaps before the stage
// waits for its next item (foundation/alloc/Outbox.h).  The flush takes the
// tag of Alloc from the context of the stage.  With no open envelope, the
// call reads one word.
void post_open_envelopes(auto const& ctx) noexcept {
    ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
    static_cast<void>(flushed);
}

// Pushes the Box into the channel of the producer.  While the channel is full,
// the call waits until the next stage receives: by StagePolicy when the stage
// has a CPU of its own, and with a park at once when it can share one.  A full
// channel means that the next stage has work, and on a shared CPU a spin
// would take the time of that next stage.  The next stage ends only at the end
// of its stream, and only this producer ends that stream.  So a refused push
// means that the next stage is gone while the stream is open, and the process
// ends.
//
// A push ends a batch of the stage, so the stage first posts the open
// envelopes of its thread (post_open_envelopes).
template <class Producer, class T>
void push_item(auto const& ctx, Producer& producer, ::fixy::Box<T>&& item, bool can_spin) noexcept {
    post_open_envelopes(ctx);
    const auto end_on_refusal = [](auto pushed) noexcept {
        std::move(pushed).match([](::fixy::Unit /*pushed*/) noexcept {},
                                [](::fixy::concurrent::PushRefused<::fixy::Box<T>> /*refused*/) noexcept {
                                    ::fixy::fatal("a stage of the pipeline closed its input before the end of the "
                                                  "stream");
                                });
    };
    if (can_spin) {
        end_on_refusal(producer.template push_waiting<StagePolicy>(ctx, std::move(item)));
        return;
    }
    end_on_refusal(producer.template push_waiting<ParkAtOnce>(ctx, std::move(item)));
}

// Pushes the item of maybe as push_item does, or nothing for no item.  The
// producer is a parameter, so no body captures a linear end of a stage.
template <class Producer, class T>
void push_some(auto const& ctx, Producer& producer, ::fixy::Option<::fixy::Box<T>>&& maybe, bool can_spin) noexcept {
    CRUCIBLE_LET_ELSE(item, std::move(maybe), );
    push_item(ctx, producer, std::move(item), can_spin);
}

// Pushes the item of made as push_some does, and calls look after each kFullChannelLook of the wait
// for room.  So a stage that another stage hears from goes on to tell it while the next stage holds
// it.  The item waits in made, the hand of the stage.  A push that finds room reads no clock and
// looks at nothing.  Only the first part of the wait spins.
template <class Producer, class Item, class Look>
    requires std::is_nothrow_invocable_r_v<void, Look const&>
void push_some_and_look(auto const& ctx, Producer& producer, ::fixy::Option<Item>& made, bool can_spin,
                        Look const& look) noexcept {
    if (made.is_none()) return;
    const auto keep_refused = [&made](auto pushed) noexcept {
        std::move(pushed).match([](::fixy::Unit /*pushed*/) noexcept {},
                                [&made](::fixy::concurrent::PushRefused<Item> refused) noexcept {
                                    if (refused.reason() == ::fixy::concurrent::PushRefusal::ConsumerGone)
                                        ::fixy::fatal("a stage of the pipeline closed its input before the end of "
                                                      "the stream");
                                    made.fill(std::move(refused).take_item());
                                });
    };
    post_open_envelopes(ctx);
    keep_refused(producer.try_push(ctx, made.take().expect("the stage made an item")));
    bool spins = can_spin;
    while (made.is_some()) {
        const ::fixy::Option<::fixy::futex::Deadline> end =
            ::fixy::futex::Deadline::after(
                ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx),
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
                kFullChannelLook.raw())
                .ok();
        // A clock that does not read gives a wait with no look.
        if (end.is_none()) return push_some(ctx, producer, made.take(), can_spin);
        for (::fixy::futex::Deadline const deadline : end) {
            auto item = made.take().expect("the loop holds an item");
            if (spins)
                keep_refused(producer.template push_waiting_until<StagePolicy>(ctx, std::move(item), deadline));
            else
                keep_refused(producer.template push_waiting_until<ParkAtOnce>(ctx, std::move(item), deadline));
        }
        spins = false;
        if (made.is_some()) look();
    }
}

// Waits until is_due(parts...) holds.  Each cause of is_due notifies the word after
// its store, so the stage cannot park while a cause holds, and each later cause wakes
// it (fixy/concurrent/ParkWord.h).  A stage with a CPU of its own spins first, for
// KEPT_SPIN_BUDGET.
template <class IsDue, class... Parts>
void wait_on_word(auto const& ctx, ::fixy::concurrent::ParkWord const& word, bool can_spin, IsDue const& is_due,
                  Parts&... parts) noexcept {
    StageIdle idle{can_spin, KEPT_SPIN_BUDGET};
    while (!is_due(parts...)) {
        if (idle.spins(ctx)) continue;
        static_cast<void>(word.park_unless(ctx, is_due, parts...));
    }
}

// The rest of a stage after the host refused it the memory to go on.  It ends when is_due(parts...)
// holds, whose causes notify the word as those of wait_on_word do, or after kRefusalRest, and the
// stage then asks the host again.  The stage does not spin, because the memory of the host comes
// from no stage.  A clock that does not read gives a rest up to the next cause.
template <class IsDue, class... Parts>
void rest_after_refusal(auto const& ctx, ::fixy::concurrent::ParkWord const& word, IsDue const& is_due,
                        Parts&... parts) noexcept {
    const ::fixy::Option<::fixy::futex::Deadline> end =
        ::fixy::futex::Deadline::after(
            ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx),
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
            kRefusalRest.raw())
            .ok();
    for (::fixy::futex::Deadline const deadline : end) {
        static_cast<void>(word.park_unless_until(ctx, deadline, is_due, parts...));
        return;
    }
    static_cast<void>(word.park_unless(ctx, is_due, parts...));
}

// The messages that the build stage can have in front of a marker that goes.  A stage that waits
// for the last of them sleeps one time more for each short work, when the stages share their CPUs.
// The markers take at most so many places of the channel, and the works have the others.
inline constexpr size_t kMostMessagesAhead = 3;

// True when a marker of the detect stage can go to the build stage.  Only the detect stage pushes,
// so the answer holds until its next push.
[[nodiscard]] bool can_marker_go(auto const& output, ::foundation::effects::cap::Nondet nondet) noexcept {
    return output.items_left(nondet) <= kMostMessagesAhead;
}

// Waits with a kept marker before the detect stage receives (BgGraphCommit).  The marker
// goes out when the build stage has at most kMostMessagesAhead messages left.  While that
// stage has more, the wait also ends at the next batch or at the end of the batches, and the
// marker stays for the batch to join.  With no kept marker the call waits for nothing, so
// an idle stage waits on its channel alone.
//
// send_marker tells whether the marker went.  When the host refuses its message, the marker
// stays, and the stage rests up to the next batch or up to the next try (rest_after_refusal).
//
// Batches is the consumer end that the input of the stage holds.  The check of a park gets
// that end and not the input, which also names the owner (ParkPart of
// fixy/concurrent/ParkWord.h).
template <class Batches, class Output, class SendMarker>
void settle_marker(auto const& ctx, ::fixy::concurrent::ParkWord const& word, Batches const& batches, Output& output,
                   KeptMarker& kept, SendMarker const& send_marker, bool can_spin) noexcept {
    const ::foundation::effects::cap::Nondet nondet =
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx);
    const auto has_batch = [nondet](Batches const& end) noexcept { return end.has_item_or_end(nondet); };
    const auto is_due = [nondet](Batches const& end, Output const& works) noexcept {
        return can_marker_go(works, nondet) || end.has_item_or_end(nondet);
    };
    while (!kept.is_none()) {
        wait_on_word(ctx, word, can_spin, is_due, batches, std::as_const(output));
        if (!can_marker_go(output, nondet) || send_marker(output, kept)) return;
        rest_after_refusal(ctx, word, has_batch, batches);
        if (has_batch(batches)) return;
    }
}

// Waits on the word of the stage until the messages in flight leave room for one of rows rows
// (RowsInFlight::wait_for_room).
template <class Rows, class Stage>
void wait_for_room(auto const& ctx, ::fixy::concurrent::ParkWord const& word, Rows const& in_flight, Stage const& stage,
                   uint64_t rows, bool can_spin) noexcept {
    in_flight.wait_for_room(ctx, stage, rows, [&](auto const& has_room, Rows const& counted) noexcept {
        wait_on_word(ctx, word, can_spin, has_room, counted);
    });
}

// The marker that a message to the build stage carries, for the publish stage: its count.
[[nodiscard]] BgGraphCommit commit_of(BgBuildWork const& work) noexcept {
    return BgGraphCommit{.looked_marks = work.looked_marks, .commit_count = work.commit_count};
}

// What a message to the publish stage carries beside its payload (BgGraphPublish).
struct MessageFacts {
    StreamPoint reset_point{};
    IterationDetector::ForwardOwner forward{};
    uint32_t rows = 0;
};

// A message for the publish stage, in the block of the work that the build stage
// received, which ends here with its ops.  The two messages have one size and one
// alignment, so the Hole of the first one is the storage of the second one.  So the
// build stage takes no block for the message and frees none, no host can refuse it,
// and the block goes back one time, from the publish stage to the heap of the detect
// stage.
template <class Payload>
[[nodiscard]] ::fixy::Box<BgGraphPublish> make_in_block_of(::fixy::Box<BgBuildWork>&& received, Payload payload,
                                                           MessageFacts const& facts) noexcept {
    static_assert(sizeof(BgBuildWork) == sizeof(BgGraphPublish) && alignof(BgBuildWork) == alignof(BgGraphPublish),
                  "a message goes on in the block of the work that it comes from, so the messages of the two "
                  "channels have one size and one alignment");
    // The parts of the message build it in its place, so no message moves.
    return ::fixy::mint_box<BgGraphPublish>(::fixy::mint_hole(std::move(received)), std::move(payload),
                                            facts.reset_point, facts.forward, facts.rows);
}

// The commit marker of a work for the publish stage, in the block of that work.  The
// count and the reset point go on unchanged, and the floors go to the publish stage by
// themselves (crucible/CopiedFloors.h).
[[nodiscard]] ::fixy::Box<BgGraphPublish> forward_marker(::fixy::Box<BgBuildWork>&& received) noexcept {
    BgGraphCommit const commit = commit_of(*received);
    MessageFacts const facts{.reset_point = received->reset_point};
    return make_in_block_of(std::move(received), commit, facts);
}

// The commit marker of the batches in front of a work, in a block of its own, because
// the build stage still reads the work, or the error of the heap.
[[nodiscard]] ::fixy::Result<::fixy::Box<BgGraphPublish>, ::fixy::AllocError>
try_marker_in_front(::foundation::effects::Alloc alloc, BgGraphCommit commit, StreamPoint reset_point) noexcept {
    return ::fixy::try_mint_box_built<BgGraphPublish>(alloc, [commit, reset_point]() noexcept {
        return BgGraphPublish{.payload = commit, .reset_point = reset_point};
    });
}

// The step of the loop of a stage after one receive: the next receive, the
// next step of a packing that the publish stage has in hand, a park of a
// stage that found no item, or the end of the stream, after which the stage
// closes its ends.
enum class StageStep : uint8_t {
    Next,
    Pack,
    Park,
    End,
};

// The parked consumer handle of a stage, together with the thread the stage
// serves.  Only run_pipeline_ builds one, from a handle and the thread object.
// Each door gives the handle the context of the caller, which is the context
// of the stage, so the input holds no context.  The input owes the consume of
// its handle, and the stage closes it.
template <class Consumer>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] StageInput {
    Consumer inner_;
    ::fixy::Ref<BackgroundThread> owner_;

    [[nodiscard]] StageInput(Consumer&& inner, BackgroundThread& owner) noexcept
        : inner_{std::move(inner)}, owner_{::fixy::erase_brand(::fixy::to(owner))} {}
    friend struct ::crucible::BackgroundThread;

public:
    static constexpr std::size_t per_call_working_set = Consumer::per_call_working_set;
    // The pipeline joins this input to the output before it only when the two
    // name one channel and bind one channel instance, so the input names and
    // reports the channel of the consumer end that it holds.
    using channel_type = typename Consumer::channel_type;
    // The count of the messages that the channel holds: the channel_capacity
    // of the consumer end that the input holds, which the producer end of the
    // channel states too.
    static constexpr std::size_t channel_capacity = Consumer::channel_capacity;

    [[nodiscard]] ::foundation::ChannelIdentity<channel_type> channel_identity() const noexcept {
        return inner_.channel_identity();
    }

    [[nodiscard]] StageInput(StageInput&&) noexcept = default;
    StageInput(const StageInput&) = delete("a stage input owns the linear consumer end of its channel");
    StageInput& operator=(const StageInput&) = delete("a stage input owns the linear consumer end of its channel");
    StageInput& operator=(StageInput&&) = delete("a stage input binds to one channel for life");

    // The oldest item, or no value while the channel is empty.
    template <class Ctx>
    [[nodiscard]] auto try_pop(Ctx const& ctx) noexcept {
        return inner_.try_pop(ctx);
    }

    // The oldest item, RingEmpty, or StreamEnded after the last item of a
    // stream that the stage before this one ended.
    template <class Ctx>
    [[nodiscard]] auto try_receive(Ctx const& ctx) noexcept {
        return inner_.try_receive(ctx);
    }

    // The oldest item, or StreamEnded after the last item of the stream.
    // While the channel is empty and open, the call waits by Policy.
    template <::fixy::concurrent::WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto receive_waiting(Ctx const& ctx) noexcept {
        return inner_.template receive_waiting<Policy>(ctx);
    }

    // Waits by Policy until the channel holds an item or its end, or until the
    // deadline.  The call takes no item.
    template <::fixy::concurrent::WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto wait_for_item_until(Ctx const& ctx, ::fixy::futex::Deadline const& deadline) noexcept {
        return inner_.template wait_for_item_until<Policy>(ctx, deadline);
    }

    // Ends the consumer handle.
    template <class Ctx>
    void close(Ctx const& ctx) && noexcept {
        std::move(inner_).close(ctx);
    }

    [[nodiscard]] BackgroundThread& owner() const noexcept { return *owner_; }
};

}  // namespace

}  // namespace detail::bg_pipeline

struct BackgroundThread::Pipeline {
    // Each channel is parked, so it owns the counts of its waits (the idle
    // wait of a stage).
    using StartChannel = ::fixy::concurrent::ParkedChannel<
        ::fixy::concurrent::channel_t<BgPipelineStart, 1, decltype(detail::bg_pipeline::start_root())>>;
    // A Box owns each message of the three channels after the start, and the
    // channel moves the Box from one stage to the next (the owners of
    // fixy/concurrent/PermissionedBoxChannel.h).
    using TraceBatchChannel = ::fixy::concurrent::ParkedChannel<
        ::fixy::concurrent::box_channel_t<BgTraceBatch, 64, decltype(detail::bg_pipeline::trace_batch_root())>>;
    using BuildWorkChannel = ::fixy::concurrent::ParkedChannel<
        ::fixy::concurrent::box_channel_t<BgBuildWork, 64, decltype(detail::bg_pipeline::build_work_root())>>;
    using GraphPublishChannel = ::fixy::concurrent::ParkedChannel<
        ::fixy::concurrent::box_channel_t<BgGraphPublish, 64, decltype(detail::bg_pipeline::graph_publish_root())>>;

    // The sink takes the end mark of the pipeline by value, and it takes
    // each mark at its first push.  The sink holds no message, because the
    // push itself takes the mark.  So it states no channel_capacity, and the
    // marked system of a stage graph reads its channel as a rendezvous (the
    // marked system of fixy/concurrent/StageNet.h).
    struct BgSinkProducerHandle {
        [[nodiscard]] bool try_push(BgPipelineDone const& /*done*/) noexcept { return true; }
    };

private:
    friend struct BackgroundThread;

    // The four stages of the pipeline, in the order of its channels.  Each
    // stage takes the input over the consumer handle of its channel, the
    // producer handle of the next channel and the context of the stage.  The
    // handles carry the scope brands of the frames of run_pipeline_, so each
    // stage is a template over the types of its two ends, and only
    // run_pipeline_ names them.  Each stage closes its output and then its
    // input at its end.  Each stage is private, so only run_pipeline_ starts
    // one.
    //
    // The drain stage pops batches from the trace ring until a signal on
    // stop_requested, then pushes the last batch and closes its channel.
    // Each later stage ends at the end of its input stream, and it closes
    // its own channel then.
    template <class Input, class Output>
    static void DrainTraceRingFn(Input&& in, Output&& out, PipelineStageCtx<::crucible::DrainStage> const& ctx);

    // The detect stage feeds each entry to the iteration detector, cuts a
    // work item at each boundary, and pushes a commit marker after its
    // batches, one marker for some batches while the build stage has some messages
    // left (BgGraphCommit).  It applies each divergence reset at the point of the
    // divergence in the op stream.
    template <class Input, class Output>
    static void DetectIterationFn(Input&& in, Output&& out, PipelineStageCtx<::crucible::DetectStage> const& ctx);

    // The build stage builds a trace graph from each work item and
    // forwards commit markers unchanged.  It sends the marker that a work item
    // carries before it builds that item.  A work item that met the overflow
    // of the metadata log sends no region.
    template <class Input, class Output>
    static void BuildTraceFn(Input&& in, Output&& out, PipelineStageCtx<::crucible::BuildStage> const& ctx);

    // The publish stage packs and publishes each region whose reset point is
    // the requested point, and discards each stale one.  At each turn of its loop
    // it releases the metadata log to the floors of the build stage
    // (crucible/CopiedFloors.h).  At each commit marker it adds the ops of the
    // marker to total_processed.  It is the one writer of the tail of the
    // metadata log.
    //
    // The channel is SPSC FIFO, so a commit marker comes after every region of
    // its batch and of the batches before it.  The ops of a marker that comes
    // while a region packs count after the publish of that region
    // (crucible/CommitMarkers.h).  A completed flush therefore implies every
    // region is published.
    //
    // This stage owns the state the region callback writes.  It builds a
    // publish-stage proof for each call.  It serves the owner mailbox before
    // every message and between two steps of a packing, and it closes the
    // mailbox on its way out.  So a job posted to it never runs beside a
    // publication, but a region can be in hand, cut and not published.
    template <class Input>
    static void MakeRegionFn(Input&& in, BgSinkProducerHandle&& out, MakeRegionCtx const& ctx);
};

// The rows of the messages are constants, so a type of a message that loses its bound stops the build
// here.
::fixy::FixedArray<BackgroundThread::PartRow, 13>
BackgroundThread::list_bounded_parts(::fixy::ByteCount log_budget, PipelineLimits const& limits) noexcept {
    using ::foundation::alloc::bound_part;
    using ::foundation::alloc::PartBound;
    using detail::bg_pipeline::BuildHand;
    using detail::bg_pipeline::DetectHand;
    using detail::bg_pipeline::DrainHand;
    using detail::bg_pipeline::GatheredHand;
    using detail::bg_pipeline::PublishHand;
    static constexpr PartBound ring = bound_part<TraceRing>();
    static constexpr PartBound batches = bound_part<Pipeline::TraceBatchChannel, DrainHand, DetectHand>();
    // The detect stage waits for the room of the rows of a work before its cut, and only that stage
    // takes room.  The build stage gives the rows back after the chunks of the work ended.  So the
    // limit holds for the rows of all works together, also with one in hand.
    static constexpr PartBound works =
        bound_part<Pipeline::BuildWorkChannel, DetectHand, BuildHand,
                   ::foundation::alloc::SharedLimit<decltype(BackgroundThread::rows_in_flight_)>>();
    // Each channel holds 64 messages, and the stage on each side of it has one more in hand.
    static_assert(
        batches.contents.raw() == 66 && works.contents.raw() == 66,
        "a stage has another count of messages in hand, or a channel has another count of places, so the most "
        "memory of the pipeline changes with this edit");
    // The build stage builds one work at a time.
    static constexpr PartBound gathered{.contents = ::fixy::ElementCount{size_t{1}},
                                        .memory = ::foundation::alloc::most_memory_of<GatheredHand>()};
    // The build stage waits for the room of a region before it builds the region, and the publish
    // stage gives the rows back when it opens the message.  So the count holds the rows of each
    // region in the channel and in a hand.  The publish stage can have two messages in hand
    // (PublishHand).
    using Published = ::fixy::Box<BgGraphPublish>;
    static constexpr PartBound regions =
        bound_part<Pipeline::GraphPublishChannel, BuildHand, PublishHand<::fixy::concurrent::Received<Published>>,
                   ::foundation::alloc::SharedLimit<decltype(BackgroundThread::region_rows_)>>();
    static_assert(regions.contents.raw() == 64 + 1 + 2,
                  "a stage has another count of regions in hand, or the channel has another count of places, so the "
                  "most memory of the pipeline changes with this edit");
    // The publish stage opens the next region only after the publish of the one before it.
    ::fixy::ElementCount const one{size_t{1}};
    ::foundation::alloc::MemoryBound const of_region{
        .heap = BuiltRegion::most_arena_bytes(RegionRowLimit::most_rows_of_one(log_budget), one)};
    PartBound const packed{.contents = one, .memory = of_region};
    static constexpr PartBound held =
        bound_part<::foundation::alloc::PartWithin<PendingOps, detail::bg_pipeline::HeldOpLimit>>();
    static constexpr PartBound history = bound_part<IterationHistory>();
    static constexpr PartBound windows = bound_part<IterationWindowTable>();
    PartBound const log{.contents = MetaLog::place_facts_of(log_budget).places,
                        .memory = MetaLog::most_memory_of_budget(log_budget)};
    // A stored region owns its arena, and each other member of it is a link or a number.
    ::fixy::ElementCount const regions_kept = RegionStore::place_facts_of(limits.region_store).places;
    PartBound const stored{
        .contents = regions_kept,
        .memory = ::foundation::alloc::MemoryBound{.heap = RegionStore::most_block_bytes(limits.region_store)}
                + of_region.times(regions_kept)};
    // The map of a build doubles when half of its slots hold a storage, and the records of the log bound
    // the storages (MAX_PTR_MAP_CAP).  The old half stands beside the new map while its entries move.
    size_t const map_slots =
        ::fixy::max(::fixy::strict_mul(size_t{MetaLog::capacity_of(log_budget)}, size_t{2}), size_t{MIN_PTR_MAP_CAP});
    const auto map_bytes = [](size_t slots) noexcept {
        return ::foundation::alloc::block_bytes(::fixy::ByteCount{::fixy::strict_mul(slots, sizeof(PtrSlot))}).raw();
    };
    PartBound const storages{
        .contents = ::fixy::ElementCount{map_slots},
        .memory = {.heap = ::fixy::ByteCount{::fixy::strict_add(map_bytes(map_slots), map_bytes(map_slots / 2))}}};
    return ::fixy::FixedArray<PartRow, 13>{PartRow{.part = MessagePart::trace_ring, .bound = ring},
                                           PartRow{.part = MessagePart::trace_batches, .bound = batches},
                                           PartRow{.part = MessagePart::build_works, .bound = works},
                                           PartRow{.part = MessagePart::gathered_ops, .bound = gathered},
                                           PartRow{.part = MessagePart::built_regions, .bound = regions},
                                           PartRow{.part = MessagePart::packed_region, .bound = packed},
                                           PartRow{.part = MessagePart::held_ops, .bound = held},
                                           PartRow{.part = MessagePart::op_history, .bound = history},
                                           PartRow{.part = MessagePart::window_table, .bound = windows},
                                           PartRow{.part = MessagePart::metadata_log, .bound = log},
                                           PartRow{.part = MessagePart::stored_regions, .bound = stored},
                                           PartRow{.part = MessagePart::build_scratch, .bound = bound_build_scratch_()},
                                           PartRow{.part = MessagePart::storage_map, .bound = storages}};
}

namespace {

// The callback of a BackgroundThread that its holder gives no callback.
void ignore_region(MakeRegionCtx const& /*ctx*/, BackgroundThread::PublishStage const& /*stage*/,
                   BackgroundThread::PublishedRegion const& /*region*/) noexcept {}

// The marks of a BackgroundThread that its holder gives no marks call: the
// holder has no foreground and holds no region.
[[nodiscard]] BackgroundThread::RegionMarks read_no_marks(BackgroundThread::PublishStage const& /*stage*/) noexcept {
    return BackgroundThread::RegionMarks{};
}

// The calls of the two functions.  A function has no object, so neither call
// can dangle.
constexpr BackgroundThread::RegionReadyCall kIgnoreRegions = BackgroundThread::RegionReadyCall::of<&ignore_region>();
constexpr BackgroundThread::RegionMarksCall kNoRegionMarks = BackgroundThread::RegionMarksCall::of<&read_no_marks>();

}  // namespace

// The region store holds one free slot for each region of the limits, and the
// list of the keys of a sweep has room for each of them.  No consumer of the
// ring runs at the construction, so the tail of the ring holds still for the
// read of ring_base_.
BackgroundThread::BackgroundThread(BackgroundThreadKey const& /*key*/, ::foundation::effects::Alloc allocation,
                                   TraceRingSide& ring_side, MetaLogSide& meta_log_side, Setup const& setup,
                                   TraceScratch::Backing&& scratch, ::fixy::TakeNote& note)
    : ring_{::fixy::erase_brand(::fixy::to(ring_side))},
      meta_log_{::fixy::erase_brand(::fixy::to(meta_log_side))},
      ring_base_{ring_side.with_owner([](TraceRing const& ring) noexcept { return ring.total_consumed(); })},
      region_ready_{::fixy::Option<::fixy::Ref<RegionReadyCall const>>{setup.on_region_ready}.value_or(
          ::fixy::erase_brand(::fixy::to(kIgnoreRegions)))},
      region_marks_{::fixy::Option<::fixy::Ref<RegionMarksCall const>>{setup.region_marks}.value_or(
          ::fixy::erase_brand(::fixy::to(kNoRegionMarks)))},
      scratch_retained_limit_{setup.limits.scratch_retained},
      region_store_{::foundation::core::mint_member_slot_map<RegionMemory, RegionStoreSlots, RegionStoreMember>(
          allocation, setup.limits.region_store, note)},
      swept_keys_{::fixy::mint_heap_array(
          allocation, ::fixy::HeapCount<::fixy::Option<RegionKey>>::of_width(setup.limits.region_store.raw()),
          ::fixy::Option<RegionKey>{}, note)},
      uncompiled_regions_{allocation, setup.limits.uncompiled_queue, note},
      drain_rest_park_{
          ring_side.with_owner([](TraceRing const& ring) noexcept { return ring.park_seed().with_fenced_sides(); })},
      publish_park_{
          ring_side.with_owner([](TraceRing const& ring) noexcept { return ring.park_seed().with_fenced_sides(); })},
      detect_park_{
          ring_side.with_owner([](TraceRing const& ring) noexcept { return ring.park_seed().with_fenced_sides(); })},
      build_park_{
          ring_side.with_owner([](TraceRing const& ring) noexcept { return ring.park_seed().with_fenced_sides(); })},
      build_{std::move(scratch)} {
    // No pipeline runs at the construction, so the constructor owns the state
    // of the build stage.
    build_state_(BuildStage{}).scratch.arena.set_retained_limit(scratch_retained_limit_);
}

::fixy::Option<ScalarTail> BackgroundThread::DetectState::take_tail_at(DetectStage const& /*stage*/,
                                                                       MetaLogConsumerView log,
                                                                       uint64_t position) noexcept {
    const ScalarTail tail = log->copy_tail(tail_cursor);
    const uint64_t paired = ::fixy::bit_cast<uint64_t>(tail.trace_position());
    CRUCIBLE_FATAL_INVARIANT(paired >= position);
    if (paired != position) return ::fixy::none;
    tail_cursor = TailRecord{::fixy::bit_cast<uint64_t>(tail_cursor) + 1};
    return ::fixy::some(tail);
}

// The loop of the detect stage runs the next three for each op, and it holds their bodies in line.
CRUCIBLE_INLINE HeldRecords BackgroundThread::DetectState::take_records(DetectStage const& /*stage*/,
                                                                        TraceRing::Entry const& entry,
                                                                        MetaIndex meta_start) noexcept {
    if (!meta_start.is_valid()) return HeldRecords::unnamed_at(meta_cursor);
    CRUCIBLE_FATAL_INVARIANT(is_at_or_after(meta_start, meta_cursor));
    // Two counts of 16 bits sum to less than the capacity of the log, so the
    // check of the refinement folds away.
    meta_cursor = advance_meta_index(
        meta_start, ::fixy::mint_refined<ValidMetaAppendCount::predicate_type{}, ValidMetaAppendCount::value_type>(
                        uint32_t{entry.num_inputs} + uint32_t{entry.num_outputs}));
    return HeldRecords::named_at(meta_start);
}

CRUCIBLE_INLINE ::fixy::Option<ScalarTail> BackgroundThread::DetectState::take_tail(DetectStage const& stage,
                                                                                    MetaLogConsumerView log) noexcept {
    const uint64_t position = ::fixy::bit_cast<uint64_t>(trace_cursor);
    trace_cursor = TracePosition{position + 1};
    if (tail_cursor == log->tails_produced()) [[likely]]
        return ::fixy::none;
    return take_tail_at(stage, log, position);
}

CRUCIBLE_INLINE ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
BackgroundThread::DetectState::try_hold_op(DetectStage const& stage, ::foundation::effects::Alloc alloc,
                                           MetaLogConsumerView log, TraceRing::Entry const& entry, MetaIndex meta_start,
                                           ScopeHash scope_hash, CallsiteHash callsite_hash, OpDepth depth) noexcept {
    const HeldRecords records = take_records(stage, entry, meta_start);
    const ::fixy::Option<ScalarTail> taken = take_tail(stage, log);
    return taken.match(
        [&ops = pending_ops, alloc, &entry, records, scope_hash, callsite_hash,
         depth](ScalarTail const& tail) noexcept {
            return ops.try_push_tailed(alloc, entry, records, scope_hash, callsite_hash, depth, tail);
        },
        [&ops = pending_ops, alloc, &entry, records, scope_hash, callsite_hash, depth]() noexcept {
            return ops.try_push(alloc, entry, records, scope_hash, callsite_hash, depth);
        });
}

CRUCIBLE_COLD void BackgroundThread::DetectState::lose_held_ops(DetectStage const& /*stage*/) noexcept {
    detector.note_gap();
    pending_ops.clear();
    ++refused_blocks;
}

void BackgroundThread::DetectState::drop_unclaimable_ops(DetectStage const& stage, MetaLogConsumerView log) noexcept {
    const uint64_t first_held = ::fixy::strict_sub(detector.pos_, pending_ops.size());
    const uint64_t oldest_claimable = detector.oldest_claimable();
    if (oldest_claimable > first_held) pending_ops.drop_oldest(oldest_claimable - first_held);
    if (held_records(stage) > most_held_records(log)) [[unlikely]]
        drop_ops_past_the_log(stage, most_held_records(log));
}

void BackgroundThread::DetectState::drop_ops_past_the_log(DetectStage const& stage, uint64_t most_records) noexcept {
    while (held_records(stage) > most_records) {
        const uint64_t held = pending_ops.size();
        const uint64_t first_held = ::fixy::strict_sub(detector.pos_, held);
        past_the_log = {.first = first_held, .last = detector.pos_};
        pending_ops.drop_oldest(detector.oldest_mark_after(first_held)
                                    .match([first_held](uint64_t mark) noexcept { return mark - first_held; },
                                           [held]() noexcept { return held - held / 2; }));
    }
}

bool BackgroundThread::DetectState::is_iteration_past_the_log(DetectStage const& /*stage*/,
                                                              uint32_t ops_past) const noexcept {
    const uint64_t end = ::fixy::strict_sub(detector.pos_, uint64_t{ops_past});
    const uint64_t begin = ::fixy::strict_sub(end, uint64_t{detector.last_completed_len});
    return past_the_log.last != 0 && begin <= past_the_log.first && past_the_log.last <= end;
}

void BackgroundThread::DetectState::give_up_cut(DetectStage const& /*stage*/, uint32_t ops_past) noexcept {
    pending_ops.drop_oldest(::fixy::saturating_sub(pending_ops.size(), uint64_t{ops_past}));
}

uint32_t BackgroundThread::DetectState::count_rows_of_cut(DetectStage const& /*stage*/,
                                                          uint32_t ops_past) const noexcept {
    const uint32_t before_the_cut = ::fixy::saturating_sub(static_cast<uint32_t>(pending_ops.size()), ops_past);
    return ::fixy::min(before_the_cut, uint32_t{detector.last_completed_len});
}

void BackgroundThread::DetectState::skip_op(DetectStage const& stage, MetaLogConsumerView log,
                                            TraceRing::Entry const& entry, MetaIndex meta_start) noexcept {
    static_cast<void>(take_records(stage, entry, meta_start));
    static_cast<void>(take_tail(stage, log));
    drop_unclaimable_ops(stage, log);
}

// The detect stage reads the request before the op at its point, because the
// producer requests before it puts that op into the ring (request_restart and
// request_mark).  So an unapplied point is never behind the count of ops read.
// A newer request replaces an older one that the detect stage did not reach,
// and a restart at the newer point also clears the ops between the two
// points.  A mark keeps the held ops: they belong to the same stream, and
// only the regions cut before the mark are stale.  After a gap no iteration
// holds an op before it, so the stage drops those ops as the ones before a
// refused op (drop_unclaimable_ops).  Each applied reset reads
// the numerics of the newest request (request_numerics), so each work cut
// after it carries them.  Each applied restart reads the op of the newest
// restart request after it reads the point, so it reads the op of that point
// or of a newer request (request_restart).
void BackgroundThread::ResetCells::apply_due(DetectStage const& stage, DetectState& detect) noexcept {
    auto const proof = stage.prove_sole_writer<AppliedWriter>();
    const StreamPoint requested = requested_.get();
    const StreamPoint applied = applied_.peek_relaxed(proof);
    if (requested == applied) return;
    CRUCIBLE_FATAL_INVARIANT(requested.ops_before() >= detect.stream_ops);
    if (requested.ops_before() != detect.stream_ops) return;
    switch (requested.kind()) {
        case StreamReset::mark:
            break;
        case StreamReset::gap:
            detect.detector.note_gap();
            break;
        case StreamReset::restart:
            detect.detector.restart_after_divergence(divergent_op_.load_acquire());
            detect.pending_ops.clear();
            break;
        default:
            ::fixy::unreachable();
    }
    // The cell holds the hash of a FoldableNumericsHash (numerics_), so the
    // checked mint holds.  It runs one time for each applied reset.
    detect.stream_numerics = ::fixy::mint_refined<foldable_hash>(numerics_.load_acquire());
    applied_.advance_sole_writer_by_proof_from(proof, applied, requested);
}

namespace {

// Where the lines of a segment go that the calling thread, the publish stage, makes ready for the
// producer (SegmentLines).  The build stage read them in the L3 group of this one: the thread door puts
// the stages of a pipeline into one group (fixy/concurrent/ThreadPlaces.h).  Linux can move each
// thread, so the stage asks again for each segment.  A wrong answer costs time, and it changes no record.
[[nodiscard]] SegmentLines lines_for_producer(MetaLog::Consumer const& log) noexcept {
    bool const is_far = MetaLog::producer_cpu(log).is_some_and(
        [](auto cpu) noexcept { return ::fixy::concurrent::is_in_other_l3_group(cpu); });
    return is_far ? SegmentLines::in_memory : SegmentLines::in_caches;
}

}  // namespace

// The floor is the position of a held op or the cursor of the detect stage,
// and the detect stage read each record before the cursor after the producer
// published it.  So a floor past the head means that the positions disagree
// with the log, and release_to ends the process for it, because a tail past
// the head would give the producer slots that it did not write.
MetaIndex BackgroundThread::release_meta_log_part(PublishStage const& stage, MetaIndex meta_floor) {
    return meta_log_->with_end(stage, [meta_floor](MetaLog::Consumer& log) noexcept {
        MetaIndex const segment_end = MetaLog::next_segment_end(log);
        bool const ends_segment = is_at_or_after(meta_floor, segment_end);
        MetaIndex const end = ends_segment ? segment_end : meta_floor;
        MetaLog::release_to(log, end, ends_segment ? lines_for_producer(log) : SegmentLines::in_caches);
        return end;
    });
}

detail::LogWork BackgroundThread::step_meta_log(PublishStage const& stage, detail::LogWork work, ProvisionerLoad load) {
    using detail::LogWork;
    if (work == LogWork::none) return work;
    bool const has_more = meta_log_->with_end(stage, [work, load](MetaLog::Consumer& log) noexcept {
        if (work == LogWork::give_back) return MetaLog::give_back_step(log);
        return load == ProvisionerLoad::busy ? MetaLog::provision_beside(log, lines_for_producer(log))
                                             : MetaLog::provision_step(log, load, lines_for_producer(log));
    });
    // A step of a busy stage stops at a smaller count, so it does not tell that the fill has its end.
    return has_more || load == ProvisionerLoad::busy ? work : LogWork::none;
}

void BackgroundThread::release_tails(PublishStage const& stage, TailRecord tail_floor) {
    meta_log_->with_end(stage, [tail_floor](MetaLog::Consumer& log) noexcept {
        MetaLog::release_tails_to(log, tail_floor, lines_for_producer(log));
    });
}

// The last publish into the full store swept it with the marks of that time,
// and the foreground can have written its holders after it, which lets
// regions go.
bool BackgroundThread::has_room_after_sweep_(PublishStage const& stage) {
    if (is_store_full_(stage)) [[unlikely]] {
        sweep_regions_(stage, (*region_marks_)(PublishStage{}));
    }
    return !is_store_full_(stage);
}

void BackgroundThread::append_swept_key_(RegionKey key) noexcept {
    swept_keys_.set(swept_count_, ::fixy::some(key));
    ++swept_count_;
}

void BackgroundThread::list_for_sweep_(PublishStage const& stage, RegionKey key) noexcept {
    bool const is_listed_now = region_store_.with(stage, [key](RegionStore& store) noexcept {
        return store.get(key).match(
            [](auto memory) noexcept {
                if (memory->listing == SweepListing::listed) return false;
                memory->listing = SweepListing::listed;
                return true;
            },
            [] noexcept { return false; });
    });
    if (is_listed_now) append_swept_key_(key);
}

// The sweep releases a region when no holder names it.  The last published
// region and the region in the slot stay.  With a foreground, each other
// region also waits for a write of the foreground holders after the sweep
// that found the region out of the view of the foreground.  That write names
// each region that the foreground can still read, so the foreground reads no
// region that the write does not name.  With no foreground, the sweep
// releases a region with no holder at once.  While the foreground writes its
// holders, the sweep marks no region left and releases none (RegionMarks).
//
// Keys of a sweep.  The sweep runs after each publish, and it reads the
// regions of the keys of swept_keys_ only.  The list holds the key of each
// region that a sweep can change:
//   - each region that a sweep did not mark left: the last published region,
//     the base of the build stage, the handed region, and a region that the
//     owner kept (keep_region)
//   - each region that left the uncompiled queue.
// Each other region is out of the view of the foreground and has its mark, and
// the queue holds it.  No sweep changes it before it leaves the queue, and the
// push that takes it out gives its key.  A publish and keep_region list the
// keys of their regions, and a sweep lists the key of a handed region that left
// the view before.  A key leaves the list when the sweep settles its region in
// the queue or releases it.  The list decides only which regions the sweep
// reads, and the rule above decides each release.
//
// With no foreground, a region in the queue needs no mark.  If the marks of the
// owner name a foreground at a later time, the mark of such a region comes when
// it leaves the queue, which is later than a walk of each slot gives it, and
// never earlier.
//
// The sweep reads the keys in the order of their appends, and it keeps the
// keys of the regions that the next sweep reads in the same order, at the
// front of the list.  The order depends only on the order of the calls.  Only
// the sweep removes a region from the store, and it takes the key of the
// region out of the list in the same step.  So each listed key names a region
// of the store.
//
// Complexity: O(W * M) for W listed keys and M marks.  W is at most the count
// of regions that left the queue, plus the last published region, the one
// before it, the handed region and the kept regions.  The sweep allocates
// nothing: the constructor allocated the list for each slot of the store.
// This is on the publish stage, never on the hot path.
void BackgroundThread::sweep_regions_(PublishStage const& stage, RegionMarks const& marks) noexcept {
    // The arm writes this owner, so the match reads a copy of the key: the
    // owner holds sums of the type of the key.
    ::fixy::Option<RegionKey>{marks.handed}.match(
        [this, &stage](RegionKey handed) noexcept {
            const bool is_last_published =
                last_published_.is_some_and([handed](RegionKey last) noexcept { return last == handed; });
            if (!is_last_published) [[unlikely]]
                list_for_sweep_(stage, handed);
        },
        [] noexcept {});
    uint32_t kept = 0;
    for (uint32_t position = 0; position != swept_count_; ++position) {
        const RegionKey key = swept_keys_.exchange(position, ::fixy::Option<RegionKey>{})
                                  .expect("each entry below the count of the list holds a key");
        if (sweep_key_(stage, marks, key)) {
            swept_keys_.set(kept, ::fixy::some(key));
            ++kept;
        }
    }
    swept_count_ = kept;
}

bool BackgroundThread::sweep_key_(PublishStage const& stage, RegionMarks const& marks, RegionKey key) noexcept {
    // The base region, for the time of this call.  The body names the two other
    // parts of the thread that it reads, each as const, and not the thread.  The
    // thread holds the store, so a body that reaches it could open the store a
    // second time (the door of fixy/handle/ProofCell.h).
    const ::fixy::Option<RegionKey> base = base_region_;
    return region_store_.with(stage, [&last_published = std::as_const(last_published_), &base,
                                      &uncompiled = std::as_const(uncompiled_regions_), &stage, &marks,
                                      key](RegionStore& store) noexcept {
        auto memory = store.get(key).expect("each listed key names a region of the store");
        const bool is_queued = uncompiled.holds(stage, memory->queued);
        switch (find_sweep_step_(stage, marks, key, *memory, last_published, base, uncompiled)) {
            case SweepStep::Keep:
                memory->left_generation = RegionMemory::NOT_LEFT;
                return true;
            case SweepStep::Wait:
                return true;
            case SweepStep::MarkLeft:
                memory->left_generation = marks.foreground_generation;
                if (!is_queued) return true;
                // The queue holds the region, and the push that takes it out
                // lists its key again.
                memory->listing = SweepListing::unlisted;
                return false;
            case SweepStep::Settle:
                // The push that takes the region out of the queue lists its
                // key again.
                memory->listing = SweepListing::unlisted;
                return false;
            case SweepStep::Release:
                // The remove moves the memory of the region out of its slot,
                // and the end of the moved memory releases the arena of the
                // parts.  Each key of the region then gives no value.
                static_cast<void>(store.remove(key));
                return false;
            default:
                ::fixy::unreachable();
        }
    });
}

BackgroundThread::SweepStep
BackgroundThread::find_sweep_step_(PublishStage const& stage, RegionMarks const& marks, RegionKey key,
                                   RegionMemory const& memory, ::fixy::Option<RegionKey> const& last_published,
                                   ::fixy::Option<RegionKey> const& base,
                                   UncompiledRegionQueue<PublishStage, RegionKey> const& uncompiled) noexcept {
    using Foreground = RegionMarks::Foreground;
    const auto is_key = [key](RegionKey other) noexcept { return other == key; };
    const bool is_kept_here = last_published.is_some_and(is_key) || base.is_some_and(is_key);
    if (is_kept_here || marks.handed.is_some_and(is_key)) return SweepStep::Keep;
    if (marks.foreground == Foreground::Writing) return SweepStep::Wait;
    const bool has_read_foreground = marks.foreground == Foreground::Read;
    if (has_read_foreground && memory.left_generation == RegionMemory::NOT_LEFT) return SweepStep::MarkLeft;
    if (uncompiled.holds(stage, memory.queued)) return SweepStep::Settle;
    if (has_read_foreground && marks.foreground_generation <= memory.left_generation) return SweepStep::Wait;
    for (RegionWord const held : marks.held) {
        if (key.word() == held) return SweepStep::Wait;
    }
    for (RegionKey const kept : marks.kept) {
        if (is_key(kept)) return SweepStep::Wait;
    }
    return SweepStep::Release;
}

ConstRegionLink BackgroundThread::PublishStageView::keep_region(PublishStage const& stage, RegionKey key) noexcept {
    const ConstRegionLink kept = owner_.region_store_.with(stage, [key](RegionStore& store) noexcept {
        return store.get(key).match(
            [](auto memory) noexcept {
                memory->left_generation = RegionMemory::NOT_LEFT;
                return ConstRegionLink::some(memory->stored.region);
            },
            []() noexcept -> ConstRegionLink { return ::fixy::none; });
    });
    owner_.list_for_sweep_(stage, key);
    return kept;
}

ConstRegionLink BackgroundThread::PublishStageView::keep_active_region(PublishStage const& stage) noexcept {
    // The arm writes the owner, so the match reads a copy of the key: the
    // owner holds the sum of the key itself.
    return ::fixy::Option<RegionKey>{owner_.last_published_}.match(
        [this, &stage](RegionKey last) noexcept { return keep_region(stage, last); },
        []() noexcept -> ConstRegionLink { return ::fixy::none; });
}

bool BackgroundThread::PublishStageView::holds_region(PublishStage const& stage, RegionKey key) const noexcept {
    BackgroundThread const& owner = owner_;
    return owner.region_store_.with(stage,
                                    [key](RegionStore const& store) noexcept { return store.get(key).is_some(); });
}

uint32_t BackgroundThread::PublishStageView::region_count(PublishStage const& stage) const noexcept {
    BackgroundThread const& owner = owner_;
    return owner.region_store_.with(stage, [](RegionStore const& store) noexcept {
        return ::fixy::narrow<uint32_t>(store.size()).expect("the count of the store is a uint32_t");
    });
}

::fixy::Option<uint64_t> BackgroundThread::PublishStageView::left_generation_of(PublishStage const& stage,
                                                                                RegionKey key) const noexcept {
    BackgroundThread const& owner = owner_;
    return owner.region_store_.with(stage, [key](RegionStore const& store) noexcept {
        return store.get(key).match(
            [](auto memory) noexcept { return ::fixy::Option<uint64_t>::some(memory->left_generation); },
            []() noexcept { return ::fixy::Option<uint64_t>{::fixy::none}; });
    });
}

::fixy::Quantity<::fixy::unit::Byte, size_t>
BackgroundThread::PublishStageView::region_bytes(PublishStage const& stage) const noexcept {
    BackgroundThread const& owner = owner_;
    return owner.region_store_.with(stage, [](RegionStore const& store) noexcept {
        ::fixy::Quantity<::fixy::unit::Byte, size_t> bytes{size_t{0}};
        store.for_each_value([&bytes](RegionMemory const& memory) noexcept {
            bytes = ::fixy::saturating_add(bytes, memory.parts.arena_bytes());
        });
        return bytes;
    });
}

template <class Input, class Output>
void BackgroundThread::Pipeline::DrainTraceRingFn(Input&& in, Output&& out,
                                                  PipelineStageCtx<::crucible::DrainStage> const& ctx) {
    BackgroundThread& owner = in.owner();
    while (in.try_pop(ctx).is_none()) {
        CRUCIBLE_SPIN_PAUSE;
    }

    ::foundation::effects::Alloc const alloc = ctx.cap().alloc;
    const bool can_spin = owner.can_stages_spin_.load_acquire();
    // The budget of the spin before each park, fixed for the run of the stage
    // (drain_budget_of).
    ::foundation::os::WaitBudget const budget = detail::bg_pipeline::drain_budget_of(
        owner.drain_budget_, can_spin,
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx));

    // After its spin, the stage parks on the word of the ring
    // (TraceRing::park_consumer), for the bound of the wait of the drain
    // (DrainWait).  The record that reaches the bound wakes it, and an ask
    // (ask_drain_) or a stop (signal_stop) wakes it at once.  The stage opens
    // the consumer side of the ring for each pop, each test and each park
    // with its proof, which lives for the loop on the thread of the stage.
    TraceRingSide& ring_side = *owner.ring_;
    DrainStage const stage{};
    // The ops that the ring holds.
    auto const count_waiting = [&ring_side]() noexcept {
        return uint64_t{ring_side.with_owner([](TraceRing const& ring) noexcept { return ring.size().peek(); })};
    };
    // One pop of so many ops, which the ring holds, in columns of their count.
    auto const pop = [&ring_side, &stage, alloc](uint64_t ops) noexcept {
        return ring_side.with_end(stage, [alloc, ops](TraceRing::Consumer& ring) noexcept {
            return TraceRing::try_pop_columns(
                ring, alloc, TraceRing::ParkEntries::check(ops).expect("a pop takes one op to BATCH_SIZE ops"));
        });
    };
    // The most ops of the next pop.  A host that refuses the columns of a large batch can have
    // memory for a smaller one, so the stage asks for half as many at each refusal.  A batch
    // with no refusal doubles the count again, up to BATCH_SIZE.
    uint64_t most_ops = BATCH_SIZE;
    // Takes the ops of a ring that holds waiting ops into a message, or an empty message for an
    // ask, or none.  The error says that the host has no memory for one op, or for the message.
    // The block of the message comes first, and the slots of the ring go back last.  So a
    // refusal leaves each op in the ring, where the next try finds it.  The program can wait
    // for the slots.
    auto const take =
        [&ring_side, &ctx, &room = std::as_const(owner.room_), &pop, &most_ops,
         alloc](uint64_t waiting,
                bool answers_ask) noexcept -> ::fixy::Result<detail::bg_pipeline::DrainHand, ::fixy::AllocError> {
        if (waiting == 0 && !answers_ask) return detail::bg_pipeline::DrainHand{};
        CRUCIBLE_TRY(batch, ::fixy::try_mint_box_built<BgTraceBatch>(alloc, []() noexcept { return BgTraceBatch{}; }));
        if (waiting != 0) {
            uint64_t asked = ::fixy::min(most_ops, waiting);
            ::fixy::Result<TraceRing::OpColumns, ::fixy::AllocError> popped = pop(asked);
            most_ops = ::fixy::min(2 * most_ops, uint64_t{BATCH_SIZE});
            while (popped.is_err() && asked > 1) [[unlikely]] {
                asked /= 2;
                most_ops = asked;
                popped = pop(asked);
            }
            CRUCIBLE_TRY(ops, std::move(popped));
            batch->ops = std::move(ops);
            room.tell(ctx, RoomCount::ring_slots,
                      ring_side.with_owner([](TraceRing const& ring) noexcept { return ring.total_consumed(); }));
        }
        return detail::bg_pipeline::DrainHand{.made = ::fixy::some(std::move(batch))};
    };
    const MetaLogConsumerView log = owner.meta_log_->owner_view();
    const bool has_own_core = owner.has_core_for_each_stage_.load_acquire();
    // True when the log wants pages and the publish stage can make them.  A publish stage that can
    // share its CPU makes no page beside a large build, so it hears nothing up to the end of the build.
    auto const wants_pages = [log, has_own_core, &has_large_build = std::as_const(owner.has_large_build_)]() noexcept {
        return log->wants_pages() && (has_own_core || !has_large_build.load_acquire());
    };
    // Tells the publish stage of a producer that needs pages (log_tells_).
    auto const tell_publish_stage = [&tells = owner.log_tells_,
                                     &publish_park = std::as_const(owner.publish_park_)]() noexcept {
        static_cast<void>(tells.fetch_add_acq_rel(1));
        publish_park.notify();
    };
    // The end of the channel is a parameter, so the body captures no linear end.  The
    // detect stage can wait on its word and not on the channel (detect_park_), so each
    // push notifies that word too.
    //
    // While the detect stage waits behind a large build, its channel gets full.  The program records
    // on up to the end of the trace ring, and only this stage tells of the pages that it needs.  So the
    // stage looks at the log also in the wait for the room of the channel.
    ::fixy::concurrent::ParkWord const& detect_park = owner.detect_park_;
    auto const push = [&ctx, &detect_park, &wants_pages, &tell_publish_stage,
                       can_spin](auto& output, detail::bg_pipeline::DrainHand&& hand) noexcept {
        if (hand.made.is_none()) return;
        detail::bg_pipeline::push_some_and_look(ctx, output, hand.made, can_spin,
                                                [&wants_pages, &tell_publish_stage]() noexcept {
                                                    if (wants_pages()) tell_publish_stage();
                                                });
        detect_park.notify();
    };
    // The state of the wait between two pops.  An idle drain found no op and
    // no ask.  asks_taken is the count of the asks that the stage answered.
    bool is_idle = false;
    uint64_t asks_taken = 0;
    // The quarter of the ready segments at which the stage last asked the log if it wants pages
    // (log_tells_).
    uint64_t asked_quarter = log->total_produced().raw() / detail::bg_pipeline::kToldRecords;
    const detail::bg_pipeline::DrainWait wait{owner.drain_budget_.is_none()};
    // A cause that no record carries: a stop, or an ask that the stage did not
    // answer.
    ::fixy::handle::OneShotFlag const& stop = owner.stop_requested;
    ::fixy::Atomic<uint64_t> const& asks = owner.drain_asks_;
    auto const is_called = [&stop, &asks, &asks_taken]() noexcept {
        return stop.peek() || asks.load_acquire() != asks_taken;
    };
    // The test of the spin and of each park: the entries that the stage waits
    // for, or a call.  A stage that spins takes the first entry.
    const bool takes_each_op = budget.spin_ticks().raw() != 0;
    auto const has_work = [&ring_side, &stage, &is_called, &is_idle, takes_each_op]() noexcept {
        TraceRing::ParkEntries const entries = detail::bg_pipeline::DrainWait::entries(is_idle || takes_each_op);
        return is_called() || ring_side.with_end(stage, [entries](TraceRing::Consumer& ring) noexcept {
            return TraceRing::has_published_entries(ring, entries);
        });
    };
    // One park on the word of the ring.  A park that slept, or whose test
    // raced a wake (the race of a wake of fixy/concurrent/ParkWord.h), and
    // that ends with no call, cost a record one futex wake, so the stage
    // counts it (drain_record_wakes).  A record that races a call counts no
    // wake.  The deadline of the bound ends the wait, and the stage then takes
    // the ops that the ring holds.
    auto const park = [&ring_side, &stage, &ctx, &is_called, &wait, &is_idle,
                       &record_wakes = owner.drain_record_wakes_]() noexcept {
        ::fixy::concurrent::ParkEnd const end =
            ring_side.with_end(stage, [&ctx, &wait, &is_idle, &is_called](TraceRing::Consumer& ring) noexcept {
                TraceRing::ParkBound const bound = wait.bound(ctx, is_idle, TraceRing::can_park_with_no_deadline(ring));
                return TraceRing::park_consumer(ring, ctx, bound, is_called);
            });
        if (end == ::fixy::concurrent::ParkEnd::deadline_passed) return ::foundation::os::ParkOutcome::gave_up;
        bool const was_woken =
            end == ::fixy::concurrent::ParkEnd::woken || end == ::fixy::concurrent::ParkEnd::raced_a_wake;
        if (was_woken && !is_called()) static_cast<void>(record_wakes.bump());
        return ::foundation::os::ParkOutcome::woke;
    };
    // One rest after a pop of few ops (kFewOps).  It is false when the clock does not read.  A
    // flush and a stop end the rest at once, and the stage reads each other ask after it.
    uint64_t const rest_nanos =
        ::fixy::Option<DrainRest>{owner.drain_rest_}.value_or(detail::bg_pipeline::kDrainRest).raw();
    auto const rest = [&rest_park = std::as_const(owner.drain_rest_park_), rest_nanos, &ctx, &is_called]() noexcept {
        return ::fixy::futex::Deadline::after(
                   ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(ctx),
                   ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx), rest_nanos)
            .match(
                [&rest_park, &ctx, &is_called](::fixy::futex::Deadline deadline) noexcept {
                    static_cast<void>(rest_park.park_unless_until(ctx, deadline, is_called));
                    return true;
                },
                [](::foundation::os::Errno) noexcept { return false; });
    };
    const bool can_rest = owner.drain_rest_.is_some() || (takes_each_op && owner.drain_budget_.is_none());

    while (true) {
        if (owner.stop_requested.peek()) break;

        // The stage reads the asks before the count of the ring, so the count holds
        // each op that the caller of an ask published before it.  A pop can take
        // fewer ops, and then the ask stays open, and the stage pops again with no
        // wait.
        uint64_t const asks_now = asks.load_acquire();
        bool const was_asked = asks_now != asks_taken;
        uint64_t const waiting = count_waiting();

        ::fixy::Result<detail::bg_pipeline::DrainHand, ::fixy::AllocError> taken = take(waiting, was_asked);
        if (taken.is_err()) [[unlikely]] {
            // The ops and the ask stay for the next try.  A later ask of a flush and a stop
            // end the rest at once.
            owner.end_waits_at_refusal_(ctx);
            auto const is_called_again = [&stop, &asks, asks_now]() noexcept {
                return stop.peek() || asks.load_acquire() != asks_now;
            };
            detail::bg_pipeline::rest_after_refusal(ctx, std::as_const(owner.drain_rest_park_), is_called_again);
            continue;
        }
        detail::bg_pipeline::DrainHand hand = std::move(taken).expect("the test above found no refusal");
        size_t const ops = hand.count_ops();
        bool const took_all = ops >= waiting;
        if (took_all) asks_taken = asks_now;
        bool const was_idle = is_idle;
        is_idle = ops == 0 && !was_asked;
        bool const took_few = !is_idle && took_all && ops < detail::bg_pipeline::kFewOps;

        // A producer that took a quarter of the ready segments of the metadata log soon needs the
        // next ones, so the publish stage gives them pages (log_tells_).  A log whose segments come
        // back in time has enough of them, and then the stage tells nothing.  A log at rest has few
        // ready segments, and its producer needs them at its first ops.
        uint64_t const quarter = hand.last_records().match(
            [](MetaIndex start) noexcept { return start.raw() / detail::bg_pipeline::kToldRecords; },
            [asked_quarter]() noexcept { return asked_quarter; });
        bool const goes_on = quarter != asked_quarter && wants_pages();
        bool const ends_rest = was_idle && !is_idle && log->ready_segments() < MetaLog::RECORD_READY / 2;
        asked_quarter = quarter;

        // An ask gets a batch, also one with no op: the detect stage takes the
        // exit of a forward at the end of a batch.  An idle drain has none.
        push(out, std::move(hand));

        // The tell comes before the rest, so a producer whose batches are small tells too.
        if (goes_on || ends_rest) tell_publish_stage();
        if (can_rest && took_few && rest()) continue;

        // The spin of the budget, then the parks, until the ring holds the
        // entries of the wait, a deadline passes, or a call holds
        // (foundation/os/WaitEngine.h).
        static_cast<void>(::foundation::os::WaitEngine::spin_then_park(budget, has_work, park));
    }

    // The last batch of a run: the ops of the ring, and an ask that came before
    // the stop and has no answer.  So the exit of a forward before a stop gives
    // the same regions, whether or not the stage read its ask before the stop.  With
    // no memory for the batch, the ops stay in the ring, as the ones past the batch do,
    // and a later start of the pipeline reads them.
    bool const has_open_ask = asks.load_acquire() != asks_taken;
    ::fixy::Result<detail::bg_pipeline::DrainHand, ::fixy::AllocError> last = take(count_waiting(), has_open_ask);
    if (last.is_err()) [[unlikely]] {
        owner.end_waits_at_refusal_(ctx);
    } else {
        push(out, std::move(last).expect("the test above found no refusal"));
    }

    std::move(out).close(ctx);
    detect_park.notify();
    std::move(in).close(ctx);
}

template <class Input, class Output>
void BackgroundThread::Pipeline::DetectIterationFn(Input&& in, Output&& out,
                                                   PipelineStageCtx<::crucible::DetectStage> const& ctx) {
    using detail::bg_pipeline::StageStep;
    BackgroundThread& owner = in.owner();
    ::foundation::effects::Alloc const alloc = ctx.cap().alloc;
    // The proof of the detect stage lives for the loop on the thread of the
    // stage, and it opens the state of the stage.
    DetectStage const stage{};
    DetectState& detect = owner.detect_state_(stage);
    // The view of the log, from which the stage reads the tail of each op.
    const MetaLogConsumerView log = owner.meta_log_->owner_view();
    // The view of the trace ring, from which the stage reads the gaps that a refused
    // op leaves in the stream.
    const auto ring = owner.ring_->owner_view();
    // One receive and its batch.  The two ends of the stage are parameters, so
    // the body captures no linear end.  The receive waits for a batch or for
    // the end of the stream, and it wakes the drain stage when that stage
    // waits for room.  The channel gives the batch in a Box, which ends with
    // the call.  The stage reads each row of the batch in one read frame of
    // the Box and one scope of the rows of its columns.  The columns hold one
    // count, so a row of the scope reads each column with no check.  The
    // cells of the reset protocol, the count of the iterations, the state of
    // the stage and the sink come to the two bodies as arguments.  So no body
    // captures a writer, and no body stores a borrow of the batch.  The owner
    // is no argument: it holds erased callables, which no gate of a frame
    // reads through.
    const bool can_spin = owner.can_stages_spin_.load_acquire();
    ::fixy::concurrent::ParkWord const& detect_park = owner.detect_park_;
    // Sends the kept marker.  It runs only between two batches, where no DetectHand lives.
    // So the marker is the one message of the stage outside of the channels, and the slots
    // of DetectHand count it too.  False when the host refused the message, and the marker
    // then stays, so no count gets lost.
    const auto send_marker = [&owner, &stage, &detect, &ctx, alloc, can_spin](Output& output,
                                                                              detail::KeptMarker& kept) noexcept {
        ::fixy::Result<::fixy::Box<BgBuildWork>, ::fixy::AllocError> made =
            detect.try_make_commit_work(stage, alloc, kept.sum());
        if (made.is_err()) [[unlikely]] {
            owner.end_waits_at_refusal_(ctx);
            return false;
        }
        static_cast<void>(kept.take());
        detail::bg_pipeline::push_item(ctx, output, std::move(made).expect("the test above found no refusal"),
                                       can_spin);
        return true;
    };
    const auto detect_next = [&owner, &stage, &detect, &detect_park, &send_marker, &ctx, alloc, log, ring,
                              can_spin](Input& input, Output& sink, detail::KeptMarker& kept_marker) noexcept {
        detail::bg_pipeline::settle_marker(ctx, detect_park, input.inner_, sink, kept_marker, send_marker, can_spin);
        CRUCIBLE_LET_ELSE(batch, detail::bg_pipeline::receive_for_stage(ctx, input, can_spin), StageStep::End);
        detail::bg_pipeline::DetectHand hand{.batch = std::move(batch)};
        using MadeWork = ::fixy::Option<::fixy::Box<BgBuildWork>>;
        using WorkRows = RowsInFlight<DetectStage, BuildStage, WorkRowLimit>;
        // The iteration that the detector reports, with ops_past held ops after
        // it, goes to the build stage, with the marker that the stage keeps.  The cut
        // comes when the works in flight leave room for its rows.  An empty iteration
        // gives no work, and the marker stays.  An iteration whose first ops the stage let go
        // gives no work either, because the log cannot hold its records
        // (DetectState::drop_unclaimable_ops), and a region of its other ops is no iteration.
        // The same holds for an iteration whose work gets no memory.
        const auto push_iteration = [&stage, &detect_park, &ctx, alloc,
                                     can_spin](ResetCells& reset, ::fixy::AtomicMonotonic<uint32_t>& iterations,
                                               BoundarySources& sources, DetectState& state, MadeWork& made,
                                               WorkRows& in_flight, detail::KeptMarker& kept, Output& output,
                                               uint32_t ops_past) noexcept {
            (void)iterations.bump();
            sources.bump(state.detector.boundary_source());
            const uint32_t work_rows = state.count_rows_of_cut(stage, ops_past);
            if (work_rows == 0 || work_rows != state.detector.last_completed_len) [[unlikely]] {
                if (state.is_iteration_past_the_log(stage, ops_past)) sources.bump_past_the_log();
                state.give_up_cut(stage, ops_past);
                return;
            }
            detail::bg_pipeline::wait_for_room(ctx, detect_park, std::as_const(in_flight), stage, work_rows, can_spin);
            made = state
                       .try_prepare_iteration_build_work(stage, alloc, reset.applied_by_detect_stage(stage), ops_past,
                                                         kept.sum())
                       .ok();
            if (made.is_none()) [[unlikely]] {
                ++state.refused_blocks;
                state.give_up_cut(stage, ops_past);
                return;
            }
            // The work carries the marker, and its rows count from here on.
            static_cast<void>(kept.take());
            in_flight.take(stage, work_rows);
            detail::bg_pipeline::push_some(ctx, output, made.take(), can_spin);
        };
        // A host that refuses the stage a chunk for an op costs the held ops and the rest of the
        // batch (DetectState::lose_held_ops).  So a host with no memory gets one refused request
        // for each batch and not some for each op, and the stage keeps pace with the program.
        const auto detect_rows = [&stage, &push_iteration, alloc, log,
                                  ring](auto rows, ResetCells& reset, ::fixy::AtomicMonotonic<uint32_t>& iterations,
                                        BoundarySources& sources, DetectState& state, MadeWork& made,
                                        WorkRows& in_flight, detail::KeptMarker& kept, Output& output) noexcept {
            bool has_memory = true;
            for (const auto row : rows.rows()) {
                TraceRing::Entry const& entry = rows.at(::fixy::index<0>(), row);
                MetaIndex const meta_start = rows.at(::fixy::index<1>(), row);
                reset.apply_due(stage, state);
                if (reset.give_due_marks(state.marks, state.stream_ops, state.detector, DueMarks::all))
                    push_iteration(reset, iterations, sources, state, made, in_flight, kept, output, 0);
                // The exits at the point of a gap go first (IterationDetector::note_gap).
                if (ring->has_gap_from(state.trace_cursor)) [[unlikely]]
                    state.detector.note_gap();
                ++state.stream_ops;
                if (state.detector.is_between_forwards() || !has_memory) {
                    state.skip_op(stage, log, entry, meta_start);
                    continue;
                }

                if (state
                        .try_hold_op(stage, alloc, log, entry, meta_start, rows.at(::fixy::index<2>(), row),
                                     rows.at(::fixy::index<3>(), row), rows.at(::fixy::index<4>(), row))
                        .is_err()) [[unlikely]] {
                    state.lose_held_ops(stage);
                    has_memory = false;
                    continue;
                }
                const ::fixy::Result<bool, ::fixy::AllocError> ends_iteration =
                    state.detector.check(alloc, entry.schema_hash, entry.shape_hash);
                if (ends_iteration.is_err()) [[unlikely]] {
                    state.lose_held_ops(stage);
                    has_memory = false;
                    continue;
                }
                if (ends_iteration.is_ok_and([](bool ends) noexcept { return ends; }))
                    push_iteration(reset, iterations, sources, state, made, in_flight, kept, output,
                                   IterationDetector::K);
                state.drop_unclaimable_ops(stage, log);
            }
            // The columns hold at most BATCH_SIZE rows, so the count fits 32
            // bits.
            return static_cast<uint32_t>(rows.size());
        };
        const uint64_t refused_before = detect.refused_blocks;
        const uint32_t op_count = ::foundation::core::with_view(
            hand.batch,
            [&detect_rows](BgTraceBatch const& ops, ResetCells& reset, ::fixy::AtomicMonotonic<uint32_t>& iterations,
                           BoundarySources& sources, DetectState& state, MadeWork& made, WorkRows& in_flight,
                           detail::KeptMarker& kept, Output& output) noexcept {
                return ::fixy::with_rows(ops.ops.view(), detect_rows, reset, iterations, sources, state, made,
                                         in_flight, kept, output);
            },
            owner.reset_, owner.iterations_completed, owner.boundary_sources, detect, hand.made, owner.rows_in_flight_,
            kept_marker, sink);
        // A reset at the end of the batch applies now, so the detector holds
        // no ops of the trace that diverged while it waits for the next op.  The
        // exit of a forward at the end of the batch applies too, so its region
        // waits for no op after the forward.  A gap at the end of the batch applies too.
        // The stage reads the gap before the marks, so it reads each exit that the
        // program gave before the refused op.  The next op applies the gap again, after
        // the marks at its point that this read did not take.
        const bool has_gap = ring->has_gap_from(detect.trace_cursor);
        // The marks that the read below looks at.  It takes each exit up to there whose ops the stage read, and
        // the marker of the batch comes behind the region of that exit.
        const uint64_t looked_marks = owner.reset_.written_marks();
        owner.reset_.apply_due(stage, detect);
        if (owner.reset_.give_due_marks(detect.marks, detect.stream_ops, detect.detector, DueMarks::exits))
            push_iteration(owner.reset_, owner.iterations_completed, owner.boundary_sources, detect, hand.made,
                           owner.rows_in_flight_, kept_marker, sink, 0);
        if (has_gap) [[unlikely]]
            detect.detector.note_gap();
        // No later iteration can hold the ops of a forward that ended, or an op before a
        // gap.  The stage drops them here and not at its next op, so the commit marker of
        // this batch releases their records.  A full log refuses the records of the next
        // op, and that op can come late.
        detect.drop_unclaimable_ops(stage, log);
        if (detect.refused_blocks != refused_before) [[unlikely]]
            owner.tell_refused_memory_();
        // The program can wait for the places of the marks that this batch took.
        owner.room_.tell(ctx, RoomCount::forward_marks, owner.reset_.taken_marks());

        // The snapshot goes out before the commit marker, so a flush that
        // reads the marker reads this snapshot or a later one.
        owner.detector_snapshot.store_release(DetectorSnapshot{
            .boundaries = detect.detector.boundaries_detected.get(),
            .period = detect.detector.confirmed ? DetectorPeriod::Confirmed : DetectorPeriod::Searching});

        // The marker of this batch goes at the start of the next call, or later
        // (settle_marker).  The batch ends here, so its envelopes go now.
        kept_marker.join(BgGraphCommit{.looked_marks = looked_marks, .commit_count = op_count});
        detail::bg_pipeline::post_open_envelopes(ctx);
        return StageStep::Next;
    };
    detail::KeptMarker kept{};
    for (BgGraphCommit const& left : detect.left_marker.take())
        kept.join(left);
    while (detect_next(in, out, kept) == StageStep::Next) {}
    // The stream of the batches has its end.  No later work carries the marker, and with no
    // memory for its message it waits for the next run.
    if (!kept.is_none() && !send_marker(out, kept)) detect.left_marker = ::fixy::some(kept.take());
    std::move(out).close(ctx);
    std::move(in).close(ctx);
}

template <class Input, class Output>
void BackgroundThread::Pipeline::BuildTraceFn(Input&& in, Output&& out,
                                              PipelineStageCtx<::crucible::BuildStage> const& ctx) {
    using detail::bg_pipeline::StageStep;
    BackgroundThread& owner = in.owner();
    // The proof of the build stage lives for the loop on the thread of the
    // stage, and it opens the state of the stage.
    BuildStage const stage{};
    BuildState& build = owner.build_state_(stage);

    // One receive and its work.  The two ends of the stage are parameters, so
    // the body captures no linear end.  The receive waits for a work or for
    // the end of the stream, and it wakes the detect stage when that stage
    // waits for room.
    //
    // Each receive notifies the word of the detect stage, which can keep a marker
    // until this stage has few messages left (BgGraphCommit).  The stage parks on a word
    // of its own while its next region has no room (build_park_).
    const bool can_spin = owner.can_stages_spin_.load_acquire();
    ::fixy::concurrent::ParkWord const& build_park = owner.build_park_;
    ::fixy::concurrent::ParkWord const& publish_park = owner.publish_park_;
    ::fixy::concurrent::ParkWord const& detect_park = owner.detect_park_;
    const auto build_next = [&owner, &stage, &build, &ctx, &publish_park, &detect_park, &build_park,
                             can_spin](Input& input, Output& sink) noexcept {
        CRUCIBLE_LET_ELSE(item, detail::bg_pipeline::receive_for_stage(ctx, input, can_spin), StageStep::End);
        detect_park.notify();
        detail::bg_pipeline::BuildHand hand{.work = std::move(item)};
        // The stage is through with each work in front of this message, so the records
        // before its floors are dead (crucible/CopiedFloors.h).  The store comes before the
        // push of a marker, so a caller that sees the count of the marker sees the release.
        owner.copied_floors_.store(stage, hand.work->meta_floor, hand.work->tail_floor);
        if (hand.work->commit_only) {
            // Forward the marker downstream so total_processed advances
            // only after every preceding graph has been published.
            // Bumping here instead races the publish stage: the
            // foreground can see the counter catch up, dispatch, and find
            // no pending region, or an active region whose plan is still
            // being computed.
            hand.made = ::fixy::some(detail::bg_pipeline::forward_marker(std::move(hand.work)));
            detail::bg_pipeline::push_some(ctx, sink, hand.made.take(), can_spin);
            return StageStep::Next;
        }

        // The floors behind this work (crucible/CopyNotice.h).  The stage tells them on each way
        // out of this turn, when it is through with the records.  A build tells each part of its
        // copy, so the log gets the room back while the copy and the build go on.
        const CopyNotice copied{::fixy::erase_brand(::fixy::to(std::as_const(owner.copied_floors_))),
                                ::fixy::erase_brand(::fixy::to(publish_park)), hand.work->floor_behind,
                                hand.work->tail_floor};

        // The rows of the work go back when its chunks ended (RowsInFlight), and the
        // detect stage can wait for them.
        const uint64_t work_rows = hand.work->ops.size();
        const auto give_rows_back =
            [&stage, &detect_park, work_rows](RowsInFlight<DetectStage, BuildStage, WorkRowLimit>& in_flight) noexcept {
                in_flight.give_back(stage, work_rows);
                detect_park.notify();
            };

        // The marker of the batches in front of the work goes on before the build, and
        // also for a stale work.  Each region of those batches is in the channel before
        // it.  A marker with no op counts nothing, so it does not go.  The look at the marks
        // that it tells comes again in the marker behind the work.
        //
        // A flush waits for the count of each marker, so no marker gets lost.  When the heap
        // refuses the block of this one, the marker takes the block of the work, and the work
        // gives no region.
        ::foundation::effects::Alloc const alloc = ctx.cap().alloc;
        if (hand.work->commit_count != 0) {
            hand.made = detail::bg_pipeline::try_marker_in_front(alloc, detail::bg_pipeline::commit_of(*hand.work),
                                                                 hand.work->reset_point)
                            .ok();
            if (hand.made.is_none()) [[unlikely]] {
                hand.made = ::fixy::some(detail::bg_pipeline::forward_marker(std::move(hand.work)));
                copied.tell(stage);
                give_rows_back(owner.rows_in_flight_);
                owner.count_refused_(BuildRefusal::NoMemory);
                detail::bg_pipeline::push_some(ctx, sink, hand.made.take(), can_spin);
                return StageStep::Next;
            }
            detail::bg_pipeline::push_some(ctx, sink, hand.made.take(), can_spin);
        }
        // The publish stage can park, and the notify after this turn comes at the end of
        // the build.  So the marker and the floors have a notify of their own.
        publish_park.notify();

        // The message of the work takes the block of the work, so its facts stand here.
        detail::bg_pipeline::MessageFacts facts{.reset_point = hand.work->reset_point, .forward = hand.work->forward};

        // An iteration that is equal to the last region of this stage gets no build and no
        // memory (crucible/RegionBase.h).  Its message holds no region, so it waits for no
        // room.  The publish stage looks at the reset point of each message, so a compare of a
        // stale work costs its time only.
        const MetaLogConsumerView meta_log = owner.meta_log_->owner_view();
        if (equals_base_(build, meta_log, alloc, *hand.work)) {
            copied.tell(stage);
            hand.made =
                ::fixy::some(detail::bg_pipeline::make_in_block_of(std::move(hand.work), RepeatedRegion{}, facts));
            give_rows_back(owner.rows_in_flight_);
            (void)owner.works_repeated_.bump();
            detail::bg_pipeline::push_some(ctx, sink, hand.made.take(), can_spin);
            return StageStep::Next;
        }

        // The regions in front of the publish stage must leave room for the one of this
        // work (RegionRowLimit).  The wait comes before the look at the reset, so a work that
        // a reset makes stale in that time gives no region.
        const uint64_t work_records = hand.work->record_count();
        facts.rows = ::fixy::narrow<uint32_t>(RegionRowLimit::rows_of(work_rows, work_records))
                         .expect("a region has at most RegionRowLimit::kMostOfOne rows");
        detail::bg_pipeline::wait_for_room(ctx, build_park, std::as_const(owner.region_rows_), stage, facts.rows,
                                           can_spin);

        // A work cut before the requested reset holds ops recorded before
        // it, so its region would be stale, and the build stage skips it.
        // The publish stage checks the region again, because a request can
        // come while the build stage is mid-graph.
        if (facts.reset_point != owner.requested_reset()) {
            copied.tell(stage);
            hand.work = ::fixy::with_mut(std::move(hand.work), [](BgBuildWork& cut) noexcept { cut.ops.clear(); });
            give_rows_back(owner.rows_in_flight_);
            return StageStep::Next;
        }

        // A large region takes milliseconds, and no message leaves the stage up to its end.
        const bool is_large = work_records + work_rows >= detail::bg_pipeline::kLargeBuildSize;
        if (is_large) owner.has_large_build_.store_release(true);

        // The columns and the tails of the ops, for which each chunk of the work ends.  The
        // chunks end also when the heap refuses a column.
        auto [gathered, gathered_work] = ::fixy::with_mut(std::move(hand.work), [alloc](BgBuildWork& cut) noexcept {
            return cut.ops.try_gather(alloc).map([](GatheredOps columns) noexcept {
                return detail::bg_pipeline::GatheredHand{.columns = std::move(columns)};
            });
        });
        hand.work = std::move(gathered_work);
        give_rows_back(owner.rows_in_flight_);

        // One epoch of the build scratch covers this work item, with the slot
        // of the graph as its plan (TraceGraphPlan).  The graph
        // and its CSR arrays die at its end, so only the region leaves the
        // epoch.  The region owns its buffers and does not point into the scratch.
        // A work that the build refuses (BuildRefusal) builds no region.
        //
        // The body captures the state of the build, the view of the metadata
        // log, the columns and the numerics, and not the owner, so it reaches no
        // arena of the owner.  The build reads the log through the view that the
        // consumer side of the log gives (owner_view of
        // fixy/concurrent/SpscEnds.h).
        // It mints the run of the records that the meta starts of the drained
        // ops of the work name, and refuses the work when the log does not
        // hold that run.  The record path published each such record before
        // its op, and the publish stage releases a record only after the
        // copy of its work, which the build tells with the notice.
        TraceBuildState& build_state = build.trace;
        FoldableNumericsHash const numerics = hand.work->numerics;
        ::fixy::Option<BuiltRegion::Parts> built{};
        const ::fixy::Option<BuildRefusal> refusal = std::move(gathered).match(
            [&](detail::bg_pipeline::GatheredHand held) noexcept {
                return build.scratch.arena.with_epoch<TraceGraphPlan>(
                    [&build_state, meta_log, alloc, block = ctx.cap().block, &columns = std::as_const(held.columns),
                     numerics, &built, copied](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                        return BackgroundThread::build_trace_(build_state, meta_log, alloc, block, epoch,
                                                              std::move(graph_slot), columns.ops.view(),
                                                              columns.tails.view().column(::fixy::index<0>()), numerics,
                                                              copied)
                            .match(
                                [&built](BuiltTrace trace) noexcept -> ::fixy::Option<BuildRefusal> {
                                    built = ::fixy::some(std::move(trace.region));
                                    return ::fixy::none;
                                },
                                [](BuildRefusal refused) noexcept { return ::fixy::some(refused); });
                    });
            },
            [](::fixy::AllocError /*refused*/) noexcept { return ::fixy::some(BuildRefusal::NoMemory); });

        if (is_large) owner.has_large_build_.store_release(false);

        // A built work counts in works_built, and a refused work counts in
        // the counter of its kind of refusal (works_refused).  A refused work
        // sends no region.  A refusal can come before the copy, so the stage tells the floors
        // here.
        for (BuildRefusal const refused : refusal) {
            copied.tell(stage);
            owner.count_refused_(refused);
            return StageStep::Next;
        }
        // The region goes into the block of the work, so a region that is built needs no
        // further memory to go on.
        hand.made = ::fixy::some(detail::bg_pipeline::make_in_block_of(
            std::move(hand.work), std::move(built).expect("a build with no refusal gives a region"), facts));
        (void)owner.works_built_.bump();
        owner.region_rows_.take(stage, facts.rows);
        // The message tells the publish stage that this stage left the base before, so the
        // stage takes its new base before the push.
        build.base = hand.made.match(
            [](::fixy::Box<BgGraphPublish> const& message) noexcept { return base_of_message_(*message); },
            [] noexcept { return RegionBase{}; });
        detail::bg_pipeline::push_some(ctx, sink, hand.made.take(), can_spin);
        return StageStep::Next;
    };
    // The light side of the park of the publish stage follows each turn that
    // can push, and the close of the output.  With no parked publish stage, a
    // notify is one load.
    while (build_next(in, out) == StageStep::Next)
        publish_park.notify();
    // The publish stage can let the memory of the base go after the close, so the stage leaves
    // the base here, and its next run starts with none (crucible/RegionBase.h).
    build.base = RegionBase{};
    std::move(out).close(ctx);
    publish_park.notify();
    std::move(in).close(ctx);
}

// Keeping the publish stage separate means the publish-side delegate
// never sees the build-side machinery, so a crash-stop during publish
// cannot taint the build stage's owner pointer.
template <class Input>
void BackgroundThread::Pipeline::MakeRegionFn(Input&& in, BgSinkProducerHandle&& out, MakeRegionCtx const& ctx) {
    BackgroundThread& owner = in.owner();
    const OwnerMailboxScope mailbox{owner, PublishStage{}};
    using detail::bg_pipeline::StageStep;
    // A stage that can share its CPU takes the time of its pages from the stage beside it.  So it makes
    // no page of the metadata log beside a large build and beside work of its own, and the program then
    // makes the pages that it reaches.  The start of the pipeline fixes that.
    const bool has_own_core = owner.has_core_for_each_stage_.load_acquire();
    detail::bg_pipeline::StageIdle idle{owner.can_stages_spin_.load_acquire(), detail::bg_pipeline::SPIN_BUDGET};
    // The turns of the purge of the host (crucible/HostPurgeTurn.h), and the
    // rest of the metadata log (crucible/LogRest.h).
    detail::HostPurgeTurn purge{ctx};
    using detail::LogWork;
    detail::LogRest log_rest{};
    // The tells of the drain stage that a step of the provisioner follows (log_tells_).
    uint64_t tells_seen = owner.log_tells_.load_acquire();

    // The packing in hand: one while the step of the loop is Pack, and else none.  The
    // markers that come in that time stand behind its region, so their ops wait for the
    // publish (crucible/CommitMarkers.h).
    using detail::bg_pipeline::DroppedRegion;
    using detail::bg_pipeline::RunningPacking;
    ::fixy::Option<RunningPacking> running{};
    // Each fill gives the alternative itself, so the region is built in its place and no choice moves.
    ::fixy::Option<DroppedRegion> dropped{};
    detail::KeptMarker waiting{};
    // Publishes the region, or keeps it when the store is full.
    const auto publish_or_drop = [&owner, &ctx, &dropped](PlannedRegion planned, StreamPoint reset_point,
                                                          IterationDetector::ForwardOwner forward) noexcept {
        owner.publish_region(ctx, PublishStage{}, std::move(planned), reset_point, forward)
            .match([&dropped](PlannedRegion kept) noexcept { dropped.fill(std::move(kept)); },
                   [&owner]() noexcept { owner.base_region_ = owner.last_published_; });
        return StageStep::Next;
    };
    // Keeps a packing that is not finished, or publishes the region.  A packing that got no memory
    // leaves the parts of its region, and the next iteration that is equal to it packs them again.
    const auto keep_or_publish = [&owner, &running, &dropped,
                                  &publish_or_drop](RegionPacker::Step packed, StreamPoint reset_point,
                                                    IterationDetector::ForwardOwner forward) noexcept {
        return std::move(packed).match(
            [&running, reset_point, forward](PlanPacking packing) noexcept {
                running.fill(
                    RunningPacking{.packing = std::move(packing), .reset_point = reset_point, .forward = forward});
                return StageStep::Pack;
            },
            [&publish_or_drop, reset_point, forward](PlannedRegion planned) noexcept {
                return publish_or_drop(std::move(planned), reset_point, forward);
            },
            [&owner, &dropped](BuiltRegion::Parts parts) noexcept {
                (void)owner.packings_refused_.bump();
                owner.tell_refused_memory_();
                dropped.fill(std::move(parts));
                return StageStep::Next;
            });
    };
    // Takes one step of the packing in hand, and it is true while the packing goes on.  A
    // reset makes its region stale, and the packing then stops where it is.
    const auto pack_on = [&owner, &ctx, &running, &dropped, &keep_or_publish]() noexcept {
        RunningPacking in_hand = running.take().expect("the step Pack comes with a packing in hand");
        if (in_hand.reset_point != owner.requested_reset()) {
            dropped.fill(std::move(in_hand.packing));
            return false;
        }
        const ::foundation::effects::cap::Nondet nondet =
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx);
        return keep_or_publish(
                   RegionPacker::step(std::move(in_hand.packing), ctx.cap().alloc, nondet,
                                      ::fixy::time::SpinDeadline::after(nondet, detail::bg_pipeline::kPackingStep)),
                   in_hand.reset_point, in_hand.forward)
            == StageStep::Pack;
    };

    // Gives the records that the build stage copied back to the producer, at each turn of
    // the loop.  So the regions that wait in the channel, and the one that packs, hold no
    // room of the log (crucible/CopiedFloors.h).
    struct ReleasedFloors {
        MetaIndex records{0};
        TailRecord tails{0};
    };
    ReleasedFloors released{};
    const auto release_copied_records = [&owner, &ctx, &released]() noexcept {
        ReleasedFloors const floors{.records = owner.copied_floors_.records(), .tails = owner.copied_floors_.tails()};
        if (floors.records == released.records && floors.tails == released.tails) return;
        released = floors;
        // The program can wait for the records or for the tails.  The write of the lines of a segment
        // takes some time, so a program that waits for records goes on at the first part that is enough.
        MetaIndex part{0};
        do {
            part = owner.release_meta_log_part(PublishStage{}, floors.records);
            owner.room_.tell(ctx, RoomCount::log_records, part.raw());
        } while (part != floors.records);
        owner.release_tails(PublishStage{}, floors.tails);
        owner.room_.tell(ctx, RoomCount::log_tails, ::fixy::bit_cast<uint64_t>(floors.tails));
    };
    // Counts the ops of a marker, or of the markers that waited for a publish, and tells
    // the marks that they looked at.  The count comes after the publish of each region in
    // front of them, because a flush returns at it.  It comes after the release of their
    // records too, so a caller that sees the count after a flush sees the tail: the build
    // stage stored the floors of a marker before it sent the marker on.  The bump's release
    // pairs with the foreground's acquire load.
    const auto count_marker = [&owner, &ctx, &release_copied_records](BgGraphCommit const& marker) noexcept {
        release_copied_records();
        // A later marker never looked at fewer marks.
        if (marker.looked_marks != 0) owner.settled_marks_.store_release(marker.looked_marks);
        (void)owner.total_processed.bump_by(PublishStage{}.prove_sole_writer<PublishStageTag>(), marker.commit_count);
        // The count comes first, and then the notify wakes each flush that parks, only
        // when the count reaches the target of the flushes (BackgroundThread::flush).
        // So a flush over many batches pays one wake.
        owner.notify_settled_flushes_(ctx);
        owner.room_.tell(ctx, RoomCount::processed_ops, owner.count_processed_ring_ops());
    };

    // Packs and publishes the parts of a build, or keeps them.
    //
    // The producer requested a reset at a point after the ops of this region, so the region
    // describes the shape that failed to replay.  Publishing it would hand that shape back to
    // a foreground that has already fallen back to recording.
    //
    // The stale check sits here rather than at the build stage, so it also catches a reset
    // requested while the build stage was mid-graph.  A request can come between this check
    // and the publication, so the foreground does the same check when it takes a region.
    const auto pack_parts = [&owner, &ctx, &dropped,
                             &keep_or_publish](BuiltRegion::Parts parts, StreamPoint reset_point,
                                               IterationDetector::ForwardOwner forward) noexcept {
        const bool is_stale = reset_point != owner.requested_reset();
        // A region with no room in the store gets no packing.
        const bool has_no_room = !is_stale && !owner.has_room_after_sweep_(PublishStage{});
        if (has_no_room) [[unlikely]]
            ++owner.regions_dropped_full_;
        if (is_stale || has_no_room) {
            dropped.fill(std::move(parts));
            return StageStep::Next;
        }
        return keep_or_publish(RegionPacker::start(ctx.cap().alloc, std::move(parts)), reset_point, forward);
    };

    // Publishes the last region again for an iteration that is equal to it.  A region that the
    // stage did not publish goes on from what the stage kept of it (DroppedRegion).
    const auto publish_repeated = [&owner, &ctx, &running, &dropped, &pack_parts, &publish_or_drop](
                                      StreamPoint reset_point, IterationDetector::ForwardOwner forward) noexcept {
        if (reset_point != owner.requested_reset()) return StageStep::Next;
        return dropped.take().match(
            [&running, &pack_parts, &publish_or_drop, reset_point, forward](DroppedRegion region) noexcept {
                return std::move(region).match(
                    [&pack_parts, reset_point, forward](BuiltRegion::Parts parts) noexcept {
                        return pack_parts(std::move(parts), reset_point, forward);
                    },
                    [&running, reset_point, forward](PlanPacking packing) noexcept {
                        running.fill(RunningPacking{
                            .packing = std::move(packing), .reset_point = reset_point, .forward = forward});
                        return StageStep::Pack;
                    },
                    [&publish_or_drop, reset_point, forward](PlannedRegion planned) noexcept {
                        return publish_or_drop(std::move(planned), reset_point, forward);
                    });
            },
            [&owner, &ctx, reset_point, forward]() noexcept {
                owner.publish_again_(ctx, PublishStage{}, reset_point, forward);
                return StageStep::Next;
            });
    };

    const auto publish_message = [&owner, &idle, &log_rest, &dropped, &pack_parts, &publish_repeated,
                                  &count_marker](::fixy::Box<BgGraphPublish> item) noexcept {
        idle.reset();
        log_rest.note_message();

        // The stage takes the message out of its Box, so it holds the message
        // alone.
        BgGraphPublish message = std::move(item).consume();
        const StreamPoint reset_point = message.reset_point;
        const IterationDetector::ForwardOwner forward = message.forward;
        const uint32_t rows = message.rows;

        return std::move(message.payload)
            .match(
                [&owner, &dropped, &pack_parts, reset_point, forward, rows](BuiltRegion::Parts parts) noexcept {
                    // The region is out of the channel, so its rows go back on each way
                    // out of this body (RegionRowLimit).  The build stage can wait for them.
                    owner.region_rows_.give_back(PublishStage{}, rows);
                    owner.build_park_.notify();
                    // The build stage left the region before this one, so its memory can go.
                    dropped = ::fixy::none;
                    owner.base_region_ = ::fixy::none;
                    return pack_parts(std::move(parts), reset_point, forward);
                },
                [&count_marker](BgGraphCommit commit) noexcept {
                    count_marker(commit);
                    return StageStep::Next;
                },
                [&publish_repeated, reset_point, forward](RepeatedRegion) noexcept {
                    return publish_repeated(reset_point, forward);
                });
    };
    const auto park = [](::fixy::concurrent::RingEmpty) noexcept { return StageStep::Park; };
    const auto end = [](::fixy::concurrent::StreamEnded) noexcept { return StageStep::End; };
    // The work on the memory of the metadata log.  The first run comes at the start of the
    // stage, and at the first start of the thread no record stands in the log.  The first time
    // that no work is left is the end of the first fill (flush).
    LogWork log_work = LogWork::provision;
    // A receive in the check of a park can take an item or the end of the
    // channel, and a turn with a packing in hand can take a region or the end.
    // The stage keeps it here, and the next turn with no packing handles it first.
    using Received = decltype(in.try_receive(ctx));
    detail::bg_pipeline::PublishHand<Received> hand{};
    // The check of a park, after the stage stores parked and runs the heavy
    // side of the fence (fixy/concurrent/ParkWord.h): an item or the end of
    // the input, floors that it did not release to, a posted owner job, or a tell
    // of the drain stage.  The build stage notifies the word after each push,
    // after its close and after it stored the floors of a work, the drain stage
    // after each tell, and a post after the post.  So
    // the stage cannot park while a cause of work waits, and each
    // later cause wakes it.  The stage ends only at the end of its input, so
    // the check does not read the stop: a stop reaches this stage as the close
    // of the build stage.  The check gets the consumer end of the input and not
    // the input, which also names the owner, and the owner holds borrows
    // (ParkPart of fixy/concurrent/ParkWord.h).
    auto const has_work = [&ctx, &stashed = hand.stashed, &floors = std::as_const(owner.copied_floors_),
                           &released = std::as_const(released), &tells_seen = std::as_const(tells_seen),
                           &log_tells = std::as_const(owner.log_tells_),
                           &mailbox = std::as_const(owner.owner_mailbox_)](decltype(in.inner_)& consumer) noexcept {
        Received received = consumer.try_receive(ctx);
        const bool is_item_or_end = !received.template is<::fixy::concurrent::RingEmpty>();
        // The step Park comes only from an empty channel, after the turn that took the stash.
        if (is_item_or_end) stashed.fill(std::move(received));
        const bool has_floors = floors.records() != released.records || floors.tails() != released.tails;
        const bool wants_pages = log_tells.load_acquire() != tells_seen;
        return is_item_or_end || has_floors || wants_pages || has_owner_job_(PublishStage{}, mailbox);
    };
    StageStep step = StageStep::Next;
    while (step != StageStep::End) {
        owner.serve_owner_mailbox_(PublishStage{});
        release_copied_records();
        if (log_work != LogWork::none) {
            // A turn after an empty receive has no other work, so its steps go on to the whole count.
            const bool is_idle = step == StageStep::Park;
            if (has_own_core || (is_idle && !owner.has_large_build_.load_acquire()))
                log_work = owner.step_meta_log(PublishStage{}, log_work,
                                               is_idle ? ProvisionerLoad::idle : ProvisionerLoad::busy);
            else if (is_idle)
                log_work = LogWork::none;
        }
        if (log_work == LogWork::none) owner.end_first_fill_(ctx);
        if (step == StageStep::Pack) {
            // A region or the end of the input that comes now stays in the stash.
            const bool goes_on = detail::take_packing_turn(ctx, in, waiting, hand.stashed, pack_on, count_marker);
            step = goes_on ? StageStep::Pack : StageStep::Next;
        } else {
            // The receive wakes the build stage when that stage waits for room.
            hand.received.fill(hand.stashed.is_some() ? hand.stashed.take().expect("the stage kept a receive")
                                                      : in.try_receive(ctx));
            step = hand.received.take().expect("the line above filled it").match(publish_message, park, end);
        }
        // Each message and each step of a packing ends a batch of the publish stage.
        detail::bg_pipeline::post_open_envelopes(ctx);
        // The purge takes its turn after a message, and not between two steps of a packing.
        if (step == StageStep::Next) static_cast<void>(purge.take(ctx));
        // A message ends a rest of the log.
        if (step != StageStep::Park && log_work == LogWork::give_back) log_work = LogWork::provision;
        // The drain stage tells also while this stage has work, packs a region or spins, and the
        // notify of such a tell finds no park.  So each turn of the loop reads the count, and a new
        // tell is a step of the provisioner.  A tell after this read keeps the stage from its park
        // (has_work).  A message alone is no step, because each step reads the head of the log, a
        // line that the producer writes at each op.
        if (const uint64_t tells = owner.log_tells_.load_acquire(); tells != tells_seen) {
            tells_seen = tells;
            log_work = LogWork::provision;
        }
        if (step == StageStep::Park && log_work == LogWork::none && !idle.spins(ctx)) {
            // A carried generation takes its next step at once, after one more
            // look at the input.  A park whose deadline passed already would
            // make a call of the kernel and wait for nothing.
            const ::foundation::os::Nanoseconds wait = purge.take(ctx);
            if (wait.raw() == 0) continue;
            // The park ends at the next step of the purge, so an idle process
            // returns its dirty chunks too.  The stage parks with a deadline also while
            // the host holds no dirty chunk.  A park with no deadline would
            // need a wake when the first chunk turns dirty, a futex wake on a
            // path of a free, which can run on the record thread, whose one
            // system call is the drain wake.  One timeout in each decay time of an
            // idle process costs less.  A failed read of the clock parks with no
            // deadline, and the next message wakes the stage.  The stage parks
            // with the end of its input in hand, so the park stays outside an
            // arm, which holds no linear value.
            //
            // The log comes to its rest at such a park too, because a wait lasts for at most
            // one decay time.  A program can record in a large build, which sends no message,
            // so no rest begins there.
            if (!owner.has_large_build_.load_acquire())
                for (::foundation::os::Nanoseconds const now : purge.time_of_turn())
                    if (log_rest.begins(now)) log_work = LogWork::give_back;
            if (log_work != LogWork::none) continue;
            ::fixy::Option<::fixy::futex::Deadline> deadline = purge.deadline_after(ctx, wait);
            if (deadline.is_some()) {
                static_cast<void>(owner.publish_park_.park_unless_until(
                    ctx, std::move(deadline).expect("the test above found a deadline"), has_work, in.inner_));
            } else {
                static_cast<void>(owner.publish_park_.park_unless(ctx, has_work, in.inner_));
            }
        }
    }
    // The build stage left its base before it closed the input.
    owner.base_region_ = ::fixy::none;
    // The sink takes each value at its first push.
    const bool is_taken = out.try_push(BgPipelineDone{});
    CRUCIBLE_FATAL_INVARIANT(is_taken);
    std::move(in).close(ctx);
}

CRUCIBLE_COLD void BackgroundThread::tell_refused_memory_() noexcept {
    if (has_told_refused_memory_.exchange_acq_rel(true)) return;
    ::fixy::report(::fixy::Sink::Err,
                   "[crucible] the host refused memory to the background pipeline, so an iteration gives no region.  A "
                   "later iteration can give it\n");
}

// The store comes before the two notifies, so a wait that reads the old count sleeps on a count
// of its events that the notify then moves (the protocol of fixy/concurrent/EventCount.h).
template <class Ctx>
CRUCIBLE_COLD void BackgroundThread::end_waits_at_refusal_(Ctx const& ctx) noexcept {
    static_cast<void>(intake_refusals_.fetch_add_acq_rel(1));
    processed_events_.notify_all(ctx);
    room_.tell_end(ctx);
    tell_refused_memory_();
}

// Only a Stopped handle calls this, and no pipeline runs while it lives, so
// the caller owns the state of the detect stage.
void BackgroundThread::set_numerics_(FoldableNumericsHash numerics) noexcept {
    numerics_ = numerics;
    detect_state_(DetectStage{}).stream_numerics = numerics;
    reset_.set_numerics(numerics);
}

// No destructor body runs before the members end, so thread_, the last
// member, stops and joins the pipeline thread while each other member is
// alive (the thread of an owner of fixy/os/OwnedThread.h).  The definition
// comes before start_(), so the door of the thread reads it as defaulted.
BackgroundThread::~BackgroundThread() = default;

::fixy::Result<::fixy::Unit, ::foundation::os::Errno> BackgroundThread::start_(::fixy::InitLoadCtx const& startup,
                                                                               PlanTarget const& target) {
    // The store comes before the thread starts, so a flush after this start
    // waits for the pipeline, and the thread stores stopped at its end.
    begin_pipeline_run_();
    global_schema_table.seal(startup);
    global_ckernel_table.seal(startup);
    rank_ = target.rank;
    world_size_ = target.world_size;
    device_capability_ = target.device_capability;
    // The start runs on the thread that records into the ring, so the CPU of
    // this read is the CPU of the producer.  The read gives the CPU of this
    // moment only: a producer with a wide mask can move later onto the CPU of
    // a stage, and no stage then leaves that CPU.  A CPU past the capacity of
    // a mask gives the empty mask.
    producer_cpus_ = ::foundation::algebra::lattices::AffinityMask{};
    for (::fixy::CpuIndex const cpu : ::fixy::sched::read_current_cpu(startup)) {
        producer_cpus_ =
            ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(::foundation::algebra::lattices::AffinityMask{});
        // The producer spins on the hot path, so its core is a spin core: the
        // claim keeps the pools of the process off it until the stop.
        ::fixy::FixedArray<::fixy::CpuIndex, 1> const spin_cpu{cpu};
        producer_claim_ = ::fixy::concurrent::process_cpu_claims()->claim_each(spin_cpu.view(), 1);
    }
    rearm_stop_();
    bool const is_first_start = !pipeline_state_.has_started;
    pipeline_state_.has_started = true;
    if (is_first_start) {
        // The first op of the ring owns the first record that the log has
        // not released.  A later start keeps the cursor, because the ring
        // keeps the ops that the last pipeline did not read.  The pipeline
        // thread starts below, so the start owns the state of the detect stage.
        DetectState& detect = detect_state_(DetectStage{});
        detect.meta_cursor = meta_log_->with_owner([](MetaLog const& log) noexcept { return log.total_released(); });
        // The same for the position of the first op in the ring and its
        // first tail.
        detect.trace_cursor =
            TracePosition{ring_->with_owner([](TraceRing const& ring) noexcept { return ring.total_consumed(); })};
        detect.tail_cursor = meta_log_->with_owner([](MetaLog const& log) noexcept { return log.tails_released(); });
    }
    // The lambda is the entry of the pipeline thread, so it takes the
    // background context of that thread from the door.  It borrows this
    // object through the door, which keeps the thread in thread_.  The
    // thread takes its name at its start.
    start_report_.rearm();
    ::fixy::Result<::fixy::Unit, ::foundation::os::Errno> started =
        ::fixy::thread::mint_owner_thread<&BackgroundThread::thread_, &BackgroundThread::request_stop_>(
            startup, ::fixy::thread::ThreadOptions{.name = pipeline_thread_name}, *this,
            [](BackgroundThread& owner) noexcept {
                const PipelineCtx ctx{
                    ::foundation::effects::host::BackgroundOwner::mint_background_context<PipelineThread>()};
                if (owner.start_report_.keep_to_the_end(ctx)) owner.run_pipeline_(ctx);
                owner.end_pipeline_run_(ctx);
            });
    if (started.is_ok()) started = start_report_.wait(startup);
    if (started.is_err()) {
        // The join ends a pipeline thread that told its refusal.
        stop_();
        pipeline_run_.store_release(PipelineRun::stopped);
    }
    return started;
}

void BackgroundThread::stop_() {
    thread_.stop_and_join();
    // The stop ends the claim of the core of the producer, so a pool can take
    // that core again.
    producer_claim_ = ::fixy::concurrent::CpuSetClaim::none();
}

StartedBackgroundThread::StartedBackgroundThread(::fixy::InitLoadCtx const& startup,
                                                 ::foundation::effects::Alloc allocation,
                                                 BackgroundThread::TraceRingSide& ring_side,
                                                 BackgroundThread::MetaLogSide& meta_log_side,
                                                 BackgroundThread::Setup const& setup, FoldableNumericsHash numerics,
                                                 BackgroundThread::PlanTarget const& target,
                                                 TraceScratch::Backing&& scratch, ::fixy::TakeNote& note)
    : thread_{BackgroundThreadKey{}, allocation, ring_side, meta_log_side, setup, std::move(scratch), note} {
    if (note.refusal().is_some()) return;
    // The brand of the two handles of the start, which end with this body.
    struct StartScope final {};
    BackgroundThread::Stopped<StartScope> stopped{BackgroundThreadKey{}, thread_};
    stopped.set_numerics(numerics);
    start_refusal_ = std::move(stopped).try_start(startup, target).err();
}

void BackgroundThread::run_pipeline_(PipelineCtx const& ctx) noexcept {
    namespace perm = ::foundation::permissions;

    // Channel flow is
    //   Start → DrainTraceRing → TraceBatch → DetectIteration →
    //          BuildWork → BuildTrace → GraphPublish → MakeRegion → Sink
    // Each adjacent pair is one typed channel, and each stage's
    // permission proof comes from splitting a fresh root permission for
    // its channel.  The root carries the brand that the channel names.
    Pipeline::TraceBatchChannel trace_batches;
    Pipeline::BuildWorkChannel build_work;
    Pipeline::GraphPublishChannel graph_publish;

    Pipeline::StartChannel start;

    // The stages, the pipeline and its run.  The body of the innermost frame
    // below calls it with the handle of each end of each channel.  Each
    // handle carries the scope brand of its frame, so the stages are
    // templates over the types of the handles.
    auto const run_stages = [this, &ctx](auto start_prod, auto start_end, auto trace_prod, auto trace_end,
                                         auto build_prod, auto build_end, auto publish_prod,
                                         auto publish_end) noexcept {
        using detail::bg_pipeline::StageInput;
        auto start_cons = StageInput<decltype(start_end)>{std::move(start_end), *this};
        auto trace_cons = StageInput<decltype(trace_end)>{std::move(trace_end), *this};
        auto build_cons = StageInput<decltype(build_end)>{std::move(build_end), *this};
        auto publish_cons = StageInput<decltype(publish_end)>{std::move(publish_end), *this};

        start_prod.try_push(ctx, BgPipelineStart{}).expect("the start channel holds the start signal of one run");
        std::move(start_prod).close(ctx);
        auto drain_stage =
            ::fixy::concurrent::mint_stage<&Pipeline::DrainTraceRingFn<decltype(start_cons), decltype(trace_prod)>>(
                ctx, std::move(start_cons), std::move(trace_prod));
        auto detect_stage =
            ::fixy::concurrent::mint_stage<&Pipeline::DetectIterationFn<decltype(trace_cons), decltype(build_prod)>>(
                ctx, std::move(trace_cons), std::move(build_prod));
        auto build_stage =
            ::fixy::concurrent::mint_stage<&Pipeline::BuildTraceFn<decltype(build_cons), decltype(publish_prod)>>(
                ctx, std::move(build_cons), std::move(publish_prod));
        auto publish_stage = ::fixy::concurrent::mint_stage<&Pipeline::MakeRegionFn<decltype(publish_cons)>>(
            ctx, std::move(publish_cons), Pipeline::BgSinkProducerHandle{});

        auto pipeline = ::fixy::concurrent::mint_pipeline(ctx, std::move(drain_stage), std::move(detect_stage),
                                                          std::move(build_stage), std::move(publish_stage));

        // The loop of the Vigil over the graph of the pipeline, in its three
        // arms (the loop of the Vigil).  The doors run at compile time.
        namespace cc = ::fixy::concurrent;
        namespace loop = detail::bg_pipeline;
        using graph = cc::pipeline_graph_t<decltype(pipeline)>;
        // The marked system of the graph is live.  Its input end is the start
        // signal, and its output end is the sink, which holds no message.
        static_assert([] consteval noexcept {
            constexpr auto marked = cc::marked_system_of_stage_graph<graph>();
            return ::foundation::algebra::net::check_liveness(marked).is_admitted()
                && marked.channels[3].capacity == Pipeline::StartChannel::channel_capacity
                && marked.channels[4].capacity == 0;
        }());
        // The cells of the loop around the stages.  Each one takes its room from the type that holds
        // its contents.  The ring holds ops, and the mailbox one job, whose poster waits for a free
        // slot.  The three counts hold each step: a place is a value that the count did not reach, so
        // a send never waits there.  The store of the done flag waits for nothing either, and a second
        // one would replace the first.  The door finds the order that prevents it: the foreground reads
        // the flag of a job before it posts the next job.
        using ring = cc::LoopCell<loop::RingCell, TraceRing>;
        using processed_count = cc::LoopCell<loop::ProcessedCountCell, TotalProcessedCell>;
        using owner_mailbox = cc::LoopCell<loop::OwnerMailboxCell, JobLink>;
        using job_done = cc::LoopCell<loop::JobDoneCell, decltype(OwnerJob::done)>;
        using work_room = cc::LoopCell<WorkRowLimit, decltype(rows_in_flight_)>;
        using region_room = cc::LoopCell<RegionRowLimit, decltype(region_rows_)>;
        using drain_process = cc::LoopProcess<loop::DrainName, cc::ReceivesOn<ring>, cc::StageEdges<graph, 0>>;
        using detect_process = cc::LoopProcess<loop::DetectName, cc::StageEdges<graph, 1>, cc::ReceivesOn<work_room>>;
        using build_process = cc::LoopProcess<loop::BuildName, cc::StageEdges<graph, 2>, cc::SendsOn<work_room>,
                                              cc::ReceivesOn<region_room>>;
        using job_foreground = cc::LoopProcess<loop::ForegroundName, cc::SendsOn<ring>, cc::SendsOn<owner_mailbox>,
                                               cc::ReceivesOn<job_done>, cc::ReceivesOn<processed_count>>;
        using flush_arm =
            cc::StageLoop<cc::LoopProcess<loop::ForegroundName, cc::SendsOn<ring>, cc::ReceivesOn<processed_count>>,
                          drain_process, detect_process, build_process,
                          cc::LoopProcess<loop::PublishName, cc::StageEdges<graph, 3>, cc::SendsOn<region_room>,
                                          cc::SendsOn<processed_count>>>;
        using job_arm = cc::StageLoop<
            job_foreground, drain_process, detect_process, build_process,
            cc::LoopProcess<loop::PublishName, cc::ReceivesOn<owner_mailbox>, cc::SendsOn<job_done>,
                            cc::StageEdges<graph, 3>, cc::SendsOn<region_room>, cc::SendsOn<processed_count>>>;
        using late_job_arm = cc::StageLoop<
            job_foreground, drain_process, detect_process, build_process,
            cc::LoopProcess<loop::PublishName, cc::StageEdges<graph, 3>, cc::SendsOn<region_room>,
                            cc::SendsOn<processed_count>, cc::ReceivesOn<owner_mailbox>, cc::SendsOn<job_done>>>;
        cc::ensure_arms_live<flush_arm, job_arm, late_job_arm>();
        // The channels of the flush arm are the ring, the count, the three
        // channels between the stages, and the room of the works and of the
        // regions.  Each one counts with the sure room of its type.
        static_assert([] consteval noexcept {
            constexpr auto marked = cc::marked_system_of_loop<flush_arm>();
            return marked.channels[0].capacity == TraceRing::CAPACITY && marked.channels[1].capacity == ~uint32_t{0}
                && marked.channels[2].capacity == Pipeline::TraceBatchChannel::channel_capacity
                && marked.channels[3].capacity == Pipeline::BuildWorkChannel::channel_capacity
                && marked.channels[4].capacity == ~uint32_t{0}
                && marked.channels[5].capacity == Pipeline::GraphPublishChannel::channel_capacity
                && marked.channels[6].capacity == ~uint32_t{0};
        }());
        static_assert(owner_mailbox::sure_room == 1 && job_done::kept_contents == 1);

        // No stage pins to the CPU of the producer.  The stages spin only on
        // reserved cores of the process, one for each stage, because a stage
        // on a CPU that other processes share would spin on their time.  The
        // answer of the spin goes out before the stage threads start, so each
        // stage reads it.
        can_stages_spin_.store_release(decltype(pipeline)::has_reserved_core_for_each_stage(ctx, producer_cpus_));
        has_core_for_each_stage_.store_release(decltype(pipeline)::has_core_for_each_stage(ctx, producer_cpus_));

        // The run tells the start when each stage thread runs, or the error
        // number of the first one that did not start (start_report_).  Each
        // stage thread takes its name at its start.
        typename decltype(pipeline)::thread_names_type const stage_names{drain_thread_name, detect_thread_name,
                                                                         build_thread_name, publish_thread_name};
        // Behind the tell, this thread only waits for the end of the stages.  So it
        // registers the process for the barrier of the ring, which can wait for each
        // CPU of the host, and the start of the owner does not wait for it
        // (TraceRing::make_late_park_seed).  The stages run in that time, and the
        // drain stage parks with a deadline.  A kernel that refuses the registration
        // leaves the drain stage with such parks.  A stop joins this thread, so it
        // waits for the end of a registration that runs.
        std::move(pipeline)
            .run_avoiding(ctx, producer_cpus_, stage_names,
                          [&report = start_report_, &ctx]() noexcept {
                              report.tell_started(ctx);
                              static_cast<void>(::fixy::membarrier::mint_expedited_barrier(ctx).is_ok());
                          })
            .match([](::fixy::Unit /*ran*/) noexcept {},
                   [&report = start_report_, &ctx](::foundation::os::Errno error) noexcept {
                       report.tell_refused(ctx, error);
                   });
    };

    // A frame door of each channel opens its two ends and gives them to its
    // body (the frame doors of fixy/concurrent/PermissionedChannel.h).  The
    // stages, the pipeline and its run live in the innermost body, so each
    // stage joins inside the frame of each channel, and each handle ends
    // before its channel.  Each body splits the root of the next channel,
    // and each inner body takes the handles of the outer frames by move.
    namespace cc = ::fixy::concurrent;
    auto [start_prod_perm, start_cons_perm] =
        perm::mint_permission_split<typename Pipeline::StartChannel::producer_tag,
                                    typename Pipeline::StartChannel::consumer_tag>(detail::bg_pipeline::start_root());
    cc::with_ends(
        start, std::move(start_prod_perm), std::move(start_cons_perm), [&](auto start_prod, auto start_end) noexcept {
            auto [trace_prod_perm, trace_cons_perm] =
                perm::mint_permission_split<typename Pipeline::TraceBatchChannel::producer_tag,
                                            typename Pipeline::TraceBatchChannel::consumer_tag>(
                    detail::bg_pipeline::trace_batch_root());
            cc::with_ends(
                trace_batches, std::move(trace_prod_perm), std::move(trace_cons_perm),
                [&, start_prod = std::move(start_prod),
                 start_end = std::move(start_end)](auto trace_prod, auto trace_end) mutable noexcept {
                    auto [build_prod_perm, build_cons_perm] =
                        perm::mint_permission_split<typename Pipeline::BuildWorkChannel::producer_tag,
                                                    typename Pipeline::BuildWorkChannel::consumer_tag>(
                            detail::bg_pipeline::build_work_root());
                    cc::with_ends(
                        build_work, std::move(build_prod_perm), std::move(build_cons_perm),
                        [&, start_prod = std::move(start_prod), start_end = std::move(start_end),
                         trace_prod = std::move(trace_prod),
                         trace_end = std::move(trace_end)](auto build_prod, auto build_end) mutable noexcept {
                            auto [publish_prod_perm, publish_cons_perm] =
                                perm::mint_permission_split<typename Pipeline::GraphPublishChannel::producer_tag,
                                                            typename Pipeline::GraphPublishChannel::consumer_tag>(
                                    detail::bg_pipeline::graph_publish_root());
                            cc::with_ends(graph_publish, std::move(publish_prod_perm), std::move(publish_cons_perm),
                                          [&, start_prod = std::move(start_prod), start_end = std::move(start_end),
                                           trace_prod = std::move(trace_prod), trace_end = std::move(trace_end),
                                           build_prod = std::move(build_prod), build_end = std::move(build_end)](
                                              auto publish_prod, auto publish_end) mutable noexcept {
                                              run_stages(std::move(start_prod), std::move(start_end),
                                                         std::move(trace_prod), std::move(trace_end),
                                                         std::move(build_prod), std::move(build_end),
                                                         std::move(publish_prod), std::move(publish_end));
                                          });
                        });
                });
        });
}

}  // namespace crucible
