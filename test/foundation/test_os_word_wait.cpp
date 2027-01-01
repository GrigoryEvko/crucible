// The word waits of the base (wait_word_while and wake_word_waiters of
// foundation/os/WordWait.h) and the nap on a word (foundation/os/WakeWord.h).
//
//   - A wait on a word that holds another value returns at once.
//   - A wake with no waiter is harmless.
//   - A nap on a word that holds its value ends with no wake, and so does a sleep with a
//     time in milliseconds.
//   - Two waiters wait while a word holds zero.  A waker stores one and wakes
//     each waiter, and each waiter reads the new value and ends.  A waiter
//     that the store reaches before its wait does not wait, because the
//     kernel reads the word in the lock of its queue of waiters.
//   - A wake that the kernel refuses ends the process, apart from the answer
//     that a late wake can get at the address of a word that ended.

#include <foundation/os/WakeWord.h>
#include <foundation/os/WordWait.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>
#include <foundation/os/FutexWords.h>

#include "../filtered_call.h"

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

// The sleep with a time in milliseconds ends as a nap does, also with a part of the time in
// whole seconds.
void a_sleep_with_a_time_ends_with_no_wake(TestRunnerCtx const& test) {
    core::Atomic<std::uint32_t> word{0};
    CRUCIBLE_TEST_ASSERT(test, os::wait_word_at_most(word, 0, os::SleepMilliseconds::constant<1>())
                                   == os::NapEnd::time_passed);
    CRUCIBLE_TEST_ASSERT(test, os::wait_word_at_most(word, 0, os::SleepMilliseconds::constant<1001>())
                                   == os::NapEnd::time_passed);
    CRUCIBLE_TEST_ASSERT(test, os::wait_word_at_most(word, 1, os::SleepMilliseconds::constant<3600000>())
                                   == os::NapEnd::ended_early);
    pass(test, "  a_sleep_with_a_time_ends_with_no_wake: PASSED\n");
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

// The exit code of a child on a host that refuses the filter.
constexpr std::uint8_t kNoFilter = 4;

// From here on, each wake of this thread gets the error in place of the kernel.
void refuse_wakes_with(TestRunnerCtx const& test, os::Errno error) noexcept {
    bool const is_filtered = ::crucible::test::filter_call({.call = ::crucible::test::FilteredSyscall::futex,
                                                            .argument = ::crucible::test::CallArgument::second,
                                                            .value = os::kFutexWakePrivate,
                                                            .error = ::fixy::some(error)});
    if (!is_filtered) ::fixy::process::exit_now(test, kNoFilter);
}

// A wake that the kernel refuses would leave a waiter asleep for ever, so it ends the process.
// The answer einval is the one exception: a late wake gets it at a word that ended, when a
// mutex with priority inheritance has the address now.  No waiter of the ended word is left.
void a_refused_wake_ends_the_process(TestRunnerCtx const& test) {
    ::fixy::process::Child child = ::fixy::process::spawn_child(test, [&test]() noexcept {
                                       refuse_wakes_with(test, os::Errno::einval);
                                       core::Atomic<std::uint32_t> const word{0};
                                       os::wake_word_waiters(word);
                                   }).expect("the test starts a child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test waits for its child");
    if (report.is_exit_with(kNoFilter)) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host refuses a filter of the system calls of a thread\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(test, report.is_exit_with(0));
    ::fixy::check::expect_dies(
        test,
        [&test]() noexcept {
            refuse_wakes_with(test, os::Errno::eperm);
            core::Atomic<std::uint32_t> const word{0};
            os::wake_word_waiters(word);
        },
        "the kernel refused a futex wake on a word of the process, with the answer -1");
    pass(test, "  a_refused_wake_ends_the_process: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    wait_on_another_value_returns(test);
    naps_end_with_no_wake(test);
    a_sleep_with_a_time_ends_with_no_wake(test);
    wake_ends_each_wait(test);
    a_refused_wake_ends_the_process(test);
    pass(test, "test_os_word_wait: PASSED\n");
    return 0;
}
