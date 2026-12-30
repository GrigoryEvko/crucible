// The word waits of the base (wait_word_while and wake_word_waiters of
// foundation/os/WakeWord.h).
//
//   - A wait on a word that holds another value returns at once.
//   - A wake with no waiter is harmless.
//   - A nap on a word that holds its value ends with no wake.
//   - Two waiters wait while a word holds zero.  A waker stores one and wakes
//     each waiter, and each waiter reads the new value and ends.  A waiter
//     that the store reaches before its wait does not wait, because the
//     kernel reads the word in the lock of its queue of waiters.

#include <foundation/os/WakeWord.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The word of the waits, the count of the waiters that started, and the
// count of the waiters that read the new value.
constinit core::Atomic<std::uint32_t> shared_word{0};
constinit core::Atomic<std::uint32_t> started_waiters{0};
constinit core::Atomic<std::uint32_t> ended_waiters{0};

void wait_on_another_value_returns(TestRunnerCtx const& test) {
    core::Atomic<std::uint32_t> word{1};
    os::wait_word_while(word, 0);
    os::wake_word_waiters(word);
    CRUCIBLE_TEST_ASSERT(test, word.load_acquire() == 1);
    pass(test, "  wait_on_another_value_returns: PASSED\n");
}

// A nap on a word that holds the value ends with no wake, and it tells that its time
// passed.  Without the time in the call of the kernel, the first nap here would last for
// ever.  A word that holds another value ends the nap early.
void naps_end_with_no_wake(TestRunnerCtx const& test) {
    core::Atomic<std::uint32_t> word{0};
    for (std::uint32_t const microseconds : ::fixy::FixedArray<std::uint32_t, 3>{1, 50, 1000}) {
        CRUCIBLE_TEST_ASSERT(test, os::wait_word_briefly(word, 0, os::Nap::of_microseconds(microseconds))
                                       == os::NapEnd::time_passed);
    }
    CRUCIBLE_TEST_ASSERT(test, os::wait_word_briefly(word, 1, os::Nap::longest()) == os::NapEnd::ended_early);
    CRUCIBLE_TEST_ASSERT(test, word.load_acquire() == 0);
    pass(test, "  naps_end_with_no_wake: PASSED\n");
}

// A waiter: it waits while the word holds zero, as the caller loop of the
// door does.
struct Waiter {
    void operator()() const noexcept {
        static_cast<void>(started_waiters.fetch_add_acq_rel(1));
        while (shared_word.load_acquire() == 0) {
            os::wait_word_while(shared_word, 0);
        }
        static_cast<void>(ended_waiters.fetch_add_acq_rel(1));
    }
};

// The waker: once each waiter started, it stores one and wakes the waiters.
struct Waker {
    void operator()() const noexcept {
        while (started_waiters.load_acquire() < 2) {
            CRUCIBLE_SPIN_PAUSE;
        }
        shared_word.store_release(1);
        os::wake_word_waiters(shared_word);
    }
};

void wake_ends_each_wait(TestRunnerCtx const& test) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, test, "two waiters and a waker share one word on purpose",
                                         ::fixy::thread::ThreadOptions{}, Waiter{}, Waiter{}, Waker{})
        .expect("the host starts the three threads of the test");
    CRUCIBLE_TEST_ASSERT(test, ended_waiters.load_acquire() == 2);
    pass(test, "  wake_ends_each_wait: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    wait_on_another_value_returns(test);
    naps_end_with_no_wake(test);
    wake_ends_each_wait(test);
    pass(test, "test_os_word_wait: PASSED\n");
    return 0;
}
