// The threads at rest of test/threads_at_rest.h:
//   - A thread that lives at the start and ends later does not count as one that is missing.
//   - A thread that starts later is found while it lives, and no more after its end.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

#include "../bounded_wait.h"
#include "../threads_at_rest.h"

namespace {

namespace eff = ::foundation::effects;
using ::crucible::test::ThreadsAtRest;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
[[nodiscard]] constexpr WorkerCtx grant_worker() noexcept { return WorkerCtx{eff::testing::bg()}; }

// Each thread of this test waits until the count of its kind gets to one.
constinit ::fixy::Atomic<std::uint32_t> ends_early_one{0};
constinit ::fixy::Atomic<std::uint32_t> ends_late_one{0};

template <auto& Cell>
[[nodiscard]] auto start_a_waiting_thread() noexcept {
    return ::fixy::thread::mint_owned_thread(
               grant_worker(), ::fixy::thread::ThreadOptions{},
               [] noexcept {
                   bounded_wait::wait_for("the test ends its thread", [] noexcept { return Cell.load_acquire() != 0; });
               })
        .expect("the host starts a thread");
}

void test_only_a_later_thread_counts() {
    auto early = start_a_waiting_thread<ends_early_one>();
    ThreadsAtRest const at_rest{};
    CRUCIBLE_TEST_ASSERT(kTest, at_rest.is_reached());

    auto late = start_a_waiting_thread<ends_late_one>();
    CRUCIBLE_TEST_ASSERT(kTest, !at_rest.is_reached());

    // Now the process has as many threads as at the start, and one of them is not at rest.
    ends_early_one.store_release(1);
    std::move(early).join();
    CRUCIBLE_TEST_ASSERT(kTest, !at_rest.is_reached());

    ends_late_one.store_release(1);
    std::move(late).join();
    at_rest.wait_until_reached();
    ::fixy::check::pass(kTest, "  test_only_a_later_thread_counts: PASSED\n");
}

}  // namespace

int main() {
    test_only_a_later_thread_counts();
    ::fixy::check::pass(kTest, "test_threads_at_rest: all tests passed\n");
    return 0;
}
