// Tests of the element verbs of the Region family: is_empty(), first() and
// last() of a View.  Each property compares a verb with a read at the proven
// indexes of an array, which is the model, for inputs of a stream with a
// fixed seed.

#include <foundation/core/Array.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "philox_stream.h"

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using ::foundation::core::FixedArray;
using ::foundation::core::Index;
using ::foundation::core::View;

constexpr std::size_t run_size = 48;

using Run = FixedArray<std::uint32_t, run_size>;

// The count of the trials of each property.
constexpr int trial_count = 2048;

// The element of the model at a position below the size of the run.
[[nodiscard]] std::uint32_t element_at(Run const& run, std::size_t position) {
    return run.at(Index<run_size>::check(position).expect("the position is below the size of the run"));
}

// Fills the run with words of the stream.  The words are below value_bound,
// so a run holds some values more than one time, and a drawn value is an
// element of the run in some trials and no element in the others.
constexpr std::uint32_t value_bound = 64;

void fill_with_stream(Run& run, ::crucible::test::PhiloxStream& stream) {
    for (Index<run_size> const index : run.indices()) {
        run.set(index, static_cast<std::uint32_t>(stream.below(value_bound)));
    }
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
void test_is_empty_agrees_with_the_count() {
    ::crucible::test::PhiloxStream stream{0x15E3B7700000E001u};
    Run const run{};
    for (int trial = 0; trial < trial_count; ++trial) {
        std::size_t const offset = stream.below(run_size + 1);
        // One trial of four takes the empty window, so the property reads the
        // two answers many times.
        std::size_t const count = stream.below(4) == 0 ? 0 : stream.below(run_size - offset + 1);
        View<std::uint32_t const> const window = run.view().window(offset, count).expect("the window fits");
        CRUCIBLE_TEST_ASSERT(kTest, window.is_empty() == (count == 0));
        CRUCIBLE_TEST_ASSERT(kTest, window.is_empty() == (window.size() == 0));
    }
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
void test_first_and_last_agree_with_the_index_model() {
    ::crucible::test::PhiloxStream stream{0xF1257A570000E002u};
    Run run;
    for (int trial = 0; trial < trial_count; ++trial) {
        fill_with_stream(run, stream);
        std::size_t const offset = stream.below(run_size + 1);
        std::size_t const count = stream.below(4) == 0 ? 0 : stream.below(run_size - offset + 1);
        View<std::uint32_t const> const window = run.view().window(offset, count).expect("the window fits");
        if (count == 0) {
            CRUCIBLE_TEST_ASSERT(kTest, window.first().is_none() && window.last().is_none());
            continue;
        }
        std::size_t const last_position = offset + count - 1;
        auto const first = window.first().expect("a window with an element has a first one");
        auto const last = window.last().expect("a window with an element has a last one");
        CRUCIBLE_TEST_ASSERT(kTest, *first == element_at(run, offset));
        CRUCIBLE_TEST_ASSERT(kTest, *last == element_at(run, last_position));
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::offset_of(run.view(), *first).expect("an element") == offset);
        CRUCIBLE_TEST_ASSERT(kTest,
                             ::foundation::core::offset_of(run.view(), *last).expect("an element") == last_position);
        CRUCIBLE_TEST_ASSERT(kTest, *window.get(0).expect("the first position") == *first);
        CRUCIBLE_TEST_ASSERT(kTest, *window.get(count - 1).expect("the last position") == *last);
    }
}

}  // namespace

int main() {
    test_is_empty_of_a_view();
    test_is_empty_agrees_with_the_count();
    test_first_and_last_of_a_view();
    test_first_and_last_agree_with_the_index_model();
    ::fixy::check::pass(kTest, "test_core_verbs: all tests passed\n");
    return 0;
}
