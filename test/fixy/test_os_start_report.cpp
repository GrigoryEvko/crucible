// The report of a started thread to its starter (fixy/os/StartReport.h).
//
//   - A thread that tells its start gives Unit, and one that tells a refusal gives the error number.  The first word
//     counts.
//   - A thread that ends with no word gives ecanceled, so the wait ends.
//   - A second report of one thread is a refusal, because a thread has one record of its end.
//   - The report serves a later start again.
//   - The starter gets each outcome before its wait, in its spin and in its sleep.

#include <fixy/os/StartReport.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <utility>

#include "../bounded_wait.h"
#include "../sleeping_thread.h"

namespace {

using ::fixy::thread::StartReport;
using ::foundation::os::Errno;
using Outcome = ::fixy::Result<::fixy::Unit, Errno>;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_bg() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

// Starts a thread that keeps the report and then runs body, and gives what the caller waits for.
template <class Body>
[[nodiscard]] Outcome outcome_of(StartReport& report, Body const& body) noexcept {
    report.rearm();
    auto [ended, outcome] = ::fixy::thread::run_beside(
                                grant_bg(), ::fixy::thread::ThreadOptions{},
                                [&report, body]() noexcept {
                                    CRUCIBLE_FATAL_INVARIANT(report.keep_to_the_end(grant_bg()));
                                    body(report);
                                },
                                [&report]() noexcept { return report.wait(grant_bg()); })
                                .expect("the host starts the thread of the test");
    static_cast<void>(ended);
    return std::move(outcome);
}

void each_word_reaches_the_starter() {
    auto const starts = [](StartReport& told) noexcept { told.tell_started(grant_bg()); };
    auto const is_refused_first = [](StartReport& told) noexcept {
        told.tell_refused(grant_bg(), Errno::eagain);
        told.tell_started(grant_bg());
    };
    StartReport report{};
    CRUCIBLE_TEST_ASSERT(kTest, report.outcome().err() == ::fixy::some(Errno::ecanceled));
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, starts).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, is_refused_first).err() == ::fixy::some(Errno::eagain));
    CRUCIBLE_TEST_ASSERT(kTest, report.outcome().err() == ::fixy::some(Errno::eagain));
    // The end of a thread after its word changes nothing.
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, starts).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, report.outcome().is_ok());
    ::fixy::check::pass(kTest, "  each_word_reaches_the_starter: PASSED\n");
}

void a_thread_with_no_word_ends_the_wait() {
    auto const tells_nothing = [](StartReport& /*told*/) noexcept {};
    StartReport report{};
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, tells_nothing).err() == ::fixy::some(Errno::ecanceled));
    ::fixy::check::pass(kTest, "  a_thread_with_no_word_ends_the_wait: PASSED\n");
}

void a_second_report_of_a_thread_is_a_refusal() {
    StartReport first{};
    StartReport second{};
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(first, [&second](StartReport& told) noexcept {
                                    CRUCIBLE_FATAL_INVARIANT(!second.keep_to_the_end(grant_bg()));
                                    told.tell_started(grant_bg());
                                }).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, second.outcome().err() == ::fixy::some(Errno::ebusy));
    ::fixy::check::pass(kTest, "  a_second_report_of_a_thread_is_a_refusal: PASSED\n");
}

// The starter waits only after the word is there, so its wait ends with no sleep.
void a_word_before_the_wait_ends_it() {
    StartReport report{};
    report.rearm();
    auto [ended, outcome] = ::fixy::thread::run_beside(
                                grant_bg(), ::fixy::thread::ThreadOptions{},
                                [&report]() noexcept {
                                    CRUCIBLE_FATAL_INVARIANT(report.keep_to_the_end(grant_bg()));
                                    report.tell_started(grant_bg());
                                },
                                [&report]() noexcept {
                                    bounded_wait::wait_for("the word of the thread",
                                                           [&report]() noexcept { return report.outcome().is_ok(); });
                                    return report.wait(grant_bg());
                                })
                                .expect("the host starts the thread of the test");
    static_cast<void>(ended);
    CRUCIBLE_TEST_ASSERT(kTest, outcome.is_ok());
    ::fixy::check::pass(kTest, "  a_word_before_the_wait_ends_it: PASSED\n");
}

// Each thread tells only after the starter sleeps on the report, so each of the three outcomes wakes it.
void each_outcome_wakes_a_sleeping_starter() {
    ::fixy::process::ThreadId const starter = ::fixy::process::current_thread(kTest);
    auto const wait_until_asleep = [starter]() noexcept {
        bounded_wait::wait_for("the sleep of the starter",
                               [starter]() noexcept { return ::crucible::test::sleeps_with_no_deadline(starter); });
    };
    auto const starts = [wait_until_asleep](StartReport& told) noexcept {
        wait_until_asleep();
        told.tell_started(grant_bg());
    };
    auto const is_refused = [wait_until_asleep](StartReport& told) noexcept {
        wait_until_asleep();
        told.tell_refused(grant_bg(), Errno::eagain);
    };
    auto const tells_nothing = [wait_until_asleep](StartReport& /*told*/) noexcept { wait_until_asleep(); };
    StartReport report{};
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, starts).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, is_refused).err() == ::fixy::some(Errno::eagain));
    CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, tells_nothing).err() == ::fixy::some(Errno::ecanceled));
    ::fixy::check::pass(kTest, "  each_outcome_wakes_a_sleeping_starter: PASSED\n");
}

// The threads of this case tell after a longer time in each round, so some rounds meet each order of the sleep and of
// the word.
void a_sleeping_starter_wakes() {
    StartReport report{};
    for (std::uint32_t round = 0; round < 64; ++round) {
        std::uint32_t const pauses = round * 512;
        CRUCIBLE_TEST_ASSERT(kTest, outcome_of(report, [pauses](StartReport& told) noexcept {
                                        for (std::uint32_t pause = 0; pause < pauses; ++pause)
                                            CRUCIBLE_SPIN_PAUSE;
                                        told.tell_started(grant_bg());
                                    }).is_ok());
    }
    ::fixy::check::pass(kTest, "  a_sleeping_starter_wakes: PASSED\n");
}

}  // namespace

int main() {
    each_word_reaches_the_starter();
    a_thread_with_no_word_ends_the_wait();
    a_second_report_of_a_thread_is_a_refusal();
    a_word_before_the_wait_ends_it();
    if (!::crucible::test::kIsUnderEmulator) each_outcome_wakes_a_sleeping_starter();
    a_sleeping_starter_wakes();
    ::fixy::check::pass(kTest, "test_os_start_report: PASSED\n");
    return 0;
}
