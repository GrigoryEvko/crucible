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

// A call of memcpy, memset or memcmp with counts and addresses that the
// optimizer cannot read, so the call reaches the C symbol.
[[gnu::noipa]] void copy_in_block(View<std::uint8_t> block, std::size_t to, std::size_t from,
                                  std::size_t size) noexcept {
    std::uint8_t* const first = ::foundation::core::foreign_first(block);
    __builtin_memcpy(first + to, first + from, size);
}

[[gnu::noipa]] void move_in_block(View<std::uint8_t> block, std::size_t to, std::size_t from,
                                  std::size_t size) noexcept {
    std::uint8_t* const first = ::foundation::core::foreign_first(block);
    __builtin_memmove(first + to, first + from, size);
}

[[gnu::noipa]] void copy_between(View<std::uint8_t> to, View<std::uint8_t> from, std::size_t size) noexcept {
    __builtin_memcpy(::foundation::core::foreign_first(to), ::foundation::core::foreign_first(from), size);
}

[[gnu::noipa]] void fill_block(View<std::uint8_t> to, std::size_t size) noexcept {
    __builtin_memset(::foundation::core::foreign_first(to), 0x5A, size);
}

[[gnu::noipa, nodiscard]] int compare_blocks(View<std::uint8_t> left, View<std::uint8_t> right,
                                             std::size_t size) noexcept {
    return __builtin_memcmp(::foundation::core::foreign_first(left), ::foundation::core::foreign_first(right), size);
}

// The typed copies of two runs apart, one for each class of stores and one of
// a batch (foundation/core/MemoryRuns.h).
template <::foundation::os::StoreClass Store>
[[gnu::noipa]] void copy_apart_in_block(View<std::uint8_t> block, std::size_t to, std::size_t from,
                                        std::size_t size) noexcept {
    std::uint8_t* const first = ::foundation::core::foreign_first(block);
    ::foundation::os::copy_run<::foundation::os::RunRelation::apart, Store>(first + to, first + from, size);
}

[[gnu::noipa]] void copy_batch_in_block(View<std::uint8_t> block, std::size_t to, std::size_t from,
                                        std::size_t size) noexcept {
    std::uint8_t* const first = ::foundation::core::foreign_first(block);
    ::foundation::os::StreamBatch batch{};
    batch.copy(first + to, first + from, size);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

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
    move_in_block(moved.view(), 16, 0, 32);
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
    auto const by_fact = [](View<std::uint8_t> block, std::size_t to, std::size_t from, std::size_t size) noexcept {
        copy_apart_in_block<StoreClass::by_start_fact>(block, to, from, size);
    };
    auto const through = [](View<std::uint8_t> block, std::size_t to, std::size_t from, std::size_t size) noexcept {
        copy_apart_in_block<StoreClass::through_caches>(block, to, from, size);
    };
    auto const past = [](View<std::uint8_t> block, std::size_t to, std::size_t from, std::size_t size) noexcept {
        copy_apart_in_block<StoreClass::past_caches>(block, to, from, size);
    };
    auto const in_batch = [](View<std::uint8_t> block, std::size_t to, std::size_t from, std::size_t size) noexcept {
        copy_batch_in_block(block, to, from, size);
    };
    auto const check = [&test](auto const& copy) {
        Block touching = mint_ramp<kBlockBytes>(test, 0);
        copy(touching.view(), 32, 0, 32);
        CRUCIBLE_TEST_ASSERT(test, holds_ramp(touching.view(), 0, 32, 0) && holds_ramp(touching.view(), 32, 32, 0));
        if constexpr (::foundation::has_test_oracles) {
            Block block = mint_ramp<kBlockBytes>(test, 0);
            ::fixy::check::expect_dies(
                test, [&block, &copy]() noexcept { copy(block.view(), 16, 0, 32); },
                "a copy of two ranges apart got two ranges of 32 bytes that overlap");
        }
    };
    check(by_fact);
    check(through);
    check(past);
    check(in_batch);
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
    test_a_range_past_a_block(test);
    ::foundation::core::report(::foundation::core::Sink::Out, "test_os_memory_checks: ALL PASSED\n");
    return 0;
}
