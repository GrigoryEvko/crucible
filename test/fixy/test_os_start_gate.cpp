// The start gate of a thread (the wait at a start gate of fixy/os/ThreadTasks.h), with a thread that sleeps there.
//
//   - A gate that opens wakes the thread, and each body of the call runs.
//   - A gate that closes wakes the thread too.  A later start failed, so no body runs, and the caller gets its error.
//
// The door starts the threads of a call one after the other, and it maps the alternate stack of a thread before it
// starts that thread.  The test holds the door in the map for the second thread until the first thread sleeps at its
// gate (run_before_protects of test/filtered_call.h).

#include <fixy/os/ThreadTasks.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>

#include "../bounded_wait.h"
#include "../filtered_call.h"
#include "../sleeping_thread.h"

namespace {

namespace filter = ::crucible::test;
using ::fixy::process::ThreadId;
using ::fixy::thread::ThreadOptions;
using ::foundation::core::ByteCount;
using ::foundation::os::Errno;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_bg() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

// The door that the test holds.  The main thread writes the first two fields before the starter begins, and it reads
// the others after the join of the starter, which writes them.
struct HeldDoor final {
    ThreadId main_thread{};
    // The error of the start of the second thread, or none for a start that succeeds.
    ::fixy::Option<Errno> refusal{};
    ThreadId starter{};
    // The bytes of the alternate stack of a thread, from its first map.
    ::fixy::Option<ByteCount> stack_bytes{};
    // The error that the caller of the door got.
    ::fixy::Option<Errno> error{};
    bool is_filtered = false;
    bool has_slept = false;

    // The one held door of the process.
    [[nodiscard]] static HeldDoor& of_process() noexcept {
        static constinit HeldDoor held{};
        return held;
    }
};

// Runs before each map of the starter.  The first map is the alternate stack of the first thread, and the next one of
// that size is the one of the second thread.  The first thread is then the one thread beside the two others.
[[nodiscard]] ::fixy::Option<Errno> hold_the_door(ByteCount bytes) noexcept {
    HeldDoor& held = HeldDoor::of_process();
    if (::fixy::process::current_thread(kTest) != held.starter) return ::fixy::none;
    if (held.stack_bytes.is_none())
        held.stack_bytes = ::fixy::some(bytes);
    else if (held.stack_bytes == ::fixy::some(bytes)) {
        bounded_wait::wait_for("the sleep of the first thread at its gate", [&held]() noexcept {
            return filter::has_sleeper(
                [&held](ThreadId thread) noexcept { return thread != held.main_thread && thread != held.starter; });
        });
        held.has_slept = true;
        return held.refusal;
    }
    return ::fixy::none;
}

// Starts two threads through the door, on a starter of its own, because a filter stays until the end of its thread.
// Gives the count of the bodies that ran.
[[nodiscard]] std::uint32_t run_held_call(::fixy::Option<Errno> refusal) noexcept {
    HeldDoor::of_process() = HeldDoor{.main_thread = ::fixy::process::current_thread(kTest), .refusal = refusal};
    ::fixy::Atomic<std::uint32_t> runs{0};
    ::fixy::thread::run_joined(grant_bg(), ThreadOptions{}, [&runs](auto const& ctx) noexcept {
        HeldDoor& held = HeldDoor::of_process();
        held.starter = ::fixy::process::current_thread(kTest);
        held.is_filtered = filter::run_before_protects<&hold_the_door>();
        if (!held.is_filtered) return;
        auto const body = [&runs]() noexcept { static_cast<void>(runs.fetch_add_acq_rel(1)); };
        held.error = ::fixy::thread::run_joined(ctx, ThreadOptions{}, auto{body}, auto{body}).err();
    }).expect("the host starts the thread of the call");
    return runs.load_acquire();
}

// True when the host gave no filter, which the test then says.
[[nodiscard]] bool is_skipped() noexcept {
    bool const is_filtered = HeldDoor::of_process().is_filtered;
    if (!is_filtered) ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses the filter\n");
    return !is_filtered;
}

void a_gate_that_opens_wakes_its_thread() {
    std::uint32_t const runs = run_held_call(::fixy::none);
    if (is_skipped()) return;
    CRUCIBLE_TEST_ASSERT(kTest, HeldDoor::of_process().has_slept);
    CRUCIBLE_TEST_ASSERT(kTest, HeldDoor::of_process().error.is_none());
    CRUCIBLE_TEST_ASSERT(kTest, runs == 2);
    ::fixy::check::pass(kTest, "  a_gate_that_opens_wakes_its_thread: PASSED\n");
}

void a_gate_that_closes_wakes_its_thread() {
    std::uint32_t const runs = run_held_call(::fixy::some(Errno::enomem));
    if (is_skipped()) return;
    CRUCIBLE_TEST_ASSERT(kTest, HeldDoor::of_process().has_slept);
    CRUCIBLE_TEST_ASSERT(kTest, HeldDoor::of_process().error == ::fixy::some(Errno::enomem));
    CRUCIBLE_TEST_ASSERT(kTest, runs == 0);
    ::fixy::check::pass(kTest, "  a_gate_that_closes_wakes_its_thread: PASSED\n");
}

}  // namespace

int main() {
    if (!filter::kIsUnderEmulator) {
        a_gate_that_opens_wakes_its_thread();
        a_gate_that_closes_wakes_its_thread();
    }
    ::fixy::check::pass(kTest, "test_os_start_gate: PASSED\n");
    return 0;
}
