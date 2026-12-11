// The run-time checks of the two error doors of foundation/os/Errno.h.  A
// word of the kernel outside -kLargestErrno to -1, and a code of the C library
// outside 1 to kLargestErrno, end the process with the failed invariant of
// the door.  Each bad call runs in a child of the child door, and the parent
// reads the abort and the text of the condition.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Errno.h>

namespace {

namespace os = ::foundation::os;

// A word or a code that the caller gives at run time, so the compiler cannot
// fold the check of the door.
[[gnu::noipa, nodiscard]] long word_of(long word) noexcept { return word; }
[[gnu::noipa, nodiscard]] int code_of(int code) noexcept { return code; }

// A good word and a good code give their error, at each end of the range.
void test_each_door_gives_the_error_of_its_range(::fixy::TestRunnerCtx const& test) {
    CRUCIBLE_FATAL_INVARIANT(os::error_of_word(word_of(-1)) == os::Errno::eperm);
    CRUCIBLE_FATAL_INVARIANT(os::error_number(os::error_of_word(word_of(-os::kLargestErrno))) == 4095);
    CRUCIBLE_FATAL_INVARIANT(os::error_of_code(code_of(22)) == os::Errno::einval);
    CRUCIBLE_FATAL_INVARIANT(os::error_number(os::error_of_code(code_of(4095))) == 4095);
    ::fixy::check::pass(test, "each error door gives the error of each end of its range\n");
}

// A value word, zero, a word past the range, and a code that is no error each
// end the process with the failed invariant of the door.
void test_each_door_refuses_a_number_out_of_its_range(::fixy::TestRunnerCtx const& test) {
    ::fixy::TextView const word_rule{"word < 0 && word >= -kLargestErrno"};
    ::fixy::TextView const code_rule{"code > 0 && code <= kLargestErrno"};
    ::fixy::check::expect_dies(test, [] noexcept { static_cast<void>(os::error_of_word(word_of(0))); }, word_rule);
    ::fixy::check::expect_dies(test, [] noexcept { static_cast<void>(os::error_of_word(word_of(7))); }, word_rule);
    ::fixy::check::expect_dies(
        test, [] noexcept { static_cast<void>(os::error_of_word(word_of(-os::kLargestErrno - 1))); }, word_rule);
    ::fixy::check::expect_dies(test, [] noexcept { static_cast<void>(os::error_of_code(code_of(0))); }, code_rule);
    ::fixy::check::expect_dies(test, [] noexcept { static_cast<void>(os::error_of_code(code_of(-22))); }, code_rule);
    ::fixy::check::expect_dies(test, [] noexcept { static_cast<void>(os::error_of_code(code_of(4096))); }, code_rule);
    ::fixy::check::pass(test, "each error door ends the process for a number out of its range\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_each_door_gives_the_error_of_its_range(test);
    test_each_door_refuses_a_number_out_of_its_range(test);
    return 0;
}
