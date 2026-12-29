// The lines of a dialog (foundation/core/TurnLines.h) give each message one time and in its
// order, in each execution of some small programs.
//
// The asker sends the numbers 1, 2, and so on, and each answer is a function of its
// question.  A message is plain memory of two words, so a turn with no order is a data race
// of a message.  The search stops a thread before each of its atomic operations, so it also
// stops a sender between each two of its nine turns.  The first and the third message of
// one direction use the same set of look places, so a look for the third one can read the
// turn of the first one.
//
// A reader looks at a place that the search picks for the whole dialog, and then it polls
// the poll place, as the receive of fixy/concurrent/TurnWire.h does.  Its looks can come before, between and after
// the stores of the sender.  One program parks the reader after its looks, with the event
// count that the parked channels use.
//
// Lines with one defect
//   The programs refuse each of these lines.  A person who changes the lines plants the
//   defects again, one at a time in a copy of the header:
//     - The turn counts modulo 2.  A look then takes the message before the last one.
//     - The sender writes the turn before the item.
//     - The sender leaves out the poll place.  A reader whose looks came too early then
//       waits for ever.
//   One set of look places in place of two is no defect: the second set only lets the
//   sender own its lines ahead.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/Platform.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/core/TurnLines.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using ::foundation::core::TurnCount;

using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;

[[nodiscard]] ::fixy::BgLoadCtx const& context() noexcept {
    static constexpr ::fixy::BgLoadCtx ctx{eff::testing::bg()};
    return ctx;
}

// A message: its number two times, in plain memory.
struct Message final {
    std::uint64_t first = 0;
    std::uint64_t second = 0;

    [[nodiscard]] static Message of(std::uint64_t number) noexcept { return {.first = number, .second = number}; }
    [[nodiscard]] bool is(std::uint64_t number) const noexcept { return first == number && second == number; }
};
using Lines = ::foundation::core::TurnLines<Message>;
static_assert(Lines::look_count == 8);

// The two directions of one dialog, and the event that a parked reader waits on.
struct Dialog final {
    Lines questions{};
    Lines answers{};
    cc::EventCount asked{};
};

constexpr ::fixy::TextView kWrong{"a message is lost, or it comes a second time"};

// How a reader finds a message.
enum class Reading : std::uint8_t {
    // The poll place alone.
    polls,
    // One look place, and then the poll place.
    looks,
    // The first look place and one more, and then the poll place.
    looks_twice,
    // One look place, and then a wait on the event.
    looks_and_parks,
};

// The answer to the question of a number.
[[nodiscard]] constexpr std::uint64_t answer_to(std::uint64_t question) noexcept { return question + 100; }

// The first, a middle or the last look place, for each look of one side.  The other places
// run the same code, and each store of the sender to them is a step of the search in each
// case.
template <Reading How>
[[nodiscard]] Lines::LookIndex pick_place(model::Run run) noexcept {
    if constexpr (How == Reading::polls) {
        static_cast<void>(run);
        return Lines::LookIndex::mask(0);
    } else {
        std::uint32_t const picked = run.pick(3);
        return Lines::LookIndex::mask(picked == 0 ? 0 : picked == 1 ? 4 : 7);
    }
}

template <Reading How>
[[nodiscard]] Message hear(Lines const& lines, TurnCount turn, Lines::LookIndex place, cc::EventCount& event) noexcept {
    if constexpr (How == Reading::looks_twice) {
        for (Message const& found : lines.look(turn, Lines::LookIndex::mask(0)))
            return found;
    }
    if constexpr (How != Reading::polls) {
        for (Message const& found : lines.look(turn, place))
            return found;
    }
    Message heard{};
    auto const has_message = [&lines, turn](Message& into) noexcept {
        for (Message const& found : lines.poll(turn)) {
            into = found;
            return true;
        }
        return false;
    };
    if constexpr (How == Reading::looks_and_parks) {
        cc::wait_for<ParkAtOnce>(context(), event, heard, has_message);
    } else {
        static_cast<void>(event);
        while (!has_message(heard))
            CRUCIBLE_SPIN_PAUSE;
    }
    return heard;
}

template <Reading Answerer, Reading Asker, std::uint64_t Messages>
void run_dialog(model::Run run) noexcept {
    Dialog dialog{};
    Lines::LookIndex const asker_place = pick_place<Asker>(run);
    Lines::LookIndex const answerer_place = pick_place<Answerer>(run);
    run.threads(
        [&]() noexcept {
            TurnCount turn{};
            for (std::uint64_t number = 1; number <= Messages; ++number) {
                turn = turn.next();
                dialog.questions.publish(turn, Message::of(number));
                if constexpr (Answerer == Reading::looks_and_parks) dialog.asked.notify_one(context());
                Message const answer = hear<Asker>(dialog.answers, turn, asker_place, dialog.asked);
                run.require(answer.is(answer_to(number)), kWrong);
            }
        },
        [&]() noexcept {
            TurnCount turn{};
            for (std::uint64_t number = 1; number <= Messages; ++number) {
                turn = turn.next();
                Message const question = hear<Answerer>(dialog.questions, turn, answerer_place, dialog.asked);
                run.require(question.is(number), kWrong);
                dialog.answers.publish(turn, Message::of(answer_to(question.first)));
            }
        });
}

// A sender that does not wait for the answer breaks the rule of the lines: it writes a place
// that the reader still reads.
void run_two_questions_in_a_row(model::Run run) noexcept {
    Dialog dialog{};
    run.threads(
        [&]() noexcept {
            TurnCount const first = TurnCount{}.next();
            dialog.questions.publish(first, Message::of(1));
            dialog.questions.publish(first.next(), Message::of(2));
        },
        [&]() noexcept {
            for (Message const& found : dialog.questions.poll(TurnCount{}.next()))
                run.require(found.is(1), kWrong);
        });
}

}  // namespace

int main() {
    expect_success("polls", run_dialog<Reading::polls, Reading::polls, 5>);
    expect_success("one look at a question", run_dialog<Reading::looks, Reading::polls, 3>);
    expect_success("two looks at a question", run_dialog<Reading::looks_twice, Reading::polls, 3>);
    expect_success("one look on both sides", run_dialog<Reading::looks, Reading::looks, 2>);
    expect_success("a look and a park", run_dialog<Reading::looks_and_parks, Reading::polls, 1>);
    expect_failure("two questions in a row", "a data race", run_two_questions_in_a_row);
    // Each order of the lines is necessary.
    expect_orders("TurnLines.h", "", run_dialog<Reading::looks, Reading::polls, 3>);
    return 0;
}
