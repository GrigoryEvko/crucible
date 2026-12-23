#pragma once

// The part of a Vigil that the record of one op reads before the op reaches the
// Vigil: the producer claim, the stack of the record slots, and the nest of the op.
//
// Each recording kernel of the vessel inlines this part.  So this header holds it
// alone, and a unit with many kernels compiles no part of the replay, of the
// background pipeline or of the store.  Vigil (crucible/Vigil.h) is the one class that
// derives from VigilRecorder, and it adds everything else.
//
// An object of this class is always the base of a Vigil: the constructor is private,
// and Vigil is its one friend.  A Vigil has no copy and no move, so the recorder keeps
// a borrow of its Vigil, and the dispatch of an op takes the Vigil from it.

#include <crucible/ForegroundCtx.h>
#include <crucible/Types.h>
#include <crucible/ValidatedOp.h>
#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Ctx.h>

#include <type_traits>

namespace crucible {

class VigilRecorder {
public:
    VigilRecorder(const VigilRecorder&) = delete("a recorder is a part of one Vigil, which has no copy");
    VigilRecorder& operator=(const VigilRecorder&) = delete("a recorder is a part of one Vigil, which has no copy");
    VigilRecorder(VigilRecorder&&) = delete("a recorder is a part of one Vigil, which has no move");
    VigilRecorder& operator=(VigilRecorder&&) = delete("a recorder is a part of one Vigil, which has no move");

    // True when a call to record_op or dispatch_op from this thread is
    // permitted: either no thread holds the producer role yet, or this
    // thread holds it.
    //
    // An adapter asks this before it reaches the recording path from a
    // thread it does not control.  A foreign thread is told to execute the
    // op eagerly and leave the ring alone, which is what keeps the recorded
    // op stream single-threaded and therefore reproducible.  The gate below
    // stays as the last resort for a caller that does not ask.
    //
    // Two threads that both arrive before either has claimed both read true
    // here, and the loser of the claim below ends the process.  That case is
    // a program with no defined producer, and this query cannot repair it.
    [[nodiscard]] bool is_producer_thread() const noexcept { return producer_claim_.is_claimable_by_caller(); }

    // Claims the producer role of this Vigil for the calling thread, or gives
    // false (try_claim of ProducerClaim).  True when the calling thread holds
    // the claim after the call.  False when another thread holds it, or holds
    // a live claim of another Vigil, and nothing changes then.  A front end
    // whose calls come from a foreign runtime asks this before
    // mint_producer_context, so a call on a wrong thread gives its refusal and
    // never ends the process.  Two threads that ask at one time get one true.
    [[nodiscard]] CRUCIBLE_INLINE bool try_claim_producer() noexcept { return producer_claim_.try_claim(); }

    // Gives up the producer claim of the calling thread (release_claim of
    // ProducerClaim).  The next op claims this Vigil again, from any thread.
    // With no claim, nothing changes.  A claim of another thread ends the
    // process.  The front end calls it where its session leaves the thread,
    // such as the exit of CrucibleMode of the vessel.
    void release_producer_claim() noexcept { producer_claim_.release_claim(); }

    // The context of the thread that holds this Vigil's producer claim.  The
    // first call claims the calling thread, and a call from any other thread
    // then ends the process, as dispatch_op does.  The output, input and
    // external-slot surfaces of the Vigil ask for it.  Not constexpr: the claim
    // reads the thread id and an atomic.
    [[nodiscard]] CRUCIBLE_INLINE VigilFgCtx mint_producer_context() noexcept {
        return producer_claim_.mint_producer_context();
    }

    // The stack of the slots into which an adapter writes the records of an
    // op before it builds the op.  The thread that holds the producer claim
    // owns it, as it owns the producer surfaces of the ring and of the
    // metadata log.  The slots are a member, so the record of an op fills no
    // list on the stack of each call.  The adapter opens a frame of the stack
    // for each op (with_foreign_frame of ValidatedOp.h), so an op that runs
    // inside another op writes other slots.
    //
    // An op path calls this door, so the door does not read the thread
    // identity.  dispatch_op checks the thread again before the ring head
    // can advance.
    [[nodiscard]] OpRecordStack& op_record_stack(VigilFgCtx const&) & noexcept { return op_record_stack_; }
    OpRecordStack& op_record_stack(VigilFgCtx const&) && =
        delete("a temporary Vigil releases its slots at the end of the statement. Use a Vigil that has a name");

    // The nest door of the record of one op that an adapter gives to this
    // Vigil (VigilOpNest below): body gets the depth of the op, and each op
    // that opens a nest while body runs gets a depth one more.  The door
    // closes the nest when body returns or raises, and gives the result of
    // body, also a reference that an operator of PyTorch gives.  At the
    // close, when the op did not reach this Vigil, the door gives the opaque
    // op in its place (give_opaque_op).  O(1), and the cost of body.
    template <class Body>
        requires std::is_invocable_v<Body&&, OpDepth>
    decltype(auto) with_op_nest(VigilFgCtx const& fg, Body&& body) &;

    // The foreign nest door: the nest door above, for a body that runs an
    // operator of PyTorch and gives its result, such as a tensor or a
    // reference to one.  Each call stands in an opt-out region of the class
    // ABI, and so does this door, as the foreign frame doors of
    // ValidatedOp.h.  The body also gets this recorder.  The close of the nest
    // holds the recorder in a register, so a body that takes it from the door and
    // not from a capture costs a kernel no store and no load.  Each kernel has a
    // body of its own and calls the door one time, so the door is inline in the
    // kernel and makes no copy of code.  O(1), and the cost of body.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[foreign-nest-result]: a foreign nest gives the result of an operator of PyTorch")
    template <class Body>
        requires std::is_invocable_v<Body&&, OpDepth, VigilRecorder&>
    CRUCIBLE_INLINE decltype(auto) with_foreign_op_nest(VigilFgCtx const& fg, Body&& body) &;
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

    // Gives the opaque op in the place of an op that did not reach this Vigil
    // (OpNest::is_unrecorded): the op raised, or the adapter refused its
    // record.  The entry is the closing entry of the nest of the op: the
    // schema hash kOpaqueOpSchema, the depth of the op and no record, so a
    // reader of the post-order stream gives the ops of the nest to it and not
    // to the next op.  A region holds it as an op with no tensor, and a replay
    // matches it as each op.  A replay of a region that does not hold it
    // diverges at it.  The result of the dispatch tells the adapter nothing,
    // so the call drops it.  VigilOpNest calls it at its close, also in an
    // unwind.  Cold: an op that raises or that the adapter refuses is rare.
    // The body is in src/VigilRecorder.cpp, so a kernel compiles no dispatch for
    // it, and a library that needs the body links no background pipeline.
    //
    // The opaque op takes the marks of the front end, as each other op does
    // (Vigil::take_entry_marks), and its shape hash folds them above the 16 bits
    // of the depth.  So a forward whose first op is opaque starts its region at
    // this op, and not at the op after it.
    CRUCIBLE_COLD void give_opaque_op(OpDepth depth) noexcept;

    // The Vigil of this recorder.  A unit that reads more of the Vigil includes
    // crucible/Vigil.h.
    [[nodiscard]] ::fixy::Ref<Vigil> vigil() noexcept { return vigil_; }

private:
    friend class Vigil;

    // The body is in src/Vigil.cpp, because only the Vigil makes its claim.
    explicit VigilRecorder(Vigil& vigil) noexcept;
    ~VigilRecorder() = default;

    // The Vigil whose base this recorder is.  It ends after no use of the
    // borrow: the recorder is a part of it.
    ::fixy::Ref<Vigil> const vigil_;

    // Every dispatch and every record must come from one and the same
    // thread.  Another thread entering breaks the ring's single-producer
    // protocol and can corrupt the head-to-tail relationship.  The claim
    // holds the first dispatching thread, and every later dispatch checks
    // the match in every build mode, release included.  It is also the one
    // production route to a foreground context.
    ::foundation::effects::host::ProducerClaim<Vigil> producer_claim_;

    // The stack of op_record_stack.  Only the producer thread reads or
    // writes it, and each slot holds a TensorMeta from the construction of
    // the Vigil on.
    OpRecordStack op_record_stack_{};
};

// The open nest of one op that an adapter gives to a Vigil.  The nest gives the
// op its depth.  At the close, when the op did not reach the Vigil, the nest
// gives the opaque op at its depth (VigilRecorder::give_opaque_op).  The constructor
// is private: only the nest door VigilRecorder::with_op_nest makes a nest, as a local
// of the door, so an unwind of a raise in the body of the door closes it
// too.  An adapter opens
// the nest before the frame of the op on the record stack, so the frame
// closes first.  O(1) for each open and each close that gives no entry.
class [[nodiscard]] VigilOpNest {
public:
    ~VigilOpNest() {
        if (nest_.is_unrecorded()) [[unlikely]]
            recorder_->give_opaque_op(nest_.depth());
    }

    VigilOpNest(const VigilOpNest&) = delete("a nest closes at the end of the scope of its op");
    VigilOpNest& operator=(const VigilOpNest&) = delete("a nest closes at the end of the scope of its op");
    VigilOpNest(VigilOpNest&&) = delete("a nest closes at the end of the scope of its op");
    VigilOpNest& operator=(VigilOpNest&&) = delete("a nest closes at the end of the scope of its op");

    // The depth of the op of this nest.
    [[nodiscard]] constexpr OpDepth depth() const noexcept { return nest_.depth(); }

private:
    friend class VigilRecorder;

    VigilOpNest(VigilRecorder& recorder, VigilFgCtx const& fg) noexcept
        : recorder_{::fixy::erase_brand(::fixy::to(recorder))}, nest_{recorder.op_record_stack(fg)} {}

    ::fixy::Ref<VigilRecorder> recorder_;
    OpNest nest_;
};

template <class Body>
    requires std::is_invocable_v<Body&&, OpDepth>
decltype(auto) VigilRecorder::with_op_nest(VigilFgCtx const& fg, Body&& body) & {
    const VigilOpNest nest{*this, fg};
    return static_cast<Body&&>(body)(nest.depth());
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[foreign-nest-result-operator]: a foreign nest gives the result of an operator of PyTorch")
template <class Body>
    requires std::is_invocable_v<Body&&, OpDepth, VigilRecorder&>
CRUCIBLE_INLINE decltype(auto) VigilRecorder::with_foreign_op_nest(VigilFgCtx const& fg, Body&& body) & {
    const VigilOpNest nest{*this, fg};
    return static_cast<Body&&>(body)(nest.depth(), *this);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible
