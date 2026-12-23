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
namespace door = ::foundation::core::detail;

// The facts of a run of bytes at the alignment, as those of an AlignedBytes.
template <std::size_t Align>
using BytesAt = door::BoundedCount<std::uint8_t, Align>;

// A count of bytes at the alignment, for the takes of this test.
template <std::size_t Align>
[[nodiscard]] typename BytesAt<Align>::count bytes_at(std::size_t bytes) noexcept {
    return BytesAt<Align>::count::check(bytes).expect("the count of the test is a layout");
}

// The two takes of storage with no owner.  Each one runs in a child that the take ends,
// so no storage comes back.
template <std::size_t Align>
void take_storage(std::size_t bytes) noexcept {
    static_cast<void>(
        door::take_storage_<BytesAt<Align>>(::foundation::effects::testing::test().alloc, bytes_at<Align>(bytes)));
}

template <std::size_t Align>
void take_zeroed_storage(std::size_t bytes) noexcept {
    static_cast<void>(door::take_zeroed_storage_<BytesAt<Align>>(::foundation::effects::testing::test().alloc,
                                                                 bytes_at<Align>(bytes)));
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
    // A request of two times the margin fails at the limit of the child.
    fp::ChildReport const plain = run_under_limit(test, [] noexcept { take_storage<8>(largest_request() - 8); });
    require_death(test, plain, TextView{"the allocator gave no storage for 1099511627768 bytes at the alignment 8"});
    fp::ChildReport const aligned = run_under_limit(test, [] noexcept { take_storage<64>(largest_request() - 64); });
    require_death(test, aligned, TextView{"the allocator gave no storage for 1099511627712 bytes at the alignment 64"});
    fp::ChildReport const zeroed = run_under_limit(test, [] noexcept { take_zeroed_storage<16>(2 * kChildMargin); });
    require_death(test, zeroed, TextView{"the allocator gave no storage for 2147483648 bytes at the alignment 16"});
}

// A release with other bytes than the bytes of the allocation ends the
// process in a build with a sanitizer, at each of the two release doors.  The
// right bytes pass, also the bytes of a layout that end inside a step of its
// alignment: the allocator of a sanitizer refuses such a request of aligned_alloc,
// so the door rounds it up.  A build with no sanitizer compares nothing, so the
// wrong releases run only in a build that refuses them.
//
// The storage goes back through the state of an owner: the state of an AlignedBytes at
// the alignment 1 names a count of bytes, and the state of a Hole names a layout.  Only
// facts with a count have a zeroed take, and their count rounds up to the alignment, so
// the zeroed storage goes back through the state of an AlignedBytes at its alignment.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
template <std::size_t Bytes, std::size_t Align>
void take_and_give_bytes(std::size_t given) noexcept {
    using Facts = door::UntypedBytes<Bytes, Align>;
    using State = door::owner::AlignedBytesState<1, ::foundation::core::Alloc>;
    ::foundation::core::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    door::OwnerBlocks::give_blocks(State{static_cast<std::uint8_t*>(door::take_storage_<Facts>(alloc)), given});
}

template <std::size_t Bytes, std::size_t Align, std::size_t GivenBytes = Bytes>
void take_and_give_layout() noexcept {
    using Facts = door::UntypedBytes<Bytes, Align>;
    using State = door::owner::HoleState<GivenBytes, Align, ::foundation::core::Alloc>;
    using ZeroedState = door::owner::AlignedBytesState<Align, ::foundation::core::Alloc>;
    ::foundation::core::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    door::OwnerBlocks::give_blocks(State{door::take_storage_<Facts>(alloc)});
    door::OwnerBlocks::give_blocks(
        ZeroedState{door::take_zeroed_storage_<BytesAt<Align>>(alloc, bytes_at<Align>(Bytes)), GivenBytes});
}

void test_wrong_release_bytes_abort(TestRunnerCtx const& test) {
    take_and_give_bytes<4096, 64>(4096);
    take_and_give_layout<4096, 64>();
    take_and_give_layout<8, 64>();
    take_and_give_layout<24, 16>();
    expect_dies(
        test, [] noexcept { take_and_give_bytes<4096, 64>(4095); },
        TextView{"the allocation door got a block of 4096 bytes back with the count of 4095 bytes"});
    expect_dies(
        test, [] noexcept { take_and_give_layout<4096, 64, 4160>(); },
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
