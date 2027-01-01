// The compile-time checks of fixy/concurrent/ChaseLevDeque.h.

#include <fixy/concurrent/ChaseLevDeque.h>

#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Quantity.h>

#include <cstddef>

namespace fixy::concurrent::detail::chase_lev_deque_checks {

using Deque = ChaseLevDeque<TaskIndex, 32>;

// The facts of the deque as a part that holds items.  One thread pushes, and many take.
static_assert(::foundation::alloc::StatesPlaces<Deque>);
static_assert(Deque::place_facts()
              == ::foundation::alloc::PlaceFacts{.places = ::foundation::core::ElementCount{std::size_t{32}},
                                                 .enders = ::foundation::alloc::SideCount::many});

}  // namespace fixy::concurrent::detail::chase_lev_deque_checks
