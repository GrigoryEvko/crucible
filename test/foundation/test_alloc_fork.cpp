// The fork of a process that holds the allocator of the base (the init after
// a fork of foundation/alloc/Root.h).
//
//   - In a child process, the test takes the start of an empty root with no
//     init, as a thread does in the middle of the init.  A child of that
//     child finds the start of another fork epoch, ends with the report, and
//     does not spin.  The test runs first, while the root of the test
//     process is empty.
//   - A fork of the C library runs the child hook of the root: the child
//     holds its own heap alone, and a thread of the child takes a fresh slot,
//     not the orphan of a thread of the parent.
//   - A child that reads a wiped canary, as a fork with no hook leaves it,
//     repairs at its next claim.

#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Root.h>
#include <foundation/heap/RootTesting.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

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

// The allocation capability of the test, for each claim of a heap.
[[nodiscard]] ::foundation::core::Alloc grant_alloc() noexcept { return ::foundation::effects::testing::test().alloc; }

// Claims a heap on a thread of the thread door, which ends and leaves the heap
// on the orphan stack of its node.
[[nodiscard]] bool claim_on_an_ended_thread() noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                            return !alloc::is_sentinel(alloc::claim_thread_heap(grant_alloc()));
                        }).expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// A fork of the C library runs the child hook of the root at once.  The child
// holds its own heap alone, and a thread of the child takes a fresh slot, not
// the orphan that a thread of the parent left.
void child_hook_repairs_at_the_fork(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, !alloc::is_sentinel(alloc::claim_thread_heap(grant_alloc())));
    CRUCIBLE_TEST_ASSERT(test, claim_on_an_ended_thread());
    std::uint32_t const taken = alloc::alloc_root_.claimed_heaps();
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.repairs() == 0);
    expect_dies(
        test,
        [taken] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.repairs() == 1 && alloc::alloc_root_.live_heaps() == 1);
            CRUCIBLE_TEST_ASSERT(child, claim_on_an_ended_thread() && alloc::alloc_root_.claimed_heaps() == taken + 1);
            ::foundation::core::fatal("the child repaired at the fork");
        },
        "the child repaired at the fork");
    pass(test, "  child_hook_repairs_at_the_fork: PASSED\n");
}

// A child that reads a wiped canary, as a fork with no hook leaves it, repairs
// at its next claim.
void wiped_canary_repairs_at_the_next_claim(TestRunnerCtx const& test) {
    std::uint32_t const taken = alloc::alloc_root_.claimed_heaps();
    expect_dies(
        test,
        [taken] noexcept {
            TestRunnerCtx const child{::foundation::effects::testing::test()};
            ::foundation::heap::RootTesting::wipe_canary(::foundation::effects::testing::test());
            CRUCIBLE_TEST_ASSERT(child, alloc::alloc_root_.repairs() == 1);
            CRUCIBLE_TEST_ASSERT(child, claim_on_an_ended_thread());
            CRUCIBLE_TEST_ASSERT(child,
                                 alloc::alloc_root_.repairs() == 2 && alloc::alloc_root_.claimed_heaps() == taken + 1);
            ::foundation::core::fatal("the child repaired at its claim");
        },
        "the child repaired at its claim");
    pass(test, "  wiped_canary_repairs_at_the_next_claim: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    child_of_a_fork_during_the_init_ends(test);
    child_hook_repairs_at_the_fork(test);
    wiped_canary_repairs_at_the_next_claim(test);
    pass(test, "test_alloc_fork: PASSED\n");
    return 0;
}
