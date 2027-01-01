// A program that waits for room misses no wake (crucible/RoomWait.h), in each execution of some small
// programs.
//
// One thread stands for the program.  It asks for a position, looks at the counts, and sleeps.  The other
// threads stand for the stages, which move a count and then tell it.  The deadline of the wait passes only
// when no thread can take a step, so a wait that ends at its deadline missed its wake.

#include "Litmus.h"
#include "Runtime.h"

#include <crucible/RoomWait.h>
#include <fixy/Core.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using cc::operator""_us;
using crucible::RecordRoom;
using crucible::RoomCount;
using ::fixy::futex::Deadline;
using model::expect_orders;
using model::expect_success;
using WaitCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

[[nodiscard]] WaitCtx context() noexcept { return WaitCtx{eff::testing::bg()}; }

// The program recorded so many ops, and no program below processes all of them but the ones that say so.
constexpr std::uint64_t kProduced = 9;

// What the stages move.
struct Counts final {
    ::fixy::Atomic<std::uint64_t> slots{0u};
    ::fixy::Atomic<bool> has_ended{false};
};

// The program waits for the position of the slots, or for the end of the work of the pipeline.  When a stage
// told the position, the slots are free for the program.
void wait_for_slots(model::Run run, RecordRoom const& room, Counts const& counts, std::uint64_t wanted,
                    Deadline const& deadline) noexcept {
    const auto is_over = [&room, &counts, wanted]() noexcept {
        room.ask(RoomCount::ring_slots, wanted, kProduced);
        return room.told(RoomCount::ring_slots) >= wanted || room.told(RoomCount::processed_ops) >= kProduced
            || counts.has_ended.load_acquire();
    };
    run.require(room.wait<cc::SpinFor<0_us>>(context(), is_over, deadline) == cc::EventWaitEnd::notified,
                "the program slept beside its room");
    if (room.told(RoomCount::ring_slots) >= wanted)
        run.require(counts.slots.load_acquire() >= wanted, "a stage told a room that the program does not see");
}

void move_slots(RecordRoom const& room, Counts& counts, std::uint64_t position) noexcept {
    counts.slots.store_release(position);
    room.tell(context(), RoomCount::ring_slots, position);
}

// The stage gives one slot and then one more, and the program waits for the two.
void run_two_steps(model::Run run, Deadline const& deadline) noexcept {
    Counts counts{};
    RecordRoom const room{};
    run.threads(
        [&]() noexcept {
            move_slots(room, counts, 1);
            move_slots(room, counts, 2);
        },
        [&]() noexcept { wait_for_slots(run, room, counts, 2, deadline); });
}

// The program waits two times, each time for one more slot.  A target of the first wait must not end the
// second one, and no wake of the second one gets lost.
void run_two_waits(model::Run run, Deadline const& deadline) noexcept {
    Counts counts{};
    RecordRoom const room{};
    run.threads(
        [&]() noexcept {
            move_slots(room, counts, 1);
            move_slots(room, counts, 2);
        },
        [&]() noexcept {
            wait_for_slots(run, room, counts, 1, deadline);
            wait_for_slots(run, room, counts, 2, deadline);
        });
}

// The wait first asks for a floor, and it asks for more when the stage told the floor (NeededRoom).  So the
// stage can take the first position back after the program stored the second one.
void run_a_position_that_moves(model::Run run, Deadline const& deadline) noexcept {
    constexpr crucible::NeededRoom kNeeded{.count = RoomCount::ring_slots, .least = 2, .wanted = 2, .floor = 1};
    Counts counts{};
    RecordRoom const room{};
    run.threads(
        [&]() noexcept {
            move_slots(room, counts, 1);
            move_slots(room, counts, 2);
        },
        [&]() noexcept {
            const auto is_over = [&room, kNeeded]() noexcept {
                room.ask(kNeeded.count, kNeeded.next_position(room.told(kNeeded.count)), kProduced);
                const std::uint64_t told = room.told(kNeeded.count);
                return told >= kNeeded.wanted
                    || (told >= kNeeded.floor && room.told(RoomCount::processed_ops) >= kProduced);
            };
            run.require(room.wait<cc::SpinFor<0_us>>(context(), is_over, deadline) == cc::EventWaitEnd::notified,
                        "the program slept beside its room");
        });
}

// Two stages with a count each, and a program that waits for the one and then for the other.  The first
// stage can take its position back, and notify, in the second wait.
void run_two_counts(model::Run run, Deadline const& deadline) noexcept {
    RecordRoom const room{};
    const auto wait_for = [&run, &room, &deadline](RoomCount count) noexcept {
        const auto is_over = [&room, count]() noexcept {
            room.ask(count, 1, kProduced);
            return room.told(count) >= 1;
        };
        run.require(room.wait<cc::SpinFor<0_us>>(context(), is_over, deadline) == cc::EventWaitEnd::notified,
                    "the program slept beside its room");
    };
    run.threads([&]() noexcept { room.tell(context(), RoomCount::log_records, 1); },
                [&]() noexcept { room.tell(context(), RoomCount::log_tails, 1); },
                [&]() noexcept {
                    wait_for(RoomCount::log_records);
                    wait_for(RoomCount::log_tails);
                });
}

// Two stages: one gives too few slots, and the other one is through with each op.
void run_a_pipeline_that_is_through(model::Run run, Deadline const& deadline) noexcept {
    Counts counts{};
    RecordRoom const room{};
    run.threads([&]() noexcept { move_slots(room, counts, 1); },
                [&]() noexcept { room.tell(context(), RoomCount::processed_ops, kProduced); },
                [&]() noexcept { wait_for_slots(run, room, counts, 2, deadline); });
}

// The pipeline ends and gives no slot.
void run_a_pipeline_that_ends(model::Run run, Deadline const& deadline) noexcept {
    Counts counts{};
    RecordRoom const room{};
    run.threads(
        [&]() noexcept {
            counts.has_ended.store_release(true);
            room.tell_end(context());
        },
        [&]() noexcept { wait_for_slots(run, room, counts, 2, deadline); });
}

void run_each_program(model::Run run, Deadline const& deadline) noexcept {
    switch (run.pick(4)) {
        case 0:
            return run_two_steps(run, deadline);
        case 1:
            return run_two_waits(run, deadline);
        case 2:
            return run_a_pipeline_that_is_through(run, deadline);
        default:
            return run_a_pipeline_that_ends(run, deadline);
    }
}

// The two fences are necessary.  The orders of the cell of a position are not: the cell carries no data, and
// the fences give the order of the cell and of the counts.  They stay, because a relaxed access is only for
// the own variable of a thread.
constexpr ::fixy::TextView kQuestions{"target_: load acquire: relaxed\nstore_: store release: relaxed\n"};

}  // namespace

int main() {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(context());
    Deadline const deadline =
        Deadline::after(clock, eff::extract_bare_from_ctx<eff::Effect::Nondet>(context()), 1).expect("a clock reads");
    model::Limits limits{};
    limits.has_far_deadlines = true;
    expect_success("two steps", [&](model::Run run) noexcept { run_two_steps(run, deadline); }, limits);
    expect_success("two waits", [&](model::Run run) noexcept { run_two_waits(run, deadline); }, limits);
    expect_success(
        "a position that moves", [&](model::Run run) noexcept { run_a_position_that_moves(run, deadline); }, limits);
    expect_success("two counts", [&](model::Run run) noexcept { run_two_counts(run, deadline); }, limits);
    expect_success(
        "a pipeline that is through", [&](model::Run run) noexcept { run_a_pipeline_that_is_through(run, deadline); },
        limits);
    expect_success(
        "a pipeline that ends", [&](model::Run run) noexcept { run_a_pipeline_that_ends(run, deadline); }, limits);
    expect_orders("RoomWait.h", kQuestions, [&](model::Run run) noexcept { run_each_program(run, deadline); }, limits);
    return 0;
}
