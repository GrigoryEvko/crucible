#pragma once

// The gate between one owner thread, which uses some state on its hot path, and a second
// thread that takes that state over while the owner stands still.
//
//   RecallGate<Light, Spread>
//                       the two marks of the gate.  The state stands beside it
//   gate.own(body)      the owner: runs body with the state.  False during a recall,
//                       and body did not run
//   gate.own_unless(has_news, body)
//                       the same for an owner that another word tells of a recall.  It reads
//                       that word in place of the gate.  False when the word has news, and
//                       body did not run
//   gate.take_back()    the owner: takes the gate back from a recall whose body does not run yet
//   gate.is_closed()    true while the body of a recall runs or can still run, for an owner that
//                       waits for its end
//   gate.recall(barrier, body)
//                       a second thread: runs body with the state while the owner is
//                       out.  False when the owner is inside own, or when another
//                       recall runs, and body did not run
//   gate.try_close()    the first step of a recall alone: a ClosedGate, or no value when
//                       another recall runs.  Then the caller runs one barrier for all
//                       the gates that it closed
//   std::move(closed).recall(body)
//                       the last step: runs body as recall does, and opens the gate.  A
//                       ClosedGate that ends with no recall opens its gate too
//   gate.open_after_fork()
//                       opens the gate in a child of fork()
//   gate.forget_recall_after_fork()
//                       ends a recall of the parent, for the owner that lives on in the child, before
//                       a thread of the child recalls
//
// Why
//   The owner pays two stores and one load for each use, with no locked instruction.  A
//   locked instruction waits until each store before it left the store queue, and behind
//   a row of stores to lines of another core that takes more than a thousand cycles.
//
// Protocol
//   The recall closes the gate, runs a barrier on each thread of the process, and reads
//   whether the owner is inside.  The owner marks that it is inside before it reads
//   whether the gate is closed.  So at least one of the two sees the other
//   (fixy/concurrent/AsymmetricFence.h): the recall sees the mark and leaves the state
//   alone, or the owner sees the closed gate and touches nothing.  When both see each
//   other, nothing happens.
//
//   So a recall waits for nobody.  An owner that lost its CPU inside makes it fail, and
//   the caller tries again at a later time.  An owner that sleeps outside, or that
//   ended, runs no code for it.
//
//   The barrier takes much longer than most bodies.  So an owner that finds the gate closed
//   and cannot do without the state takes the gate back while the recall waits for its
//   barrier, and the recall then runs no body.  Such an owner waits only for a body that runs.
//
// State
//   The state can be plain.  The owner leaves with a release store, and the recall
//   acquires that store before it reads the state.  The recall opens the gate with a
//   release store, and the owner acquires it before its next use.  So each of the two
//   sees each write of the other.
//
// Fence
//   Light::run() is the side of the owner, and barrier is the side of the recall.  With
//   CompilerBarrier, the owner runs only a barrier of the compiler, and barrier must
//   return after each running thread of the process passed a full barrier, as
//   ProcessBarrier::run does (foundation/os/ProcessBarrier.h).  On a host that refuses
//   it, a caller gives a Light with a fence of the processor and a barrier of the same
//   kind, or it recalls nothing.  No type proves that the caller of try_close ran the
//   barrier before the last step.
//
// Fork
//   The constructor is constexpr and the two marks of an open gate are zero, so a
//   constinit gate works before main.  A child of fork() finds the marks as they stood in
//   its parent.  Its one thread can find a gate that a lost thread closed, and nobody
//   would open it.  open_after_fork does that.  The state behind the gate can then stand
//   in the middle of a change, so the repair of the child also makes the state good.
//
// Limits
//   One thread at a time is the owner.  A body of own does not call own of the same
//   gate, and neither does a signal handler that can run inside it: the inner call would
//   end the mark of the outer one.

#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace foundation::core {

// The side of the owner when the recall runs a barrier on each thread of the process.
struct CompilerBarrier final {
    CRUCIBLE_INLINE static void run() noexcept { __atomic_signal_fence(__ATOMIC_SEQ_CST); }
};

// The side of the owner in the fence of a recall.
template <class Light>
concept RecallLight = requires {
    { Light::run() } noexcept -> std::same_as<void>;
};

// A body that takes nothing, gives nothing and throws nothing: the barrier of a recall,
// and the use of the state behind a gate.
template <class Body>
concept GateBody =
    ::foundation::linear::LentNothrowCall<Body&> && std::is_void_v<::foundation::linear::lent_result_t<Body&>>;
template <class Barrier>
concept RecallBarrier = GateBody<Barrier const>;

// A question about a word that tells of a recall (own_unless).
template <class Question>
concept GateQuestion = ::foundation::linear::LentNothrowCall<Question&>
                    && std::same_as<::foundation::linear::lent_result_t<Question&>, bool>;

// The place of the two marks in memory: side by side, or each on a cache line of its own,
// for an owner whose lines a second thread writes all the time.
enum class SlotSpread : std::uint8_t {
    together,
    a_line_each,
};

namespace detail {

template <class T, SlotSpread Spread>
struct SpreadCell final {
    Atomic<T> value{};
};
template <class T>
struct alignas(64) SpreadCell<T, SlotSpread::a_line_each> final {
    Atomic<T> value{};
};

}  // namespace detail

template <RecallLight Light = CompilerBarrier, SlotSpread Spread = SlotSpread::together>
class RecallGate;

// A gate that a recall closed, before its barrier.  It holds the one right to the last
// step, and it opens the gate when it ends.  The gate outlives it.
template <class Gate>
class [[nodiscard]] ClosedGate final {
public:
    ClosedGate(ClosedGate const&) = delete("one recall opens its gate one time");
    ClosedGate& operator=(ClosedGate const&) = delete("one recall opens its gate one time");
    ClosedGate(ClosedGate&& other) noexcept : gate_{other.gate_} { other.gate_ = nullptr; }
    ClosedGate& operator=(ClosedGate&&) = delete("a closed gate keeps its gate for its life");
    ~ClosedGate() {
        if (gate_ != nullptr) gate_->open_();
    }

    // Runs body when the owner is out, and then opens the gate.  The caller ran a barrier
    // on each thread of the process after the close.  False when the owner is inside, and
    // body did not run.  A closed gate that moved holds no gate, so it gives false.
    // Complexity: one load, one store and the cost of body.
    template <GateBody Body>
    [[nodiscard]] bool recall(Body&& body) && noexcept {
        if (gate_ == nullptr) return false;
        bool const has_run = gate_->run_and_open_(body);
        gate_ = nullptr;
        return has_run;
    }

private:
    friend Gate;
    explicit ClosedGate(Gate& gate) noexcept : gate_{__builtin_addressof(gate)} {}

    // Null after a move or after the last step.
    Gate* gate_;
};

template <RecallLight Light, SlotSpread Spread>
class RecallGate final : public ::foundation::Pinned<RecallGate<Light, Spread>> {
public:
    using Closed = ClosedGate<RecallGate>;

    constexpr RecallGate() noexcept = default;

    // Complexity: one load, two stores and the cost of body.
    template <GateBody Body>
    [[nodiscard]] CRUCIBLE_INLINE bool own(Body&& body) noexcept {
        inside_.value.store_release(1);
        Light::run();
        bool const is_open = !keeps_owner_out_(closed_.value.load_acquire());
        if (is_open) [[likely]]
            ::foundation::linear::call_lent(body);
        inside_.value.store_release(0);
        return is_open;
    }

    // The same for an owner that another word tells of a recall.  has_news reads that word behind
    // the mark of the owner, in place of the gate.  With news, body does not run and the result
    // is false.  The owner then learns the word inside own, and it tries again.
    // Such an owner needs two rules of each thread that recalls:
    //   1. It changes the word before it closes the gate.
    //   2. The body of its recall first asks if the owner learned that change, and then it leaves
    //      the state alone.  So the owner tells what it learned, in an atomic word that it
    //      stores inside own.  An answer from before the close can be old: the owner can learn
    //      the change after it, and it does not read the gate from then on.
    // Complexity: two stores and the cost of has_news and of body.
    template <GateQuestion Question, GateBody Body>
    [[nodiscard]] CRUCIBLE_INLINE bool own_unless(Question&& has_news, Body&& body) noexcept {
        inside_.value.store_release(1);
        Light::run();
        // Each way out ends the mark itself, so the usual one keeps no answer in a register.
        if (::foundation::linear::call_lent(has_news)) [[unlikely]] {
            inside_.value.store_release(0);
            return false;
        }
        ::foundation::linear::call_lent(body);
        inside_.value.store_release(0);
        return true;
    }

    // Takes the gate back from a recall whose body does not run yet, so own runs next, and that
    // recall runs no body.  The owner thus never waits for a barrier.  False when the body of a
    // recall runs, and when the gate is open.  Only the owner calls it, outside of own.
    // Complexity: one compare-and-swap.
    [[nodiscard]] bool take_back() noexcept { return closed_.value.cas_acq_rel(kClosed, kTakenBack).is_ok(); }

    // True while the body of a recall runs or can still run.  The answer can be old at once, so
    // an owner that waits for the end of a body calls own again after it.  Complexity: one load.
    [[nodiscard]] bool is_closed() const noexcept { return keeps_owner_out_(closed_.value.load_acquire()); }

    // Complexity: one exchange, one barrier and the cost of body.
    template <RecallBarrier Barrier, GateBody Body>
    [[nodiscard]] bool recall(Barrier const& barrier, Body&& body) noexcept {
        if (!has_closed_()) return false;
        ::foundation::linear::call_lent(barrier);
        return run_and_open_(body);
    }

    [[nodiscard]] Option<Closed> try_close() noexcept {
        if (!has_closed_()) return none;
        return Option<Closed>::some(Closed{*this});
    }

    // Opens the gate in a child of fork() with one thread, whatever thread of the parent
    // held it (fork).  No thread uses the gate during the call.
    void open_after_fork() noexcept {
        inside_.value.store_release(0);
        open_();
    }

    // Ends a recall of the parent of a fork, and is true when its body can have run.  The owner
    // calls it in the child, also inside of own, and it repairs the state after it.  No thread of the
    // child recalls before the end of that repair, because the gate is open from this call on.
    // Complexity: one exchange.
    [[nodiscard]] bool forget_recall_after_fork() noexcept { return closed_.value.exchange_acq_rel(kOpen) == kRuns; }

private:
    friend Closed;

    // The mark of the recalls.  Each mark from kClosed on keeps the owner out, so the owner tests it with
    // one compare.  Only the recall that closed the gate moves it to kOpen or to kRuns, and only the owner
    // moves it to kTakenBack.  In that state the gate still belongs to the recall, so no other one can
    // close it before the first one saw the change.
    static constexpr std::uint32_t kOpen = 0;
    static constexpr std::uint32_t kTakenBack = 1;
    static constexpr std::uint32_t kClosed = 2;
    static constexpr std::uint32_t kRuns = 3;
    [[nodiscard]] static constexpr bool keeps_owner_out_(std::uint32_t mark) noexcept { return mark >= kClosed; }

    [[nodiscard]] bool has_closed_() noexcept { return closed_.value.cas_acq_rel(kOpen, kClosed).is_ok(); }
    [[nodiscard]] bool is_owner_out_() const noexcept { return inside_.value.load_acquire() == 0; }
    void open_() noexcept { closed_.value.store_release(kOpen); }

    // The last step of the recall that closed the gate, behind its barrier.
    template <GateBody Body>
    [[nodiscard]] bool run_and_open_(Body&& body) noexcept {
        bool const has_run = is_owner_out_() && closed_.value.cas_acq_rel(kClosed, kRuns).is_ok();
        if (has_run) ::foundation::linear::call_lent(body);
        open_();
        return has_run;
    }

    // One while the owner is inside, and the mark of the recalls.
    detail::SpreadCell<std::uint32_t, Spread> inside_{};
    detail::SpreadCell<std::uint32_t, Spread> closed_{};
};

}  // namespace foundation::core
