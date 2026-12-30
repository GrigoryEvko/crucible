// The compile-time checks of crucible/perf/CounterDelta.h.

#include <crucible/perf/CounterDelta.h>

namespace crucible::perf {

struct TwoCounters {
    uint64_t waits = 0;
    uint64_t wakes = 0;
};

// Each counter has its growth.  A caller that changed the places of the two readings
// gets zero for a counter that grew.
[[nodiscard]] consteval bool gives_the_growth_of_each_counter() {
    const TwoCounters older{.waits = 3, .wakes = 10};
    const TwoCounters newer{.waits = 8, .wakes = 10};
    const TwoCounters grown = growth_between(older, newer);
    const TwoCounters swapped = growth_between(newer, older);
    return grown.waits == 5 && grown.wakes == 0 && swapped.waits == 0 && swapped.wakes == 0;
}
static_assert(gives_the_growth_of_each_counter());

}  // namespace crucible::perf
