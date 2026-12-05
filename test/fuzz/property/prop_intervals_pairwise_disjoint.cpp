// ═══════════════════════════════════════════════════════════════════
// prop_intervals_pairwise_disjoint.cpp — differential-oracle fuzzer for
// foundation::decide::intervals_pairwise_disjoint
// (foundation/contracts/Decide.h).
//
// The memory plan checks its live set with intervals_pairwise_disjoint, so a
// wrong answer passes a plan whose slots overlap.  The production form
// tests each pair of intervals.  The oracle reaches the answer by a
// different route: it refuses a malformed interval, drops each empty
// interval, sorts the remaining intervals by their low end, and requires
// that each interval ends at or before the start of the next one.  A
// divergence on any input is a defect of one of the two.
//
// The ends come from a narrow range, so overlaps, touching ends, empty
// intervals and malformed intervals all occur often.  Half of the rounds lay
// the intervals end to end with gaps, so the accepting answer is common, and
// such a set must pass.  Half of those rounds reverse the order of the
// intervals, because the answer must not depend on the order.
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <fixy/Core.h>
#include <foundation/contracts/Decide.h>

#include <cstdint>

namespace {

using crucible::fuzz::prop::Draw;
using Interval = ::foundation::decide::Interval<std::uint64_t>;

// The largest count of intervals in one set.
constexpr std::uint32_t kMaxIntervals = 8;

// The count of the sets that one run of ctest checks.
constexpr std::uint64_t kCases = 10000;

using Intervals = ::fixy::FixedList<Interval, kMaxIntervals>;
using IntervalIndex = ::fixy::Index<kMaxIntervals>;

struct IntervalSet {
    Intervals intervals{};
    bool is_disjoint_by_construction = false;
};

// The oracle.  The sort is an insertion sort, which is quadratic and
// correct by inspection for at most kMaxIntervals intervals.  Complexity:
// O(n^2) for n intervals.
[[nodiscard]] bool are_disjoint_by_sweep(::fixy::View<Interval const> intervals) noexcept {
    Intervals occupied{};
    for (Interval const& interval : intervals) {
        if (interval.hi < interval.lo) return false;
        if (interval.lo == interval.hi) continue;
        // The interval goes before the first one with a larger low end.
        std::size_t position = 0;
        for (Interval const& placed : occupied) {
            if (interval.lo < placed.lo) break;
            ++position;
        }
        occupied.insert(IntervalIndex::check(position).expect("occupied holds fewer intervals than the set"), interval)
            .expect("occupied holds at most the intervals of the set");
    }
    std::uint64_t end_of_last = 0;
    bool has_last = false;
    for (Interval const& interval : occupied.view()) {
        if (has_last && interval.lo < end_of_last) return false;
        end_of_last = interval.hi;
        has_last = true;
    }
    return true;
}

// The set of a round, with the intervals in reverse order.
[[nodiscard]] Intervals reversed(Intervals const& intervals) noexcept {
    Intervals result{};
    for (Interval const& interval : intervals.view().reverse()) {
        static_cast<void>(result.append(interval).expect("the reverse holds the same count"));
    }
    return result;
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible::fuzz::prop;
    using ::foundation::decide::intervals_pairwise_disjoint;

    holds_on_each(
        test, plan, "intervals_pairwise_disjoint", RunCount{kCases},
        // ── Generator: intervals end to end, or intervals with free ends ──
        [](Draw& draw) noexcept -> IntervalSet {
            IntervalSet set{};
            const std::uint32_t count = draw.integer<std::uint32_t>(0, kMaxIntervals);
            set.is_disjoint_by_construction = draw.boolean();
            const bool is_reversed = draw.boolean();
            std::uint64_t cursor = 0;
            for (std::uint32_t index = 0; index < count; ++index) {
                Interval interval{};
                if (set.is_disjoint_by_construction) {
                    interval.lo = cursor + draw.integer<std::uint64_t>(0, 3);
                    interval.hi = interval.lo + draw.integer<std::uint64_t>(0, 7);
                    cursor = interval.hi;
                } else {
                    interval.lo = draw.integer<std::uint64_t>(0, 127);
                    interval.hi = draw.integer<std::uint64_t>(0, 127);
                }
                static_cast<void>(set.intervals.append(interval).expect("a set holds at most kMaxIntervals intervals"));
            }
            if (set.is_disjoint_by_construction && is_reversed) set.intervals = reversed(set.intervals);
            return set;
        },
        // ── Property: the two answers agree, and a laid set passes ──
        [](IntervalSet const& set) noexcept -> bool {
            const bool answer = intervals_pairwise_disjoint(set.intervals.view());
            if (answer != are_disjoint_by_sweep(set.intervals.view())) return false;
            return !set.is_disjoint_by_construction || answer;
        });
    return 0;
}
