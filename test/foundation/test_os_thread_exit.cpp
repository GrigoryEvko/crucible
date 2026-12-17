// The door of the end of a thread of foundation/os/ThreadExit.h.
//
//   - A thread registers two hooks.  Each one runs on that thread at its end,
//     before the join returns, and the second hook runs first.
//   - A thread that registers no hook runs none, and a second thread that
//     registers the same hook runs it one time more.

#include <foundation/os/ThreadExit.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The order of the runs of the hooks: each hook adds its digit to the number,
// so the first hook to run is the high digit.
constinit core::Atomic<std::uint32_t> runs{0};
constinit core::Atomic<std::uint32_t> order{0};

void first_hook() noexcept {
    static_cast<void>(runs.fetch_add_acq_rel(1));
    order.store_release(order.load_acquire() * 10 + 1);
}

void second_hook() noexcept {
    static_cast<void>(runs.fetch_add_acq_rel(1));
    order.store_release(order.load_acquire() * 10 + 2);
}

// Runs body on a thread of the thread door, which the call joins.
template <class Body>
void on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    static_cast<void>(::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                          .expect("the host starts the thread of the test"));
}

void hooks_run_at_the_end_in_reverse_order(TestRunnerCtx const& test) {
    on_other_thread([] noexcept {
        os::run_at_thread_exit(&first_hook).expect("the C library registers the first hook");
        os::run_at_thread_exit(&second_hook).expect("the C library registers the second hook");
        // The hooks run at the end of the thread, not at the registration.
        return runs.load_acquire() == 0;
    });
    CRUCIBLE_TEST_ASSERT(test, runs.load_acquire() == 2 && order.load_acquire() == 21);
    pass(test, "  hooks_run_at_the_end_in_reverse_order: PASSED\n");
}

void each_thread_runs_its_own_hooks(TestRunnerCtx const& test) {
    on_other_thread([] noexcept { return true; });
    CRUCIBLE_TEST_ASSERT(test, runs.load_acquire() == 2);
    on_other_thread([] noexcept {
        os::run_at_thread_exit(&first_hook).expect("the C library registers the hook");
        return true;
    });
    CRUCIBLE_TEST_ASSERT(test, runs.load_acquire() == 3 && order.load_acquire() == 211);
    pass(test, "  each_thread_runs_its_own_hooks: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    hooks_run_at_the_end_in_reverse_order(test);
    each_thread_runs_its_own_hooks(test);
    pass(test, "test_os_thread_exit: PASSED\n");
    return 0;
}
