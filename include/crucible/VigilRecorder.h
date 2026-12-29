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
#include <crucible/warden/RecordingClaim.h>
#include <fixy/Core.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/GrantKey.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

class VigilOpNest;

// The key of gettid, for a Vigil with a watchdog, or no key.  The key comes from the
// startup context, because the foreground context admits no system call.
using RecordingThreadKey = ::fixy::Option<::fixy::GrantKey<::fixy::atom::syscall::SyscallId::gettid>>;

// The id of the calling thread, or no thread for no key, which makes no system call.  Cold:
// one call for each claim.  The body is in src/VigilRecorder.cpp, so a kernel compiles
// no part of it.  The function takes no part of the Vigil, so a caller keeps each borrow
// of one over a claim.
[[nodiscard]] CRUCIBLE_COLD warden::RecordingThread read_recording_thread(RecordingThreadKey key) noexcept;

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
    [[nodiscard]] CRUCIBLE_INLINE bool try_claim_producer() noexcept {
        return producer_claim_.try_claim([this]() noexcept { note_claim_(); });
    }

    // Gives up the producer claim of the calling thread (release_claim of
    // ProducerClaim).  The next op claims this Vigil again, from any thread.
    // With no claim, nothing changes.  A claim of another thread ends the
    // process.  The front end calls it where its session leaves the thread,
    // such as the exit of CrucibleMode of the vessel.
    //
    // An open nest proves the claim to the dispatch of its op (VigilOpNest
    // below), and that dispatch does not check the thread.  So a release while a
    // nest or a frame of the record stack is open ends the process.  The check is
    // a fatal invariant, because it is the one guard of that proof: it holds in
    // each build and under each contract semantic.  The table of the handles of
    // the vessel refuses such a release first, with the status busy.
    //
    // Only the thread that holds the claim writes the stack, so the check does
    // not read the stack while another thread holds the claim.  The release then
    // ends the process.
    void release_producer_claim() noexcept {
        if (is_producer_thread()) {
            CRUCIBLE_FATAL_INVARIANT(
                op_record_stack_.depth().is_top() && op_record_stack_.held() == 0U
                && "no nest and no frame of the record stack is open at a release of the producer claim");
        }
        producer_claim_.release_claim(
            [this]() noexcept { recording_claim_.store_release(recording_claim_.load_acquire().released()); });
    }

    // The context of the thread that holds this Vigil's producer claim.  The
    // first call claims the calling thread, and a call from any other thread
    // then ends the process, as dispatch_op does.  The output, input and
    // external-slot surfaces of the Vigil ask for it.  Not constexpr: the claim
    // reads the thread id and an atomic.
    [[nodiscard]] CRUCIBLE_INLINE VigilFgCtx mint_producer_context() noexcept {
        return producer_claim_.mint_producer_context([this]() noexcept { note_claim_(); });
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
    // Vigil (VigilOpNest below): body gets the nest, which holds the depth of
    // the op, and each op that opens a nest while body runs gets a depth one
    // more.  The door checks the thread one time, as mint_producer_context does:
    // the first call claims the calling thread, and a call on another thread ends
    // the process.  The door closes the nest when body returns or raises, and
    // gives the result of body, also a reference that an operator of PyTorch
    // gives.  At the close, when the op did not reach this Vigil, the door gives
    // the opaque op in its place (give_opaque_op).  O(1), and the cost of body.
    //
    // The nest lends this Vigil to body, so body takes the Vigil from the nest
    // and does not capture it.  The rule view-escape can refuse a call whose body
    // captures the Vigil, also when the body only reads it.  The route through the
    // nest compiles in each function:
    //   wrong   vigil.with_op_nest([&](VigilOpNest const&) { give(vigil); });
    //   right   vigil.with_op_nest([](VigilOpNest const& nest) { give(*nest.vigil()); });
    // An op inside the op opens its nest in the same way:
    //   nest.vigil()->with_op_nest([](VigilOpNest const& inner) { ... });
    template <class Body>
        requires std::is_invocable_v<Body&&, VigilOpNest const&>
    decltype(auto) with_op_nest(Body&& body) &;

    // The foreign nest door: the nest door above, for a body that runs an
    // operator of PyTorch and gives its result, such as a tensor or a
    // reference to one.  Each call stands in an opt-out region of the class
    // ABI, and so does this door, as the foreign frame doors of
    // ValidatedOp.h.  Each kernel has a body of its own and calls the door one
    // time, so the door is inline in the kernel and makes no copy of code.  O(1),
    // and the cost of body.
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[foreign-nest-result]: a foreign nest gives the result of an operator of PyTorch")
    template <class Body>
        requires std::is_invocable_v<Body&&, VigilOpNest const&>
    CRUCIBLE_INLINE decltype(auto) with_foreign_op_nest(Body&& body) &;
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
    VigilRecorder(Vigil& vigil, RecordingThreadKey key) noexcept;

    // Notes the claim that the calling thread just took, for the deadline watchdog of the
    // Vigil.  Only the holder of the claim writes the cell, and the claim orders the writes
    // of two holders.  The release store pairs with the acquire load of an observation on
    // the background thread.  The claim calls this in its cold path.
    void note_claim_() noexcept {
        recording_claim_.store_release(
            recording_claim_.load_acquire().next(read_recording_thread(recording_thread_key_)));
    }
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

    // The claim of the thread that holds the producer role, or no claim: before the first
    // one, after a release, and with no key.
    // The thread that publishes a region reads it.  It starts a cache line behind the stack.
    // The configuration of the Vigil follows on that line, and no thread writes it after the
    // start of the Vigil.
    alignas(64)::fixy::Atomic<warden::RecordingClaim> recording_claim_{warden::RecordingClaim{}};
    RecordingThreadKey const recording_thread_key_;
};

// The open nest of one op that an adapter gives to a Vigil.  The nest gives the
// op its depth.  At the close, when the op did not reach the Vigil, the nest
// gives the opaque op at its depth (VigilRecorder::give_opaque_op).  The constructor
// is private: only the nest door VigilRecorder::with_op_nest makes a nest, as a local
// of the door, so an unwind of a raise in the body of the door closes it
// too.  An adapter opens
// the nest before the frame of the op on the record stack, so the frame
// closes first.  O(1) for each open and each close that gives no entry.
//
// A nest is the proof that the calling thread holds the producer claim of its
// Vigil.  So the dispatch of its op (Vigil::dispatch_nested_op and
// Vigil::dispatch_built_op) takes the nest and does not check the thread again:
//   - the door checks the thread one time, when it opens the nest
//   - a nest has no copy and no move, so it stays in the frame of its door
//   - the context in the nest is not Shareable (foundation/Transfer.h), so no
//     door of a thread gives the nest to another thread
//   - a release of the claim ends the process while a nest is open
//     (VigilRecorder::release_producer_claim).
// The nest names its Vigil, so an op of one nest goes to no other Vigil.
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

    // The context of the producer claim, which the check of the door minted.
    // The context has no copy and no move, so the nest lends it.
    [[nodiscard]] VigilFgCtx const& context() const& noexcept { return context_; }
    void context() const&& = delete("a temporary nest ends its context at the end of the full expression");

    // The Vigil of this nest.
    [[nodiscard]] ::fixy::Ref<Vigil> vigil() const noexcept { return recorder_->vigil(); }

    // The record stack of that Vigil (VigilRecorder::op_record_stack), on which
    // the nest is open.
    [[nodiscard]] OpRecordStack& record_stack() const& noexcept { return *nest_.stack_; }
    void record_stack() const&& = delete("a temporary nest closes on its stack at the end of the full expression");

private:
    friend class VigilRecorder;

    CRUCIBLE_INLINE explicit VigilOpNest(VigilRecorder& recorder) noexcept
        : context_{recorder.mint_producer_context()},
          recorder_{::fixy::erase_brand(::fixy::to(recorder))},
          nest_{recorder.op_record_stack(context_)} {}

    // The mint gives a value that does not move, so the member takes it in place
    // and has an address of its own.
    VigilFgCtx context_;
    ::fixy::Ref<VigilRecorder> recorder_;
    OpNest nest_;
};

template <class Body>
    requires std::is_invocable_v<Body&&, VigilOpNest const&>
decltype(auto) VigilRecorder::with_op_nest(Body&& body) & {
    const VigilOpNest nest{*this};
    return static_cast<Body&&>(body)(nest);
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[foreign-nest-result-operator]: a foreign nest gives the result of an operator of PyTorch")
template <class Body>
    requires std::is_invocable_v<Body&&, VigilOpNest const&>
CRUCIBLE_INLINE decltype(auto) VigilRecorder::with_foreign_op_nest(Body&& body) & {
    const VigilOpNest nest{*this};
    return static_cast<Body&&>(body)(nest);
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible
