#pragma once

// Whose turn it is on the seat of a parked thread (fixy/os/ParkedThreads.h): the call that
// gives the thread a body, or the thread.
//
//   turns.try_claim()          the right to the seat, for a call.  False when a call or a
//                              thread that ends holds it
//   turns.claim(spin)          the same right for the end of the owner, which waits for it
//   turns.has_no_thread_left() the holder: the thread ended itself, and it waits for a join
//   turns.begin_thread()       the holder, before the start of a thread for the seat
//   turns.give_body()          the holder, after it wrote the body: the turn of the thread
//   turns.give_back()          the holder, after the end of the body
//   turns.wait_for_turn(spin, keep)
//                              the thread: a body, or the end of its life
//   turns.end_body(next)       the thread, after the body: it waits for the next one, or it
//                              ends
//   turns.ask_to_leave()       the owner at its end, and the stop of a join
//
// Two words
//   The state says what the thread does, and the thread sleeps on it.  The right says who can
//   change the thread of the seat.  Only its holder gives a body, joins the thread and starts
//   a new one.  A thread that got no body for the time keep ends itself.  It takes the right
//   first.  So no call gives a body to a thread that is about to end, and a call that holds
//   the right keeps the thread alive with no wake of it.
//
//   A call takes the right to each of its seats before it gives the first body.  So each
//   thread that it counted on is there when the bodies start.
//
// Order
//   Each change of the state and of the right has acquire and release order.  So the body
//   that the holder writes reaches the thread with the state called.  The writes of the
//   thread before the end of its body reach the next holder: the call counts the bodies in a
//   word of its own, and give_back() follows that count.
//
//   end_body() comes before the count of the call, because the holder can give the next body
//   right after the count.  ask_to_leave() can meet each other step.  It wins over a wait,
//   and a thread that ends itself at that moment leaves the word as it is.
//
// This header is in the layer X3_os of utils/rule-table.txt.

#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/os/SleeperWait.h>
#include <foundation/os/SleeperWord.h>

#include <cstdint>

namespace fixy::thread {

// What a parked thread does next.
enum class SeatTurn : std::uint8_t {
    // It runs the body that a call gave.
    body,
    // It ends, and the party that asked for it joins it.
    leave,
    // It ends itself, because no call came in its time.  It holds the right to its seat, and
    // it gives the right back as its last act on the seat.
    retire,
};

class[[= ::foundation::transfer::synchronized{}]] SeatTurns final : ::foundation::Pinned<SeatTurns> {
public:
    SeatTurns() noexcept = default;

    // Complexity: one compare-and-swap.
    [[nodiscard]] bool try_claim() noexcept { return right_.swap_from<Right::free>(Right::held) == Right::free; }

    // Waits for the right: the spin, and then sleeps.  No call runs at the end of the owner, so
    // only a thread that ends can hold the right, for the time of a join.
    template <typename Spin>
    void claim(Spin const& spin) noexcept {
        while (!try_claim()) {
            ::foundation::os::wait_until_ended(right_, spin, []() noexcept {
                return ::foundation::os::KeepsOutbox{"the holder of the right waits for nothing of this thread"};
            });
        }
    }

    [[nodiscard]] bool has_no_thread_left() const noexcept { return state_.holds<State::over>(); }

    void begin_thread() noexcept { state_.restart(State::idle); }

    // Complexity: one exchange, and one system call for a thread that sleeps.
    void give_body() noexcept { state_.change_to<State::called>(); }

    // Complexity: one exchange, and one system call when the end of the owner sleeps for it.
    void give_back() noexcept { right_.change_to<Right::free>(); }

    // Waits for the next turn: the spin, and then sleeps.  A sleep of the whole time keep with
    // no call ends the thread, unless a call holds the seat at that moment.  Complexity: the
    // spin, and then one system call for each sleep.
    template <typename Spin>
    [[nodiscard]] SeatTurn wait_for_turn(Spin const& spin, ::foundation::os::SleepMilliseconds keep) noexcept {
        for (;;) {
            ::foundation::os::WaitOutcome const outcome =
                ::foundation::os::wait_until_ended_at_most(state_, spin, keep, []() noexcept {
                    return ::foundation::os::KeepsOutbox{"a parked thread holds no heap"};
                });
            if (outcome == ::foundation::os::WaitOutcome::held)
                return state_.holds<State::called>() ? SeatTurn::body : SeatTurn::leave;
            if (try_end_()) return SeatTurn::retire;
            // A call holds the seat, so its body or its end comes next.
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    // The thread waits for its next body, or it ends.  The caller is the thread, and it counts
    // the end of its body after this call.
    void end_body(SeatTurn next) noexcept { state_.restart(next == SeatTurn::body ? State::idle : State::over); }

    // Complexity: that of give_body().
    void ask_to_leave() noexcept { state_.change_to<State::leave>(); }

private:
    enum class State : std::uint32_t {
        // The seat has no thread, or its thread has no body.
        idle[[= ::foundation::os::waited_on{}]],
        // A call gave the thread a body.
        called[[= ::foundation::os::ends_waits{}]],
        // The thread has to end.
        leave[[= ::foundation::os::ends_waits{}]],
        // The thread ended itself or is about to, and nobody joined it.
        over[[= ::foundation::os::ends_waits{}]],
    };
    enum class Right : std::uint32_t {
        free[[= ::foundation::os::ends_waits{}]],
        held[[= ::foundation::os::waited_on{}]],
    };

    // The step of a thread that ends itself, which then holds the right.  False when a call
    // holds the seat.
    [[nodiscard]] bool try_end_() noexcept {
        if (!try_claim()) return false;
        // The owner can ask the thread to leave at the same time, and the word then stays.
        static_cast<void>(state_.try_take_over(State::idle, State::over));
        return true;
    }

    ::foundation::os::SleeperWord<State> state_{State::idle};
    ::foundation::os::SleeperWord<Right> right_{Right::free};
};

}  // namespace fixy::thread
