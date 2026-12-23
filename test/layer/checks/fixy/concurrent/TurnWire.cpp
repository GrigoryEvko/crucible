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

// The longest chain before a look is that of the guess of the side.
static_assert(Wire::kMostKnownWork.raw() == detail::kLongestWait.raw());

}  // namespace fixy::concurrent::turn_wire_checks
