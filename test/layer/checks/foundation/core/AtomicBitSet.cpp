// The compile-time checks of foundation/core/AtomicBitSet.h.

#include <foundation/core/AtomicBitSet.h>

#include <foundation/core/Verbs.h>

#include <cstdint>
#include <type_traits>

namespace foundation::core {

namespace detail::atomic_bit_set_checks {

struct LaneTag final {};
using LaneId = Id<LaneTag, std::uint16_t>;

enum class Hand : std::uint8_t {
    left,
    middle,
    right
};

// A set holds one atomic word for each 64 positions, and nothing more.
static_assert(sizeof(AtomicBitSet<1>) == 8);
static_assert(sizeof(AtomicBitSet<64>) == 8);
static_assert(sizeof(AtomicBitSet<65>) == 16);
static_assert(sizeof(AtomicBitSet<1023, LaneId>) == 128);

// A thread can hold a reference to a set, so a set does not copy and does not
// move.
static_assert(!std::is_copy_constructible_v<AtomicBitSet<8>> && !std::is_move_constructible_v<AtomicBitSet<8>>);
static_assert(!std::is_copy_assignable_v<AtomicBitSet<8>> && !std::is_move_assignable_v<AtomicBitSet<8>>);

// The keys of a set are the keys of a BitSet: an Index of a larger count and a
// raw number take no verb.
static_assert(requires(AtomicBitSet<8>& set) { set.set(Index<8>::check(0).expect("a key")); });
static_assert(!requires(AtomicBitSet<8>& set) { set.set(Index<9>::check(0).expect("a key")); });
static_assert(!requires(AtomicBitSet<8>& set) { set.set(std::size_t{0}); });
static_assert(!requires(AtomicBitSet<3, Hand>& set) { set.set(Index<3>::check(0).expect("a key")); });

// The surface of a set is closed over the shared verbs and the names of the
// family.
inline constexpr TextView atomic_bit_set_names{
    "index_type set reset take test take_first_in claim_first_absent snapshot"};
CRUCIBLE_CLOSED_SURFACE(atomic_bit_set_names, AtomicBitSet<1>);
CRUCIBLE_CLOSED_SURFACE(atomic_bit_set_names, AtomicBitSet<130>);
CRUCIBLE_CLOSED_SURFACE(atomic_bit_set_names, AtomicBitSet<3, Hand>);
CRUCIBLE_CLOSED_SURFACE(atomic_bit_set_names, AtomicBitSet<1023, LaneId>);

}  // namespace detail::atomic_bit_set_checks

}  // namespace foundation::core
