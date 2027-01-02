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
//   run_under_limit_as_is(test, margin, body)
//                                      the same with no first blocks, for a
//                                      test of the allocator that states what
//                                      the process took before
//   require_clean_exit(test, report)   ends the test when the child did not
//                                      exit with the code 0
//   require_death(test, report, text)  ends the test when the child did not
//                                      end by SIGABRT with text in its
//                                      standard error
//
// The child closes the spaces of the large blocks first (foundation/heap/LargeTesting.h).
// They reserve all their address space at the first take, and a limit after that
// refuses no block of them.  A process that starts under such a limit has no space.  So
// each block of more than 2 MiB of the child is a span, whose map the limit can refuse.
//
// The child takes a small block and a block of more than 2 MiB before it sets
// the limit, and gives them back.  The allocator of the base reserves its
// address space at the first take of each kind (foundation/alloc/Root.h and
// foundation/alloc/Spans.h).  With no first take, the limit would refuse the
// start of the allocator in place of the request of the test.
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
#include <foundation/AlignedBytes.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/LargeTesting.h>
#include <foundation/os/Abort.h>

#include <cstddef>
#include <utility>

namespace crucible::test {

// The margin of the address-space limit of a child: the child can take this
// many bytes of address space more than its size at the start of the body.
inline constexpr std::size_t kChildMargin = std::size_t{1} << 30;

// The first blocks of a child: one of a slab, and one past the largest slab.
inline void take_first_blocks() noexcept {
    using LineBytes = ::foundation::alloc::BlockBytes<64>;
    auto const allocation = ::foundation::effects::testing::test().alloc;
    static_cast<void>(::foundation::mint_aligned_bytes(allocation, LineBytes::constant<64>()));
    static_cast<void>(::foundation::mint_aligned_bytes(allocation, LineBytes::constant<(std::size_t{3} << 20)>()));
}

// The report of a child that runs prepare, sets the limit, and runs body.
template <class Prepare, class Body>
[[nodiscard]] ::fixy::process::ChildReport run_limited_child(::fixy::TestRunnerCtx const& test,
                                                             ::foundation::core::ByteCount margin,
                                                             Prepare const& prepare, Body const& body) {
    namespace fp = ::fixy::process;
    auto const limited = [&test, margin, &prepare, &body](fp::ForkedChild const& forked) noexcept {
        ::foundation::heap::LargeTesting::close_large_range(test.cap());
        prepare();
        CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, margin).is_ok());
        body();
    };
    fp::Child child = fp::spawn_child(test, limited).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_under_limit_as_is(::fixy::TestRunnerCtx const& test,
                                                                 ::foundation::core::ByteCount margin, Body body) {
    return run_limited_child(test, margin, [] noexcept {}, body);
}

template <class Body>
[[nodiscard]] ::fixy::process::ChildReport run_under_limit(::fixy::TestRunnerCtx const& test,
                                                           ::foundation::core::ByteCount margin, Body body) {
    return run_limited_child(test, margin, [] noexcept { take_first_blocks(); }, body);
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
