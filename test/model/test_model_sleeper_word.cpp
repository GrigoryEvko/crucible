// No wake of a park on a state is lost, in each execution of some small programs
// (SleeperWord of foundation/os/SleeperWord.h).
//
// A changer writes an item, which is plain data, and then it ends the waits of the word.
// A waiter sleeps until the state ended, and then it reads the item.  A waiter that sleeps
// for ever leaves no thread with a step, and that is a failure of the search.  A change
// that gives no order with its item is a race.  The programs sleep with no spin before,
// because a spin only gives a thread more knowledge.
//
// Each wrong form is a small copy of the protocol with one step changed.  The copy with
// no change has no failure, so the changed step is the cause of each failure.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/core/Atomic.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/WordWait.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_part_run;

enum class DoorState : std::uint32_t {
    closed[[= os::waited_on{}]] = 0,
    open[[= os::ends_waits{}]] = 1,
};

// A count of the parts of a work that are not complete.
struct PartsLeft final {
    std::uint32_t raw = 0;

    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw != 0; }
};

// The state of a slot that one of two threads takes: free, complete, or one of two states of
// a taken slot.
struct SlotState final {
    std::uint32_t raw = 0;

    [[nodiscard]] constexpr bool is_waited_on() const noexcept { return raw >= 2; }
};
constexpr SlotState kFree{0};
constexpr SlotState kComplete{1};
constexpr SlotState kTaken{2};
constexpr SlotState kTakenAgain{3};

using DoorWord = os::SleeperWord<DoorState>;

// The sleeps of a waiter until the state of the word ends.  A thread of the checker has no
// heap.
template <class Word>
void sleep_until_ended(Word& word) noexcept {
    while (!word.has_ended())
        word.sleep_one_time(os::KeepsOutbox{"a thread of the checker has no heap"});
}

// The protocol with one step changed.
enum class Form : std::uint8_t {
    right,
    marks_with_a_store,  // a change between the read and the mark goes away
    sleeps_in_each_state,  // the waiter does not ask if the state ended
    changes_with_a_store,  // the changer reads the mark before its change
    wakes_before_the_change,
};

// The copy of the protocol for a door.
template <Form kForm>
class DoorCopy final {
    static constexpr std::uint32_t kMark = std::uint32_t{1} << 31U;
    static constexpr std::uint32_t kOpen = 1;
    core::Atomic<std::uint32_t> word_{0};

public:
    [[nodiscard]] bool has_ended() const noexcept { return (word_.load_acquire() & ~kMark) == kOpen; }

    void sleep_one_time(os::KeepsOutbox /*outbox*/) noexcept {
        std::uint32_t const seen = word_.load_acquire();
        if (kForm != Form::sleeps_in_each_state && (seen & ~kMark) == kOpen) return;
        if constexpr (kForm == Form::marks_with_a_store) {
            word_.store_release(seen | kMark);
        } else if (seen != (seen | kMark) && word_.cas_acq_rel(seen, seen | kMark).is_err()) {
            return;
        }
        os::wait_word_while(word_, seen | kMark);
    }

    void open() noexcept {
        if constexpr (kForm == Form::wakes_before_the_change) {
            if ((word_.load_acquire() & kMark) != 0) os::wake_word_waiters(word_);
            static_cast<void>(word_.exchange_acq_rel(kOpen));
        } else if constexpr (kForm == Form::changes_with_a_store) {
            std::uint32_t const before = word_.load_acquire();
            word_.store_release(kOpen);
            if ((before & kMark) != 0) os::wake_word_waiters(word_);
        } else {
            if ((word_.exchange_acq_rel(kOpen) & kMark) != 0) os::wake_word_waiters(word_);
        }
    }
};

// One changer opens a door for some waiters.
template <std::uint32_t Waiters>
void run_door(model::Run run) noexcept {
    DoorWord word{DoorState::closed};
    std::uint32_t item = 0;
    auto open = [&]() noexcept {
        item = 7;
        word.change_to<DoorState::open>();
    };
    // This waiter asks for the one state that it waits for.
    auto wait = [&]() noexcept {
        while (!word.holds<DoorState::open>())
            word.sleep_one_time(os::KeepsOutbox{"a thread of the checker has no heap"});
        run.require(item == 7, "a waiter saw the open door and not its item");
    };
    if constexpr (Waiters == 1) {
        run.threads(open, wait);
    } else {
        run.threads(open, wait, wait);
    }
    run.require(!word.is_marked(), "an open door has a mark");
}

// The same with a copy of the protocol.
template <Form kForm>
void run_door_copy(model::Run run) noexcept {
    DoorCopy<kForm> word{};
    std::uint32_t item = 0;
    run.threads(
        [&]() noexcept {
            item = 7;
            word.open();
        },
        [&]() noexcept {
            sleep_until_ended(word);
            run.require(item == 7, "a waiter saw the open door and not its item");
        });
}

// A waiter that sleeps in another place marks the door, and the changer tells it.
void run_mark_for_another_place(model::Run run) noexcept {
    DoorWord word{DoorState::closed};
    DoorWord place{DoorState::closed};
    std::uint32_t item = 0;
    run.threads(
        [&]() noexcept {
            item = 7;
            if (word.change_with_no_wake<DoorState::open>()) place.change_to<DoorState::open>();
        },
        [&]() noexcept {
            // The refusal of the mark tells that the door is open, with no further read.
            if (word.try_mark_from<DoorState::closed>()) sleep_until_ended(place);
            run.require(item == 7, "a waiter saw the open door and not its item");
            run.require(word.holds<DoorState::open>(), "a waiter woke before the door opened");
        });
}

// Two threads each take a part off the count, and a waiter sleeps until it is zero.  The mark
// of the waiter stays while the count goes from two to one.
void run_count(model::Run run) noexcept {
    os::SleeperWord<PartsLeft> parts{PartsLeft{2}};
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    run.threads(
        [&]() noexcept {
            first = 3;
            static_cast<void>(parts.step_down());
        },
        [&]() noexcept {
            second = 5;
            static_cast<void>(parts.step_down());
        },
        [&]() noexcept {
            sleep_until_ended(parts);
            run.require(first == 3 && second == 5, "a waiter saw the zero and not each part");
        });
}

// Two waiters sleep until a count is zero.  Each of them can mark a different count, and the
// last step wakes both.
void run_count_with_two_waiters(model::Run run) noexcept {
    os::SleeperWord<PartsLeft> parts{PartsLeft{2}};
    std::uint32_t item = 0;
    auto wait = [&]() noexcept {
        sleep_until_ended(parts);
        run.require(item == 5, "a waiter saw the zero and not the last part");
    };
    run.threads(
        [&]() noexcept {
            static_cast<void>(parts.step_down());
            item = 5;
            static_cast<void>(parts.step_down());
        },
        wait, wait);
}

// The owner of a taken slot moves it to its second taken state while a waiter can sleep in the
// first one, and then it completes the slot.
void run_take_over_with_a_sleeper(model::Run run) noexcept {
    os::SleeperWord<SlotState> slot{kTaken};
    std::uint32_t item = 0;
    run.threads(
        [&]() noexcept {
            run.require(slot.try_take_over(kTaken, kTakenAgain), "the owner lost its own slot");
            item = 7;
            slot.change_to<kComplete>();
        },
        [&]() noexcept {
            sleep_until_ended(slot);
            run.require(item == 7, "a waiter saw the complete slot and not its item");
        });
}

// The owner ends the waits of its slot with a take-over.
void run_take_over_to_the_end(model::Run run) noexcept {
    os::SleeperWord<SlotState> slot{kTaken};
    std::uint32_t item = 0;
    run.threads(
        [&]() noexcept {
            item = 7;
            run.require(slot.try_take_over(kTaken, kComplete), "the owner lost its own slot");
        },
        [&]() noexcept {
            sleep_until_ended(slot);
            run.require(item == 7, "a waiter saw the complete slot and not its item");
        });
}

// Two threads want one slot.  One of them takes it and completes it, and the other one waits.
void run_slot(model::Run run) noexcept {
    os::SleeperWord<SlotState> slot{};
    std::uint32_t item = 0;
    auto use = [&]() noexcept {
        for (;;) {
            SlotState const seen = slot.load_acquire();
            if (seen.raw == kComplete.raw) break;
            if (seen.raw == kTaken.raw) {
                sleep_until_ended(slot);
                continue;
            }
            if (!slot.try_take_over(seen, kTaken)) continue;
            item = 7;
            slot.change_to<kComplete>();
        }
        run.require(item == 7, "a thread saw the complete slot and not its item");
    };
    run.threads(use, use);
    run.require(kFree.raw == 0, "a word of zero bytes is a free slot");
}

// The state of a table: open, with a writer in its section, or sealed.
enum class TableState : std::uint32_t {
    open[[= os::ends_waits{}]] = 0,
    writing[[= os::waited_on{}]] = 1,
    sealed[[= os::ends_waits{}]] = 2,
};

// Takes an open table to the next state, after each writer that comes before.  Gives open when
// it took the table, and sealed when nobody can take it.
[[nodiscard]] TableState take_table(os::SleeperWord<TableState>& table, TableState next) noexcept {
    for (;;) {
        TableState const found = table.swap_from<TableState::open>(next);
        if (found != TableState::writing) return found;
        sleep_until_ended(table);
    }
}

// Some writers and a seal want one table in turns.  A writer that finds the sealed table writes
// nothing.  So the thread of the seal reads the entries with no lock, and no entry comes later.
template <std::uint32_t Writers>
void run_turns(model::Run run) noexcept {
    os::SleeperWord<TableState> table{TableState::open};
    std::uint32_t entries = 0;
    std::uint32_t first = 0;
    std::uint32_t second = 0;
    std::uint32_t sealed_with = 0;
    auto write = [&](std::uint32_t& written) noexcept {
        if (take_table(table, TableState::writing) != TableState::open) return;
        entries += 1;
        written = 1;
        table.change_to<TableState::open>();
    };
    auto seal = [&]() noexcept {
        run.require(take_table(table, TableState::sealed) == TableState::open, "a second thread sealed the table");
        sealed_with = entries;
    };
    if constexpr (Writers == 1) {
        run.threads([&]() noexcept { write(first); }, seal);
    } else {
        run.threads([&]() noexcept { write(first); }, [&]() noexcept { write(second); }, seal);
    }
    run.require(sealed_with == first + second && entries == sealed_with, "a write came after the seal");
    run.require(table.holds<TableState::sealed>(), "the table is open after its seal");
}

// A word serves two waits of one waiter.  The wake of the first change can come late and end a
// sleep of the second wait early.
void run_two_uses(model::Run run) noexcept {
    DoorWord word{DoorState::closed};
    DoorWord is_ready{DoorState::closed};
    std::uint32_t item = 0;
    run.threads(
        [&]() noexcept {
            item = 1;
            word.change_to<DoorState::open>();
        },
        [&]() noexcept {
            sleep_until_ended(is_ready);
            item = 2;
            word.change_to<DoorState::open>();
        },
        [&]() noexcept {
            sleep_until_ended(word);
            run.require(item == 1, "the first wait has another item");
            word.restart(DoorState::closed);
            is_ready.change_to<DoorState::open>();
            sleep_until_ended(word);
            run.require(item == 2, "the second wait has another item");
        });
}

// One of the programs of two threads.  The check of the orders runs each of them.
void run_each_program(model::Run run) noexcept {
    switch (run.pick(7)) {
        case 0:
            return run_door<1>(run);
        case 1:
            return run_mark_for_another_place(run);
        case 2:
            return run_slot(run);
        case 3:
            return run_take_over_with_a_sleeper(run);
        case 4:
            return run_take_over_to_the_end(run);
        case 5:
            return run_turns<1>(run);
        default:
            return run_count(run);
    }
}

// The orders of SleeperWord.h that no program here needs, one at a time.
//
//   is_marked     Only the end of a program reads it, after each thread ended.
//   change_with_no_wake, step_down
//                 The changer reads no data of a waiter, so it needs only the release.  The
//                 steps of a count form one chain of read-modify-writes, and the last one
//                 carries the release of each step before it.
//   swap_from     The thread that takes a state leaves no data of its own with that step.  The
//                 step belongs to the chain of the change before it, so the release of that change
//                 still reaches a reader of the next state.  A thread whose swap fails reads the
//                 state again.
//   try_take_over The owner reads no data of the state that it takes over, so it needs only the
//                 release for a waiter of the next state.  A thread that lost the slot reads its
//                 state again.
//   sleep_one_time, marked_word_
//                 The mark carries no data.  The waiter reads the state again after its
//                 sleep, and that read has the acquire.
constexpr ::fixy::TextView kQuestions{"is_marked: load acquire: relaxed\n"
                                      "change_with_no_wake: read-modify-write acq_rel: release\n"
                                      "step_down: read-modify-write acq_rel: release\n"
                                      "swap_from: cas acq_rel: acquire\n"
                                      "swap_from: failed cas acquire: relaxed\n"
                                      "try_take_over: cas acq_rel: release\n"
                                      "try_take_over: failed cas acquire: relaxed\n"
                                      "try_take_over: cas acq_rel: release\n"
                                      "try_take_over: failed cas acquire: relaxed\n"
                                      "sleep_one_time: load acquire: relaxed\n"
                                      "marked_word_: cas acq_rel: acquire, release, relaxed\n"};

}  // namespace

int main() {
    // The checks of the orders take most of the time, so they are a test of their own.
    if (is_part_run("orders")) {
        expect_orders("SleeperWord.h", kQuestions, run_each_program);
        return 0;
    }
    expect_success("one waiter", run_door<1>);
    expect_success("two waiters", run_door<2>);
    expect_success("a waiter that sleeps in another place", run_mark_for_another_place);
    expect_success("a count", run_count);
    expect_success("a count with two waiters", run_count_with_two_waiters);
    expect_success("a slot for two threads", run_slot);
    expect_success("a take-over with a sleeper", run_take_over_with_a_sleeper);
    expect_success("a take-over that ends the waits", run_take_over_to_the_end);
    expect_success("two uses of a word", run_two_uses);
    expect_success("a writer and a seal", run_turns<1>);
    expect_success("two writers and a seal", run_turns<2>);

    expect_success("a copy of the protocol", run_door_copy<Form::right>);
    expect_failure("a mark with a store", "no thread can take a step", run_door_copy<Form::marks_with_a_store>);
    expect_failure("a sleep in each state", "no thread can take a step", run_door_copy<Form::sleeps_in_each_state>);
    expect_failure("a change with a store", "no thread can take a step", run_door_copy<Form::changes_with_a_store>);
    expect_failure("a wake before the change", "no thread can take a step",
                   run_door_copy<Form::wakes_before_the_change>);
    return 0;
}
