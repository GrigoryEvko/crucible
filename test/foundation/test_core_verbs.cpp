// Tests of the element verbs of the Region family: is_empty() of a View.
// Each property compares a verb with a loop over the proven indexes of an
// array, which is the model, for inputs of a stream with a fixed seed.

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
using ::foundation::core::View;

constexpr std::size_t run_size = 48;

using Run = FixedArray<std::uint32_t, run_size>;

// The count of the trials of each property.
constexpr int trial_count = 2048;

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

}  // namespace

int main() {
    test_is_empty_of_a_view();
    test_is_empty_agrees_with_the_count();
    ::fixy::check::pass(kTest, "test_core_verbs: all tests passed\n");
    return 0;
}
