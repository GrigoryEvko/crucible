// The door of the end of a thread of foundation/os/ThreadExit.h.
//
//   - A thread registers two hooks.  Each one runs on that thread at its end,
//     before the join returns, and the second hook runs first.
//   - A thread that registers no hook runs none, and a second thread that
//     registers the same hook runs it one time more.
//   - A record runs its call with its object at the end of the thread, in
//     the reverse order of the registrations, among the plain hooks.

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

// The object of the record hook.
struct RecordObject {
    std::uint32_t value = 0;
};

// The call of a record: it adds 3 to the order.  The end word of each thread
// of the thread door is the object of such a record, so each join of a test
// of fixy/os/ThreadTasks.h reads that the call gets its object.
void record_call(core::ErasedAddress /*argument*/) noexcept {
    static_cast<void>(runs.fetch_add_acq_rel(1));
    order.store_release(order.load_acquire() * 10 + 3);
}

// The object and the record of the record hook.  Both have static storage,
// so they outlive the thread, and the record is a constant that names only
// that object.
constinit RecordObject record_object{};
constexpr os::ThreadExitRecord kRecord{&record_call, core::mint_erased_address(record_object)};

// A record runs its call at the end of the thread, in the reverse order of
// the registrations, among the plain hooks.
void a_record_runs_its_call_in_order_with_the_hooks(TestRunnerCtx const& test) {
    std::uint32_t const runs_before = runs.load_acquire();
    order.store_release(0);
    on_other_thread([] noexcept {
        os::run_at_thread_exit(&first_hook).expect("the C library registers the first hook");
        os::run_at_thread_exit(kRecord).expect("the C library registers the record");
        os::run_at_thread_exit(&second_hook).expect("the C library registers the second hook");
        return true;
    });
    CRUCIBLE_TEST_ASSERT(test, runs.load_acquire() == runs_before + 3 && order.load_acquire() == 231);
    pass(test, "  a_record_runs_its_call_in_order_with_the_hooks: PASSED\n");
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
    a_record_runs_its_call_in_order_with_the_hooks(test);
    pass(test, "test_os_thread_exit: PASSED\n");
    return 0;
}
