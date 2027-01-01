// The compile-time checks of fixy/concurrent/MpmcRing.h.

#include <fixy/concurrent/MpmcRing.h>

#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

namespace fixy::concurrent::detail::mpmc_ring_checks {

using Ring = MpmcRing<int, 64>;

// The facts of the ring as a part that holds items.
static_assert(::foundation::alloc::StatesPlaces<Ring>);
static_assert(Ring::place_facts()
              == ::foundation::alloc::PlaceFacts{.places = ::foundation::core::ElementCount{std::size_t{64}},
                                                 .starters = ::foundation::alloc::SideCount::many,
                                                 .enders = ::foundation::alloc::SideCount::many});

}  // namespace fixy::concurrent::detail::mpmc_ring_checks
