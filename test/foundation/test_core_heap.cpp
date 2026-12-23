// Tests of the allocation door of the Ref family (foundation/core/Heap.h)
// and of the Layout that it takes (foundation/alloc/Layout.h).
//
// The door takes one Layout, so no call gives it zero bytes or an alignment
// that is not a power of two.  The run-time doors of Layout refuse such a
// request with an error, and the process goes on.  The owners of the base,
// such as Box, give the door only layouts of their types.  test_core_box
// tests the storage that the door gives, through Box.  Each request that the
// allocator refuses runs in a child under an address-space limit
// (limited_child.h).

#include <foundation/core/Heap.h>

#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/core/DataAddress.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/alloc/Layout.h>
#include <foundation/effects/Effect.h>

#include "limited_child.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace alloc = ::foundation::alloc;
namespace fp = ::fixy::process;

using ::crucible::test::kChildMargin;
using ::crucible::test::require_death;
using ::crucible::test::run_under_limit;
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
// bytes past the largest object give an error, and the process goes on.  An
// Alignment of a constant that is no power of two does not compile, so the
// count of the run time goes through mint_alignment.
void test_bad_requests_give_errors(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::mint_layout(ByteCount{0}, alloc::Alignment{std::size_t{8}}))
                                   == alloc::LayoutError::zero_bytes);
    CRUCIBLE_TEST_ASSERT(test, alloc::mint_alignment(ByteCount{0}).err().value_or(alloc::LayoutError::zero_bytes)
                                   == alloc::LayoutError::alignment_not_power_of_two);
    CRUCIBLE_TEST_ASSERT(test, alloc::mint_alignment(ByteCount{24}).err().value_or(alloc::LayoutError::zero_bytes)
                                   == alloc::LayoutError::alignment_not_power_of_two);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::mint_layout(ByteCount{~std::size_t{0} - 4096}, alloc::Alignment{8}))
                                   == alloc::LayoutError::too_large);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::Layout::of_array<std::uint64_t>(ElementCount{0}))
                                   == alloc::LayoutError::zero_bytes);
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::Layout::of_array<std::uint64_t>(ElementCount{~std::size_t{0} / 4}))
                                   == alloc::LayoutError::too_large);
    CRUCIBLE_TEST_ASSERT(test, alloc::mint_alignment(ByteCount{48}).err().value_or(alloc::LayoutError::zero_bytes)
                                   == alloc::LayoutError::alignment_not_power_of_two);
    alloc::Alignment const past_a_huge_page =
        alloc::mint_alignment(ByteCount{2 * alloc::kMostBlockAlignment}).expect("a power of two");
    CRUCIBLE_TEST_ASSERT(test, error_of(alloc::mint_layout(ByteCount{1}, past_a_huge_page))
                                   == alloc::LayoutError::alignment_too_large);
}

// True when each byte of the block reads zero and its first byte lies at the
// alignment.  Complexity: linear in the bytes.
template <std::size_t Align>
[[nodiscard]] bool is_zero_and_aligned(::foundation::AlignedBytes<Align> const& block) noexcept {
    std::size_t not_zero = 0;
    for (std::uint8_t const byte : block.view())
        not_zero += std::size_t{byte != 0};
    return not_zero == 0
        && ::foundation::core::address_of(block.view().get(0).expect("a block has a byte"))
               .template is_aligned<Align>();
}

// Writes each byte of a block and gives it back, and then takes a zeroed block
// of the same bytes from the door that does not fail and from the door that
// can fail.  Complexity: linear in the bytes.
template <std::size_t Bytes, std::size_t Align>
void take_zeroed_after_a_write(TestRunnerCtx const& test) noexcept {
    ::foundation::effects::Alloc const capability = ::foundation::effects::testing::test().alloc;
    constexpr alloc::BlockBytes<Align> bytes = alloc::BlockBytes<Align>::template constant<Bytes>();
    static_cast<void>(::foundation::mint_aligned_bytes(capability, bytes).fill(std::uint8_t{0xEE}));
    CRUCIBLE_TEST_ASSERT(test, is_zero_and_aligned(::foundation::mint_aligned_bytes_zeroed(capability, bytes)));
    static_cast<void>(::foundation::mint_aligned_bytes(capability, bytes).fill(std::uint8_t{0xEE}));
    CRUCIBLE_TEST_ASSERT(
        test,
        is_zero_and_aligned(
            ::foundation::try_mint_aligned_bytes_zeroed(capability, bytes).expect("the host gives a small block")));
}

// The zeroed doors take each alignment of a layout, up to 2 MiB, and each byte
// of the block reads zero, also after an owner wrote the storage.
template <std::size_t Align = 1>
void test_zeroed_doors_take_each_alignment(TestRunnerCtx const& test) {
    take_zeroed_after_a_write<Align, Align>(test);
    take_zeroed_after_a_write<3 * Align, Align>(test);
    if constexpr (Align < alloc::kMostBlockAlignment) test_zeroed_doors_take_each_alignment<2 * Align>(test);
}

// The allocator refuses a request that the address space of the child does
// not hold, and the door ends the process with no null pointer for its
// caller.  The hook of the default options of src/foundation/os/Heap.cpp
// makes the allocator of a sanitizer give the null pointer too, so each
// build runs this test.
//
// The size comes from a function that the optimizer does not see into, so
// -Walloc-size-larger-than does not refuse a constant at the call.
[[gnu::noipa]] std::size_t largest_request() noexcept { return alloc::kMaxBlockBytes; }

void test_exhausted_memory_aborts(TestRunnerCtx const& test) {
    // largest_request() is 1 TiB.  The largest layout at an alignment holds
    // one step of the alignment less, so its unaligned storage fits the bound,
    // and the limit of the child refuses each of the two.
    alloc::Layout const huge =
        alloc::mint_layout(ByteCount{largest_request() - 8}, alloc::Alignment{8}).expect("the largest layout");
    alloc::Layout const huge_lines =
        alloc::mint_layout(ByteCount{largest_request() - 64}, alloc::Alignment{64}).expect("the largest layout");
    // A request of two times the margin fails at the limit of the child.
    alloc::Layout const past_limit =
        alloc::mint_layout(ByteCount{2 * kChildMargin}, alloc::Alignment{16}).expect("two times the margin");

    fp::ChildReport const plain = run_under_limit(test, [huge] noexcept { take_storage(huge); });
    require_death(test, plain, TextView{"the allocator gave no storage for 1099511627768 bytes at the alignment 8"});
    fp::ChildReport const aligned = run_under_limit(test, [huge_lines] noexcept { take_storage(huge_lines); });
    require_death(test, aligned, TextView{"the allocator gave no storage for 1099511627712 bytes at the alignment 64"});
    fp::ChildReport const zeroed = run_under_limit(test, [past_limit] noexcept { take_zeroed_storage(past_limit); });
    require_death(test, zeroed, TextView{"the allocator gave no storage for 2147483648 bytes at the alignment 16"});
}

// A release with other bytes than the bytes of the allocation ends the
// process in a build with a sanitizer, at each of the two release doors.  The
// right bytes pass, also the bytes of a layout that end inside a step of its
// alignment: the allocator of a sanitizer refuses such a request of aligned_alloc,
// so the door rounds it up.  A build with no sanitizer compares nothing, so the
// wrong releases run only in a build that refuses them.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
void take_and_give_bytes(alloc::Layout layout, ByteCount bytes) noexcept {
    using namespace ::foundation::core::detail;
    heap_release_storage_(heap_allocate_(layout), bytes);
}

void take_and_give_layout(alloc::Layout layout, alloc::Layout given) noexcept {
    using namespace ::foundation::core::detail;
    heap_release_(heap_allocate_(layout), given);
    heap_release_(heap_allocate_zeroed_(layout), given);
}

void test_wrong_release_bytes_abort(TestRunnerCtx const& test) {
    constexpr alloc::Layout wide = alloc::Layout::of_bytes<4096, 64>();
    take_and_give_bytes(wide, wide.bytes());
    take_and_give_layout(wide, wide);
    constexpr alloc::Layout inside_a_step = alloc::Layout::of_bytes<8, 64>();
    take_and_give_layout(inside_a_step, inside_a_step);
    constexpr alloc::Layout inside_a_malloc_step = alloc::Layout::of_bytes<24, 16>();
    take_and_give_layout(inside_a_malloc_step, inside_a_malloc_step);
    expect_dies(
        test, [] noexcept { take_and_give_bytes(wide, ByteCount{4095}); },
        TextView{"the allocation door got a block of 4096 bytes back with the count of 4095 bytes"});
    expect_dies(
        test, [] noexcept { take_and_give_layout(wide, alloc::Layout::of_bytes<4160, 64>()); },
        TextView{"the allocation door got a block of 4096 bytes back with the count of 4160 bytes"});
}
#else
void test_wrong_release_bytes_abort(TestRunnerCtx const& /*test*/) {}
#endif

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_bad_requests_give_errors(test);
    test_wrong_release_bytes_abort(test);
    test_zeroed_doors_take_each_alignment(test);
    test_exhausted_memory_aborts(test);
    return 0;
}
