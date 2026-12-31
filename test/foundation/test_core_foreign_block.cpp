// The owner of a block whose foreign holder keeps only its address (foundation/core/ForeignBlock.h).
//
//   - A block of each count of bytes starts at a whole count of 64 bytes, and its first and its last word hold what the
//     test wrote.
//   - A move leaves its source empty, and an assignment gives the block of its target back.
//   - A block goes to foreign code and comes back by its address, on another thread too.  The address 0 gives no block.
//   - A host that refuses the storage gives no block.
// In the default build, LeakSanitizer finds each block that no owner gave back, and AddressSanitizer each second give.

#include <foundation/core/ForeignBlock.h>

#include <foundation/alloc/OwnerMap.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Array.h>
#include <foundation/core/Quantity.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>

#include "limited_child.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::heap::RawHeap;

constexpr std::size_t kMiB = std::size_t{1} << 20;

[[nodiscard]] std::uint64_t raw(core::ForeignAddress address) noexcept { return static_cast<std::uint64_t>(address); }
[[nodiscard]] ::foundation::alloc::AddressWord word_at(core::ForeignAddress address, std::size_t offset) noexcept {
    return ::foundation::alloc::AddressWord{raw(address) + offset};
}

[[nodiscard]] core::ForeignBlock take(TestRunnerCtx const& test, std::size_t bytes) noexcept {
    return core::try_mint_foreign_block(test.cap().alloc,
                                        core::ForeignBlockBytes::check(bytes).expect("a layout holds the bytes"))
        .expect("the host has the memory of the test");
}

void each_count_of_bytes_has_a_block(TestRunnerCtx const& test) {
    for (std::size_t const bytes : core::FixedArray<std::size_t, 7>{1, 64, 100, 4096, 2 * kMiB, 3 * kMiB, 33 * kMiB}) {
        core::ForeignBlock const block = take(test, bytes);
        CRUCIBLE_TEST_ASSERT(test, !block.is_empty() && raw(block.address()) % 64 == 0);
        // A block of one byte has the storage of 64 bytes.
        std::size_t const last = (bytes + 63) / 64 * 64 - sizeof(std::uint64_t);
        RawHeap::write_first_word(test.cap(), word_at(block.address(), 0), bytes);
        RawHeap::write_first_word(test.cap(), word_at(block.address(), last), ~bytes);
        CRUCIBLE_TEST_ASSERT(test, RawHeap::read_first_word(test.cap(), word_at(block.address(), 0)) == bytes);
        CRUCIBLE_TEST_ASSERT(test, RawHeap::read_first_word(test.cap(), word_at(block.address(), last)) == ~bytes);
    }
    pass(test, "  each_count_of_bytes_has_a_block: PASSED\n");
}

void move_leaves_its_source_empty(TestRunnerCtx const& test) {
    core::ForeignBlock first = take(test, 1000);
    core::ForeignAddress const address = first.address();
    core::ForeignBlock second{std::move(first)};
    CRUCIBLE_TEST_ASSERT(test, second.address() == address);
    first = take(test, 2000);
    core::ForeignAddress const other = first.address();
    CRUCIBLE_TEST_ASSERT(test, other != address);
    second = std::move(first);
    CRUCIBLE_TEST_ASSERT(test, second.address() == other);
    pass(test, "  move_leaves_its_source_empty: PASSED\n");
}

void block_comes_back_by_its_address(TestRunnerCtx const& test) {
    for (std::size_t const bytes : core::FixedArray<std::size_t, 3>{100, 100 * 1024, 5 * kMiB}) {
        core::ForeignAddress const here = take(test, bytes).release_to_address();
        CRUCIBLE_TEST_ASSERT(test, core::claim_foreign_block(here).expect("the heap has the block").address() == here);
        core::ForeignAddress const there = take(test, bytes).release_to_address();
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [there]() noexcept {
            static_cast<void>(core::claim_foreign_block(there));
        }).expect("the host starts the thread of the case");
    }
    CRUCIBLE_TEST_ASSERT(test, core::claim_foreign_block(core::ForeignAddress{0}).is_none());
    pass(test, "  block_comes_back_by_its_address: PASSED\n");
}

void refused_storage_gives_no_block(TestRunnerCtx const& test) {
    ::crucible::test::require_clean_exit(
        test, ::crucible::test::run_under_limit(test, core::ByteCount{64 * kMiB}, [&test]() noexcept {
            core::ForeignBlockBytes const large = core::ForeignBlockBytes::constant<(std::size_t{4} << 30)>();
            CRUCIBLE_TEST_ASSERT(test, core::try_mint_foreign_block(test.cap().alloc, large).is_none());
            CRUCIBLE_TEST_ASSERT(test, !take(test, 100).is_empty());
        }));
    pass(test, "  refused_storage_gives_no_block: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    each_count_of_bytes_has_a_block(test);
    move_leaves_its_source_empty(test);
    block_comes_back_by_its_address(test);
    refused_storage_gives_no_block(test);
    pass(test, "test_core_foreign_block: PASSED\n");
    return 0;
}
