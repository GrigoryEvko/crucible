// Tests of fixy/concurrent/TurnWire.h and of the rows of fixy/concurrent/WireRow.h.
//
// One thread first runs both sides, with each kind of item of ring_items.h: a side hears
// each message one time and in its order, a receive that comes too early gives no value,
// and it changes nothing for the next one.
//
// Then two threads run a dialog whose answers come at times that differ much.  Each side
// computes its next number from the number that it heard, so one lost, old or damaged
// message changes the last number.  The dialog runs with no known work, with the right work
// and with a wrong one.  A side then learns other times in each case, and the last number
// must be the same.
//
// A side can state a work of a million multiplies, and it still hears a message that is there
// at its first call.
//
// The last tests show that a send or a receive out of turn ends the process, and so does each
// step with a position that a move left.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/TurnWire.h>
#include <fixy/concurrent/WireRow.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/WorkChain.h>
#include <foundation/effects/Ctx.h>

#include "../foundation/philox_stream.h"
#include "../foundation/ring_items.h"

#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using ::foundation::core::WorkSteps;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The owner of each wire of the test.  It makes the proof of each side, and each case runs a
// side on one thread.
struct WireOwner final {
    template <class Wire>
    [[nodiscard]] static typename Wire::asker_proof asker() noexcept {
        return typename Wire::asker_proof{};
    }
    template <class Wire>
    [[nodiscard]] static typename Wire::answerer_proof answerer() noexcept {
        return typename Wire::answerer_proof{};
    }
};

template <class Kind>
void test_a_kind_on_one_thread() {
    using Item = typename Kind::Item;
    using Wire = cc::TurnWire<Item, Item, WireOwner>;
    Wire wire{cc::single_wire};
    typename Wire::AskerPosition asker = wire.open_asker(WireOwner::asker<Wire>());
    typename Wire::AnswererPosition answerer = wire.open_answerer(WireOwner::answerer<Wire>());
    // More messages than the first poll phase has, so the looks hear the later ones.
    for (std::uint64_t number = 0; number < 40; ++number) {
        std::uint64_t const early_calls = number % 3;
        for (std::uint64_t call = 0; call < early_calls; ++call)
            CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_question_proven(WireOwner::answerer<Wire>(), answerer).is_none());
        wire.ask_proven(WireOwner::asker<Wire>(), asker, Kind::make(number));
        CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_question_proven(WireOwner::answerer<Wire>(), answerer)
                                        == ::fixy::Option<Item>::some(Kind::make(number)));
        for (std::uint64_t call = 0; call < early_calls; ++call)
            CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_answer_proven(WireOwner::asker<Wire>(), asker).is_none());
        wire.answer_proven(WireOwner::answerer<Wire>(), answerer, Kind::make(number + 1000));
        CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_answer_proven(WireOwner::asker<Wire>(), asker)
                                        == ::fixy::Option<Item>::some(Kind::make(number + 1000)));
    }
}

using NumberWire = cc::TurnWire<std::uint64_t, std::uint64_t, WireOwner>;

constexpr std::uint32_t kTrips = 4000;

// The next number of a side from the number that it heard.
[[nodiscard]] constexpr std::uint64_t next_number(std::uint64_t heard) noexcept {
    return heard * 6364136223846793005U + 1442695040888963407U;
}

// The work of a side for a number, as a count of pauses.  Most answers come at once, some
// after a steady time, and a few very late, so a side looks, polls and calls again.
[[nodiscard]] constexpr std::uint32_t pauses_for(std::uint64_t number) noexcept {
    std::uint64_t const kind = number >> 60;
    if (kind == 0) return 3000;
    if (kind < 4) return static_cast<std::uint32_t>(number >> 52 & 0xFF);
    return static_cast<std::uint32_t>(number >> 40 & 7);
}
void work_for(std::uint64_t number) noexcept {
    for (std::uint32_t left = pauses_for(number); left != 0; --left)
        CRUCIBLE_SPIN_PAUSE;
}

// What a side says about the work of the other side.
enum class Known : std::uint8_t {
    nothing,
    a_near_count,
    a_wrong_count,
};
[[nodiscard]] WorkSteps known_work(Known known, std::uint64_t number, crucible::test::PhiloxStream& stream) noexcept {
    if (known == Known::a_near_count) return WorkSteps{std::uint64_t{pauses_for(number)} * 20};
    if (known == Known::a_wrong_count) return WorkSteps{std::uint64_t{stream.next_word() % 5000}};
    return ::foundation::core::kNoWork;
}

// The last number of the asker after kTrips trips from first.
[[nodiscard]] std::uint64_t run_dialog(std::uint64_t first, Known known) {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    NumberWire wire{cc::single_wire};
    std::uint64_t last = 0;
    auto asker = [&wire, &last, first, known](auto const& /*bg*/) noexcept {
        NumberWire::AskerPosition own = wire.open_asker(WireOwner::asker<NumberWire>());
        crucible::test::PhiloxStream stream{first};
        std::uint64_t number = first;
        for (std::uint32_t trip = 0; trip < kTrips; ++trip) {
            wire.ask_proven(WireOwner::asker<NumberWire>(), own, number);
            WorkSteps const work = known_work(known, number, stream);
            ::fixy::Option<std::uint64_t> answer = ::fixy::none;
            while ((answer = wire.try_hear_answer_proven(WireOwner::asker<NumberWire>(), own, work)).is_none())
                CRUCIBLE_SPIN_PAUSE;
            std::uint64_t const heard = std::move(answer).value_or(0);
            work_for(heard);
            number = next_number(heard);
        }
        last = number;
    };
    auto answerer = [&wire, first, known](auto const& /*bg*/) noexcept {
        NumberWire::AnswererPosition own = wire.open_answerer(WireOwner::answerer<NumberWire>());
        crucible::test::PhiloxStream stream{~first};
        std::uint64_t number = 0;
        for (std::uint32_t trip = 0; trip < kTrips; ++trip) {
            WorkSteps const work = known_work(known, number, stream);
            ::fixy::Option<std::uint64_t> question = ::fixy::none;
            while ((question = wire.try_hear_question_proven(WireOwner::answerer<NumberWire>(), own, work)).is_none())
                CRUCIBLE_SPIN_PAUSE;
            std::uint64_t const heard = std::move(question).value_or(0);
            work_for(heard);
            number = next_number(heard);
            wire.answer_proven(WireOwner::answerer<NumberWire>(), own, number);
        }
    };
    ::fixy::thread::run_joined_raw_probe(ctx, kTest, "the bare wire is the state under test",
                                         ::fixy::thread::ThreadOptions{}, std::move(asker), std::move(answerer))
        .expect("the thread door starts the two sides of a dialog");
    return last;
}

void test_the_values_of_a_dialog() {
    for (std::uint64_t first = 1; first < 4; ++first) {
        std::uint64_t expected = first;
        for (std::uint32_t message = 0; message < 2 * kTrips; ++message)
            expected = next_number(expected);
        CRUCIBLE_TEST_ASSERT(kTest, run_dialog(first, Known::nothing) == expected);
        CRUCIBLE_TEST_ASSERT(kTest, run_dialog(first, Known::a_near_count) == expected);
        CRUCIBLE_TEST_ASSERT(kTest, run_dialog(first, Known::a_wrong_count) == expected);
    }
}

// One thread runs both sides, and each side states a work of a million multiplies or more.  A
// receive with no message gives none, a receive whose message is there gives it at the first
// call, and the side goes on with small counts after it.
void test_a_long_known_work() {
    NumberWire wire{cc::single_wire};
    NumberWire::AskerPosition asker = wire.open_asker(WireOwner::asker<NumberWire>());
    NumberWire::AnswererPosition answerer = wire.open_answerer(WireOwner::answerer<NumberWire>());
    for (std::uint64_t number = 0; number < 4000; ++number) {
        WorkSteps const known = number % 4 == 3 ? ::foundation::core::kNoWork
                              : number % 4 == 2 ? WorkSteps{~std::uint64_t{0}}
                                                : WorkSteps{std::uint64_t{1000000}};
        if (number % 8 == 1)
            CRUCIBLE_TEST_ASSERT(
                kTest, wire.try_hear_question_proven(WireOwner::answerer<NumberWire>(), answerer, known).is_none());
        wire.ask_proven(WireOwner::asker<NumberWire>(), asker, number);
        CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_question_proven(WireOwner::answerer<NumberWire>(), answerer, known)
                                        == ::fixy::some(number));
        wire.answer_proven(WireOwner::answerer<NumberWire>(), answerer, ~number);
        CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_answer_proven(WireOwner::asker<NumberWire>(), asker, known)
                                        == ::fixy::some(~number));
    }
}

// One thread runs both sides of each wire of a row.  Each wire carries numbers of its own, so
// a message that comes from another wire shows.
void test_a_row_of_wires() {
    // One wire of the row with both of its sides.
    struct Dialog final {
        NumberWire& wire;
        std::uint64_t number;
        NumberWire::AskerPosition asker = wire.open_asker(WireOwner::asker<NumberWire>());
        NumberWire::AnswererPosition answerer = wire.open_answerer(WireOwner::answerer<NumberWire>());

        void ask(std::uint64_t round) noexcept {
            wire.ask_proven(WireOwner::asker<NumberWire>(), asker, round * 100 + number);
        }
        void answer(std::uint64_t round) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_question_proven(WireOwner::answerer<NumberWire>(), answerer)
                                            == ::fixy::some(round * 100 + number));
            wire.answer_proven(WireOwner::answerer<NumberWire>(), answerer, round * 200 + number);
        }
        void hear(std::uint64_t round) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_answer_proven(WireOwner::asker<NumberWire>(), asker)
                                            == ::fixy::some(round * 200 + number));
        }
    };
    cc::WireRow<NumberWire, 3> row{};
    Dialog first{row.at(::fixy::index<0>()), 1};
    Dialog second{row.at(::fixy::index<1>()), 2};
    Dialog third{row.at(::fixy::index<2>()), 3};
    for (std::uint64_t round = 0; round < 40; ++round) {
        first.ask(round);
        second.ask(round);
        third.ask(round);
        third.answer(round);
        first.answer(round);
        second.answer(round);
        first.hear(round);
        second.hear(round);
        third.hear(round);
    }
}

void test_a_step_out_of_turn_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            NumberWire wire{cc::single_wire};
            NumberWire::AskerPosition own = wire.open_asker(WireOwner::asker<NumberWire>());
            wire.ask_proven(WireOwner::asker<NumberWire>(), own, 1);
            wire.ask_proven(WireOwner::asker<NumberWire>(), own, 2);
        },
        ::fixy::TextView{"own.sent_ == own.heard_"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            NumberWire wire{cc::single_wire};
            NumberWire::AskerPosition own = wire.open_asker(WireOwner::asker<NumberWire>());
            static_cast<void>(wire.try_hear_answer_proven(WireOwner::asker<NumberWire>(), own));
        },
        ::fixy::TextView{"own.sent_ == own.heard_.next()"});
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            NumberWire wire{cc::single_wire};
            NumberWire::AnswererPosition own = wire.open_answerer(WireOwner::answerer<NumberWire>());
            wire.answer_proven(WireOwner::answerer<NumberWire>(), own, 1);
        },
        ::fixy::TextView{"own.sent_.next() == own.heard_"});
}

// A holder of the position of a side.  Its move takes the position through a member, where no
// rule of the compiler reads the use after it.
template <class Position>
struct Holder final {
    Position own;
};

// The position that a move left has no turn, so a send and a receive with it end the process,
// and the moved position goes on.
void test_a_moved_position_is_dead() {
    NumberWire wire{cc::single_wire};
    Holder<NumberWire::AskerPosition> first{wire.open_asker(WireOwner::asker<NumberWire>())};
    Holder<NumberWire::AnswererPosition> answerer{wire.open_answerer(WireOwner::answerer<NumberWire>())};
    wire.ask_proven(WireOwner::asker<NumberWire>(), first.own, 1);
    CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_question_proven(WireOwner::answerer<NumberWire>(), answerer.own)
                                    == ::fixy::some(std::uint64_t{1}));
    wire.answer_proven(WireOwner::answerer<NumberWire>(), answerer.own, 2);
    Holder<NumberWire::AskerPosition> second{std::move(first.own)};
    CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_answer_proven(WireOwner::asker<NumberWire>(), second.own)
                                    == ::fixy::some(std::uint64_t{2}));
    auto const dies = [](auto step, ::fixy::TextView reason) { ::fixy::check::expect_dies(kTest, step, reason); };
    dies([&wire, &first] noexcept { wire.ask_proven(WireOwner::asker<NumberWire>(), first.own, 3); },
         ::fixy::TextView{"own.sent_ == own.heard_"});
    dies(
        [&wire, &first] noexcept {
            static_cast<void>(wire.try_hear_answer_proven(WireOwner::asker<NumberWire>(), first.own));
        },
        ::fixy::TextView{"own.sent_ == own.heard_.next()"});
    Holder<NumberWire::AnswererPosition> next_answerer{std::move(answerer.own)};
    dies(
        [&wire, &answerer] noexcept {
            static_cast<void>(wire.try_hear_question_proven(WireOwner::answerer<NumberWire>(), answerer.own));
        },
        ::fixy::TextView{"own.sent_ == own.heard_"});
    dies([&wire, &answerer] noexcept { wire.answer_proven(WireOwner::answerer<NumberWire>(), answerer.own, 3); },
         ::fixy::TextView{"own.sent_.next() == own.heard_"});
    wire.ask_proven(WireOwner::asker<NumberWire>(), second.own, 3);
    CRUCIBLE_TEST_ASSERT(kTest, wire.try_hear_question_proven(WireOwner::answerer<NumberWire>(), next_answerer.own)
                                    == ::fixy::some(std::uint64_t{3}));
}

}  // namespace

int main() {
    foundation_test::for_each_ring_item([]<class Kind>() { test_a_kind_on_one_thread<Kind>(); });
    test_the_values_of_a_dialog();
    test_a_long_known_work();
    test_a_row_of_wires();
    test_a_step_out_of_turn_ends_the_process();
    test_a_moved_position_is_dead();
    return 0;
}
