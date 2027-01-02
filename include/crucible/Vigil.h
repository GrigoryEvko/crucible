#pragma once

// The single orchestration point, owning every runtime component: the SPSC
// ring, the tensor metadata log, the background thread that drains them, the
// per-iteration transaction log, and optionally the content-addressed store.
//
// Three operational modes:
//   RECORDING  the adapter dispatches ops normally and records each one
//   COMPILED   an active region is live and replay drives execution
//   DIVERGED   a transient replay status; the persistent mode falls back to
//              RECORDING once divergence is handled
//
// An observer reads the mode through mode().  The foreground dispatch path
// reads the status flag directly.
//
// The order of the members keeps the end of a Vigil safe.  bg_ stands last, so
// it ends first and joins the background thread before each member that the
// thread uses ends.  check_end_order of foundation/core/EndOrder.h reads that
// order from the class, in the check file of this header.
//
// All live Vigils of a process share one foreground thread.  The schema
// table and the kernel table are global, and each has one writer: the
// foreground thread.  A Vigil claims the thread that first asks it for a
// producer context.  A thread that claims a second Vigil while a different
// thread holds a live claim ends the process (ProducerClaim in
// foundation/effects/Ctx.h).  After every claim is gone, another thread can
// claim.

#include <crucible/BackgroundThread.h>
#include <crucible/CrucibleContext.h>
#include <crucible/ForegroundCtx.h>
#include <crucible/HeldRegionWords.h>
#include <crucible/HeldRegions.h>
#include <crucible/IterationDetector.h>
#include <crucible/LoadError.h>
#include <crucible/MetaLog.h>
#include <crucible/MerkleDag.h>
#include <crucible/PublicationSlot.h>
#include <crucible/RecordPauses.h>
#include <crucible/RegionCache.h>
#include <crucible/SchemaTable.h>
#include <crucible/TraceRing.h>
#include <crucible/Transaction.h>
#include <crucible/ValidatedOp.h>
#include <crucible/VigilRecorder.h>
#include <crucible/cipher/SessionPersistenceSurface.h>
#include <crucible/cipher/StoreError.h>
#include <crucible/cipher/StoreOpenError.h>
#include <crucible/perf/LoadOptions.h>
#include <crucible/warden/Policy.h>
#include <crucible/warden/ThreadFolder.h>
#include <crucible/warden/WatchdogVerdict.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/ScopedView.h>
#include <fixy/Stale.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/os/DirectoryLock.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Process.h>
#include <fixy/session/VigilModeCell.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Oracle.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/Mix.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>  // std::move, std::forward

// A Box holds the watchdog, so this header only declares it.  src/Vigil.cpp
// includes its header, and it defines each special member of Vigil that makes or
// ends a Box.
namespace crucible::warden {
class DeadlineWatchdog;
}  // namespace crucible::warden

namespace crucible {

// The two sides of the trace ring of a Vigil: the proof of the record path
// (RecordProof of crucible/ForegroundCtx.h), which only the producer claim of
// the Vigils makes, opens the producer side, and the proof of the drain stage
// of the background thread opens the consumer side.
struct VigilRingSides final {
    using producer_proof = RecordProof;
    using consumer_proof = BackgroundThread::DrainStage;
};

// The two sides of the metadata log of a Vigil: the proof of the record path
// opens the producer side, and the proof of the publish stage, which releases
// the records, opens the consumer side.
struct VigilLogSides final {
    using producer_proof = RecordProof;
    using consumer_proof = BackgroundThread::PublishStage;
};

// The role of the writer of the mode of a Vigil (Vigil::ReplayState).
struct ModeWriterRole final {};

// The proof that its holder is the thread that publishes the mode of a Vigil.
// The producer claim of the Vigils makes it from the foreground context, as it
// makes the proof of the record path.  The two proofs are two types, so a
// proof of the record path opens no write of the mode.
using ModeProof = ::foundation::SoleWriterProof<::foundation::effects::host::ProducerClaim<Vigil>, ModeWriterRole>;

// The part of a publication that belongs to the iteration and not to its region
// (BackgroundThread::PublishedRegion).
struct PublicationTerms final {
    StreamPoint reset_point{};
    IterationDetector::ForwardOwner forward{};
    uint32_t pad = 0;
};

// The types of the publication slot of a Vigil (crucible/PublicationSlot.h).
struct VigilPublicationParts final {
    using Stage = BackgroundThread::PublishStage;
    using Stored = BackgroundThread::StoredRegion;
    using Terms = PublicationTerms;
};

// The context that starts a Vigil: the startup load context of the init door.
// The start seals the schema table and the kernel table, which spins (Div), a
// store flushes its objects (Block), and the background thread starts under
// the Init atom.  A hot foreground context and a background context start no
// Vigil.
template <class Ctx>
concept CtxFitsVigil = ::foundation::effects::IsCtx<Ctx> && std::same_as<Ctx, ::fixy::InitLoadCtx>;

// The reason that Vigil::persist asks its store for nothing.
enum class VigilPersistRefusal : std::uint8_t {
    // The Vigil has no store (has_store).
    no_store,
    // No region is active.
    no_region,
};

// The text of a reason, for a report to a person.
[[nodiscard]] constexpr ::fixy::TextView vigil_persist_refusal_text(VigilPersistRefusal reason) noexcept {
    switch (reason) {
        case VigilPersistRefusal::no_store:
            return ::fixy::TextView{"the Vigil has no store"};
        case VigilPersistRefusal::no_region:
            return ::fixy::TextView{"no region is active"};
        default:
            ::fixy::unreachable();
    }
}

// The reason that Vigil::persist commits no region: a refusal of the Vigil, the error of
// the store of the region, or the error of its commit.
using VigilPersistError = ::fixy::OneOf<VigilPersistRefusal, StoreError, StoreCommitError>;

// What the host refused to a Vigil (mint_boxed_vigil).
enum class VigilRefusal : uint8_t {
    // A thread of the background pipeline.
    no_thread,
    // The memory of the ring, of the Vigil or of one of its tables.
    no_memory,
};

// The producer claim, the stack of the record slots and the nest of an op stand in the
// base class VigilRecorder, which a recording kernel reads with no other part of a Vigil.
class Vigil : public VigilRecorder {
public:
    // The mode type lives in a smaller header, so an observer names it
    // without this header's whole dependency closure.
    //
    // A monotonic wrapper would be wrong for the mode: the lifecycle is
    // deliberately cyclic, running RECORDING to COMPILED and back to
    // RECORDING after a divergence.  ReplayState keeps the atomic private and
    // performs only these two transitions.
    //
    // Only the foreground publishes a mode, in the call that activates or
    // deactivates the replay context, and each write takes the proof of the
    // producer claim (ModeProof).  A session over the mode would drive those
    // transitions, so Vigil hands out no session handle.  An observer reads
    // mode().
    //
    // The pending region uses a latest-wins publication slot rather than a
    // publish-once cell for the same reason: divergence recovery publishes
    // several regions over one process lifetime.
    using Mode = ::fixy::session::vigil_mode::Mode;

    // The root of the store of a Vigil: the borrow of the root set that holds
    // it, and the key of the root in that set, with each right of a
    // directory.  The owner of the Vigil plans the root with add_made of
    // fixy/os/Fs.h, so the mint of the set makes it.  The Vigil holds the
    // borrow for its life, so the set outlives the Vigil.
    struct CipherRoot {
        ::foundation::os::RootSetRef roots;
        ::fixy::fs::RootKey<::fixy::fs::directory_rights> key;
        // Who keeps the owners out of the root that its lock does not see
        // (LockReach of fixy/os/DirectoryLock.h).  Put the root of a container on
        // a volume: the lock does not see a second overlay on the layer of the
        // container.
        ::fixy::fs::LockReach reach = ::fixy::fs::LockReach::local_file_system;
    };

    struct Config {
        int32_t rank = -1;
        int32_t world_size = 0;
        uint64_t device_capability = 0;
        // The root of the store.  No root gives no store.
        ::fixy::Option<CipherRoot> cipher_root{};

        // The numerics policy of the run, fixed for the life of the Vigil,
        // and the eager word that the front end read at the attach.  The
        // hash of each region folds the two (compute_numerics_hash).
        NumericsPolicy numerics{};
        EagerNumerics eager{};

        // The limits of the memory of the background pipeline: the bytes that
        // each scratch arena keeps after an epoch, the regions of the region
        // store and the regions of the uncompiled queue.  PipelineLimits
        // states what each limit refuses.
        PipelineLimits limits{};

        // The bytes of the records of the metadata log.  The log holds the
        // largest power of two of records that fits them (MetaLog::
        // capacity_of).  A log with no room for an op pauses the program
        // (longest_pause), and meta_log_figures counts each op that the log refused
        // for good.
        ::fixy::ByteCount meta_log_budget = MetaLog::DEFAULT_BUDGET;

        // The longest pause of the program at a full buffer of the recording
        // (crucible/RecordPauses.h).  The program sleeps until the background gives
        // room, so the recording loses no op.  Zero permits no pause: the recording then
        // leaves out whole iterations of the marks (can_hold_ops), and it goes on without
        // each op that finds a full buffer.
        RecordPauses::Time longest_pause = RecordPauses::kPresetLongest;

        // The directory of the host profiles, from which the first Vigil of
        // the process reads the profile of its host (load_host_topology of
        // fixy/concurrent/ParallelismRule.h).  The default is no directory:
        // the Vigil then reads no profile, and the host keeps the defaults
        // of its facts.  The base computes no path of the cache of a user.
        // The vessel gives the directory of the user from Python.
        ::fixy::Option<::fixy::topology::ProfileDirectory> host_profiles{};

        // The options of a load of the senses that the front end gives.  They
        // have no reader: the Vigil loads no sense, so a value here changes
        // nothing.
        ::crucible::perf::LoadOptions perf{};

        // What the replay of the Vigil is for, fixed for its life.  A Vigil that computes
        // from the plans of its regions compares each tensor of an op that replays, and its
        // context gives the proof that opens the bytes of a plan (ReplayUse of
        // crucible/CrucibleContext.h).  A Vigil that only follows the front end pays nothing.
        ReplayUse replay_use = ReplayUse::follow;
    };

    // Consecutive op matches required to confirm an iteration boundary
    // before the replay context activates.  It equals the iteration
    // detector's signature length.
    static constexpr uint32_t ALIGNMENT_K = 5;
    // The static_assert below holds the equality above.  The detector
    // reports a boundary after K matching ops, and alignment then walks
    // exactly that many entries of the published region to find where the
    // boundary fell.  Raise one without the other and alignment lands on the
    // wrong op of every iteration.
    static_assert(ALIGNMENT_K == IterationDetector::K,
                  "Vigil::ALIGNMENT_K must equal IterationDetector::K.  Alignment replays the same "
                  "window the detector matched on, so the two lengths are one constant.");

    // Structural upper bound on the value alignment_pos_ can hold.
    // try_align_ advances it toward min(region->num_ops, ALIGNMENT_K).  The
    // increment that reaches that threshold also clears pending_activation_,
    // so no further increment happens, and the next consumed region resets
    // the position to zero.  No path stores more than ALIGNMENT_K.
    //
    // These two are public so the negative-compile fixtures can construct
    // out-of-range values in a constant expression and fire the contract.
    static constexpr uint8_t ALIGNMENT_POS_MAX = static_cast<uint8_t>(ALIGNMENT_K);
    static_assert(ALIGNMENT_K <= UINT8_MAX, "ALIGNMENT_POS_MAX must fit in uint8_t.  Widen AlignmentPos's "
                                            "underlying type if ALIGNMENT_K is raised past 255.");
    using AlignmentPos = ::fixy::Refined<::fixy::bounded_above<ALIGNMENT_POS_MAX>, uint8_t>;

    // The one door to an alignment position.  The bound is checked here, at
    // compile time for a constant and at run time otherwise.
    [[nodiscard]] static constexpr AlignmentPos alignment_pos_at(uint8_t pos) noexcept {
        return ::fixy::mint_refined<::fixy::bounded_above<ALIGNMENT_POS_MAX>>(pos);
    }

    // The most ops that an alignment against a region of region_ops ops reads
    // before it ends with no match.  A stream that holds the region repeats
    // it, so the head of the region starts within one period after any op,
    // and its K ops complete the match.  An alignment that reads one period
    // and K ops with no match is in a stream that does not hold the region.
    // try_align_ then ends the wait, and the ops go to the ring again.
    [[nodiscard]] static constexpr uint32_t alignment_bound(uint32_t region_ops) noexcept {
        return ::fixy::saturating_add(region_ops, ALIGNMENT_K);
    }

    // The constructors, the destructor and flush have no cold attribute.  A
    // call to a cold function on each path makes GCC compile the caller as
    // an unlikely function.  A hot dispatch loop in that caller then
    // compiles for size.

private:
    // Makes the ring and the metadata log, opens the store when the
    // configuration names a path, loads the watchdog when the mint gives its
    // policy, and starts the background thread.  A store that does not open
    // gives a report of the reason and a Vigil with no store, and has_store
    // tells the caller.  The body is in src/Vigil.cpp, so a translation unit
    // that makes a Vigil compiles no part of the background pipeline.
    //
    // The constructor is private, and only the mints below the class are its
    // friends.  So each Vigil comes from the startup load context of a
    // caller, which the start of the background thread, the seals and the
    // store need.  The transaction log reads no clock and takes no context.
    //
    // The host can refuse the memory of a table or a thread of the background
    // pipeline.  A mint that gives the Vigil in place cannot give an error, so the
    // constructor then ends the process.  mint_boxed_vigil reads the refusal and
    // ends the Vigil.  So a caller holds only a whole Vigil whose pipeline runs,
    // and no member of the class tells a caller about a refusal.  The mint takes the
    // Parts before the Vigil, and refused_takes_ keeps the refusals of the tables
    // that the constructor builds.
    enum class OnRefusal : uint8_t {
        end_the_process,
        keep_for_the_mint,
    };
    //
    // The start of the watchdog holds the borrow of the root set beneath which
    // its counter opens the folder of the threads, the policy, and that folder.
    // The construction consumes it, so the Vigil holds no borrow of that set.
    struct WatchdogStart {
        ::foundation::os::RootSetRef roots;
        warden::Policy policy;
        warden::ThreadFolder threads;
    };
    // The parts that a mint takes from the host before the Vigil, in the order of the
    // members: the ring, the metadata log, and the memory of the scratch of the build
    // stage.  The scratch takes the most address space, about 1 GiB.
    struct Parts {
        ::fixy::Box<TraceRing, ::fixy::HandedOn> ring;
        ::fixy::Box<MetaLog, ::fixy::HandedOn> log;
        TraceScratch::Backing scratch;
    };
    Vigil(Config cfg, ::fixy::InitLoadCtx const& startup, Parts parts, ::fixy::Option<WatchdogStart> watchdog,
          OnRefusal on_refusal) noexcept;

    // The parts of a Vigil whose metadata log has the budget, or no_memory when the host
    // refuses one of them.  build_parts_ gives the same parts to a mint that ends the
    // process on a refusal.
    [[nodiscard]] static ::fixy::Result<Parts, VigilRefusal> try_build_parts_(::fixy::InitLoadCtx const& startup,
                                                                              ::fixy::ByteCount log_budget) noexcept;
    [[nodiscard]] static Parts build_parts_(::fixy::InitLoadCtx const& startup, ::fixy::ByteCount log_budget) noexcept;

    // The body of mint_boxed_vigil, in src/VigilMint.cpp, so a front end compiles no part of
    // the ring.
    [[nodiscard]] static ::fixy::Result<::fixy::Box<Vigil>, VigilRefusal>
    build_boxed_(::fixy::InitLoadCtx const& startup, Config&& config) noexcept;

    // What the host refused to this Vigil, for mint_boxed_vigil alone.  A refused table
    // comes first, because no thread starts after it.
    [[nodiscard]] ::fixy::Option<VigilRefusal> refusal_() const noexcept {
        if (refused_takes_.refusal().is_some()) return ::fixy::some(VigilRefusal::no_memory);
        if (bg_.start_refusal_.is_some()) return ::fixy::some(VigilRefusal::no_thread);
        return ::fixy::none;
    }

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsVigil<Ctx>
    friend auto mint_vigil(Ctx const& startup, Config&& config) noexcept -> Vigil;

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsVigil<Ctx>
    friend auto mint_boxed_vigil(Ctx const& startup, Config&& config) noexcept
        -> ::fixy::Result<::fixy::Box<Vigil>, VigilRefusal>;

    template <::foundation::effects::IsCtx Ctx>
        requires CtxFitsVigil<Ctx>
    friend auto mint_vigil_with_deadline_watchdog(Ctx const& startup, Config&& config,
                                                  ::foundation::os::RootSetRef const& roots, warden::Policy policy,
                                                  warden::ThreadFolder const& threads) noexcept -> Vigil;

public:
    // src/Vigil.cpp defines it.  The destruction order of the members is
    // the reverse of their declaration order, and bg_ joins the background
    // thread first.
    ~Vigil();

    // The Refs of bg_ name the consumer sides of ring_ and meta_log_ of this
    // Vigil.  A Ref to a member of the same object is sound only while that
    // object stays at its address, so a Vigil has no copy and no move.
    Vigil(const Vigil&) = delete("the Refs of bg_ name the sides of ring_ and meta_log_ of this Vigil, so a Vigil "
                                 "has no copy");
    Vigil& operator=(const Vigil&) = delete("the Refs of bg_ name the sides of ring_ and meta_log_ of this Vigil, "
                                            "so a Vigil has no copy");
    Vigil(Vigil&&) = delete("the Refs of bg_ name the sides of ring_ and meta_log_ at the address of this Vigil, so "
                            "a Vigil has no move");
    Vigil& operator=(Vigil&&) = delete("the Refs of bg_ name the sides of ring_ and meta_log_ at the address of this "
                                       "Vigil, so a Vigil has no move");

    // Reserves a ring slot, appends the tensor metadata, and then commits an
    // op fingerprint to the slot (try_record of crucible/ValidatedOp.h).  Returns false when the ring
    // is full, in which case the op is dropped and the next iteration
    // re-records everything.  A full metadata log gives the op no records.
    //
    // The records of the op are the inputs and then the outputs of the
    // entry, and the build reads that many records for the op.
    // The doors to a ValidatedOp give no op whose count of records disagrees
    // with the entry: mint_validated_op refuses it, and with_recorded_op
    // writes the counts of the entry from the counts that cut the records.
    //
    // This is a producer entry point in its own right, not a helper of
    // dispatch_op, so it carries the same thread gate.  Without one, a
    // caller that reaches the ring through here from a second thread gets
    // the torn append dispatch_op refuses, and the two entry points state
    // different ownership rules for one ring.
    //
    // A caller that names no depth records an op that no recorded op runs.
    // The record stack notes the op (OpRecordStack::note_given), as for
    // dispatch_op.
    [[nodiscard, gnu::hot]] CRUCIBLE_INLINE bool record_op(const ValidatedOp& op, ScopeHash scope_hash = {},
                                                           CallsiteHash callsite_hash = {}, OpDepth depth = {}) {
        const VigilFgCtx fg = assert_producer_thread_();
        op_record_stack_.note_given(depth);
        if (op_record_stack_.has_live_tail()) [[unlikely]]
            return record_live_tail_(fg, op, scope_hash, callsite_hash, depth);
        return record_proven_(fg, op, scope_hash, callsite_hash, depth);
    }

    // Called once per op by the adapter.  A RECORD action means the caller
    // executes eagerly and the op has been recorded; a COMPILED action means
    // the outputs are already allocated and reachable through
    // resolve_slot_address.
    //
    // Only the replay of an op lives inline here.  The record of an op
    // (record_dispatched_), the recovery from a divergence, the activation of a
    // pending region and the alignment are calls of their own.  So a replay
    // saves no register for them.
    //
    // The depth is the nesting depth of the op (OpDepth).  A replay reads no
    // depth: the cursor walks the ops in the order that they arrive, and a
    // recording gives that order.
    [[nodiscard, gnu::hot, gnu::flatten]] CRUCIBLE_INLINE DispatchResult dispatch_op(const ValidatedOp& op,
                                                                                     ScopeHash scope_hash = {},
                                                                                     CallsiteHash callsite_hash = {},
                                                                                     OpDepth depth = {}) {
        // Armed in every build mode, release included. The ring behind this
        // call is single-producer: two threads appending concurrently claim
        // the same slot, and the second overwrites the first with no
        // diagnostic. A backward pass under a foreign runtime dispatches
        // part of its operations on a worker thread of its own by default,
        // so this is reachable from a first run rather than from a rewrite.
        //
        // The cost is a relaxed load and a comparison on a path that already
        // writes a full cache line and issues two release stores.
        //
        // The torch adapter records and replays its backward windows on one
        // producer.  The gate stays armed in release for two reasons:
        //
        //  - The first call is the claim. is_producer_thread() reads the
        //    claimed id. With the gate compiled out, no thread is ever
        //    claimed and that question answers true on every thread.
        //  - A caller that holds a Vigil and no handle asks nothing before
        //    this call, so the gate is its only guard. The kernels, the
        //    boxed fallback and the C entries of the vessel ask the table of
        //    the handles first (vessel/torch/vigil_handles.h).
        //
        // The gate returns the context of this Vigil's claim, which the record
        // path takes.  It is the one check of the thread on each path of the
        // dispatch: the replay below opens the context, which this Vigil
        // holds, and checks the thread no second time.
        return dispatch_held_(assert_producer_thread_(), op, scope_hash, callsite_hash, depth);
    }

    // The dispatch of the op of an open nest: dispatch_op of the Vigil of the
    // nest, at the depth of the nest.  The door of the nest checked the thread,
    // and the nest is the proof of that check (VigilOpNest of
    // crucible/VigilRecorder.h), so this door checks the thread no second time.
    [[nodiscard, gnu::hot, gnu::flatten]] CRUCIBLE_INLINE static DispatchResult
    dispatch_nested_op(VigilOpNest const& nest, const ValidatedOp& op, ScopeHash scope_hash = {},
                       CallsiteHash callsite_hash = {}) {
        return nest.vigil()->dispatch_held_(nest.context(), op, scope_hash, callsite_hash, nest.depth());
    }

    // Keeps the record of a tensor that finds no slot in the frame of its op, at
    // the depth of the op (WideRecords::add of crucible/OpRecords.h).  held are
    // the records of its frame, and held_counts their counts.  Refused means that
    // the op has no records any more.  Its adapter then gives no op, and the
    // opaque op of that depth stands in its place.  The body is in
    // src/VigilRecorder.cpp.
    [[nodiscard]] CRUCIBLE_NOINLINE WideRecords::Added add_wide_record(VigilFgCtx const& fg, OpDepth depth,
                                                                       RecordSide side, TensorMeta const& meta,
                                                                       ::fixy::View<TensorMeta const> held,
                                                                       OpRecordCounts held_counts) noexcept;

    // The dispatch of the op of a depth whose records stand in its run.  fields is
    // its entry, which the trust ladder admits (entry_is_well_formed), with the
    // counts of the run.  The run ends with the call.  The records of an op that
    // the replay does not take count for the drain stage (note_wide_records_).
    [[nodiscard]] CRUCIBLE_COLD DispatchResult dispatch_wide_op(VigilFgCtx const& fg, TraceRing::Entry const& fields,
                                                                ScopeHash scope_hash, OpDepth depth) noexcept;

private:
    // The body of dispatch_op after the check of the thread, with the context
    // that the check minted.
    [[nodiscard, gnu::hot, gnu::flatten]] CRUCIBLE_INLINE DispatchResult dispatch_held_(
        VigilFgCtx const& fg, const ValidatedOp& op, ScopeHash scope_hash, CallsiteHash callsite_hash, OpDepth depth) {
        const TraceRing::Entry& entry = op.entry();

        // The record stack notes each op that reaches the Vigil, on each
        // path, so a nest can tell if its own op reached it
        // (OpNest::is_unrecorded).
        op_record_stack_.note_given(depth);
        // An op with a tail takes dispatch_marked_, which ends the tail, and so
        // does each op while the Vigil watches the outputs.
        if (op_record_stack_.has_dispatch_marks()) [[unlikely]]
            return dispatch_marked_(fg, op, scope_hash, callsite_hash, depth);

        // The scope of the context is open only while the context replays, so
        // the advance runs only in the compiled mode.  The body advances, binds
        // the reads of the external slots, and gives the step back.  The binds
        // of the data slots and the divergence run after it: they write this
        // Vigil, which holds the context, and no body reaches the context.
        const SchemaHash schema_hash = entry.schema_hash;
        const ShapeHash shape_hash = entry.shape_hash;
        ::fixy::Option<ReplayStep> replayed =
            replay_.with_compiled([schema_hash, shape_hash, &op,
                                   &bound = bound_scalars_] [[gnu::always_inline]] (CompiledScope & scope) noexcept {
                return replay_op_(scope, schema_hash, shape_hash, op, bound, NoTail{});
            });
        return std::move(replayed).match(
            [this, &fg, &op] [[gnu::always_inline]] (ReplayStep step) -> DispatchResult {
                return step.match([] [[gnu::always_inline]] (
                                      MatchedStep matched) noexcept { return DispatchResult::compiled(matched); },
                                  [this, &fg, &op] [[gnu::always_inline]] () -> DispatchResult {
                                      return handle_divergence_(fg, op);
                                  });
            },
            [this, &fg, &op, &scope_hash, &callsite_hash, &depth] [[gnu::always_inline]] () -> DispatchResult {
                // The acquire load pairs with the release store on the
                // background thread, so every byte of the region it wrote
                // before that store is visible here.  A relaxed load could
                // miss the store for one op and record it instead of
                // aligning, which costs an extra op before alignment
                // completes.
                if (pending_region_.has_region() || pending_activation_.is_held()) [[unlikely]]
                    return dispatch_transition_(fg, op, scope_hash, callsite_hash, depth);

                return record_dispatched_(fg, op, scope_hash, callsite_hash, depth);
            });
    }

    // The record arm of dispatch_op.  It is a call of its own and the last call
    // of its path.  The copy of the records of the op is a call, so the record
    // keeps values in callee-saved registers, and in one frame with the replay
    // arm it would save them for each replayed op too.
    [[nodiscard, gnu::hot, gnu::flatten]] CRUCIBLE_NOINLINE DispatchResult
    record_dispatched_(VigilFgCtx const& fg, const ValidatedOp& op, ScopeHash scope_hash, CallsiteHash callsite_hash,
                       OpDepth depth) noexcept {
        (void)record_proven_(fg, op, scope_hash, callsite_hash, depth);
        return DispatchResult::record();
    }

public:
    // Both leaves of dispatch_op are memory-only: a ring append on one
    // side, a guard check and an engine advance on the other.  Neither
    // allocates, blocks, performs I/O, or needs an init, test or background
    // context, so the effect row is empty.
    //
    // This entry asks for the context of this Vigil's producer claim, which
    // only mint_producer_context gives.  That context has the empty row and
    // the brand of the Vigil.  An init helper, a background helper or a test
    // fixture holds a different context, so its call does not compile.
    //
    // The context proves the claim at the time of the mint.  The caller can give
    // the claim up while the context lives, so dispatch_op checks the thread
    // again before the ring head can advance.  A caller that records in a nest
    // gives the nest to dispatch_nested_op, which needs no second check.
    [[nodiscard, gnu::hot, gnu::flatten]] CRUCIBLE_INLINE DispatchResult
    dispatch_op_pure(VigilFgCtx const&, const ValidatedOp& op, ScopeHash scope_hash = {},
                     CallsiteHash callsite_hash = {}, OpDepth depth = {}) {
        return dispatch_op(op, scope_hash, callsite_hash, depth);
    }

    // The dispatch of an op of a recording kernel, whose entry the source
    // builds in place (RecordedOpSource of crucible/ValidatedOp.h).  It gives
    // the result of dispatch_op for the same op, and builds no entry on the
    // stack on a hot path:
    //
    //   - the compiled mode builds the entry in the slot of compiled_entry_,
    //     and replays the op of that entry
    //   - the record mode reserves the slot at the head of the ring, builds
    //     the entry in that slot, appends the records of the op to the log,
    //     and commits the slot.  At a full ring, the program sleeps until it has
    //     room, and the op is dropped only when no room comes, as in record_op
    //
    // A divergence, a pending region and an activation take a cold path,
    // which builds the entry again on the stack from the same source and
    // calls the helper of dispatch_op.  The build reads only the records and
    // the source, so the second build gives the same entry.
    //
    // The bodies of the two laps reach no member of this Vigil: the door of a
    // lap refuses a body that reaches its holder.  So each body takes only
    // the parts that it reads or writes, and the context and the log as
    // arguments of the lap.
    //
    // The op is the op of the nest, at its depth, and it goes to the Vigil of
    // the nest.  The door of the nest checked the thread (dispatch_nested_op).
    template <uint32_t Capacity, class Build>
    [[nodiscard, gnu::hot]] CRUCIBLE_INLINE static DispatchResult
    dispatch_built_op(VigilOpNest const& nest, RecordedOpSource<Capacity, Build> const& source,
                      ScopeHash scope_hash = {}, CallsiteHash callsite_hash = {}) {
        return nest.vigil()->dispatch_built_held_(nest.context(), source, scope_hash, callsite_hash, nest.depth());
    }

private:
    template <uint32_t Capacity, class Build>
    [[nodiscard, gnu::hot]] CRUCIBLE_INLINE DispatchResult
    dispatch_built_held_(VigilFgCtx const& fg, RecordedOpSource<Capacity, Build> const& source, ScopeHash scope_hash,
                         CallsiteHash callsite_hash, OpDepth depth) {
        op_record_stack_.note_given(depth);
        // An op of dispatch_marked_ builds its entry on the stack.
        if (op_record_stack_.has_dispatch_marks()) [[unlikely]]
            return dispatch_built_marked_(fg, source, scope_hash, callsite_hash, depth);

        ::fixy::Option<ReplayStep> replayed =
            replay_.with_compiled([&slot = compiled_entry_, &bound = bound_scalars_,
                                   &source] [[gnu::always_inline]] (CompiledScope & scope) noexcept {
                return slot.with_next_lap(
                    ::fixy::index<0>(), source.entry_build(),
                    [records = source.op_records()] [[gnu::always_inline]] (
                        ::foundation::core::LapRef<TraceRing::Entry> lap, CompiledScope & lent_scope,
                        BoundScalars & lent_bound) noexcept {
                        const ValidatedOp op = records.op_of(lap);
                        const TraceRing::Entry& entry = op.entry();
                        return replay_op_(lent_scope, entry.schema_hash, entry.shape_hash, op, lent_bound, NoTail{});
                    },
                    scope, bound);
            });
        return std::move(replayed).match(
            [this, &fg, &source] [[gnu::always_inline]] (ReplayStep step) -> DispatchResult {
                return step.match([] [[gnu::always_inline]] (
                                      MatchedStep matched) noexcept { return DispatchResult::compiled(matched); },
                                  [this, &fg, &source] [[gnu::always_inline]] () -> DispatchResult {
                                      return diverge_built_(fg, source);
                                  });
            },
            [this, &fg, &source, scope_hash, callsite_hash, depth] [[gnu::always_inline]] () -> DispatchResult {
                // The acquire load pairs with the release store of the
                // background thread, as in dispatch_op.
                if (pending_region_.has_region() || pending_activation_.is_held()) [[unlikely]]
                    return transit_built_(fg, source, scope_hash, callsite_hash, depth);

                record_built_(fg, source, scope_hash, callsite_hash, depth);
                return DispatchResult::record();
            });
    }

public:
    // The eager word of the front end that the regions of the Vigil record
    // under: the word of the Config, or the last word that
    // observe_eager_numerics gave.
    [[nodiscard]] EagerNumerics eager_numerics() const noexcept { return eager_; }

    // The front end reads its eager word again at each region entry, which a
    // dispatch reports (DispatchResult::enters_region), and gives it here.  A
    // word that did not change costs one compare.  A changed word changes the
    // numerics of the run (compute_numerics_hash): a region that replays
    // under the old word stops, as at a divergence, and the pipeline cuts
    // each region after this point under the new word.  The word changes
    // between two ops of the stream, so the point is the count of the ops in
    // the ring.
    CRUCIBLE_INLINE void observe_eager_numerics(VigilFgCtx const& fg, EagerNumerics live) {
        if (live == eager_) [[likely]]
            return;
        change_eager_numerics_(fg, live);
    }

    // Registers the name of one schema from the thread that holds the
    // producer claim of this Vigil, as crucible::register_schema_name does.
    // The name goes into the pool of its table, so the registration
    // allocates nothing.  A collision of an internal name ends the process,
    // so the registration of an internal name gives nothing.
    [[gnu::cold]] void register_schema_name(InternalSchemaName const& name) {
        ::crucible::register_schema_name(assert_producer_thread_(), name)
            .expect("an internal name lands in the global or the late schema table");
    }

    // The same for a name from outside the process, which gives the refusal
    // of a collision (SchemaTableOf::register_name).
    [[nodiscard, gnu::cold]] SchemaRegistration register_schema_name(SanitizedSchemaName const& name) {
        return ::crucible::register_schema_name(assert_producer_thread_(), name);
    }

    // Marks the entry of a forward of a wrapped module: the next op that the
    // front end gives takes the mark (take_entry_marks).  A second mark
    // before that op changes nothing.  A region that an exit paused goes on.  The
    // body is in src/VigilForwards.cpp, because a forward gives one call and each
    // op none.
    //
    // The front end gives the number of the model.  A forward starts the region of
    // its own model and no other one: the region that the last whole forward of the
    // model ended, from the cache.  With no such region, the Vigil records the
    // forward, and a region of other ops goes to the cache.  Neither one is a
    // divergence, so models that take turns keep the history of the detector and
    // their regions.  A region of a rollback or of a load stays, because the caller
    // gave it for the next ops (RegionGiver).
    //
    // An entry with no exit before it belongs to an iteration that began before it,
    // such as the forward of a student in a training loop, and it changes no region.
    // So an iteration that the steps mark goes on through each entry.  But when no
    // step marked an iteration, the first entry of a session ends the region in the
    // context, because no region holds a forward that never ran.  So a loop before it,
    // such as the fill of the weights, ends there with no divergence.  After that entry
    // the detector cuts at the marks alone, so no later loop with no mark gets a region.
    void mark_forward_entry(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept;

    // True from the exit of a forward to the next entry of a forward or the next
    // mark of a step.  Else the next forward of a model belongs to an iteration
    // that began before it, such as the forward of a teacher in a training loop,
    // and its entry changes no region.
    [[nodiscard]] bool is_between_forwards() const noexcept { return is_between_forwards_; }

    // The content hash of the region of its own that the next forward of a model
    // replays.  Zero means that the Vigil records the forward, or that the
    // forward belongs to an iteration (is_between_forwards).  The call takes a
    // region that the pipeline published since the last op.  Its complexity is
    // O(RegionCache::CAP).
    [[nodiscard]] ContentHash find_region_of_model(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept;

    // Lends the region of find_region_of_model to body before the forward starts, and
    // gives the result of body, or none when that hash is zero.  Body reads the region
    // in the call, as for with_active_region.  Its complexity is O(RegionCache::CAP)
    // and the body.
    template <class Body>
        requires RegionReadBody<Body>
    [[nodiscard]] RegionReadAnswer<Body>
    with_region_of_model(VigilFgCtx const& fg, IterationDetector::ModelNumber model, Body&& body) noexcept {
        const ContentHash own = find_region_of_model(fg, model);
        if (!own) return ::fixy::none;
        if (own == hash_in_context_()) return replay_.context().with_active_region(static_cast<Body&&>(body));
        for (RegionCache::Slot const slot : region_cache_.find(own))
            return region_cache_.with_region(held_regions_, slot, static_cast<Body&&>(body));
        return ::fixy::none;
    }

    // Ends the use of the number of a model, whose wrap ended or which the
    // program dropped, so the number can go to another model at once.  Its region
    // leaves the context, and it leaves the cache when another one needs the
    // place.  The pipeline can still hold forwards of the model.  Their exits
    // carry the use that ended (IterationDetector::ModelUse), so a region that
    // it publishes later belongs to no model.  O(the models).
    void forget_model(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept;

    // Marks the exit of a forward of a wrapped module, after its last op, for
    // a forward that mark_forward_entry marked.  The front end gives the
    // number of the model.  A forward whose iteration goes on after it, such
    // as one with a backward, gets no exit.
    //
    // The ops up to the next entry then belong to no iteration: they go to the
    // ring in the order of the program, and the pipeline cuts no region of
    // them (IterationDetector::end_forward).  A replayed region that ends at
    // the exit pauses, so those ops are no divergence, and no slot of the
    // region changes.  A forward that raised leaves its region at the first op.
    //
    // A forward inside a training iteration, such as the one of a teacher, ends
    // nothing: its iteration goes on up to the step, and the exit changes
    // neither a replay nor an alignment.  The Vigil knows such a forward by the
    // count of the exits since the last step mark: the iteration before had as
    // many or more.  An exit past that count belongs to an evaluation loop after
    // the training.
    //
    // A region that goes on past the exit is an iteration of the step marks,
    // and it replays on.  With no step mark it holds a forward and the ops after
    // it, as a store of an earlier session can give one, or the model now runs
    // less ops.  It goes to the cache, the model has no region, and the Vigil
    // records.  So the pipeline publishes the region of the forward alone.
    //
    // A watched forward that read other storages than its region is a divergence
    // (start_output_watch).  Its region goes the same way.
    void mark_forward_exit(VigilFgCtx const& fg, IterationDetector::ModelNumber model, ForwardExit exit) noexcept;

    // Marks the end of the step of an optimizer: the next op that the front
    // end gives is the first op of an iteration, and takes the mark
    // (take_entry_marks).  A second mark before that op changes nothing.  An
    // iteration is no op between two forwards, so a paused region goes on.
    void mark_iteration_entry(VigilFgCtx const& fg) noexcept;

    // False when no region can hold an op that the front end gives now: the
    // program is between the exit of a forward and the next entry, and no step
    // of an optimizer marked an iteration.  The detect stage passes such an op
    // over (IterationDetector::is_between_forwards), so a front end can give
    // none.  After the first mark of a step, a region is a whole iteration, and
    // each op can be a part of one.
    //
    // False also in an iteration that the recording leaves out.  A program whose
    // setting permits no pause (Config::longest_pause) can be faster than the
    // pipeline.  Its full buffers would then refuse some ops of each iteration, and
    // no iteration would stay whole.  So the mark of a forward or of a step looks
    // for the room of a whole iteration (BackgroundThread::room_for_iteration).
    // With less room and a pipeline that is behind, the front end gives none of the
    // ops up to the next mark, and the pipeline works through its queue in that
    // time.  The iterations before and after it stay whole.
    //
    // A buffer can still refuse a single op in these places: in a program that gives no
    // mark, in an iteration that is larger than the one before it, in one that finds its
    // room only while the stages keep pace (IterationRoom::at_pace), and in one in which
    // the Vigil waits for the start of a region that it has.  No region holds the
    // iteration of a refused op.
    //
    // The answer lets a front end save the cost of an op that nobody needs.  It is no duty: an op of an
    // iteration that stays out gets no entry at the Vigil (take_entry_marks).
    [[nodiscard]] bool can_hold_ops() const noexcept {
        return !is_left_out() && (!is_between_forwards_ || has_iteration_marks_);
    }

    // True while the recording leaves out the iteration that runs, up to the mark that starts the next one,
    // or up to the exit of the forward in a program with no step marks (can_hold_ops).
    [[nodiscard]] bool is_left_out() const noexcept { return pending_entry_.is_left_out(); }

    // True when the last forward with an exit recorded more ops than a region
    // holds (IterationDetector::MAX_PERIOD).  Such a forward gets no region
    // (IterationDetector::end_forward), so a front end can tell the user why it
    // runs eagerly.  A forward that left a replay in the middle recorded only the
    // ops after that place.
    [[nodiscard]] bool has_too_long_forward() const noexcept { return is_forward_too_long_; }

    // True when the recording refused an op of the last forward with an exit, or the
    // records of one: the trace ring, the metadata log or the tail ring was full.  True
    // also when the recording left out the whole forward (can_hold_ops).
    // Such a forward is not whole, so it gets no region, and a front end can tell
    // the user why it runs eagerly.  ring_drops and meta_log_figures count each
    // cause.
    [[nodiscard]] bool has_forward_with_refused_ops() const noexcept { return has_refused_ops_; }

    // True when the last forward with an exit has more records than the metadata log
    // can hold for one iteration (BackgroundThread::most_records_of_an_iteration).
    // The recording lost no op of it, but it gets no region, and a front end can tell
    // the user why it runs eagerly.
    [[nodiscard]] bool has_forward_past_the_log() const noexcept { return is_forward_past_the_log_; }

    // The marks of the op that the front end gives next, which the front end
    // folds into its guard word, or EntryMarks::none for each op after the
    // first one.  The front end takes them one time for each op, before it
    // builds the entry.  Each mark also goes to the detect stage with the
    // point of the next op of the trace ring, and the iteration detector cuts
    // the iterations there.
    //
    // No value for an op of an iteration that the recording leaves out (can_hold_ops).  The front end then
    // gives the op to nobody, and the marks wait for the next op that the recording takes.  So an op that
    // comes here through an open gate, such as one after the end of inference_mode, reaches no buffer.
    [[nodiscard, gnu::hot]] CRUCIBLE_INLINE ::fixy::Option<EntryMarks> take_entry_marks(VigilFgCtx const& fg) noexcept {
        if (pending_entry_.is_clear()) [[likely]]
            return ::fixy::some(EntryMarks::none);
        return take_pending_entry_marks_(fg);
    }

    // The cursor of the replay: the count of the ops of the active region
    // that the foreground matched in the current iteration, zero at the
    // start of an iteration and with no region.
    [[nodiscard]] uint32_t replay_cursor(VigilFgCtx const& /*fg*/) const noexcept {
        return replay_.context().engine().ops_matched();
    }

    // Only the foreground writes the mode, at each activation and
    // deactivation of the replay context.  The cell loads with acquire
    // order, so a reader on another thread that reads a mode also sees what
    // the foreground wrote before it published that mode.
    //
    // Not gnu::pure, despite reading nothing else: another thread can change
    // the value between two loads, so common-subexpression elimination would
    // be wrong.
    [[nodiscard]] Mode mode() const noexcept { return replay_.mode(); }

    // True while the foreground replays a region, also between two forwards of
    // it (mark_forward_exit).  The mode follows the context: each activation
    // and deactivation of the context publishes the matching mode in the same
    // call (ReplayState), so this and context().is_compiled() agree whenever
    // the foreground reads them outside such a pause.
    [[nodiscard]] bool is_compiled() const noexcept { return mode() == Mode::COMPILED; }

    // True when the background thread published a region that the
    // foreground has not taken yet.  The foreground takes it on its next
    // dispatch and aligns to it before replay can start, so this is true
    // earlier than is_compiled.  The acquire load pairs with the release
    // publish, and flush() orders that publish before it returns.
    [[nodiscard]] bool has_pending_region() const noexcept { return pending_region_.has_region(); }

    // The newest region of the Vigil: the region in the publication slot when
    // its reset point is the requested point, or else the region that the
    // producer thread took last.  The producer takes the region of the slot
    // at a dispatch, the region of a rollback or a load, and the region of
    // the cache that a divergence switches the context to.  A region in the
    // slot is newer than the region that the producer took: a take empties
    // the slot, and the mark of a rollback or a load makes the region in the
    // slot stale.  So the door names no region that a reset made stale.
    //
    // The door lends the region to body, and gives the result of body, or none
    // before the first publication.  The next region that the producer thread
    // gets, a divergence, a rollback and a load can end the lease of the region
    // (crucible/HeldRegions.h), and the publish stage can then release it.  So
    // no link of the region leaves the call (the read of a region).  The leases
    // belong to the producer thread, so the read takes the context of the
    // producer claim.  Complexity: two compares and the body.
    template <class Body>
        requires RegionReadBody<Body>
    [[nodiscard]] RegionReadAnswer<Body> with_active_region(VigilFgCtx const& fg, Body&& body) const noexcept {
        return with_newest_region_(fg, static_cast<Body&&>(body));
    }
    template <class Body>
        requires(!RegionReadBody<Body>)
    void with_active_region(VigilFgCtx const&, Body&&) const =
        delete("a body of with_active_region reads the region in the call: it throws nothing, its result holds no "
               "borrow, and it stores no borrow outside, so no link of the region outlives its lease");

    // Advanced only by the background thread, once per region transition.
    [[nodiscard]] uint64_t current_step() const noexcept { return step_.get(); }

    // The head of the store, or the none hash when the Vigil has no store.
    // The body is in src/Vigil.cpp, which includes the store.
    [[nodiscard]] ContentHash head_hash() const noexcept;

    // True when the Vigil has a store.  A Vigil has no store when the
    // configuration names no path, or when the store at the path does not
    // open.  Then persist gives no_store, and load gives false.  A host with no
    // memory for the open refuses the whole Vigil (VigilRefusal::no_memory).
    [[nodiscard]] bool has_store() const noexcept { return cipher_.is_some(); }

    // The reason that the store at the path of the configuration did not open, or
    // none.  With StoreOpenError::store_in_use, a supervisor can start the run again
    // after the end of the other owner.
    [[nodiscard]] ::fixy::Option<StoreOpenError> store_refusal() const noexcept { return store_refusal_; }

    // Waits until the background thread has fully processed every entry the
    // ring held when this was called.  Fully processed means drained, fed to
    // the iteration detector, and carried through the whole boundary
    // handler, region publication included.  The wait covers each exit of a
    // forward before the call too, so the region of the last forward is
    // published on return.
    //
    // Waiting for the ring to empty instead would be wrong: the drain
    // empties the ring before processing starts, so the wait would return
    // while the background thread was still building the region.  Comparing
    // the produced and processed counters is what closes that window, and
    // the release-acquire pairing on the processed counter is what makes
    // every background side effect visible on return.
    //
    // The wait spins and then parks (BackgroundThread::flush), so the context
    // of the caller owns Block and Nondet: an init, test or background
    // context.  The foreground context of the hot path owns neither.  When
    // the background thread stops before it reaches the count, the result is
    // FlushRefusal::pipeline_stopped, and the call does not hang.  In a child of
    // a fork it is FlushRefusal::forked_child, because the background thread runs
    // only in the parent.  When the host refuses the background thread the memory for
    // the next op, it is FlushRefusal::no_memory, and a later flush can complete.
    template <class Ctx>
        requires ::fixy::concurrent::CtxFitsWaitPolicy<Ctx, BackgroundThread::FlushPolicy>
    [[nodiscard]] FlushResult flush(Ctx const& ctx) noexcept {
        return bg_.shared().flush(ctx);
    }

    // True when the pipeline processed each op that the ring holds.  The answer never changes in a child of
    // a fork, so a program that polls it flushes instead.
    [[nodiscard]] bool flush_complete() const {
        return bg_.shared().count_processed_ring_ops() >= ring_total_produced();
    }

    // The transactions that the log keeps.  Each one keeps the whole memory of its region.  A
    // rollback restores the region before the last published one, so it needs two, and four is
    // the least that the log takes.
    static constexpr uint32_t TRANSACTIONS_KEPT = 4;

    // Makes the previously superseded transaction active again, restoring
    // the replay state to match.  The rollback goes back to another region, and not to an
    // earlier iteration of the same one: some equal iterations in a row have one region and
    // one transaction (crucible/RegionBase.h).
    //
    // The publish stage owns the transaction log, and on_region_ready writes
    // it for every region it publishes.  So the rollback runs there, as a job
    // between two publications, and never beside one.  The job copies out the
    // restored region, because a transaction pointer belongs to the owning
    // thread and a later publication can recycle its slot.  It also requests
    // a mark at the point of the rollback, so no region cut before the
    // rollback replaces the restored region.  A region that packs at the
    // rollback has no transaction yet.  So the rollback takes back the last
    // published region, and the region in hand ends with no publish.  With no
    // region before the last published one, the rollback gives false and sets
    // no mark, so it changes nothing.  In a child of a fork no publish stage
    // runs, so the rollback gives false there too.  The foreground part then acts
    // on that copy alone, on the producer thread (adopt_region_).  The body
    // is in src/Vigil.cpp.  The log stamps the two transactions with places of
    // its own count and reads no clock, so the rollback takes no tag.
    [[nodiscard, gnu::cold]] bool rollback();

    // Traverses the compiled DAG without the adapter.  eval_guard takes a
    // guard and returns the currently observed value; exec_region executes
    // one region and reports success.  Returns true when replay finished
    // with no guard mismatch.
    // The newest region belongs to the leases of the producer thread, so the
    // call claims the thread, as dispatch_op does.
    template <typename GuardEval, typename RegionExec>
    [[nodiscard]] bool replay(GuardEval&& eval_guard, RegionExec&& exec_region) {
        return with_newest_region_(assert_producer_thread_(),
                                   [&eval_guard, &exec_region](RegionNode const& region) noexcept {
                                       return crucible::replay(region, std::forward<GuardEval>(eval_guard),
                                                               std::forward<RegionExec>(exec_region));
                                   })
            .value_or(false);
    }

    // Serializes the active region to the store and advances its head.
    // The store writes and flushes files, so the caller's context must fit
    // the store.  The head commit reads no clock.  Each failure gives its
    // reason, and no_store is the one of a Vigil with no store.  The Vigil
    // reports no failure, so a caller in the product must print the reason
    // (vigil_persist_refusal_text, and the two texts of
    // crucible/cipher/StoreError.h).
    //
    // This header only declares the store.  A caller of persist or load
    // includes crucible/Cipher.h, as each caller of a member of the store
    // does (crucible/cipher/SessionPersistenceSurface.h).
    template <class Ctx>
        requires ::crucible::CtxFitsCipherPersistence<Ctx>
    [[nodiscard, gnu::cold]] ::fixy::Result<::fixy::Unit, VigilPersistError> persist(Ctx const& ctx) {
        // The body of the store takes the step and the active region, and no
        // part of the Vigil.  The store is made only from open(), so holding
        // one proves that it is open, and one mint of the open view serves
        // the store of the region and the record of its event.  The active
        // region belongs to the leases of the producer thread, so the call
        // claims the thread, as load does, and the store reads the region in
        // the body that lends it.  The frame door of the Option of the store
        // lends the store itself, the object of its Box.
        using Persisted = ::fixy::Result<::fixy::Unit, VigilPersistError>;
        // A Vigil with no store gives no_store with a region and with none.  The arm of the
        // store answers for the first one.
        VigilPersistRefusal const with_no_region =
            has_store() ? VigilPersistRefusal::no_region : VigilPersistRefusal::no_store;
        ::fixy::session::StepId const step{current_step()};
        return with_newest_region_(
                   assert_producer_thread_(),
                   [&ctx, &held_cipher = cipher_, step](RegionNode const& region) noexcept -> Persisted {
                       return held_cipher.with_mut(
                           [&ctx, &region, step](auto cipher) noexcept -> Persisted {
                               const auto name_reason = [](auto reason) noexcept { return VigilPersistError{reason}; };
                               auto& store = *cipher;
                               auto open_view = store.mint_open_view(ctx);
                               CRUCIBLE_TRY(object,
                                            store.store(ctx, open_view, store.content_addressed(::fixy::to(region)))
                                                .map_err(name_reason));
                               return store.record_event(ctx, open_view, object, step).map_err(name_reason);
                           },
                           [] noexcept -> Persisted {
                               return ::fixy::err(VigilPersistError{VigilPersistRefusal::no_store});
                           });
                   })
            .value_or(Persisted{::fixy::err(VigilPersistError{with_no_region})});
    }

    // Loads the most recent stored region and makes it active, activating
    // replay too when that region carries a memory plan.  A region with no
    // plan leaves the context recording, also when it replayed a region
    // before the load.  A store that refuses the object of its head gives
    // false, and the Vigil reports the reason to standard error.  The
    // activation is foreground state, so this runs on the producer thread.
    // The row is the row that an open view of the store requires.
    //
    // Each load puts its region in an arena of its own.  Before the load, the
    // Vigil ends the arena of each earlier load whose region no lease of the
    // foreground names (release_unheld_loads_).  So repeated loads keep only
    // the regions that the foreground can still read.
    //
    // The frame of the store only reads the store into a new arena, and gives
    // out owned data: the arena moves into an Option of the caller, and the
    // position of its head region in it is the result of the frame.  The
    // Vigil takes the region from the arena after the frame, and writes its
    // own members there.  So no borrow of the frame reaches the Vigil.
    template <class Ctx>
        requires ::foundation::effects::CtxAdmits<Ctx, ::crucible::CipherSessionEventPersistenceRow>
    [[nodiscard, gnu::cold]] bool load(Ctx const& ctx, ::foundation::effects::Alloc a) {
        if (cipher_.is_none()) return false;
        const VigilFgCtx fg = assert_producer_thread_();
        release_unheld_loads_();
        ::fixy::Option<LoadArena> loaded_arena{::fixy::none};
        ::fixy::Option<HeadPosition> head_position = cipher_.with_mut(
            [&ctx, a, &loaded_arena](auto cipher) noexcept -> ::fixy::Option<HeadPosition> {
                LoadArena arena = ::fixy::mint_box<::fixy::BumpArena<DagArena>>(a, LOAD_BLOCK_BYTES);
                CRUCIBLE_LET_ELSE(region, load_head_(ctx, a, *cipher, *arena), ::fixy::none);
                HeadPosition const position = arena->position_of(region).expect("the arena of the load made its head");
                loaded_arena = ::fixy::Option<LoadArena>::some(std::move(arena));
                return ::fixy::Option<HeadPosition>::some(position);
            },
            [] noexcept -> ::fixy::Option<HeadPosition> { return ::fixy::none; });
        CRUCIBLE_LET_ELSE(position, std::move(head_position), false);
        LoadArena arena = std::move(loaded_arena).expect("the frame that gave a position gave its arena");
        const DagRef<RegionNode> region =
            arena->at(position).expect("a position of the arena of the load names its head region");
        // Each region cut before the load holds ops that ran before it.  The
        // lease of the region names a free slot of loads_, and the arena goes
        // to that slot after the lease.
        bg_.shared().request_mark(ring_total_produced());
        const LoadSlot slot = free_load_slot_();
        adopt_region_(fg, Origin{slot}, *region);
        loads_.set(slot, ::fixy::some(LoadedRegion{.arena = std::move(arena)}));
        return true;
    }

    // The pre-allocated address of the slot of an output or an input of the
    // current op.  A slot holds one storage, so the address is the first byte
    // of the storage of the slot, and a view at an offset starts
    // storage_offset elements later (strided_view_of).  Valid only after
    // dispatch_op returned COMPILED with a matching or complete status, until
    // the next dispatch or the next change of the mode.  The position and the
    // time of the call come from the front end, so the door gives a refusal
    // and goes on: NotReplaying while the context records, NoMatchedOp before
    // the first match of a region, NoPosition past the slots of the side
    // of the position, and NoStorage when the host has no room for the pool.
    // The first call in the replay of a region takes the block of the pool
    // (CrucibleContext::back_pool), so a replay that nobody asks for an address
    // takes none.  The address leaves the replay through the keyed door
    // of the context for the foreign ABI (CrucibleContext::read_slot_address).
    // The context proves that the caller holds this Vigil's producer claim.
    // The pool gives the device of a slot (PoolAllocator::slot_data).
    //
    // Each address and each reference that the members that follow return
    // points into a member of this Vigil.  A temporary Vigil releases its
    // members at the end of the statement.  A deleted twin refuses each call
    // on a temporary Vigil.
    template <SlotSide Side>
    [[nodiscard]] SlotAddress resolve_slot_address(VigilFgCtx const& /*fg*/, SlotPosition<Side> position) & {
        return replay_.read_slot_address(position);
    }

    template <SlotSide Side>
    SlotAddress resolve_slot_address(VigilFgCtx const&, SlotPosition<Side>) && =
        delete("a temporary Vigil releases its pool at the end of the statement. Use a Vigil that has a name");

    // The storage that an external slot of the active region holds: the
    // storage of the input that the last followed op bound to it.  No value
    // while the Vigil records, for a pooled slot, and for a slot that no op
    // bound yet (CrucibleContext::read_external_data).
    [[nodiscard]] ::fixy::Option<TensorData> read_external_data(VigilFgCtx const& /*fg*/, SlotId sid) & {
        return replay_.read_external_data(sid);
    }
    ::fixy::Option<TensorData> read_external_data(VigilFgCtx const&, SlotId) && =
        delete("a temporary Vigil releases its pool at the end of the statement. Use a Vigil that has a name");

    // The address of an external slot of the active region and the device of
    // its owner.  A slot that the plan of the active region does not mark
    // external gives its ExternalRefusal (CompiledScope::register_external),
    // and the slot stays as it was.  A call while the context records ends the
    // process.
    [[nodiscard, gnu::cold]] ::fixy::Result<::fixy::Unit, ExternalRefusal>
    register_external(VigilFgCtx const& /*fg*/, SlotId sid, TensorData data) {
        using Registered = ::fixy::Result<::fixy::Unit, ExternalRefusal>;
        return replay_
            .with_compiled([sid, data](CompiledScope& scope) noexcept { return scope.register_external(sid, data); })
            .match([](Registered registered) noexcept { return registered; },
                   [] noexcept -> Registered { refuse_call_outside_replay_(); });
    }

    // Where the replay reads the value of a data scalar of the live op: an
    // inline slot of its entry, or a scalar of its tail (crucible/ScalarTail.h).
    using ScalarPlace = ::fixy::OneOf<ScalarSlot, TailIndex>;

    // One data scalar of an op of a replayed region (ScalarRole of Types.h):
    // its op, its place, the index of its argument among the scalar arguments
    // of the op, and the value that the replay bound to it last.  An inline
    // slot is at the position of its slot.
    struct BoundScalar {
        OpIndex op{};
        ScalarPlace place{ScalarSlot{::fixy::index<0>()}};
        uint8_t position = 0;
        int64_t value = 0;
    };

    // The data slots of the region of the last activation or switch, in the
    // order of the ops and of the slots, each with its value.  The replay of
    // each op writes the value of each data slot of the live op (replay_op_),
    // and a kernel of the region reads its scalar arguments here.  A replay can
    // start inside an iteration: after the ops that the alignment matched, or
    // at the op of a switch.  Then the slots of the ops before it hold the
    // values of these live ops.  So each op that ran in this iteration has its
    // own values here.  An op that did not run has the value of the iteration
    // before, or the one of the recording.  Each slot keeps its value while the
    // Vigil records after a divergence.
    //
    // body gets the View of the slots for the time of the call (the read door
    // of the holder of the slots, foundation/core/Keyed.h), and the door gives
    // the result of body, which holds no borrow.  So no View of the slots lives
    // past the call, and the next activation can give the list new storage.
    template <class Body>
        requires std::is_nothrow_invocable_v<Body&&, ::fixy::View<const BoundScalar>>
    auto with_bound_scalars(VigilFgCtx const&, Body&& body) const& noexcept {
        return bound_scalars_.slots.with_view(static_cast<Body&&>(body));
    }

    template <class Body>
    void with_bound_scalars(VigilFgCtx const&, Body&& body) const&& =
        delete("a temporary Vigil releases its slots at the end of the statement. Use a Vigil that has a name");

    // The watch of the outputs of one iteration.  A front end that needs to
    // know which value of the region a tensor of the iteration is, such as the
    // tensor that a forward returned, starts the watch before the iteration
    // and ends it after.  Between the two, each op that the replay matches
    // leaves the storage of each of its outputs, and of each tensor with no
    // element (find_watched_empty).  A storage has one key for the
    // life of the process (StorageKey), so find_watched_slot answers for a
    // tensor that still lives, and never for a tensor of an earlier iteration.
    //
    // The guard of an op compares its schema and the layout of its tensors, and
    // not which tensors they are.  So two programs with the same ops match one
    // region, also when they read their tensors in two ways, such as x - a and
    // then / a, or / b.  The watch finds that by the identity of the storages
    // (WatchedSlots), and never by a value.  An exit of a watched forward that
    // read other storages than its region is a divergence (mark_forward_exit).
    //
    // A weight and its detached alias have one storage, one layout and one slot, and
    // a kernel can read which of the two asks for a gradient.  The region holds the
    // requests of the iteration that it recorded, and its name leaves them out
    // (TensorHashRule).  So the watch keeps the ones of its own iteration for the
    // front end (find_watched_requests), and other requests are no divergence.
    //
    // The hot path pays nothing for the watch: the mark shares the test of the
    // live tail (OpRecordStack::has_dispatch_marks), and each op of a watch
    // takes dispatch_marked_.  The start mints one element for each output and
    // for each slot of the replayed region, and an entry of a forward that puts
    // another region into the context starts the watch again
    // (take_region_of_model_).  While the Vigil records, the watch keeps
    // nothing.
    // Complexity: linear in the ops and the slots of the region.
    //
    // The body is in src/VigilForwards.cpp.
    [[gnu::cold]] void start_output_watch(VigilFgCtx const& fg) noexcept;
    [[gnu::cold]] void end_output_watch(VigilFgCtx const& /*fg*/) noexcept {
        op_record_stack_.mark_watched_outputs(false);
    }

    // The slot of the replayed region that holds the storage, when an op of the
    // last watch gave an output with it, or none.  Linear in the outputs of the
    // region.
    //
    // The body is in src/VigilForwards.cpp.
    [[nodiscard, gnu::cold]] ::fixy::Option<SlotId> find_watched_slot(VigilFgCtx const& fg,
                                                                      StorageKey const& storage) const noexcept;

    // The generation of the storage of a tensor with no element, as the last
    // watch met it, or none.  op is an op of the replayed region, and position
    // counts its inputs and then its outputs.  Such a tensor has no data address
    // and no slot, and the region names the storage of the iteration that it
    // recorded.  Linear in the tensors of the region with no address.
    [[nodiscard, gnu::cold]] ::fixy::Option<StorageGeneration> find_watched_empty(VigilFgCtx const& /*fg*/, OpIndex op,
                                                                                  uint32_t position) const noexcept {
        return watched_empties_.find(op, position);
    }

    // The storage of a slot of the replayed region, as the last watch met it, or none.
    // The key names a storage that ended since too, when its generation is known.  O(1).
    [[nodiscard, gnu::cold]] ::fixy::Option<StorageKey> find_watched_storage(VigilFgCtx const& /*fg*/,
                                                                             SlotId slot) const noexcept {
        return watched_slots_.find(slot);
    }

    // The requests for a gradient of the tensors of one op, and the grad mode of the op, as the
    // last watch met it.  The bit of a tensor that asks is 1.  The positions count the inputs and
    // then the outputs.
    struct WatchedRequests final {
        static constexpr uint32_t kPositions = 64;
        uint64_t asking = 0;
        bool is_known = false;
        bool is_grad_enabled = false;
        ::fixy::FixedArray<uint8_t, 6> pad{};

        // True when the tensor at a position below kPositions asks.
        [[nodiscard]] constexpr bool asks_at(uint32_t position) const noexcept {
            return position < kPositions && ((asking >> position) & 1U) != 0;
        }
    };

    // The requests of an op of the replayed region.  They are not known for an op that the
    // last watch did not meet, and for one with more than kPositions tensors.  O(1).
    [[nodiscard, gnu::cold]] WatchedRequests find_watched_requests(VigilFgCtx const& /*fg*/,
                                                                   OpIndex op) const noexcept {
        return watched_requests_.find(op);
    }

    // The count of the data scalars past the tail of an op whose values folded
    // into the digest of the op (OpRecordStack::note_folded_data_scalars).  A
    // changed value of such a scalar diverges the replay, so a count above
    // zero names an op whose data scalars the replay cannot bind.
    [[nodiscard]] uint64_t scalar_tail_overflows(VigilFgCtx const&) const noexcept {
        return op_record_stack_.folded_data_scalars();
    }

    // The count of loads whose arena the Vigil keeps: the last load, and each
    // earlier load whose region a holder of the foreground named at the last
    // load (release_unheld_loads_).  At most LOAD_SLOTS.  Only the producer
    // thread reads or writes the arenas, so the query takes its context.
    // Complexity: O(LOAD_SLOTS).
    [[nodiscard]] uint32_t kept_load_count(VigilFgCtx const&) const noexcept {
        uint32_t kept = 0;
        for (const ::fixy::Option<LoadedRegion>& load : loads_) {
            if (load.is_some()) ++kept;
        }
        return kept;
    }

    [[nodiscard]] uint64_t compiled_iterations() const { return replay_.context().compiled_iterations(); }
    // The count of the replays that the program left in the middle of a forward or of
    // a loop: at an op that is no op of the region there, at the exit of a watched
    // forward that read other storages (start_output_watch), or at a change of the
    // numerics.  An entry or an exit of a forward that puts another region into the
    // context, or none, counts nothing.
    [[nodiscard]] uint64_t diverged_count() const { return replay_.context().diverged_count(); }
    [[nodiscard]] const CrucibleContext& context() const& { return replay_.context(); }
    const CrucibleContext& context() const&& =
        delete("a temporary Vigil releases its context at the end of the statement. Use a Vigil that has a name");
    [[nodiscard]] const RegionCache& region_cache() const& { return region_cache_; }
    const RegionCache& region_cache() const&& =
        delete("a temporary Vigil releases its cache at the end of the statement. Use a Vigil that has a name");

    // Counters that any thread can read with no context.  Each value is a
    // snapshot, and it can be stale by the time the caller reads it.
    [[nodiscard]] ::fixy::Stale<uint32_t> ring_size() const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.size(); });
    }
    [[nodiscard]] uint64_t ring_total_produced() const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.total_produced(); });
    }
    [[nodiscard]] ::fixy::Stale<uint32_t> meta_log_size() const noexcept {
        return meta_log_.with_owner([](MetaLog const& log) noexcept { return log.size(); });
    }
    // The position past the last record that the record path put into the
    // metadata log.
    [[nodiscard]] MetaIndex meta_log_total_produced() const noexcept {
        return meta_log_.with_owner([](MetaLog const& log) noexcept { return log.total_produced(); });
    }
    // The entries that a full trace ring refused.
    [[nodiscard]] uint64_t ring_drops() const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.drops(); });
    }
    // The futex wakes that the record path paid: the parks of the drain that
    // a record ended (BackgroundThread::drain_record_wakes).  Over
    // ring_total_produced, the count gives the wakes of the record path for
    // each op.  The read takes the bare tag of Nondet.
    [[nodiscard]] uint64_t drain_record_wakes(::foundation::effects::cap::Nondet nondet) const noexcept {
        return bg_.shared().drain_record_wakes(nondet);
    }
    // The futex wakes of the drain that the foreground paid, modulo 2^32: the
    // ones of the records, of the exits of recorded forwards and of the flushes
    // (TraceRing::consumer_wakes).  A replayed forward records no op, so it pays
    // none.  The read takes the bare tag of Nondet.
    [[nodiscard]] uint32_t drain_wakes(::foundation::effects::cap::Nondet /*nondet*/) const noexcept {
        return ring_.with_owner([](TraceRing const& ring) noexcept { return ring.consumer_wakes(); });
    }
    // The capacity of the metadata log, and the counts of its refusals and of
    // its provisioner (MetaLog).
    struct MetaLogFigures {
        uint64_t capacity = 0;
        uint64_t refused_ops = 0;
        uint64_t refused_records = 0;
        uint64_t refused_tails = 0;
        uint64_t late_segments = 0;
        uint64_t populate_refusals = 0;
    };
    [[nodiscard]] MetaLogFigures meta_log_figures() const noexcept {
        return meta_log_.with_owner([](MetaLog const& log) noexcept {
            return MetaLogFigures{.capacity = log.capacity(),
                                  .refused_ops = log.refused_ops(),
                                  .refused_records = log.refused_records(),
                                  .refused_tails = log.refused_tails(),
                                  .late_segments = log.late_segments(),
                                  .populate_refusals = log.populate_refusals()};
        });
    }

    // The pauses of the program at a full buffer of the recording: their count, their sum, the
    // longest one, and the ones that ended at their limit.  Any thread reads them.
    [[nodiscard]] RecordPauses::Figures record_pauses() const noexcept { return pauses_.figures(); }

    [[nodiscard]] uint32_t bg_iterations_completed() const { return bg_.shared().iterations_completed.get(); }
    // The asks that the drain stage got (BackgroundThread::drain_asks).
    [[nodiscard]] uint64_t drain_asks() const noexcept { return bg_.shared().drain_asks(); }
    // The count of the boundaries that one source of the iteration detector
    // gave (BackgroundThread::boundary_sources), with an acquire read.
    [[nodiscard]] uint32_t bg_boundaries_from(IterationDetector::BoundarySource source) const {
        return bg_.shared().boundary_sources.of(source);
    }
    // The iterations that gave no region because the metadata log cannot hold their records
    // (BackgroundThread::BoundarySources), with an acquire read.
    [[nodiscard]] uint32_t iterations_past_the_log() const { return bg_.shared().boundary_sources.past_the_log(); }
    // The forwards that gave no region because the program ran many short ones while the
    // pipeline was behind (BackgroundThread::lost_forwards), with an acquire read.
    [[nodiscard]] uint64_t lost_forwards() const noexcept { return bg_.shared().lost_forwards(); }
    // The count of iteration boundaries that the detector reported, and true
    // while the detector holds an accepted period.  Each value comes from the
    // snapshot that the detect stage published after its last batch, so any
    // thread can read it while the pipeline runs.  After flush(), it covers
    // each op that the ring held at the call of flush.
    [[nodiscard]] uint32_t bg_detector_boundaries() const noexcept {
        return bg_.shared().detector_snapshot.load_acquire().boundaries;
    }
    [[nodiscard]] bool bg_detector_confirmed() const noexcept {
        return bg_.shared().detector_snapshot.load_acquire().period == BackgroundThread::DetectorPeriod::Confirmed;
    }

    // The count of regions in the region store of the pipeline, and the
    // count of published regions that a full store discarded.  Each call
    // runs on the publish stage, between two publications.
    [[nodiscard]] uint32_t region_store_count() {
        uint32_t count = 0;
        bg_.run_on_publish_stage(
            [&count](BackgroundThread::PublishStageView& bg, BackgroundThread::PublishStage const& stage) noexcept {
                count = bg.region_count(stage);
            });
        return count;
    }
    [[nodiscard]] uint64_t region_store_drops() {
        uint64_t drops = 0;
        bg_.run_on_publish_stage(
            [&drops](BackgroundThread::PublishStageView& bg, BackgroundThread::PublishStage const& stage) noexcept {
                drops = bg.regions_dropped_full(stage);
            });
        return drops;
    }

    // True only when the configuration asked for the watchdog.
    //
    // True does not imply a usable verdict yet.  The first observation of a
    // thread reports InsufficientData while the baseline is captured.
    [[nodiscard]] bool watchdog_enabled() const noexcept { return wd_.is_some(); }

    // The verdict of the last observation with its time, and the count of the
    // observations of each verdict.  An observation runs at each region
    // transition, and a steady replay makes none, so a caller reads the age of
    // the verdict (TimedVerdict::verdict_at) before it acts on it.  Each
    // observation counts under exactly one verdict.  The log is empty before the
    // first region transition, and for a Vigil with no watchdog.  The last verdict
    // is one of no observation in two more cases, and each counts as NoData: a read
    // of the clock failed, or the policy has a budget or a window of zero.
    [[nodiscard]] ::crucible::warden::VerdictLog const& watchdog_log() const& noexcept { return watchdog_log_; }
    void watchdog_log() const&& = delete("the log of a temporary Vigil ends at the end of the full expression");

    // The thread that holds the producer claim, which the watchdog follows, or no
    // value: before the first claim, after a release, and for a Vigil with no
    // watchdog.  A region that is published after a release gets the verdict NoData.
    //
    // A thread that ends with no release leaves its claim (ProducerClaim of
    // foundation/effects/Ctx.h).  A new thread at the same address of the thread
    // pointer then holds that claim, and it takes none, so the watchdog goes on to
    // name the ended thread.  Each observation gives NoData then, until the kernel
    // gives the id to a thread of this process, whose count the watchdog would take.
    // So a front end releases the claim before its thread ends.
    [[nodiscard]] ::fixy::Option<::fixy::process::ThreadId> watched_thread() const noexcept {
        ::crucible::warden::RecordingClaim const claim = recording_claim_.read();
        if (claim.is_none()) return ::fixy::none;
        return ::fixy::some(::fixy::process::ThreadId{std::to_underlying(claim.thread())});
    }

    // The watchdog itself is deliberately not exposed by reference.  Its
    // window state is non-atomic and the background thread mutates it during
    // each observation, so a read through a leaked reference would be a data
    // race.  The log above is the whole
    // diagnostic surface; anything more must be published as another atomic
    // from the region-ready callback.

private:
    // The origin of a region that the foreground holds: its word in the region
    // store, or the slot of its load (crucible/HeldRegionWords.h).
    using Origin = HeldRegions::Origin;
    using RegionWord = BackgroundThread::RegionWord;
    using LoadSlot = HeldRegions::LoadSlot;
    using Holder = HeldRegions::Holder;

    // The producer claim of the Vigils, which only its brand can make, for the
    // recorder of a new Vigil.
    friend class VigilRecorder;
    [[nodiscard]] static ::foundation::effects::host::ProducerClaim<Vigil> make_producer_claim_() noexcept {
        return ::foundation::effects::host::ProducerClaim<Vigil>{};
    }

    // Ends the process for a call of register_external while the context
    // records.  A front end calls it only after dispatch_op gave COMPILED, so
    // such a call is a defect of the caller.  The body is in src/Vigil.cpp, so
    // a call of a compiled op costs the branch alone.
    [[noreturn]] CRUCIBLE_COLD static void refuse_call_outside_replay_() noexcept;

    // The first call claims the thread; every later call verifies the match.
    // A call from a second thread ends the process, in every build mode.
    // This is the one check between a second producer and a ring that tears
    // without a diagnostic: both threads claim the same slot and the later
    // write erases the earlier one.
    [[nodiscard]] CRUCIBLE_INLINE VigilFgCtx assert_producer_thread_() noexcept { return mint_producer_context(); }

    // The proof of the writer of the mode, which the claim makes from the
    // context of the caller.  It costs no instruction.
    [[nodiscard]] CRUCIBLE_INLINE ModeProof prove_mode_writer_(VigilFgCtx const& fg) const noexcept {
        return producer_claim_.prove_sole_writer<ModeWriterRole>(fg);
    }

    // The refusals of the recording since the start of the Vigil, over each cause.
    // The producer thread writes each count, and only a full ring or a full log
    // moves one, so two equal sums on that thread mean that no op was refused
    // between them.
    [[nodiscard]] uint64_t count_refusals_() const noexcept {
        MetaLogFigures const log = meta_log_figures();
        return ring_drops() + log.refused_ops + log.refused_tails;
    }

    // Records one op with the proof of the record path, which the claim makes
    // from the context of the caller.  Each caller minted that context in the
    // same call (assert_producer_thread_), so the record reads the thread one
    // time.
    [[nodiscard, gnu::hot]] CRUCIBLE_INLINE bool record_proven_(VigilFgCtx const& fg, const ValidatedOp& op,
                                                                ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                                OpDepth depth) noexcept {
        const RecordProof proof = producer_claim_.prove_sole_writer<RecordProducerRole>(fg);
        // One frame opens the two producer sides, and the body inlines into
        // the record, so it takes its captures in registers and puts no stack
        // canary on the hot path.
        const RecordAnswer answer =
            ::fixy::concurrent::with_held_ends(ring_.producer_side(), proof, meta_log_.producer_side(), proof,
                                               [&op, scope_hash, callsite_hash, depth] [[gnu::always_inline]] (
                                                   TraceRing::Producer & ring, MetaLog::Producer & log) noexcept {
                                                   return try_record(ring, log, op, scope_hash, callsite_hash, depth);
                                               });
        if (answer.is_ok()) [[likely]]
            return true;
        return record_again_(fg, op, scope_hash, callsite_hash,
                             RefusedRecord{.depth = depth, .full = full_buffer_of_(answer)});
    }

    // The depth of an op whose record a buffer refused, and that buffer.  The two go to the cold
    // functions in one register.  So the call has at most six arguments, and none of them needs a
    // place on the stack of the hot function.
    struct RefusedRecord final {
        OpDepth depth{};
        FullBuffer full = FullBuffer::trace_ring;
        uint8_t pad = 0;
    };

    // The buffer of a refused record.
    [[nodiscard]] static FullBuffer full_buffer_of_(RecordAnswer const& answer) noexcept {
        return answer.match([](::fixy::Unit) noexcept { return FullBuffer::trace_ring; },
                            [](FullBuffer full) noexcept { return full; });
    }

    // The cold end of each record: a full buffer refused the op, which stands in no buffer.
    // The thread sleeps until the buffer has room (pause_for_room_), and then it records the
    // op.  True when the op is recorded.  When no room comes, the recording goes on without the op:
    // the buffer counts it, and the detect stage gets the gap (give_up_op of
    // crucible/ValidatedOp.h).  An op with no tail comes with the empty tail.
    //
    // Each turn waits for the buffer that refused the op last.  A stage never takes room away,
    // so the op meets each buffer at most one time after its pause.
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE bool record_again_(VigilFgCtx const& fg, ValidatedOp const& op,
                                                                  ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                                  RefusedRecord refused) noexcept {
        return record_tailed_again_(fg, op, scope_hash, callsite_hash, refused, kNoTail);
    }
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE bool
    record_tailed_again_(VigilFgCtx const& fg, ValidatedOp const& op, ScopeHash scope_hash, CallsiteHash callsite_hash,
                         RefusedRecord refused, ScalarTail const& tail) noexcept {
        const RecordProof proof = producer_claim_.prove_sole_writer<RecordProducerRole>(fg);
        const OpDepth depth = refused.depth;
        FullBuffer full = refused.full;
        const uint32_t records = uint32_t{op.entry().num_inputs} + op.entry().num_outputs;
        while (has_room_after_pause_(full, records)) {
            const RecordAnswer answer = ::fixy::concurrent::with_held_ends(
                ring_.producer_side(), proof, meta_log_.producer_side(), proof,
                [&op, &tail, scope_hash, callsite_hash, depth](TraceRing::Producer& ring,
                                                               MetaLog::Producer& log) noexcept {
                    return tail.empty() ? try_record(ring, log, op, scope_hash, callsite_hash, depth)
                                        : try_record_tailed(ring, log, op, scope_hash, callsite_hash, depth, tail);
                });
            if (answer.is_ok()) return true;
            full = full_buffer_of_(answer);
        }
        ::fixy::concurrent::with_held_ends(ring_.producer_side(), proof, meta_log_.producer_side(), proof,
                                           [&op, full](TraceRing::Producer& ring, MetaLog::Producer& log) noexcept {
                                               give_up_op(ring, log, op, full);
                                           });
        ask_drain_at_gap_();
        return false;
    }

    // One pause of the program, until the stages gave room for an op with that many records.  True
    // when the buffer has room.  False with no pause when the setting permits none, when no
    // pipeline of this process runs, and after a pause that gave no room while no stage
    // moved since (crucible/RecordPauses.h).
    [[nodiscard]] bool has_room_after_pause_(FullBuffer full, uint32_t records) noexcept {
        BackgroundThread const& bg = bg_.shared();
        if (!pauses_.can_wait(bg.count_given_room())) return false;
        const RecordPauses::Pause pause = pause_for_room_(bg, pauses_.longest_allowed(), full, records);
        if (pause.end == RoomEnd::no_pipeline) return false;
        pauses_.note(pause, bg.count_given_room());
        return pause.end == RoomEnd::has_room;
    }

    // The sleep of a pause (BackgroundThread::wait_for_room), of at most the longest time.
    //
    // The record path owns no effect.  The setting of the longest pause gives this one cold door
    // the Block and the Nondet of a wait, as crucible_flush of the vessel takes them.  A host
    // that gives no time gives no pause, because the pause could not end at its limit.
    [[nodiscard]] CRUCIBLE_COLD static RecordPauses::Pause pause_for_room_(BackgroundThread const& bg,
                                                                           RecordPauses::Time longest, FullBuffer full,
                                                                           uint32_t records) noexcept {
        const ::fixy::InitLoadCtx waiter{::foundation::effects::host::InitOwner::mint_init_context()};
        const ::foundation::effects::cap::Nondet nondet =
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(waiter);
        CRUCIBLE_LET_ELSE(deadline, ::fixy::futex::Deadline::from_now(nondet, longest.raw()), RecordPauses::Pause{});
        const RoomEnd end = bg.wait_for_room(waiter, full, records, deadline);
        return RecordPauses::Pause{.end = end,
                                   .took = RecordPauses::Time{longest.raw() - deadline.time_left(nondet).raw()}};
    }

    // Records one op with its tail: the entry, the records and the tail go
    // into the two rings together, or none of them does
    // (try_record_tailed of crucible/ValidatedOp.h).  An empty tail records
    // as record_proven_.  A convolution and a batch norm have a tail, so the function is
    // out of line and not cold.
    [[nodiscard]] CRUCIBLE_NOINLINE bool record_proven_tailed_(VigilFgCtx const& fg, const ValidatedOp& op,
                                                               ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                               OpDepth depth, ScalarTail const& tail) noexcept {
        if (tail.empty()) return record_proven_(fg, op, scope_hash, callsite_hash, depth);
        const RecordProof proof = producer_claim_.prove_sole_writer<RecordProducerRole>(fg);
        const RecordAnswer answer = ::fixy::concurrent::with_held_ends(
            ring_.producer_side(), proof, meta_log_.producer_side(), proof,
            [&op, &tail, scope_hash, callsite_hash, depth](TraceRing::Producer& ring, MetaLog::Producer& log) noexcept {
                return try_record_tailed(ring, log, op, scope_hash, callsite_hash, depth, tail);
            });
        if (answer.is_ok()) return true;
        return record_tailed_again_(fg, op, scope_hash, callsite_hash,
                                    RefusedRecord{.depth = depth, .full = full_buffer_of_(answer)}, tail);
    }

    // Counts the records of a wide op, and asks the drain stage after each
    // BackgroundThread::kRecordsOfAnAsk of them.  The stage can wait for more ops before it
    // takes the ones of the ring, and it expects ops that fit a frame.  So without the ask,
    // wide ops could fill the log in one wait.
    void note_wide_records_(uint64_t records) noexcept {
        wide_records_ += records;
        if (wide_records_ < BackgroundThread::kRecordsOfAnAsk) return;
        wide_records_ = 0;
        bg_.shared().ask_drain_for_producer();
    }

    // Asks the drain stage after a refused op, when no op of the ring brings the gap to
    // the detect stage (BackgroundThread::ask_drain_for_producer).  The refused ops of one
    // gap ask one time, so the asks are at most as many as the recorded ops.
    //
    // The store of the gap and the look at the size of the ring can pass each other,
    // also on x86, so one ask can be missing.  The next refused op then asks, because
    // asked_gap_ moves only with an ask.
    void ask_drain_at_gap_() noexcept {
        const uint64_t gap = ring_total_produced();
        if (gap == asked_gap_ || ring_size().peek() != 0) return;
        asked_gap_ = gap;
        bg_.shared().ask_drain_for_producer();
    }

    // Records an op with its live tail, or an op with none, and ends the tail.  The record
    // gives no op to this Vigil, so it reads the tail in its slot.
    [[nodiscard]] CRUCIBLE_INLINE bool record_live_tail_(VigilFgCtx const& fg, const ValidatedOp& op,
                                                         ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                         OpDepth depth) noexcept {
        const bool is_recorded =
            record_proven_tailed_(fg, op, scope_hash, callsite_hash, depth, op_record_stack_.live_tail());
        op_record_stack_.drop_live_tail();
        return is_recorded;
    }

    // The dispatch of an op with a tail (OpRecordStack::give_live_tail), and
    // of each op while the Vigil watches the outputs (start_output_watch).
    // It takes the tail, so the next op finds the slot empty.  It follows the
    // paths of dispatch_op with the tail, or with the empty tail of an op that
    // has none:
    //   - the compiled mode replays the op and binds each scalar of the tail
    //     (bind_matched_op_), and the watch keeps the storages of its tensors
    //   - a divergence switches to a region that matches with the tail, or
    //     records nothing, as for each op
    //   - the record mode records the op with its tail (record_proven_tailed_)
    //   - an alignment records nothing, so the tail goes with the op.
    //
    // A convolution and a batch norm have a tail, so the function is out of line and not
    // cold.
    [[nodiscard]] CRUCIBLE_NOINLINE DispatchResult dispatch_marked_(VigilFgCtx const& fg, ValidatedOp op,
                                                                    ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                                    OpDepth depth) noexcept {
        const SchemaHash schema_hash = op.entry().schema_hash;
        const ShapeHash shape_hash = op.entry().shape_hash;
        // The replay and the record read the tail in its slot, and each other path takes a copy.
        ::fixy::Option<ReplayStep> replayed =
            replay_.with_compiled([schema_hash, shape_hash, &live = ::fixy::as_const(op), &bound = bound_scalars_,
                                   &tail = op_record_stack_.live_tail()](CompiledScope& scope) noexcept {
                return replay_op_(scope, schema_hash, shape_hash, live, bound, tail);
            });
        return std::move(replayed).match(
            [this, &fg, &op](ReplayStep step) -> DispatchResult {
                return step.match(
                    [this, &op](MatchedStep matched) noexcept {
                        op_record_stack_.drop_live_tail();
                        if (op_record_stack_.has_watched_outputs()) [[unlikely]]
                            note_watched_op_(matched.op_index().value(), op);
                        return DispatchResult::compiled(matched);
                    },
                    [this, &fg, &op]() -> DispatchResult {
                        const ScalarTail tail = op_record_stack_.take_tail_if_live();
                        return handle_divergence_(fg, op, tail);
                    });
            },
            [this, &fg, &op, scope_hash, callsite_hash, depth]() -> DispatchResult {
                if (pending_region_.has_region() || pending_activation_.is_held()) {
                    const ScalarTail tail = op_record_stack_.take_tail_if_live();
                    return dispatch_transition_(fg, op, scope_hash, callsite_hash, depth, tail);
                }
                (void)record_live_tail_(fg, op, scope_hash, callsite_hash, depth);
                return DispatchResult::record();
            });
    }

    // Keeps the storages and the requests of the live op, which matched the op of the
    // region at matched, for the watch.  Linear in the tensors of the op.
    [[gnu::cold]] void note_watched_op_(OpIndex matched, ValidatedOp const& op) noexcept {
        watched_outputs_.note(matched, op);
        watched_empties_.note(matched, op);
        watched_requests_.note(matched, op);
        static_cast<void>(replay_.context().with_active_region(
            [matched, &op, &slots = watched_slots_](RegionNode const& region) noexcept {
                slots.note(matched, region.op_at(matched.raw()), op);
            }));
    }

    // The dispatch of a built op with a mark: the entry starts on the stack from the
    // same source, and the op takes dispatch_marked_.
    //
    // This step only joins two functions that compile for speed: the build of the entry and
    // dispatch_marked_.  It has the cold mark, so the compiler takes its call for the exception
    // in dispatch_built_held_.  With no mark, the replay of an op with no tail gets other
    // registers and other inlined functions, and about nine instructions more.
    template <uint32_t Capacity, class Build>
    [[nodiscard]] CRUCIBLE_COLD DispatchResult dispatch_built_marked_(VigilFgCtx const& fg,
                                                                      RecordedOpSource<Capacity, Build> const& source,
                                                                      ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                                      OpDepth depth) {
        return source.with_local_op([this, &fg, scope_hash, callsite_hash, depth](ValidatedOp const& op) noexcept {
            return dispatch_marked_(fg, op, scope_hash, callsite_hash, depth);
        });
    }

    // Records one built op: one frame opens the two producer sides, the log
    // reserves the places of the records, the ring reserves its head slot, the
    // source builds the entry in that slot, the log takes the records, and the
    // slot commits with the index of the records.  A full buffer refuses the op
    // before the build, so the op stands in each buffer or in none, as for
    // try_record, and the build keeps no value for a refusal after it.  The lap
    // body reaches no part of this Vigil, and it gets the producer end of the
    // log and the places as arguments.
    template <uint32_t Capacity, class Build>
    [[gnu::hot]] CRUCIBLE_INLINE void
    record_built_(VigilFgCtx const& fg, RecordedOpSource<Capacity, Build> const& source, ScopeHash scope_hash,
                  CallsiteHash callsite_hash, OpDepth depth) noexcept {
        const RecordProof proof = producer_claim_.prove_sole_writer<RecordProducerRole>(fg);
        const TraceRing::ReservedEnd end = ::fixy::concurrent::with_held_ends(
            ring_.producer_side(), proof, meta_log_.producer_side(), proof,
            [&source, scope_hash, callsite_hash, depth] [[gnu::always_inline]] (TraceRing::Producer & ring,
                                                                                MetaLog::Producer & log) noexcept {
                CRUCIBLE_LET_ELSE(places, MetaLog::try_reserve_records(log, source.record_run()),
                                  TraceRing::ReservedEnd::dropped);
                return TraceRing::with_reserved_entry(
                    ring, source.entry_build(),
                    [records = source.op_records(), scope_hash, callsite_hash, depth] [[gnu::always_inline]] (
                        ::foundation::core::LapRef<TraceRing::Entry> lap, MetaLog::Producer & lent_log,
                        MetaLog::ReservedRecords & lent_places) noexcept {
                        // An entry whose counts are not the ones of the records ends the process here.
                        static_cast<void>(records.op_of(lap));
                        return ::fixy::some(
                            TraceRing::SlotColumns{.meta_start = MetaLog::put_records(lent_log, std::move(lent_places)),
                                                   .scope_hash = scope_hash,
                                                   .callsite_hash = callsite_hash,
                                                   .depth = depth});
                    },
                    log, places);
            });
        if (end != TraceRing::ReservedEnd::committed) [[unlikely]]
            record_built_again_(fg, source, scope_hash, callsite_hash,
                                RefusedRecord{.depth = depth,
                                              .full = end == TraceRing::ReservedEnd::full ? FullBuffer::trace_ring
                                                                                          : FullBuffer::log_records});
    }

    // The cold end of record_built_: the entry starts again on the stack, and the op goes to
    // record_again_.
    template <uint32_t Capacity, class Build>
    CRUCIBLE_COLD void record_built_again_(VigilFgCtx const& fg, RecordedOpSource<Capacity, Build> const& source,
                                           ScopeHash scope_hash, CallsiteHash callsite_hash,
                                           RefusedRecord refused) noexcept {
        source.with_local_op([this, &fg, scope_hash, callsite_hash, refused](ValidatedOp const& op) noexcept {
            static_cast<void>(record_again_(fg, op, scope_hash, callsite_hash, refused));
        });
    }

    // The cold path of a built op whose replay diverged: the entry starts
    // again on the stack, and the op goes to the divergence of dispatch_op.
    template <uint32_t Capacity, class Build>
    [[nodiscard]] CRUCIBLE_COLD DispatchResult diverge_built_(VigilFgCtx const& fg,
                                                              RecordedOpSource<Capacity, Build> const& source) {
        return source.with_local_op([this, &fg](ValidatedOp const& op) noexcept { return handle_divergence_(fg, op); });
    }

    // The cold path of a built op that meets a pending region or an
    // activation: the entry starts again on the stack, and the op goes to the
    // transition of dispatch_op.
    template <uint32_t Capacity, class Build>
    [[nodiscard]] CRUCIBLE_COLD DispatchResult transit_built_(VigilFgCtx const& fg,
                                                              RecordedOpSource<Capacity, Build> const& source,
                                                              ScopeHash scope_hash, CallsiteHash callsite_hash,
                                                              OpDepth depth) {
        return source.with_local_op([this, &fg, scope_hash, callsite_hash, depth](ValidatedOp const& op) noexcept {
            return dispatch_transition_(fg, op, scope_hash, callsite_hash, depth);
        });
    }

    // The body of with_active_region: it lends the newest region to body.  The
    // producer thread is the one writer of the requested reset, so on that
    // thread the comparison cannot race it.  The store keeps the region of a
    // record in the slot as the handed region (BackgroundThread::RegionMarks),
    // and the lease of taken_ keeps the region that the producer took.
    template <class Body>
        requires RegionReadBody<Body>
    [[nodiscard]] RegionReadAnswer<Body> with_newest_region_(VigilFgCtx const& /*fg*/, Body&& body) const noexcept {
        for (PendingRegion::Publication const& published : pending_region_.look()) {
            // The foreground reads a region of the pipeline only as const.
            if (published.terms.reset_point == bg_.shared().requested_reset())
                return answer_region_read(*published.stored->region, static_cast<Body&&>(body));
        }
        return held_regions_.with_region(taken_, static_cast<Body&&>(body));
    }

    // The store part of load.  The store is a template parameter, so each
    // member of the store resolves where a caller instantiates load, and
    // this header needs only the declaration of the store.
    template <class Ctx, class Store>
    [[nodiscard]] static ::fixy::Option<DagRef<RegionNode>>
    load_head_(Ctx const& ctx, ::foundation::effects::Alloc a, Store& store, ::fixy::BumpArena<DagArena>& arena) {
        if (store.empty()) return ::fixy::none;
        auto open_view = store.mint_open_view(ctx);
        // A refusal gives no region, and the report tells the person why the
        // store gave no region of its head.
        const auto loaded = store.load_content_addressed(ctx, open_view, a, store.head(), arena);
        return loaded.match(
            [](auto const& payload) -> ::fixy::Option<DagRef<RegionNode>> {
                return ::fixy::Option<DagRef<RegionNode>>::some(payload.get());
            },
            [](LoadError reason) -> ::fixy::Option<DagRef<RegionNode>> {
                ::fixy::report(::fixy::Sink::Err, "[crucible] the Cipher store gives no region of its head: {}\n",
                               load_error_text(reason));
                return ::fixy::none;
            });
    }

    // Opens the store of the configuration and the watchdog of the policy,
    // and gives the numerics of the start of the pipeline.  The initializer
    // of bg_ calls it before the start, while each other member is complete.
    // The body is in src/Vigil.cpp.
    [[nodiscard, gnu::cold]] FoldableNumericsHash prepare_start_(::fixy::InitLoadCtx const& startup,
                                                                 ::fixy::Option<WatchdogStart>&& watchdog);

    // Runs on the background thread when a new region is ready.  It must
    // not touch the persistence store: that owns mutable resident-cache and
    // log state and belongs to the foreground.  The background thread hands
    // over its own context, so the observation acts under a context the
    // caller holds, not one built here.
    //
    // Commits and activates a transaction for a region that is not the one of the
    // active transaction, publishes the region to the foreground, and observes
    // the watchdog when it is loaded.  The body is in src/Vigil.cpp.
    [[gnu::cold]] void on_region_ready(MakeRegionCtx const& ctx, BackgroundThread::PublishStage const& stage,
                                       BackgroundThread::PublishedRegion const& published) noexcept;

    // True when the active transaction holds the region of the key.
    [[gnu::cold, nodiscard]] bool is_region_of_active_tx_(BackgroundThread::PublishStage const& stage,
                                                          BackgroundThread::RegionKey key) const noexcept;

    // Gives the regions that this Vigil holds to a sweep of the region store,
    // on the publish stage (BackgroundThread::RegionMarksCall).
    //
    // The words of the foreground that it reads are the publication slot, the
    // sequence of held_regions_ and its cells, and each one is an atomic.  The
    // transaction log and the record of the published region belong to the
    // publish stage.  It takes no lock and waits for nothing: when the
    // foreground writes held_regions_ at this time, the marks say so and name
    // no holder of it.  The body is in src/Vigil.cpp.
    [[gnu::cold, nodiscard]] BackgroundThread::RegionMarks
    read_region_marks_(BackgroundThread::PublishStage const& stage) noexcept;

    // Makes a region from outside the pipeline active: the region of a
    // rollback or of a load, from the store word of the region or the slot
    // of its load.  The caller first requests a mark at the current point, so
    // each region that the pipeline cut before it is stale.  The region takes
    // the lease of taken_ before any other holder changes, so the first write
    // of the leases after the get names it (the life of a region of
    // crucible/HeldRegions.h).  Then the region in the slot goes to the cache,
    // the alignment walk closes, and the context replays the region, or
    // records when the region has no memory plan, or when the host refuses
    // the table of its slots.  The body is in
    // src/Vigil.cpp.  The lease of the Vigil keeps a Ref of the region, so the
    // region carries the mark.
    [[gnu::cold]] void adopt_region_(VigilFgCtx const& fg, Origin origin,
                                     RegionNode const& region CRUCIBLE_LIFETIMEBOUND);
    void adopt_region_(VigilFgCtx const& fg, Origin origin, RegionNode const&& region) =
        delete("the Vigil keeps a Ref of the region, and a temporary region ends at the end of the call");

    // Ends the arena of each load whose slot no lease of the foreground
    // names.  Runs on the producer thread before each load.  Complexity:
    // O(LOAD_SLOTS * HeldRegions::CAP).
    [[gnu::cold]] void release_unheld_loads_() noexcept {
        for (const LoadSlot slot : loads_.indices()) {
            if (loads_.at(slot).is_some() && !held_regions_.names_load(slot)) loads_.set(slot, ::fixy::none);
        }
    }

    // A slot of loads_ that holds no arena.  The leases name at most
    // HeldRegions::HOLDERS loads, and the release before the load left an
    // arena only for a slot that a lease names.  So one slot of LOAD_SLOTS is
    // free for the new load.
    [[nodiscard, gnu::cold]] LoadSlot free_load_slot_() const noexcept {
        for (const LoadSlot slot : loads_.indices()) {
            if (loads_.at(slot).is_none()) return slot;
        }
        ::fixy::fatal("a load of a Vigil found no free slot for its arena, although the leases name at most {} loads",
                      HeldRegions::HOLDERS);
    }

    // The data slots of the active region, in the order of the ops, and the
    // next slot of the iteration, at most the count of the slots.  Each
    // activation and each switch of a region writes them
    // (register_inputs_from_region_), and replay_op_ walks them.  Only the
    // producer thread reads or writes them.  The reads of the external slots
    // stand in the replay context, beside the active region.
    //
    // next_op is the op of the next slot, or no op past the last slot.  A
    // replayed op before it binds no scalar, so one compare tells it, in a
    // region with scalars and in one with none.  The walk of an op moves next
    // alone, and it calls move_to at its end.
    //
    // The list is a holder of a HeapArray (foundation/core/Keyed.h).  It holds
    // the array and the one key of its frames, and it lends a slot in place
    // through its element door.  The gate of the door refuses a body that
    // reaches the list, so no body of a slot replaces the list under it.
    struct BoundScalars {
        struct SlotsBrand final {};

        ::foundation::core::Keyed<::foundation::core::HeapArray<BoundScalar>, SlotsBrand> slots{};
        uint32_t next = 0;
        OpIndex next_op = OpIndex::none();

        // Puts the cursor at the slot at position, or at the end of the list.
        void move_to(uint32_t position) noexcept {
            next = position;
            next_op = slots.with_element(
                position, [](BoundScalar& slot) noexcept { return slot.op; }, [] noexcept { return OpIndex::none(); });
        }
    };

    // The scalars of the last ALIGNMENT_K ops that belonged to a match of an alignment.  The
    // ops of a match run eagerly before the region is active, so the replay binds nothing for
    // them.  The activation takes the values of their data slots from here.
    //
    // The alignment notes an op only when a match has the op.  A match that goes on after a
    // mismatch keeps the longest border (restart_after_mismatch_), so each op of it was in a
    // match when the alignment read it.  The ops of a match stand in a row in the stream, and
    // it has at most ALIGNMENT_K of them.  So the last notes are exactly the ops of the match,
    // and an op that matches nothing costs nothing here.  Only the producer thread reads or
    // writes them.
    struct AlignedScalars {
        ::fixy::FixedArray<::fixy::FixedArray<int64_t, kScalarSlots>, ALIGNMENT_K> inline_values{};
        ::fixy::FixedArray<ScalarTail, ALIGNMENT_K> tails{};
        // The place of the next op.  The op before it is the newest one.
        uint32_t next = 0;

        // Keeps the scalars of the op in the place of the oldest one.  Few ops have a tail, so
        // the copy of a tail runs only for a tail with a scalar and over one.  O(1).
        void note(ValidatedOp const& op, ScalarTail const& tail) noexcept {
            const ::fixy::Index<ALIGNMENT_K> place = place_(next);
            inline_values.set(place, op.entry().scalar_values);
            if (!tail.empty() || !tails.at(place).empty()) tails.set(place, tail);
            next = (next + 1) % ALIGNMENT_K;
        }

        // The place of the op at index of a match of aligned ops.  O(1).
        [[nodiscard]] ::fixy::Index<ALIGNMENT_K> place_of_match(OpIndex index, uint32_t aligned) const noexcept {
            CRUCIBLE_FATAL_INVARIANT(index.raw() < aligned && aligned <= ALIGNMENT_K);
            return place_((next + ALIGNMENT_K - aligned + index.raw()) % ALIGNMENT_K);
        }

    private:
        [[nodiscard]] static ::fixy::Index<ALIGNMENT_K> place_(uint32_t place) noexcept {
            return ::fixy::Index<ALIGNMENT_K>::check(place).expect("a remainder is below its divisor");
        }
    };

    // Where the ops of an iteration ran before a replay of a region starts inside it, and
    // which place then has the values of their data slots.
    enum class EarlierOps : uint8_t {
        // The replay starts at the first op, so no op ran.
        none,
        // The ops ran eagerly while the alignment matched them (AlignedScalars).
        aligned,
        // The ops replayed in the region before a switch, and its list has their values.  The
        // two regions have one guard word at each of these ops, and the word holds the data
        // slots of an op.  So the two lists have the same slots up to the op of the switch.
        replayed,
    };

    // The storage of one output of an op that the replay matched during a
    // watch, and the place of the output in the region.
    struct WatchedOutput {
        StorageKey storage{};
        OpIndex op{};
        uint16_t position = 0;
        uint16_t pad = 0;
    };

    // The outputs of a watch (start_output_watch): the first count elements of
    // outputs, in the order of the ops.  The start makes one element for each
    // output of the region.  An output past them comes from a second iteration
    // or from another region, so the watch then misses an output and answers
    // nothing.  Only the producer thread reads or writes it.
    struct WatchedOutputs {
        ::fixy::HeapArray<WatchedOutput, ::fixy::UntilReplaced> outputs{};
        uint32_t count = 0;
        bool has_each_output = false;

        // Starts a watch with an element for each output of the region.
        void restart(::fixy::HeapArray<WatchedOutput> fresh) noexcept {
            outputs = std::move(fresh);
            count = 0;
            has_each_output = true;
        }

        // Keeps the storage of each output of the live op, which matched the
        // op of the region at matched.  Linear in the outputs of the op.
        void note(OpIndex matched, ValidatedOp const& op) noexcept {
            uint32_t record = 0;
            for (TensorMeta const& meta : op.metas()) {
                const uint32_t inputs = op.entry().num_inputs;
                if (record >= inputs) {
                    if (count >= outputs.size()) {
                        has_each_output = false;
                        return;
                    }
                    outputs.set(count, WatchedOutput{.storage = storage_key(meta),
                                                     .op = matched,
                                                     .position = ::fixy::narrow<uint16_t>(record - inputs)
                                                                     .expect("an entry counts its outputs in 16 bits"),
                                                     .pad = 0});
                    ++count;
                }
                ++record;
            }
        }

        // The newest output that holds the storage, or none.  Linear in the
        // outputs.
        [[nodiscard]] ::fixy::Option<WatchedOutput> find(StorageKey const& storage) const noexcept {
            if (!has_each_output) return ::fixy::none;
            for (uint32_t later = count; later > 0; --later) {
                const WatchedOutput output =
                    *outputs.get(later - 1).expect("a watched output is below the count of the outputs");
                if (output.storage == storage) return ::fixy::some(output);
            }
            return ::fixy::none;
        }
    };

    // One tensor with no data address of a watch (start_output_watch): the
    // generation of its storage, the op, and the position of the tensor among the
    // inputs and then the outputs of the op.
    struct WatchedEmpty {
        StorageGeneration storage{};
        OpIndex op{};
        uint32_t position = 0;
    };

    // The tensors with no data address of the last iteration of a watch: the first
    // count elements of tensors, in the order of the ops.  A tensor with no element
    // is one, and so is a wrapped number, which nobody asks for.  The start makes
    // one element for each of them in the region.  With one more, the live op has
    // an output that the region does not have, so the watch answers nothing.
    struct WatchedEmpties {
        ::fixy::HeapArray<WatchedEmpty, ::fixy::UntilReplaced> tensors{};
        uint32_t count = 0;
        bool has_each_tensor = false;

        // Starts a watch with an element for each such tensor of the region.
        void restart(::fixy::HeapArray<WatchedEmpty> fresh) noexcept {
            tensors = std::move(fresh);
            count = 0;
            has_each_tensor = true;
        }

        // Keeps each such tensor of the live op, which matched the op of the region
        // at matched.  The first op of an iteration forgets the iteration before.
        // Linear in the tensors of the op.
        void note(OpIndex matched, ValidatedOp const& op) noexcept {
            if (matched == OpIndex{0}) count = 0;
            uint32_t position = 0;
            for (TensorMeta const& meta : op.metas()) {
                if (meta.data_ptr.is_none()) {
                    if (count >= tensors.size()) {
                        has_each_tensor = false;
                        return;
                    }
                    tensors.set(count,
                                WatchedEmpty{.storage = meta.storage_generation, .op = matched, .position = position});
                    ++count;
                }
                ++position;
            }
        }

        // The storage of the tensor at a position of an op, or none.  Linear in the
        // tensors.
        [[nodiscard]] ::fixy::Option<StorageGeneration> find(OpIndex op, uint32_t position) const noexcept {
            if (!has_each_tensor) return ::fixy::none;
            for (uint32_t index = 0; index < count; ++index) {
                const WatchedEmpty tensor = *tensors.get(index).expect("a kept tensor is below the count");
                if (tensor.op == op && tensor.position == position) return ::fixy::some(tensor.storage);
            }
            return ::fixy::none;
        }
    };

    // The storage of each slot of the region in the iteration of a watch
    // (start_output_watch).  A slot of a region is one storage of its iteration.
    // So an iteration that brings two storages to one slot runs another program
    // than the one of the region: an op reads another storage of the program, or
    // the result of another op, than the region says.  A plan of the region
    // would read one of the two storages in both places.
    //
    // The compare takes the key of the storage, so two views of one storage at
    // two offsets are one storage.  The guard of the op holds the offset.  Two
    // slots with one storage are no difference: each op of a plan then gets the
    // tensor that the forward gave it.  Only the producer thread reads or writes
    // the slots.
    struct WatchedSlots {
        ::fixy::HeapArray<::fixy::Option<StorageKey>, ::fixy::UntilReplaced> storages{};
        bool has_other_storage = false;

        // Starts a watch with an element for each slot of the plan.
        void restart(::fixy::HeapArray<::fixy::Option<StorageKey>> fresh) noexcept {
            storages = std::move(fresh);
            has_other_storage = false;
        }

        // Keeps or compares the storage of each input and each output of the
        // live op, which matched the op recorded of the region.  The first op of
        // an iteration forgets the storages of the one before.  Linear in the
        // tensors of the op, and in the slots for the first op.
        void note(OpIndex matched, TraceEntry const& recorded, ValidatedOp const& live) noexcept {
            if (matched == OpIndex{0}) {
                for (std::size_t slot = 0; slot < storages.size(); ++slot)
                    storages.set(slot, ::fixy::Option<StorageKey>{::fixy::none});
            }
            const uint32_t inputs = live.entry().num_inputs;
            uint32_t record = 0;
            for (TensorMeta const& meta : live.metas()) {
                const bool is_input = record < inputs;
                note_storage_(is_input ? recorded.input_slot_ids() : recorded.output_slot_ids(),
                              is_input ? record : record - inputs, meta);
                ++record;
            }
        }

        // The storage of a slot, or none for a slot that no op met.  O(1).
        [[nodiscard]] ::fixy::Option<StorageKey> find(SlotId slot) const noexcept {
            if (slot.raw() >= storages.size()) return ::fixy::none;
            return *storages.get(slot.raw()).expect("the slot is below the count of the slots");
        }

    private:
        // A tensor with no memory has no slot, and the live op can have an output
        // that the op of the region does not have.
        void note_storage_(::fixy::View<const SlotId> slots, uint32_t position, TensorMeta const& meta) noexcept {
            if (meta.data_ptr.is_none()) return;
            const auto live = ::fixy::Option<StorageKey>::some(storage_key(meta));
            for (auto const& slot : slots.get(position)) {
                if (slot->raw() >= storages.size()) continue;
                const ::fixy::Option<StorageKey> held =
                    *storages.get(slot->raw()).expect("the slot is below the count of the slots");
                if (held.is_none())
                    storages.set(slot->raw(), live);
                else if (!(held == live))
                    has_other_storage = true;
            }
        }
    };

    // The requests for a gradient and the grad mode of each op of the region in the last
    // iteration of a watch (start_output_watch).  Only the producer thread reads or writes them.
    struct WatchedOps {
        ::fixy::HeapArray<WatchedRequests, ::fixy::UntilReplaced> ops{};

        // Starts a watch with an element for each op of the region.
        void restart(::fixy::HeapArray<WatchedRequests> fresh) noexcept { ops = std::move(fresh); }

        // Keeps the requests of the live op, which matched the op of the region at
        // matched.  The first op of an iteration forgets the iteration before.  Linear
        // in the tensors of the op, and in the ops for the first one.
        void note(OpIndex matched, ValidatedOp const& op) noexcept {
            for (std::size_t index = 0; matched == OpIndex{0} && index < ops.size(); ++index)
                ops.set(index, WatchedRequests{});
            if (matched.raw() >= ops.size()) return;
            WatchedRequests requests{
                .asking = 0, .is_known = true, .is_grad_enabled = op.entry().op_flags.is_grad_enabled(), .pad = {}};
            uint32_t position = 0;
            for (TensorMeta const& meta : op.metas()) {
                if (position == WatchedRequests::kPositions) return;
                requests.asking |= uint64_t{meta.requires_grad ? 1U : 0U} << position;
                ++position;
            }
            ops.set(matched.raw(), requests);
        }

        // The requests of an op, or unknown ones.  O(1).
        [[nodiscard]] WatchedRequests find(OpIndex op) const noexcept {
            if (op.raw() >= ops.size()) return WatchedRequests{};
            return *ops.get(op.raw()).expect("the op is below the count of the ops");
        }
    };

    // The type of the tail of an op that has none.  The hot path of a dispatch
    // gives it, because an op with a tail takes dispatch_marked_.
    struct NoTail final {};

    // True for the type of a tail that a bind takes: a ScalarTail, which can be
    // empty, or NoTail.
    template <class Tail>
    static constexpr bool is_live_tail = std::same_as<Tail, ScalarTail> || std::same_as<Tail, NoTail>;

    // Binds the inputs of the op that the replay matched to the live op: each
    // external tensor to the data of the live op, and each data slot to the
    // value of the live op.  An external is a tensor that no op of the region
    // writes, such as a parameter or a batch of the data loader, and its
    // address can change from one iteration to the next.  But an op that reads
    // another storage than the region does there is an op of another program, and
    // its step is DIVERGED (CompiledScope::advance_over).  A data scalar, such
    // as a step size, can change its value from one iteration to the next.
    // The activation lists each read of an external
    // (CompiledScope::list_external_reads) and each data slot (BoundScalars),
    // in the order of the ops, and two cursors walk the lists once in each
    // iteration.  An op with no data slot costs one compare for them.  The
    // cursors go back to the start at op 0 and when the iteration completes.
    // O(1) for each op, and O(the reads and the slots) for the iteration.
    //
    // The advance and the binds run in one compiled scope of the context, so
    // one test of the mode serves them.  The body of the scope reaches the data
    // slots of this Vigil and no other part of it, because this Vigil holds the
    // context.  A DIVERGED step binds no data slot.  When the guard refused the op, it
    // binds no external slot either.  An op that reads another storage can bind the
    // inputs before that one, and then the replay ends.
    //
    // tail is the tail of the live op (crucible/ScalarTail.h), which can be
    // empty, or NoTail.  An op with a tail takes dispatch_marked_, so the hot
    // path gives NoTail.  Its binds then test no tail, and their one call for a
    // scalar of a tail is a refusal, which does not return.
    template <class Tail>
        requires is_live_tail<Tail>
    [[nodiscard]] CRUCIBLE_INLINE static ReplayStep replay_op_(CompiledScope& scope, SchemaHash schema_hash,
                                                               ShapeHash shape_hash, const ValidatedOp& op,
                                                               BoundScalars& bound, Tail const& tail) {
        // A new iteration starts the cursor of the data slots again.  The COMPLETE of
        // bind_matched_op_ does that too, but the switch of a region advances the engine
        // with no bind, so a rewind can pass that function by.
        const ReplayStep step = scope.advance_over(schema_hash, shape_hash, op,
                                                   [&bound] [[gnu::always_inline]] () noexcept { bound.move_to(0); });
        step.match([&op, &bound, &tail] [[gnu::always_inline]] (
                       MatchedStep matched) noexcept { bind_matched_op_(matched, op, bound, tail); },
                   [] [[gnu::always_inline]] () noexcept {});
        return step;
    }

    // The tail of an op with no tail.
    static constexpr ScalarTail kNoTail{};

    // The binds of the data slots of replay_op_ for the op of a step that matched.
    //
    // The guard of the op matched the tags and the positions of its tail,
    // which the digest of its entry folds, so the region op has a scalar of
    // its tail for each scalar of the live tail.  Two refusals hold that rule
    // in each build, and each ends the process, because a bind with no value
    // would replay the value of an earlier iteration with no sign:
    //   - a region op with a scalar of a tail, and a live op with no tail
    //   - a live op with a tail, and a region op that binds none of it.
    // A recording path that gives no tail for an entry that overflows
    // reaches the first.  A path that gives a tail to the wrong op reaches
    // the second.
    template <class Tail>
        requires is_live_tail<Tail>
    CRUCIBLE_INLINE static void bind_matched_op_(MatchedStep matched_step, const ValidatedOp& op, BoundScalars& bound,
                                                 Tail const& tail) {
        const uint32_t matched = matched_step.op_index().value().raw();
        // One compare tells an op that binds no scalar.  The branch states no
        // likelihood, because a model that adds or scales by a constant in each
        // layer binds a scalar in many of its ops.
        //
        // The cursor passes the slots of the earlier ops, writes the value of
        // each slot of the live op, and stops at the first slot of a later op.
        // The element door of each step lends the slot at the cursor in
        // place, and its none arm stops the walk at the end of the list.  The
        // guard matched the tags and the data slots of the live op, and an
        // entry stores each of its five slots, so each read is in bounds.
        enum class SlotStep : uint8_t {
            Stop,
            Next,
            // The next slot, after a bind of a scalar of the tail.
            NextOfTail,
        };
        uint32_t tail_binds = 0;
        if (bound.next_op.raw() <= matched) {
            for (;;) {
                const SlotStep step = bound.slots.with_element(
                    bound.next,
                    [matched, &op, &tail](BoundScalar& slot) noexcept {
                        if (slot.op.raw() > matched) return SlotStep::Stop;
                        if (slot.op.raw() != matched) return SlotStep::Next;
                        slot.value = live_value_of_(slot, op.entry().scalar_values, tail);
                        return slot.place.is<TailIndex>() ? SlotStep::NextOfTail : SlotStep::Next;
                    },
                    [] noexcept { return SlotStep::Stop; });
                if (step == SlotStep::Stop) break;
                if (step == SlotStep::NextOfTail) [[unlikely]]
                    ++tail_binds;
                ++bound.next;
            }
            bound.move_to(bound.next);
        }
        if constexpr (std::same_as<Tail, ScalarTail>) {
            // The second refusal: a live op with a tail whose region op bound fewer data
            // scalars of the tail than the tail holds.
            CRUCIBLE_FATAL_INVARIANT(tail_binds == tail.data_count());
        }
        if (matched_step.completes_region()) bound.move_to(0);
    }

    // The value of the live op for a data slot of the region: one of the inline
    // values of its entry, or a scalar of its tail.  O(1).
    template <class Tail>
        requires is_live_tail<Tail>
    [[nodiscard]] CRUCIBLE_INLINE static int64_t
    live_value_of_(BoundScalar const& slot, ::fixy::FixedArray<int64_t, kScalarSlots> const& inline_values,
                   Tail const& tail) noexcept {
        return slot.place.match(
            [&inline_values](ScalarSlot inline_slot) noexcept { return inline_values.at(inline_slot.value()); },
            [&tail, position = slot.position](TailIndex tail_index) noexcept {
                return bind_tail_scalar_(tail, tail_index, position);
            });
    }

    // The value of the scalar at tail_index of the live tail, for a bound
    // scalar of the region at position.  A live op with no tail, or a tail
    // whose scalar at that index has another position or another role than
    // DATA, ends the process: the
    // first refusal of bind_matched_op_.
    [[nodiscard]] static int64_t bind_tail_scalar_(ScalarTail const& tail, TailIndex tail_index,
                                                   uint8_t position) noexcept {
        CRUCIBLE_FATAL_INVARIANT(tail_index.raw() < tail.size());
        const ScalarTailSlot live = tail.slot(tail_index);
        CRUCIBLE_FATAL_INVARIANT(live.position == position && live.role == TailRole::DATA);
        return live.value;
    }

    // The first refusal of bind_matched_op_ for an op whose type says that it has
    // no tail.  No value exists, so the call does not return.
    [[noreturn]] CRUCIBLE_COLD static int64_t bind_tail_scalar_(NoTail, TailIndex, uint8_t) noexcept {
        ::fixy::fatal("a region op binds a scalar of a tail, and the live op has no tail");
    }

    // The cold dispatch paths below are noinline so the hot path needs no
    // callee-saved registers for them.

    // Looks the diverging shape up in the region cache, tries to switch to a
    // matching region, and falls back to recording.
    //
    // The divergent operation is deliberately not recorded, as the tail of
    // this function says.  A switch to a region that matches the op binds the
    // inputs of the op to the new region, as a match of dispatch_op does.  The
    // op comes by value, as in dispatch_transition_, so the op of dispatch_op
    // has no address outside its frame.
    //
    // tail is the tail of the op (dispatch_marked_), which a switch binds.
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE DispatchResult handle_divergence_(VigilFgCtx const& fg, ValidatedOp op,
                                                                                 ScalarTail const& tail = kNoTail) {
        const SchemaHash schema_hash = op.entry().schema_hash;
        const ShapeHash shape_hash = op.entry().shape_hash;
        const uint32_t div_pos = replay_.context().engine().ops_matched();
        // The guard matched the op, so the op diverged because it reads another storage
        // than the region does there (CompiledScope::advance_over).
        const bool reads_other_storage = replay_.context().engine().matches_guard(schema_hash, shape_hash);

        // A region the background thread published while the context was
        // compiled is still in the slot, because the replay branch of
        // dispatch_op never reads it.  Leave it there and the first dispatch
        // after this reset consumes it and aligns against it.  That re-enters
        // replay on the trace this divergence just invalidated.  Worse,
        // alignment records nothing, so the background thread never receives
        // the new trace it needs to build a region that matches.
        //
        // Its ops are not worthless, so it goes to the region cache rather
        // than the floor.  find_alternate below can then pick it, but only
        // through try_switch_region_, which first verifies that every op
        // before the divergence position is identical.  The op of a divergence by
        // a storage takes no region of the cache, and the next regions come after
        // the reset.
        //
        // The pipeline can still publish a region of ops recorded before
        // the reset request below.  The reset point of that region is not
        // the requested point, so consume_pending_region_ caches it too.
        cache_pending_region_();
        is_forward_recorded_ = false;
        end_region_of_running_model_();

        // Alignment state is foreground-only, and it describes a partial walk
        // into a region this reset abandons.  No path compiles the context
        // while a walk is open: an alignment closes its walk when it
        // activates, and adopt_region_ closes it for a rollback or a load.
        // The reset here keeps that rule local to this function.
        held_regions_.drop(pending_activation_);
        alignment_pos_ = alignment_pos_at(0);
        alignment_ops_ = 0;

        // The context is compiled, so it replays a region, and the lease of
        // its guard holds it.
        //
        // A region whose ops the program runs on other storages leaves the cache, and
        // the Vigil takes no other region in its place.  Each region with these ops can
        // have the storages of the earlier program, and the guard does not tell.  So a
        // switch among them would go on in each iteration, and the pipeline would get no
        // op of the program that runs.
        if (reads_other_storage) {
            region_cache_.drop(held_regions_, hash_in_context_());
        } else {
            region_cache_.insert(held_regions_, replay_.context().active_lease());
        }

        // Look for a cached region that matches at the divergence position,
        // excluding the current one.  The search reads the current region in
        // the body that lends it, while the lease of the guard holds it.
        const ::fixy::Option<RegionCache::Slot> alt =
            reads_other_storage
                ? ::fixy::Option<RegionCache::Slot>{::fixy::none}
                : replay_.context()
                      .with_active_region([&cache = ::fixy::as_const(region_cache_),
                                           &held = ::fixy::as_const(held_regions_), div_pos, schema_hash,
                                           shape_hash](RegionNode const& diverged) noexcept {
                          return cache.find_alternate(held, div_pos, schema_hash, shape_hash,
                                                      ConstRegionLink::some(::fixy::to(diverged)));
                      })
                      .expect("a compiled context replays a region");

        bool is_switched = false;
        for (const RegionCache::Slot slot : alt)
            is_switched = try_switch_region_(fg, slot, div_pos);
        if (is_switched) {
            // The switch leaves the context compiled, so advance past the
            // divergent op.
            const ReplayStep step = replay_
                                        .with_compiled([schema_hash, shape_hash, &live = ::fixy::as_const(op),
                                                        &bound = bound_scalars_, &tail](CompiledScope& scope) noexcept {
                                            return replay_op_(scope, schema_hash, shape_hash, live, bound, tail);
                                        })
                                        .expect("a switch of region leaves the context compiled");
            for (const MatchedStep matched : step.matched())
                return DispatchResult::compiled(matched);
            // Diverging twice in a row falls through to the reset below.  The guard of the
            // alternative region matches the op, so the second cause is a storage.  The rows
            // of the external storages start empty at a switch, so only an op with two
            // external reads comes here.  The reset keeps the first cause, which is a restart,
            // and the Vigil records the next ops in either case.
        }

        replay_.deactivate(prove_mode_writer_(fg));
        // The reset applies at the point of the divergence: each op in the
        // ring was recorded before it, and the next op comes after it.  A
        // restart refutes the period of the region that diverged, and it
        // names the divergent op, so a later divergence at another op can
        // lift that refutation.  An opaque op of an op that raised is no
        // evidence against that period: the op did not finish, and the next
        // iteration can repeat the period.  So that reset is a mark, which
        // makes each region cut before the point stale and keeps the periods
        // of the detector.  An op that reads another storage is an op of a
        // program with the same ops, and so with the same period, which a restart
        // would refute.  But the ops before it read the storages of the earlier
        // program, and the detector would join them with the ops after it.  The
        // joined iteration is equal to the old region.  So its reset is a gap.
        if (reads_other_storage) {
            bg_.shared().request_gap(ring_total_produced());
        } else if (schema_hash == kOpaqueOpSchema) {
            bg_.shared().request_mark(ring_total_produced());
        } else {
            bg_.shared().request_restart(ring_total_produced(), schema_hash, shape_hash);
        }
        // The divergent op is deliberately not recorded: it would poison the
        // background thread's iteration detector.
        return DispatchResult::record_divergence();
    }

    // Takes the validated op rather than the Entry behind it.  An Entry
    // reference has to pass mint_validated_op again before record_op takes
    // it.  Carrying the op keeps the check of the caller.
    //
    // The op comes by value.  A reference to the op of dispatch_op gives
    // that op an address outside the frame, and then the stack protector
    // puts a canary on each path of dispatch_op.
    //
    // tail is the tail of the op (dispatch_marked_), which the record takes.
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE DispatchResult dispatch_transition_(VigilFgCtx const& fg, ValidatedOp op,
                                                                                   ScopeHash scope_hash,
                                                                                   CallsiteHash callsite_hash,
                                                                                   OpDepth depth,
                                                                                   ScalarTail const& tail = kNoTail) {
        // Between two forwards no op aligns, because the next region starts at an
        // entry.  An open walk ends, and the op goes to the ring.
        if (is_between_forwards_) {
            end_alignment_();
            (void)record_proven_tailed_(fg, op, scope_hash, callsite_hash, depth, tail);
            return DispatchResult::record();
        }
        // A newer region arriving mid-alignment replaces the pending one.  A
        // region with other ops restarts the alignment from zero, because
        // the old partial match means nothing for it.  A region with the same
        // ops keeps the walk (take_published_region_).
        if (pending_region_.has_region()) consume_pending_region_();

        // An alignment that completes activates the region, and the next op
        // is the first op that replays: the front end reads its eager word.
        if (pending_activation_.is_held()) {
            // Nothing is recorded during alignment, because it would create
            // false iteration boundaries in the background detector.  The
            // bound of try_align_ ends an alignment that finds no match.
            is_forward_recorded_ = false;
            try_align_(fg, op, tail);
            if (replay_.context().is_compiled()) return DispatchResult::record_into_region();
            return DispatchResult::record();
        }
        (void)record_proven_tailed_(fg, op, scope_hash, callsite_hash, depth, tail);
        return DispatchResult::record();
    }

    // The body of observe_eager_numerics for a changed word.  The region in
    // the slot and the region of an open alignment were cut under the old
    // word, so they go to the cache, and a replayed region goes there too.
    // The cache keeps them for a return to the old word, and the doors of a
    // replay refuse them under the new word.  The pipeline drops each
    // region cut before the point, so none reaches the slot after it.
    [[gnu::cold]] CRUCIBLE_NOINLINE void change_eager_numerics_(VigilFgCtx const& fg, EagerNumerics live) {
        eager_ = live;
        // A paused region ends as a replayed one does.
        replay_.resume();
        const FoldableNumericsHash numerics = compute_numerics_hash(cfg_.numerics, live);
        cache_pending_region_();
        region_cache_.insert(held_regions_, pending_activation_);
        held_regions_.drop(pending_activation_);
        alignment_pos_ = alignment_pos_at(0);
        alignment_ops_ = 0;
        // The cache takes its lease of a replayed region before the guard of
        // the replay ends its own lease.
        if (replay_.context().is_compiled()) region_cache_.insert(held_regions_, replay_.context().active_lease());
        replay_.change_numerics(prove_mode_writer_(fg), numerics);
        bg_.shared().request_numerics(ring_total_produced(), numerics);
    }

    // The record of the publication slot, copied out at the take: the store
    // word of the region, its node and its reset point.  The foreground keeps
    // no Ref of the record after the take.
    struct TakenRecord {
        RegionWord word;
        DagRef<RegionNode const> region;
        StreamPoint reset_point{};
        IterationDetector::ForwardOwner forward{};
    };

    // Takes the record out of the publication slot, or none from an empty
    // slot.  The record is alive at the moment of the take, when the word of
    // the slot changes: the slot holds the record of the last region that the
    // region callback gave, because each callback replaces it.  So at that
    // moment the region is the last published region, or a later publish made
    // it leave that place after the take.  The store frees such a region only
    // after a later write of the leases of the foreground that does not name
    // it (BackgroundThread::RegionMarks).  The caller copies the record before
    // its next write of the leases, and that write takes the lease of the
    // region (take_published_region_ and cache_pending_region_).  Each
    // publication is taken one time (crucible/PublicationSlot.h), so the count
    // of the waits of the models counts it one time (keep_waited_region_).
    [[nodiscard]] ::fixy::Option<TakenRecord> take_record_() noexcept {
        return pending_region_.take().match(
            [](PendingRegion::Publication taken) noexcept {
                return ::fixy::Option<TakenRecord>::some(TakenRecord{.word = taken.stored->key.word(),
                                                                     .region = taken.stored->region,
                                                                     .reset_point = taken.terms.reset_point,
                                                                     .forward = taken.terms.forward});
            },
            [] noexcept { return ::fixy::Option<TakenRecord>{::fixy::none}; });
    }

    // Moves the region in the slot to the cache, for a caller that knows that
    // each region the slot can hold is stale.  The lease of the cache is the
    // first write of the leases after the take.
    [[gnu::cold]] void cache_pending_region_() {
        take_record_().match(
            [this](TakenRecord stale) noexcept {
                region_cache_.insert(held_regions_, Origin{stale.word}, stale.region);
            },
            [] noexcept {});
    }

    // Moves the published region into foreground-only alignment state.  It
    // does not activate replay; the alignment phase does that.
    //
    // A region whose reset point is not the requested point holds ops
    // recorded before the last divergence.  The publish stage can give it
    // out just before the request, so the check runs here too.  The region
    // goes to the cache, as in handle_divergence_, and an open alignment
    // keeps its state.  The foreground is the one writer of the request, so
    // this read cannot race it.  A region that is not stale is the region
    // that the producer took last (active_region).
    [[gnu::cold]] void consume_pending_region_() {
        for (TakenRecord const taken : take_record_())
            take_published_region_(taken);
    }

    // Puts the region of a model into the context before the first op of its
    // forward (mark_forward_entry).  A region of another model goes to the
    // cache, and the context records when the cache holds no region of this
    // model.  This body and the next one are in src/VigilForwards.cpp.
    void take_region_of_model_(VigilFgCtx const& fg, IterationDetector::ModelNumber model) noexcept;
    // True when the hash is the one of the region of a model.  O(the models).
    [[nodiscard]] bool is_region_of_a_model_(ContentHash hash) const noexcept;
    // Takes the region of the context from the model of the running forward.  A
    // model whose own region diverges has other ops now, so its next entry must
    // not put the region back.  That forward would diverge too, and no forward
    // would be recorded in full again.  A divergence of another region, such as
    // one of a training iteration that calls the model, tells nothing of the ops
    // of the model.  The body is here, because a divergence of a dispatch calls
    // it.
    [[gnu::cold]] void end_region_of_running_model_() noexcept {
        const ::fixy::Index<256> place = place_of_model_(running_model_);
        if (regions_of_models_.at(place) == hash_in_context_()) regions_of_models_.set(place, ContentHash{});
    }
    // The content hash of the region that the context replays, or zero.  The
    // body is here, because a divergence of a dispatch calls it.
    [[nodiscard]] ContentHash hash_in_context_() const noexcept {
        return replay_.context()
            .with_active_region([](RegionNode const& region) noexcept { return region.content_hash; })
            .value_or(ContentHash{});
    }
    // The place of a model in regions_of_models_.
    [[nodiscard]] static constexpr ::fixy::Index<256> place_of_model_(IterationDetector::ModelNumber model) noexcept {
        return ::fixy::Index<256>::check(::fixy::bit_cast<uint8_t>(model)).expect("a byte is below 256");
    }

    // Puts the region of source into the cache, and keeps the regions that a
    // model waits for (waited_regions_).  Models that take turns call for their
    // regions in the order of the publications, so a cache that drops its oldest
    // region would drop each one before its model comes.  With no place, the
    // region does not enter, and its model records again.
    //
    // Each caller takes the body in place.  A call of it at the end of a cold body gives
    // that body an entry in its exception table.  The dispatch library then holds the
    // body in two forms, one with exceptions and one of the archive with none, and
    // test/vessel_boundary/check_inline_copies.py refuses that.
    CRUCIBLE_INLINE void keep_region_(HeldRegions::Holder const& source) noexcept {
        static_cast<void>(region_cache_.insert_beside(held_regions_, source, waited_regions_.view()));
    }

    // Puts the published region of taken_ into the cache for the model at place,
    // which waits for it from now on.  With no free place, each wait ends that is
    // older than the publication before this one for the same model.  That model
    // ran again since then, so the models of the older waits skipped a turn: the
    // program dropped them, or their front end needs no region.  O(the models).
    [[gnu::cold]] void keep_waited_region_(::fixy::Index<256> place) noexcept {
        const uint64_t last_publication = waited_since_.exchange(place, ++waits_begun_);
        if (region_cache_.insert_beside(held_regions_, taken_, waited_regions_.view())) return;
        for (const ::fixy::Index<256> other : ::fixy::IndexRange<256>{})
            if (waited_since_.at(other) < last_publication) waited_regions_.set(other, ContentHash{});
        keep_region_(taken_);
    }

    // Takes a published region and an open alignment off the path of the ops
    // between two forwards: each dispatch tests the slot and the lease of the
    // alignment, so one op moves the region and the later ones find nothing.  The
    // region of the alignment goes to the cache.  It is the region of no model
    // (take_published_region_), and an entry starts only the region of its model.
    [[gnu::cold]] void end_alignment_() noexcept {
        if (pending_region_.has_region()) consume_pending_region_();
        if (!pending_activation_.is_held()) return;
        keep_region_(pending_activation_);
        held_regions_.drop(pending_activation_);
        alignment_pos_ = alignment_pos_at(0);
        alignment_ops_ = 0;
    }

    // Decides at the start of a forward or of an iteration whether the recording leaves it out
    // (can_hold_ops).  Only a setting that permits no pause does that, and only while the Vigil
    // records.  A region that waits for its alignment needs the ops of the program, so the
    // iteration then stays in.  The size of the last recorded iteration stands for the size of
    // this one.  The body is in src/VigilForwards.cpp.
    void settle_left_out_() noexcept;

    // Notes a gap before the next op of the trace ring, in the place of ops that the recording left out.
    // No iteration reaches over it (IterationDetector::note_gap).  The body is in src/VigilForwards.cpp.
    void note_left_out_gap_(VigilFgCtx const& fg) noexcept;

    // The first change of a lease after the take is the lease of the taken
    // region: the lease of the cache for a stale region, or the lease of
    // taken_.
    [[gnu::cold]] void take_published_region_(TakenRecord const& taken) noexcept {
        if (taken.reset_point != bg_.shared().requested_reset()) {
            region_cache_.insert(held_regions_, Origin{taken.word}, taken.region);
            return;
        }
        held_regions_.hold_new(taken_, Origin{taken.word}, taken.region);
        const RegionNode& region = *taken.region;
        if (region.num_ops() == 0) return;

        // The region of a model starts at the entry of its forward, so it needs
        // no alignment.  The next entry of the model takes it from the cache,
        // and the forward that runs now keeps its record.
        //
        // A region of an earlier use of the number belongs to a model that
        // ended.  It can still serve a model of the same ops from the cache.
        if (taken.forward.is_forward) {
            const ::fixy::Index<256> place = place_of_model_(taken.forward.model);
            if (taken.forward.use != uses_of_models_.at(place)) {
                keep_region_(taken_);
                return;
            }
            regions_of_models_.set(place, region.content_hash);
            waited_regions_.set(place, region.content_hash);
            keep_waited_region_(place);
            return;
        }

        // A newer region that holds the ops of an open walk takes the walk
        // over, and the walk keeps its position.  The background publishes
        // a region at each iteration boundary of a backlog, and each one has
        // the same ops, so a restart at each one would lose the matched ops.
        const bool continues_walk =
            held_regions_
                .with_region(pending_activation_,
                             [&region, position = alignment_pos_.value()](RegionNode const& walked) noexcept {
                                 return holds_walk_(walked, region, position);
                             })
                .value_or(false);
        held_regions_.hold(pending_activation_, taken_);
        if (continues_walk) return;
        alignment_pos_ = alignment_pos_at(0);
        alignment_ops_ = 0;
    }

    // True when newer holds the ops that a walk of pos ops into walked
    // matched, so the walk can go on in newer: the two regions have the same
    // content and op count, and their first pos ops are equal.  O(K) for
    // K = ALIGNMENT_K.
    [[nodiscard, gnu::cold]] static bool holds_walk_(const RegionNode& walked, const RegionNode& newer,
                                                     uint8_t pos) noexcept {
        if (walked.content_hash != newer.content_hash || walked.num_ops() != newer.num_ops()) return false;
        for (uint32_t i = 0; i < pos; ++i) {
            if (walked.op_at(i).schema_hash != newer.op_at(i).schema_hash
                || walked.op_at(i).shape_hash != newer.op_at(i).shape_hash)
                return false;
        }
        return true;
    }

    // The cold half of take_entry_marks: clears the marks, and gives the
    // detect stage each mark with the point of the op that takes it: the
    // count of the ops that the producer put into the trace ring before it.
    //
    // A program that is many forwards ahead of the detect stage waits here for the places of
    // its marks (BackgroundThread::has_mark_room), so no forward loses its region.  After a
    // pause with no room, the marks go over the oldest ones, and lost_forwards counts them.
    //
    // No value in an iteration that stays out, and the marks go on waiting.
    [[gnu::cold]] ::fixy::Option<EntryMarks> take_pending_entry_marks_(VigilFgCtx const& /*fg*/) noexcept {
        if (pending_entry_.is_left_out()) return ::fixy::none;
        if (!bg_.shared().has_mark_room()) [[unlikely]]
            static_cast<void>(has_room_after_pause_(FullBuffer::forward_marks, 0));
        const EntryMarks marks = pending_entry_.marks();
        pending_entry_.remove(marks);
        const uint64_t point = ring_total_produced();
        if (holds_marks(marks, EntryMarks::forward))
            bg_.shared().note_mark(IterationDetector::MarkKind::forward_entry, point);
        if (holds_marks(marks, EntryMarks::iteration))
            bg_.shared().note_mark(IterationDetector::MarkKind::iteration_entry, point);
        return ::fixy::some(marks);
    }

    // A sliding-window match against the region's first K ops.
    //
    // When the background thread publishes a region, the foreground's
    // position within the iteration is unknown.  K consecutive matches
    // locate the boundary, at which point replay activates and the engine
    // skips forward over the ops already matched.  One op could match by
    // coincidence; K in a row will not.
    //
    // tail is the tail of the op.  The scalars of a matched op go to aligned_scalars_.
    [[gnu::cold]] void try_align_(VigilFgCtx const& fg, ValidatedOp const& op, ScalarTail const& tail) {
        const SchemaHash schema = op.entry().schema_hash;
        const ShapeHash shape = op.entry().shape_hash;
        // The single caller reaches this helper from inside a branch that
        // tested pending_activation_.  expect() checks it again in each
        // build, with one branch on this cold path.  The lease of
        // pending_activation_ holds the region until the last use below.
        const RegionNode& region =
            *held_regions_.region_of(pending_activation_).expect("the caller tested the region of the alignment");
        ++alignment_ops_;

        const uint8_t pos = alignment_pos_.value();
        if (schema == region.op_at(pos).schema_hash && shape == region.op_at(pos).shape_hash) {
            // The increment cannot exceed the bound: once the previous call
            // reached the threshold it cleared pending_activation_, so this
            // function is not called again past that point.
            alignment_pos_ = alignment_pos_at(static_cast<uint8_t>(pos + uint8_t{1}));
        } else {
            alignment_pos_ = alignment_pos_at(restart_after_mismatch_(region, pos, schema, shape));
        }
        if (alignment_pos_.value() != 0) aligned_scalars_.note(op, tail);

        // A region shorter than K is matched in full instead.
        const uint32_t threshold = (region.num_ops() < ALIGNMENT_K) ? region.num_ops() : ALIGNMENT_K;

        if (uint32_t{alignment_pos_.value()} >= threshold) {
            if (!replay_.activate(prove_mode_writer_(fg), held_regions_, pending_activation_,
                                  ReplayState::RegionGiver::pipeline)) {
                // A region with no memory plan, with other numerics than the
                // run, or with a table that the host refuses does not replay.
                // The lease of the alignment ends here, so the next op
                // records, and no op asks for the same table again before the
                // pipeline publishes a region.
                held_regions_.drop(pending_activation_);
                return;
            }

            // The matched ops already executed eagerly.  Their data slots take the
            // values of these live ops, and the engine has to skip the ops for the
            // next one to check against the right entry.
            const uint32_t aligned = alignment_pos_.value();
            register_inputs_from_region_(fg, region, aligned, EarlierOps::aligned);
            region_cache_.insert(held_regions_, pending_activation_);

            static_cast<void>(
                replay_
                    .with_compiled([&region, aligned](CompiledScope& scope) noexcept {
                        for (uint32_t i = 0; i < aligned; i++) {
                            // The hashes fed in here are the region's own, and
                            // alignment already compared each one against the
                            // same entry, so a step with no match means that the
                            // cursor of the engine is out of step.  The data is
                            // not bad.  The expect ends the process in each
                            // build, and it runs once for each aligned op, at
                            // the activation of a region only.
                            static_cast<void>(
                                scope.advance(region.op_at(i).schema_hash, region.op_at(i).shape_hash)
                                    .matched()
                                    .expect("the own hashes of a region match its ops at the activation"));
                        }
                    })
                    .expect("an activation that gave true leaves the context compiled"));

            // The lease of the replay holds the region from here.
            held_regions_.drop(pending_activation_);
            return;
        }

        // The stream does not hold the region (alignment_bound).  The region
        // goes to the cache, as a stale pending region does, and the next op
        // goes to the ring, so the background can publish a region of the
        // stream that the foreground sees.
        //
        // This branch sends no reset to the background.  The reset can refute
        // the accepted period as the period of a region that diverged, and
        // this region never ran.  The detector accepts a period only when two
        // periods of recorded ops are equal, and a region holds the last of
        // the two.  So the ops that the alignment did not record cannot put
        // into a region a sequence that the stream does not hold.
        if (alignment_ops_ >= alignment_bound(region.num_ops())) {
            region_cache_.insert(held_regions_, pending_activation_);
            held_regions_.drop(pending_activation_);
            alignment_pos_ = alignment_pos_at(0);
        }
    }

    // The match length after the op (schema, shape) did not match region op
    // pos.  The last `border` ops seen are region ops pos - border to pos - 1.
    // They and this op continue a match when they equal the first border ops
    // and this op equals op border.  The longest such border wins, as in the
    // Knuth-Morris-Pratt search.  A restart at op 0 only misses the start A A A
    // A B in the stream A A A A A B, and then the alignment never completes:
    // nothing is recorded during alignment, so no other region replaces it.
    // O(K^2) for K = ALIGNMENT_K, on a cold path.
    [[nodiscard, gnu::cold]] static uint8_t restart_after_mismatch_(const RegionNode& region, uint8_t pos,
                                                                    SchemaHash schema, ShapeHash shape) noexcept {
        for (uint32_t border = pos; border-- > 0;) {
            bool is_border = true;
            for (uint32_t i = 0; i < border && is_border; ++i) {
                const auto& early = region.op_at(i);
                const auto& late = region.op_at(uint32_t{pos} - border + i);
                is_border = early.schema_hash == late.schema_hash && early.shape_hash == late.shape_hash;
            }
            if (is_border && schema == region.op_at(border).schema_hash && shape == region.op_at(border).shape_hash)
                return static_cast<uint8_t>(border + 1);
        }
        return 0;
    }

    // Lists each read of an external slot and each data slot of the region for
    // replay_op_, which binds them for each op.  The replay resumes at op
    // resume_op, so each cursor starts at the first item of that op or of a
    // later op.  The slot of a read of an earlier op holds no storage.  An
    // earlier op ran in this iteration, so each of its data slots takes the
    // live value of that op (EarlierOps).  A slot of an op from resume_op on
    // has the value of the recording, until the op replays.  Runs once per
    // activation and per switch of a region, on the producer thread, which the
    // context of the claim proves.  O(the inputs and the scalars of the region)
    // and one allocation of each list.
    //
    // The body is here and not in src/Vigil.cpp, so the compiler plugin sees in
    // each caller of a dispatch that the call ends no borrow of the Vigil.
    [[gnu::cold]] void register_inputs_from_region_(VigilFgCtx const& /*fg*/, const RegionNode& region,
                                                    uint32_t resume_op, EarlierOps earlier) {
        ListedScalars listed = list_data_slots_(allocation_, region, resume_op);
        for (uint32_t place = 0; place < listed.next; ++place) {
            BoundScalar slot = *listed.slots.get(place).expect("the slots before the cursor are in the list");
            slot.value = value_of_earlier_op_(slot, place, resume_op, earlier);
            listed.slots.set(place, slot);
        }
        bound_scalars_.slots.replace(std::move(listed.slots));
        bound_scalars_.move_to(listed.next);
        // Every call site activates the context on the region immediately
        // before it calls here, so the context is compiled, and the region
        // has a plan.
        static_cast<void>(replay_
                              .with_compiled([resume_op](CompiledScope& scope) noexcept {
                                  scope.list_external_reads(OpIndex{resume_op});
                              })
                              .expect("each caller activates the context on the region first"));
    }

    // The data slots of a region with the values of the recording, and the
    // position of the first one of an op from resume_op on, or the count of the
    // slots when no such op has one.
    struct ListedScalars {
        ::fixy::HeapArray<BoundScalar, ::fixy::HandedOn> slots{};
        uint32_t next = 0;
    };

    // Lists each data slot of an op of the region, and then each data scalar of
    // the tail of the op, in the order of the ops and of the arguments.  A
    // structural scalar and a length of the tail bind nothing: the guard word
    // holds them.  Two passes, one to count and one to fill, so the list takes
    // one allocation.  O(the ops of the region and the scalars of their tails).
    // The body is in src/VigilDataSlots.cpp.
    [[nodiscard, gnu::cold]] static ListedScalars list_data_slots_(::foundation::effects::Alloc a,
                                                                   const RegionNode& region, uint32_t resume_op);

    // The value of the live op for a slot of an op before the op resume_op at
    // which the replay starts, where place is the position of the slot in the
    // list.  O(1).
    [[nodiscard, gnu::cold]] int64_t value_of_earlier_op_(BoundScalar const& slot, uint32_t place, uint32_t resume_op,
                                                          EarlierOps earlier) noexcept {
        switch (earlier) {
            case EarlierOps::aligned: {
                const ::fixy::Index<ALIGNMENT_K> live = aligned_scalars_.place_of_match(slot.op, resume_op);
                return live_value_of_(slot, aligned_scalars_.inline_values.at(live), aligned_scalars_.tails.at(live));
            }
            case EarlierOps::replayed:
                return bound_scalars_.slots.with_element(
                    place,
                    [&slot](BoundScalar& held) noexcept {
                        CRUCIBLE_FATAL_INVARIANT(held.op == slot.op && held.position == slot.position);
                        return held.value;
                    },
                    [] noexcept -> int64_t {
                        ::fixy::fatal("two regions with one guard word have two lists of slots");
                    });
            case EarlierOps::none:
                ::fixy::fatal("a replay from the first op of a region has no op before it");
            default:
                ::fixy::unreachable();
        }
    }

    // Verifies the prefix match, then the context changes its pool, copies the
    // live slots of a backed pool and moves the engine.  Returns true when the switch
    // succeeded and the engine sits at div_pos.  The entry of the cache in
    // slot leases the alternative region, and the guard of the context takes
    // a second lease of it at the switch.
    [[nodiscard, gnu::cold]] bool try_switch_region_(VigilFgCtx const& fg, RegionCache::Slot slot, uint32_t div_pos) {
        // A region with a plan, and each op before the divergence point
        // carries an identical schema and shape in the two regions.  The two
        // bodies read the region of the context and the alternative region
        // while the guard of the context and the entry of the cache lease them.
        // The only caller diverged in the compiled mode, so the context holds
        // an active region.
        const bool can_switch =
            replay_.context()
                .with_active_region([&cache = ::fixy::as_const(region_cache_), &held = ::fixy::as_const(held_regions_),
                                     slot, div_pos](RegionNode const& old_region) noexcept {
                    return cache
                        .with_region(held, slot,
                                     [&old_region, div_pos](RegionNode const& alt) noexcept {
                                         if (alt.plan.is_none() || div_pos > alt.num_ops()) return false;
                                         for (uint32_t i = 0; i < div_pos; i++) {
                                             if (old_region.op_at(i).schema_hash != alt.op_at(i).schema_hash
                                                 || old_region.op_at(i).shape_hash != alt.op_at(i).shape_hash)
                                                 return false;
                                         }
                                         return true;
                                     })
                        .expect("the cache gives the slot of an entry that holds a lease");
                })
                .expect("a compiled context holds an active region");
        if (!can_switch) return false;

        // When the host refuses the pool of the alternative region, the
        // context records after the call, and the caller takes the path of a
        // divergence with no alternative region.
        if (!replay_.switch_region(prove_mode_writer_(fg), held_regions_, region_cache_, slot, div_pos)) return false;
        // The active region of the readers (with_active_region) is the region
        // of taken_, so taken_ takes a lease of the region that the context
        // now replays.  Else a reader, such as the prepare of a region replay,
        // gets the region of the divergence.
        held_regions_.hold(taken_, replay_.context().active_lease());
        // A switch that gives true holds the alternative region in the guard
        // of the context, so the read goes through the lease of the guard.
        const RegionNode& alt = *held_regions_.region_of(replay_.context().active_lease())
                                     .expect("a switch that gives true leaves the context on the region");
        register_inputs_from_region_(fg, alt, div_pos, EarlierOps::replayed);
        // A switch that gives true holds the region of the entry in the
        // context, and the switch of the context states it.  So the check is an
        // oracle of the test builds: there a switch that keeps the old region
        // ends the process.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        region_cache_
                            .with_region(held_regions_, slot,
                                         [&alt](RegionNode const& entry) noexcept {
                                             return ::fixy::same_target(::fixy::some(::fixy::to(entry)),
                                                                        ::fixy::some(::fixy::to(alt)));
                                         })
                            .value_or(false));
        return true;
    }

    // The members end in the reverse order of their declarations.  bg_ stands
    // last, so it joins the background thread before each member that the
    // thread uses ends (check_end_order in the check file of this header).

    Config cfg_;
    // The refused takes of the tables and of the scratch that the constructor builds.  It
    // stands before each of them, and only the constructor and the mints read it.
    ::fixy::TakeNote refused_takes_{};
    // The ring and the metadata log, each in a held split with its two ends
    // (fixy/concurrent/SpscEnds.h).  The record path opens the two producer
    // sides with the proof of the producer claim.  The background thread
    // holds a Ref to each consumer side from its construction, and it opens
    // the side of the ring with the proof of its drain stage and the side of
    // the log with the proof of its publish stage.  bg_ is the last member,
    // so it joins the pipeline thread before the two splits end.
    ::fixy::concurrent::SpscHeldSplit<TraceRing, VigilRingSides> ring_;
    ::fixy::concurrent::SpscHeldSplit<MetaLog, VigilLogSides> meta_log_;
    // Owned by the publish stage: each member takes that stage's proof, and
    // the foreground reaches the log only through run_on_publish_stage.
    TransactionLog<TRANSACTIONS_KEPT, BackgroundThread::PublishStage, BackgroundThread::RegionKey> tx_log_;
    // The store, when the configuration names a path.  A Box holds it, so
    // this header only declares the class.  The member has no initializer
    // here: an initializer makes each unit that includes this header define
    // the constructor of the Option, which can end the Box.  The constructor
    // in src/Vigil.cpp makes the empty Option.
    ::fixy::Option<::fixy::Box<Cipher, ::fixy::WithHolder>> cipher_;
    // The reason that the store did not open.  Only the constructor writes it.
    ::fixy::Option<StoreOpenError> store_refusal_{};
    ::fixy::AtomicMonotonic<uint64_t> step_ = ::fixy::mint_atomic_monotonic<uint64_t>(0);

    // The arena of one load, which holds each byte of the region of the load.
    // A lease of the region names the slot of the arena (HeldRegions::Origin).
    struct LoadedRegion {
        ::fixy::Box<::fixy::BumpArena<DagArena>, ::fixy::WithHolder> arena;
    };
    // The arena of a load, and the position of its head region in it: the
    // owned data that the frame of the store gives out (load).
    using LoadArena = ::fixy::Box<::fixy::BumpArena<DagArena>, ::fixy::HandedOn>;
    using HeadPosition = ::fixy::ArenaPosition<RegionNode, DagArena>;
    // The bytes of the first block of the arena of a load.  A larger region
    // takes a block of its own size.
    static constexpr ::fixy::Quantity<::fixy::unit::Byte, size_t> LOAD_BLOCK_BYTES{size_t{1} << 16};
    // The arenas of the loads whose slot a lease of the foreground named at
    // the last load (HeldRegions::LOAD_SLOTS).  Only the producer thread reads
    // or writes them.  The member stands before the table of the leases, so
    // it ends after them.
    ::fixy::FixedArray<::fixy::Option<LoadedRegion>, HeldRegions::LOAD_SLOTS> loads_{};

    // The publication slot: the region that the publish stage gave to the
    // foreground and that the foreground did not take yet
    // (crucible/PublicationSlot.h).  It is a reusable latest-wins slot rather
    // than a publish-once cell because divergence recovery publishes several
    // regions over one process lifetime.  The foreground copies the record out
    // at the take and keeps no Ref of it (take_record_).
    using PendingRegion = PublicationSlot<VigilPublicationParts>;
    PendingRegion pending_region_{};
    // The six below are foreground-only.  The lease of the region that the
    // producer thread took last or switched to (active_region), and the lease
    // of the region of the alignment walk.
    Holder taken_{};
    Holder pending_activation_{};
    AlignmentPos alignment_pos_ = alignment_pos_at(0);
    // The ops that the alignment of pending_activation_ read (alignment_bound).
    uint32_t alignment_ops_ = 0;
    // The marks of the front end since the last op, until the front end takes
    // them for the next op, and whether the recording leaves out the forward or the
    // iteration that runs now (take_entry_marks, can_hold_ops).
    PendingEntry pending_entry_{};
    // The program is between the exit of a forward and the next entry.
    bool is_between_forwards_ = false;
    // The ring holds each op of the forward that runs now.
    bool is_forward_recorded_ = false;
    // The front end marked the entry of a forward.
    bool has_forward_marks_ = false;
    // A step of an optimizer marked an iteration.
    bool has_iteration_marks_ = false;
    // The last forward recorded more ops than a region holds.
    bool is_forward_too_long_ = false;
    // The recording refused an op or the records of an op of the last forward.
    bool has_refused_ops_ = false;
    // The last forward has more records than the metadata log holds for one iteration.
    bool is_forward_past_the_log_ = false;
    // The recording took the iteration at its start, so the ops since use_at_start_ give a size.
    bool is_size_whole_ = false;
    // The exits of forwards since the last step mark, and between the two step
    // marks before it (mark_forward_exit).
    uint32_t exits_since_step_ = 0;
    uint32_t exits_of_iteration_ = 0;
    // The model of the last forward entry.
    IterationDetector::ModelNumber running_model_{};
    // The content hash of the last region of each model, by the number of the
    // model, or zero for none: the last one that the pipeline published for it
    // (take_published_region_), or that a whole forward of it ended
    // (mark_forward_exit).  A divergence of this region takes the hash away
    // (handle_divergence_).
    ::fixy::FixedArray<ContentHash, 256> regions_of_models_{};
    // The use of each number of a model (forget_model).
    ::fixy::FixedArray<IterationDetector::ModelUse, 256> uses_of_models_{};
    // The content hash of the published region that each model waits for, or
    // zero.  The next entry of the model ends its wait (take_region_of_model_),
    // and so does the end of the model (forget_model).
    //
    // The cache holds RegionCache::CAP regions, which is 8, for at most 256
    // models.  When N models take turns from their first forward on, the
    // second round publishes their regions, and each later round lets 8 models
    // more replay.  So each model replays in one of the first 2 + N/8 rounds,
    // with N/8 rounded up, when the pipeline publishes the regions of a round
    // before the next one.  The front end then has a plan for the model, which
    // needs no region.
    //
    // The front end cannot tell of each model that does not come, such as one that
    // the garbage collector ends on another thread, or one that replays through
    // a plan.  So a wait also ends when another model needs its place two times
    // in a row (keep_waited_region_).
    ::fixy::FixedArray<ContentHash, 256> waited_regions_{};
    // The count of the waits at the start of the last wait of each model, and the
    // count of now.
    ::fixy::FixedArray<uint64_t, 256> waited_since_{};
    uint64_t waits_begun_ = 0;
    // The count of the ops of the ring at the entry of the last forward, and the
    // position of its first record in the metadata log.
    uint64_t forward_start_ = 0;
    MetaIndex forward_first_record_{0};
    // What the program gave to the buffers up to the last start of a forward or of an
    // iteration, and the size of the last one that it recorded (settle_left_out_).
    BackgroundThread::BufferUse use_at_start_{};
    BackgroundThread::BufferUse last_size_{};
    // The refusals of the recording at the entry of the last forward
    // (count_refusals_).
    uint64_t refusals_at_entry_ = 0;
    // The gap of the last ask (ask_drain_at_gap_), as the count of the ops before it.
    // A gap needs a full buffer, so no gap has the count zero.
    uint64_t asked_gap_ = 0;
    // The records of wide ops since the last ask (note_wide_records_).
    uint64_t wide_records_ = 0;
    // The pauses of the producer thread at a full buffer, with the longest pause of the Config.
    RecordPauses pauses_{cfg_.longest_pause};
    // The eager word of the front end that the regions record under.  The
    // constructor sets the word of the Config, and only the producer thread
    // changes it (observe_eager_numerics).
    EagerNumerics eager_{};

    // The leases of the regions that the foreground holds, and their cells,
    // which the sweep of the region store reads on the publish stage
    // (crucible/HeldRegions.h).  Each holder holds one lease: taken_,
    // pending_activation_, the guard of the context of replay_ and each entry
    // of region_cache_.  Only the producer thread changes a lease, on a cold
    // path, and never on the replay path.  The context of replay_ keeps a Ref
    // of the table, so the table stands before replay_ and ends after it.  The
    // other holders keep keys and no memory of the table.
    HeldRegions held_regions_;

    // The replay context and the mode that an observer reads.  The producer
    // thread changes the context only through this class, and each change
    // of the context publishes the matching mode in the same call.  So the
    // mode and the context never disagree after a call.  A region with no
    // memory plan cannot replay, so its activation leaves the context
    // recording.
    //
    // The mode cell has its own cache line: an observer on another thread
    // reads it while the foreground writes the counters of the context.  Each
    // door that can publish a mode takes the proof of the producer claim
    // (ModeProof), so a write with no foreground context does not compile.
    //
    // A region replays only under the numerics that its content hash folds
    // (RegionNode::numerics).  The kernels of a region come from its
    // numerics, so a region of other numerics computes other bits.  The two
    // doors of a replay, the activation and the switch, refuse such a region.
    // The check runs once for each activation or switch, never for each op.
    //
    // The context holds its own key (the key of a context of
    // crucible/CrucibleContext.h), and its doors take no key.  A door that
    // changes the mode or reads an address takes a mutable name of the
    // context, and this class holds the one mutable name of the context of the
    // Vigil.  context() gives a const name, which reads only the state.  So the
    // Vigil reaches a door that changes the mode only through this class.
    class ReplayState {
    public:
        // Who gave the region that the context replays: the pipeline, which cut it from
        // the ops of this session, or the caller, with a rollback or a load.  A switch
        // of the region keeps the giver, because the cache holds the regions of both.
        enum class RegionGiver : uint8_t {
            pipeline,
            caller,
        };

        // The context allocates the pool of each region that it activates,
        // through the allocation capability of the startup context.  The guard
        // of the context holds its lease in the table of the foreground, which
        // the Vigil declares before this state.  The numerics are the numerics
        // of the run (compute_numerics_hash).
        ReplayState(::foundation::effects::Alloc allocation, HeldRegions& held CRUCIBLE_LIFETIMEBOUND,
                    FoldableNumericsHash numerics, ReplayUse use) noexcept
            : ctx_{allocation, held, use}, numerics_{numerics} {}
        ReplayState(::foundation::effects::Alloc allocation, HeldRegions&& held, FoldableNumericsHash numerics,
                    ReplayUse use) =
            delete("the context of the state keeps a Ref of the table, and a temporary table ends at the end of the "
                   "statement");

        [[nodiscard]] const CrucibleContext& context() const noexcept { return ctx_; }
        [[nodiscard]] Mode mode() const noexcept { return mode_.load_acquire(); }

        // Replays the region of source from its first op, and the guard of the
        // context takes a lease of it.  The context records when the region
        // has no memory plan, when its numerics are not the numerics of the
        // run, or when the host refuses the table of the slots of its plan
        // (CrucibleContext::activate).  The table gives the region for the
        // check of the numerics.  Returns true when the context replays.
        [[nodiscard]] CRUCIBLE_INLINE bool activate(ModeProof const& proof, HeldRegions const& held,
                                                    Holder const& source, RegionGiver giver) {
            if (!start_context_(held, source)) {
                // A region of other numerics or with no plan leaves a
                // compiled context on its old region, which stops here.  A
                // refused pool left the context recording already.
                deactivate(proof);
                return false;
            }
            giver_ = giver;
            mode_.store_release(proof, Mode::COMPILED);
            return true;
        }

        // The giver of the region of the last activation.
        [[nodiscard]] RegionGiver giver() const noexcept { return giver_; }

        // Records from the next op, and the guard of the context ends its
        // lease.
        CRUCIBLE_INLINE void deactivate(ModeProof const& proof) {
            stop_context_();
            publish_recording_(proof);
        }

        // Stops the replay between two forwards, and goes on with it
        // (CrucibleContext::pause).  The mode stays compiled in a pause: the
        // foreground holds the region and replays it from the next entry on.
        void pause() noexcept { ctx_.pause(); }
        void resume() noexcept { ctx_.resume(); }

        // Moves the replay to the region of the entry of the cache in slot at
        // div_pos.  The guard of the context takes a lease of it before the
        // lease of the old region ends.  The context stays compiled, so the
        // mode does not change.  A region of other numerics, one with no memory
        // plan, and one that reads a slot whose bytes the old pool lost give
        // false, and the context stays on its region.  A region
        // whose pool the host refuses gives false too, and then the context
        // records (CrucibleContext::switch_region), so the mode becomes the
        // recording mode.
        [[nodiscard]] bool switch_region(ModeProof const& proof, HeldRegions const& held, RegionCache const& cache,
                                         RegionCache::Slot slot, uint32_t div_pos) {
            const bool is_of_run = cache
                                       .with_region(held, slot,
                                                    [numerics = numerics_.value()](RegionNode const& region) noexcept {
                                                        return region.numerics == numerics;
                                                    })
                                       .expect("a region that the context replays has a lease");
            if (!is_of_run) return false;
            const bool is_switched = ctx_.switch_region(cache, slot, div_pos).is_ok();
            if (!is_switched) publish_recording_(proof);
            return is_switched;
        }

        // The numerics of the run become numerics.  A region that replays
        // under the old numerics stops, the context counts a divergence, it
        // records from the next op, and the guard of the context ends its
        // lease.
        void change_numerics(ModeProof const& proof, FoldableNumericsHash numerics) {
            numerics_ = numerics;
            stop_on_divergence(proof);
        }

        // Stops the replay at a divergence that no guard of an op saw, and
        // counts it (CrucibleContext::deactivate_on_divergence).
        CRUCIBLE_INLINE void stop_on_divergence(ModeProof const& proof) {
            if (stop_context_on_divergence_()) publish_recording_(proof);
        }

        // Lends the compiled scope of the context to body while the context
        // replays, and gives no value while it records
        // (CrucibleContext::with_compiled).  The gate of the door refuses a
        // body that reaches the context, so a body that names this class or
        // the Vigil does not compile.
        // The door of the context states the gate, so this private forward states none.
        template <class Body>
        [[nodiscard]] CRUCIBLE_INLINE CompiledAnswer<Body> with_compiled(Body&& body) noexcept {
            return ctx_.with_compiled(static_cast<Body&&>(body));
        }

        // The address of a slot of the matched op for the vessel
        // (CrucibleContext::read_slot_address), through the mutable name of the
        // context.
        template <SlotSide Side>
        [[nodiscard]] CRUCIBLE_INLINE SlotAddress read_slot_address(SlotPosition<Side> position) noexcept {
            return ctx_.read_slot_address(position);
        }

        // The storage of an external slot of the active plan
        // (CrucibleContext::read_external_data), through the mutable name of
        // the context.
        [[nodiscard]] ::fixy::Option<TensorData> read_external_data(SlotId sid) noexcept {
            return ctx_.read_external_data(sid);
        }

    private:
        // The three bodies that start and stop the context and publish no mode.
        // The door that calls one publishes the mode after it.  Each body has
        // its own function, so a caller that runs at each forward spends no
        // register on it, and the door inlines with the proof, so no caller
        // makes an address of the proof.

        // True when the context replays the region of source.
        [[nodiscard]] CRUCIBLE_NOINLINE bool start_context_(HeldRegions const& held, Holder const& source) {
            const bool is_of_run =
                held.with_region(source, [numerics = numerics_.value()](
                                             RegionNode const& region) noexcept { return region.numerics == numerics; })
                    .expect("a region that the context replays has a lease");
            return is_of_run && ctx_.activate(source).is_ok();
        }

        CRUCIBLE_NOINLINE void stop_context_() {
            if (ctx_.is_compiled() || ctx_.is_paused()) ctx_.deactivate();
        }

        // True when the context replayed a region.
        [[nodiscard]] CRUCIBLE_NOINLINE bool stop_context_on_divergence_() { return ctx_.deactivate_on_divergence(); }

        // Publishes the recording mode when the context records and the cell
        // still holds the compiled mode.  It is the one place that publishes
        // the recording mode, and each door above that can stop the replay
        // calls it after its change of the context.  A door of the context
        // can stop the replay itself: a refused pool leaves the context
        // recording (ActivationRefusal::storage_refused).  So the test reads
        // the context after the call, and not the answer of the door.  A
        // context that still replays keeps the compiled mode.
        CRUCIBLE_INLINE void publish_recording_(ModeProof const& proof) {
            if (ctx_.is_compiled() || mode_.load_owned(proof) != Mode::COMPILED) return;
            mode_.store_release(proof, Mode::RECORDING);
        }

        CrucibleContext ctx_;
        FoldableNumericsHash numerics_ = kDefaultNumerics;
        RegionGiver giver_ = RegionGiver::pipeline;
        // The mode that an observer reads.  Only the producer thread writes it,
        // with the proof of its claim.
        alignas(64)::fixy::Atomic<Mode, ModeProof> mode_{Mode::RECORDING};
    };
    ReplayState replay_;
    RegionCache region_cache_;

    // The data slots of the active region and the cursor of the iteration
    // (BoundScalars).
    BoundScalars bound_scalars_{};
    // The scalars of the last ops of an alignment (AlignedScalars).
    AlignedScalars aligned_scalars_{};

    // The outputs, the tensors with no data address, the slots and the requests for a
    // gradient of the last watch (start_output_watch).
    WatchedOutputs watched_outputs_{};
    WatchedEmpties watched_empties_{};
    WatchedSlots watched_slots_{};
    WatchedOps watched_requests_{};

    // The slot of the entry of a built op that the compiled mode replays
    // (dispatch_built_op).  The entry of each such op starts here, so the
    // replay builds no entry on the stack, and the ring stays as it was.
    ::foundation::core::LapSealed<TraceRing::Entry, 1> compiled_entry_{};

    // The watchdog owns its counter, so the two end together.  wd_ must
    // precede bg_.  The background thread's region-ready callback observes
    // through wd_.  Destroying bg_ first joins that thread, after which no
    // observation can start, and only then do the files of the counter close.
    //
    // The counters have no lifetime constraint of their own, but sit here
    // for locality: the background thread writes them in the same frame it
    // drives the watchdog.
    //
    // The constructor makes the watchdog only when the configuration asks
    // for it, and the Option is empty otherwise.  The member has no
    // initializer, for the reason that cipher_ gives.
    ::fixy::Option<::fixy::Box<::crucible::warden::DeadlineWatchdog, ::fixy::WithHolder>> wd_;
    ::crucible::warden::VerdictLog watchdog_log_{};

    // The allocation capability of the startup context.  A registration of a
    // schema name on the producer thread allocates through it, so the
    // foreground context itself holds no atom.  The tag is empty, so it adds
    // no storage.  It has no initializer, because only the constructor of
    // the Vigil holds the startup context, and it sets the tag.
    [[no_unique_address]] ::foundation::effects::Alloc allocation_;

    // The region callback of bg_, on_region_ready of this Vigil, and its marks
    // call, read_region_marks_.  bg_ borrows the two, so they must precede
    // bg_.  Destroying bg_ first joins the pipeline thread, the one caller of
    // the two, and only then do these members and the rest of the Vigil end.
    // Each CallRef holds the address of this Vigil, so a Vigil has no copy and
    // no move.
    BackgroundThread::RegionReadyCall const region_ready_;
    BackgroundThread::RegionMarksCall const region_marks_;

    // The thread of the pipeline, which the constructor starts after each other
    // member is complete.  It stands last, which check_end_order proves.
    StartedBackgroundThread bg_;
};

// A Vigil of the configuration with no deadline watchdog.  A Vigil cannot
// move, so the caller takes the result in place, such as
// `Vigil vigil = mint_vigil(startup, Vigil::Config{});`, or in a Box through
// mint_box_built.  The mint takes the configuration by an rvalue reference:
// the Vigil consumes it, and the result borrows no part of it.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsVigil<Ctx>
[[nodiscard]] auto mint_vigil(Ctx const& startup, Vigil::Config&& config) noexcept -> Vigil {
    // The record path reads the host facts of fixy/concurrent/ParallelismRule.h
    // for the dispatch of its pipeline, so the start loads them with the host
    // profiles of the configuration.  A second Vigil probes nothing.
    static_cast<void>(::fixy::concurrent::ParallelismRule::load_host_facts(startup, config.host_profiles));
    Vigil::Parts parts = Vigil::build_parts_(startup, config.meta_log_budget);
    return Vigil{std::move(config), startup, std::move(parts), ::fixy::Option<Vigil::WatchdogStart>{::fixy::none},
                 Vigil::OnRefusal::end_the_process};
}

// A Vigil of the configuration in a Box, as mint_vigil makes it, or what the host
// refused.  A front end uses this mint, so its program goes on with no Vigil.  A
// refusal ends each part that came before it, and no thread of the Vigil runs then.  The
// pages of the ring go to the cache of released spans (foundation/alloc/SpanCache.h).  The
// cache keeps them, 5 MiB, for the next create, until a take or a release of a span finds
// them older than its age limit.
//
// The mint gives a refusal of these takes:
//   - the pages and the box of the ring
//   - the address space and the box of the metadata log
//   - the address space and the first pages of the scratch of the build stage
//   - the takes of the load of the host facts, in the first create of a process
//   - the box of the Vigil and each table of it
//   - the open of the store and its box, when the configuration names a root
//   - each thread of the background pipeline, with its frame and its stack
// A refusal of one of these takes ends the process:
//   - the small table of the turns of each buffer of the metadata log
// A refused take of a stage thread after the start ends no process:
//   - the build stage and the publish stage lose the region of one iteration at most
//     (BackgroundThread::BuildRefusal::NoMemory, BackgroundThread::packings_refused)
//   - the detect stage loses the ops that it holds, and the stream has a gap there
//     (IterationDetector::note_gap)
//   - the drain stage leaves each op in the ring and tries again, and a flush tells that
//     the host has no memory (FlushRefusal::no_memory)
// A later iteration can give the region.
//
// The box of the ring is the first take of the mint.  The first take of a process
// starts the allocator of the base, which reserves its window (foundation/alloc/Root.h).
// So a limit of the address space refuses that take, with an error, and the small takes
// after it get their blocks from the window.  After a refused load of the host facts, the
// next create loads the facts that are missing.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsVigil<Ctx>
[[nodiscard]] auto mint_boxed_vigil(Ctx const& startup, Vigil::Config&& config) noexcept
    -> ::fixy::Result<::fixy::Box<Vigil>, VigilRefusal> {
    return Vigil::build_boxed_(startup, std::move(config));
}

// A Vigil of the configuration with the deadline watchdog of the policy.  The
// watchdog reads the count of the preemptions of the recording thread, which the
// kernel keeps, once at each region transition.  The verdict is observation
// only: nothing here changes the scheduler class, and a caller acts on the
// verdict itself.  The read needs no capability.  The start opens threads, the
// folder of the threads, beneath a root of roots.  A folder that does not open
// gives NoData at each observation.  Only the deadline-miss budget and the window
// length of the policy are read.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsVigil<Ctx>
[[nodiscard]] auto mint_vigil_with_deadline_watchdog(Ctx const& startup, Vigil::Config&& config,
                                                     ::foundation::os::RootSetRef const& roots, warden::Policy policy,
                                                     warden::ThreadFolder const& threads) noexcept -> Vigil {
    // The start loads the host facts, as mint_vigil does.
    static_cast<void>(::fixy::concurrent::ParallelismRule::load_host_facts(startup, config.host_profiles));
    Vigil::Parts parts = Vigil::build_parts_(startup, config.meta_log_budget);
    return Vigil{std::move(config), startup, std::move(parts),
                 ::fixy::Option<Vigil::WatchdogStart>::some(
                     Vigil::WatchdogStart{.roots = roots, .policy = policy, .threads = threads}),
                 Vigil::OnRefusal::end_the_process};
}

// The same Vigil with the folder of the threads of this process, which is the one folder
// that a product can name.  A test gives the mint above a planted one.
template <::foundation::effects::IsCtx Ctx>
    requires CtxFitsVigil<Ctx>
[[nodiscard]] auto mint_vigil_with_deadline_watchdog(Ctx const& startup, Vigil::Config&& config,
                                                     ::foundation::os::RootSetRef const& roots,
                                                     warden::Policy policy) noexcept -> Vigil {
    return mint_vigil_with_deadline_watchdog(startup, std::move(config), roots, policy,
                                             warden::ThreadFolder::of_this_process());
}

}  // namespace crucible
