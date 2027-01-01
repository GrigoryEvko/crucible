#pragma once

// Walks a compiled region one operation at a time, checking each guard and
// handing back the preallocated pointers for that operation's tensors.
//
// The position is a cursor of the View of the operations rather than an
// index, so advancing is one increment instead of a multiply and an address
// computation. The cursor knows the end of the region, so a read or a step
// at the end ends the process in each build. The next operation's two guard
// hashes are copied into this object as each advance finishes, so the
// comparison that starts the next one reads them from here and never follows
// a pointer to reach them.
//
// The engine keeps no View of the pool.  Each address door takes the pool of
// the context, and reads one slot of the column of addresses by value (the
// value read of a keyed holder, foundation/core/Keyed.h).  A slot id is a
// plain SlotId of a trace array, so no type proves it below the count of the
// column.  The read compares the id with the count, and that one compare also
// refuses the id with no slot, whose word is above each count.  Init checks
// each slot id of the region against the count once, so an id of a region
// never misses the column.

#include <crucible/HeldRegions.h>
#include <crucible/MerkleDag.h>
#include <crucible/PoolAllocator.h>
#include <fixy/ScopedView.h>
#include <foundation/Linear.h>
#include <foundation/Transfer.h>
#include <fixy/Tagged.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Cursor.h>
#include <foundation/core/CyclicCursor.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

enum class ReplayStatus : uint8_t {
    MATCH,  // the operation matches the compiled trace and its outputs are ready
    DIVERGED,  // a guard failed: the operation, its inputs or its scalars differ
    COMPLETE,  // the region is exhausted, which ends the iteration
};

// The only state worth a tag is the one that lasts: a region and a pool are
// bound from initialisation until the engine is rebound. Having matched an
// operation lasts one operation, so the methods that need it check instead.
namespace engine_state {
struct Active {};
}  // namespace engine_state

// Two operation indices with the same underlying type and different meanings.
// One is the last operation that passed its guard, which always names a live
// entry. The other is where a guard failed, and it can equal the operation
// count when the last operation in the region is the one that diverged, so a
// caller that indexes with it checks that first. Swapping the two reports a
// divergence one operation early, or resubmits an operation that matched.
namespace op_role {
struct Matched {};
struct Diverged {};
}  // namespace op_role

// The side of a slot of an op: one of its outputs or one of its inputs.
enum class SlotSide : uint8_t {
    output,
    input,
};

// The tag of the position of a slot on one side of an op.
template <SlotSide Side>
struct SlotPositionTag final {};

// The position of a slot on one side of the matched op.  The doors of the
// addresses and the views take it in place of a raw number, and they refuse a
// position past the slots of its side of the op (AddressRefusal::NoPosition).
// Each door is one template over the side, which the type of the position
// gives.
template <SlotSide Side>
using SlotPosition = ::fixy::Id<SlotPositionTag<Side>, uint16_t>;

// The position of an output and of an input of the matched op.
using OutputPosition = SlotPosition<SlotSide::output>;
using InputPosition = SlotPosition<SlotSide::input>;

// Why a door gave no address of a slot of the matched op.  A position and the
// time of a call come from the caller, at the foreign ABI from outside the
// program, so each door gives a refusal and not an end of the process.
enum class AddressRefusal : uint8_t {
    NotReplaying,  // the context records, so it replays no region
    NoMatchedOp,  // no op matched since the activation of the region, or since a rewind in an iteration
    NoPosition,  // the matched op has no input or no output at the position
    NoStorage,  // the host gave no storage for the block of the pool, and the replay goes on
};

// The answer of an address door: the address of the slot, no address for a
// slot with none (an output with no slot, or an external slot that its owner
// did not register), or the refusal.
using SlotAddress = ::fixy::Result<::fixy::Option<::fixy::RunAddress>, AddressRefusal>;

// The proof that an advance matched an op: the entry of that op in the active
// region.  Only the engine makes one, for the step of an advance that matched
// (ReplayEngine::matched_op).  The doors of an address that take it read the
// slot ids of its entry, so they test no matched op and give no refusal.  It
// is a borrow of the region, so no result of a body of the compiled scope
// holds it, and it lives no longer than the scope that keeps the region
// active.  A token that a caller keeps past the next advance still names an op
// of the active region, so a read through it stays in the memory of the
// region.
class[[= ::foundation::transfer::refers{}]] MatchedOp final {
public:
    // A copy and an assignment give a proof of the same op, which an advance
    // matched.  The trivial copy makes an Option of a proof a plain Option, so
    // a loop reads it and no lend is counted.
    MatchedOp(MatchedOp const&) = default;
    MatchedOp& operator=(MatchedOp const&) = default;

    // The entry of the matched op.
    [[nodiscard]] constexpr TraceEntry const& entry() const noexcept { return *entry_; }

private:
    friend struct ReplayEngine;

    constexpr explicit MatchedOp(::fixy::Ref<const TraceEntry> entry) noexcept : entry_{entry} {}

    ::fixy::Ref<const TraceEntry> entry_;
};

class ReplayStep;

// The step of an advance that matched an op: MATCH, or COMPLETE for the last
// op of the region, and the position of the op in the region.  Only a
// ReplayStep that matched gives one, so it has no DIVERGED state, and a read
// of its position tests nothing.
class MatchedStep final {
public:
    [[nodiscard]] constexpr ReplayStatus status() const noexcept { return status_; }

    // True when the op is the last op of the region, so the next op starts
    // the next iteration.
    [[nodiscard]] constexpr bool completes_region() const noexcept { return status_ == ReplayStatus::COMPLETE; }

    // The position of the matched op in the region.  A COMPLETE matched the
    // last op of the region.
    [[nodiscard]] constexpr ::fixy::Tagged<OpIndex, op_role::Matched> op_index() const noexcept {
        return ::fixy::mint_tagged<op_role::Matched>(matched_);
    }

private:
    // The step of an advance, and the compiled arm of the result of a
    // dispatch (crucible/CrucibleContext.h), which keeps the two fields.
    friend class ReplayStep;
    friend class DispatchResult;

    constexpr MatchedStep(ReplayStatus status, OpIndex matched) noexcept : status_{status}, matched_{matched} {}

    // The pad is two named members and no array, so the step stays in
    // registers.
    ReplayStatus status_ = ReplayStatus::MATCH;
    uint8_t pad_byte_ = 0;
    uint16_t pad_word_ = 0;
    OpIndex matched_{};
};

// The result of one advance: the status of the guard and the position of
// the op that it matched.  A MATCH or a COMPLETE matched the op at the
// cursor that the advance read, so the advance gives that position from the
// cursor in its registers, and no reader loads the cursor that it stored.  A
// DIVERGED step matched no op, so it gives no MatchedStep.  Only the engine
// makes a step.  The step is eight bytes, so it comes back in one register.
// It holds no borrow of the region, so a body of the compiled scope gives it
// back (Vigil::dispatch_op), and the proof of its op comes from the engine
// (ReplayEngine::matched_op).
class ReplayStep {
public:
    [[nodiscard]] constexpr ReplayStatus status() const noexcept { return status_; }

    // The step of the matched op, or no value for a DIVERGED step.
    [[nodiscard]] constexpr ::fixy::Option<MatchedStep> matched() const noexcept {
        if (status_ == ReplayStatus::DIVERGED) [[unlikely]]
            return ::fixy::none;
        return ::fixy::Option<MatchedStep>::some(MatchedStep{status_, matched_});
    }

    // The result of on_matched for the step of the matched op, or of
    // on_diverged for a DIVERGED step.  The hot path reads a step with this
    // door: the matched step goes to its arm in registers, and no Option goes
    // through memory.  The two arms give the same type.
    template <class OnMatched, class OnDiverged>
        requires std::is_invocable_v<OnMatched&&, MatchedStep> && std::is_invocable_v<OnDiverged&&>
              && std::same_as<std::invoke_result_t<OnMatched&&, MatchedStep>, std::invoke_result_t<OnDiverged&&>>
    [[gnu::always_inline]] constexpr std::invoke_result_t<OnDiverged&&> match(OnMatched&& on_matched,
                                                                              OnDiverged&& on_diverged) const {
        if (status_ == ReplayStatus::DIVERGED) [[unlikely]]
            return static_cast<OnDiverged&&>(on_diverged)();
        return static_cast<OnMatched&&>(on_matched)(MatchedStep{status_, matched_});
    }

private:
    friend struct ReplayEngine;

    constexpr ReplayStep(ReplayStatus status, OpIndex matched) noexcept : status_{status}, matched_{matched} {}

    // The pad is two named members and no array, so the compiler keeps the
    // step in registers through the match of a dispatch.
    ReplayStatus status_ = ReplayStatus::DIVERGED;
    uint8_t pad_byte_ = 0;
    uint16_t pad_word_ = 0;
    OpIndex matched_{};
};

// Only the context, which owns the engine and its pool, builds an engine and
// binds it to the region of the lease of its guard and to the slots of the
// pool.  The lease holds that region while the engine names it, so cursor_ and
// current_ stay plain pointers into the region, and the replay of one op reads
// no key and pays no compare (the guard of crucible/CrucibleContext.h).  Each
// address door of the engine takes the pool, so
// no View of the pool lives in the engine from one door to the next.  A test
// reaches the engine of a context through the test door
// CrucibleContext::engine.
struct ReplayEngine {
    ReplayEngine(const ReplayEngine&) = delete("ReplayEngine tracks mutable cursor position");
    ReplayEngine& operator=(const ReplayEngine&) = delete("ReplayEngine tracks mutable cursor position");
    ReplayEngine(ReplayEngine&&) = delete("non-owning pointers would alias with moved-from cursor");
    ReplayEngine& operator=(ReplayEngine&&) = delete("non-owning pointers would alias with moved-from cursor");

    // Rewinds to the first operation for the next iteration. A rewind at the
    // first op keeps the last matched entry: the advance that completes the
    // region goes back to the first op itself, so the pointers into the last
    // op stay valid after the caller is told the region is complete and
    // resets on its way out. A rewind from a different position abandons the
    // iteration, and no op stays matched. So the matched op is always the op
    // before the cursor, or the last op when the cursor is at the first op,
    // which is the position that matched_op_index reads.
    CRUCIBLE_INLINE void reset() {
        if (cursor_.position() != 0) current_ = ::fixy::none;
        rewind_();
    }

    // The proof of the last matched op, or no value before the first match
    // and after a rewind in the middle of an iteration.  The entry of the op
    // is in the region, and the engine only points at it.  The member is read
    // into a local, so no read of a member goes through this in a constant
    // evaluation.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<MatchedOp> last_matched_op() const noexcept {
        const ::fixy::Option<::fixy::Ref<const TraceEntry>> matched = current_;
        for (::fixy::Ref<const TraceEntry> const& entry : matched)
            return ::fixy::some(MatchedOp{entry});
        return ::fixy::none;
    }

    // The position of the last matched op in the region, or no value when
    // the engine has no matched op.  The reset at the end of an iteration
    // keeps the matched op, so after a COMPLETE this is the last op of the
    // region, also when the cursor is back at the first.
    [[nodiscard]] ::fixy::Option<::fixy::Tagged<OpIndex, op_role::Matched>> matched_op_index() const {
        const ::fixy::Option<::fixy::Ref<const TraceEntry>> matched = current_;
        if (matched.is_none()) return ::fixy::none;
        // The writers of the cursor and of the matched op keep the matched op
        // before the cursor, or at the last op after the rewind at the end of
        // an iteration (reset).  So the position of the cursor gives the
        // position of the matched op, and no address of an op is read.  A
        // matched op proves at least one op, so the last op exists.  At the
        // first op, the position before the cursor wraps to the largest word,
        // and the minimum with the last op gives the last op with no branch.
        const uint32_t before_cursor = ops_matched() - uint32_t{1};
        const uint32_t position = ::fixy::min(before_cursor, num_ops() - uint32_t{1});
        return ::fixy::some(::fixy::mint_tagged<op_role::Matched>(OpIndex{position}));
    }

    // Distinct in type from the matched index, so a caller that could just as
    // well have been handed the matched index cannot be given this one.
    [[nodiscard]] ::fixy::Tagged<OpIndex, op_role::Diverged> diverged_op_index_tagged() const {
        return ::fixy::mint_tagged<op_role::Diverged>(OpIndex{ops_matched()});
    }

    // The position of the cursor in the region: the count of the ops of this
    // iteration that matched.  The advance that completes the region takes
    // the cursor back to the first op, so the position is then 0.  Init
    // bounds the count of ops by 32 bits.
    [[nodiscard]] uint32_t ops_matched() const { return static_cast<uint32_t>(cursor_.position()); }

    [[nodiscard]] uint32_t num_ops() const { return num_ops_; }

    // True when the two hashes are the ones of the op at the cursor.  After a DIVERGED
    // step it tells the two causes apart: the guard refused the op, or the op reads
    // another storage than the region does (advance_if).
    [[nodiscard]] CRUCIBLE_INLINE bool matches_guard(SchemaHash schema_hash, ShapeHash shape_hash) const noexcept {
        return schema_hash == expected_schema_ && shape_hash == expected_shape_;
    }

    // True after an init with a region of at least one op.
    [[nodiscard]] constexpr bool is_initialized() const { return num_ops_ > 0; }

    using ActiveView = ::fixy::ScopedView<ReplayEngine, engine_state::Active>;

    // Found by argument-dependent lookup from the view factory.
    [[nodiscard]] friend constexpr bool view_ok(ReplayEngine const& e,
                                                std::type_identity<engine_state::Active>) noexcept {
        return e.is_initialized();
    }

    // The cursor is foreground state, so the proof that the engine is live
    // is minted only on the thread that holds the producer claim of its
    // Vigil.
    // It gives no view for an engine that no region binds.
    [[nodiscard]] CRUCIBLE_INLINE constexpr ::fixy::Option<ActiveView>
    mint_active_view(VigilFgCtx const&) const noexcept {
        return ::fixy::erase_brand(::fixy::mint_view<engine_state::Active>(*this));
    }

    // These overloads take a proof that the engine is initialised and then
    // delegate, rather than repeating the bodies. The proof carries no runtime
    // state, so the delegation compiles to the same code as a direct call, and
    // there is one body to fix rather than two that can drift apart. Their
    // preconditions live in the body they delegate to, so repeating them here
    // would only duplicate a check.
    [[nodiscard]] CRUCIBLE_HOT ReplayStep advance(SchemaHash schema_hash, ShapeHash shape_hash, ActiveView const&) {
        return advance(schema_hash, shape_hash);
    }

    // The address of the slot of an output or an input of the last matched op:
    // the first byte of the storage of the slot, from the column of addresses
    // of the backed pool of the context.  A view at an offset starts
    // storage_offset elements later.  It points into the pool, and the engine
    // does not own the pool.  A slot that the op does not have, or an external
    // slot that its owner did not register, gives no address.  A position past
    // the slots of its side gives NoPosition, and an engine with no matched op
    // gives NoMatchedOp.  The window of one slot id is the one compare of the
    // position.  Complexity: O(1).
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_HOT SlotAddress resolve_slot_address(SlotPosition<Side> position,
                                                                PoolAllocator::BackedView const& backed,
                                                                ActiveView const&) const {
        CRUCIBLE_TRY(sid, resolve_slot_(position));
        return address_of_slot_(sid, backed.carrier());
    }

    // The proof of the op that the last advance matched, for its step, or no
    // value for a DIVERGED step.  A DIVERGED advance keeps the op of the
    // advance before it, so the door tests the status of the step first.  A
    // step that matched leaves the engine with a matched op until the next
    // advance, so the second test reads that op.  Where the advance inlines
    // into the caller, the compiler knows the two answers from the advance,
    // and the door costs no test.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_HOT ::fixy::Option<MatchedOp> matched_op(ReplayStep step, ActiveView const&) const {
        return matched_op_(step);
    }

    // The address of the slot of an output or an input of the op that the
    // token names, from the column of addresses of the backed pool, for a
    // caller in the replay that holds the proof of the match.  The token proves a matched
    // op, so the door tests none.  The position comes from code of the
    // program, so a position past the slots of its side is a defect of the
    // caller, and the precondition ends the process for it.  The window of one
    // slot id folds into the precondition.  A slot that the op does not have,
    // or an external slot that its owner did not register, gives no address.
    // Complexity: O(1).
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_HOT ::fixy::Option<::fixy::RunAddress>
    resolve_slot_address(MatchedOp const& op, SlotPosition<Side> position,
                         PoolAllocator::BackedView const& backed) const {
        return address_at_(slot_ids_of_<Side>(op.entry()), position.raw(), backed.carrier());
    }

    CRUCIBLE_INLINE void reset(ActiveView const&) { reset(); }

private:
    // The context owns the engine and its pool, and it builds the engine and
    // binds it.  It mints the view on paths that the gate of its Vigil already
    // passed, so it reaches the view without a context.  It also calls the
    // advance with no view, only in its compiled mode, so the engine is
    // initialized there.  The compiled scope of the context is the door of
    // its compiled mode (crucible/CrucibleContext.h), so it reads the engine
    // as the context does.
    friend struct CrucibleContext;
    friend class CompiledScope;

    // The engine of no region.
    ReplayEngine() = default;

    // The match of the op at the cursor.  The cursor goes around the ops of
    // the region (CyclicCursor), so the read needs no test, and the step that
    // passes the last op takes the cursor back to the first op and tells the
    // completion of the region.  The step holds the position of the matched
    // op, which this call computes from the cursor that it read (ReplayStep).
    // Only an initialized engine advances: the public advance takes the view
    // of an active engine, and the context calls this one in its compiled
    // mode only.
    [[nodiscard]] CRUCIBLE_HOT ReplayStep advance(SchemaHash schema_hash, ShapeHash shape_hash) {
        return advance_if(schema_hash, shape_hash,
                          [] [[gnu::always_inline]] (OpIndex /*matched*/) noexcept { return true; });
    }

    // The same with a second question to the op: agrees gets the position of the op
    // after the guard matched it, and before the cursor moves.  False is a DIVERGED
    // step too, so the engine stays at the op, as for a guard that does not match.
    template <class Agrees>
        requires ::foundation::linear::LentNothrowCallTo<bool, Agrees&, OpIndex>
    [[nodiscard]] CRUCIBLE_HOT ReplayStep advance_if(SchemaHash schema_hash, ShapeHash shape_hash, Agrees&& agrees) {
        const TraceEntry& entry = *cursor_;

        if (!matches_guard(schema_hash, shape_hash)) [[unlikely]]
            return ReplayStep{ReplayStatus::DIVERGED, OpIndex{}};
        // The position of the entry, before the step of the cursor.
        const OpIndex matched{ops_matched()};
        if (!agrees(matched)) [[unlikely]]
            return ReplayStep{ReplayStatus::DIVERGED, OpIndex{}};

        current_ = ::fixy::some(::fixy::erase_brand(::fixy::to(entry)));

        // The pointers of the slot ids and their counts end on the line after
        // the hashes of this entry, and the caller asks for them almost
        // immediately. Byte 64 of the entry is on that line.
        ::fixy::prefetch_byte<::fixy::PrefetchAccess::read, 3, 64>(entry);

        // The guard values of the next op, or of the first op after the last
        // one, loaded here so the comparison that opens the next call reads
        // them from this object.  The load can miss, but it sits after the
        // comparisons and overlaps whatever the caller does with the pointers
        // it is about to ask for.
        const ::foundation::core::CycleStep stepped = cursor_.step();
        load_guard_();
        return ReplayStep{
            stepped == ::foundation::core::CycleStep::wrapped ? ReplayStatus::COMPLETE : ReplayStatus::MATCH, matched};
    }

    // Binds the engine to the region of the lease of the guard in held, from
    // the first op, and checks each slot id of the region against the count of
    // the slots of the pool.  The lease is the one source of the region, so the
    // engine binds only a region that a lease of the table holds.  An empty
    // region is legitimate, but a non-empty one must have operations.  The
    // context calls it only in the lease changes of its guard
    // (CrucibleContext::take_guard_region_), after the change, so the engine
    // binds the region of the lease that the guard holds then.  The check of the slot ids
    // reads each slot id of the region once: O(ops + slot ids).
    void init_(HeldRegions const& held, HeldRegions::Holder const& guard, const PoolAllocator& pool) noexcept
        CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(pool.is_planned());
        const DagRef<RegionNode const> region =
            held.region_of(guard).expect("the context binds its engine after its guard took the lease of the region");
        // A region counts its ops in 32 bits, so each position below fits the
        // word of an OpIndex.  num_ops() of the region checks that bound.
        const uint32_t op_count = region->num_ops();
        num_ops_ = op_count;
        // The cursor goes around the ops of the region.  The door gives no
        // cursor for an empty region, which keeps the run of no region, and
        // the engine then stays uninitialized.
        cursor_ = ::foundation::core::CyclicCursor<const TraceEntry>::cycle_from(region->ops.view())
                      .value_or(no_region_cursor_());
        current_ = ::fixy::none;
        // The precondition above established that the pool is live, and a
        // planned pool holds at least one slot.
        check_slot_ids_(region->ops.view(), pool.num_slots());
        // Load the first operation's guard values, so the first advance finds
        // them here like every later one does.
        load_guard_();
    }

    // Takes the engine back to its state before an init: no region and no
    // matched op.  The context calls it when it stops the replay, so a stale
    // proof of the active mode ends the process at its precondition.
    void clear_() noexcept {
        num_ops_ = 0;
        cursor_ = no_region_cursor_();
        current_ = ::fixy::none;
        load_guard_();
    }

    // The mint tests the count one time, in each build, and its failure path
    // ends the process.  No type ties the engine to the plan of its context, so
    // the test stays: a read of an address after the end of the replay fails it.
    // The door gives the view on the erased identity through erase_brand.  The
    // brand of mint_view names the door and not the caller, so each engine
    // gets the same brand, and the rule brand-escape refuses a fresh brand that
    // leaves the door.  A brand for each engine waits for the brand of an arena
    // or a store.
    [[nodiscard]] CRUCIBLE_INLINE constexpr ActiveView active_view_() const noexcept {
        return ::fixy::erase_brand(
            ::fixy::mint_view<engine_state::Active>(*this).expect("a region binds the engine that a replay reads"));
    }

    // The cursor at the first op, and the guard values of that op.  The
    // matched op does not change.  A rewind that left the cursor in the
    // middle of the region would break the determinism of the next
    // iteration.  test_replay_engine and test_crucible_context read the
    // position after the rewinds (ops_matched), so no check of the
    // assignment runs here.
    CRUCIBLE_INLINE void rewind_() {
        cursor_.rewind();
        load_guard_();
    }

    // The guard values of the op at the cursor.  The cursor is never at the
    // end of its run, so the read has no test.
    CRUCIBLE_INLINE void load_guard_() {
        const TraceEntry& at = *cursor_;
        expected_schema_ = at.schema_hash;
        expected_shape_ = at.shape_hash;
    }

    // The run of an engine with no region: one entry that no advance reads,
    // because only an initialized engine advances.  Its cursor stands in for
    // the cursor of a region before an init and after an init of an empty
    // region.
    static constexpr ::fixy::FixedArray<TraceEntry, 1> kNoRegionRun{};

    [[nodiscard]] static constexpr ::foundation::core::CyclicCursor<const TraceEntry> no_region_cursor_() noexcept {
        return ::foundation::core::CyclicCursor<const TraceEntry>::cycle_from(kNoRegionRun.view());
    }

    // The slot ids of one side of the entry of an op.
    template <SlotSide Side>
    [[nodiscard]] static constexpr ::fixy::View<const SlotId> slot_ids_of_(TraceEntry const& entry) noexcept {
        if constexpr (Side == SlotSide::output) {
            return entry.output_slot_ids();
        } else {
            return entry.input_slot_ids();
        }
    }

    // The slot id at position of the last matched op, on the side of the
    // position, or the refusal: NoMatchedOp for an engine with no matched op,
    // and NoPosition for a position past the slots of its side.  The member is
    // read into a local, so no read of a member goes through this in a
    // constant evaluation.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Result<SlotId, AddressRefusal>
    resolve_slot_(SlotPosition<Side> position) const noexcept {
        const ::fixy::Option<::fixy::Ref<const TraceEntry>> matched = current_;
        return matched.match(
            [position](::fixy::Ref<const TraceEntry> entry) noexcept {
                return slot_at_(slot_ids_of_<Side>(*entry), position.raw());
            },
            [] noexcept -> ::fixy::Result<SlotId, AddressRefusal> { return ::fixy::err(AddressRefusal::NoMatchedOp); });
    }

    // The slot id at position of slot_ids, or NoPosition past their count.
    // An op with no array of slot ids gives the empty View, which refuses
    // each position.  The window of one id is the one compare.
    [[nodiscard]] static constexpr ::fixy::Result<SlotId, AddressRefusal> slot_at_(::fixy::View<const SlotId> slot_ids,
                                                                                   uint16_t position) noexcept {
        return slot_ids.window<1>(position).match(
            [](::fixy::View<const SlotId, 1> found) noexcept -> ::fixy::Result<SlotId, AddressRefusal> {
                return found.at(::fixy::index<0>());
            },
            [] noexcept -> ::fixy::Result<SlotId, AddressRefusal> { return ::fixy::err(AddressRefusal::NoPosition); });
    }

    // The proof of the matched op for step (matched_op).  The member is read
    // into a local, so no read of a member goes through this in a constant
    // evaluation.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Option<MatchedOp> matched_op_(ReplayStep step) const noexcept {
        if (step.status() == ReplayStatus::DIVERGED) return ::fixy::none;
        return last_matched_op();
    }

    // The address of the slot of the id at position of slot_ids, in the column
    // of pool.  The precondition bounds the position, and the window of one id
    // folds into it.
    [[nodiscard]] CRUCIBLE_INLINE static ::fixy::Option<::fixy::RunAddress>
    address_at_(::fixy::View<const SlotId> slot_ids, uint16_t position, PoolAllocator const& pool) noexcept {
        CRUCIBLE_PRE(position < slot_ids.size());
        const SlotId sid =
            slot_ids.window<1>(position).expect("the precondition bounds the position").at(::fixy::index<0>());
        return address_of_slot_(sid, pool);
    }

    // The address of the slot sid in the column of addresses of pool, or no
    // address for the id with no slot and for an external slot that its owner
    // did not register.  The word of the id with no slot is the largest word,
    // and the count of the column is at most kMaxNumSlots, so the one compare
    // of the read refuses that id too.  The engine is a friend of the pool, so
    // it reads the column through the private door find_address_.
    [[nodiscard]] CRUCIBLE_INLINE static ::fixy::Option<::fixy::RunAddress>
    address_of_slot_(SlotId sid, PoolAllocator const& pool) noexcept {
        const ::fixy::Option<::fixy::Option<::fixy::RunAddress>> found = pool.find_address_(sid);
        return found.match([](::fixy::Option<::fixy::RunAddress> const& address) noexcept { return address; },
                           [] noexcept { return ::fixy::Option<::fixy::RunAddress>{::fixy::none}; });
    }

    // Each slot id of each op of ops is the id with no slot or an id below
    // slot_count.  A region and its plan come from one build, so an id at or
    // past the count is a defect of the build, and it ends the process in
    // each build.  O(ops + slot ids), once for each init.
    CRUCIBLE_COLD static void check_slot_ids_(::fixy::View<const TraceEntry> ops, uint32_t slot_count) noexcept {
        uint32_t op_position = 0;
        for (const TraceEntry& op : ops) {
            for (const SlotId sid : op.output_slot_ids()) {
                if (sid.is_valid() && sid.raw() >= slot_count) [[unlikely]]
                    ::fixy::fatal("ReplayEngine: op {} has the output slot id {}, and the plan has {} slots",
                                  op_position, sid.raw(), slot_count);
            }
            for (const SlotId sid : op.input_slot_ids()) {
                if (sid.is_valid() && sid.raw() >= slot_count) [[unlikely]]
                    ::fixy::fatal("ReplayEngine: op {} has the input slot id {}, and the plan has {} slots",
                                  op_position, sid.raw(), slot_count);
            }
            ++op_position;
        }
    }

    // Ordered so that an advance reads and writes them front to back.  The
    // members that each operation reads take bytes 0 to 47: the guard values,
    // the cursor and the matched op.  The count of the ops, which only the
    // position queries read, comes after them.  The context puts the engine at
    // the start of a cache line, and the mode of the context that each dispatch
    // reads follows the engine on that line.  The check file of this header
    // pins the size.
    SchemaHash expected_schema_{};
    ShapeHash expected_shape_{};
    // Where the next operation is read: its first op, its position and its end.
    ::foundation::core::CyclicCursor<const TraceEntry> cursor_ = no_region_cursor_();
    ::fixy::Option<::fixy::Ref<const TraceEntry>> current_{};  // the last operation that matched
    uint32_t num_ops_ = 0;  // the count of the ops of the region, 0 before an init
    [[maybe_unused]] ::fixy::FixedArray<uint8_t, 4> pad_{};
};

}  // namespace crucible
