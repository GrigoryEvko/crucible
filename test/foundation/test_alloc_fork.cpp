// The fork of a process that holds the allocator of the base (the init after
// a fork of foundation/alloc/Root.h).
//
//   - In a child process, the test takes the start of an empty root with no
//     init, as a thread does in the middle of the init.  A child of that
//     child finds the start of another fork epoch, ends with the report, and
//     does not spin.  The test runs first, while the root of the test
//     process is empty.

#include <foundation/alloc/Root.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

namespace {

namespace alloc = ::foundation::alloc;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The end of a child whose own child ended with the report of a start of
// another epoch.
constexpr ::foundation::core::TextView kGrandchildReported{"the child of a fork during the init ended with the report"};

// The child takes the start, and its own child reads the root.
void take_the_start_and_fork() noexcept {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    bool const is_taken = ::foundation::heap::RootTesting::take_start(::foundation::effects::testing::test());
    CRUCIBLE_TEST_ASSERT(test, is_taken);
    expect_dies(test, [] noexcept { alloc::ensure_root(); }, "so the init never ends here");
    ::foundation::core::fatal("the child of a fork during the init ended with the report");
}

void child_of_a_fork_during_the_init_ends(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !alloc::alloc_root_.is_ready());
    expect_dies(test, [] noexcept { take_the_start_and_fork(); }, kGrandchildReported);
    pass(test, "  child_of_a_fork_during_the_init_ends: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    child_of_a_fork_during_the_init_ends(test);
    pass(test, "test_alloc_fork: PASSED\n");
    return 0;
}
