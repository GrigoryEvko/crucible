// The checks of the C symbols memcpy, memmove, memset and memcmp of the base
// (src/foundation/os/Memory.cpp, MemoryProfile of foundation/core/MemoryForms.h).
//
// Overlap
//   In a build with the test oracles, which is each build with a sanitizer, a
//   memcpy of two ranges that overlap ends the process with the size, the
//   distance and the two addresses.  Two equal ranges, two ranges that touch
//   and a memmove of an overlap pass.  In the lean build, memcpy of an
//   overlap runs the body of memmove and gives the bytes of the source.  Each
//   typed copy of two runs apart (foundation/core/MemoryRuns.h) ends the
//   process in the same way.
//
// Shadow
//   Under AddressSanitizer, each symbol checks each whole range before its
//   first access, so the report names the first bad byte and the kind of the
//   access, also for a memcmp whose first difference comes before that byte.
//
// Object
//   A typed entry compares its count with the size that GCC knows of the
//   object.  With a count of the run time, a build with the oracles ends the
//   process.  A count that GCC knows ends the build
//   (test/foundation/neg/neg_memory_run_past_target_object.cpp).  The _chk
//   symbols of src/foundation/os/MemoryChecked.cpp make the compare in each
//   build.
//
// Each violation runs in a child process.  A fatal end is SIGABRT, and the
// runtime of AddressSanitizer ends the child with an exit code, so those
// cases read the report of the child.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::fixy::TestRunnerCtx;
using ::foundation::core::View;

// The count of the bytes of the block of a ramp.
constexpr std::size_t kBlockBytes = 64;
using BlockBytes = ::foundation::alloc::BlockBytes<1>;
using Block = ::foundation::AlignedBytes<1>;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[raw-memory-symbols]: the C symbols of memory get ranges that overlap or run past a block, which the checks of the symbols must refuse")

// A call of memcpy, memmove, memset or memcmp with counts and addresses that
// the optimizer cannot read, so the call reaches the C symbol.
[[gnu::noipa]] void copy_between(View<std::uint8_t> to, View<std::uint8_t> from, std::size_t size) noexcept {
    __builtin_memcpy(::foundation::core::foreign_first(to), ::foundation::core::foreign_first(from), size);
}

[[gnu::noipa]] void move_between(View<std::uint8_t> to, View<std::uint8_t> from, std::size_t size) noexcept {
    __builtin_memmove(::foundation::core::foreign_first(to), ::foundation::core::foreign_first(from), size);
}

[[gnu::noipa]] void fill_block(View<std::uint8_t> to, std::size_t size) noexcept {
    __builtin_memset(::foundation::core::foreign_first(to), 0x5A, size);
}

[[gnu::noipa, nodiscard]] int compare_blocks(View<std::uint8_t> left, View<std::uint8_t> right,
                                             std::size_t size) noexcept {
    return __builtin_memcmp(::foundation::core::foreign_first(left), ::foundation::core::foreign_first(right), size);
}

// The fortified calls of code outside of the base.  GCC gives the size of the
// target to a call of the _chk symbol, and it reads no held count here.
[[gnu::noipa]] void run_fortified_calls(View<std::uint8_t> block, std::size_t size, std::size_t held) noexcept {
    using ::foundation::core::foreign_first;
    __builtin___memset_chk(foreign_first(block), 0x105, size, held);
    __builtin___memmove_chk(foreign_first(block) + 8, foreign_first(block), size, held);
    __builtin___memcpy_chk(foreign_first(block) + 32, foreign_first(block), size, held);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The window of size bytes of a block from a position.
[[nodiscard]] View<std::uint8_t> window_of(View<std::uint8_t> block, std::size_t first, std::size_t size) noexcept {
    return block.window(first, size).expect("the window is in the block");
}

// A memcpy of size bytes between two windows of one block.
void copy_in_block(View<std::uint8_t> block, std::size_t to, std::size_t from, std::size_t size) noexcept {
    copy_between(window_of(block, to, size), window_of(block, from, size), size);
}

// The typed copies of two runs apart, one for each class of stores and one of
// a batch (foundation/core/MemoryRuns.h).
template <::foundation::os::StoreClass Store>
[[gnu::noipa]] void copy_apart_between(View<std::uint8_t> to, View<std::uint8_t> from, std::size_t size) noexcept {
    ::foundation::os::copy_run<::foundation::os::RunRelation::apart, Store>(
        ::foundation::core::foreign_first(to), ::foundation::core::foreign_first(from), size);
}

// The copy of a constant count, which stands in line and calls no body.
[[gnu::noipa]] void copy_fixed_between(View<std::uint8_t> to, View<std::uint8_t> from) noexcept {
    ::foundation::os::copy_fixed<32, ::foundation::os::RunRelation::apart>(::foundation::core::foreign_first(to),
                                                                           ::foundation::core::foreign_first(from));
}

// The copy of a short run, which stands in line, of at most 48 elements.
[[gnu::noipa]] void copy_short_between(View<std::uint8_t> to, View<std::uint8_t> from, std::size_t size) noexcept {
    ::foundation::os::copy_short<48, ::foundation::os::RunRelation::apart>(
        ::foundation::core::foreign_first(to), ::foundation::core::foreign_first(from), size);
}

[[gnu::noipa]] void copy_batch_between(View<std::uint8_t> to, View<std::uint8_t> from, std::size_t size) noexcept {
    ::foundation::os::StreamBatch batch{};
    batch.copy(::foundation::core::foreign_first(to), ::foundation::core::foreign_first(from), size);
}

// A copy, a fill and a compare of a run that starts at a local object of one
// element.  GCC knows the object at the call, and the count only at run time.
[[gnu::noipa]] void copy_into_a_word(View<std::uint64_t const> from, std::size_t count) noexcept {
    std::uint64_t target = 0;
    ::foundation::os::copy_run<::foundation::os::RunRelation::apart>(&target, ::foundation::core::foreign_first(from),
                                                                     count);
    ::foundation::core::report(::foundation::core::Sink::Out, "the copy ended with {}\n", target);
}

[[gnu::noipa]] void fill_a_byte(std::size_t count) noexcept {
    std::uint8_t target = 0;
    ::foundation::os::fill_run(&target, std::uint8_t{7}, count);
    ::foundation::core::report(::foundation::core::Sink::Out, "the fill ended with {}\n", target);
}

[[gnu::noipa, nodiscard]] int compare_with_a_word(View<std::uint64_t const> right, std::size_t count) noexcept {
    std::uint64_t const left = 0;
    return ::foundation::os::compare_run(&left, ::foundation::core::foreign_first(right), count);
}

// A block of count bytes whose byte at each position is its position plus a
// start.
template <std::size_t Count>
[[nodiscard]] Block mint_ramp(TestRunnerCtx const& test, std::uint8_t start) {
    Block block = ::foundation::mint_aligned_bytes(test.cap().alloc, BlockBytes::template constant<Count>())
                      .fill(std::uint8_t{0});
    std::uint8_t value = start;
    for (std::uint8_t& byte : block.view()) {
        byte = value;
        ++value;
    }
    return block;
}

// True when size bytes from the offset at hold the ramp that starts at value.
[[nodiscard]] bool holds_ramp(View<std::uint8_t const> bytes, std::size_t at, std::size_t size,
                              std::uint8_t value) noexcept {
    std::uint8_t expected = value;
    for (std::uint8_t const byte : bytes.window(at, size).expect("the range is in the block")) {
        if (byte != expected) return false;
        ++expected;
    }
    return true;
}

// Two equal ranges, two ranges that touch, and a memmove of an overlap pass
// in each build.
void test_ranges_that_pass(TestRunnerCtx const& test) {
    Block block = mint_ramp<kBlockBytes>(test, 0);
    copy_in_block(block.view(), 0, 0, 32);
    CRUCIBLE_TEST_ASSERT(test, holds_ramp(block.view(), 0, kBlockBytes, 0));
    copy_in_block(block.view(), 32, 0, 32);
    CRUCIBLE_TEST_ASSERT(test, holds_ramp(block.view(), 0, 32, 0) && holds_ramp(block.view(), 32, 32, 0));
    Block moved = mint_ramp<kBlockBytes>(test, 0);
    move_between(window_of(moved.view(), 16, 32), window_of(moved.view(), 0, 32), 32);
    CRUCIBLE_TEST_ASSERT(test, holds_ramp(moved.view(), 16, 32, 0) && holds_ramp(moved.view(), 0, 16, 0));
}

// A memcpy of an overlap, in each direction and by one byte, ends the
// process in a build with the oracles.  In the lean build it gives the bytes
// of the source.
void test_an_overlap_of_memcpy(TestRunnerCtx const& test) {
    if constexpr (::foundation::has_test_oracles) {
        Block block = mint_ramp<kBlockBytes>(test, 0);
        ::fixy::check::expect_dies(
            test, [&block]() noexcept { copy_in_block(block.view(), 16, 0, 32); },
            "a copy of two ranges apart got two ranges of 32 bytes that overlap");
        ::fixy::check::expect_dies(
            test, [&block]() noexcept { copy_in_block(block.view(), 16, 0, 32); }, "starts 16 bytes after the source");
        ::fixy::check::expect_dies(
            test, [&block]() noexcept { copy_in_block(block.view(), 0, 16, 32); }, "starts 16 bytes before the source");
        ::fixy::check::expect_dies(
            test, [&block]() noexcept { copy_in_block(block.view(), 1, 0, 32); }, "starts 1 bytes after the source");
    } else {
        Block up = mint_ramp<kBlockBytes>(test, 0);
        copy_in_block(up.view(), 16, 0, 32);
        CRUCIBLE_TEST_ASSERT(test, holds_ramp(up.view(), 16, 32, 0) && holds_ramp(up.view(), 0, 16, 0));
        Block down = mint_ramp<kBlockBytes>(test, 0);
        copy_in_block(down.view(), 0, 16, 32);
        CRUCIBLE_TEST_ASSERT(test, holds_ramp(down.view(), 0, 32, 16) && holds_ramp(down.view(), 32, 16, 32));
    }
}

// Each typed copy of two runs apart ends the process at an overlap in a build
// with the oracles, and it passes two runs that touch in each build.
void test_an_overlap_of_a_typed_copy(TestRunnerCtx const& test) {
    using ::foundation::os::StoreClass;
    using Bytes = View<std::uint8_t>;
    auto const check = [&test](auto const& copy) {
        Block touching = mint_ramp<kBlockBytes>(test, 0);
        copy(window_of(touching.view(), 32, 32), window_of(touching.view(), 0, 32));
        CRUCIBLE_TEST_ASSERT(test, holds_ramp(touching.view(), 0, 32, 0) && holds_ramp(touching.view(), 32, 32, 0));
        if constexpr (::foundation::has_test_oracles) {
            Block block = mint_ramp<kBlockBytes>(test, 0);
            ::fixy::check::expect_dies(
                test,
                [&block, &copy]() noexcept { copy(window_of(block.view(), 16, 32), window_of(block.view(), 0, 32)); },
                "a copy of two ranges apart got two ranges of 32 bytes that overlap");
        }
    };
    check([](Bytes to, Bytes from) noexcept { copy_apart_between<StoreClass::by_start_fact>(to, from, 32); });
    check([](Bytes to, Bytes from) noexcept { copy_apart_between<StoreClass::through_caches>(to, from, 32); });
    check([](Bytes to, Bytes from) noexcept { copy_apart_between<StoreClass::past_caches>(to, from, 32); });
    check([](Bytes to, Bytes from) noexcept { copy_batch_between(to, from, 32); });
    check([](Bytes to, Bytes from) noexcept { copy_fixed_between(to, from); });
    check([](Bytes to, Bytes from) noexcept { copy_short_between(to, from, 32); });
}

// A short run of the most elements of its type passes in each build.  One
// element more ends the process in a build with the oracles.  The lean build
// makes no compare, so this test runs no such call there.
void test_a_short_run_past_its_most(TestRunnerCtx const& test) {
    Block source = mint_ramp<kBlockBytes>(test, 7);
    Block target = mint_ramp<kBlockBytes>(test, 0);
    copy_short_between(target.view(), source.view(), 48);
    CRUCIBLE_TEST_ASSERT(test, holds_ramp(target.view(), 0, 48, 7) && holds_ramp(target.view(), 48, 16, 48));
    if constexpr (::foundation::has_test_oracles) {
        ::fixy::check::expect_dies(
            test, [&source, &target]() noexcept { copy_short_between(target.view(), source.view(), 49); },
            "a short run got 49 elements, and its type gives at most 48");
    }
}

// A typed entry whose count goes past an object that GCC knows ends the process
// in a build with the oracles, with the two sizes.  The lean build makes no
// compare at run time, so this test runs no such call there.
void test_a_run_past_its_object(TestRunnerCtx const& test) {
    ::foundation::core::FixedArray<std::uint64_t, 4> const source{1, 2, 3, 4};
    copy_into_a_word(source.view(), 1);
    fill_a_byte(1);
    CRUCIBLE_TEST_ASSERT(test, compare_with_a_word(source.view(), 1) == -1);
    if constexpr (::foundation::has_test_oracles) {
        constexpr ::foundation::core::TextView kWordReport{"goes past the end of its object, which holds 8 bytes"};
        constexpr ::foundation::core::TextView kByteReport{"goes past the end of its object, which holds 1 bytes"};
        ::fixy::check::expect_dies(test, [&source]() noexcept { copy_into_a_word(source.view(), 2); }, kWordReport);
        ::fixy::check::expect_dies(test, []() noexcept { fill_a_byte(2); }, kByteReport);
        ::fixy::check::expect_dies(
            test, [&source]() noexcept { static_cast<void>(compare_with_a_word(source.view(), 2)); }, kWordReport);
    }
}

// The _chk symbols give the bytes of the plain ones, and they end the process in
// each build when the count is larger than the target.
void test_fortified_calls(TestRunnerCtx const& test) {
    Block block = mint_ramp<kBlockBytes>(test, 0);
    run_fortified_calls(block.view(), 16, 16);
    for (std::uint8_t const byte : block.view().window(0, 48).expect("the calls write 48 bytes at most")) {
        CRUCIBLE_TEST_ASSERT(test, byte == 5 || byte >= 24);
    }
    ::fixy::check::expect_dies(
        test, [&block]() noexcept { run_fortified_calls(block.view(), 16, 15); },
        "a memory run of 16 bytes at the address");
    ::fixy::check::expect_dies(
        test, [&block]() noexcept { run_fortified_calls(block.view(), 16, 15); }, "which holds 15 bytes from there");
}

// Runs body in a child and tells if AddressSanitizer ended it with a report
// of one byte of the kind, at the first byte past the block of the region.
// For each other end, it writes the output of the child.
template <class Body>
[[nodiscard]] bool reports_first_byte_past(TestRunnerCtx const& test, ::foundation::core::TextView kind,
                                           ::foundation::core::TextView region, Body&& body) {
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(
            ::fixy::process::spawn_child(test, std::forward<Body>(body)).expect("the test starts a child"))
            .expect("the test waits for its child");
    bool const is_caught = !report.is_exit_with(0)
                        && ::foundation::core::find(
                               report.output(), ::foundation::core::TextView{"AddressSanitizer: heap-buffer-overflow"})
                               .is_some()
                        && ::foundation::core::find(report.output(), kind).is_some()
                        && ::foundation::core::find(report.output(), region).is_some();
    if (!is_caught) {
        ::foundation::core::report(::foundation::core::Sink::Err, "the child ended with no such report: {}\n",
                                   report.output());
    }
    return is_caught;
}

// Under AddressSanitizer, a range that runs one byte past its block gives a
// report of that byte: a read of memcpy, a write of memset, and a read of
// memcmp whose first difference is at the byte 0, long before the end of the
// block.  With no check of the whole range, memcmp stops at that difference
// and reads no byte past the block.
void test_a_range_past_a_block(TestRunnerCtx const& test) {
    if constexpr (::foundation::os::kPoisonEndsAccess) {
        constexpr ::foundation::core::TextView kSmallRegion{"is located 0 bytes after 16-byte region"};
        constexpr ::foundation::core::TextView kLongRegion{"is located 0 bytes after 1000-byte region"};
        Block block = mint_ramp<16>(test, 1);
        Block target = mint_ramp<kBlockBytes>(test, 0);
        CRUCIBLE_TEST_ASSERT(
            test, reports_first_byte_past(test, "READ of size 1", kSmallRegion, [&block, &target]() noexcept {
                copy_between(target.view(), block.view(), 17);
            }));
        CRUCIBLE_TEST_ASSERT(test, reports_first_byte_past(test, "WRITE of size 1", kSmallRegion,
                                                           [&block]() noexcept { fill_block(block.view(), 17); }));
        Block longer = mint_ramp<1000>(test, 1);
        Block other = mint_ramp<2000>(test, 0);
        CRUCIBLE_TEST_ASSERT(
            test, reports_first_byte_past(test, "READ of size 1", kLongRegion, [&longer, &other]() noexcept {
                int const order = compare_blocks(longer.view(), other.view(), 1001);
                ::foundation::core::report(::foundation::core::Sink::Err, "the compare gave {}\n", order);
            }));
    }
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_ranges_that_pass(test);
    test_an_overlap_of_memcpy(test);
    test_an_overlap_of_a_typed_copy(test);
    test_a_short_run_past_its_most(test);
    test_a_run_past_its_object(test);
    test_fortified_calls(test);
    test_a_range_past_a_block(test);
    ::foundation::core::report(::foundation::core::Sink::Out, "test_os_memory_checks: ALL PASSED\n");
    return 0;
}
