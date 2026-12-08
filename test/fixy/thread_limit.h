// A limit of the threads of the user, for a test of a thread start that the
// kernel refuses.  The test runs the limit in a child process (expect_dies of
// fixy/check/Check.h), so the limit ends with the child.  The definition
// stands in thread_limit.cpp, the one opt-out region of the tree for this
// oracle, and each test that needs the limit links its object.

#pragma once

namespace test_thread_limit {

// Limits the threads of the user to one, so the kernel refuses each new
// thread of the process, and the start of a thread gives EAGAIN.  True when
// the kernel took the limit.
[[nodiscard]] bool limit_threads_to_one() noexcept;

}  // namespace test_thread_limit
