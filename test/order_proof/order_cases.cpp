// The offsets of the segment cases (order_cases.h).

#include "order_cases.h"

#include <fixy/Core.h>

#include <cstddef>

namespace crucible::test::order {

namespace {

// Two empty segments, a short one, and segments to 64 elements.
constexpr ::fixy::FixedArray<std::size_t, 12> kMixedSegments{0, 0, 1, 3, 3, 10, 18, 35, 67, 100, 164, 164};
// A first segment that does not start at the first element.
constexpr ::fixy::FixedArray<std::size_t, 6> kLateSegments{5, 5, 6, 22, 55, 183};
// A segment past a block of 256 elements.
constexpr ::fixy::FixedArray<std::size_t, 4> kLongSegments{0, 257, 258, 260};

}  // namespace

::fixy::View<std::size_t const> segment_offsets(std::size_t list) noexcept {
    if (list == 0) return kMixedSegments.view();
    if (list == 1) return kLateSegments.view();
    if (list == 2) return kLongSegments.view();
    ::fixy::fatal("the segment cases have no list {}", list);
}

}  // namespace crucible::test::order
