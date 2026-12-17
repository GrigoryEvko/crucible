// The cells with one shard for each thread of foundation/Sharded.h.
//
//   - 1, 8 and 64 threads add known amounts to a ShardedTally, and the read
//     after their join is the serial sum, the same for each count of
//     threads.
//   - The maximum, the minimum and the bitwise or of the values of many
//     threads are their serial maximum, minimum and or.  A cell with no
//     value reads the identity of its monoid.
//   - A slot that a new thread takes after the end of a thread keeps the
//     value of the ended thread in the cell.
//   - The end of a cell zeroes its shards, so a cell at the same offset reads
//     zero.

#include <foundation/Sharded.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/SlotCell.h>
#include <foundation/ThreadSlot.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

// The right to read the cells while the test reads them after a join.
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// The bound of the index of a count of the threads of one call.
inline constexpr std::size_t kMostThreads = 64 + 1;

// Runs body with the index of each of count threads beside the calling
// thread, and joins them.  Each thread takes a stack of 256 KiB.
template <class Body>
void on_threads(std::uint32_t count, Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions options{};
    options.stack_bytes = std::size_t{256} * 1024;
    ::fixy::thread::run_beside_each(
        bg, options,
        core::Index<kMostThreads>::check(count).expect("the count of the threads is below the bound of the test"),
        std::move(body), [] noexcept {})
        .expect("the host starts the threads of the test");
}

// Runs body on one thread, which the call joins, and gives its result.
template <class Body>
auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto [result] = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                        .expect("the host starts the thread of the test");
    return result;
}

// The adds of each thread of a round.
inline constexpr std::uint64_t kAddsPerThread = 1000;

// The sum after a round of threads in which thread k adds k + 1, kAddsPerThread
// times.
[[nodiscard]] constexpr std::uint64_t serial_sum(std::uint32_t threads) noexcept {
    return kAddsPerThread * (std::uint64_t{threads} * (threads + 1) / 2);
}

void a_tally_reads_the_serial_sum(TestRunnerCtx const& test, std::uint32_t threads) {
    ::foundation::ShardedTally tally{};
    on_threads(threads, [&tally](::fixy::thread::BesideIndex index) noexcept {
        for (std::uint64_t add = 0; add < kAddsPerThread; ++add) {
            tally.add(std::uint64_t{index.raw()} + 1);
        }
    });
    CRUCIBLE_TEST_ASSERT(test, tally.read(kNondet) == serial_sum(threads));
    pass(test, "  a_tally_reads_the_serial_sum: PASSED for {} threads\n", threads);
}

void each_monoid_reads_its_serial_value(TestRunnerCtx const& test) {
    ::foundation::ShardedMonotonic highest{};
    ::foundation::ShardedCell<::foundation::ShardMin, std::uint32_t> lowest{};
    ::foundation::ShardedCell<::foundation::ShardBitOr, std::uint64_t> bits{};
    CRUCIBLE_TEST_ASSERT(test, highest.read(kNondet) == 0);
    CRUCIBLE_TEST_ASSERT(test, lowest.read(kNondet) == ~std::uint32_t{0});
    CRUCIBLE_TEST_ASSERT(test, bits.read(kNondet) == 0);
    on_threads(8, [&highest, &lowest, &bits](::fixy::thread::BesideIndex index) noexcept {
        std::uint32_t const value = index.raw() * 7 + 3;
        highest.add(value);
        lowest.add(value);
        bits.add(std::uint64_t{1} << index.raw());
    });
    CRUCIBLE_TEST_ASSERT(test, highest.read(kNondet) == 7 * 7 + 3);
    CRUCIBLE_TEST_ASSERT(test, lowest.read(kNondet) == 3);
    CRUCIBLE_TEST_ASSERT(test, bits.read(kNondet) == 0xFF);
    pass(test, "  each_monoid_reads_its_serial_value: PASSED\n");
}

void a_reused_slot_keeps_the_value_of_its_last_owner(TestRunnerCtx const& test) {
    ::foundation::ShardedTally tally{};
    std::uint32_t const first = on_other_thread([&tally] noexcept {
        tally.add(5);
        return ::foundation::current_thread_slot().raw();
    });
    std::uint32_t const second = on_other_thread([&tally] noexcept {
        tally.add(7);
        return ::foundation::current_thread_slot().raw();
    });
    CRUCIBLE_TEST_ASSERT(test, first == second);
    CRUCIBLE_TEST_ASSERT(test, tally.read(kNondet) == 12);
    pass(test, "  a_reused_slot_keeps_the_value_of_its_last_owner: PASSED\n");
}

void the_end_of_a_cell_zeroes_its_shards(TestRunnerCtx const& test) {
    {
        ::foundation::ShardedTally tally{};
        tally.add(11);
        on_other_thread([&tally] noexcept {
            tally.add(13);
            return 0;
        });
        CRUCIBLE_TEST_ASSERT(test, tally.read(kNondet) == 24);
    }
    // The next cell takes the lowest free run, the run of the ended cell.
    ::foundation::ShardedTally const again{};
    CRUCIBLE_TEST_ASSERT(test, again.read(kNondet) == 0);
    pass(test, "  the_end_of_a_cell_zeroes_its_shards: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_tally_reads_the_serial_sum(test, 1);
    a_tally_reads_the_serial_sum(test, 8);
    a_tally_reads_the_serial_sum(test, 64);
    each_monoid_reads_its_serial_value(test);
    a_reused_slot_keeps_the_value_of_its_last_owner(test);
    the_end_of_a_cell_zeroes_its_shards(test);
    pass(test, "test_sharded_cell: PASSED\n");
    return 0;
}
