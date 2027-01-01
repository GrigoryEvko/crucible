#pragma once

// An owned thread: one thread that starts now and joins later.
//
//   mint_owned_thread(ctx, options, body)
//                       starts one thread with the options, which runs the
//                       body, and gives the OwnedThread of that thread, or
//                       the error number of the start.  A body that gives a
//                       value gets a ValueThread
//   std::move(thread).join()
//                       waits for the end of the body, and ends the owner.  The
//                       join of a ValueThread gives the value of the body
//
// Frame
//     The mint moves the body into a frame on the heap, beside the task of the
//     thread door and a copy of the name of the thread.  The thread reads the
//     frame, and the owner can move, so the frame has an address of its own.
//     The owned thread takes the body out of the frame and gives it to the
//     once door call_once of foundation/Linear.h, which calls it one time as
//     an rvalue and ends it.  So the body ends on the owned thread at the end
//     of its call, and the rule must-consume reads its body as a body that
//     the door owns.  The frame ends after the join, on the thread that joins.
//
// Owner
//     An OwnedThread is the one owner of the join of its thread.  It has no
//     copy and no detach.  join() consumes the owner.  The destructor of an
//     owner that holds a thread joins the thread, so no thread outlives its
//     owner.  A move takes the source first: after the move the target holds
//     the thread, and the source holds nothing.  The move assignment is
//     deleted, because an assignment over a live owner would join its thread
//     at a line that shows no join.  An Option of an OwnedThread builds a new
//     payload when it takes a value, so it needs no move assignment.  A class
//     that holds an OwnedThread puts it last, so it joins first.
//
//     The owner keeps its fields in a state of the owner core of
//     foundation/core/Owner.h, so a move reads the source and then empties
//     it.  The end of the owner and a join empty the owner before the join,
//     as the reset of the core does, so the end of the frame sees an empty
//     owner.  The state is in the home of the owner states of fixy, so the
//     roster of the owner probe holds it.
//
// Value of a body
//     A body can give a value.  Its thread keeps the value in the frame, and the
//     mint gives a ValueThread<Value> in place of an OwnedThread.  Only its
//     join() gives the value, after the end of the thread.  The join consumes the
//     owner, so the value comes out one time, and no code reads it before the body
//     ends.  An owner that ends with no join joins the thread, and the value then
//     ends with the frame.  So a linear value is refused.  The value crosses from
//     the thread of the body to the thread that joins, so it is Sendable.  The
//     body runs past the frame that started it, so its value holds no borrow of
//     that frame (OwnedThreadValue).  No capture gives the body a loan of a call
//     (escaping_body_policy), so each loan in its value is one of the process.
//
//     has_ended() tells whether the body ended, with one load and no wait.  A join
//     after it waits only for the end of the thread.
//
// Fork
//     A child of fork() holds only the thread that called fork, and a copy
//     of each owner of its parent.  The thread of such an owner runs only in
//     the parent.  So the start arms the epoch of a fork
//     (foundation/os/Fork.h), and the owner keeps the epoch of its start.
//     The end of an owner in a process of another epoch does not join and
//     does not end the frame: the body of the frame never ended there, and
//     its storage stays.  The end of an OwnerThread there runs no stop.  A
//     join() there ends the process, because its caller waits for a body that
//     no thread of the child runs.  A start whose arm fails gives the error of
//     the arm, and no thread runs.
//
// Gate
//     The mint takes a context that owns Bg or Init, the authority to start
//     threads (CtxStartsThreads of fixy/os/ThreadTasks.h), and that owns
//     Alloc, because the frame is heap storage.  The body is called with no
//     argument, as the bodies of run_joined and the stages of the pipeline
//     are, and it does not throw.  A background body takes its context from
//     the door of the background context on its own thread.
//
// Errors
//     A start that the C library refuses is the error of the Result, and no
//     thread runs then.  A heap that refuses the frame of the thread gives
//     enomem.  When the body holds a linear value, the error is a
//     RefusedStart of fixy/os/ThreadTasks.h with the error number and the
//     body, which no thread ran, so no door drops a linear value in silence.
//     The caller starts the body again, or ends it through end_unrun_body of
//     foundation/Linear.h with a reason.  For each other body the error is the
//     error number (start_error_t).  A join that fails ends the process.  A
//     join of an owner that holds no thread, such as the source of a move,
//     ends the process.
//
// Thread of an owner
//     mint_owner_thread<&Owner::thread_, &Owner::request_stop_>(ctx,
//     options, owner, body) starts one thread that runs body(owner), and
//     keeps the owner of that thread in owner.thread_, an OwnerThread<Owner>.
//     The owner names the two members, so the door needs no access of its
//     own to them.
//     The body borrows the owner, and the door proves in the type that the
//     owner outlives the thread:
//       - thread_ is the last non-static data member of Owner.  The members
//         end in the reverse order of their declarations, so thread_ ends
//         first, and each other member is alive while the thread ends.
//       - The destructor of Owner is defaulted, so no destructor body runs
//         before the members end.  A destructor that is defaulted outside
//         the class counts when its definition comes before the call of the
//         mint.
//       - Owner has no copy and no move, so the pointer to the owner in the
//         OwnerThread stays valid while the owner lives.
//     The end of an OwnerThread that holds a thread calls the stop hook of
//     the owner through that pointer, and then joins.  The hook tells the body
//     to end and wakes it, and it does not join.  stop_and_join() does the
//     same at an earlier line, and leaves the OwnerThread empty, so its end
//     then does nothing.  The body takes the owner as its one parameter and
//     gives nothing.  The owner is its only borrow: the door checks its own
//     captures under the policy of a thread that escapes (foundation/
//     Closure.h).  The body writes the owner while the thread that starts it
//     runs on, so the door asks that two threads can write the owner at the
//     same time (Synchronized of foundation/Transfer.h).  Such an owner keeps
//     thread_ and each plain part private and states synchronized{}, and a
//     static assertion of the door names the first part that refuses.  A
//     mint while the OwnerThread holds a thread ends the
//     process.  quiescence(owner) gives the proof that no thread of the owner
//     runs, while the OwnerThread holds no thread (the quiescence of an
//     owner, at QuiescenceProof).

#include <fixy/os/ThreadTasks.h>
#include <foundation/ByteSeal.h>
#include <foundation/Closure.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Record.h>
#include <foundation/core/Report.h>
#include <foundation/core/Storage.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstdint>
#include <meta>
#include <new>
#include <type_traits>
#include <utility>

namespace fixy::thread {

class OwnedThread;

namespace detail {

struct owned_thread_door;
struct owner_thread_door;

}  // namespace detail

template <typename Owner>
class OwnerThread;

// The proof that no thread of the owner runs (the quiescence of an owner).
// It proves that its holder is the one thread that reaches the parts of the
// owner.  Only the OwnerThread of the owner gives one: its door
// quiescence(owner) gives it while the OwnerThread holds no thread, such as
// after stop_and_join.  The proof names its owner object, and a reset ends
// the process when the object that it resets does not lie inside that owner,
// as the reset of fixy/handle/OneShotFlag.h does.  So the proof of one
// pipeline resets no part of another.  The proof does not copy or move, but a
// named proof stays alive after a later mint of the thread.  So the proof
// keeps its OwnerThread, and a use of the proof while that OwnerThread holds a
// thread ends the process (is_quiescent).
template <class Owner>
class [[nodiscard]] QuiescenceProof final {
    friend struct detail::owner_thread_door;

    QuiescenceProof(Owner const& owner, OwnerThread<Owner> const& slot) noexcept
        : owner_{__builtin_addressof(owner)}, slot_{__builtin_addressof(slot)} {}

    Owner const* owner_ = nullptr;
    OwnerThread<Owner> const* slot_ = nullptr;
    // The seal refuses each byte route, such as std::bit_cast, so no bytes
    // become a proof.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

public:
    QuiescenceProof(QuiescenceProof const&) = delete("a proof of quiescence names one owner, and a copy names it too");
    QuiescenceProof&
    operator=(QuiescenceProof const&) = delete("a proof of quiescence names one owner, and a copy names it too");
    ~QuiescenceProof() = default;

    // True while the OwnerThread of the proof holds no thread.  A reset reads
    // it, so a proof that outlives a later mint of the thread refuses.  The
    // definition follows OwnerThread.
    [[nodiscard]] bool is_quiescent() const noexcept;

    // True when each byte of the part lies inside the owner of the proof.
    // The compare reads the two addresses as words, as offset_of of
    // foundation/core/Region.h does, so a part of a different object gives
    // false with no compare of pointers of two objects.  It reads no byte of
    // the owner.
    template <class Part>
    [[nodiscard]] bool holds_part(Part const& part) const noexcept {
        if constexpr (sizeof(Part) > sizeof(Owner)) {
            return false;
        } else {
            auto const first = __builtin_bit_cast(__UINTPTR_TYPE__, static_cast<void const*>(owner_));
            auto const address =
                __builtin_bit_cast(__UINTPTR_TYPE__, static_cast<void const*>(__builtin_addressof(part)));
            return address >= first && address - first <= sizeof(Owner) - sizeof(Part);
        }
    }
};

// What a body of an owned thread can give: nothing, or a value that crosses to
// the thread that joins, borrows only from calls and can end with no reader (the
// value of a body).
template <typename Given>
concept OwnedThreadValue = ::foundation::core::RecordElement<::foundation::core::body_value_t<Given>>
                        && ::foundation::core::BorrowsOnlyFromCalls<::foundation::core::body_value_t<Given>>
                        && ::foundation::core::DroppablePayload<::foundation::core::body_value_t<Given>>
                        && ::foundation::transfer::Sendable<::foundation::core::body_value_t<Given>>;

// The fit of the mint: a context that starts threads and allocates, and a
// body that moves and runs as an rvalue with no throw and takes no argument.
// The once door calls the body as an rvalue (the frame).  The tests of the
// body are the builtins of the compiler.
template <typename Ctx, typename Body>
concept CanMintOwnedThread =
    CtxStartsThreads<Ctx> && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
    && __is_object(Body) && !__is_const(Body) && !__is_volatile(Body) && __is_nothrow_constructible(Body, Body&&)
    && __is_nothrow_destructible(Body) && __is_nothrow_invocable(Body&&)
    && OwnedThreadValue<::foundation::linear::once_result_t<Body>>;

namespace detail {

// The part of a frame that its owner reads: the task of the thread, and the call
// that joins the thread and then ends the frame with this part in it.  The two
// take the frame in its own type, so the owner names no type of a body.
struct owned_part_ {
    thread_task task{};
    ::foundation::core::ErasedCall join_and_end{};
    // The Option of the thread that joins, which takes the value of the body before
    // the frame ends.  Only a ValueThread sets it.
    ::foundation::core::Option<::foundation::core::ErasedAddress> value_place{};
    // True after the end of the body.
    ::foundation::core::Atomic<bool> has_ended{false};
};

// The room for the value of a body in its frame, or nothing for a body that gives
// nothing.
template <typename Given>
using value_room_t_ = std::conditional_t<std::is_void_v<Given>, ::foundation::core::Unit,
                                         ::foundation::core::Option<::foundation::core::body_value_t<Given>>>;

// The frame of one owned thread (the frame).  The task names the frame, its
// function and the copy of the name, so the thread reads no object of the
// caller of the mint.
template <typename Body>
class owned_frame_ {
public:
    // The state of the storage of a frame: the take of the start and the end of the
    // frame read its facts (the blocks of an owner of foundation/core/Storage.h).  A
    // body that holds a secret makes the frame an object with a secret, so the end
    // clears each byte of its block.  The owner of the thread reaches the frame
    // through an erased call, so this state is on no core.
    struct state final {
        using facts = ::foundation::core::detail::OneObject<owned_frame_>;

        owned_frame_* frame = nullptr;

        [[nodiscard]] static constexpr ::foundation::core::detail::HeldBlock<facts>
        block_of(state const& held) noexcept {
            return ::foundation::core::detail::HeldBlock<facts>{held.frame};
        }
        static void end_elements(state const& held) noexcept { held.frame->~owned_frame_(); }
    };

    owned_frame_(::foundation::core::Alloc alloc, Body&& moved, ThreadName const& thread_name) noexcept
        : name_{thread_name},
          part_{.task = {::foundation::core::ErasedCall::of<&owned_frame_::run>(*this), &name_},
                .join_and_end = ::foundation::core::ErasedCall::of<&owned_frame_::join_and_end>(*this)},
          alloc_{alloc},
          body_{static_cast<Body&&>(moved)} {}

    owned_frame_(owned_frame_ const&) = delete("the thread reads the frame at its one address");
    owned_frame_& operator=(owned_frame_ const&) = delete("the thread reads the frame at its one address");

    // Starts the thread of the task of the frame, which names the frame, or
    // gives the error of the door.
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start_thread(owned_frame_& frame, ThreadOptions const& options) noexcept {
        return start_thread_task(frame.part_.task, options);
    }

    // Runs on the owned thread.  The body leaves the frame for a local, and
    // the once door calls it one time as an rvalue and ends it (the frame).  The
    // value of the body stays in the frame until the join.  A body that moves
    // storage: only the owned thread empties its frame.
    [[= ::foundation::linear::moves_own_storage{}]] CRUCIBLE_INLINE static void run(owned_frame_& frame) noexcept {
        Body body{static_cast<Body&&>(frame.body_)};
        if constexpr (std::is_void_v<Given>) {
            ::foundation::linear::call_once(static_cast<Body&&>(body));
        } else {
            frame.value_ = ::foundation::core::some(::foundation::linear::call_once(static_cast<Body&&>(body)));
        }
        frame.part_.has_ended.store_release(true);
    }

    // Takes the body out of a frame whose thread did not start (the errors).
    // A body that moves storage: the door that owns the frame takes it back.
    [[= ::foundation::linear::moves_own_storage{}]] [[nodiscard]] static Body
        take_unrun_body(owned_frame_& frame) noexcept {
        return Body{static_cast<Body&&>(frame.body_)};
    }

    // Ends the body and gives the storage back.  Runs after the join, or
    // after a start that failed.
    static void end(owned_frame_& frame) noexcept {
        ::foundation::core::detail::OwnerBlocks::release(state{__builtin_addressof(frame)});
    }

    // Joins the thread of the frame, moves the value of the body to the place of the
    // thread that joins when it has one, and then ends the frame.  The owner of the
    // thread can end with no context, so the frame keeps the tag of the mint for
    // the post of the join (the wait of the caller of fixy/os/ThreadTasks.h).
    CRUCIBLE_INLINE static void join_and_end(owned_frame_& frame) noexcept {
        join_thread_task(frame.part_.task, frame.alloc_);
        if constexpr (!std::is_void_v<Given>) {
            if (frame.part_.value_place.is_some()) {
                ::foundation::core::ErasedAddress const place =
                    std::move(frame.part_.value_place).expect("the thread that joins gave a place");
                ::foundation::core::detail::restore_erased_<Room>(place) = static_cast<Room&&>(frame.value_);
            }
        }
        end(frame);
    }

private:
    // What the body gives, and the room for it.
    using Given = ::foundation::linear::once_result_t<Body>;
    using Room = value_room_t_<Given>;

    // The door of the mint keeps the part of the frame in the owner.
    friend struct owned_thread_door;

    [[nodiscard]] static owned_part_& part_of(owned_frame_& frame) noexcept { return frame.part_; }

    // The task of the part names the name, so the name ends after it.
    ThreadName name_{};
    owned_part_ part_{};
    [[no_unique_address]] ::foundation::core::Alloc alloc_;
    [[no_unique_address]] Room value_{};
    Body body_;
};

}  // namespace detail

}  // namespace fixy::thread

namespace fixy::detail::owner {

// The fields of an owned thread: the part of its frame that joins the thread and
// ends the frame, and the epoch of the fork of the process that started the
// thread.  An emptied state holds no thread, and its release does nothing.  The
// frame gives its own block back (owned_frame_), so the state holds no storage of
// the heap.
struct OwnedThreadState {
    using owner_state_mark = ::foundation::core::OwnerStateMark;
    using facts = ::foundation::core::NoHeapStorage;

    ::fixy::thread::detail::owned_part_* part = nullptr;
    std::uint64_t epoch = 0;

    [[nodiscard]] static constexpr OwnedThreadState emptied(OwnedThreadState const& /*state*/) noexcept {
        return OwnedThreadState{};
    }

    // True when the thread runs in the calling process: no fork came between
    // the start and this read (the fork).  One acquire load.
    [[nodiscard]] static bool runs_here(OwnedThreadState const& state) noexcept {
        return ::foundation::os::current_fork_epoch().raw() == state.epoch;
    }

    // Waits for the end of the body, and then ends the frame and the body on
    // the thread that joins.  In a child of a fork the thread does not run,
    // so the release neither joins nor ends the frame (the fork).  The frame
    // and its body leak in the child, by intent: a join would wait for ever
    // for a thread that the child lacks, and the end of the body would run
    // over state that the thread left half written at the fork.
    static void release(OwnedThreadState const& state) noexcept {
        if (state.part == nullptr || !runs_here(state)) return;
        state.part->join_and_end();
    }
};

}  // namespace fixy::detail::owner

namespace fixy::thread {

// The owner of one thread that the base started (the owner).  An owner can
// move to another thread, which then joins the thread and ends the frame and
// its body (foundation/Transfer.h).  The body runs on the owned thread, so it
// is on a thread other than its mint in any case.  The frame fields are
// pointers that only the holder of the owner reads.
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] OwnedThread final
    : public ::foundation::core::OwnerCore<::fixy::detail::owner::OwnedThreadState, OwnedThread> {
    using State = ::fixy::detail::owner::OwnedThreadState;
    using Core = ::foundation::core::OwnerCore<State, OwnedThread>;

public:
    OwnedThread(OwnedThread const&) = delete("one thread has one owner of its join.  A copy would join it two times");
    OwnedThread&
    operator=(OwnedThread const&) = delete("one thread has one owner of its join.  A copy would join it two times");

    // The move of the core takes the source first, so the source holds no
    // thread when the target holds it.
    OwnedThread(OwnedThread&&) noexcept = default;

    OwnedThread& operator=(OwnedThread&&) = delete(
        "an assignment over a live owner would join its thread at a line that shows no join.  Join the old "
        "owner with join() first");

    // The reset empties the owner before the join, so the release of the
    // core at its end finds no thread.
    ~OwnedThread() { this->reset_(); }

    // Waits for the end of the body, and ends the frame and the owner.  A
    // join in a child of a fork ends the process (the fork).
    void join() && noexcept {
        require_a_join_();
        this->reset_();
    }

    // True when the owner holds a thread that it has not joined.
    [[nodiscard]] bool holds_thread() const noexcept { return this->state_.part != nullptr; }

    // True when the owner holds a thread that runs in the calling process, and
    // not a thread of the parent of a fork (the fork).
    [[nodiscard]] bool holds_running_thread() const noexcept {
        return holds_thread() && State::runs_here(this->state_);
    }

    // True when the body of the thread ended, so a join waits only for the end of
    // the thread.  False for an owner with no thread, and in a child of a fork.  One
    // acquire load, and no wait.
    [[nodiscard]] bool has_ended() const noexcept {
        return holds_running_thread() && this->state_.part->has_ended.load_acquire();
    }

private:
    // The door of the mint.  A Result of an OwnedThread needs the complete
    // class, so no declaration in this class can name the mint.
    friend struct detail::owned_thread_door;
    friend struct detail::owner_thread_door;
    template <typename Value>
    friend class ValueThread;

    OwnedThread(detail::owned_part_* part, ::foundation::os::ForkEpoch epoch) noexcept
        : Core{State{part, epoch.raw()}} {}

    // Ends the process for an owner whose thread no join can wait for.
    void require_a_join_() const noexcept {
        if (!holds_thread()) [[unlikely]] {
            ::foundation::core::fatal("a join of an OwnedThread that holds no thread: a move or a join emptied it");
        }
        if (!State::runs_here(this->state_)) [[unlikely]] {
            ::foundation::core::fatal("a join of an OwnedThread in a child of a fork: the thread runs only in the "
                                      "parent, so no thread of the child ends its body.  Let the owner end, or "
                                      "start a thread in the child");
        }
    }

    // The join that moves the value of the body to the Option at place, which lives in
    // the frame of the caller.  Only a ValueThread calls it, with the type of its value.
    void join_into_(::foundation::core::ErasedAddress place) && noexcept {
        require_a_join_();
        this->state_.part->value_place = ::foundation::core::some(place);
        this->reset_();
    }

    // Takes the thread of the source into this empty owner, and empties the
    // source.  The OwnerThread of an owner keeps its thread with it.
    void adopt_(OwnedThread&& other) noexcept {
        if (holds_thread()) [[unlikely]] {
            ::foundation::core::fatal("an OwnedThread took a second thread while it held one");
        }
        Core::operator=(static_cast<Core&&>(other));
    }
};

// The owner of one thread whose body gives a Value (the value of a body).  It is
// an OwnedThread whose join gives the value, so each rule of the owner and of the
// fork holds for it.
template <typename Value>
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] ValueThread final {
public:
    ValueThread(ValueThread const&) = delete("one thread has one owner of its join.  A copy would join it two times");
    ValueThread&
    operator=(ValueThread const&) = delete("one thread has one owner of its join.  A copy would join it two times");
    ValueThread(ValueThread&&) noexcept = default;
    ValueThread& operator=(ValueThread&&) = delete(
        "an assignment over a live owner would join its thread at a line that shows no join.  Join the old "
        "owner with join() first");
    ~ValueThread() = default;

    // Waits for the end of the body, ends the owner, and gives the value of the body.
    // A join in a child of a fork ends the process (the fork).
    [[nodiscard]] Value join() && noexcept {
        ::foundation::core::Option<Value> value{};
        std::move(thread_).join_into_(::foundation::core::mint_erased_address(value));
        return std::move(value).expect("the thread put the value of its body into the frame");
    }

    // The three questions of an OwnedThread.
    [[nodiscard]] bool holds_thread() const noexcept { return thread_.holds_thread(); }
    [[nodiscard]] bool holds_running_thread() const noexcept { return thread_.holds_running_thread(); }
    [[nodiscard]] bool has_ended() const noexcept { return thread_.has_ended(); }

private:
    // The mint gives the thread of a body that gives a Value, and no other one.
    friend struct detail::owned_thread_door;

    explicit ValueThread(OwnedThread&& thread) noexcept : thread_{std::move(thread)} {}

    OwnedThread thread_;
};

// The owner of the thread of Body: an OwnedThread for a body that gives nothing,
// and else the ValueThread of its value.
template <typename Body>
using owned_thread_t =
    std::conditional_t<std::is_void_v<::foundation::linear::once_result_t<Body>>, OwnedThread,
                       ValueThread<::foundation::core::body_value_t<::foundation::linear::once_result_t<Body>>>>;

namespace detail {

// The door of the two mints to the private constructor of an OwnedThread.
// Only the mints call it, with a body that their gates admitted.
struct owned_thread_door {
    // An owner that holds no thread, as the source of a move is.  An
    // OwnerThread starts empty with it.
    [[nodiscard]] static OwnedThread empty() noexcept { return OwnedThread{nullptr, ::foundation::os::ForkEpoch{0}}; }

    // The owner of the thread of a frame that no block of the heap holds (PlacedFrame).
    [[nodiscard]] static OwnedThread own_part(owned_part_& part, ::foundation::os::ForkEpoch epoch) noexcept {
        return OwnedThread{__builtin_addressof(part), epoch};
    }

    // The owner of the class that the mint gives for Body, from the thread of Body.
    template <typename Body>
    [[nodiscard]] static owned_thread_t<Body> name_value(OwnedThread&& thread) noexcept {
        return owned_thread_t<Body>{std::move(thread)};
    }

    // Ends the frame of a thread that did not start at the end of the scope, so the
    // result of the scope has the body before the frame ends.
    template <typename Frame>
    class FrameEnd final {
    public:
        explicit FrameEnd(Frame* frame) noexcept : frame_{frame} {}
        FrameEnd(FrameEnd const&) = delete("a frame ends one time");
        FrameEnd& operator=(FrameEnd const&) = delete("a frame ends one time");
        ~FrameEnd() { Frame::end(*frame_); }

    private:
        Frame* const frame_ = nullptr;
    };

    // The refusal of a start whose body no frame holds yet (the errors).
    template <typename Body>
    [[nodiscard]] static ::foundation::core::Result<OwnedThread, start_error_t<Body>>
    refuse_(::foundation::os::Errno error, Body&& body) noexcept {
        if constexpr (holds_linear_part_<Body>) {
            return ::foundation::core::err(
                RefusedStart<Body>{error, ::foundation::core::Record<Body>{static_cast<Body&&>(body)}});
        } else {
            static_cast<void>(body);
            return ::foundation::core::err(error);
        }
    }

    // Arms the epoch of a fork, moves the body into a frame, and starts the
    // thread of the frame (the frame, the fork).  A refused arm, a refused frame
    // and a refused start give back a body that holds a linear value, and end each
    // other body (the errors).  The mint passes the allocation token of its context.
    // The take of the frame asks for it, and the frame keeps it for the post of the
    // join.  Complexity: one arm, one allocation and one start.
    template <typename Body>
    [[nodiscard]] static ::foundation::core::Result<OwnedThread, start_error_t<Body>>
    start(::foundation::core::Alloc alloc, ThreadOptions const& options, Body&& body) noexcept {
        using Frame = owned_frame_<Body>;
        using Started = ::foundation::core::Result<OwnedThread, start_error_t<Body>>;
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const armed =
            ::foundation::os::arm_fork_epoch();
        if (armed.is_err()) [[unlikely]] {
            return refuse_<Body>(armed.err().value_or(::foundation::os::Errno::enomem), static_cast<Body&&>(body));
        }
        ::foundation::os::ForkEpoch const epoch = ::foundation::os::current_fork_epoch();
        Frame* const storage =
            ::foundation::core::detail::try_take_storage_<typename Frame::state::facts>(alloc).value_or(nullptr);
        if (storage == nullptr) [[unlikely]] {
            return refuse_<Body>(::foundation::os::Errno::enomem, static_cast<Body&&>(body));
        }
        Frame* const frame = ::new(storage) Frame{alloc, static_cast<Body&&>(body), options.name};
        // The owner holds the address of the frame, so the match reads a
        // named Result, and each arm builds the result of the mint.  An arm
        // reaches the body through the frame, so the match takes the value
        // out of the Result and lends no reference into it.
        ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> started =
            Frame::start_thread(*frame, options);
        return static_cast<::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>&&>(started)
            .match(
                [frame, epoch](::foundation::core::Unit) noexcept -> Started {
                    return OwnedThread{&Frame::part_of(*frame), epoch};
                },
                [frame](::foundation::os::Errno error) noexcept -> Started {
                    FrameEnd<Frame> const frame_end{frame};
                    if constexpr (holds_linear_part_<Body>) {
                        return ::foundation::core::err(RefusedStart<Body>{
                            error, ::foundation::core::Record<Body>{Frame::take_unrun_body(*frame)}});
                    } else {
                        return ::foundation::core::err(error);
                    }
                });
    }
};

}  // namespace detail

// The policy of a body of an owned thread, and of the own captures of a body
// of mint_owner_thread (foundation/Closure.h): the body runs past the end of
// the frame of the call, so it holds no borrow of an object that ends, and no
// capture names an object of the caller.  It can hold the Ref of an object of the
// process that no thread writes, or that two threads can write.  The body of
// mint_owner_thread also gets its owner as a parameter, which no check of the
// captures reads.
inline constexpr ::foundation::closure::DoorPolicy escaping_body_policy{
    ::foundation::closure::Crossing::Escapes, ::foundation::closure::QttGrade::One,
    ::foundation::closure::BodyStores::ReachesNoCaller};

// Starts one thread with the options, which runs the body, and gives its
// owner (the gate, the errors, the value of a body).  Complexity: one allocation
// and one start.
template <typename Ctx, typename Body>
    requires CanMintOwnedThread<Ctx, Body>
[[nodiscard]] ::foundation::core::Result<owned_thread_t<Body>, start_error_t<Body>>
mint_owned_thread(Ctx const& ctx, ThreadOptions const& options, Body body) noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, escaping_body_policy, "mint_owned_thread");
    static_assert(verdict.is_admitted(), verdict);
    return detail::owned_thread_door::start(
               ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx), options,
               static_cast<Body&&>(body))
        .map(
            [](OwnedThread thread) noexcept { return detail::owned_thread_door::name_value<Body>(std::move(thread)); });
}

namespace detail {

// The last data member of the class, or a null reflection for a class with
// no data member.  Complexity: linear in the bases and the members.
[[nodiscard]] consteval std::meta::info last_data_member_(std::meta::info owner) {
    std::meta::info last{};
    for (::foundation::reflect::TypeNode const& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{owner, true})) {
        if (part.member != std::meta::info{}) last = part.member;
    }
    return last;
}

// The count of the data members of the type in the class and in its bases.
// Complexity: linear in the bases and the members of the walk.
[[nodiscard]] consteval std::size_t count_members_of_type_(std::meta::info owner, std::meta::info member_type) {
    std::size_t count = 0;
    for (::foundation::reflect::TypeNode const& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{owner, true})) {
        if (part.member == std::meta::info{}) {
            count += count_members_of_type_(part.type, member_type);
        } else if (std::meta::dealias(std::meta::type_of(part.member)) == member_type) {
            ++count;
        }
    }
    return count;
}

// True when Member points at the last data member of Owner, an
// OwnerThread<Owner> (the thread of an owner).
//
// A pointer to a data member of the type OwnerThread<Owner> names a member
// of Owner or of one of its bases.  So when the class and its bases hold one
// such member, and it is the last data member of Owner, Member points at it,
// and the check needs no splice of the member.
template <typename Owner, auto Member>
[[nodiscard]] consteval bool is_last_owner_thread_member_() {
    std::meta::info const thread_type = ^^OwnerThread<Owner>;
    std::meta::info const last = last_data_member_(^^Owner);
    return __is_same(decltype(Member), OwnerThread<Owner> Owner::*) && last != std::meta::info{}
        && std::meta::dealias(std::meta::type_of(last)) == thread_type
        && count_members_of_type_(^^Owner, thread_type) == 1;
}

// True when no destructor body of Owner runs before its members end: the
// destructor is implicit or defaulted (the thread of an owner).
template <typename Owner>
[[nodiscard]] consteval bool ends_with_its_members_() {
    constexpr std::meta::info destructor = ^^Owner::~Owner;
    return !std::meta::is_user_provided(destructor) || std::meta::is_defaulted(destructor);
}

// The first data member of the owner, in the order of the declarations, that
// two threads cannot write at the same time: a reference, a const member that
// is not Shareable, or a member that is not Synchronized (the shared write of
// foundation/Transfer.h).  The owner itself when no member refuses, as when a
// base refuses.  Complexity: linear in the members, and the walk of each one.
[[nodiscard]] consteval std::meta::info first_unsynchronized_member_(std::meta::info owner) {
    for (::foundation::reflect::TypeNode const& part :
         ::foundation::reflect::member_components_of(::foundation::reflect::TypeNode{owner, true})) {
        // A node of a base names no member.
        if (part.member == std::meta::info{}) continue;
        if (!part.is_held_by_value) return part.member;
        const bool holds = part.was_const
                             ? ::foundation::transfer::holds(part.type, ::foundation::transfer::Property::Share)
                             : ::foundation::transfer::is_synchronized(part.type);
        if (!holds) return part.member;
    }
    return owner;
}

}  // namespace detail

// An owner that stays in place: it has no copy and no move, so a pointer to
// it stays valid while it lives (the thread of an owner).
template <typename Owner>
concept StaysInPlace = !__is_constructible(Owner, Owner const&) && !__is_constructible(Owner, Owner&&)
                    && !__is_assignable(Owner&, Owner const&) && !__is_assignable(Owner&, Owner&&);

// A body of the thread of an owner: it runs as an rvalue, takes the owner,
// gives nothing and does not throw.  The once door calls the body as an
// rvalue (the frame).
template <typename Body, typename Owner>
concept OwnerThreadBody =
    __is_object(Body) && !__is_const(Body) && __is_nothrow_constructible(Body, Body&&)
    && __is_nothrow_destructible(Body) && __is_nothrow_invocable(Body&&, Owner&)
    && requires(Body&& body, Owner& owner) { requires __is_same(decltype(static_cast<Body&&>(body)(owner)), void); };

namespace detail {

// The body of the frame of the thread of an owner: the address of the owner
// and the body.  The frame calls it one time as an rvalue, and it gives the
// owner to the body through the once door.  A refused start gives back its
// body (the errors).
template <typename Owner, typename Body>
struct owner_body_ {
    Owner* owner = nullptr;
    // A body need not have a default state, so the mint gives this member
    // its value, as the frame gives the body of a frame its value.
    Body body;

    void operator()() && noexcept {
        Body moved{static_cast<Body&&>(body)};
        ::foundation::linear::call_once(static_cast<Body&&>(moved), *owner);
    }
};

}  // namespace detail

// The fit of mint_owner_thread (the thread of an owner): a context that
// starts threads and allocates, the last member of the owner for its
// thread, a stop hook of the owner that takes no argument, gives nothing and
// does not throw, an owner whose destructor is defaulted and that stays in
// place, and a body that takes the owner.
template <auto Member, auto Hook, typename Ctx, typename Owner, typename Body>
concept CanMintOwnerThread =
    CtxStartsThreads<Ctx> && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Alloc>
    && detail::is_last_owner_thread_member_<Owner, Member>() && __is_same(decltype(Hook), void (Owner::*)() noexcept)
    && detail::ends_with_its_members_<Owner>() && StaysInPlace<Owner> && OwnerThreadBody<Body, Owner>;

// The owner of the thread of an owner (the thread of an owner).  It is the
// last data member of Owner, and only mint_owner_thread gives it a thread.
// Its end calls the stop hook of the owner and joins, so the thread ends
// while each other member of the owner is alive.
//
// It reaches the owner through a plain pointer that only the mint sets.  The
// pointer is valid only because the mint asks StaysInPlace<Owner>: an owner
// with no copy and no move keeps its address for its whole life, and the
// OwnerThread ends with it.  A gate that drops StaysInPlace would let the
// pointer name the source of a move.
//
// The pointer names the object that holds the OwnerThread, so the
// OwnerThread moves and is read exactly as its owner is, and it states
// by_arguments{} (foundation/Transfer.h).
template <typename Owner>
class[[= ::foundation::transfer::by_arguments{}]] OwnerThread final {
public:
    OwnerThread() noexcept = default;
    OwnerThread(OwnerThread const&) = delete("the thread borrows its owner at one address");
    OwnerThread& operator=(OwnerThread const&) = delete("the thread borrows its owner at one address");
    OwnerThread(OwnerThread&&) = delete("the thread borrows its owner at one address");
    OwnerThread& operator=(OwnerThread&&) = delete("the thread borrows its owner at one address");

    ~OwnerThread() { stop_and_join(); }

    // Calls the stop hook of the owner and joins the thread, when the
    // OwnerThread holds one.  It is empty after the call.  In a child of a
    // fork the thread runs only in the parent, so the call runs no stop and
    // ends the owner of the thread with no join (the fork).
    void stop_and_join() noexcept {
        if (!thread_.holds_thread()) return;
        if (!thread_.holds_running_thread()) [[unlikely]] {
            OwnedThread const of_parent{std::move(thread_)};
            return;
        }
        (owner_->*stop_)();
        OwnedThread taken{std::move(thread_)};
        std::move(taken).join();
    }

    // True when the OwnerThread holds a thread that it has not joined.
    [[nodiscard]] bool holds_thread() const noexcept { return thread_.holds_thread(); }

    // True when that thread runs in the calling process, and not in the parent of a
    // fork (the fork).
    [[nodiscard]] bool holds_running_thread() const noexcept { return thread_.holds_running_thread(); }

    // The proof that no thread of the owner runs (the quiescence of an
    // owner), for a reset of a part of the owner that the
    // thread reads.  Take it before the first mint or after stop_and_join.  A
    // call while the OwnerThread holds a thread ends the process, and so does
    // an owner that does not hold this OwnerThread.  The definition follows
    // the door.
    [[nodiscard]] QuiescenceProof<Owner> quiescence(Owner const& owner CRUCIBLE_LIFETIMEBOUND) const noexcept;
    void quiescence(Owner const&&) const =
        delete("the proof borrows the owner, and a temporary owner ends with the full expression");

private:
    friend struct detail::owner_thread_door;

    // The owner and its stop hook.  The mint sets the two before it keeps
    // a thread, so each is set while thread_ holds one.  The owner stays in
    // place, so the pointer stays valid while the owner lives.
    Owner* owner_ = nullptr;
    void (Owner::*stop_)() noexcept = nullptr;
    // The last member, so it joins first.  An empty owner holds no thread.
    OwnedThread thread_{detail::owned_thread_door::empty()};
};

namespace detail {

// The door of mint_owner_thread to the private members of an OwnerThread, and
// the one door to a proof of quiescence (the quiescence of an owner).
struct owner_thread_door {
    template <typename Owner>
    static void keep(OwnerThread<Owner>& slot, Owner& owner, void (Owner::*stop)() noexcept,
                     OwnedThread thread) noexcept {
        slot.owner_ = __builtin_addressof(owner);
        slot.stop_ = stop;
        slot.thread_.adopt_(std::move(thread));
    }

    // The proof of the owner of the slot.  The OwnerThread calls it while it
    // holds no thread, and the slot lies inside the owner.
    template <typename Owner>
    [[nodiscard]] static QuiescenceProof<Owner> prove_quiescence(Owner const& owner CRUCIBLE_LIFETIMEBOUND,
                                                                 OwnerThread<Owner> const& slot) noexcept {
        // The proof does not move, so the check reads a proof of its own,
        // and the return builds the proof in the place of the caller.
        if (!QuiescenceProof<Owner>{owner, slot}.holds_part(slot)) [[unlikely]] {
            ::foundation::core::fatal("OwnerThread: a proof of quiescence of an owner that does not hold the "
                                      "OwnerThread.  Give the owner whose member the OwnerThread is");
        }
        return QuiescenceProof<Owner>{owner, slot};
    }
    template <typename Owner>
    static void prove_quiescence(Owner const&&, OwnerThread<Owner> const&) =
        delete("the proof borrows the owner, and a temporary owner ends with the full expression");
};

}  // namespace detail

template <class Owner>
bool QuiescenceProof<Owner>::is_quiescent() const noexcept {
    return !slot_->holds_thread();
}

template <typename Owner>
QuiescenceProof<Owner> OwnerThread<Owner>::quiescence(Owner const& owner CRUCIBLE_LIFETIMEBOUND) const noexcept {
    if (thread_.holds_thread()) [[unlikely]] {
        ::foundation::core::fatal("OwnerThread: a proof of quiescence while the thread of the owner runs.  Call "
                                  "stop_and_join first");
    }
    return detail::owner_thread_door::prove_quiescence(owner, *this);
}

namespace detail {

// The frame of the thread of an owner, as a member of that owner, such as the seat of a parked
// thread (fixy/os/ParkedThreads.h).  An owner that starts a thread again and again takes no
// block of the heap with it, and neither the start nor the join gives one back.  So a join on
// a thread with no heap leaves that thread with none.  The member stands before the
// OwnerThread, so it lives while the thread runs.
class PlacedFrame final : ::foundation::Pinned<PlacedFrame> {
public:
    PlacedFrame() noexcept = default;

private:
    friend struct placed_thread_door;

    static void run(PlacedFrame& frame) noexcept {
        frame.body_();
        frame.part_.has_ended.store_release(true);
    }
    static void join(PlacedFrame& frame) noexcept { join_thread_task(frame.part_.task, *frame.alloc_); }

    ::foundation::core::ErasedCall body_{};
    // The tag of the owner, for the post of the join, as in the frame of an OwnedThread.  The
    // start sets it before a thread can end.
    ::foundation::core::Alloc const* alloc_ = nullptr;
    owned_part_ part_{};
};

// The door of a PlacedFrame.
struct placed_thread_door {
    // Starts the thread of the owner in the frame, and keeps it in the member.  The body calls
    // a part of the owner, and the name and the tag live as long as the owner.  The caller is
    // a part of the base, and it holds the gates of mint_owner_thread itself.  Complexity: one
    // arm and one start, and no allocation.
    template <auto Member, auto Hook, typename Owner>
    [[nodiscard]] static ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    start(PlacedFrame& frame, ::foundation::core::Alloc const& alloc, ThreadOptions const& options,
          ThreadName const& name, Owner& owner, ::foundation::core::ErasedCall body) noexcept {
        OwnerThread<Owner>& slot = owner.*Member;
        CRUCIBLE_FATAL_INVARIANT(!slot.holds_thread());
        CRUCIBLE_TRY(armed, ::foundation::os::arm_fork_epoch());
        static_cast<void>(armed);
        ::foundation::os::ForkEpoch const epoch = ::foundation::os::current_fork_epoch();
        frame.body_ = body;
        frame.alloc_ = __builtin_addressof(alloc);
        frame.part_.join_and_end = ::foundation::core::ErasedCall::of<&PlacedFrame::join>(frame);
        frame.part_.has_ended.store_release(false);
        frame.part_.task.work = ::foundation::core::ErasedCall::of<&PlacedFrame::run>(frame);
        frame.part_.task.name = __builtin_addressof(name);
        frame.part_.task.own_cpus = ::foundation::algebra::lattices::AffinityMask{};
        CRUCIBLE_TRY(started, start_thread_task(frame.part_.task, options));
        owner_thread_door::keep(slot, owner, Hook, owned_thread_door::own_part(frame.part_, epoch));
        return started;
    }
};

}  // namespace detail

// Starts one thread with the options, which runs body(owner), and keeps its
// owner in the member of the owner (the thread of an owner).  A start that
// fails is the error, and then the member stays empty.  Complexity: one
// allocation and one start.
template <auto Member, auto Hook, typename Ctx, typename Owner, typename Body>
    requires CanMintOwnerThread<Member, Hook, Ctx, Owner, Body>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, start_error_t<Body>>
mint_owner_thread(Ctx const& ctx, ThreadOptions const& options, Owner& owner, Body body) noexcept {
    constexpr ::foundation::closure::ClosureVerdict verdict =
        ::foundation::closure::check_closure(^^Body, escaping_body_policy, "mint_owner_thread");
    static_assert(verdict.is_admitted(), verdict);
    // The body writes the owner while the thread that starts it runs on (the
    // thread of an owner).  The three messages give the rule, the owner and
    // its first member that two threads cannot write.
    if constexpr (!::foundation::transfer::Synchronized<Owner>) {
        static_assert(::foundation::transfer::Synchronized<Owner>,
                      "mint_owner_thread: the thread writes its owner while the thread that starts it runs on, so two "
                      "threads write the owner at the same time, and the owner is not Synchronized "
                      "(foundation/Transfer.h).  Keep thread_ and each plain part of the owner private, make each "
                      "part that the two threads write an Atomic or a channel, and state synchronized{} with its "
                      "reason.  The next two messages name the owner and its first member that two threads cannot "
                      "write");
        static_assert(::foundation::transfer::Synchronized<Owner>, std::meta::display_string_of(^^Owner));
        static_assert(::foundation::transfer::Synchronized<Owner>,
                      std::meta::display_string_of(detail::first_unsynchronized_member_(^^Owner)));
        // The refusal stops here, so the build gives only the three reasons.
        return ::foundation::core::Unit{};
    } else {
        OwnerThread<Owner>& slot = owner.*Member;
        CRUCIBLE_PRE(!slot.holds_thread());
        using Held = detail::owner_body_<Owner, Body>;
        // The start keeps a test and an expect.  The error of the start names
        // the inner body, so the refusal branch builds the refusal again for
        // the body of the caller, and gives that body back when it holds a
        // linear part.
        ::foundation::core::Result<OwnedThread, start_error_t<Held>> started = detail::owned_thread_door::start(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx), options,
            Held{__builtin_addressof(owner), static_cast<Body&&>(body)});
        if (started.is_err()) {
            if constexpr (detail::holds_linear_part_<Body>) {
                RefusedStart<Held> refusal = std::move(started).err().expect("a refused start holds its body");
                auto [held] = std::move(refusal.parts);
                return ::foundation::core::err(
                    RefusedStart<Body>{refusal.error, ::foundation::core::Record<Body>{std::move(held.body)}});
            } else {
                return ::foundation::core::err(std::move(started).err().expect("a refused start holds its error"));
            }
        }
        detail::owner_thread_door::keep(slot, owner, Hook,
                                        std::move(started).expect("a start that is no error holds its owner"));
        return ::foundation::core::Unit{};
    }
}
}  // namespace fixy::thread
