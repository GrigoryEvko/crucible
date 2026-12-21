#pragma once

// The exit code of a test that did not run its subject.
//
// A test that prints a skip line and exits with 0 counts as a pass, so a host
// that never runs the subject looks as good as one that does.  A test that
// ends with kSkippedExit counts as skipped, and the gate gives its name.  The
// CMakeLists.txt of the test states the same number as its SKIP_RETURN_CODE.
// With no such property the code is a failure, so a test that lacks the
// property does not pass in silence.
//
// A skip is only for a host that cannot run the subject.  An error of the
// code under test is a failure.

namespace crucible::test {

inline constexpr int kSkippedExit = 77;

}  // namespace crucible::test
