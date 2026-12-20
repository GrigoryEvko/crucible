// The Check family of fixy/check/Check.h: pass, CRUCIBLE_TEST_ASSERT,
// expect_dies and the counting check of a Tally, and run_of of
// fixy/check/Fixture.h.  A death test passes for a body that ends by SIGABRT with the
// expected text, and it ends the test for each other end: an exit, a
// different text, and an end by a different signal.  A death test by a
// signal passes for a fault and for an abort that it expects, and it ends
// the test for an abort and an exit that it does not expect.  A death test by
// a null read passes for a fault and for a failed exit after the report of a
// null pointer, and it ends the test for each other end.  Each such refusal
// runs inside an outer expect_dies, which requires the report of the inner
// one.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <fixy/os/Process.h>
#include <fixy/os/Signal.h>
#include <foundation/Linear.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>

#include <cstdint>
#include <utility>

namespace {

using ::fixy::check::expect_dies;
using ::fixy::check::expect_dies_by;
using ::fixy::check::expect_null_read_ends;
using ::fixy::check::pass;
using ::fixy::signal::FatalSignal;

constexpr ::fixy::TextView kRefusal{"expect_dies: the body did not end as the test expects"};

void assert_holds(::fixy::TestRunnerCtx const& test) {
    int const answer = 42;
    CRUCIBLE_TEST_ASSERT(test, answer == 42);
    pass(test, "  assert_holds: PASSED\n");
}

void assert_fails(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            int const answer = 41;
            CRUCIBLE_TEST_ASSERT(test, answer == 42);
        },
        ::fixy::TextView{"assert: answer == 42"});
    pass(test, "  assert_fails: PASSED\n");
}

// The sum of the two template arguments, so a call of it holds a comma.
template <int First, int Second>
[[nodiscard]] constexpr int sum_of() noexcept {
    return First + Second;
}

// A condition can hold the commas of a template argument list, and the
// report writes the full condition.
void assert_with_commas(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, sum_of<40, 2>() == 42);
    expect_dies(
        test, [&test] noexcept { CRUCIBLE_TEST_ASSERT(test, sum_of<40, 1>() == 42); },
        ::fixy::TextView{"assert: sum_of<40, 1>() == 42"});
    pass(test, "  assert_with_commas: PASSED\n");
}

void death_with_text(::fixy::TestRunnerCtx const& test) {
    expect_dies(test, [] noexcept { ::fixy::fatal("the body ends here"); }, ::fixy::TextView{"the body ends here"});
    pass(test, "  death_with_text: PASSED\n");
}

// The inner body returns, so the inner child exits with the code 0.
void exit_is_refused(::fixy::TestRunnerCtx const& test) {
    expect_dies(test, [&test] noexcept { expect_dies(test, [] noexcept {}, ::fixy::TextView{"no text"}); }, kRefusal);
    expect_dies(
        test, [&test] noexcept { expect_dies(test, [] noexcept {}, ::fixy::TextView{"no text"}); },
        ::fixy::TextView{"the child ended by the exit code 0"});
    pass(test, "  exit_is_refused: PASSED\n");
}

// The inner body aborts with a text that is not the expected text.
void other_text_is_refused(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            expect_dies(test, [] noexcept { ::fixy::fatal("the first text"); }, ::fixy::TextView{"the second text"});
        },
        kRefusal);
    pass(test, "  other_text_is_refused: PASSED\n");
}

// The inner body ends with an exit code through the child door, and writes
// the expected text first.
void exit_with_text_is_refused(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            expect_dies(
                test,
                [&test] noexcept {
                    ::fixy::report(::fixy::Sink::Err, "the expected text\n");
                    ::fixy::process::exit_now(test, 9);
                },
                ::fixy::TextView{"the expected text"});
        },
        ::fixy::TextView{"the child ended by the exit code 9"});
    pass(test, "  exit_with_text_is_refused: PASSED\n");
}

// Reads the first byte of a page with no access, so the kernel ends the
// process by SIGSEGV.  The page is a reservation of the page source.
void read_a_page_with_no_access() noexcept {
    ::foundation::os::Reservation page =
        ::foundation::os::reserve(::fixy::ByteCount{4096}, ::foundation::os::ReserveAlignment::page)
            .expect("the host gives a reservation of one page");
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[read-page-access]: a read of a page with no access ends the process by a fault")
    std::uintptr_t const address = page.address_of(page.whole());
    std::uint8_t const value = *__builtin_bit_cast(std::uint8_t const volatile*, address);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    ::fixy::report(::fixy::Sink::Err, "the read of a page with no access gave {}\n", value);
}

// A fault in the body ends the child by SIGSEGV, also in a build whose
// sanitizer handles a fault, and the death test by a signal passes.  An
// abort passes when the test expects SIGABRT.
void death_by_a_signal(::fixy::TestRunnerCtx const& test) {
    expect_dies_by(test, [] noexcept { read_a_page_with_no_access(); }, FatalSignal::segmentation_fault);
    expect_dies_by(test, [] noexcept { ::fixy::fatal("the body ends here"); }, FatalSignal::abort);
    pass(test, "  death_by_a_signal: PASSED\n");
}

// The inner body aborts, or it returns, and the inner test expects SIGSEGV.
// So the inner test ends its child, the outer child, by SIGABRT with its
// report.
void other_end_than_the_signal_is_refused(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test,
        [&test] noexcept {
            expect_dies_by(test, [] noexcept { ::fixy::fatal("the body aborts"); }, FatalSignal::segmentation_fault);
        },
        ::fixy::TextView{"expect_dies_by: the child ended by the signal 6"});
    expect_dies(
        test, [&test] noexcept { expect_dies_by(test, [] noexcept {}, FatalSignal::segmentation_fault); },
        ::fixy::TextView{"expect_dies_by: the child ended by the exit code 0"});
    expect_dies(
        test, [&test] noexcept { expect_dies_by(test, [] noexcept {}, FatalSignal::segmentation_fault); }, kRefusal);
    pass(test, "  other_end_than_the_signal_is_refused: PASSED\n");
}

// A fault ends the child by SIGSEGV, and the death test by a null read
// passes.  So does an exit code that is not zero after a report that names a
// null pointer, as the null check of a sanitizer ends a child.  A body that
// returns, and an exit code with no such report, are refused.
void death_by_a_null_read(::fixy::TestRunnerCtx const& test) {
    expect_null_read_ends(test, [] noexcept { read_a_page_with_no_access(); });
    expect_null_read_ends(test, [&test] noexcept {
        ::fixy::report(::fixy::Sink::Err, "runtime error: load of null pointer of type 'int'\n");
        ::fixy::process::exit_now(test, 1);
    });
    expect_dies(
        test, [&test] noexcept { expect_null_read_ends(test, [] noexcept {}); },
        ::fixy::TextView{"expect_null_read_ends: the child ended by the exit code 0"});
    expect_dies(
        test,
        [&test] noexcept {
            expect_null_read_ends(test, [&test] noexcept {
                ::fixy::report(::fixy::Sink::Err, "an end with no read\n");
                ::fixy::process::exit_now(test, 9);
            });
        },
        ::fixy::TextView{"expect_null_read_ends: the child ended by the exit code 9"});
    expect_dies(
        test,
        [&test] noexcept {
            expect_null_read_ends(test, [&test] noexcept {
                ::fixy::report(::fixy::Sink::Err, "runtime error: load of null pointer of type 'int'\n");
                ::fixy::process::exit_now(test, 0);
            });
        },
        ::fixy::TextView{"expect_null_read_ends: the child ended by the exit code 0"});
    pass(test, "  death_by_a_null_read: PASSED\n");
}

// A Tally whose checks hold ends with no end of the test.
void tally_of_held_checks_ends_quietly(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::run_counted_checks(test, "tally_of_held_checks", [](::fixy::check::Tally& checks) noexcept {
        int const answer = 42;
        CRUCIBLE_TEST_EXPECT(checks, answer == 42);
        CRUCIBLE_TEST_EXPECT(checks, sum_of<40, 2>() == 42);
    });
    pass(test, "  tally_of_held_checks_ends_quietly: PASSED\n");
}

// The checks of a Tally in a child: the first fails, the second holds, and
// the third fails with the commas of a template argument list.  The end of
// the door then ends the child.
void run_two_failed_checks(::fixy::TestRunnerCtx const& test) noexcept {
    ::fixy::check::run_counted_checks(test, "tally_of_failed_checks", [](::fixy::check::Tally& checks) noexcept {
        int const answer = 41;
        CRUCIBLE_TEST_EXPECT(checks, answer == 42);
        CRUCIBLE_TEST_EXPECT(checks, answer == 41);
        CRUCIBLE_TEST_EXPECT(checks, sum_of<40, 1>() == 42);
    });
}

// A failed check writes its condition and its site, the test continues to
// the next check, and the end of the door ends the test with the counts.
void tally_of_failed_checks_ends_at_close(::fixy::TestRunnerCtx const& test) {
    expect_dies(
        test, [&test] noexcept { run_two_failed_checks(test); },
        ::fixy::TextView{"tally_of_failed_checks: 2 of 3 checks failed"});
    expect_dies(
        test, [&test] noexcept { run_two_failed_checks(test); },
        ::fixy::TextView{"tally_of_failed_checks: check failed: answer == 42 at "});
    expect_dies(
        test, [&test] noexcept { run_two_failed_checks(test); },
        ::fixy::TextView{"tally_of_failed_checks: check failed: sum_of<40, 1>() == 42 at "});
    expect_dies(test, [&test] noexcept { run_two_failed_checks(test); }, ::fixy::TextView{"test_check_family.cpp:"});
    expect_dies(
        test, [&test] noexcept { run_two_failed_checks(test); },
        ::fixy::TextView{"a check of the Tally failed, so the test fails at its end"});
    pass(test, "  tally_of_failed_checks_ends_at_close: PASSED\n");
}

// run_of gives a new array of the arena that holds the values in order.  Each
// value after the first converts to the type of the first.
void run_of_holds_the_values(::fixy::TestRunnerCtx const& test) {
    ::fixy::with_bump_arena(test.cap().alloc, ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12},
                            [&test](auto& arena) noexcept {
                                const auto built =
                                    ::fixy::check::run_of(test, test.cap().alloc, arena, std::uint32_t{7}, 9, 11);
                                ::fixy::View<std::uint32_t const> const run = built.view();
                                CRUCIBLE_TEST_ASSERT(test, run.size() == 3);
                                CRUCIBLE_TEST_ASSERT(test, *run.get(0).expect("the run holds three values") == 7);
                                CRUCIBLE_TEST_ASSERT(test, *run.get(1).expect("the run holds three values") == 9);
                                CRUCIBLE_TEST_ASSERT(test, *run.get(2).expect("the run holds three values") == 11);
                                const auto built_single =
                                    ::fixy::check::run_of(test, test.cap().alloc, arena, std::uint32_t{5});
                                ::fixy::View<std::uint32_t const> const single = built_single.view();
                                CRUCIBLE_TEST_ASSERT(test, single.size() == 1);
                                CRUCIBLE_TEST_ASSERT(test, *single.get(0).expect("the run holds one value") == 5);
                            });
    pass(test, "  run_of_holds_the_values: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    assert_holds(test);
    assert_fails(test);
    assert_with_commas(test);
    death_with_text(test);
    exit_is_refused(test);
    other_text_is_refused(test);
    exit_with_text_is_refused(test);
    death_by_a_signal(test);
    other_end_than_the_signal_is_refused(test);
    death_by_a_null_read(test);
    tally_of_held_checks_ends_quietly(test);
    tally_of_failed_checks_ends_at_close(test);
    run_of_holds_the_values(test);
    pass(test, "test_check_family: PASSED\n");
    return 0;
}
