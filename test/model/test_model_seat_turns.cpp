// The turns of a call and of a parked thread on one seat, in each execution of some small
// programs (SeatTurns of fixy/os/SeatTurns.h).
//
// A call takes the right to the seat, writes a body, which is plain data, and gives it to the
// thread.  The thread runs the body, ends its turn and counts the end.  The time of a sleep
// can end at each sleep, so the thread can end itself at each step of the call.  Each program
// asks that the thread runs each body one time, that no body goes to a thread that ended, and
// that each side sees the plain data of the other one.  A body that nobody runs leaves the
// call with no step, and that is a failure of the search.
//
// The wrong forms are copies of the end of a thread with one step changed.
//
// Each atomic step of the turns is a step of a SleeperWord, so test_model_sleeper_word.cpp
// checks the orders one at a time.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/os/SeatTurns.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
using ::fixy::thread::SeatTurn;
using ::fixy::thread::SeatTurns;
using model::expect_failure;
using model::expect_success;
using model::is_part_run;

constexpr os::SleepMilliseconds kKeep = os::SleepMilliseconds::constant<1>();

struct BodiesLeft final {
    std::uint32_t raw = 0;

    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw != 0; }
};
using CountOfCall = os::SleeperWord<BodiesLeft>;

void wait_for_bodies(CountOfCall& left) noexcept {
    while (!left.has_ended())
        left.sleep_one_time(os::KeepsOutbox{"a thread of the checker has no heap"});
}

constexpr std::uint32_t kMarkOfTheEnd = 99;

// The plain data of a seat: the body that the call writes, and the sum of the bodies that the
// thread ran.
struct Bodies final {
    std::uint32_t given = 0;
    std::uint32_t sum = 0;
};

// The life of a thread: it adds each body to the sum.  A thread that ends itself writes its
// mark into the seat, and then it gives the right to the seat back.
void serve(SeatTurns& turns, Bodies& bodies, CountOfCall& left) noexcept {
    for (;;) {
        SeatTurn const turn = turns.wait_for_turn(os::WaitBudget::zero(), kKeep);
        if (turn == SeatTurn::retire) {
            bodies.given = kMarkOfTheEnd;
            turns.give_back();
        }
        if (turn != SeatTurn::body) return;
        bodies.sum += bodies.given;
        turns.end_body(SeatTurn::body);
        static_cast<void>(left.step_down());
    }
}

// Calls that find the thread alive or ended.  A call that finds it ended gives no body, as a
// call that has to start a new thread first.
template <std::uint32_t Calls>
void run_calls(model::Run run) noexcept {
    SeatTurns turns{};
    Bodies bodies{};
    CountOfCall left{};
    std::uint32_t expected = 0;
    run.threads(
        [&]() noexcept {
            for (std::uint32_t call = 1; call <= Calls; ++call) {
                // The thread holds the right for the moment of its end.
                if (!turns.try_claim()) break;
                if (turns.has_no_thread_left()) {
                    run.require(bodies.given == kMarkOfTheEnd, "a call joins a thread that has not ended");
                    turns.give_back();
                    break;
                }
                left.restart(BodiesLeft{1});
                bodies.given = call;
                turns.give_body();
                wait_for_bodies(left);
                expected += call;
                run.require(bodies.sum == expected, "a call ended before its body");
                turns.give_back();
            }
            turns.ask_to_leave();
        },
        [&]() noexcept { serve(turns, bodies, left); });
    run.require(bodies.sum == expected, "the thread ran a body two times or not at all");
}

// The owner asks the thread to leave while the thread can end itself.  Each execution ends.
void run_leave(model::Run run) noexcept {
    SeatTurns turns{};
    Bodies bodies{};
    CountOfCall left{};
    run.threads([&]() noexcept { turns.ask_to_leave(); }, [&]() noexcept { serve(turns, bodies, left); });
    run.require(turns.try_claim(), "a thread that ended holds the right");
    run.require(bodies.sum == 0, "a thread ran a body that no call gave");
}

// The end of the owner waits for the right while a second party holds it, and then it sees what
// that party left.
void run_claim_of_the_owner(model::Run run) noexcept {
    SeatTurns turns{};
    std::uint32_t joined = 0;
    run.require(turns.try_claim(), "a second party holds a free seat");
    run.threads(
        [&]() noexcept {
            joined = 1;
            turns.give_back();
        },
        [&]() noexcept {
            turns.claim(os::WaitBudget::zero());
            run.require(joined == 1, "the owner took the right before the join");
            turns.give_back();
        });
    run.require(turns.try_claim(), "the right is lost");
}

// A thread ends itself with its last body, and the call starts a second one for the next body.
// The program runs the two threads from the start, and the second one waits for the join.
void run_second_thread(model::Run run) noexcept {
    SeatTurns turns{};
    Bodies bodies{};
    CountOfCall left{BodiesLeft{1}};
    CountOfCall first_runs{BodiesLeft{1}};
    CountOfCall second_waits{BodiesLeft{1}};
    run.require(turns.try_claim(), "a second party holds a free seat");
    run.threads(
        [&]() noexcept {
            bodies.given = 3;
            turns.give_body();
            wait_for_bodies(left);
            run.require(turns.has_no_thread_left(), "the thread of the first body stays");
            // The join of the first thread, and the start of the second one.
            wait_for_bodies(first_runs);
            turns.begin_thread();
            left.restart(BodiesLeft{1});
            static_cast<void>(second_waits.step_down());
            bodies.given = 4;
            turns.give_body();
            wait_for_bodies(left);
            run.require(bodies.sum == 7, "the two threads ran other bodies");
            turns.give_back();
        },
        [&]() noexcept {
            if (turns.wait_for_turn(os::WaitBudget::zero(), kKeep) == SeatTurn::body) {
                bodies.sum += bodies.given;
                turns.end_body(SeatTurn::leave);
                static_cast<void>(left.step_down());
            }
            static_cast<void>(first_runs.step_down());
        },
        [&]() noexcept {
            wait_for_bodies(second_waits);
            if (turns.wait_for_turn(os::WaitBudget::zero(), kKeep) == SeatTurn::body) {
                bodies.sum += bodies.given;
                turns.end_body(SeatTurn::body);
                static_cast<void>(left.step_down());
            }
        });
}

// A copy of the end of a thread that joins the one before it (LastRetired of
// fixy/os/ParkedThreads.h).  A word that ends stands for the life of a thread, and a wait for it
// is the join.
struct Retired final {
    std::uint32_t seat = 0;
    std::uint32_t start = 0;
};
struct SeatCopy final {
    SeatTurns turns{};
    CountOfCall lives{BodiesLeft{1}};
    std::uint32_t start = 1;
    bool holds_thread = true;
};
struct TwoSeats final {
    SeatCopy first{};
    SeatCopy second{};

    [[nodiscard]] SeatCopy& at(std::uint32_t position) noexcept { return position == 0 ? first : second; }
};

template <bool kReadsTheName>
void retire(core::Atomic<Retired>& last, TwoSeats& seats, std::uint32_t own) noexcept {
    SeatCopy& seat = seats.at(own);
    Retired const name{own, seat.start};
    seat.turns.give_back();
    Retired const before = last.exchange_acq_rel(name);
    if (before.start != 0 && before.seat != own) {
        SeatCopy& found = seats.at(before.seat);
        if (found.turns.try_claim()) {
            bool const is_the_one = !kReadsTheName || found.start == before.start;
            if (found.holds_thread && found.turns.has_no_thread_left() && is_the_one) {
                wait_for_bodies(found.lives);
                found.holds_thread = false;
            }
            found.turns.give_back();
        }
    }
    static_cast<void>(seat.lives.step_down());
}

// The first thread of the seat 0 ended itself.  The thread of the seat 1 ends itself and finds
// that name, while a call joins the first thread and starts a younger one, which ends too.
template <bool kReadsTheName>
void run_two_ends(model::Run run) noexcept {
    TwoSeats seats{};
    SeatCopy& first = seats.first;
    SeatCopy& second = seats.second;
    core::Atomic<Retired> last{Retired{0, 1}};
    CountOfCall start_of_the_younger{BodiesLeft{1}};
    first.turns.end_body(SeatTurn::leave);
    static_cast<void>(first.lives.step_down());
    bool has_younger = false;
    run.threads(
        [&]() noexcept {
            if (second.turns.wait_for_turn(os::WaitBudget::zero(), kKeep) == SeatTurn::retire)
                retire<kReadsTheName>(last, seats, 1);
        },
        [&]() noexcept {
            if (first.turns.try_claim()) {
                if (first.holds_thread) wait_for_bodies(first.lives);
                first.turns.begin_thread();
                first.lives.restart(BodiesLeft{1});
                ++first.start;
                first.holds_thread = true;
                has_younger = true;
                static_cast<void>(start_of_the_younger.step_down());
                first.turns.give_back();
                return;
            }
            static_cast<void>(start_of_the_younger.step_down());
        },
        [&]() noexcept {
            wait_for_bodies(start_of_the_younger);
            if (has_younger && first.turns.wait_for_turn(os::WaitBudget::zero(), kKeep) == SeatTurn::retire)
                retire<kReadsTheName>(last, seats, 0);
        });
    // The last name is the one thread that can wait for a join.
    std::uint32_t const waiting = (first.holds_thread ? 1u : 0u) + (second.holds_thread ? 1u : 0u);
    run.require(waiting == 1, "two ended threads wait for a join");
}

// The end of the thread of a seat as its holder does it: the stop hook, the join and the start
// state (end_thread of fixy/os/ParkedThreads.h).
void end_thread_of(SeatCopy& seat) noexcept {
    if (seat.holds_thread) {
        seat.turns.ask_to_leave();
        wait_for_bodies(seat.lives);
        seat.holds_thread = false;
    }
    seat.turns.begin_thread();
}

// The life of a thread with no body, with the join of the thread before it.
void live_with_no_body(core::Atomic<Retired>& last, TwoSeats& seats, std::uint32_t own) noexcept {
    SeatCopy& seat = seats.at(own);
    if (seat.turns.wait_for_turn(os::WaitBudget::zero(), kKeep) == SeatTurn::retire)
        return retire<true>(last, seats, own);
    static_cast<void>(seat.lives.step_down());
}

// The end of the owner beside two threads that each can end themselves and join the other one.
void run_the_end_of_an_owner(model::Run run) noexcept {
    TwoSeats seats{};
    core::Atomic<Retired> last{Retired{0, 0}};
    run.threads([&]() noexcept { live_with_no_body(last, seats, 0); },
                [&]() noexcept { live_with_no_body(last, seats, 1); },
                [&]() noexcept {
                    for (std::uint32_t position = 0; position < 2; ++position)
                        seats.at(position).turns.ask_to_leave();
                    for (std::uint32_t position = 0; position < 2; ++position) {
                        seats.at(position).turns.claim(os::WaitBudget::zero());
                        end_thread_of(seats.at(position));
                        seats.at(position).turns.give_back();
                    }
                    run.require(!seats.first.holds_thread && !seats.second.holds_thread,
                                "the owner ended before one of its threads");
                });
}

// A call gives a seat back: it joins a thread that ended, and then it gives the right back
// (join_and_give_back of fixy/os/ParkedThreads.h).  The wrong form leaves the join out.
template <bool kJoinsFirst>
void give_back_after_a_call(SeatCopy& seat) noexcept {
    if (kJoinsFirst && seat.turns.has_no_thread_left()) end_thread_of(seat);
    seat.turns.give_back();
}

// The first thread of the seat 0 ended itself.  A call of two bodies takes the seats in their
// order.  When the thread of the seat 1 holds its own right at that moment, the call finds too
// few free seats, and it gives the seat 0 back.  The thread of the seat 1 can find the name of
// the first one while the call holds the seat 0, so only the call can join it.
template <bool kJoinsFirst>
void run_an_end_beside_a_short_call(model::Run run) noexcept {
    TwoSeats seats{};
    SeatCopy& first = seats.first;
    SeatCopy& second = seats.second;
    core::Atomic<Retired> last{Retired{0, 1}};
    first.turns.end_body(SeatTurn::leave);
    static_cast<void>(first.lives.step_down());
    run.threads(
        [&]() noexcept {
            if (second.turns.wait_for_turn(os::WaitBudget::zero(), kKeep) == SeatTurn::retire)
                retire<true>(last, seats, 1);
        },
        [&]() noexcept {
            bool const has_first = first.turns.try_claim();
            bool const has_second = second.turns.try_claim();
            if (has_second) give_back_after_a_call<kJoinsFirst>(second);
            if (has_first) give_back_after_a_call<kJoinsFirst>(first);
        });
    std::uint32_t const waiting = (first.holds_thread ? 1u : 0u) + (second.holds_thread ? 1u : 0u);
    run.require(waiting <= 1, "two ended threads wait for a join");
}

// The end of a thread with one step changed.
enum class Form : std::uint8_t {
    right,
    // The thread ends with no claim, so a call can hold the seat.
    ends_with_no_claim,
    // The thread stores its end over a body that came after its time.
    ends_over_a_body,
};

enum class CopyState : std::uint32_t {
    idle[[= os::waited_on{}]],
    called[[= os::ends_waits{}]],
    over[[= os::ends_waits{}]],
};

// One call beside a thread that gives up after one sleep, on a copy of the turns.
template <Form kForm>
void run_copy(model::Run run) noexcept {
    os::SleeperWord<CopyState> state{CopyState::idle};
    core::Atomic<std::uint32_t> right{0};
    CountOfCall left{BodiesLeft{1}};
    run.threads(
        [&]() noexcept {
            if (right.cas_acq_rel(0, 1).is_err()) return;
            if (state.holds<CopyState::over>()) return;
            state.change_to<CopyState::called>();
            wait_for_bodies(left);
            right.store_release(0);
        },
        [&]() noexcept {
            for (;;) {
                os::NapEnd const end =
                    state.sleep_at_most(os::KeepsOutbox{"a thread of the checker has no heap"}, kKeep);
                bool const has_passed = end == os::NapEnd::time_passed;
                bool const asks_for_a_body = kForm != Form::ends_over_a_body || !has_passed;
                if (asks_for_a_body && state.holds<CopyState::called>()) {
                    static_cast<void>(left.step_down());
                    return;
                }
                if (!has_passed) continue;
                if (kForm != Form::ends_with_no_claim && right.cas_acq_rel(0, 1).is_err() && kForm == Form::right) {
                    CRUCIBLE_SPIN_PAUSE;
                    continue;
                }
                state.restart(CopyState::over);
                right.store_release(0);
                return;
            }
        });
}

}  // namespace

int main() {
    // The searches of two calls and of three threads are too long with no bound.  The three long
    // ones split by the thread of their first step.
    model::Limits const one_preemption{.preemptions = 1, .part = model::search_part_of_run()};
    if (is_part_run("calls")) {
        expect_success("two calls beside the end of the thread", run_calls<2>, one_preemption);
        return 0;
    }
    if (is_part_run("threads")) {
        expect_success("a second thread behind the first one", run_second_thread, one_preemption);
        return 0;
    }
    if (is_part_run("ends")) {
        expect_success("two ends beside a call", run_two_ends<true>, {.preemptions = 1});
        expect_failure("a join of a younger thread", "no thread can take a step", run_two_ends<false>,
                       {.preemptions = 1});
        return 0;
    }
    if (is_part_run("short")) {
        expect_success("an end beside a call with too few seats", run_an_end_beside_a_short_call<true>);
        expect_failure("a seat that goes back with no join", "two ended threads wait for a join",
                       run_an_end_beside_a_short_call<false>);
        return 0;
    }
    if (is_part_run("owner")) {
        expect_success("the end of an owner beside two ends", run_the_end_of_an_owner, one_preemption);
        return 0;
    }
    expect_success("one call beside the end of the thread", run_calls<1>);
    expect_success("the end of the owner", run_leave);
    expect_success("the claim of the owner", run_claim_of_the_owner);

    expect_success("a copy of the end", run_copy<Form::right>);
    expect_failure("an end with no claim", "no thread can take a step", run_copy<Form::ends_with_no_claim>);
    expect_failure("an end over a body", "no thread can take a step", run_copy<Form::ends_over_a_body>);
    return 0;
}
