#pragma once

#include <crucible/HeldRegions.h>
#include <crucible/PoolAllocator.h>
#include <crucible/RegionCache.h>
#include <crucible/ReplayEngine.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
#include <fixy/ScopedView.h>
#include <foundation/Platform.h>
#include <foundation/contracts/Post.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/Oracle.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

enum class ContextMode : uint8_t {
    RECORD,  // record the operation and execute it eagerly
    COMPILED,  // replay the operation into preallocated outputs
};

// The compiled mode is the only one worth a tag: every mode-gated method
// requires it, and recording has no method of its own. A divergence is a
// status an advance returns, not a state to hold a proof of.
namespace ctx_mode {
struct Compiled {};
}  // namespace ctx_mode

// What the Vigil did with one op: it recorded the op, or it replayed the op of
// a region.  The fields are private, and the doors below read them.  The
// position of the op exists only on the compiled arm, which compiled() gives
// as a MatchedStep, so no read of the recording arm gives a position.  The
// result is eight bytes, so it comes back in one register.
class DispatchResult final {
public:
    [[nodiscard, gnu::pure]] constexpr bool is_record() const noexcept { return action_ == Action::record; }
    [[nodiscard, gnu::pure]] constexpr bool is_compiled() const noexcept { return action_ == Action::compiled; }

    // The status of the guard of the op.  A recorded op is MATCH, or DIVERGED
    // when its op left the region that the Vigil replayed.  A compiled op is
    // MATCH, or COMPLETE for the last op of the region.
    [[nodiscard, gnu::pure]] constexpr ReplayStatus status() const noexcept { return status_; }

    // True when the next op starts an iteration of a region: this op
    // completed the region, or its dispatch activated a region.  The front
    // end then reads its eager numerics again and gives them to the Vigil
    // (Vigil::observe_eager_numerics), once for each iteration.
    [[nodiscard, gnu::pure]] constexpr bool enters_region() const noexcept { return enters_region_; }

    // The step of the replayed op, or no value for a recorded op.
    [[nodiscard, gnu::pure]] constexpr ::fixy::Option<MatchedStep> compiled() const noexcept {
        if (action_ == Action::record) return ::fixy::none;
        return ::fixy::Option<MatchedStep>::some(MatchedStep{status_, op_index_});
    }

    // The result of on_compiled for the step of a replayed op, or of
    // on_recorded for a recorded op.  A reader on the hot path uses this door,
    // so the step goes to its arm in registers and no Option goes through
    // memory.  The two arms give the same type.
    template <class OnCompiled, class OnRecorded>
        requires std::is_invocable_v<OnCompiled&&, MatchedStep> && std::is_invocable_v<OnRecorded&&>
              && std::same_as<std::invoke_result_t<OnCompiled&&, MatchedStep>, std::invoke_result_t<OnRecorded&&>>
    [[gnu::always_inline]] constexpr std::invoke_result_t<OnRecorded&&> match(OnCompiled&& on_compiled,
                                                                              OnRecorded&& on_recorded) const {
        if (action_ == Action::record) return static_cast<OnRecorded&&>(on_recorded)();
        return static_cast<OnCompiled&&>(on_compiled)(MatchedStep{status_, op_index_});
    }

    // An op that the Vigil recorded.
    [[nodiscard]] static constexpr DispatchResult record() noexcept {
        return DispatchResult{ReplayStatus::MATCH, EntersRegion::no};
    }

    // An op that the Vigil recorded, after which the next op replays the
    // first op of a region that the dispatch activated.
    [[nodiscard]] static constexpr DispatchResult record_into_region() noexcept {
        return DispatchResult{ReplayStatus::MATCH, EntersRegion::yes};
    }

    // An op that left the region that the Vigil replayed.  The Vigil does not
    // record it.
    [[nodiscard]] static constexpr DispatchResult record_divergence() noexcept {
        return DispatchResult{ReplayStatus::DIVERGED, EntersRegion::no};
    }

    // An op that the replay matched.  A COMPLETE step enters the next
    // iteration of the region.
    [[nodiscard]] static constexpr DispatchResult compiled(MatchedStep step) noexcept { return DispatchResult{step}; }

private:
    enum class Action : uint8_t {
        record,
        compiled,
    };

    // Whether the op after a recorded op starts an iteration of a region.
    enum class EntersRegion : uint8_t {
        no,
        yes,
    };

    // A recorded op.
    constexpr DispatchResult(ReplayStatus status, EntersRegion enters) noexcept
        : action_{Action::record}, status_{status}, enters_region_{enters == EntersRegion::yes} {}

    // A replayed op: its status, its position, and whether it completed the
    // region.
    constexpr explicit DispatchResult(MatchedStep step) noexcept
        : action_{Action::compiled},
          status_{step.status()},
          enters_region_{step.completes_region()},
          op_index_{step.op_index().value()} {}

    Action action_ = Action::record;
    ReplayStatus status_ = ReplayStatus::MATCH;
    bool enters_region_ = false;
    uint8_t pad_ = 0;
    // On the compiled arm, the position of the matched op in the region that
    // the Vigil replays.  After a COMPLETE, it is the last op of the region.
    OpIndex op_index_{};
};

// The answer of input_view: the bytes of the input as a View of T, no View
// (CompiledScope::input_view gives the cases), or the refusal of the
// position (AddressRefusal of crucible/ReplayEngine.h).
template <class T>
using InputView = ::fixy::Result<::fixy::Option<::fixy::View<T const>>, AddressRefusal>;

// Why with_output_views refused the outputs of the matched op.
enum class OutputRefusal : uint8_t {
    ExternalOutput,  // an output is an external slot, whose owner holds its bytes
    NoSlot,  // an output has no slot in the plan
    TooManyOutputs,  // the op has more outputs than max_block_windows
    OutsidePool,  // the window of an output ends past the last byte of the pool
    Misaligned,  // the first byte of an output is not aligned for the element
    PartialElement,  // the bytes of an output hold no whole count of elements
    Overlap,  // two outputs share a byte
    NoMatchedOp,  // no op matched since the activation of the region, or since a rewind in an iteration
};

// Why a scope of external slots refused the bytes of a slot.
enum class ViewRefusal : uint8_t {
    PooledSlot,  // the plan puts the slot in the pool, which owns its bytes
    TooSmall,  // the bytes from the offset are fewer than the bytes of the slot of the plan
    Misaligned,  // the first byte is not aligned for an element of the slot
    AlreadyRegistered,  // an outer scope or an earlier entry of the list registered the slot
    NoBlock,  // the list of blocks has no block at the position
    OutsidePlan,  // the plan of the active region has no slot of this id
};

// The position of a block in the list of an ExternalBlocks.
using BlockPosition = ::fixy::Id<struct BlockPositionTag, uint32_t>;

// The bytes of one external slot: the block that holds them, and the offset of
// their first byte in it.  The plan of the active region gives their count.
struct ExternalWindow {
    ::fixy::ByteCount offset{size_t{0}};
    SlotId slot{};
    BlockPosition block{0};
};

// The alignment of the first byte of a block of external slots: one cache
// line.  The window of a slot in a block checks the alignment of its element.
inline constexpr size_t kExternalBlockAlignment = 64;

// A block of external slots.
using ExternalBlock = ::foundation::AlignedBytes<kExternalBlockAlignment>;

// The blocks of some external slots and the window of each slot, for
// with_external_blocks.  One block can hold many slots.  A position can hold
// no block, and a window of it gives NoBlock.  An Option of a block has the
// two words of the block (the emptied niche of foundation/core/Owner.h).
struct ExternalBlocks {
    ::fixy::HeapArray<::fixy::Option<ExternalBlock>> blocks{};
    ::fixy::HeapArray<ExternalWindow> windows{};
};

// The bytes of one external slot whose owner is outside the program, for
// with_foreign_views.  The View borrows that owner.
struct ForeignView {
    constexpr ForeignView(SlotId external_slot, ::fixy::View<uint8_t> slot_bytes) noexcept
        : bytes{slot_bytes}, slot{external_slot} {}

    ::fixy::View<uint8_t> bytes{};
    SlotId slot{};
    [[maybe_unused]] ::fixy::FixedArray<uint8_t, 4> pad{};
};

// The licence of with_foreign_views.  With it the caller states that the owner
// of each View, such as a tensor of a front end, keeps its bytes until the door
// returns, because the caller holds a share of that owner for the call.  No check
// of the program proves the statement.  A body that ends a block behind this
// licence compiles, and its next read of the slot reads ended memory.  So a call
// stands only at the edge of a front end.  Bytes that the program owns take
// with_external_blocks, which has no licence.  The concept admits this type alone,
// so no other type states the licence.
struct foreign_block_stays final {};

template <class Licence>
concept ForeignViewLicence = std::is_same_v<Licence, foreign_block_stays>;

// Why register_external refused an address.
enum class ExternalRefusal : uint8_t {
    OutsidePlan,  // the plan of the active region has no slot of this id
    PooledSlot,  // the plan puts the slot in the pool, which owns its bytes
};

// Why activate or switch_region of a context refused a region.  After no_plan
// the context is as it was before the call.  After storage_refused the
// context records, as after deactivate (CrucibleContext::refuse_storage_).
enum class ActivationRefusal : std::uint8_t {
    no_plan,  // the region has no memory plan, so it cannot replay
    storage_refused,  // the host gave no storage for the pool of the plan of the region
};

struct CrucibleContext;
class CompiledScope;

// The body of with_compiled (the compiled scope), for the brand of the key of a
// context: it takes the scope with no throw, its result holds no borrow, it
// reaches no key of the brand, and it passes the gates of a frame body
// (FrameGates of foundation/core/DoorGates.h): no linear value, and no borrow
// outside.  The context holds its key as a member (the key of a context), so a
// body that reaches no key of the brand reaches no context.  So no body changes
// the mode of a context, opens a second scope, or keeps the scope past its call.
template <class Body, class Brand>
concept CompiledBody = std::is_nothrow_invocable_v<Body&&, CompiledScope&>
                    && (std::is_void_v<std::invoke_result_t<Body&&, CompiledScope&>>
                        || ::foundation::core::HoldsNoBorrow<std::invoke_result_t<Body&&, CompiledScope&>>)
                    && ::foundation::core::ReachesNoLoanKey<Body, Brand> && ::foundation::core::FrameGates<Body>;

// The result of a body of the scope: the result of body, or Unit for a body that
// gives void.
template <class Body>
using CompiledResult = ::foundation::core::body_value_t<std::invoke_result_t<Body&&, CompiledScope&>>;

// The answer of with_compiled: no value while the context records, or the result
// of body.
template <class Body>
using CompiledAnswer = ::fixy::Option<CompiledResult<Body>>;

// The body of a scope of external slots: the body of the scope of its context
// (CompiledBody), for the brand of the key of the context.
template <class Body, class Brand>
concept ExternalScopeBody = CompiledBody<Body, Brand>;

// The answer of a scope of external slots: the refusal of the list, or the result
// of body.
template <class Body>
using ExternalAnswer = ::fixy::Result<CompiledResult<Body>, ViewRefusal>;

// Key of a context
//   A context holds the one key of its doors as a private member (the holder
//   key of foundation/core/KeyedMint.h), and no door takes a key.  The key has
//   the brand of a private member class of HolderKey<CrucibleContext>, which
//   no code outside the context names.  So the walk of the gate
//   (ReachesNoLoanKey of foundation/core/Frame.h) finds the key in each object
//   that holds a context: the context, the replay state of a Vigil, the Vigil,
//   and each object that points to one of them.  The gate of the compiled
//   scope refuses a body that reaches a key of the brand, so no body changes
//   the mode of a context or opens a second scope, also through a reference to
//   const.  A body reads the state of its context through scope.context().
//   The gate cannot tell one context from a second one, so it refuses a body
//   that reaches either.
//
//   A door that changes the mode or reads an address takes a mutable name of
//   the context.  A const name, such as Vigil::context() and
//   CompiledScope::context(), reads only the state.  In product code only the
//   replay state of a Vigil holds a mutable name of its context.
//
//   A second name of a context that no capture shows would pass the gate of
//   the types.  A context reaches the SlotMap of its table of leases, whose
//   member tag the rule brand-escape keeps out of each object of static or
//   thread storage duration.  So such an object that reaches a context does
//   not compile, also in a test.  The lend of the pool ends the process at a
//   change of the mode in a body through each other route (PoolAllocator,
//   the lent pool).
struct[[= ::foundation::core::loan_key_mark{}]] CrucibleContext {
    // The caller gives the allocation capability of its context and the table
    // of leases of its foreground (crucible/HeldRegions.h).  The pool of each
    // region that the context activates allocates through the capability.  The
    // context keeps a Ref of the table for its life, and the guard of each
    // activation holds a lease of that table, so the table outlives the
    // context: a class that holds the two declares the table first.  The mark
    // gives the context the loan of the table, so a use of the context after
    // the end of the table in the same body does not compile.  A temporary
    // table binds to the deleted twin.
    explicit CrucibleContext(::foundation::effects::Alloc allocation, HeldRegions& held CRUCIBLE_LIFETIMEBOUND) noexcept
        : table_{::fixy::erase_brand(::fixy::to(held))}, allocation_{allocation} {}
    CrucibleContext(::foundation::effects::Alloc allocation, HeldRegions&& held) = delete(
        "a context keeps a Ref of its table of leases, and a temporary table ends at the end of the statement: give "
        "a table that outlives the context");

    CrucibleContext(const CrucibleContext&) = delete("owns PoolAllocator with interior pointers");
    CrucibleContext& operator=(const CrucibleContext&) = delete("owns PoolAllocator with interior pointers");
    CrucibleContext(CrucibleContext&&) = delete("PoolAllocator has interior pointers into pool");
    CrucibleContext& operator=(CrucibleContext&&) = delete("PoolAllocator has interior pointers into pool");

    // Replays the region of the lease of source from its first op.  The guard
    // of the context takes a second lease of the region and then ends its old
    // lease, before the engine binds the region (the life of a region of
    // crucible/HeldRegions.h).  A region with no memory plan cannot replay, so
    // the context stays as it is and the call gives no_plan.  A source with no
    // lease of the table of the context ends the process.
    //
    // A plan comes from a file or from a caller, and it can name a pool that
    // the host cannot give.  Then the call gives storage_refused, and the
    // context records with no plan, no region and no lease of its guard, as
    // after deactivate (refuse_storage_).  A context that recorded before the
    // call is as it was.  A context that replayed another region stopped that
    // replay before the pool asked for storage, so the old and the new pool
    // never live at one time, and the refusal ends the lease of the old
    // region too.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ActivationRefusal> activate(HeldRegions::Holder const& source)
        CRUCIBLE_NO_THREAD_SAFETY {
        const DagRef<RegionNode const> region =
            table_->region_of(source).expect("the source of an activation holds a lease of the table of the context");
        CRUCIBLE_LET_ELSE(plan, region->plan.option(), ::fixy::err(ActivationRefusal::no_plan));

        if (plan_.is_some() || is_paused_) stop_replay_();
        if (pool_.init(allocation_, *plan).is_err()) [[unlikely]]
            return refuse_storage_();
        hold_guard_(source);
        plan_ = ::fixy::some(plan);

        // The plan, which is the mode, and the region of the guard move
        // together.  Every compiled-mode method requires the first and reads
        // the second, so publishing one without the other leaves a pair that
        // no method can safely act on.  The lease change of the guard and the
        // write of the plan above write the pair, so the check is an oracle of
        // the test builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, holds_pair_(region, plan));
        return ::fixy::Unit{};
    }

    // Records from the next op, and ends the lease of the guard.  The lease
    // change of the guard writes the region of the context too, so the context
    // names no region whose lease ended.
    void deactivate() {
        stop_replay_();
        drop_guard_();

        // The dual of the pair above: clearing the mode while leaving the
        // region behind would let the next region switch replay a prefix
        // against a region that is gone.  stop_replay_ and the lease change of
        // the guard above state it, so the check is an oracle of the test
        // builds.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write,
                        plan_.is_none() && region_.is_none() && !guard_.is_held());
    }

    // Stops the replay at a divergence that no guard of an op saw, such as
    // a change of the numerics of the run, and counts the divergence as an
    // advance that gives DIVERGED does.  True when the context replayed a
    // region and stops it.  A context that records has no replay to stop, so
    // it counts no divergence and gives false.
    [[nodiscard]] bool deactivate_on_divergence() {
        if (plan_.is_none()) return false;
        diverged_count_.bump();
        deactivate();
        return true;
    }

    // Stops the replay between two iterations, and keeps the region of the
    // guard, its pool and its external reads.  The context records until
    // resume, which replays the region from its first op.  An iteration that
    // did not end is abandoned.  An activation and a deactivation end the
    // pause.  The context replays a region at the call.  O(1).
    void pause() noexcept {
        CRUCIBLE_PRE(plan_.is_some());
        engine_.reset();
        plan_ = ::fixy::none;
        is_paused_ = true;
    }

    // Goes on with the replay of a paused region.  A context with no pause
    // stays as it is.  O(1).
    void resume() noexcept {
        if (!is_paused_) return;
        plan_ = active_region_node_().plan.option();
        is_paused_ = false;
    }

    // True from a pause to the next resume, activation or deactivation.
    [[nodiscard]] bool is_paused() const noexcept { return is_paused_; }

private:
    // The brand of the key of this context (the key of a context).  It is
    // private, so no code outside the context and its scope names the type of
    // the key.
    using key_brand = typename ::foundation::core::HolderKey<CrucibleContext>::brand;

public:
    // Lends the compiled scope of this context to body while the context
    // replays a region, and gives the result of body.  While the context
    // records, body does not run, and the door gives no value (the compiled
    // scope).  The definition follows the class CompiledScope.  Complexity:
    // one test of the mode, and the cost of body.
    template <class Body>
        requires CompiledBody<Body, key_brand> && ::foundation::core::ReachesNoErasedObject<Body>
    [[nodiscard]] CRUCIBLE_INLINE CompiledAnswer<Body> with_compiled(Body&& body) & noexcept;

    // A body that reaches an erased object or a context, and a temporary
    // context, bind to these overloads, so the refusal gives its reason.  An
    // erased object hides the type behind it, so the walk of the gate cannot
    // read the context there (the erased object of foundation/core/Frame.h).
    template <class Body>
        requires CompiledBody<Body, key_brand> && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_compiled(Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires(!::foundation::core::ReachesNoLoanKey<Body, key_brand>)
    void with_compiled(Body&& body) & =
        delete("a body of with_compiled reaches a context, so it could change the mode of the context or open a second "
               "scope: capture no context and no object that holds one, and read the context through scope.context()");
    template <class Body>
    void with_compiled(Body&& body) && =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

    // The address of the slot of an output or an input of the matched op
    // (CompiledScope::resolve_slot_address), for a front end at the foreign
    // ABI, such as the vessel.  The address stays valid until the next
    // dispatch or the next change of the mode of the context.  A body of
    // with_compiled gives no address back, so an address leaves the replay only
    // through this door.  The position and the time of the call come from the
    // front end, so the door gives a refusal: NotReplaying while the context
    // records, and the refusals of the engine
    // (ReplayEngine::resolve_slot_address).  Complexity: O(1).
    // A const name of the context reads no address: only a mutable name, which the Vigil holds, reads one.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_HOT SlotAddress read_slot_address(SlotPosition<Side> position) & {
        if (plan_.is_none()) [[unlikely]]
            return ::fixy::err(AddressRefusal::NotReplaying);
        return resolve_slot_address_(position);
    }
    template <SlotSide Side>
    SlotAddress read_slot_address(SlotPosition<Side> position) && =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

    // The storage that an external slot of the active plan holds: the
    // storage that the last live op that read the slot bound to it
    // (bind_external_reads).  A pause keeps each slot, so the read then gives
    // the storages of the last iteration.  No value while the context records,
    // for an id outside the plan or of a pooled slot, and for an external slot
    // that no live op bound yet.  A mutable name only, as for
    // read_slot_address.  Complexity: O(1).
    [[nodiscard]] ::fixy::Option<TensorData> read_external_data(SlotId sid) & {
        const ::fixy::Option<DagRef<MemoryPlan const>> held = is_paused_ ? active_region_node_().plan.option() : plan_;
        for (const DagRef<MemoryPlan const>& plan : held) {
            if (external_slot_(plan->slots.view(), sid).is_none()) return ::fixy::none;
            return pool_.slot_data(sid, pool_.initialized_view_());
        }
        return ::fixy::none;
    }
    ::fixy::Option<TensorData> read_external_data(SlotId) && =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

    // Moves the replay to the region of the entry of the cache in slot at
    // div_pos.  Safe to call part-way through an iteration.  The guard takes
    // a second lease of the new region after the migration read the old one,
    // and it ends the lease of the old region only then.  A region with no
    // memory plan cannot replay, so the context stays as it is and the call
    // gives no_plan.
    //
    // The plan of the new region can name a pool that the host cannot give.
    // Then the call gives storage_refused, and the context records with no
    // plan, no region and no lease of its guard, as after deactivate
    // (refuse_storage_).  The context does not go back to the old region: at
    // each of the two sites below the replay of the old region stopped before
    // the new pool asked for storage.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ActivationRefusal>
    switch_region(RegionCache const& cache, RegionCache::Slot slot, uint32_t div_pos) CRUCIBLE_NO_THREAD_SAFETY {
        CRUCIBLE_PRE(plan_.is_some());
        const DagRef<RegionNode const> alt =
            cache.region_of(*table_, slot).expect("the cache gives the slot of an entry that holds a lease");
        CRUCIBLE_LET_ELSE(new_plan, alt->plan.option(), ::fixy::err(ActivationRefusal::no_plan));
        // The lease change of the guard and the write of the plan state the
        // pair of the new region on each path that gives a value, so the check
        // of each path is an oracle of the test builds.

        if (div_pos == 0) {
            stop_replay_();
            // A refusal here finds the plan gone, the old pool ended and the
            // guard still on the old region.  The context records after it,
            // with no plan, no region and no lease.  No op of the old region
            // ran in this iteration before the position 0, so the old pool
            // held nothing to keep.
            if (pool_.init(allocation_, *new_plan).is_err()) [[unlikely]]
                return refuse_storage_();
            lend_guard_(cache, slot);
            plan_ = ::fixy::some(new_plan);
            CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, holds_pair_(alt, new_plan));
            return ::fixy::Unit{};
        }

        // The engine lets the old region go, and the lease change below binds
        // it to the new region.
        engine_.clear_();
        // Detaching empties the pool, which makes the view stale, but it goes
        // out of scope before anything touches the pool again.
        auto pv = pool_.initialized_view_();
        const PoolBlock old_pool = pool_.detach(pv);
        // The listed reads name slots of the old plan.
        drop_external_reads_();
        // A refusal here finds the engine clear, the pool empty, the plan and
        // the guard still on the old region, and the bytes of the old pool in
        // old_pool.  The context records after it, with no plan, no region and
        // no lease, and the old bytes end with this call.  That is the state
        // that a divergence with no alternative region gives: there the
        // caller deactivates the context, and the pool of the old region ends
        // too.  The front end ran each op before the divergence itself, so
        // the record of the next ops reads no byte of the old pool.
        if (pool_.init(allocation_, *new_plan).is_err()) [[unlikely]]
            return refuse_storage_();
        // The migration reads the slots of the plans of the two regions.  It
        // reads the old region through the lease of the guard at the call, so
        // the read names the region that the guard holds then: a lease change
        // of the guard before the call gives the region of the new lease, and
        // never a region whose lease ended.
        migrate_prefix_slots_(
            *table_->region_of(guard_).expect("a compiled context holds the lease of the region that it replays"), *alt,
            old_pool.view(), div_pos);

        // The guard takes the lease of the new region first, and then ends the
        // lease of the old one (the life of a region of crucible/HeldRegions.h).
        // The plan changes with the region.
        lend_guard_(cache, slot);
        plan_ = ::fixy::some(new_plan);

        // Replay the prefix the two regions share, so the new region resumes
        // where the old one diverged.
        auto av = engine_.active_view_();
        for (uint32_t i = 0; i < div_pos; i++) {
            // The engine was just pointed at alt, and these are alt's own
            // hashes read back in order, so a step with no match means that
            // the cursor of the engine is out of step.  The data is not bad.
            // The expect ends the process in each build, and it runs once for
            // each op of the shared prefix, at the switch of a region only.
            static_cast<void>(engine_.advance(alt->op_at(i).schema_hash, alt->op_at(i).shape_hash, av)
                                  .matched()
                                  .expect("the own hashes of a region match its ops at the switch of the region"));
        }

        // Leaving the region on the old region while the engine has moved to
        // the new one is the torn pair the activation contract guards
        // against.
        CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, holds_pair_(alt, new_plan));
        return ::fixy::Unit{};
    }

    // The context replays a region exactly when it holds the plan of that
    // region, so the mode is the presence of the plan.
    [[nodiscard]] ContextMode mode() const { return plan_.is_some() ? ContextMode::COMPILED : ContextMode::RECORD; }
    [[nodiscard]] bool is_compiled() const { return plan_.is_some(); }
    [[nodiscard]] bool is_recording() const { return plan_.is_none(); }

    [[nodiscard]] friend constexpr bool view_ok(CrucibleContext const& c,
                                                std::type_identity<ctx_mode::Compiled>) noexcept {
        return c.plan_.is_some();
    }

    [[nodiscard]] uint64_t compiled_iterations() const { return compiled_iterations_.get(); }
    [[nodiscard]] uint64_t diverged_count() const { return diverged_count_.get(); }
    // The count of the activations and switches that gave storage_refused.
    [[nodiscard]] uint64_t storage_refusals() const { return storage_refusals_.get(); }
    // Lends the region of the lease of the guard to body: the region that the
    // context replays.  The door gives the result of body, or none while the
    // context records.  The lease holds the region in the table, and the region
    // does not live in this context, so no link of the region leaves the call
    // (the read of a region of crucible/HeldRegions.h).  Complexity: two
    // compares and the body.
    template <class Body>
        requires RegionReadBody<Body>
    [[nodiscard]] RegionReadAnswer<Body> with_active_region(Body&& body) const noexcept {
        return table_->with_region(guard_, static_cast<Body&&>(body));
    }
    template <class Body>
        requires(!RegionReadBody<Body>)
    void with_active_region(Body&&) const =
        delete("a body of with_active_region reads the region in the call: it throws nothing, its result holds no "
               "borrow, and it stores no borrow outside, so no link of the region outlives the lease of the guard");

    // The holder of the lease of the guard, as the source of a second lease,
    // such as an entry of the region cache (HeldRegions::hold).
    [[nodiscard]] HeldRegions::Holder const& active_lease() const noexcept { return guard_; }

    [[nodiscard]] const ReplayEngine& engine() const& { return engine_; }
    const ReplayEngine& engine() const&& =
        delete("a temporary context releases its engine at the end of the statement. Use a context that has a name");
    // The test door of the engine: a test or a bench of the engine alone drives
    // the engine of a context, which owns the pool that the engine reads.  The
    // capability of a test keeps product code out.  An advance or a reset
    // through the door counts no iteration and moves no cursor of the external
    // reads.
    [[nodiscard]] ReplayEngine& engine(::foundation::effects::Test const& /*test*/) & noexcept { return engine_; }
    [[nodiscard]] const PoolAllocator& pool() const& { return pool_; }
    const PoolAllocator& pool() const&& =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

private:
    // The doors of the compiled scope read the members below while the
    // context replays a region (the compiled scope).  The scope is the proof
    // of the compiled mode, so no door of the scope tests the mode.
    friend class CompiledScope;

    // The proof of the compiled mode that the scope holds.  The door gives the
    // view on the erased identity through erase_brand.  The brand of mint_view
    // names the door and not the caller, so each context gets the same brand,
    // and the rule brand-escape refuses a fresh brand that leaves the door.
    using CompiledView = ::fixy::ScopedView<CrucibleContext, ctx_mode::Compiled>;

    // The address of a slot of the matched op in the pool of this context
    // (ReplayEngine::resolve_slot_address), for the scope and for the door of
    // an address.  The engine checks that it is live.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_INLINE SlotAddress resolve_slot_address_(SlotPosition<Side> position) const {
        auto av = engine_.active_view_();
        return engine_.resolve_slot_address(position, pool_, av);
    }

    // The View of the slot sid of an input of op, or no View for a slot that
    // op also writes, and the cases of PoolAllocator::slot_view.
    template <class T>
    [[nodiscard]] ::fixy::Option<::fixy::View<T const>> input_slot_view_(TraceEntry const& op, SlotId sid) const {
        const bool is_written =
            op.output_slot_ids().walk().any_of([sid](SlotId const& output) noexcept { return output == sid; });
        if (is_written) return ::fixy::Option<::fixy::View<T const>>{::fixy::none};
        auto pv = pool_.initialized_view_();
        return pool_.slot_view<T>(sid, pv);
    }

    // The bitset below is sized at this bound, so a plan with more slots than
    // this would lose track of which it had already copied and copy some
    // twice. It is far tighter than the allocator's own slot ceiling, which is
    // why the migration checks it separately.
    static constexpr uint32_t MIGRATION_MAX_SLOTS = 1024;
    static constexpr uint32_t VISITED_WORDS = ::fixy::div_ceil(MIGRATION_MAX_SLOTS, uint32_t{64});

    // The windows of the outputs of the matched op in the bytes of the pool,
    // one for each output, in the order of the outputs.
    using OutputWindows = ::fixy::FixedList<::foundation::ByteWindow, ::foundation::max_block_windows>;

    // A slot that the plan of the active region marks external.  The door
    // external_slot_ is the one source, so a register door that takes one
    // writes no pooled slot.  The class is private to the context, and only
    // the list of the reads holds one, which each change of the active
    // region drops.  It holds one SlotId, so it costs what a SlotId costs.
    class ExternalSlotId final {
    public:
        [[nodiscard]] constexpr SlotId slot() const noexcept { return slot_; }

    private:
        friend struct CrucibleContext;

        constexpr explicit ExternalSlotId(SlotId slot) noexcept : slot_{slot} {}

        SlotId slot_{};
    };

    // The slot of the id, when the slot of the plan at the id is external,
    // or no value for an id outside the plan and for a pooled slot.
    // Complexity: O(1).
    [[nodiscard]] static constexpr ::fixy::Option<ExternalSlotId>
    external_slot_(::fixy::View<const TensorSlot> plan_slots, SlotId sid) noexcept {
        // The window of one slot holds the one bound test.
        const bool is_external =
            plan_slots.window<1>(sid.raw()).is_some_and([](::fixy::View<const TensorSlot, 1> const& planned) noexcept {
                return planned.at(::fixy::index<0>()).is_external;
            });
        if (!is_external) return ::fixy::none;
        return ::fixy::some(ExternalSlotId{sid});
    }

    // One read of an external slot by an op of the active region: the op,
    // the slot and the position of the input.  The slot and the position
    // have no default, so the read has none.
    struct ExternalRead {
        OpIndex op{};
        ExternalSlotId slot;
        InputPosition input;
        [[maybe_unused]] ::fixy::FixedArray<uint8_t, 2> pad{};
    };

    CRUCIBLE_INLINE void register_external_(ExternalSlotId external, TensorData data) {
        auto pv = pool_.initialized_view_();
        register_external_with_(external, data, pv);
    }

    // The same, with the proof of the initialized pool of the caller.  The
    // bind of the reads of one op mints the proof one time, for all its reads.
    CRUCIBLE_INLINE void register_external_with_(ExternalSlotId external, TensorData data,
                                                 PoolAllocator::InitializedView const& pv) {
        pool_.register_external(external.slot(), data, pv);
    }

    // Registers the bytes from offset as the external slot sid of the active plan,
    // or gives the refusal, and the pool then keeps the slot as it was (the scope
    // of external slots).  The slot id comes from the caller of the scope, so an
    // id outside the plan gives OutsidePlan.  Complexity: O(1).
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ViewRefusal> register_bytes_(MemoryPlan const& plan, SlotId sid,
                                                                            ::fixy::View<uint8_t> bytes,
                                                                            ::fixy::ByteCount offset) noexcept {
        using Registered = ::fixy::Result<::fixy::Unit, ViewRefusal>;
        return plan.slots.view().get(sid.raw()).match(
            [this, sid, bytes, offset](auto planned_slot) noexcept -> Registered {
                const TensorSlot& slot = *planned_slot;
                if (!slot.is_external) [[unlikely]]
                    return ::fixy::err(ViewRefusal::PooledSlot);
                if (pool_.holds_bytes_(sid)) [[unlikely]]
                    return ::fixy::err(ViewRefusal::AlreadyRegistered);
                return bytes.window(offset.raw(), slot.nbytes)
                    .match(
                        [this, sid, &slot](::fixy::View<uint8_t> planned) noexcept -> Registered {
                            if (!is_aligned_for_(slot.dtype, planned)) [[unlikely]]
                                return ::fixy::err(ViewRefusal::Misaligned);
                            pool_.register_external_bytes_(sid, planned);
                            return ::fixy::Unit{};
                        },
                        []() noexcept -> Registered { return ::fixy::err(ViewRefusal::TooSmall); });
            },
            []() noexcept -> Registered { return ::fixy::err(ViewRefusal::OutsidePlan); });
    }

    // Registers each entry in order through register_one, which gives a Result.
    // At the first refusal it drops the earlier entries and gives the refusal.
    // Complexity: O(entries.size()).
    template <class Entry, class RegisterOne>
    [[nodiscard]] ::fixy::Option<ViewRefusal> register_each_(::fixy::View<const Entry> entries,
                                                             RegisterOne const& register_one) noexcept {
        size_t registered = 0;
        for (const Entry& entry : entries) {
            const ::fixy::Option<ViewRefusal> refusal = register_one(entry).err();
            if (refusal.is_some()) [[unlikely]] {
                drop_slots_(entries.window(0, registered).expect("the loop registered the entries before this one"));
                return refusal;
            }
            ++registered;
        }
        return ::fixy::none;
    }

    // Registers each window of the blocks that the frame of with_external_blocks
    // holds.  A block goes out of the list for the lend of its bytes and back into
    // it, and its bytes stay where they are.  Complexity: O(windows).
    [[nodiscard, gnu::noinline]] ::fixy::Option<ViewRefusal> register_windows_(MemoryPlan const& plan,
                                                                               ExternalBlocks& held) noexcept {
        return register_each_(
            ::fixy::as_const(held.windows).view(),
            [this, &plan, &held](const ExternalWindow& window) noexcept -> ::fixy::Result<::fixy::Unit, ViewRefusal> {
                if (window.block.raw() >= held.blocks.size()) [[unlikely]]
                    return ::fixy::err(ViewRefusal::NoBlock);
                ::fixy::Option<ExternalBlock> taken =
                    held.blocks.exchange(window.block.raw(), ::fixy::Option<ExternalBlock>{::fixy::none});
                if (taken.is_none()) [[unlikely]]
                    return ::fixy::err(ViewRefusal::NoBlock);
                ExternalBlock block = std::move(taken).expect("the test above found a block");
                const ::fixy::Result<::fixy::Unit, ViewRefusal> registered =
                    register_bytes_(plan, window.slot, block.view(), window.offset);
                static_cast<void>(held.blocks.exchange(window.block.raw(), ::fixy::some(std::move(block))));
                return registered;
            });
    }

    // Registers each View of with_foreign_views.  Complexity: O(views.size()).
    [[nodiscard, gnu::noinline]] ::fixy::Option<ViewRefusal>
    register_foreign_(MemoryPlan const& plan, ::fixy::View<const ForeignView> views) noexcept {
        return register_each_(views, [this, &plan](const ForeignView& given) noexcept {
            return register_bytes_(plan, given.slot, given.bytes, ::fixy::ByteCount{size_t{0}});
        });
    }

    // Takes the slot of each entry back to its state after the activation.  Each
    // entry is an external slot of the active plan, because register_each_
    // registered it, and the lend of the scope keeps the plan.  Complexity:
    // O(entries.size()).
    template <class Entry>
    [[gnu::noinline]] void drop_slots_(::fixy::View<const Entry> entries) noexcept {
        for (const Entry& registered : entries)
            pool_.drop_external_(registered.slot);
    }

    // The answer of a scope whose list gave refusal: the refusal, or the result of
    // body, after which each entry drops.  Complexity: O(entries.size()), and the
    // cost of body.
    template <class Entry, class Body>
    [[nodiscard]] ExternalAnswer<Body> answer_scope_(::fixy::Option<ViewRefusal> refusal,
                                                     ::fixy::View<const Entry> entries, CompiledScope& scope,
                                                     Body&& body) noexcept {
        using Answer = ExternalAnswer<Body>;
        return refusal.match([](ViewRefusal reason) noexcept -> Answer { return ::fixy::err(reason); },
                             [this, entries, &scope, &body]() noexcept -> Answer {
                                 if constexpr (std::is_void_v<std::invoke_result_t<Body&&, CompiledScope&>>) {
                                     static_cast<Body&&>(body)(scope);
                                     drop_slots_(entries);
                                     return ::fixy::Unit{};
                                 } else {
                                     Answer given{static_cast<Body&&>(body)(scope)};
                                     drop_slots_(entries);
                                     return given;
                                 }
                             });
    }

    // Binds the listed reads of the op at matched to the live op, and passes
    // the reads of the earlier ops.  The cursor stops at the first read of a
    // later op, and at the end of the list.  The window of one read at the
    // cursor is the test of the end, and its View is never the empty value of
    // its Option, so the read has no second test.  The pool of a replay is
    // initialized, and the proof of it serves each read of the op.
    [[gnu::noinline]] void bind_reads_up_to_(OpIndex matched, const ValidatedOp& live) {
        enum class ReadStep : uint8_t {
            Stop,
            Next,
        };
        const auto pv = pool_.initialized_view_();
        const ::fixy::View<const ExternalRead> reads = external_reads_.view();
        while (reads.window<1>(next_external_read_)
                   .match(
                       [this, matched, &live, &pv](::fixy::View<const ExternalRead, 1> at) noexcept {
                           const ExternalRead& read = at.at(::fixy::index<0>());
                           if (read.op.raw() > matched.raw()) return ReadStep::Stop;
                           if (read.op.raw() == matched.raw()) bind_external_read_(live, read, pv);
                           ++next_external_read_;
                           return ReadStep::Next;
                       },
                       [] noexcept { return ReadStep::Stop; })
               == ReadStep::Next) {}
    }

    // Binds one external slot to the storage of one input of the live op.  A
    // slot holds one storage, so the slot takes the address of the first
    // byte of the storage, and two views at different offsets of one storage
    // bind the slot to one address.  The guard matched the shape hash of the
    // inputs, so the input is in the live op.  The live op comes from the
    // front end, and a collision of the hash can name an input past its
    // inputs, so the window of the input keeps each read in bounds.  It is the
    // one compare of the position against the input count of the live op.
    void bind_external_read_(const ValidatedOp& live, const ExternalRead& read,
                             PoolAllocator::InitializedView const& pv) {
        live.input_records()
            .window<1>(read.input.raw())
            .match(
                [this, &read, &pv](::fixy::View<const TensorMeta, 1> input) noexcept {
                    storage_address(input.at(::fixy::index<0>()))
                        .match([this, &read,
                                &pv](TensorData data) noexcept { register_external_with_(read.slot, data, pv); },
                               []() noexcept {});
                },
                [] noexcept {});
    }

    void drop_external_reads_() noexcept {
        external_reads_ = ::fixy::HeapArray<ExternalRead>{};
        next_external_read_ = 0;
    }

    // The active region.  A compiled context has one, and the lease of its
    // guard holds it.
    [[nodiscard]] const RegionNode& active_region_node_() const {
        return *ConstRegionLink{region_}.expect("a compiled context has a region");
    }

    // The three lease changes of the guard (the lease of the guard).  Each one
    // changes the lease, and then the region of the context becomes the region
    // of the new lease, and the engine binds that region from its first op.  So
    // the lease, the region and the engine change in one call, and no caller
    // can bind the engine to the region of an old lease.  The engine checks the
    // slot ids of the region against the pool, so a caller that takes a lease
    // initializes the pool of its plan first.  Complexity: the change, two
    // compares, and the init of the engine.
    //
    // hold_guard_: the guard takes a second lease of the region of source, and
    // then ends its old lease.
    void hold_guard_(HeldRegions::Holder const& source) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        table_->hold(guard_, source);
        take_guard_region_();
    }
    // lend_guard_: the guard takes a second lease of the entry of the cache in
    // slot, and then ends its old lease.
    void lend_guard_(RegionCache const& cache, RegionCache::Slot slot) noexcept CRUCIBLE_NO_THREAD_SAFETY {
        cache.lend(*table_, slot, guard_);
        take_guard_region_();
    }
    // drop_guard_: the guard ends its lease, so the context holds no region,
    // and the engine stays clear.
    void drop_guard_() noexcept CRUCIBLE_NO_THREAD_SAFETY {
        table_->drop(guard_);
        take_guard_region_();
    }
    // The second half of each lease change of the guard above, and of no other
    // door: the region of the lease, and the bind of the engine to it.
    void take_guard_region_() noexcept CRUCIBLE_NO_THREAD_SAFETY {
        region_ = table_->region_of(guard_);
        if (region_.is_some()) engine_.init_(*table_, guard_, pool_);
    }

    // True when the context holds region and plan as its pair: the plan,
    // which is the mode, and the region of the guard.
    [[nodiscard]] bool holds_pair_(DagRef<RegionNode const> region, DagRef<MemoryPlan const> plan) const noexcept {
        return ::fixy::same_target(plan_, ::fixy::some(plan)) && ::fixy::same_target(region_, ::fixy::some(region));
    }

    // Stops the replay, and keeps the lease of the guard: the plan goes, so
    // the mode records, the list of the external reads drops, and the engine
    // lets its region go, so a stale proof of the active mode ends the
    // process.  Then the pool ends.  An activation and a switch call it before
    // the guard takes its new lease, so the guard holds the old region until
    // then.
    void stop_replay_() {
        plan_ = ::fixy::none;
        is_paused_ = false;
        drop_external_reads_();
        engine_.clear_();
        pool_.destroy();
    }

    // The end of an activation or a switch whose pool the host refused
    // (PoolAllocator::init).  The context goes to the state that deactivate
    // gives, from each state that the three callers leave: no plan, no
    // region, no lease of the guard, a clear engine and an empty pool.  So
    // the context records from the next op, and no door of the compiled mode
    // opens on a pool that was not built.  The count of the refusals goes up
    // by one, and the door gives storage_refused.  The path is cold and out
    // of line, so each caller holds one call of it.
    //
    // The context remembers no refused region.  A refusal of the host can end
    // when memory comes back, so a later activation of the same region asks
    // the host again, and that is the right behavior.  The bound is with the
    // caller: a Vigil asks at most one time for each publication of a region,
    // at the end of its alignment, at a load or at a rollback, and at most
    // one time for each divergence, at a switch.  The replay or the record
    // of an op asks for no storage, so no run of ops repeats a request.
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE ::fixy::Result<::fixy::Unit, ActivationRefusal> refuse_storage_() {
        deactivate();
        storage_refusals_.bump();
        return ::fixy::err(ActivationRefusal::storage_refused);
    }

    // True when the first byte of the bytes is aligned for an element of the
    // type, or the bytes hold no byte.  A complex element is aligned for its
    // part, so its alignment is half its size.  An element of one byte and
    // the undefined type ask for no alignment.  Complexity: O(1).
    [[nodiscard]] static bool is_aligned_for_(ScalarType dtype, ::fixy::View<uint8_t> bytes) noexcept {
        const bool is_complex =
            dtype == ScalarType::ComplexHalf || dtype == ScalarType::ComplexFloat || dtype == ScalarType::ComplexDouble;
        const uint8_t size = element_size(dtype).raw();
        const uint8_t alignment = is_complex ? static_cast<uint8_t>(size / 2) : size;
        return ::fixy::mint_run_address(bytes, 0).is_none_or([alignment](::fixy::RunAddress const& first) noexcept {
            switch (alignment) {
                case 2:
                    return is_aligned<2>(first);
                case 4:
                    return is_aligned<4>(first);
                case 8:
                    return is_aligned<8>(first);
                default:
                    return true;
            }
        });
    }

    // The window of each output of the matched op, from the slot of plan,
    // the plan of the active region that the scope holds: the offset of its
    // first byte and its count of bytes.  An external slot holds bytes of its owner, and no window of
    // the pool, so it gives ExternalOutput.  The column of bytes of the pool
    // holds the same window for each pooled slot, because register_external, the
    // scopes of external slots and the list of the external reads refuse a
    // pooled slot of the active plan (ExternalSlotId).  The type states the
    // fact, so the check of each output is an oracle of the test builds: there
    // a pooled slot with another address or View ends the process.
    // Complexity: O(outputs).
    [[nodiscard]] ::fixy::Result<OutputWindows, OutputRefusal> output_windows_(MemoryPlan const& plan) const {
        using ::fixy::side_as;
        using Start = ::foundation::core::side::WindowStart;
        using Length = ::foundation::core::side::WindowLength;
        OutputWindows windows{};
        CRUCIBLE_TRY(op, engine_.last_matched_op().ok_or(OutputRefusal::NoMatchedOp));
        for (const SlotId sid : op.entry().output_slot_ids()) {
            if (!sid.is_valid()) [[unlikely]]
                return ::fixy::err(OutputRefusal::NoSlot);
            const TensorSlot& slot =
                *plan.slots.view().get(sid.raw()).expect("init checked each slot id against the plan");
            if (slot.is_external) [[unlikely]]
                return ::fixy::err(OutputRefusal::ExternalOutput);
            CRUCIBLE_ORACLE(::foundation::core::OracleKind::restated_write, pool_.is_pool_window_(sid, slot));
            const ::foundation::ByteWindow window{side_as<Start>(::fixy::ByteCount{slot.offset_bytes}),
                                                  side_as<Length>(::fixy::ByteCount{slot.nbytes})};
            if (windows.append(window).is_err()) [[unlikely]]
                return ::fixy::err(OutputRefusal::TooManyOutputs);
        }
        return windows;
    }

    // The refusal of the outputs for a refusal of the frame door.
    [[nodiscard]] static constexpr OutputRefusal output_refusal_of_(::foundation::WindowRefusal refusal) noexcept {
        switch (refusal) {
            case ::foundation::WindowRefusal::outside_block:
                return OutputRefusal::OutsidePool;
            case ::foundation::WindowRefusal::misaligned:
                return OutputRefusal::Misaligned;
            case ::foundation::WindowRefusal::partial_element:
                return OutputRefusal::PartialElement;
            case ::foundation::WindowRefusal::overlap:
                return OutputRefusal::Overlap;
            default:
                ::fixy::unreachable();
        }
    }

    void migrate_prefix_slots_(const RegionNode& old_region, const RegionNode& alt,
                               ::fixy::View<const uint8_t> old_pool, uint32_t div_pos) CRUCIBLE_NO_THREAD_SAFETY {
        // The two regions are compiled regions, so each has a plan.  A region
        // with no plan ends the process in each build.
        const MemoryPlan& old_plan = *old_region.plan.expect("the region of a migration has a memory plan");
        const MemoryPlan& new_plan = *alt.plan.expect("the region of a migration has a memory plan");
        const uint32_t old_num_slots = old_plan.num_slots();
        const uint32_t new_num_slots = new_plan.num_slots();
        // The bound of the bitset below.  The check runs in each build and
        // before any slot is copied, so a plan that the bitset cannot track
        // is refused and not half-migrated.  It is not a CRUCIBLE_PRE: under
        // the `ignore` semantic a CRUCIBLE_PRE gives its condition to the
        // optimizer as an assumption, and no check of that condition after
        // the assumption is certain to stay.
        CRUCIBLE_FATAL_INVARIANT(new_num_slots <= MIGRATION_MAX_SLOTS);
        using VisitedWord = ::fixy::Index<VISITED_WORDS>;
        ::fixy::FixedArray<uint64_t, VISITED_WORDS> visited{};

        for (uint32_t i = 0; i < div_pos; i++) {
            const auto& old_te = old_region.op_at(i);
            const auto& new_te = alt.op_at(i);

            // An op with no output slot ids has nothing to migrate.
            const ::fixy::View<const SlotId> old_ids = old_te.output_slot_ids();
            const ::fixy::View<const SlotId> new_ids = new_te.output_slot_ids();
            if (old_ids.size() == 0 || new_ids.size() == 0) continue;

            // Armed in a release build. The loop below pairs the output slot
            // ids of the two ops. The prefix ops carry identical schema and
            // shape hashes, which is exactly why unequal output counts mean
            // the region pair is corrupt.
            CRUCIBLE_FATAL_INVARIANT(old_te.num_outputs() == new_te.num_outputs());

            for (auto [old_id, new_id] : old_ids.walk().try_zip(new_ids.walk()).expect("the output counts are equal")) {
                const SlotId old_sid = *old_id;
                const SlotId new_sid = *new_id;

                if (!old_sid.is_valid() || !new_sid.is_valid()) continue;

                // Each id indexes the slot array of its own plan on the next
                // line, and the new id then indexes the bitset on the stack.
                // The check of the new id and the check of the plan bound
                // above keep the bitset index below MIGRATION_MAX_SLOTS.
                CRUCIBLE_FATAL_INVARIANT(old_sid.raw() < old_num_slots);
                CRUCIBLE_FATAL_INVARIANT(new_sid.raw() < new_num_slots);

                const TensorSlot& old_slot = *old_plan.slots.view()
                                                  .get(old_sid.raw())
                                                  .expect("the check above keeps the old slot id below its count");
                const TensorSlot& new_slot = *new_plan.slots.view()
                                                  .get(new_sid.raw())
                                                  .expect("the check above keeps the new slot id below its count");
                if (old_slot.is_external || new_slot.is_external) continue;

                const uint32_t ns = new_sid.raw();
                const VisitedWord word = VisitedWord::check(ns / 64).expect(
                    "the bound of the plan keeps a slot id of the migration below MIGRATION_MAX_SLOTS");
                const uint64_t bit = uint64_t{1} << (ns % 64);
                if ((visited.at(word) & bit) != 0) continue;
                visited.set(word, visited.at(word) | bit);

                // The copy takes the bytes of the old slot that the new slot
                // holds.  A new slot smaller than the old one gets its own
                // size, so the copy never writes past it into a neighbor or
                // past the end of the pool.  Each init checked its slots
                // against its pool, so each window fits.
                const uint64_t nbytes = ::fixy::min(old_slot.nbytes, new_slot.nbytes);
                if (nbytes == 0) continue;
                const ::fixy::View<const uint8_t> source =
                    old_pool.window(old_slot.offset_bytes, nbytes).expect("the old init kept each slot in its pool");
                pool_.copy_into_slot_(new_sid, source);
            }
        }
    }

    // The engine sits at offset zero, so its own hot cache line is this
    // object's hot cache line, and the plan that each dispatch reads as the
    // mode follows it on that line.  The count of iterations and the list of
    // the external reads with its cursor share the next one, so the replay of
    // an op that reads no external touches no other line of this object.  The
    // pool follows, and its three columns share the third line with the region
    // of the guard.  The table and the lease of the guard are read only at a
    // change of the region, and the count of divergences is cold.  The check
    // file of this header pins the size.
    ReplayEngine engine_;  // 56 bytes, offset 0
    // The plan of the region that the context replays, or none while it
    // records: the context replays exactly when it holds a plan.  Only
    // bind_ and switch_region set it, from the plan of the region of the
    // lease of the guard, and stop_replay_ clears it, so the plan and the
    // region change together.  with_compiled gives the plan to the scope as a
    // Ref, so no door of the scope tests it.
    ::fixy::Option<DagRef<MemoryPlan const>> plan_{};  // offset 56
    // The count of completed iterations only goes up, and it is never reset.
    // Its type starts it at zero and steps it by one, so no bump can wrap it
    // (the wide counter of fixy/Mutation.h).
    ::fixy::WideMonotonic<1> compiled_iterations_ = ::fixy::mint_wide_monotonic<1>();  // offset 64
    // The reads of the external slots of the active region, in the order of
    // the ops (list_external_reads), and the next read of the iteration, at
    // most the count of the reads.  The list is empty while the context
    // records, and from a change of the active region to the next list.
    ::fixy::HeapArray<ExternalRead> external_reads_{};  // 16 bytes, offset 72
    uint32_t next_external_read_ = 0;  // offset 88
    // True while the replay of the region of the guard stands between two
    // iterations (pause).  The context then holds no plan, so each reader of
    // the mode sees a context that records.
    bool is_paused_ = false;  // offset 92
    [[maybe_unused]] ::fixy::FixedArray<uint8_t, 3> cursor_pad_{};
    // The table of leases of the foreground that the constructor received.
    // The guard holds its lease there, and only the doors of activation, of a
    // switch and of a deactivation read the table.
    ::fixy::Ref<HeldRegions> table_;  // offset 96
    // The three columns of the pool take bytes 40 to 87 of it, so they take
    // bytes 144 to 191 of this object: one cache line.
    PoolAllocator pool_;  // 96 bytes, offset 104
    // Guard of an activation
    //   region_ is the region that the context replays, and guard_ is the
    //   holder of its lease in the table, or none of the two while the context
    //   records.  The region lives while the lease lives: the sweep of the
    //   region store frees no region whose word a cell of the table names
    //   (crucible/HeldRegions.h).  The guard is private, so no code outside the
    //   context reaches the holder, and no other body ends its lease.  Only the
    //   three doors activate, switch_region and deactivate change the two, each
    //   through a lease change of the guard (hold_guard_, lend_guard_ and
    //   drop_guard_), which changes the lease, then the region, and then binds
    //   the engine to the region of the lease.  Only an activation, a switch
    //   and the list of the external reads read the region, so it stands after
    //   the pool, past the line of the columns.
    ConstRegionLink region_{};  // offset 200
    HeldRegions::Holder guard_{};  // 16 bytes, offset 208
    // The count of divergences, with the type of the count of iterations.
    ::fixy::WideMonotonic<1> diverged_count_ = ::fixy::mint_wide_monotonic<1>();  // offset 224
    // The count of the activations and switches whose pool the host refused
    // (refuse_storage_), with the type of the count of iterations.  It is
    // cold, as the count of divergences is.
    ::fixy::WideMonotonic<1> storage_refusals_ = ::fixy::mint_wide_monotonic<1>();  // offset 232
    // The allocation capability that the constructor received.  The pool of
    // each activated region allocates only through it.  The tag is empty, so
    // it adds no storage.  It has no initializer, because the one
    // constructor sets it.
    [[no_unique_address]] ::foundation::effects::Alloc allocation_;
    // The one key of the doors of this context (the key of a context).  It is
    // empty, so it takes no byte.  No member gives it out, and no door takes a
    // key, so its one reader is the walk of the gate.  It does not copy and
    // does not move.
    [[no_unique_address]] ::foundation::core::HolderKey<CrucibleContext> key_{};
};

// Compiled scope
//   with_compiled(body) of a CrucibleContext lends a CompiledScope to body
//   while the context replays a region, and gives no value while it records.
//   The scope holds each door of the compiled mode: the advance of an op, the
//   addresses and the views of the slots of the matched op, the list and the
//   binds of the reads of the external slots, and the scopes of external
//   slots.
//
//   The gate of with_compiled refuses a body that reaches a context (the key
//   of a context), and the scope gives its context only by a reference to
//   const.  So no body changes the mode of a context while a scope lives, and
//   no body opens a second scope.  The scope does not copy or move, and the
//   result of a body holds no borrow, so the scope ends with the call of its
//   body.  So no proof of the compiled mode outlives the mode, and no door of
//   the scope tests the mode.  The scope holds its context and the private
//   proof of the mode of the context.
class [[nodiscard]] CompiledScope final {
public:
    CompiledScope(CompiledScope const&) = delete("a compiled scope lives for the call of the body of with_compiled");
    CompiledScope&
    operator=(CompiledScope const&) = delete("a compiled scope lives for the call of the body of with_compiled");
    CompiledScope(CompiledScope&&) = delete("a compiled scope lives for the call of the body of with_compiled");
    CompiledScope&
    operator=(CompiledScope&&) = delete("a compiled scope lives for the call of the body of with_compiled");
    ~CompiledScope() = default;

    // Advances the replay over one op: the guard of the op at the cursor reads
    // the two hashes (ReplayEngine::advance).  A COMPLETE counts an iteration
    // of the region, and a DIVERGED counts a divergence (counted_).
    [[nodiscard, gnu::flatten]] CRUCIBLE_HOT ReplayStep advance(SchemaHash schema_hash, ShapeHash shape_hash) & {
        return counted_(context_->engine_.advance(schema_hash, shape_hash));
    }

    // The address of the slot of an output or an input of the matched op: the
    // first byte of the storage of the slot (ReplayEngine::resolve_slot_address).
    // It points into the pool of the context, or into the storage that the
    // owner of an external slot registered.  A position past the slots of its
    // side and a scope with no matched op give their refusals.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_HOT SlotAddress resolve_slot_address(SlotPosition<Side> position) const& {
        return context_->resolve_slot_address_(position);
    }

    // The proof of the op that the last advance of the scope matched, for its
    // step, or no value for a DIVERGED step (ReplayEngine::matched_op).
    [[nodiscard]] CRUCIBLE_HOT ::fixy::Option<MatchedOp> matched_op(ReplayStep step) const& {
        return context_->engine_.matched_op_(step);
    }

    // The address of the slot of an output or an input of the op that the
    // token names (ReplayEngine::resolve_slot_address of a token), for a body
    // that holds the proof of the match of its advance.  No refusal: a
    // position past the slots of its side ends the process.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_HOT ::fixy::Option<::fixy::RunAddress>
    resolve_slot_address(MatchedOp const& op, SlotPosition<Side> position) const& {
        return context_->engine_.resolve_slot_address(op, position, context_->pool_);
    }

    // The address of an external slot and the device of its owner
    // (PoolAllocator::register_external).  The door reads the flag of the
    // slot in the plan of the active region, so it writes no pooled slot, and
    // the window of each pooled slot stays the window of the plan.  A slot id
    // outside the plan gives OutsidePlan, a slot that the plan does not mark
    // external gives PooledSlot, and the pool then keeps the slot as it was.
    // The replay of an op binds its external slots through
    // bind_external_reads, which reads no plan.  Complexity: O(1).
    [[nodiscard, gnu::cold]] ::fixy::Result<::fixy::Unit, ExternalRefusal> register_external(SlotId sid,
                                                                                             TensorData data) & {
        using Registered = ::fixy::Result<::fixy::Unit, ExternalRefusal>;
        CrucibleContext& context = *context_;
        const ::fixy::View<const TensorSlot> plan_slots = plan_->slots.view();
        if (plan_slots.get(sid.raw()).is_none()) return ::fixy::err(ExternalRefusal::OutsidePlan);
        return CrucibleContext::external_slot_(plan_slots, sid)
            .match(
                [&context, data](CrucibleContext::ExternalSlotId external) noexcept -> Registered {
                    context.register_external_(external, data);
                    return ::fixy::Unit{};
                },
                []() noexcept -> Registered { return ::fixy::err(ExternalRefusal::PooledSlot); });
    }

    // Lists each read of an external slot by an op of the active region, in
    // the order of the ops and of the inputs, for bind_external_reads: each
    // input of an op that has an external slot of the plan and no producer
    // op.  An input with no producer can also read an internal slot, such as
    // the new result that a nested copy_ writes in place before its parent
    // returns it, and the pool owns the bytes of that slot.  The replay
    // resumes at op resume_op, so the cursor starts at the first read of that
    // op or of a later op.  The ids come from the plan of the active region,
    // and each activation, each switch and each deactivation drops the list,
    // so a listed id is always an external slot of the active plan.  Two
    // passes, one to count and one to fill, so the list takes one allocation.
    // Complexity: O(the inputs of the region).
    [[gnu::cold]] void list_external_reads(OpIndex resume_op) & {
        using ExternalRead = CrucibleContext::ExternalRead;
        CrucibleContext& context = *context_;
        const RegionNode& region = context.active_region_node_();
        const ::fixy::View<const TensorSlot> plan_slots = plan_->slots.view();
        const auto each_read = [&region, plan_slots](auto&& on_read) {
            for (uint32_t i = 0; i < region.num_ops(); i++) {
                const TraceEntry& te = region.op_at(i);
                const ::fixy::View<const OpIndex> producers = te.input_trace_indices();
                const ::fixy::View<const SlotId> slots = te.input_slot_ids();
                for (uint16_t input = 0; input < te.num_inputs(); input++) {
                    const SlotId slot = *slots.get(input).expect("the input arrays of an entry hold one count");
                    const bool has_producer =
                        producers.get(input).expect("the input arrays of an entry hold one count")->is_valid();
                    for (const CrucibleContext::ExternalSlotId external :
                         CrucibleContext::external_slot_(plan_slots, slot)) {
                        if (!has_producer) on_read(ExternalRead{OpIndex{i}, external, InputPosition{input}});
                    }
                }
            }
        };
        uint32_t count = 0;
        each_read([&count](const ExternalRead&) noexcept { ++count; });
        uint32_t filled = 0;
        context.next_external_read_ = count;
        // The lease writes each read once, in order, so a read needs no
        // default value.  The second pass gives the reads that the first
        // pass counted.  The writer captures only the parts that it reads and
        // writes, so it reaches no other member of the context.
        uint32_t& next_read = context.next_external_read_;
        context.external_reads_ = ::fixy::mint_heap_array_written<ExternalRead>(
            context.allocation_, ::fixy::HeapCount<ExternalRead>::of_width(count),
            [&each_read, &next_read, &filled, count, resume_op](::fixy::WriteLease<ExternalRead>& lease) noexcept {
                each_read([&](const ExternalRead& read) noexcept {
                    lease.put(read);
                    if (next_read == count && read.op.raw() >= resume_op.raw()) next_read = filled;
                    ++filled;
                });
            });
    }

    // Takes the cursor of bind_external_reads back to the first read, for the
    // first op of an iteration.
    CRUCIBLE_INLINE void rewind_external_reads() & noexcept { context_->next_external_read_ = 0; }

    // Binds each external slot that the op at matched reads to the storage of
    // that input of the live op.  The replay of each op calls the door once,
    // in the order of the ops.  An op that reads no external costs two
    // compares, and an op that reads one costs one call for all its reads.
    // The list holds only external slots of the active plan
    // (list_external_reads), so the door reads no plan, and it writes no
    // pooled slot.  Complexity: O(the reads of the op).
    CRUCIBLE_INLINE void bind_external_reads(OpIndex matched, const ValidatedOp& live) & {
        CrucibleContext& context = *context_;
        const bool has_read =
            context.external_reads_.view()
                .get(context.next_external_read_)
                .is_some_and([matched](auto const& next) noexcept { return next->op.raw() <= matched.raw(); });
        if (has_read) context.bind_reads_up_to_(matched, live);
    }

    // The bytes of an input of the matched op as a read-only View of T, for a
    // kernel that reads them (PoolAllocator::slot_view).  No View for an
    // input with no slot, an external slot with no registered View, bytes of
    // the wrong size or alignment for T, and an input slot that is also an
    // output slot of the op: an op that writes in place reads that slot
    // through its ViewMut of with_output_views alone.  The refusals of the
    // position are the refusals of the engine (ReplayEngine::resolve_slot_address).
    // Complexity: O(outputs of the op).
    template <class T>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && ::fixy::BitValid<T>
    [[nodiscard]] InputView<T> input_view(InputPosition position) const& {
        CrucibleContext const& context = *context_;
        CRUCIBLE_TRY(op, context.engine_.last_matched_op().ok_or(AddressRefusal::NoMatchedOp));
        CRUCIBLE_TRY(sid, ReplayEngine::slot_at_(op.entry().input_slot_ids(), position.raw()));
        return context.input_slot_view_<T>(op.entry(), sid);
    }

    // The same View of an input of the op that the token names, for a caller
    // in the replay that holds the proof of the match.  A position past the
    // inputs of the op is a defect of the caller, so the precondition ends
    // the process for it, as for ReplayEngine::resolve_slot_address of a
    // token.  Complexity:
    // O(outputs of the op).
    template <class T>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && ::fixy::BitValid<T>
    [[nodiscard]] ::fixy::Option<::fixy::View<T const>> input_view(MatchedOp const& op, InputPosition position) const& {
        const ::fixy::View<const SlotId> inputs = op.entry().input_slot_ids();
        CRUCIBLE_PRE(position.raw() < inputs.size());
        const SlotId sid = inputs.window<1>(position.raw())
                               .expect("the precondition bounds the input position")
                               .at(::fixy::index<0>());
        return context_->input_slot_view_<T>(op.entry(), sid);
    }

    // body gets a reference to a FixedList of one ViewMut<T> for each output
    // of the matched op, in the order of the outputs, and the door gives the
    // result of body, or Unit for a body that gives void.  The views come
    // from the frame door with_mut_windows of the bytes of the pool
    // (foundation/AlignedBytes.h), so each lives for the call of body alone.
    // The block of the pool moves into the frame and comes back after body, so
    // body reads the inputs through input_view, whose Views stay valid, and
    // the pool lends no block to a second call: with_output_views in body
    // gives OutsidePool for an output that holds an element.  The pool is lent
    // for the time of body, so a deactivation, an activation or a switch of
    // region through a second name of the context ends the process
    // (PoolAllocator, the lent pool).
    // The window of each output comes from the plan of the active region.
    // An external output gives ExternalOutput, an output with no slot
    // NoSlot, more outputs than max_block_windows TooManyOutputs, and a
    // window that the frame door refuses the refusal of the same name: the
    // windows of the outputs of one op must not overlap.  Complexity:
    // O(outputs) for the windows, O(outputs^2) for the check of overlap, and
    // the cost of body.
    template <class T, class Body>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && ::fixy::BitValid<T>
    [[nodiscard]] auto with_output_views(Body&& body) & {
        CrucibleContext& context = *context_;
        auto lend_windows = [&context, &body](CrucibleContext::OutputWindows windows) noexcept {
            PoolAllocator& pool = context.pool_;
            [[maybe_unused]] auto const lend = pool.lends_.lend();
            // The pair of the pool gives its block for the time of the call and
            // keeps the columns.  The block of either alignment moves into the
            // frame door, and the arm gives it back after body.  A pool with no
            // block lends its windows as a block of no byte, through the door of
            // an Option of a block.
            auto written = pool.slots_.with_owner_out([&windows, &body](PoolBlock held) noexcept {
                auto const lend_block = [&windows, &body](auto block) noexcept {
                    auto [answer, given] =
                        ::foundation::with_mut_windows<T>(std::move(block), windows, static_cast<Body&&>(body));
                    return ::fixy::Record{std::move(answer), PoolBlock{std::move(given)}};
                };
                auto const lend_no_block = [&windows, &body]() noexcept {
                    using NoBlock = ::fixy::Option<::foundation::AlignedBytes<PoolAllocator::ALIGNMENT>>;
                    auto [answer, given] =
                        ::foundation::with_mut_windows<T>(NoBlock{::fixy::none}, windows, static_cast<Body&&>(body));
                    return ::fixy::Record{std::move(answer), PoolBlock{}};
                };
                CRUCIBLE_LET_ELSE(bytes, held.take_bytes(), lend_no_block());
                return std::move(bytes).match(lend_block, lend_block);
            });
            return std::move(written).map_err([](::foundation::WindowRefusal refusal) noexcept {
                return CrucibleContext::output_refusal_of_(refusal);
            });
        };
        return context.output_windows_(*plan_).and_then(lend_windows);
    }

    // body gets the View of the column of addresses of the pool, for the time of
    // the call (PoolAllocator::with_addresses).  Complexity: the cost of body.
    template <class Body>
        requires PoolColumnBody<Body>
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] auto with_addresses(Body&& body) const& noexcept {
        ::foundation::core::admit_arm(*this, body);
        PoolAllocator const& pool = context_->pool_;
        auto pv = pool.initialized_view_();
        return pool.with_addresses(pv, static_cast<Body&&>(body));
    }

    // Scope of external slots
    //   with_external_blocks registers the bytes of some external slots for the
    //   time of body, gives body this scope, and drops them before the door
    //   returns.  The blocks move into the frame of the door, so no name that
    //   body reaches ends a block or changes a window of the scope, and they come
    //   back in a Record after the answer.  A block keeps its bytes where they
    //   are in a move.  So each read of a registered slot in body reads a block
    //   that lives.  The gate of each door is the gate of with_compiled.
    //
    //   The plan of the active region gives the count of bytes of a slot, so the
    //   door checks each window against the slot of the plan one time, here.  The
    //   slot must be external and not registered, the block must hold the nbytes
    //   of the slot from the offset, and the first byte must be aligned for an
    //   element of the slot.  A window comes from data outside the code, such as
    //   a checkpoint, so a refusal gives its ViewRefusal: the door drops the
    //   earlier entries, and body does not run.  A slot id outside the plan
    //   gives OutsidePlan.
    //
    //   At the end each slot of the list goes back to its state after the
    //   activation: no address, the host and no bytes, also when body registered
    //   an address for it.  A scope in body can register other slots, such as a
    //   batch beside the parameters of an outer scope.  The pool is lent for the
    //   time of body, so a deactivation, an activation or a switch of region in
    //   it ends the process (PoolAllocator, the lent pool).  A body reaches no
    //   context, and no object of static storage reaches one (the key of a
    //   context), so only a name that no type shows reaches such a change.  A
    //   body that meets a divergence gives it back as its result.
    //
    //   with_foreign_views is the same scope for bytes whose owner is outside the
    //   program.  The frame of the door cannot hold that owner, so the caller
    //   names the licence foreign_block_stays, with which it states that the
    //   bytes live until the door returns.
    // Complexity: O(entries of the list), and the cost of body.
    template <class Body>
        requires ExternalScopeBody<Body, CrucibleContext::key_brand> && ::foundation::core::ReachesNoErasedObject<Body>
    [[nodiscard]] ::fixy::Record<ExternalAnswer<Body>, ExternalBlocks> with_external_blocks(ExternalBlocks&& given,
                                                                                            Body&& body) & noexcept {
        CrucibleContext& context = *context_;
        ExternalBlocks held{std::move(given)};
        [[maybe_unused]] auto const lend = context.pool_.lends_.lend();
        ExternalAnswer<Body> answer =
            context.answer_scope_(context.register_windows_(*plan_, held), ::fixy::as_const(held.windows).view(), *this,
                                  static_cast<Body&&>(body));
        return {std::move(answer), std::move(held)};
    }
    template <class Licence, class Body>
        requires ForeignViewLicence<Licence> && ExternalScopeBody<Body, CrucibleContext::key_brand>
              && ::foundation::core::ReachesNoErasedObject<Body>
    [[nodiscard]] ::fixy::Record<ExternalAnswer<Body>, ::fixy::HeapArray<ForeignView>>
    with_foreign_views(::fixy::HeapArray<ForeignView>&& given, Body&& body) & noexcept {
        CrucibleContext& context = *context_;
        ::fixy::HeapArray<ForeignView> held{std::move(given)};
        [[maybe_unused]] auto const lend = context.pool_.lends_.lend();
        ExternalAnswer<Body> answer = context.answer_scope_(context.register_foreign_(*plan_, held.view()), held.view(),
                                                            *this, static_cast<Body&&>(body));
        return {std::move(answer), std::move(held)};
    }

    // A body that reaches an erased object, a list that stays with the caller
    // and a foreign list with no licence bind to these overloads, so the
    // refusal gives its reason.
    template <class Body>
        requires ExternalScopeBody<Body, CrucibleContext::key_brand>
                  && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_external_blocks(ExternalBlocks&& given, Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Licence, class Body>
        requires ForeignViewLicence<Licence> && ExternalScopeBody<Body, CrucibleContext::key_brand>
                  && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_foreign_views(::fixy::HeapArray<ForeignView>&& given,
                            Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
    void with_external_blocks(ExternalBlocks& given, Body&& body) & = delete(
        "with_external_blocks takes the blocks into its frame and gives them back: pass std::move(blocks), and keep "
        "the blocks that the call returns");
    template <class Licence, class Body>
    void with_foreign_views(::fixy::HeapArray<ForeignView>& given, Body&& body) & = delete(
        "with_foreign_views takes the list of the Views into its frame and gives it back: pass std::move(views), and "
        "keep the list that the call returns");
    template <class Body>
    void with_foreign_views(::fixy::HeapArray<ForeignView>&& given, Body&& body) & = delete(
        "no check proves that a block outside the program lives: name the licence foreign_block_stays, or give bytes "
        "that the program owns to with_external_blocks");

    // The context of the scope, for a read of its state, such as its pool or
    // its counts.
    [[nodiscard]] CrucibleContext const& context() const& noexcept { return *context_; }

private:
    friend struct CrucibleContext;

    // The step of an advance, after the count that its status names.  The
    // body is a switch and not a chain of tests, so a status that a later
    // change adds needs a meaning here, and it does not count as a divergence
    // by default.  The step comes in by value, so the advance inlines into
    // its caller with the step in registers.
    [[gnu::always_inline]] ReplayStep counted_(ReplayStep step) & noexcept {
        CrucibleContext& context = *context_;
        switch (step.status()) {
            case ReplayStatus::MATCH:
                return step;
            case ReplayStatus::COMPLETE:
                // The advance that completes the region took the cursor back
                // to the first op and kept the current operation, so the
                // output and input pointers stay valid until the next advance.
                context.compiled_iterations_.bump();
                return step;
            case ReplayStatus::DIVERGED:
                context.diverged_count_.bump();
                return step;
            default:
                ::fixy::unreachable();
        }
    }

    CompiledScope(CrucibleContext& context, CrucibleContext::CompiledView const& view,
                  DagRef<MemoryPlan const> plan) noexcept
        : context_{::fixy::erase_brand(::fixy::to(context))}, view_{view}, plan_{plan} {}

    ::fixy::Ref<CrucibleContext> context_;
    // The proof that the context replays a region.  The scope ends before the
    // mode can change, so the proof is never stale.
    [[maybe_unused]] CrucibleContext::CompiledView view_;
    // The plan of the region that the context replays.  The scope ends before
    // the plan of the context can change, so each door of the scope reads the
    // plan with no test.
    DagRef<MemoryPlan const> plan_;
};

template <class Body>
    requires CompiledBody<Body, CrucibleContext::key_brand> && ::foundation::core::ReachesNoErasedObject<Body>
CRUCIBLE_INLINE CompiledAnswer<Body> CrucibleContext::with_compiled(Body&& body) & noexcept {
    using Answer = CompiledAnswer<Body>;
    CRUCIBLE_LET_ELSE(plan, ::fixy::Option<DagRef<MemoryPlan const>>{plan_}, Answer{::fixy::none});
    CompiledScope scope{*this, ::fixy::erase_brand(::fixy::mint_view<ctx_mode::Compiled>(*this)), plan};
    if constexpr (std::is_void_v<std::invoke_result_t<Body&&, CompiledScope&>>) {
        static_cast<Body&&>(body)(scope);
        return Answer::some(::fixy::Unit{});
    } else {
        return Answer::some(static_cast<Body&&>(body)(scope));
    }
}

}  // namespace crucible
