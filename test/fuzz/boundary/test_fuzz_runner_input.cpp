// The input in flight of the fuzz runner (runner_main.h).
//
// The death path writes the bytes of current_input to the crash file.  The
// global names the bytes of an input only while the caller of feed() holds
// them.  So a process that dies between two inputs, or after the last one,
// reads no byte of an input that ended.

#include "runner_main.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The inputs that the harness of this test got, and those whose bytes the
// global named in the harness.
std::size_t inputs = 0;
std::size_t named_inputs = 0;

}  // namespace

namespace crucible::fuzz::boundary {

void run_input(::fixy::View<std::byte const> input) noexcept {
    ++inputs;
    if (current_input.size() == input.size()) ++named_inputs;
}

SeedList harness_seeds() noexcept { return empty_seed_list(); }

void arm_crash_file(::fixy::TextView /*path*/) noexcept {}

}  // namespace crucible::fuzz::boundary

int main() {
    namespace boundary = ::crucible::fuzz::boundary;
    ::fixy::FixedArray<std::byte, 3> const bytes{std::byte{1}, std::byte{2}, std::byte{3}};

    boundary::runner_detail::feed(bytes.view());
    CRUCIBLE_TEST_ASSERT(kTest, inputs == 1 && named_inputs == 1);
    CRUCIBLE_TEST_ASSERT(kTest, boundary::current_input.is_empty());

    // Each mutation has a buffer of its own, which ends before the next one.
    boundary::SeedList seeds = boundary::empty_seed_list();
    boundary::add_seed(seeds, boundary::copy_seed(bytes.view()));
    CRUCIBLE_TEST_ASSERT(kTest, boundary::runner_detail::run_seeds(seeds, boundary::runner_detail::InputCount{4}) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, inputs == 6 && named_inputs == 6);
    CRUCIBLE_TEST_ASSERT(kTest, boundary::current_input.is_empty());

    ::fixy::check::pass(kTest, "  the death path names an input only while the runner feeds it: PASSED\n");
    return 0;
}
