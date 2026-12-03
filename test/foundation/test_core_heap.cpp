// Tests of the allocation door of the Ref family (foundation/core/Heap.h)
// and of the Layout that it takes (foundation/alloc/Layout.h).
//
// The door takes one Layout, so no call gives it zero bytes or an alignment
// that is not a power of two.  The run-time doors of Layout refuse such a
// request with an error, and the process goes on.  The owners of the base,
// such as Box, give the door only layouts of their types.  test_core_box
// tests the storage that the door gives, through Box.

#include <foundation/core/Heap.h>

#include <foundation/Platform.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Abort.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace fp = ::fixy::process;

using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::foundation::core::ByteCount;
using ::foundation::core::ElementCount;
using ::foundation::core::TextView;
// The two calls of the allocation door in this test.  Only the owners of the
// base call the door, and each call here runs in a child that the door ends,
// so no storage comes back.
void take_storage(alloc::Layout const& layout) noexcept {
    static_cast<void>(::foundation::core::detail::heap_allocate_(layout));
}

void take_zeroed_storage(alloc::Layout const& layout) noexcept {
    static_cast<void>(::foundation::core::detail::heap_allocate_zeroed_(layout));
}

// The error of a refused request.  A request that the door takes gives the
// error zero_bytes, which no refusal below expects.
[[nodiscard]] alloc::LayoutError error_of(alloc::LayoutResult&& result) noexcept {
    return static_cast<alloc::LayoutResult&&>(result).err().value_or(alloc::LayoutError::zero_bytes);
}

// A request of zero bytes, an alignment that is not a power of two, and
// bytes past the largest object give an error, and the process goes on.
void test_bad_requests_give_errors(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::mint_layout(ByteCount{0}, alloc::Alignment{8}))
                                   == alloc::LayoutError::zero_bytes);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::mint_layout(ByteCount{8}, alloc::Alignment{0}))
                                   == alloc::LayoutError::alignment_not_power_of_two);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::mint_layout(ByteCount{8}, alloc::Alignment{24}))
                                   == alloc::LayoutError::alignment_not_power_of_two);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::mint_layout(ByteCount{~std::size_t{0} - 4096}, alloc::Alignment{8}))
                                   == alloc::LayoutError::too_large);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::Layout::of_array<std::uint64_t>(ElementCount{0}))
                                   == alloc::LayoutError::zero_bytes);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::Layout::of_array<std::uint64_t>(ElementCount{~std::size_t{0} / 4}))
                                   == alloc::LayoutError::too_large);
    CRUCIBLE_TEST_ASSERT(test, alloc::mint_alignment(ByteCount{48}).err().value_or(alloc::LayoutError::zero_bytes)
                                   == alloc::LayoutError::alignment_not_power_of_two);
}

// The zeroed door takes at most the alignment of calloc, 16 bytes, and a
// larger alignment ends the process in a child through expect_dies.
void test_zeroed_door_refuses_a_large_alignment(TestRunnerCtx const& test) {
    expect_dies(
        test,
        [] noexcept {
            alloc::Layout const line = alloc::mint_layout(ByteCount{64}, alloc::Alignment{64}).expect("a line layout");
            take_zeroed_storage(line);
        },
        ::foundation::core::TextView{
            "foundation: fatal: the zeroed allocation door got a request of 64 bytes at the alignment 64"});
}

// The margin of the address-space limit of a child of a large request.
constexpr std::size_t kChildMargin = std::size_t{1} << 30;

// Runs body in a child under an address-space limit of its size and
// kChildMargin bytes more (the address-space limit of fixy/os/Process.h),
// and gives the report of the child.  So a large request of body fails with
// no touch of the memory of the host.  A child whose limit fails ends by
// SIGABRT with the text of the assert.
template <class Body>
[[nodiscard]] fp::ChildReport run_under_limit(TestRunnerCtx const& test, Body body) {
    fp::Child child =
        fp::spawn_child(test, [&test, &body](fp::ForkedChild const& forked) noexcept {
            CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, ByteCount{kChildMargin}).is_ok());
            body();
        }).expect("the test starts a child");
    return fp::wait(std::move(child)).expect("the test waits for its child");
}

// Ends the test when the child of the report did not end by SIGABRT with
// expected in its standard error.  The output of the child goes to the
// standard error of the test first.
void require_death(TestRunnerCtx const& test, fp::ChildReport const& report, TextView expected) {
    bool const is_abort = report.is_signaled_by(::foundation::os::kAbortSignal);
    bool const has_text = ::foundation::core::find(report.output(), expected).is_some();
    if (!is_abort || !has_text) {
        ::foundation::core::report(::foundation::core::Sink::Err, "the child wrote:\n{}\n", report.output());
    }
    CRUCIBLE_TEST_ASSERT(test, is_abort && has_text);
}

// The allocator refuses a request that no address space holds, and the door
// ends the process with no null pointer for its caller.  The hook of the
// default options of src/foundation/os/Heap.cpp makes the allocator of a
// sanitizer give the null pointer too, so each build runs this test.
//
// The size comes from a function that the optimizer does not see into, so
// -Walloc-size-larger-than does not refuse a constant at the call.
[[gnu::noipa]] std::size_t too_large_request() noexcept { return std::size_t{1} << 62; }

void test_exhausted_memory_aborts(TestRunnerCtx const& test) {
    // too_large_request() is 2^62, a layout that no host holds.
    alloc::Layout const huge =
        alloc::mint_layout(ByteCount{too_large_request()}, alloc::Alignment{8}).expect("a layout of 2^62");
    alloc::Layout const huge_lines =
        alloc::mint_layout(ByteCount{too_large_request()}, alloc::Alignment{64}).expect("a layout of 2^62");
    // A request of two times the margin fails at the limit of the child.
    alloc::Layout const past_limit =
        alloc::mint_layout(ByteCount{2 * kChildMargin}, alloc::Alignment{16}).expect("two times the margin");

    fp::ChildReport const plain = run_under_limit(test, [huge] noexcept { take_storage(huge); });
    require_death(test, plain,
                  TextView{"the allocator gave no storage for 4611686018427387904 bytes at the alignment 8"});
    fp::ChildReport const aligned = run_under_limit(test, [huge_lines] noexcept { take_storage(huge_lines); });
    require_death(test, aligned,
                  TextView{"the allocator gave no storage for 4611686018427387904 bytes at the alignment 64"});
    fp::ChildReport const zeroed = run_under_limit(test, [past_limit] noexcept { take_zeroed_storage(past_limit); });
    require_death(test, zeroed, TextView{"the allocator gave no storage for 2147483648 bytes at the alignment 16"});
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_bad_requests_give_errors(test);
    test_zeroed_door_refuses_a_large_alignment(test);
    test_exhausted_memory_aborts(test);
    return 0;
}
