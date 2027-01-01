// The compile-time checks of fixy/concurrent/MpscRing.h.

#include <fixy/concurrent/MpscRing.h>

#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

namespace fixy::concurrent::detail::mpsc_ring_checks {

struct RingOwner final {};
using Ring = MpscRing<int, 64, RingOwner>;

// The facts of the ring as a part that holds items.
static_assert(::foundation::alloc::StatesPlaces<Ring>);
static_assert(Ring::place_facts()
              == ::foundation::alloc::PlaceFacts{.places = ::foundation::core::ElementCount{std::size_t{64}},
                                                 .starters = ::foundation::alloc::SideCount::many,
                                                 .order = ::foundation::alloc::EndOrder::first_in_first_out});

}  // namespace fixy::concurrent::detail::mpsc_ring_checks
