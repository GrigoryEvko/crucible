#pragma once

// What a loop asks of a call of a pool: the most ranges, and the order in which
// the map of the call names the members (fixy/concurrent/RangeCall.h).
//
//   MemberOrder::near    the members nearest to the caller first: the order of
//                        a set that lies in one L3 cache
//   MemberOrder::spread  one member on each die in turn: the order of a set
//                        that the memory feeds (the sequence of
//                        fixy/concurrent/SpreadOrder.h)
//
// ParallelismRule of fixy/concurrent/ParallelismRule.h picks both from the size
// of the set.  The count and the order pick the member that takes a range first,
// so they change the speed of a call and no bit of its result.

#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

enum class MemberOrder : std::uint8_t {
    near = 0,
    spread = 1,
};

// A count of the ranges of a call: the most ranges that a caller asks for.
// The pool gives a call at most one range for each member that can take one,
// and at most one for each grain.
struct RangeCountTag final {};
using RangeCount = ::foundation::core::Id<RangeCountTag, std::uint32_t>;

// The most ranges of a call, and the order of the members that take them.  One
// range is the calling thread.
struct CallShape {
    RangeCount most_ranges{1};
    MemberOrder order = MemberOrder::near;

    // The shape with at most one range for each part.  Complexity: O(1).
    [[nodiscard]] constexpr CallShape with_at_most(std::size_t parts) const noexcept {
        if (parts >= most_ranges.raw()) return *this;
        return CallShape{.most_ranges = RangeCount{::foundation::core::wrapping_narrow<std::uint32_t>(parts)},
                         .order = order};
    }
};

}  // namespace fixy::concurrent
