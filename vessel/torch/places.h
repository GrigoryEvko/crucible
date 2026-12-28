#pragma once

// A walk over the places below a count, for the runs of CPython that have a count
// and a read at a place, such as a tuple and a list.

#include <fixy/Core.h>

#include <cstddef>

namespace crucible::vessel {

// The first place below count for which is_found gives true, or none.  The walk
// stops there.  Linear in count.
template <class IsFound>
[[nodiscard]] constexpr ::fixy::Option<std::ptrdiff_t> find_place(std::ptrdiff_t count, IsFound&& is_found) {
    for (std::ptrdiff_t place = 0; place < count; ++place) {
        if (is_found(place)) return ::fixy::some(place);
    }
    return ::fixy::none;
}

// True when holds gives true for each place below count.  The walk stops at the
// first false.  Linear in count.
template <class Holds>
[[nodiscard]] constexpr bool holds_each(std::ptrdiff_t count, Holds&& holds) {
    return find_place(count, [&](std::ptrdiff_t place) { return !holds(place); }).is_none();
}

}  // namespace crucible::vessel
