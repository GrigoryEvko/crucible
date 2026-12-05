// Tests of the element verbs of the Region family: is_empty(), first(),
// last() and contains() of a View, the doors swap_at and copy_within of a
// ViewMut, and swap() of two FixedArrays.  Each property compares a verb with
// a read or a write at the proven indexes of an array, which is the model,
// on the inputs of a property of fixy/check/Property.h.  A property that
// fails shrinks to a small input.

#include <foundation/core/Array.h>
#include <foundation/core/Keyed.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/effects/Effect.h>

#include "property_main.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::copy_within;
using ::foundation::core::CopySource;
using ::foundation::core::CopyTarget;
using ::foundation::core::ElementCount;
using ::foundation::core::FixedArray;
using ::foundation::core::HeapArray;
using ::foundation::core::Index;
using ::foundation::core::index;
using ::foundation::core::swap_at;
using ::foundation::core::View;

[[nodiscard]] ::foundation::effects::Alloc allocation() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

constexpr std::size_t run_size = 48;

using Run = FixedArray<std::uint32_t, run_size>;

// The count of the runs of each property.
constexpr std::uint64_t trial_count = 2048;

// The element of the model at a position below the size of the run.
[[nodiscard]] std::uint32_t element_at(Run const& run, std::size_t position) {
    return run.at(Index<run_size>::check(position).expect("the position is below the size of the run"));
}

// Fills the run with drawn values.  The values are below value_bound, so a
// run holds some values more than one time, and a drawn value is an element
// of the run in some runs and no element in the others.
constexpr std::uint32_t value_bound = 16;

void fill_with_draws(Run& run, Draw& draw) noexcept {
    for (Index<run_size> const index : run.indices()) {
        run.set(index, draw.integer<std::uint32_t>(0, value_bound - 1));
    }
}

// A window of the run: an offset, and a count that is zero in about one draw
// of empty_odds.  So the property reads the empty window many times.
struct DrawnWindow {
    std::size_t offset = 0;
    std::size_t count = 0;
};

[[nodiscard]] DrawnWindow draw_window(Draw& draw, std::uint32_t empty_odds) noexcept {
    std::size_t const offset = draw.integer<std::size_t>(0, run_size);
    bool const is_empty = draw.integer<std::uint32_t>(0, empty_odds - 1U) == 0;
    return DrawnWindow{offset, is_empty ? 0 : draw.integer<std::size_t>(0, run_size - offset)};
}

void test_is_empty_of_a_view() {
    View<int const> const none{};
    CRUCIBLE_TEST_ASSERT(kTest, none.is_empty());
    FixedArray<int, 3> const values{1, 2, 3};
    CRUCIBLE_TEST_ASSERT(kTest, !values.view().is_empty());
    View<int const> const all{values.view()};
    CRUCIBLE_TEST_ASSERT(kTest, !all.is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, all.window(3, 0).expect("the empty window at the end fits").is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, !all.window(2, 1).expect("the last element fits").is_empty());
    CRUCIBLE_TEST_ASSERT(kTest, all.prefix_up_to(0).is_empty());
}

// The property: is_empty() of each window of a run agrees with its count.
void test_is_empty_agrees_with_the_count(PropertyPlan const& plan) {
    Run const run{};
    property(kTest, plan, "is_empty agrees with the count", RunCount{trial_count}, [&run](Draw& draw) noexcept {
        DrawnWindow const drawn = draw_window(draw, 4);
        View<std::uint32_t const> const window = run.view().window(drawn.offset, drawn.count).expect("the window fits");
        return window.is_empty() == (drawn.count == 0) && window.is_empty() == (window.size() == 0);
    });
}

void test_first_and_last_of_a_view() {
    View<int const> const none{};
    CRUCIBLE_TEST_ASSERT(kTest, none.first().is_none() && none.last().is_none());

    FixedArray<int, 4> const values{10, 20, 30, 40};
    CRUCIBLE_TEST_ASSERT(kTest, *values.view().first().expect("a View of four elements has a first one") == 10);
    CRUCIBLE_TEST_ASSERT(kTest, *values.view().last().expect("a View of four elements has a last one") == 40);

    View<int const> const all{values.view()};
    CRUCIBLE_TEST_ASSERT(kTest, *all.first().expect("the View holds four elements") == 10);
    CRUCIBLE_TEST_ASSERT(kTest, *all.last().expect("the View holds four elements") == 40);
    View<int const> const end = all.window(4, 0).expect("the empty window at the end fits");
    CRUCIBLE_TEST_ASSERT(kTest, end.first().is_none() && end.last().is_none());

    // A View of one element gives that element two times, and each Ref names
    // the element of the array, not a copy.
    View<int const> const one = all.window(2, 1).expect("one element fits");
    auto const first = one.first().expect("the View holds one element");
    auto const last = one.last().expect("the View holds one element");
    CRUCIBLE_TEST_ASSERT(kTest, *first == 30 && *last == 30);
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::offset_of(all, *first).expect("an element of the array") == 2);
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::offset_of(all, *last).expect("an element of the array") == 2);
}

// The property: first() and last() of each window of a run give the elements
// of the model at the first and at the last position of the window, as
// get() gives them, and no value for an empty window.
void test_first_and_last_agree_with_the_index_model(PropertyPlan const& plan) {
    property(kTest, plan, "first and last agree with the index model", RunCount{trial_count}, [](Draw& draw) noexcept {
        Run run{};
        fill_with_draws(run, draw);
        DrawnWindow const drawn = draw_window(draw, 4);
        View<std::uint32_t const> const window = run.view().window(drawn.offset, drawn.count).expect("the window fits");
        if (drawn.count == 0) {
            return window.first().is_none() && window.last().is_none();
        }
        std::size_t const last_position = drawn.offset + drawn.count - 1;
        auto const first = window.first().expect("a window with an element has a first one");
        auto const last = window.last().expect("a window with an element has a last one");
        return *first == element_at(run, drawn.offset) && *last == element_at(run, last_position)
            && ::foundation::core::offset_of(run.view(), *first).expect("an element") == drawn.offset
            && ::foundation::core::offset_of(run.view(), *last).expect("an element") == last_position
            && *window.get(0).expect("the first position") == *first
            && *window.get(drawn.count - 1).expect("the last position") == *last;
    });
}

// A class of two parts that takes equal from its parts.
struct[[= ::foundation::core::derive_protocol{}]] Point final {
    std::int32_t across = 0;
    std::int32_t down = 0;
};

void test_contains_of_a_view() {
    View<int const> const none{};
    CRUCIBLE_TEST_ASSERT(kTest, !none.contains(0));

    FixedArray<int, 5> const values{3, 1, 4, 1, 5};
    CRUCIBLE_TEST_ASSERT(kTest, values.view().contains(4) && !values.view().contains(9));
    View<int const> const all{values.view()};
    CRUCIBLE_TEST_ASSERT(kTest, all.contains(3) && all.contains(1) && all.contains(5));
    CRUCIBLE_TEST_ASSERT(kTest, !all.contains(2) && !all.contains(0) && !all.contains(-1));

    // A window holds only its own elements.
    View<int const> const middle = all.window(1, 3).expect("three elements fit");
    CRUCIBLE_TEST_ASSERT(kTest, middle.contains(1) && middle.contains(4));
    CRUCIBLE_TEST_ASSERT(kTest, !middle.contains(3) && !middle.contains(5));
    CRUCIBLE_TEST_ASSERT(kTest, !all.window(5, 0).expect("the empty window at the end fits").contains(5));

    // The View of the run of a frame reads the elements that the frame holds.
    FixedArray<int, 2> const pair = ::foundation::core::build_fixed_array<int, 2>([](auto run) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, run.view().contains(0) && !run.view().contains(7));
        ::foundation::core::fill(std::move(run), 7);
    });
    CRUCIBLE_TEST_ASSERT(kTest, pair.view().contains(7) && !pair.view().contains(0));

    // A float compares by its bits: the two zeros differ, and the canonical
    // NaN equals itself.
    double const nan = ::foundation::core::quiet_nan_of<double>;
    FixedArray<double, 3> const reals{0.0, 1.5, nan};
    CRUCIBLE_TEST_ASSERT(kTest, reals.view().contains(0.0) && reals.view().contains(1.5) && reals.view().contains(nan));
    CRUCIBLE_TEST_ASSERT(kTest, !reals.view().contains(-0.0) && !reals.view().contains(2.5));

    // A class takes the equal of its parts.
    FixedArray<Point, 2> const points{Point{1, 2}, Point{3, 4}};
    CRUCIBLE_TEST_ASSERT(kTest, points.view().contains(Point{3, 4}) && !points.view().contains(Point{4, 3}));
}

// The property: contains() of each window of a run is true when the model
// holds the value at a position of the window, and it agrees with find().
void test_contains_agrees_with_the_index_model(PropertyPlan const& plan) {
    std::uint64_t found_count = 0;
    std::uint64_t run_count = 0;
    property(kTest, plan, "contains agrees with the index model", RunCount{trial_count},
             [&found_count, &run_count](Draw& draw) noexcept {
                 Run run{};
                 fill_with_draws(run, draw);
                 DrawnWindow const drawn = draw_window(draw, 8);
                 // One value of eight is at or above the bound of the elements,
                 // so no run holds it.
                 std::uint32_t const value = draw.integer<std::uint32_t>(0, value_bound + value_bound / 8 - 1);
                 View<std::uint32_t const> const window =
                     run.view().window(drawn.offset, drawn.count).expect("the window fits");

                 bool is_in_model = false;
                 for (std::size_t position = drawn.offset; position < drawn.offset + drawn.count; ++position) {
                     if (element_at(run, position) == value) {
                         is_in_model = true;
                     }
                 }
                 found_count += is_in_model ? 1U : 0U;
                 ++run_count;
                 return window.contains(value) == is_in_model
                     && window.contains(value) == ::foundation::core::find(window, value).is_some();
             });
    // The draws give the two answers many times.
    CRUCIBLE_TEST_ASSERT(kTest, found_count > run_count / 8 && found_count < run_count - run_count / 8);
}

// An element that only moves.  Its move assignment refuses a move of an
// element into itself, so a swap of one position with itself must make no
// such move.  The assignment marks its source, and a target with the mark is
// the source.
struct Token final {
    int label = 0;
    bool is_source = false;

    constexpr Token() noexcept = default;
    constexpr Token(Token&& other) noexcept : label{other.label} { other.label = -1; }
    Token& operator=(Token&& other) noexcept {
        other.is_source = true;
        CRUCIBLE_TEST_ASSERT(kTest, !is_source);
        other.is_source = false;
        label = other.label;
        other.label = -1;
        return *this;
    }
    Token(Token const&) = delete("a token only moves");
    Token& operator=(Token const&) = delete("a token only moves");
};

void test_swap_of_a_fixed_run() {
    auto values =
        ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 4>, FixedArray<int, 4>{1, 2, 3, 4});
    values.with_mut([](auto run) noexcept {
        swap_at(run, index<0>(), index<3>());
        // One index two times keeps the element.
        swap_at(run, index<1>(), index<1>());
        // A position from data takes the check of an Index first.
        Index<4> const third = Index<4>::check(2).expect("2 is below 4");
        swap_at(run, third, index<1>());
    });
    FixedArray<int, 4> const reversed{4, 3, 2, 1};
    bool const is_reversed =
        values.with_view([&reversed](auto run) noexcept { return ::foundation::core::equal(run, reversed.view()); });
    CRUCIBLE_TEST_ASSERT(kTest, is_reversed);

    // An element that only moves keeps its value at one index two times, and
    // the swap makes no move of an element into itself.
    FixedArray<Token, 3> const tokens = ::foundation::core::build_fixed_array<Token, 3>([](auto run) noexcept {
        int label = 10;
        for (Token& token : run) {
            token.label = label;
            label += 10;
        }
        swap_at(run, index<2>(), index<2>());
        swap_at(run, index<0>(), index<2>());
    });
    CRUCIBLE_TEST_ASSERT(kTest, tokens.at(index<0>()).label == 30 && tokens.at(index<1>()).label == 20);
    CRUCIBLE_TEST_ASSERT(kTest, tokens.at(index<2>()).label == 10);
}

void test_swap_of_a_dynamic_run() {
    FixedArray<int, 5> const source{1, 2, 3, 4, 5};
    HeapArray<int> values = ::foundation::core::mint_heap_array_copy<int>(allocation(), source.view());
    values = ::foundation::core::with_mut(std::move(values), [](auto run) noexcept {
        swap_at(run, ElementCount{0}, ElementCount{4}).expect("the two offsets are below the count");
        swap_at(run, ElementCount{3}, ElementCount{1}).expect("the two offsets are below the count");
        swap_at(run, ElementCount{2}, ElementCount{2}).expect("one offset two times is below the count");
        // An offset at the count or past it gives the error, in each
        // position of the call, and the door then writes nothing.
        CRUCIBLE_TEST_ASSERT(kTest, swap_at(run, ElementCount{0}, ElementCount{5}).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, swap_at(run, ElementCount{5}, ElementCount{0}).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, swap_at(run, ElementCount{5}, ElementCount{5}).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, swap_at(run, ElementCount{6}, ElementCount{1}).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, swap_at(run, ElementCount{1}, ElementCount{~std::size_t{0}}).is_err());
    });
    FixedArray<int, 5> const reversed{5, 4, 3, 2, 1};
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::equal(values.view(), reversed.view()));

    // A run of no element refuses each offset.
    HeapArray<int> none{};
    none = ::foundation::core::with_mut(std::move(none), [](auto run) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, swap_at(run, ElementCount{0}, ElementCount{0}).is_err());
    });
    CRUCIBLE_TEST_ASSERT(kTest, none.size() == 0);

    // The run of a fixed extent as a ViewMut of a dynamic extent takes the
    // checked form.
    FixedArray<int, 3> const built = ::foundation::core::build_fixed_array<int, 3>([](auto run) noexcept {
        using Dynamic = ::foundation::core::ViewMut<int, typename decltype(run)::brand_type>;
        Dynamic dynamic{std::move(run)};
        auto first = dynamic.get_mut(0).expect("the run holds three elements");
        *first = 7;
        swap_at(dynamic, ElementCount{0}, ElementCount{2}).expect("the two offsets are below the count");
        CRUCIBLE_TEST_ASSERT(kTest, swap_at(dynamic, ElementCount{0}, ElementCount{3}).is_err());
    });
    CRUCIBLE_TEST_ASSERT(kTest, built == (FixedArray<int, 3>{0, 0, 7}));

    // An element that only moves keeps its value at one offset two times,
    // and the swap makes no move of an element into itself.
    FixedArray<Token, 2> const tokens = ::foundation::core::build_fixed_array<Token, 2>([](auto run) noexcept {
        using Dynamic = ::foundation::core::ViewMut<Token, typename decltype(run)::brand_type>;
        Dynamic dynamic{std::move(run)};
        int label = 10;
        for (Token& token : dynamic) {
            token.label = label;
            label += 10;
        }
        swap_at(dynamic, ElementCount{1}, ElementCount{1}).expect("one offset two times is below the count");
        swap_at(dynamic, ElementCount{1}, ElementCount{0}).expect("the two offsets are below the count");
    });
    CRUCIBLE_TEST_ASSERT(kTest, tokens.at(index<0>()).label == 20 && tokens.at(index<1>()).label == 10);
}

// The count of the writes of one run of a property.
constexpr std::size_t steps_in_a_trial = 24;

// The numbers of the writes of one run, drawn before the frame opens: a
// frame door refuses a body that holds the Draw.  Each write takes up to
// three numbers.
using StepNumbers = FixedArray<std::size_t, 3 * steps_in_a_trial>;

// The number at position of the numbers of the writes of one run.
[[nodiscard]] std::size_t number_at(StepNumbers const& numbers, std::size_t position) noexcept {
    return numbers.at(Index<3 * steps_in_a_trial>::check(position).expect("a position below the count of numbers"));
}

// The numbers of the writes of one run, each from 0 to highest.
[[nodiscard]] StepNumbers draw_step_numbers(Draw& draw, std::size_t highest) noexcept {
    StepNumbers numbers{};
    for (Index<3 * steps_in_a_trial> const position : numbers.indices()) {
        numbers.set(position, draw.integer<std::size_t>(0, highest));
    }
    return numbers;
}

// The property: after some swaps at proven indexes, the run of a frame of a
// fixed extent holds the elements of the model, which exchanges the same two
// elements with at() and set().
void test_swap_of_a_fixed_run_agrees_with_the_index_model(PropertyPlan const& plan) {
    property(kTest, plan, "a swap of a fixed run agrees with the index model", RunCount{trial_count / 8},
             [](Draw& draw) noexcept {
                 Run model{};
                 fill_with_draws(model, draw);
                 StepNumbers const numbers = draw_step_numbers(draw, run_size - 1);
                 auto subject = ::foundation::core::mint_keyed(
                     ::foundation::core::fixed_array_owner<std::uint32_t, run_size>, model);
                 subject.with_mut([&model, &numbers](auto run) noexcept {
                     for (std::size_t step = 0; step < steps_in_a_trial; ++step) {
                         Index<run_size> const first =
                             Index<run_size>::check(number_at(numbers, 2 * step)).expect("below the size");
                         Index<run_size> const second =
                             Index<run_size>::check(number_at(numbers, 2 * step + 1)).expect("below the size");
                         swap_at(run, first, second);
                         std::uint32_t const held = model.at(first);
                         model.set(first, model.at(second));
                         model.set(second, held);
                     }
                 });
                 return subject.with_view(
                     [&model](auto run) noexcept { return ::foundation::core::equal(run, model.view()); });
             });
}

// The property: the swaps of a run of a dynamic extent exchange the same two
// elements as the model, and a swap with an offset at or past the count gives
// the error and changes no element.
void test_swap_of_a_dynamic_run_agrees_with_the_index_model(PropertyPlan const& plan) {
    std::uint64_t refused_count = 0;
    property(kTest, plan, "a swap of a dynamic run agrees with the index model", RunCount{trial_count / 8},
             [&refused_count](Draw& draw) noexcept {
                 Run model{};
                 fill_with_draws(model, draw);
                 std::size_t const size = draw.integer<std::size_t>(0, run_size);
                 // Each offset goes two positions past the count, so some swaps
                 // name no element.
                 StepNumbers const numbers = draw_step_numbers(draw, size + 1);
                 View<std::uint32_t const> const prefix = model.view().prefix_up_to(size);
                 HeapArray<std::uint32_t> subject =
                     ::foundation::core::mint_heap_array_copy<std::uint32_t>(allocation(), prefix);
                 bool is_agreed = true;
                 subject = ::foundation::core::with_mut(
                     std::move(subject), [&model, &numbers, &refused_count, &is_agreed, size](auto run) noexcept {
                         for (std::size_t step = 0; step < steps_in_a_trial; ++step) {
                             std::size_t const first = number_at(numbers, 2 * step);
                             std::size_t const second = number_at(numbers, 2 * step + 1);
                             bool const is_swapped = swap_at(run, ElementCount{first}, ElementCount{second}).is_ok();
                             is_agreed = is_agreed && is_swapped == (first < size && second < size);
                             if (!is_swapped) {
                                 ++refused_count;
                                 continue;
                             }
                             Index<run_size> const left = Index<run_size>::check(first).expect("below the size");
                             Index<run_size> const right = Index<run_size>::check(second).expect("below the size");
                             std::uint32_t const held = model.at(left);
                             model.set(left, model.at(right));
                             model.set(right, held);
                         }
                     });
                 return is_agreed && ::foundation::core::equal(subject.view(), model.view().prefix_up_to(size));
             });
    CRUCIBLE_TEST_ASSERT(kTest, refused_count > 0);
}

// The two offsets of copy_within from two numbers, in their roles.
[[nodiscard]] CopySource read_from(std::size_t offset) noexcept { return CopySource{ElementCount{offset}}; }
[[nodiscard]] CopyTarget write_at(std::size_t offset) noexcept { return CopyTarget{ElementCount{offset}}; }

void test_copy_within_of_a_run() {
    FixedArray<int, 8> const source{1, 2, 3, 4, 5, 6, 7, 8};
    HeapArray<int> values = ::foundation::core::mint_heap_array_copy<int>(allocation(), source.view());
    values = ::foundation::core::with_mut(std::move(values), [](auto run) noexcept {
        // Two windows that share no element: 1 2 3 4 5 6 1 2.
        copy_within(run, read_from(0), ElementCount{2}, write_at(6)).expect("the two windows fit");
        // The target starts inside the source: 1 2 1 2 3 4 1 2.
        copy_within(run, read_from(0), ElementCount{4}, write_at(2)).expect("the two windows fit");
        // The target starts before the source and ends inside it: 1 2 3 4 1 4 1 2.
        copy_within(run, read_from(3), ElementCount{4}, write_at(1)).expect("the two windows fit");
        // One window two times, the whole run, and a count of zero at each
        // end of the run change no element.
        copy_within(run, read_from(2), ElementCount{3}, write_at(2)).expect("the two windows fit");
        copy_within(run, read_from(0), ElementCount{8}, write_at(0)).expect("the whole run fits");
        copy_within(run, read_from(8), ElementCount{0}, write_at(8)).expect("no element fits at the count");
        copy_within(run, read_from(0), ElementCount{0}, write_at(8)).expect("no element fits at each offset");
        // A window that does not fit gives the error, for the source and for
        // the target, and the door then writes nothing.
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(9), ElementCount{0}, write_at(0)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(0), ElementCount{0}, write_at(9)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(8), ElementCount{1}, write_at(0)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(0), ElementCount{1}, write_at(8)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(0), ElementCount{9}, write_at(0)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(4), ElementCount{5}, write_at(0)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(0), ElementCount{5}, write_at(4)).is_err());
        // A count and an offset near the largest number do not wrap.
        std::size_t const largest = ~std::size_t{0};
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(1), ElementCount{largest}, write_at(0)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(largest), ElementCount{2}, write_at(0)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(0), ElementCount{2}, write_at(largest)).is_err());
    });
    FixedArray<int, 8> const expected{1, 2, 3, 4, 1, 4, 1, 2};
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::equal(values.view(), expected.view()));

    // A run of no element takes only a count of zero at the offset zero.
    HeapArray<int> none{};
    none = ::foundation::core::with_mut(std::move(none), [](auto run) noexcept {
        copy_within(run, read_from(0), ElementCount{0}, write_at(0)).expect("no element fits in no run");
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(0), ElementCount{1}, write_at(0)).is_err());
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(1), ElementCount{0}, write_at(0)).is_err());
    });
    CRUCIBLE_TEST_ASSERT(kTest, none.size() == 0);

    // A run of a fixed extent takes the same door: the rest of a buffer
    // moves to its front.
    auto buffer = ::foundation::core::mint_keyed(::foundation::core::fixed_array_owner<int, 6>,
                                                 FixedArray<int, 6>{9, 9, 9, 9, 5, 6});
    buffer.with_mut([](auto run) noexcept {
        copy_within(run, read_from(4), ElementCount{2}, write_at(0)).expect("the two windows fit");
        CRUCIBLE_TEST_ASSERT(kTest, copy_within(run, read_from(4), ElementCount{3}, write_at(0)).is_err());
    });
    FixedArray<int, 6> const moved{5, 6, 9, 9, 5, 6};
    bool const is_moved =
        buffer.with_view([&moved](auto run) noexcept { return ::foundation::core::equal(run, moved.view()); });
    CRUCIBLE_TEST_ASSERT(kTest, is_moved);
}

// The property: after some copies inside a run, the run holds the elements of
// the model.  The model reads each element of the source window from a copy
// of the whole run, so an overlap of the two windows does not change what it
// reads.  A copy with a window that does not fit gives the error and changes
// no element.
void test_copy_within_agrees_with_the_index_model(PropertyPlan const& plan) {
    std::uint64_t refused_count = 0;
    std::uint64_t overlap_count = 0;
    property(
        kTest, plan, "copy_within agrees with the index model", RunCount{trial_count / 8},
        [&refused_count, &overlap_count](Draw& draw) noexcept {
            Run model{};
            fill_with_draws(model, draw);
            std::size_t const size = draw.integer<std::size_t>(0, run_size);
            // Each number goes two positions past the count, so some windows
            // do not fit.
            StepNumbers const numbers = draw_step_numbers(draw, size + 1);
            HeapArray<std::uint32_t> subject =
                ::foundation::core::mint_heap_array_copy<std::uint32_t>(allocation(), model.view().prefix_up_to(size));
            bool is_agreed = true;
            subject = ::foundation::core::with_mut(std::move(subject), [&model, &numbers, &refused_count,
                                                                        &overlap_count, &is_agreed,
                                                                        size](auto run) noexcept {
                for (std::size_t step = 0; step < steps_in_a_trial; ++step) {
                    std::size_t const from = number_at(numbers, 3 * step);
                    std::size_t const to = number_at(numbers, 3 * step + 1);
                    std::size_t const count = number_at(numbers, 3 * step + 2);
                    bool const fits = from <= size && count <= size - from && to <= size && count <= size - to;
                    bool const is_copied = copy_within(run, read_from(from), ElementCount{count}, write_at(to)).is_ok();
                    is_agreed = is_agreed && is_copied == fits;
                    if (!is_copied) {
                        ++refused_count;
                        continue;
                    }
                    if (count != 0 && from != to && from < to + count && to < from + count) {
                        ++overlap_count;
                    }
                    Run const before = model;
                    std::size_t read_position = from;
                    std::size_t write_position = to;
                    for (std::size_t copied = 0; copied < count; ++copied) {
                        Index<run_size> const source = Index<run_size>::check(read_position).expect("below the size");
                        Index<run_size> const target = Index<run_size>::check(write_position).expect("below the size");
                        model.set(target, before.at(source));
                        ++read_position;
                        ++write_position;
                    }
                }
            });
            return is_agreed && ::foundation::core::equal(subject.view(), model.view().prefix_up_to(size));
        });
    // The draws give windows that do not fit, and windows that overlap.
    CRUCIBLE_TEST_ASSERT(kTest, refused_count > 0 && overlap_count > 0);
}

// An array of two tokens with the labels first_label and first_label + 10.
[[nodiscard]] FixedArray<Token, 2> build_tokens(int first_label) {
    return ::foundation::core::build_fixed_array<Token, 2>([first_label](auto run) noexcept {
        int label = first_label;
        for (Token& token : run) {
            token.label = label;
            label += 10;
        }
    });
}

void test_swap_of_two_arrays() {
    FixedArray<int, 4> left{1, 2, 3, 4};
    FixedArray<int, 4> right{5, 6, 7, 8};
    left.swap(right);
    CRUCIBLE_TEST_ASSERT(kTest, left == (FixedArray<int, 4>{5, 6, 7, 8}) && right == (FixedArray<int, 4>{1, 2, 3, 4}));

    // The same array two times is no change.
    FixedArray<int, 4>& same = left;
    left.swap(same);
    CRUCIBLE_TEST_ASSERT(kTest, left == (FixedArray<int, 4>{5, 6, 7, 8}));

    // Two arrays of one element.
    FixedArray<int, 1> one{9};
    FixedArray<int, 1> other{3};
    one.swap(other);
    CRUCIBLE_TEST_ASSERT(kTest, one.at(index<0>()) == 3 && other.at(index<0>()) == 9);

    // Elements that only move exchange too, and the same array two times
    // makes no move of an element into itself.
    FixedArray<Token, 2> first_tokens = build_tokens(10);
    FixedArray<Token, 2> second_tokens = build_tokens(30);
    first_tokens.swap(second_tokens);
    CRUCIBLE_TEST_ASSERT(kTest, first_tokens.at(index<0>()).label == 30 && first_tokens.at(index<1>()).label == 40);
    CRUCIBLE_TEST_ASSERT(kTest, second_tokens.at(index<0>()).label == 10 && second_tokens.at(index<1>()).label == 20);
    FixedArray<Token, 2>& same_tokens = first_tokens;
    first_tokens.swap(same_tokens);
    CRUCIBLE_TEST_ASSERT(kTest, first_tokens.at(index<0>()).label == 30 && first_tokens.at(index<1>()).label == 40);
}

// The property: after a swap of two arrays, each array holds the elements
// that the model gives it.  The model exchanges the two elements at each index
// of two copies with at() and set().  A second swap gives each array its own
// elements back.
void test_swap_of_two_arrays_agrees_with_the_index_model(PropertyPlan const& plan) {
    property(kTest, plan, "a swap of two arrays agrees with the index model", RunCount{trial_count / 8},
             [](Draw& draw) noexcept {
                 Run left{};
                 Run right{};
                 fill_with_draws(left, draw);
                 fill_with_draws(right, draw);
                 Run const left_before = left;
                 Run const right_before = right;
                 Run model_left = left;
                 Run model_right = right;
                 for (Index<run_size> const index : model_left.indices()) {
                     std::uint32_t const held = model_left.at(index);
                     model_left.set(index, model_right.at(index));
                     model_right.set(index, held);
                 }
                 left.swap(right);
                 bool const is_swapped =
                     left == model_left && right == model_right && left == right_before && right == left_before;
                 left.swap(right);
                 return is_swapped && left == left_before && right == right_before;
             });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& /*test*/, PropertyPlan const& plan) {
    test_is_empty_of_a_view();
    test_is_empty_agrees_with_the_count(plan);
    test_first_and_last_of_a_view();
    test_first_and_last_agree_with_the_index_model(plan);
    test_contains_of_a_view();
    test_contains_agrees_with_the_index_model(plan);
    test_swap_of_a_fixed_run();
    test_swap_of_a_dynamic_run();
    test_swap_of_a_fixed_run_agrees_with_the_index_model(plan);
    test_swap_of_a_dynamic_run_agrees_with_the_index_model(plan);
    test_copy_within_of_a_run();
    test_copy_within_agrees_with_the_index_model(plan);
    test_swap_of_two_arrays();
    test_swap_of_two_arrays_agrees_with_the_index_model(plan);
    ::fixy::check::pass(kTest, "test_core_verbs: all tests passed\n");
    return 0;
}
