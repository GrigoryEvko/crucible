// The door of the end of a thread of foundation/os/ThreadExit.h.
//
//   - The hooks of a thread run at its end, before the join returns, in the order
//     of their places and not of their registrations.
//   - A thread that registers no hook runs none.  A second registration of a
//     place adds no run, and a second thread runs its own hooks.
//   - The hooks run after the destructors of the thread storage of C++.
//   - A hook that registers a later place adds it to the same walk.
//   - A thread holds one record, so a second one is refused.  The record runs
//     after the hooks.
//   - A thread can run its hooks between two bodies, and it then goes on.
//
// The refusals of a hook and of a record are cases of
// test/fixy/test_thread_exit_refusals.cpp, and a process with no free key is
// test/fixy/test_thread_exit_no_key.cpp.

#include <foundation/os/ThreadExit.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The order of the runs: each hook adds its digit to the number, so the first
// hook to run is the high digit.
constinit core::Atomic<std::uint32_t> order{0};

void add_digit(std::uint32_t digit) noexcept { order.store_release(order.load_acquire() * 10 + digit); }

void first_hook() noexcept { add_digit(1); }
void second_hook() noexcept { add_digit(2); }

void register_first() noexcept {
    os::run_at_thread_exit(os::ThreadExitPlace::first_probe, &first_hook).expect("the C library keeps the first hook");
}
void register_second() noexcept {
    os::run_at_thread_exit(os::ThreadExitPlace::second_probe, &second_hook)
        .expect("the C library keeps the second hook");
}

// A record of static storage, which outlives each thread.
struct RecordObject {
    std::uint32_t digit = 3;
};
void call_record(RecordObject const& object) noexcept { add_digit(object.digit); }
constinit RecordObject record_object{};
constexpr core::ErasedCall kRecord = core::ErasedCall::of<&call_record>(record_object);

// A hook that registers the hook of a later place.
void hook_with_a_later_place() noexcept {
    add_digit(1);
    register_second();
}

// True when the thread takes one record and then refuses a second one, because it holds one.
[[nodiscard]] bool takes_one_record() noexcept {
    os::run_last_at_thread_exit(kRecord).expect("the C library keeps the record");
    return os::run_last_at_thread_exit(kRecord).is_err_and(
        [](os::Errno error) noexcept { return error == os::Errno::ebusy; });
}

// Runs body on a thread of the thread door, which the call joins, and gives the
// value of the body.
template <class Body>
[[nodiscard]] bool on_door_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                            .expect("the host starts the thread of the test");
    return values.at(::fixy::index<0>());
}

// An object of a thread that writes its digit at its own end.
struct ThreadObject {
    bool is_used = false;
    ~ThreadObject() {
        if (is_used) add_digit(9);
    }
};

// Registers a hook before the start of the object and one after it.
[[nodiscard]] bool register_beside_a_thread_object() noexcept {
    register_first();
    thread_local ThreadObject object{};
    object.is_used = true;
    register_second();
    return order.load_acquire() == 0;
}

void hooks_run_in_the_order_of_their_places(TestRunnerCtx const& test) {
    bool const is_early = on_door_thread([] noexcept {
        register_second();
        register_first();
        // A second registration of a place adds no run.
        register_second();
        return order.load_acquire() == 0;
    });
    CRUCIBLE_TEST_ASSERT(test, is_early && order.load_acquire() == 12);
    pass(test, "  hooks_run_in_the_order_of_their_places: PASSED\n");
}

void each_thread_runs_its_own_hooks(TestRunnerCtx const& test) {
    order.store_release(0);
    CRUCIBLE_TEST_ASSERT(test, on_door_thread([] noexcept { return true; }) && order.load_acquire() == 0);
    bool const is_registered = on_door_thread([] noexcept {
        register_first();
        return true;
    });
    CRUCIBLE_TEST_ASSERT(test, is_registered && order.load_acquire() == 1);
    pass(test, "  each_thread_runs_its_own_hooks: PASSED\n");
}

void hooks_run_after_the_objects_of_the_thread(TestRunnerCtx const& test) {
    order.store_release(0);
    CRUCIBLE_TEST_ASSERT(test, on_door_thread([] noexcept { return register_beside_a_thread_object(); }));
    CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 912);
    pass(test, "  hooks_run_after_the_objects_of_the_thread: PASSED\n");
}

void a_hook_adds_a_later_place_to_the_walk(TestRunnerCtx const& test) {
    order.store_release(0);
    CRUCIBLE_TEST_ASSERT(
        test, on_door_thread([] noexcept {
            return os::run_at_thread_exit(os::ThreadExitPlace::first_probe, &hook_with_a_later_place).is_ok();
        }));
    CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 12);
    pass(test, "  a_hook_adds_a_later_place_to_the_walk: PASSED\n");
}

void a_second_record_is_refused(TestRunnerCtx const& test) {
    order.store_release(0);
    CRUCIBLE_TEST_ASSERT(test, on_door_thread([] noexcept {
                             bool const takes_one = takes_one_record();
                             register_first();
                             return takes_one;
                         }));
    CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 13);
    pass(test, "  a_second_record_is_refused: PASSED\n");
}

// A thread runs its hooks between two bodies and goes on.  A second run finds no hook, the
// record stays for the end of the thread, and a later registration runs there.
void hooks_run_between_two_bodies(TestRunnerCtx const& test) {
    order.store_release(0);
    CRUCIBLE_TEST_ASSERT(test, on_door_thread([] noexcept {
                             bool const takes_one = takes_one_record();
                             register_second();
                             register_first();
                             os::run_hooks_between_bodies();
                             os::run_hooks_between_bodies();
                             bool const has_run_each = order.load_acquire() == 12;
                             register_second();
                             return takes_one && has_run_each;
                         }));
    CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 1223);
    pass(test, "  hooks_run_between_two_bodies: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    hooks_run_in_the_order_of_their_places(test);
    each_thread_runs_its_own_hooks(test);
    hooks_run_after_the_objects_of_the_thread(test);
    a_hook_adds_a_later_place_to_the_walk(test);
    a_second_record_is_refused(test);
    hooks_run_between_two_bodies(test);
    pass(test, "test_os_thread_exit: PASSED\n");
    return 0;
}
