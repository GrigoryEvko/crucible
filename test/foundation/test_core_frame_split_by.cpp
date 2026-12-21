// Tests of split_by of foundation/core/Frame.h: the parts of a run at drawn
// cuts cover the run with no gap and no overlap, for a View and for the
// ViewMut of a frame.  The property runs on fixy/check/Property.h, which
// shrinks a failure to a small count and small cuts.  The other doors of
// Frame.h are in test_core_frame.cpp, whose main is part of a test.

#include <foundation/core/Frame.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::FixedArray;
using ::foundation::core::HeapArray;
using ::foundation::core::View;
using ::foundation::core::with_mut;

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

// The cuts of a property test of split_by: each position is a drawn value
// from zero to past the end of the run, in no order, so the door clamps some
// of them.  The position of the cut 0 is not read.
template <std::size_t Parts>
struct DrawnCuts {
    FixedArray<std::size_t, Parts> positions{};

    [[nodiscard]] std::size_t operator()(::foundation::core::Index<Parts> cut) const noexcept {
        return positions.view().at(cut);
    }
};

// One input of the property: the count of the elements of the run and the
// drawn cuts.
template <std::size_t Parts>
struct SplitCase {
    std::size_t count = 0;
    DrawnCuts<Parts> cuts{};
};

// The part of the element at position of a run of the count of the case by
// the clamp of split_by: the last part whose clamped cut is at or before it.
// The oracle of the property test.
template <std::size_t Parts>
[[nodiscard]] std::size_t part_of_position(SplitCase<Parts> const& split, std::size_t position) noexcept {
    std::size_t before = 0;
    std::size_t part = 0;
    std::size_t cut = 0;
    for (std::size_t const wanted : split.cuts.positions.view()) {
        if (cut != 0) {
            std::size_t const clamped = wanted < before ? before : (wanted < split.count ? wanted : split.count);
            if (position >= clamped) part = cut;
            before = clamped;
        }
        ++cut;
    }
    return part;
}

// True when split_by of a run of the count of the case at its cuts gives the
// parts of the oracle.  The parts of a View hold the positions of the run in
// order, each in its part, so they cover the run with no gap and no overlap.
// The parts of a ViewMut write the number of their part into each of their
// elements, and each element then holds the number of its part.
template <std::size_t Parts>
[[nodiscard]] bool split_by_covers(SplitCase<Parts> const& split) noexcept {
    std::size_t const count = split.count;
    DrawnCuts<Parts> const& cuts = split.cuts;
    HeapArray<std::size_t> const positions = ::foundation::core::mint_heap_array_with<std::size_t>(
        allocation(),
        ::foundation::core::HeapCount<std::size_t>::expect_fits(count, "the count of the test fits a layout"),
        [](std::size_t position) noexcept { return position; });
    auto const [... parts] = ::foundation::core::split_by<Parts>(View<std::size_t const>{positions.view()}, cuts);
    std::size_t next = 0;
    std::size_t part = 0;
    bool is_covered = true;
    auto const check_part = [&split, &next, &part, &is_covered](View<std::size_t const> run) noexcept {
        for (std::size_t const value : run) {
            is_covered = is_covered && value == next && part_of_position(split, next) == part;
            ++next;
        }
        ++part;
    };
    (check_part(parts), ...);
    is_covered = is_covered && next == count && part == Parts;

    HeapArray<std::size_t> marks = ::foundation::core::mint_heap_array(
        allocation(), ::foundation::core::HeapCount<std::size_t>::of(positions), Parts);
    marks = with_mut(std::move(marks), [&cuts](auto whole) noexcept {
        auto [... pieces] = ::foundation::core::split_by<Parts>(std::move(whole), cuts);
        std::size_t number = 0;
        auto const mark = [&number](auto piece) noexcept {
            for (std::size_t& element : piece) {
                element = number;
            }
            ++number;
        };
        (mark(std::move(pieces)), ...);
    });
    std::size_t position = 0;
    for (std::size_t const marked : marks.view()) {
        is_covered = is_covered && marked == part_of_position(split, position);
        ++position;
    }
    return is_covered;
}

// The property: split_by covers each run with no gap and no overlap, for
// runs of 0 to 100 elements and drawn cuts.  The count is a value of each
// magnitude, and a value past 100 gives 100, so the small counts and the
// count 100 come often.  A run draws the case before a frame door opens.
template <std::size_t Parts>
void expect_split_by_covers(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan,
                            ::foundation::core::TextView name) {
    property(test, plan, name, RunCount{256}, [](Draw& draw) noexcept {
        std::size_t const drawn_count = draw.magnitude<std::uint8_t>();
        SplitCase<Parts> split{};
        split.count = drawn_count < 100 ? drawn_count : 100;
        for (auto const cut : split.cuts.positions.indices()) {
            std::size_t const position = draw.integer<std::size_t>(0, split.count + 8);
            split.cuts.positions.set(cut, position);
        }
        return split_by_covers(split);
    });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    expect_split_by_covers<1>(test, plan, "split_by into 1 part covers each run");
    expect_split_by_covers<2>(test, plan, "split_by into 2 parts covers each run");
    expect_split_by_covers<3>(test, plan, "split_by into 3 parts covers each run");
    expect_split_by_covers<16>(test, plan, "split_by into 16 parts covers each run");
    ::fixy::check::pass(test, "test_core_frame_split_by: all tests passed\n");
    return 0;
}
