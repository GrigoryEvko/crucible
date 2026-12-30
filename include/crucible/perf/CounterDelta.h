#pragma once

// The growth of the counters between two readings of one source.

#include <fixy/Core.h>
#include <foundation/core/FieldPairs.h>

#include <cstdint>

namespace crucible::perf {

// The rule of the difference of two readings.  Each counter only grows, so an ordered
// difference never goes below zero.  The saturation gives zero to a caller that changed
// the places of the two readings.
struct CounterGrowth {
    [[nodiscard]] constexpr uint64_t operator()(uint64_t newer, uint64_t older) const noexcept {
        return ::fixy::saturating_sub(newer, older);
    }
};

// The growth of each counter of a reading.  The function reads the counters by
// reflection, so a counter that a person adds to a reading is in the growth too.  A
// field that is no counter stops the build with its name.
template <class Reading>
[[nodiscard]] constexpr Reading growth_between(const Reading& older, const Reading& newer) noexcept {
    return ::foundation::core::combine_fields<CounterGrowth>(newer, older);
}

}  // namespace crucible::perf
