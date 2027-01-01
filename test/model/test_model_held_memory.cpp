// No take past the limit of the memory helper stays with no answer, in each execution of some small programs
// of takes, refused starts, a join and the end of a helper.
//
// Only the turn of the helper changes the start of foundation/alloc/HeldMemory.h, and its class has one home.  So
// the room and the two limits are words of the program here.  Their steps are the ones of note_mapped,
// is_past_limit, held, arm and silence of that header, with the same orders.  The loops are the ones of
// answer_takes, start_past_limit, try_end and end_helper of src/fixy/os/MemoryHelper.cpp.  A change of one of them
// needs the same change here.  The turn is one word that a thread tries to take, and no thread waits for it.
//
// The rule at the end of each program: the held bytes are past no armed limit, unless a helper runs.  One more
// program reads the held bytes beside two changes of the limit, and each answer is the bytes of the takes.
//
// One program has a large map, whose thread read the start of the large maps before the setting changed to on.  It gets
// the turn after the change and finds no such start.  Another one ends a change of the limit after each of its steps,
// as a fork does, and the child then makes its own changes.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace model = crucible::test::model;
using model::expect_failure;
using model::expect_success;

// The rule that a program leaves out.
enum class Missing : std::uint8_t {
    none,
    // A thread that gave the turn does not look again.
    second_look,
    // The last look reads the room with a load, and not with a change by zero.
    change_of_the_room,
    // The read of the held bytes does not read the number of the change again.
    second_number,
    // A change of the limit writes one word for each number, and not one for the even and one for the odd ones.
    second_word,
};

constexpr std::int64_t kUnit = 4096;
constexpr std::int64_t kLimit = 10 * kUnit;
constexpr std::int64_t kTaken = 16 * kUnit;
constexpr std::int64_t kNever = std::int64_t{1} << 61;
constexpr core::TextView kNoAnswer{"a take past the limit has no answer"};
constexpr core::TextView kWrongBytes{"a read of the held bytes joined two limits"};
constexpr core::TextView kWrongChild{"a child counts other bytes than its parent"};

struct Machine final {
    core::Atomic<std::int64_t> room{kLimit};
    core::Atomic<std::int64_t> even_limit{kLimit};
    core::Atomic<std::int64_t> odd_limit{kLimit};
    core::Atomic<std::uint32_t> turn{std::uint32_t{0}};
    // One while a helper runs.
    core::Atomic<std::uint32_t> is_running{std::uint32_t{0}};
};

[[nodiscard]] constexpr std::int64_t change_of(std::int64_t room) noexcept { return room & (kUnit - 1); }

[[nodiscard]] core::Atomic<std::int64_t>& limit_of(Machine& machine, std::int64_t change) noexcept {
    return change % 2 == 0 ? machine.even_limit : machine.odd_limit;
}

void move_limit(Machine& machine, std::int64_t limit) noexcept {
    std::int64_t const change = change_of(machine.room.load_acquire());
    std::int64_t const next = change_of(change + 1);
    std::int64_t const before = limit_of(machine, change).load_acquire();
    limit_of(machine, next).store_release(limit);
    static_cast<void>(machine.room.fetch_add_acq_rel((limit + next) - (before + change)));
}

template <Missing Rule = Missing::none>
[[nodiscard]] std::int64_t read_held(Machine& machine) noexcept {
    for (;;) {
        std::int64_t const room = machine.room.load_acquire();
        std::int64_t const change = change_of(room);
        std::int64_t const limit = limit_of(machine, change).load_acquire();
        if (Rule != Missing::second_number && change_of(machine.room.load_acquire()) != change) continue;
        return limit - (room - change);
    }
}

[[nodiscard]] bool is_past_limit(Machine& machine) noexcept { return machine.room.fetch_add_acq_rel(0) < 0; }

// A take counts its bytes and runs the start past the limit.
template <class Start>
void take(Machine& machine, Start const& start) noexcept {
    if (machine.room.fetch_sub_acq_rel(kTaken) - kTaken < 0) start(machine);
}

template <class Body>
[[nodiscard]] bool try_run_with(Machine& machine, Body const& body) noexcept {
    if (machine.turn.cas_acq_rel(0U, 1U).is_err()) return false;
    body();
    static_cast<void>(machine.turn.exchange_acq_rel(0U));
    return true;
}

// The host refuses each start, so the next one comes past a higher limit.
template <Missing Rule>
void answer_with_refusals(Machine& machine) noexcept {
    while (is_past_limit(machine)) {
        bool const had_turn = try_run_with(machine, [&machine] noexcept {
            if (!is_past_limit(machine)) return;
            move_limit(machine, kNever);
            move_limit(machine, read_held(machine) + kLimit);
        });
        if (!had_turn || Rule == Missing::second_look) return;
    }
}

// The host starts the helper.
void answer_with_a_helper(Machine& machine) noexcept {
    while (is_past_limit(machine)) {
        bool const had_turn = try_run_with(machine, [&machine] noexcept {
            if (!is_past_limit(machine)) return;
            move_limit(machine, kNever);
            machine.is_running.store_release(1U);
        });
        if (!had_turn) return;
    }
}

void require_an_answer(model::Run run, Machine& machine) noexcept {
    run.require(machine.is_running.load_acquire() != 0 || !is_past_limit(machine), kNoAnswer);
}

// Two takes, and the host refuses each start.
template <Missing Rule>
void run_two_takes(model::Run run) noexcept {
    Machine machine{};
    run.threads([&machine]() noexcept { take(machine, answer_with_refusals<Rule>); },
                [&machine]() noexcept { take(machine, answer_with_refusals<Rule>); });
    require_an_answer(run, machine);
}

// A take beside a thread that has the turn for a join.
template <Missing Rule>
void run_take_beside_a_join(model::Run run) noexcept {
    Machine machine{};
    run.threads([&machine]() noexcept { take(machine, answer_with_refusals<Missing::none>); },
                [&machine]() noexcept {
                    static_cast<void>(try_run_with(machine, []() noexcept {}));
                    if constexpr (Rule != Missing::second_look) answer_with_refusals<Missing::none>(machine);
                });
    require_an_answer(run, machine);
}

// The end of a helper beside a take.  The helper arms the limit, gives the turn, and looks one more time.
template <Missing Rule>
void run_take_beside_an_end(model::Run run) noexcept {
    Machine machine{};
    move_limit(machine, kNever);
    machine.is_running.store_release(1U);
    run.threads([&machine]() noexcept { take(machine, answer_with_a_helper); },
                [&machine]() noexcept {
                    static_cast<void>(try_run_with(machine, [&machine]() noexcept {
                        move_limit(machine, kLimit);
                        machine.is_running.store_release(0U);
                    }));
                    if constexpr (Rule == Missing::change_of_the_room) {
                        if (machine.room.load_acquire() < 0) answer_with_a_helper(machine);
                    }
                    if constexpr (Rule == Missing::none) answer_with_a_helper(machine);
                });
    require_an_answer(run, machine);
}

// A read of the held bytes beside two changes of the limit, whose second one writes the word of the first limit.
template <Missing Rule>
void run_read_beside_two_changes(model::Run run) noexcept {
    Machine machine{};
    run.threads([&machine, run]() noexcept { run.require(read_held<Rule>(machine) == 0, kWrongBytes); },
                [&machine]() noexcept {
                    move_limit(machine, kNever);
                    move_limit(machine, 2 * kLimit);
                });
}

// The setting changes from automatic to on beside a large map, and the process holds more than the limit already.  The
// thread of the setting arms the limit and looks.  The thread of the large map runs the steps of answer_large_map.
template <Missing Rule>
void run_setting_beside_a_large_map(model::Run run) noexcept {
    Machine machine{};
    move_limit(machine, kNever);
    static_cast<void>(machine.room.fetch_sub_acq_rel(kTaken));
    core::Atomic<std::uint32_t> has_large_start{std::uint32_t{1}};
    run.threads(
        [&machine, &has_large_start]() noexcept {
            // A thread that finds no free turn here waits for it, and the other thread then has nothing more to do.
            while (!try_run_with(machine, [&machine, &has_large_start]() noexcept {
                if (machine.is_running.load_acquire() != 0) return;
                has_large_start.store_release(0U);
                move_limit(machine, kLimit);
            }))
                CRUCIBLE_SPIN_PAUSE;
            answer_with_a_helper(machine);
        },
        [&machine, &has_large_start]() noexcept {
            if (has_large_start.load_acquire() == 0) return;
            bool const had_turn = try_run_with(machine, [&machine, &has_large_start]() noexcept {
                if (has_large_start.load_acquire() == 0) return;
                has_large_start.store_release(0U);
                move_limit(machine, kNever);
                machine.is_running.store_release(1U);
            });
            if (had_turn && Rule != Missing::second_look) answer_with_a_helper(machine);
        });
    require_an_answer(run, machine);
}

// A fork ends the change of the limit of another thread after one of its steps, or after the last one.  The child has no
// other thread, so it silences the start and arms it again.  Its count then holds the bytes of the parent.
template <Missing Rule>
void run_fork_inside_a_change(model::Run run) noexcept {
    Machine machine{};
    static_cast<void>(machine.room.fetch_sub_acq_rel(kUnit));
    std::uint32_t const earlier_changes = run.pick(2);
    for (std::uint32_t change = 0; change < earlier_changes; ++change)
        move_limit(machine, kNever);
    std::uint32_t const steps = run.pick(3);
    std::int64_t const change = change_of(machine.room.load_acquire());
    std::int64_t const next = change_of(change + 1);
    std::int64_t const before = limit_of(machine, change).load_acquire();
    std::int64_t const wanted = 3 * kLimit;
    if (steps > 0) limit_of(machine, Rule == Missing::second_word ? change : next).store_release(wanted);
    if (steps > 1) static_cast<void>(machine.room.fetch_add_acq_rel((wanted + next) - (before + change)));
    move_limit(machine, kNever);
    run.require(read_held(machine) == kUnit, kWrongChild);
    move_limit(machine, kLimit);
    run.require(read_held(machine) == kUnit && !is_past_limit(machine), kWrongChild);
    static_cast<void>(machine.room.fetch_sub_acq_rel(kLimit));
    run.require(is_past_limit(machine), kWrongChild);
}

}  // namespace

int main() {
    expect_success("two takes with refused starts", run_two_takes<Missing::none>);
    expect_success("a change to on beside a large map", run_setting_beside_a_large_map<Missing::none>);
    expect_failure("a large map with no last look", kNoAnswer, run_setting_beside_a_large_map<Missing::second_look>);
    expect_success("a fork inside a change of the limit", run_fork_inside_a_change<Missing::none>);
    expect_failure("a change with one word", kWrongChild, run_fork_inside_a_change<Missing::second_word>);
    expect_failure("one look of a take", kNoAnswer, run_two_takes<Missing::second_look>);
    expect_success("a take beside a join", run_take_beside_a_join<Missing::none>);
    expect_failure("a join with no look", kNoAnswer, run_take_beside_a_join<Missing::second_look>);
    expect_success("a take beside the end of a helper", run_take_beside_an_end<Missing::none>);
    expect_failure("an end with no last look", kNoAnswer, run_take_beside_an_end<Missing::second_look>);
    expect_failure("a last look with a load", kNoAnswer, run_take_beside_an_end<Missing::change_of_the_room>);
    expect_success("a read beside two changes", run_read_beside_two_changes<Missing::none>);
    expect_failure("a read of one number", kWrongBytes, run_read_beside_two_changes<Missing::second_number>);
    return 0;
}
