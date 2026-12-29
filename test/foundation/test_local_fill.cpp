// Tests of the fill of a local with no initializer.
//
// Each build fills such a local (cmake/CodeFlags.cmake, CRUCIBLE_LOCAL_FILL):
// with zero in each preset other than ubsan-strict, and with the byte 0xFE in
// the preset ubsan-strict.  With the zero fill, a read of such a local gives
// a plausible zero, and no sanitizer and no test sees the read.  With the
// pattern fill the read gives a value that no test expects, so the test set
// of that preset finds the local.
//
// This test reads a local with no initializer on purpose.  The writer of
// local_fill_writer.cpp writes the local only for an odd key, and the
// compiler does not see its body from this unit, so it gives no warning.
// The test holds the build to its fill: test/foundation/CMakeLists.txt gives
// the value of a filled word as CRUCIBLE_TEST_LOCAL_FILL.  A build that loses
// the fill flag, or that takes a different fill, fails here.

#include "local_fill_writer.h"

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

using ::fixy::TestRunnerCtx;
using ::local_fill_test::Parity;

// The word of a local with no initializer that the writer left alone or
// wrote.  The local has no initializer on purpose (the fill).
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[local-with-no-value](open-local): the test reads the fill that the build gives a local with no initializer")
[[gnu::noipa]] std::uint32_t read_local(Parity parity) noexcept {
    std::uint32_t word;
    ::local_fill_test::write_when_odd(word, parity);
    return word;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The writer writes the local for an odd key, so the read gives its value.
void test_a_written_local_holds_its_value(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, read_local(Parity::odd) == ::local_fill_test::kWritten);
}

// The writer leaves the local alone for an even key, so the read gives the
// fill of the build.
void test_an_unwritten_local_holds_the_fill_of_the_build(TestRunnerCtx const& test) {
    std::uint32_t const seen = read_local(Parity::even);
    if (seen != CRUCIBLE_TEST_LOCAL_FILL) {
        ::foundation::core::report(::foundation::core::Sink::Err,
                                   "the local with no initializer holds {}, and the fill of the build is {}\n", seen,
                                   std::uint32_t{CRUCIBLE_TEST_LOCAL_FILL});
    }
    CRUCIBLE_TEST_ASSERT(test, seen == CRUCIBLE_TEST_LOCAL_FILL);
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_a_written_local_holds_its_value(test);
    test_an_unwritten_local_holds_the_fill_of_the_build(test);
    return 0;
}
