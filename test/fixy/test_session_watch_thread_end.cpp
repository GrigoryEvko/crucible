// The end of a thread for the session watch of fixy/session/Watch.h.
//
// The hook of the watch runs before the hook of the dense slot of
// foundation/ThreadSlot.h at the end of a thread.  So the hook of the watch
// clears the record of the thread while the slot still holds the generation
// of the owner token, and no later owner of the slot sees the record.  The
// test registers its own hook between the claim of the dense slot and the
// first use of the watch.  The C library runs the hooks of a thread in the
// reverse order of their registration, so the hook of the test runs after
// the hook of the watch and before the hook of the slot.  The hook of the
// test reads that the watch cleared the owner token of the thread, and that
// the slot still holds the generation of the token.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/session/Watch.h>

#include <foundation/ThreadSlot.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/ThreadExit.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace watch = ::fixy::session::watch::detail;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The owner token of the thread of the test, and what the hook of the test
// reads at the end of that thread.
constinit core::Atomic<std::uint64_t> token_of_the_thread{0};
constinit core::Atomic<std::uint32_t> hook_runs{0};
constinit core::Atomic<std::uint32_t> is_token_cleared{0};
constinit core::Atomic<std::uint32_t> is_slot_live{0};

void read_the_order_at_the_end() noexcept {
    static_cast<void>(hook_runs.fetch_add_acq_rel(1));
    is_token_cleared.store_release(watch::tls_owner_token == 0 ? 1U : 0U);
    is_slot_live.store_release(watch::is_owner_current(token_of_the_thread.load_acquire()) ? 1U : 0U);
}

// Runs body on a thread of the thread door, which the call joins.
template <class Body>
void on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    static_cast<void>(::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                          .expect("the host starts the thread of the test"));
}

void watch_ends_its_record_before_the_slot_ends(TestRunnerCtx const& test) {
    on_other_thread([] noexcept {
        // The claim of the dense slot registers the hook of the slot.
        static_cast<void>(::foundation::current_thread_slot_key());
        os::run_at_thread_exit(&read_the_order_at_the_end).expect("the C library registers the hook of the test");
        // The first use of the watch registers the hook of the watch.
        token_of_the_thread.store_release(watch::owner_token());
        return token_of_the_thread.load_acquire() != 0;
    });
    CRUCIBLE_TEST_ASSERT(test, hook_runs.load_acquire() == 1);
    CRUCIBLE_TEST_ASSERT(test, is_token_cleared.load_acquire() == 1);
    CRUCIBLE_TEST_ASSERT(test, is_slot_live.load_acquire() == 1);
    // After the join, the hook of the slot ended the generation of the token.
    CRUCIBLE_TEST_ASSERT(test, !watch::is_owner_current(token_of_the_thread.load_acquire()));
    pass(test, "  watch_ends_its_record_before_the_slot_ends: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    watch_ends_its_record_before_the_slot_ends(test);
    pass(test, "test_session_watch_thread_end: PASSED\n");
    return 0;
}
