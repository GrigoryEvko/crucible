// The compile-time checks of fixy/concurrent/TurnWire.h.

#include <fixy/concurrent/TurnWire.h>

#include <foundation/Transfer.h>
#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::turn_wire_checks {

struct Owner final {};

using Wire = TurnWire<std::uint64_t, std::uint32_t, Owner>;
using LargeAnswers = TurnWire<std::uint64_t, ::foundation::core::FixedArray<std::uint64_t, 16>, Owner>;

// The size: 17 places of 128 bytes for each direction of small items, and one place of two
// lines for an item with no look place.
static_assert(sizeof(Wire) == 2 * 17 * 128 && alignof(Wire) == 128);
static_assert(sizeof(LargeAnswers) == 17 * 128 + 256);

// At most one message is under way in each direction.
static_assert(Wire::channel_capacity == 1);

// A side has one position.  It moves with its holder, no thread shares it, and it has no
// door that gives what the side learned.
template <class Position>
inline constexpr bool is_one_position =
    !std::is_copy_constructible_v<Position> && std::is_nothrow_move_constructible_v<Position>
    && !std::is_copy_assignable_v<Position> && !std::is_move_assignable_v<Position>
    && !std::is_default_constructible_v<Position> && !::foundation::transfer::Shareable<Position>;
static_assert(is_one_position<Wire::AskerPosition> && is_one_position<Wire::AnswererPosition>);
static_assert(!std::is_same_v<Wire::AskerPosition, Wire::AnswererPosition>);

// The two proofs are two types, so no side sends or hears for the other one.
static_assert(!std::is_same_v<Wire::asker_proof, Wire::answerer_proof>);
static_assert(!std::is_default_constructible_v<Wire::asker_proof>);

// The two threads hold one wire, so it does not move.  An array gives no single_wire, so no
// array of wires has a default value.
static_assert(!std::is_copy_constructible_v<Wire> && !std::is_move_constructible_v<Wire>);
static_assert(!std::is_default_constructible_v<Wire> && !std::is_default_constructible_v<Wire[4]>
              && std::is_nothrow_constructible_v<Wire, SingleWire> && !std::is_convertible_v<SingleWire, Wire>);

// The misses that a side admits before it polls again, after a first poll phase whose first
// message came at the step first_step and each other one at the step 50.
[[nodiscard]] consteval int misses_before_a_poll(std::uint64_t first_step) {
    detail::ArrivalGuess<8> guess{};
    guess.note_poll(first_step, ::foundation::core::kNoWork);
    while (guess.is_polling())
        guess.note_poll(50, ::foundation::core::kNoWork);
    int misses = 0;
    for (; !guess.is_polling(); ++misses)
        guess.note_miss();
    return misses;
}

// The first question can wait at the first poll of its side.  It tells no arrival, so the
// side keeps its looks as long as a side whose first message came as the others did.  A side
// that measured no far arrival polls again after few misses.
static_assert(misses_before_a_poll(0) == misses_before_a_poll(50));
static_assert(misses_before_a_poll(1) < misses_before_a_poll(50));

// Each poll phase measures again, so one early message of the first phase does not hold the
// limit down for the life of the side.
[[nodiscard]] consteval int misses_after_a_second_phase() {
    detail::ArrivalGuess<8> guess{};
    guess.note_poll(1, ::foundation::core::kNoWork);
    for (int phase = 0; phase < 2; ++phase) {
        while (guess.is_polling())
            guess.note_poll(50, ::foundation::core::kNoWork);
        if (phase == 1) break;
        while (!guess.is_polling())
            guess.note_miss();
    }
    int misses = 0;
    for (; !guess.is_polling(); ++misses)
        guess.note_miss();
    return misses;
}
static_assert(misses_after_a_second_phase() == misses_before_a_poll(50));

// The multiplies before the first look, after a first poll phase in which `waiting` messages
// waited already and each other one came at the step 50.
[[nodiscard]] consteval std::uint64_t start_of_the_looks(int waiting, ::foundation::core::WorkSteps known) {
    detail::ArrivalGuess<8> guess{};
    for (int message = 0; guess.is_polling(); ++message)
        guess.note_poll(message < waiting ? 0 : 50, ::foundation::core::kNoWork);
    return guess.start_after(known).raw();
}

// A message that waited tells no time, so the looks start where they start without it.  When
// each message waited, the side looks at once.
static_assert(start_of_the_looks(5, ::foundation::core::kNoWork) == start_of_the_looks(0, ::foundation::core::kNoWork));
static_assert(start_of_the_looks(0, ::foundation::core::kNoWork) > 0);
static_assert(start_of_the_looks(16, ::foundation::core::kNoWork) == 0);

// No count of a caller makes the chain before the first look longer than its bound.
static_assert(start_of_the_looks(0, ::foundation::core::WorkSteps{std::uint64_t{1000000}})
              == Wire::kMostKnownWork.raw());
static_assert(start_of_the_looks(0, ::foundation::core::WorkSteps{~std::uint64_t{0}}) == Wire::kMostKnownWork.raw());

}  // namespace fixy::concurrent::turn_wire_checks
