// The compile-time checks of fixy/concurrent/BroadcastRing.h.

#include <fixy/concurrent/BroadcastRing.h>

#include <fixy/Mutation.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::broadcast_ring_checks {

struct RingOwner final {};
using Ring = BroadcastRing<std::uint64_t, 1024, RingOwner>;

// An emptied position of a consumer passed more items than each producer pushes.
static_assert(broadcast_item_limit + 2 * ::fixy::wide_step_limit < ::fixy::wide_start_limit - 1);

// The marks of the ring hold with no fact by hand of a part of it.
static_assert(::foundation::core::detail::synchronized_by_proof_check_v<Ring>);
static_assert(::foundation::transfer::Synchronized<Ring>);

// A position goes to a thread with its holder, two threads do not share one, and nobody
// makes one or copies one.
template <class Position>
inline constexpr bool belongs_to_one_holder =
    ::foundation::transfer::Sendable<Position> && !::foundation::transfer::Shareable<Position>
    && std::is_nothrow_move_constructible_v<Position> && !std::is_copy_constructible_v<Position>
    && !std::is_move_assignable_v<Position> && !std::is_default_constructible_v<Position>;
static_assert(belongs_to_one_holder<Ring::ProducerPosition> && belongs_to_one_holder<Ring::ConsumerPosition>);
static_assert(sizeof(Ring::ProducerPosition) == 24 && sizeof(Ring::ConsumerPosition) == 16);

// The ring has the line of the cursor, an empty one, the cells, and one line for the block of
// the counts.  The count of the consumers is no part of the type, so it adds nothing here.
static_assert(sizeof(Ring) == 64 + 64 + 1024 * sizeof(std::uint64_t) + 64);
static_assert(!std::is_copy_constructible_v<Ring> && !std::is_move_constructible_v<Ring>);
static_assert(!std::is_default_constructible_v<Ring>);

// A count of consumers comes with its bounds, and a ring has at least one.
static_assert(BroadcastConsumerCount::check(0).is_none() && BroadcastConsumerCount::check(1).is_some());

// The facts of the ring as a part that holds items: its cells, which each consumer reads and can lend
// to one body.
static_assert(::foundation::alloc::StatesPlaces<Ring>);
static_assert(Ring::place_facts()
              == ::foundation::alloc::PlaceFacts{.places = ::foundation::core::ElementCount{std::size_t{1024}},
                                                 .enders = ::foundation::alloc::SideCount::each,
                                                 .order = ::foundation::alloc::EndOrder::first_in_first_out,
                                                 .held_by_ender = ::foundation::core::ElementCount{std::size_t{1024}}});

}  // namespace fixy::concurrent::detail::broadcast_ring_checks
