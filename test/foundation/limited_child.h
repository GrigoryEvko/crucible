#pragma once

// The child of a test under an address-space limit (the address-space limit
// of fixy/os/Process.h).  A request of an allocator past the limit fails with
// no touch of the memory of the host, so each test of a refused allocation
// runs its request in such a child, and never in the test process.
//
//   run_under_limit(test, body)        runs body in a child under a limit of
//                                      its size and kChildMargin bytes more,
//                                      and gives the report of the child
//   run_under_limit(test, margin, body)
//                                      the same, with the margin of the
//                                      caller
//   require_clean_exit(test, report)   ends the test when the child did not
//                                      exit with the code 0
//   require_death(test, report, text)  ends the test when the child did not
//                                      end by SIGABRT with text in its
//                                      standard error
//
// A failed assert in the body ends the child by SIGABRT with the text of the
// assert.  Each require writes the output of the child to the standard error
// of the test before it ends the test.  In a build with a sanitizer, a refused
// request gives a null pointer only with the option
// allocator_may_return_null=1, which the hook of src/foundation/os/Heap.cpp
// sets.  An environment that sets the option to 0 makes the sanitizer end the
// child, and the test fails.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/os/Abort.h>

#include <cstddef>
#include <utility>

namespace crucible::test {

// The margin of the address-space limit of a child: the child can take this
// many bytes of address space more than its size at the start of the body.
inline constexpr std::size_t kChildMargin = std::size_t{1} << 30;

template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_under_limit(::fixy::TestRunnerCtx const& test,
                                                           ::foundation::core::ByteCount margin, Body body) {
    namespace fp = ::fixy::process;
    auto const limited = [&test, margin, &body](fp::ForkedChild const& forked) noexcept {
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, margin).is_ok());
        body();
    };
    fp::Child child = fp::spawn_child(test, limited).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_under_limit(::fixy::TestRunnerCtx const& test, Body body) {
    return run_under_limit(test, ::foundation::core::ByteCount{kChildMargin}, static_cast<Body&&>(body));
}

inline void require_clean_exit(::fixy::TestRunnerCtx const& test, ::fixy::process::ChildReport const& report) {
    bool const is_clean = report.is_exit_with(0);
    if (!is_clean) {
        ::foundation::core::report(::foundation::core::Sink::Err, "the child wrote:\n{}\n", report.output());
    }
    CRUCIBLE_TEST_ASSERT(test, is_clean);
}

inline void require_death(::fixy::TestRunnerCtx const& test, ::fixy::process::ChildReport const& report,
                          ::foundation::core::TextView expected) {
    bool const is_abort = report.is_signaled_by(::foundation::os::kAbortSignal);
    bool const has_text = ::foundation::core::find(report.output(), expected).is_some();
    if (!is_abort || !has_text) {
        ::foundation::core::report(::foundation::core::Sink::Err, "the child wrote:\n{}\n", report.output());
    }
    CRUCIBLE_TEST_ASSERT(test, is_abort && has_text);
}

}  // namespace crucible::test
