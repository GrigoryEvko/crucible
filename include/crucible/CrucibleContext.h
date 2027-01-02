#pragma once

#include <crucible/ExternalStorages.h>
#include <crucible/HeldRegions.h>
#include <crucible/PoolAllocator.h>
#include <crucible/RegionCache.h>
#include <crucible/ReplayEngine.h>
#include <crucible/ResultStorages.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <fixy/Mutation.h>
#include <fixy/Refined.h>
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

// What a replay is for.  The constructor of a context states it for the life of the context.
enum class ReplayUse : uint8_t {
    // The front end runs each op, and the replay follows it.  The replay compares the storages
    // of the external slots (crucible/ExternalStorages.h).
    follow,
    // Kernels compute from the plan of the region.  The replay also compares the storages of
    // the results (crucible/ResultStorages.h).  Only such a context lends the scope whose
    // proof opens the bytes of the slots (the scope of the kernels).
    compute,
};

// What the Vigil did with one op: it recorded the op, or it replayed the op of
// a region.  The fields are private, and the doors below read them.  The
// position of the op exists only on the compiled arm, which compiled() gives
// as a MatchedStep, so no read of the recording arm gives a position.  The
// result is eight bytes, so it comes back in one register.
class DispatchResult final {
public:
    [[nodiscard, gnu::pure]] constexpr bool is_record() const noexcept { return !is_compiled(); }
    [[nodiscard, gnu::pure]] constexpr bool is_compiled() const noexcept { return word_.get<CompiledField>() != 0; }

    // The status of the guard of the op.  A recorded op is MATCH, or DIVERGED
    // when its op left the region that the Vigil replayed.  A compiled op is
    // MATCH, or COMPLETE for the last op of the region.
    [[nodiscard, gnu::pure]] constexpr ReplayStatus status() const noexcept {
        if (is_compiled()) return step_().status();
        return word_.get<DivergedField>() != 0 ? ReplayStatus::DIVERGED : ReplayStatus::MATCH;
    }

    // True when the next op starts an iteration of a region: this op
    // completed the region, or its dispatch activated a region.  The front
    // end then reads its eager numerics again and gives them to the Vigil
    // (Vigil::observe_eager_numerics), once for each iteration.
    [[nodiscard, gnu::pure]] constexpr bool enters_region() const noexcept {
        return word_.get<EntersRegionField>() != 0;
    }

    // The step of the replayed op, or no value for a recorded op.
    [[nodiscard, gnu::pure]] constexpr ::fixy::Option<MatchedStep> compiled() const noexcept {
        if (is_record()) return ::fixy::none;
        return ::fixy::Option<MatchedStep>::some(step_());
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
        if (is_record()) return static_cast<OnRecorded&&>(on_recorded)();
        return static_cast<OnCompiled&&>(on_compiled)(step_());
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
    // Whether the op after a recorded op starts an iteration of a region.
    enum class EntersRegion : uint8_t {
        no,
        yes,
    };

    // The fields of the word.  The first three state a fact, and each is zero
    // when the fact does not hold: the replay matched the op, the next op starts
    // an iteration of a region, and the op left its region.  The status of a
    // step goes into its field as its raw value, because MATCH is zero.  A flag
    // from a comparison would cost a kernel a second, reversed comparison: the
    // build hardens each comparison whose result becomes a value.
    //
    // On the compiled arm, the position is the place of the matched op in the
    // region that the Vigil replays, and after a COMPLETE it is the last op of
    // the region.  A recorded op has the position of no op.
    struct CompiledField final {};
    struct EntersRegionField final {};
    struct DivergedField final {};
    struct PositionField final {};

    // The result is one word.  The compiler keeps the fields of a class as
    // values of their own, and where the paths of a dispatch meet, it packs
    // them again.  With one word, each path gives a finished value.
    using Word =
        ::fixy::PackedWord<uint64_t, ::fixy::BitField<CompiledField, 8>, ::fixy::BitField<EntersRegionField, 8>,
                           ::fixy::BitField<DivergedField, 16>, ::fixy::BitField<PositionField, 32>>;

    // A recorded op: MATCH, or DIVERGED for an op that left its region.
    constexpr DispatchResult(ReplayStatus status, EntersRegion enters) noexcept
        : word_{Word{}
                    .with_fitting<EntersRegionField>(std::to_underlying(enters))
                    .with_fitting<DivergedField>(std::to_underlying(status))
                    .with_fitting<PositionField>(OpIndex{}.raw())} {}

    // A replayed op: its position, and its status, MATCH or COMPLETE.
    constexpr explicit DispatchResult(MatchedStep step) noexcept
        : word_{Word{}
                    .with_fitting<CompiledField>(uint8_t{1})
                    .with_fitting<EntersRegionField>(std::to_underlying(step.status()))
                    .with_fitting<PositionField>(step.op_index().value().raw())} {}

    // The step of a replayed op.
    [[nodiscard]] constexpr MatchedStep step_() const noexcept {
        return MatchedStep{enters_region() ? ReplayStatus::COMPLETE : ReplayStatus::MATCH,
                           OpIndex{word_.get<PositionField>()}};
    }

    Word word_;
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
    ::fixy::HeapArray<::fixy::Option<ExternalBlock>, ::fixy::HandedOn> blocks{};
    ::fixy::HeapArray<ExternalWindow, ::fixy::HandedOn> windows{};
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
// and after lost_slot the context is as it was before the call.  After
// storage_refused the context records, as after deactivate
// (CrucibleContext::refuse_storage_).
enum class ActivationRefusal : std::uint8_t {
    no_plan,  // the region has no memory plan, so it cannot replay
    storage_refused,  // the host gave no storage for the table of the slots, or for the block of a switch
    lost_slot,  // the region of a switch reads a slot whose bytes the old pool no longer holds
};

struct CrucibleContext;
class CompiledScope;
class KernelScope;

// The body of with_compiled (the compiled scope), for the brand of the key of a
// context: it takes the scope with no throw, its result borrows only from calls
// (BorrowsOnlyFromCalls of foundation/core/Choice.h), it reaches no key of the
// brand, and it passes the gates of a frame body (FrameGates of
// foundation/core/DoorGates.h): no linear value, and no borrow outside.  The
// context holds its key as a member (the key of a context), so a body that reaches
// no key of the brand reaches no context.  So no body changes the mode of a
// context, opens a second scope, or keeps the scope past its call.
template <class Body, class Brand>
concept CompiledBody = std::is_nothrow_invocable_v<Body&&, CompiledScope&>
                    && (std::is_void_v<std::invoke_result_t<Body&&, CompiledScope&>>
                        || ::foundation::core::BorrowsOnlyFromCalls<std::invoke_result_t<Body&&, CompiledScope&>>)
                    && ::foundation::core::ReachesNoLoanKey<Body, Brand> && ::foundation::core::FrameGates<Body>;

// The result of a body of the scope: the result of body, or Unit for a body that
// gives void.
template <class Body>
using CompiledResult = ::foundation::core::body_value_t<std::invoke_result_t<Body&&, CompiledScope&>>;

// The answer of with_compiled: no value while the context records, or the result
// of body.
template <class Body>
using CompiledAnswer = ::fixy::Option<CompiledResult<Body>>;

// The body of with_kernels (the scope of the kernels), with the rules of CompiledBody.
template <class Body, class Brand>
concept KernelBody = std::is_nothrow_invocable_v<Body&&, KernelScope&>
                  && (std::is_void_v<std::invoke_result_t<Body&&, KernelScope&>>
                      || ::foundation::core::BorrowsOnlyFromCalls<std::invoke_result_t<Body&&, KernelScope&>>)
                  && ::foundation::core::ReachesNoLoanKey<Body, Brand> && ::foundation::core::FrameGates<Body>;

// The answer of with_kernels: no value while the context records and for a context that only
// follows, or the result of body.
template <class Body>
using KernelAnswer = ::fixy::Option<::foundation::core::body_value_t<std::invoke_result_t<Body&&, KernelScope&>>>;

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
    // region that the context activates allocates through the capability, and so
    // does the block of a pool that the context backs.  The context keeps a Ref
    // of the table for its life, and the guard of each
    // activation holds a lease of that table, so the table outlives the
    // context: a class that holds the two declares the table first.  The mark
    // gives the context the loan of the table, so a use of the context after
    // the end of the table in the same body does not compile.  A temporary
    // table binds to the deleted twin.
    explicit CrucibleContext(::foundation::effects::Alloc allocation, HeldRegions& held CRUCIBLE_LIFETIMEBOUND,
                             ReplayUse use = ReplayUse::follow) noexcept
        : table_{::fixy::erase_brand(::fixy::to(held))}, use_{use}, allocation_{allocation} {
        place_read_cursor_(0, OpIndex::none(), OpIndex::none());
    }
    CrucibleContext(::foundation::effects::Alloc allocation, HeldRegions&& held, ReplayUse use = ReplayUse::follow) =
        delete("a context keeps a Ref of its table of leases, and a temporary table ends at the end of the statement: "
               "give a table that outlives the context");

    // What the replay of this context is for.
    [[nodiscard]] ReplayUse use() const noexcept { return use_; }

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
    // The pool is planned after the call (crucible/PoolAllocator.h): it holds
    // the table of the slots and no block, so an activation asks the host for no
    // byte of the plan.  back_pool takes the block.
    //
    // A plan comes from a file or from a caller, and it can have more slots
    // than the host has room for.  Then the call gives storage_refused, and the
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
            return ::fixy::err(refuse_storage_());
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

    // Takes the block of the pool of the active region, and gives the proof that
    // each pooled slot has its address (the two states of
    // crucible/PoolAllocator.h).  Only a caller that reads or writes the slots
    // asks for it: a replay whose ops take their own memory needs no block.  A
    // backed pool gives the proof with one compare.  A context that records gives
    // NotReplaying.  When the host refuses the block, the call gives NoStorage,
    // the pool stays planned and the replay goes on, because no op of the replay
    // needs the block.  A later call asks the host again.
    //
    // The door takes a mutable name of the context, so no body of the compiled
    // scope calls it.  Such a body gets the proof from CompiledScope::backed_view.
    // Complexity: O(1), or linear in the slots and the fill of the block.
    [[nodiscard]] CRUCIBLE_INLINE ::fixy::Result<PoolAllocator::BackedView, AddressRefusal> back_pool() & noexcept {
        if (pool_.is_backed()) [[likely]]
            return pool_.backed_view_();
        return take_block_();
    }
    ::fixy::Result<PoolAllocator::BackedView, AddressRefusal> back_pool() && =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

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

    // Lends the scope of the kernels to body while the context replays a region, and gives the
    // result of body.  A context that only follows gives no value, and body does not run
    // (ReplayUse).  The other overloads give the reasons of with_compiled.  Complexity: two
    // tests, and the cost of body.
    template <class Body>
        requires KernelBody<Body, key_brand> && ::foundation::core::ReachesNoErasedObject<Body>
    [[nodiscard]] KernelAnswer<Body> with_kernels(Body&& body) & noexcept;
    template <class Body>
        requires KernelBody<Body, key_brand> && (!::foundation::core::ReachesNoErasedObject<Body>)
    void with_kernels(Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class Body>
        requires(!::foundation::core::ReachesNoLoanKey<Body, key_brand>)
    void with_kernels(Body&& body) & =
        delete("a body of with_kernels reaches a context, so it could change the mode of the context or open a second "
               "scope: capture no context and no object that holds one, and read the context through the scope");
    template <class Body>
    void with_kernels(Body&& body) && =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

    // The address of the slot of an output or an input of the matched op
    // (CompiledScope::resolve_slot_address), for a front end at the foreign
    // ABI, such as the vessel.  The address stays valid until the next
    // dispatch or the next change of the mode of the context.  A body of
    // with_compiled gives no address back, so an address leaves the replay only
    // through this door.  The position and the time of the call come from the
    // front end, so the door gives a refusal: NotReplaying while the context
    // records, and the refusals of the engine
    // (ReplayEngine::resolve_slot_address).
    //
    // The first call after an activation backs the pool (back_pool), so an
    // address of a front end that asks for none costs no memory.  A call before
    // the first match gives NoMatchedOp and takes no block.  A host with no room
    // for the block gives NoStorage.  Complexity: O(1), and the cost of back_pool
    // for the first call.
    // A const name of the context reads no address: only a mutable name, which the Vigil holds, reads one.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_INLINE SlotAddress read_slot_address(SlotPosition<Side> position) & {
        if (plan_.is_none()) [[unlikely]]
            return ::fixy::err(AddressRefusal::NotReplaying);
        if (!pool_.is_backed()) [[unlikely]]
            return read_first_address_(position);
        return resolve_slot_address_(position, pool_.backed_view_());
    }
    template <SlotSide Side>
    SlotAddress read_slot_address(SlotPosition<Side> position) && =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

    // The storage that an external slot of the active plan holds: the
    // storage that the last live op that read the slot bound to it
    // (bind_external_reads).  Between two iterations, and in a pause, the read
    // gives the storages of the last iteration.  No value while the context
    // records, for an id outside the plan or of a pooled slot, for a slot that no
    // op of the current iteration read yet, and for a slot whose last reader had
    // no storage.  So the address is one of a tensor that an op of the iteration
    // read, or one that the owner registered (CompiledScope::register_external).
    // The program can give the storage back after that op, so a caller reads the
    // address before the program goes on.  A mutable name only, as for
    // read_slot_address.  Complexity: O(1) between two iterations, else O(the reads
    // of the region).
    [[nodiscard, gnu::cold]] ::fixy::Option<TensorData> read_external_data(SlotId sid) & {
        const ::fixy::Option<DagRef<MemoryPlan const>> held = is_paused_ ? active_region_node_().plan.option() : plan_;
        for (const DagRef<MemoryPlan const>& plan : held) {
            if (external_slot_(plan->slots.view(), sid).is_none() || !is_row_of_iteration_(sid)) return ::fixy::none;
            return pool_.find_data_(sid);
        }
        return ::fixy::none;
    }
    ::fixy::Option<TensorData> read_external_data(SlotId) && =
        delete("a temporary context releases its pool at the end of the statement. Use a context that has a name");

    // Moves the replay to the region of the entry of the cache in slot at
    // div_pos.  Safe to call part-way through an iteration.  The guard takes
    // a second lease of the new region after the copy read the old one,
    // and it ends the lease of the old region only then.  A region with no
    // memory plan cannot replay, so the context stays as it is and the call
    // gives no_plan.
    //
    // The new region reads some slots that the ops before div_pos wrote: each
    // slot of its plan that was born before div_pos and dies there or later.
    // Only these slots are alive across the switch, and only their bytes go
    // from the old pool to the new one.  When no slot is alive, the old pool
    // ends before the new one takes storage.
    //
    // All of that holds for a backed pool, and the pool of the new region is
    // backed after the switch too.  A planned pool holds no byte, so no slot has a
    // content that the switch could lose: a slot gets its content only through its
    // address, and the first door that gives an address backs the pool.  So the
    // switch of a planned pool searches no live slot, copies nothing, never gives
    // lost_slot, and leaves the new pool planned.
    //
    // The old pool can have lost the bytes of a slot that the new region still
    // reads.  A slot that the old region read for the last time early can have
    // given its bytes to a later slot of the old plan.  And two ops can write
    // one slot of the old plan and two slots of the new one, such as an op with
    // an output that its caller gives.  The bytes of the first output are then
    // gone.  In each case the call gives lost_slot, and the context stays as it
    // is.
    //
    // The plan of the new region can name a pool that the host cannot give.
    // Then the call gives storage_refused, and the context records with no
    // plan, no region and no lease of its guard, as after deactivate
    // (refuse_storage_).  The context does not go back to the old region: at
    // each of the two sites of the body the replay of the old region stopped
    // before the new pool asked for storage.
    //
    // The switch is cold, so its body is in src/CrucibleContext.cpp.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ActivationRefusal>
    switch_region(RegionCache const& cache, RegionCache::Slot slot, uint32_t div_pos) noexcept
        CRUCIBLE_NO_THREAD_SAFETY;

    // The context replays a region exactly when it holds the plan of that
    // region, so the mode is the presence of the plan.
    [[nodiscard]] ContextMode mode() const { return plan_.is_some() ? ContextMode::COMPILED : ContextMode::RECORD; }
    [[nodiscard]] bool is_compiled() const { return plan_.is_some(); }
    [[nodiscard]] bool is_recording() const { return plan_.is_none(); }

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

    // The address of a slot of the matched op in the backed pool of this context
    // (ReplayEngine::resolve_slot_address), for the scope and for the door of
    // an address.  The engine checks that it is live.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_INLINE SlotAddress resolve_slot_address_(SlotPosition<Side> position,
                                                                    PoolAllocator::BackedView const& backed) const {
        auto av = engine_.active_view_();
        return engine_.resolve_slot_address(position, backed, av);
    }

    // The part of read_slot_address for a pool with no block.  The matched op
    // comes first, so a call before the first match takes no block.
    template <SlotSide Side>
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE SlotAddress read_first_address_(SlotPosition<Side> position) noexcept {
        if (engine_.last_matched_op().is_none()) return ::fixy::err(AddressRefusal::NoMatchedOp);
        CRUCIBLE_TRY(backed, take_block_());
        return resolve_slot_address_(position, backed);
    }

    // The part of back_pool for a pool with no block.  The path is cold and out
    // of line, so an address door holds one call of it.
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE ::fixy::Result<PoolAllocator::BackedView, AddressRefusal>
    take_block_() noexcept {
        CRUCIBLE_LET_ELSE(plan, ::fixy::Option<DagRef<MemoryPlan const>>{plan_},
                          ::fixy::err(AddressRefusal::NotReplaying));
        return pool_.back(allocation_, *plan).map_err([](::fixy::AllocError) noexcept {
            return AddressRefusal::NoStorage;
        });
    }

    // The View of the slot sid of an input of op, or no View for a slot that
    // op also writes, and the cases of PoolAllocator::slot_view.
    template <class T>
    [[nodiscard]] ::fixy::Option<::fixy::View<T const>>
    input_slot_view_(TraceEntry const& op, SlotId sid, PoolAllocator::BackedView const& backed) const {
        const bool is_written =
            op.output_slot_ids().walk().any_of([sid](SlotId const& output) noexcept { return output == sid; });
        if (is_written) return ::fixy::Option<::fixy::View<T const>>{::fixy::none};
        return pool_.slot_view<T>(sid, backed);
    }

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
        // True for the first read of the slot in the list, which binds it.
        bool is_first = false;
        [[maybe_unused]] uint8_t pad = 0;
    };

    // Writes the storage of an external slot into its row of the pool.  No read of the
    // replay gave it, so the next read of the slot takes its own.
    void register_external_(ExternalSlotId external, TensorData data) noexcept {
        pool_.register_external_data_(external.slot(), data);
        external_storages_.forget(external.slot());
    }

    // True when the row of the external slot sid holds no storage of an earlier
    // iteration: the cursor passed a read of the slot in this iteration, or it stands
    // at the end of the list, where each read passed.  It stands there between two
    // iterations, so a caller after a whole iteration pays no search.  A region that
    // starts in the middle passes the reads of its first ops with no bind.  Its table
    // is new, so their rows hold no storage.
    // Complexity: O(1) at the end of the list, else O(the reads of the region).
    [[nodiscard]] bool is_row_of_iteration_(SlotId sid) const noexcept {
        const ::fixy::View<const ExternalRead> reads = external_reads_.view();
        if (next_external_read_ == reads.size()) return true;
        uint32_t position = 0;
        for (const ExternalRead& read : reads) {
            if (position == next_external_read_) return false;
            if (read.slot.slot() == sid) return true;
            ++position;
        }
        return false;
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
                            external_storages_.forget(sid);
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
        for (const Entry& registered : entries) {
            pool_.drop_external_(registered.slot);
            external_storages_.forget(registered.slot);
        }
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

    // Takes the tensors of the op at matched: each external read, and for a context that
    // computes each tensor that it compares.  False at the first tensor that does not agree
    // with the region.
    //
    // For a context that computes, each tensor of most ops agrees at one compare.  The other
    // tensors, the external reads and a context that follows go on in a function of their own,
    // as the last call, so this one keeps few registers.  The test of the use stands here and
    // not in the caller, because two calls there make the replay of an op with no read slower.
    [[nodiscard, gnu::noinline]] bool take_tensors_up_to_(OpIndex matched, const ValidatedOp& live) {
        if (use_ == ReplayUse::follow) return follow_reads_up_to_(matched, live);
        if (matched.raw() == 0) [[unlikely]] {
            results_.start_iteration();
            next_read_op_ = op_of_read_(external_reads_.view(), 0);
        }
        if (!results_.compare_each(matched, live.metas())) [[unlikely]]
            return finish_tensors_(matched, live);
        if (next_read_op_.raw() > matched.raw()) return true;
        return bind_compared_reads_(matched, live);
    }
    [[nodiscard, gnu::noinline]] bool finish_tensors_(OpIndex matched, const ValidatedOp& live) {
        if (!results_.agrees_from_cursor(matched, live.metas(), live.input_records())) return false;
        return next_read_op_.raw() > matched.raw() || bind_compared_reads_(matched, live);
    }
    // The reads of a context that computes.  The word of the cursor goes to its own member, and
    // the next op is an op to look at again.
    [[nodiscard, gnu::noinline]] bool bind_compared_reads_(OpIndex matched, const ValidatedOp& live) {
        const bool is_agreed = follow_reads_up_to_(matched, live);
        next_read_op_ = next_tensor_op_;
        next_tensor_op_ = OpIndex{0};
        if (!is_agreed) [[unlikely]]
            results_.stop();
        return is_agreed;
    }

    // Binds the listed reads of the op at matched to the live op, and passes
    // the reads of the earlier ops.  The caller found that the word of the cursor names
    // matched or an earlier op, so the cursor has a read, and the process ends if it has none.
    // The cursor stops at the first read of a later op, and at the end of the list.  False at the
    // first read that does not agree with the region, and the cursor stays there.  Each exit
    // writes the op of the read at the cursor to next_tensor_op_.
    [[nodiscard, gnu::noinline]] bool follow_reads_up_to_(OpIndex matched, const ValidatedOp& live) {
        const ::fixy::View<const ExternalRead> reads = external_reads_.view();
        CRUCIBLE_FATAL_INVARIANT(next_external_read_ < reads.size());
        OpIndex next = OpIndex::none();
        for (const ExternalRead& read : reads.window(next_external_read_, reads.size() - next_external_read_)
                                            .expect("the cursor is at a read of the list")) {
            if (read.op.raw() > matched.raw()) {
                next = read.op;
                break;
            }
            if (read.op.raw() == matched.raw() && !bind_external_read_(live, read)) [[unlikely]] {
                next_tensor_op_ = read.op;
                return false;
            }
            ++next_external_read_;
        }
        next_tensor_op_ = next;
        return true;
    }

    // Binds one external slot to the storage of one input of the live op.  A
    // slot holds one storage, so the slot takes the address of the first
    // byte of the storage, and two views at different offsets of one storage
    // bind the slot to one address.  The guard matched the shape hash of the
    // inputs, so the input is in the live op.  The live op comes from the
    // front end, and a collision of the hash can name an input past its
    // inputs, so the window of the input keeps each read in bounds.  It is the
    // one compare of the position against the input count of the live op.
    //
    // A slot keeps its storage from one iteration to the next, so an input with the
    // storage of its slot writes nothing (crucible/ExternalStorages.h).  The row of the
    // pool holds the address and the device of the storage.  The key has the address, and
    // the guard of the op has the device.
    [[nodiscard]] CRUCIBLE_INLINE bool bind_external_read_(const ValidatedOp& live, const ExternalRead& read) {
        return live.input_records()
            .window<1>(read.input.raw())
            .match(
                [this, &read](::fixy::View<const TensorMeta, 1> input) noexcept {
                    const TensorMeta& meta = input.at(::fixy::index<0>());
                    const StorageKey key = storage_key(meta);
                    // Most reads are of a parameter that keeps its storage.
                    if (external_storages_.holds(read.slot.slot(), key)) [[likely]]
                        return true;
                    return take_storage_(read, meta, key);
                },
                [this, &read] noexcept {
                    empty_external_(read.slot);
                    return true;
                });
    }

    // Gives the slot of the read at the cursor the storage of a live input that it
    // does not hold, such as the one of a new batch, or false when the input is one of
    // another program (ExternalStorages::take).
    //
    // The shape hash folds no address and no size of a storage.  So an input
    // whose storage the program resized to zero matches too, and it empties the
    // slot, as an input that the live op does not have.  So the slot keeps no address
    // of an earlier op, whose storage the program can have given back.
    [[nodiscard]] CRUCIBLE_INLINE bool take_storage_(const ExternalRead& read, const TensorMeta& live,
                                                     StorageKey key) noexcept {
        return storage_address(live).match(
            [this, &read, &key](TensorData data) noexcept {
                const ExternalStorages::Taken taken = external_storages_.take(
                    read.slot.slot(), key, {.position = next_external_read_, .is_first = read.is_first});
                if (taken == ExternalStorages::Taken::other_program) [[unlikely]]
                    return false;
                pool_.register_external_data_(read.slot.slot(), data);
                return true;
            },
            [this, &read] noexcept {
                empty_external_(read.slot);
                return true;
            });
    }

    // Empties an external slot: no address, and no storage of a read.
    void empty_external_(ExternalSlotId external) noexcept {
        pool_.drop_external_(external.slot());
        external_storages_.forget(external.slot());
    }

    void drop_external_reads_() noexcept {
        external_reads_ = ::fixy::HeapArray<ExternalRead>{};
        external_storages_.clear();
        place_read_cursor_(0, OpIndex::none(), OpIndex::none());
        results_.clear();
    }

    // The op of the read at a position of the list, or no op past the last one.
    [[nodiscard]] CRUCIBLE_INLINE static OpIndex op_of_read_(::fixy::View<const ExternalRead> reads,
                                                             uint32_t position) noexcept {
        return reads.get(position).match([](auto read) noexcept { return read->op; },
                                         [] noexcept { return OpIndex::none(); });
    }

    // Moves the cursor of the external reads to a position after each change of the list, and
    // sets each word of the cursor.  next is the op of the read there, and first is the op of
    // the first read.  A context that computes looks at each op, so the word that the advance
    // compares is the first op, from the constructor on.  Thus an op of a region with no list
    // finds no end of its entries and ends the process, and it never passes with no compare.
    void place_read_cursor_(uint32_t position, OpIndex next, OpIndex first) noexcept {
        const bool looks_at_each_op = use_ == ReplayUse::compute;
        next_external_read_ = position;
        next_read_op_ = next;
        next_tensor_op_ = looks_at_each_op ? OpIndex{0} : next;
        first_tensor_op_ = looks_at_each_op ? OpIndex{0} : first;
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

    // The end of an activation or a switch whose table or block the host refused
    // (PoolAllocator::init, PoolAllocator::back).  The context goes to the
    // state that deactivate gives, from each state that the callers leave: no
    // plan, no region, no lease of the guard, a clear engine and an empty pool.  So
    // the context records from the next op, and no door of the compiled mode
    // opens on a pool that was not built.  The count of the refusals goes up
    // by one, and the door gives storage_refused.  The path is cold and out
    // of line, so each caller holds one call of it.  It gives the refusal, and
    // each door makes its result of it.  So no door ends with a tail call: the
    // frame of a noexcept door is gone in such a call, and a raise would pass.
    //
    // The context remembers no refused region.  A refusal of the host can end
    // when memory comes back, so a later activation of the same region asks
    // the host again, and that is the right behavior.  The bound is with the
    // caller: a Vigil asks at most one time for each publication of a region,
    // at the end of its alignment, at a load or at a rollback, and at most
    // one time for each divergence, at a switch.  The replay or the record
    // of an op asks for no storage, so no run of ops repeats a request.
    [[nodiscard, gnu::cold]] CRUCIBLE_NOINLINE ActivationRefusal refuse_storage_() {
        deactivate();
        storage_refusals_.bump();
        return ActivationRefusal::storage_refused;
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

    // Copies the bytes of each live slot from the old pool into its slot of the
    // new pool, for switch_region.  The place of the id of a new slot in sources
    // holds the slot of the old plan that has its bytes, or no slot.  A new slot
    // smaller than the old one gets its own size, so the copy never writes past
    // it into a neighbor or past the end of the pool.  Each init checked its
    // slots against its pool, so each window fits.  The body is in
    // src/CrucibleContext.cpp.  Complexity: O(slots) and the copied bytes.
    void copy_live_slots_(::fixy::View<const TensorSlot> old_slots, ::fixy::View<const TensorSlot> new_slots,
                          ::fixy::View<const uint8_t> old_pool, ::fixy::View<const SlotId> sources) noexcept;

    // The engine sits at offset zero, so its own hot cache line is this
    // object's hot cache line, and the plan that each dispatch reads as the
    // mode follows it on that line.  The count of iterations and the list of
    // the external reads with its cursor share the next one with the rows of the
    // external storages, so the replay of an op touches no other line of this
    // object, unless a slot takes another storage.  The three columns of the pool
    // and the address of its first byte stand on the fourth line.  The table and
    // the lease of the guard are read only at a change of the region, and the
    // count of divergences is cold.  The check file of this header pins the size.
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
    ::fixy::HeapArray<ExternalRead, ::fixy::UntilReplaced> external_reads_{};  // 16 bytes, offset 72
    uint32_t next_external_read_ = 0;  // offset 88
    // The one word that the advance of each op compares: the next op with a tensor that the
    // replay binds or compares, or no op.  For a context that follows it is the op of the read
    // at next_external_read_.  For a context that computes it is always the first op, because
    // almost each op has a result, and next_read_op_ then has the op of that read.
    OpIndex next_tensor_op_ = OpIndex::none();  // offset 92
    // The storage of each external slot.  Its rows come first, so they stand on the
    // line of the cursor of the reads, and a read whose slot keeps its storage
    // touches no other line of this object.
    ExternalStorages external_storages_{};  // 48 bytes, offset 96
    // The table of leases of the foreground that the constructor received.
    // The guard holds its lease there, and only the doors of activation, of a
    // switch and of a deactivation read the table.
    ::fixy::Ref<HeldRegions> table_;  // offset 144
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
    //   and the list of the external reads read the region, so it stands off
    //   the line of the columns of the pool.
    ConstRegionLink region_{};  // offset 152
    // The three columns of the pool take bytes 32 to 79 of it, so they take
    // bytes 192 to 239 of this object: a part of one cache line.
    PoolAllocator pool_;  // 88 bytes, offset 160
    HeldRegions::Holder guard_{};  // 16 bytes, offset 248
    // The count of divergences, with the type of the count of iterations.
    ::fixy::WideMonotonic<1> diverged_count_ = ::fixy::mint_wide_monotonic<1>();  // offset 264
    // The count of the activations and switches whose pool the host refused
    // (refuse_storage_), with the type of the count of iterations.  It is
    // cold, as the count of divergences is.
    ::fixy::WideMonotonic<1> storage_refusals_ = ::fixy::mint_wide_monotonic<1>();  // offset 272
    // The storages of the results.  A context that only follows starts no list in it, so it
    // takes no memory there, and no advance of an op reads it.
    ResultStorages results_{};  // 120 bytes, offset 280
    // The op of the read at next_external_read_ for a context that computes, or no op.  A
    // context that follows steps only next_tensor_op_.
    OpIndex next_read_op_ = OpIndex::none();  // offset 400
    // The value of next_tensor_op_ at the first op of an iteration.
    OpIndex first_tensor_op_ = OpIndex::none();  // offset 404
    ReplayUse use_ = ReplayUse::follow;  // offset 408
    // True while the replay of the region of the guard stands between two
    // iterations (pause).  The context then holds no plan, so each reader of
    // the mode sees a context that records.
    bool is_paused_ = false;  // offset 409
    [[maybe_unused]] ::fixy::FixedArray<uint8_t, 6> use_pad_{};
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
//   Each door of an address, of a view and of the outputs takes the proof that
//   the pool is backed.  The caller backs the pool before it opens the scope
//   (CrucibleContext::back_pool), and the body asks for the proof one time
//   (backed_view) and gives it to the doors of each op.  So a kernel pays no test
//   for an op, and a body that never asks for the proof cannot read a slot.
//
//   The bytes of a slot also need the proof that the replay compares the results
//   (ComparedTensors).  A kernel reads the slot that the region names, and the live
//   program can read another result of the same sizes.  Only the scope of the kernels
//   gives the proof, and only a context that computes lends it.
//
//   The gate of with_compiled refuses a body that reaches a context (the key
//   of a context), and the scope gives its context only by a reference to
//   const.  So no body changes the mode of a context while a scope lives, and
//   no body opens a second scope.  The scope does not copy or move, and the
//   result of a body borrows only from calls, so the scope ends with the call of its
//   body.  So no proof of the compiled mode outlives the mode, and no door of
//   the scope tests the mode.  The scope holds its context and the plan that
//   the context replays, and the plan is the proof of the mode.

// The proof that the replay of a context compares each tensor of a live op with its region
// (crucible/ResultStorages.h).  mint_compared_tensors makes it, and only from the scope of the
// kernels.  It does not copy and does not move, so it stays in the body of that scope.
template <class Scope>
concept ComparingScope = std::is_same_v<Scope, KernelScope>;
class [[nodiscard]] ComparedTensors final {
public:
    ComparedTensors(ComparedTensors const&) = delete("the proof stays in the body of the scope that gave it");
    ComparedTensors&
    operator=(ComparedTensors const&) = delete("the proof stays in the body of the scope that gave it");
    ComparedTensors(ComparedTensors&&) = delete("the proof stays in the body of the scope that gave it");
    ComparedTensors& operator=(ComparedTensors&&) = delete("the proof stays in the body of the scope that gave it");
    ~ComparedTensors() = default;

private:
    template <class Scope>
        requires ComparingScope<Scope>
    friend constexpr auto mint_compared_tensors(Scope const& scope) noexcept -> ComparedTensors;

    constexpr ComparedTensors() noexcept = default;
};
template <class Scope>
    requires ComparingScope<Scope>
[[nodiscard]] constexpr auto mint_compared_tensors(Scope const& /*scope*/) noexcept -> ComparedTensors {
    return ComparedTensors{};
}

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

    // The same over a live op, whose external reads the scope binds between the guard
    // and the step of the cursor (bind_external_reads).  A context that computes also
    // compares each tensor of the op there, and an advance with no live op compares
    // nothing: its caller has no other program than the region.  An op that reads a
    // storage that the region does not read there gives a DIVERGED step, and the engine
    // stays at the op.  The first op of an iteration takes the cursor of the reads back,
    // and it runs start, which takes the cursors of the caller back.  So one test of the
    // position serves them all.  Complexity: O(the listed tensors of the op).
    template <class Start>
        requires ::foundation::linear::LentNothrowCall<Start&>
    [[nodiscard, gnu::flatten]] CRUCIBLE_HOT ReplayStep advance_over(SchemaHash schema_hash, ShapeHash shape_hash,
                                                                     const ValidatedOp& live, Start&& start) & {
        return counted_(context_->engine_.advance_if(
            schema_hash, shape_hash, [this, &live, &start] [[gnu::always_inline]] (OpIndex matched) noexcept {
                if (matched.raw() == 0) {
                    rewind_external_reads();
                    start();
                }
                return bind_external_reads(matched, live);
            }));
    }

    // The proof that the pool is backed, for each door below that gives a slot,
    // or no value for a planned pool (CrucibleContext::back_pool).  No body of the
    // scope changes the pool, so the answer stays the same up to the end of the
    // scope.  Complexity: one compare.
    [[nodiscard]] ::fixy::Option<PoolAllocator::BackedView> backed_view() const& noexcept {
        return context_->pool_.find_backed_view_();
    }

    // The address of the slot of an output or an input of the matched op: the
    // first byte of the storage of the slot (ReplayEngine::resolve_slot_address).
    // It points into the pool of the context, or into the storage that the
    // owner of an external slot registered.  A position past the slots of its
    // side and a scope with no matched op give their refusals.
    template <SlotSide Side>
    [[nodiscard]] CRUCIBLE_HOT SlotAddress resolve_slot_address(SlotPosition<Side> position,
                                                                PoolAllocator::BackedView const& backed) const& {
        return context_->resolve_slot_address_(position, backed);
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
    resolve_slot_address(MatchedOp const& op, SlotPosition<Side> position,
                         PoolAllocator::BackedView const& backed) const& {
        return context_->engine_.resolve_slot_address(op, position, backed);
    }

    // The address of an external slot and the device of its owner
    // (PoolAllocator::register_external).  The door reads the flag of the
    // slot in the plan of the active region, so it writes no pooled slot, and
    // the window of each pooled slot stays the window of the plan.  A slot id
    // outside the plan gives OutsidePlan, a slot that the plan does not mark
    // external gives PooledSlot, and the pool then keeps the slot as it was.
    // The replay of an op binds its external slots through
    // bind_external_reads, which reads no plan.
    //
    // The slot keeps the address after the storage behind it ended, and another
    // storage can then get the same address.  The next op that reads the slot binds
    // it again.  So the owner keeps the storage alive up to that op.
    // Complexity: O(1).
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
    // input of an op that has an external slot of the plan.  An op of the region
    // can write such a slot in place, and its later readers are in the list too,
    // because the program can move the storage or give it back between two ops.
    // An input can also read an internal slot that no op wrote yet, such as
    // the new result that a nested copy_ writes in place before its parent
    // returns it, and the pool owns the bytes of that slot.  The replay
    // resumes at op resume_op, so the cursor starts at the first read of that
    // op or of a later op.  The ids come from the plan of the active region,
    // and each activation, each switch and each deactivation drops the list,
    // so a listed id is always an external slot of the active plan.  Two
    // passes, one to count and one to fill, so the list takes one allocation.
    //
    // An activation and a switch start with no storage in each external slot, and
    // the list gives none.  The storages of the recording belong to tensors that
    // the program can have given back.  So the slot of a read before resume_op
    // holds no storage until an op binds it.
    // For a context that computes, the call also starts the list of the tensors that the
    // replay compares (ResultStorages::start).
    // Complexity: O(the inputs of the region), and O(its tensors) for a context that computes.
    // The body is in src/CrucibleContext.cpp, because it runs once for each start of a region.
    void list_external_reads(OpIndex resume_op) & noexcept;

    // Takes the cursor of bind_external_reads back to the first read, for the
    // first op of an iteration.  After the last op the cursor stays at the end of
    // the list, so read_external_data gives the storages of the whole iteration
    // until the next one starts.
    // For a context that computes, the first op also takes the words of its own lists back
    // (take_tensors_up_to_), so a context that follows pays no test for them.
    CRUCIBLE_INLINE void rewind_external_reads() & noexcept {
        CrucibleContext& context = *context_;
        context.next_external_read_ = 0;
        context.next_tensor_op_ = context.first_tensor_op_;
    }

    // Binds each external slot that the op at matched reads to the storage of
    // that input of the live op.  A context that computes also compares each
    // tensor of the op with the region (ResultStorages::agrees).  The replay of
    // each op calls the door once, in the order of the ops.  An op with no such
    // tensor costs one compare, and another op costs one call for all its
    // tensors.  The list holds only external slots of the active plan
    // (list_external_reads), so the door reads no plan, and it writes no
    // pooled slot.  False for an op that reads another storage than the region
    // does (crucible/ExternalStorages.h): the live op is an op of another
    // program.  Complexity: O(the listed tensors of the op), amortized.
    [[nodiscard]] CRUCIBLE_INLINE bool bind_external_reads(OpIndex matched, const ValidatedOp& live) & {
        CrucibleContext& context = *context_;
        return context.next_tensor_op_.raw() > matched.raw() || context.take_tensors_up_to_(matched, live);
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
    [[nodiscard]] InputView<T> input_view(InputPosition position, PoolAllocator::BackedView const& backed,
                                          ComparedTensors const& /*compared*/) const& {
        CrucibleContext const& context = *context_;
        CRUCIBLE_TRY(op, context.engine_.last_matched_op().ok_or(AddressRefusal::NoMatchedOp));
        CRUCIBLE_TRY(sid, ReplayEngine::slot_at_(op.entry().input_slot_ids(), position.raw()));
        return context.input_slot_view_<T>(op.entry(), sid, backed);
    }

    // The same View of an input of the op that the token names, for a caller
    // in the replay that holds the proof of the match.  A position past the
    // inputs of the op is a defect of the caller, so the precondition ends
    // the process for it, as for ReplayEngine::resolve_slot_address of a
    // token.  Complexity:
    // O(outputs of the op).
    template <class T>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && ::fixy::BitValid<T>
    [[nodiscard]] ::fixy::Option<::fixy::View<T const>> input_view(MatchedOp const& op, InputPosition position,
                                                                   PoolAllocator::BackedView const& backed,
                                                                   ComparedTensors const& /*compared*/) const& {
        const ::fixy::View<const SlotId> inputs = op.entry().input_slot_ids();
        CRUCIBLE_PRE(position.raw() < inputs.size());
        const SlotId sid = inputs.window<1>(position.raw())
                               .expect("the precondition bounds the input position")
                               .at(::fixy::index<0>());
        return context_->input_slot_view_<T>(op.entry(), sid, backed);
    }

    // body gets a reference to a FixedList of one ViewMut<T> for each output
    // of the matched op, in the order of the outputs, and the door gives the
    // result of body, or Unit for a body that gives void.  The views come
    // from the frame door with_mut_windows of the bytes of the pool
    // (foundation/AlignedBytes.h), so each lives for the call of body alone.
    // The pair of the pool lends its storage in place (with_storage_mut of
    // foundation/core/Paired.h), so body reads the inputs through input_view, whose
    // Views stay valid.
    //
    // body opens no second frame of the outputs.  The gates of the frame doors
    // refuse a capture of this scope, and the quarantine plugin refuses a scope and
    // a context that an object of static or thread storage reaches.  The pool is
    // also lent for the time of body, so a deactivation, an activation or a switch
    // of region through a second name of the context ends the process (PoolAllocator,
    // the lent pool).
    //
    // The window of each output comes from the plan of the active region.
    // An external output gives ExternalOutput, an output with no slot
    // NoSlot, more outputs than max_block_windows TooManyOutputs, and a
    // window that the frame door refuses the refusal of the same name: the
    // windows of the outputs of one op must not overlap.  Complexity:
    // O(outputs) for outputs in a rising order of their offsets, O(outputs^2) for
    // each other order, and the cost of body.
    template <class T, class Body>
        requires ::foundation::lifetime::ImplicitLifetimeThroughout<T> && ::fixy::BitValid<T>
    [[nodiscard]] auto with_output_views(PoolAllocator::BackedView const& /*backed*/,
                                         ComparedTensors const& /*compared*/, Body&& body) & {
        CrucibleContext& context = *context_;
        auto lend_windows = [&context, &body](CrucibleContext::OutputWindows windows) noexcept {
            PoolAllocator& pool = context.pool_;
            [[maybe_unused]] auto const lend = pool.lends_.lend();
            // The pool of a plan with no pooled byte lends no byte, so each
            // window that holds an element ends past it.
            auto written = pool.slots_.with_storage_mut([&windows, &body](auto bytes) noexcept {
                return ::foundation::with_mut_windows<T>(std::move(bytes), windows, static_cast<Body&&>(body));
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
    [[= ::foundation::linear::borrow_match{}]] [[nodiscard]] auto
        with_addresses(PoolAllocator::BackedView const& backed, Body&& body) const& noexcept {
        ::foundation::core::admit_arm(*this, body);
        return context_->pool_.with_addresses(backed, static_cast<Body&&>(body));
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

    CompiledScope(CrucibleContext& context, DagRef<MemoryPlan const> plan) noexcept
        : context_{::fixy::erase_brand(::fixy::to(context))}, plan_{plan} {}

    ::fixy::Ref<CrucibleContext> context_;
    // The plan of the region that the context replays.  A context holds a plan
    // exactly while it replays a region, and a DagRef has no null value, so the
    // plan is the proof of the compiled mode.  The scope ends before the plan of
    // the context can change, so the proof is never stale, and each door of the
    // scope reads the plan with no test.
    DagRef<MemoryPlan const> plan_;
};

template <class Body>
    requires CompiledBody<Body, CrucibleContext::key_brand> && ::foundation::core::ReachesNoErasedObject<Body>
CRUCIBLE_INLINE CompiledAnswer<Body> CrucibleContext::with_compiled(Body&& body) & noexcept {
    using Answer = CompiledAnswer<Body>;
    CRUCIBLE_LET_ELSE(plan, ::fixy::Option<DagRef<MemoryPlan const>>{plan_}, Answer{::fixy::none});
    CompiledScope scope{*this, plan};
    if constexpr (std::is_void_v<std::invoke_result_t<Body&&, CompiledScope&>>) {
        static_cast<Body&&>(body)(scope);
        return Answer::some(::fixy::Unit{});
    } else {
        return Answer::some(static_cast<Body&&>(body)(scope));
    }
}

// Scope of the kernels
//   with_kernels(body) of a CrucibleContext lends a KernelScope to body while the context
//   replays a region, and only for a context that computes (ReplayUse).  The scope gives the
//   compiled scope, whose doors run the replay, and mint_compared_tensors gives the proof for
//   the doors of the bytes.  So a body of a context that only follows gets no proof, and no
//   kernel computes from tensors that nobody compared.  The gate of with_kernels is the gate of
//   with_compiled.
class [[nodiscard]] KernelScope final {
public:
    KernelScope(KernelScope const&) = delete("a scope of kernels lives for the call of the body of with_kernels");
    KernelScope&
    operator=(KernelScope const&) = delete("a scope of kernels lives for the call of the body of with_kernels");
    KernelScope(KernelScope&&) = delete("a scope of kernels lives for the call of the body of with_kernels");
    KernelScope& operator=(KernelScope&&) = delete("a scope of kernels lives for the call of the body of with_kernels");
    ~KernelScope() = default;

    // The compiled scope of the replay.
    [[nodiscard]] CompiledScope& compiled() & noexcept { return *compiled_; }

private:
    friend struct CrucibleContext;

    explicit KernelScope(CompiledScope& compiled) noexcept : compiled_{::fixy::erase_brand(::fixy::to(compiled))} {}

    ::fixy::Ref<CompiledScope> compiled_;
};

template <class Body>
    requires KernelBody<Body, CrucibleContext::key_brand> && ::foundation::core::ReachesNoErasedObject<Body>
KernelAnswer<Body> CrucibleContext::with_kernels(Body&& body) & noexcept {
    using Answer = KernelAnswer<Body>;
    CRUCIBLE_LET_ELSE(plan, ::fixy::Option<DagRef<MemoryPlan const>>{plan_}, Answer{::fixy::none});
    if (use_ != ReplayUse::compute) return Answer{::fixy::none};
    CompiledScope compiled{*this, plan};
    KernelScope scope{compiled};
    if constexpr (std::is_void_v<std::invoke_result_t<Body&&, KernelScope&>>) {
        static_cast<Body&&>(body)(scope);
        return Answer::some(::fixy::Unit{});
    } else {
        return Answer::some(static_cast<Body&&>(body)(scope));
    }
}

}  // namespace crucible
