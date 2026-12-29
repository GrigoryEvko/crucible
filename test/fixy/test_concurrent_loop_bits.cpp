// The bits of the parallel forms of fixy/concurrent/ParallelTree.h and
// fixy/concurrent/ParallelPointwise.h on a host of 224 seats, for a stated
// count of 1, 2, 3, 7, 8, 64 and 224 ranges.  Each sum, scan and pointwise
// walk has the bits of its form of one thread for each count.  A reduce whose
// combine spins a count of turns that its operands give runs 100 times on
// 2, 3, 7 and 8 ranges, each time over a run that a Philox stream of a fixed
// seed draws.  The spins move which member of the call takes which grain
// from the back of a range, and each run has the bits of the reduce of one
// thread: each grain writes the slot of its own index, and the caller
// combines the slots in grain order.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Reductions.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelPointwise.h>
#include <fixy/concurrent/ParallelTree.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <foundation/effects/Effect.h>

#include "../foundation/philox_stream.h"
#include "parallel_pointwise_rig.h"
#include "parallel_tree_test.h"

#include <cstddef>
#include <cstdint>

namespace {

namespace tree = ::crucible::test::parallel_tree;
namespace pointwise = ::test_parallel_pointwise;

using ::foundation::core::HeapArray;
using ::foundation::core::View;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

constexpr std::size_t kSeats = 224;
using WideHost = ::fixy::concurrent::PoolHost<kSeats, 1>;

constexpr std::size_t kGrain = ::fixy::concurrent::parallel_tree_grain;

// The counts of the ranges of each check.
constexpr ::fixy::FixedArray<std::uint32_t, 7> kRanges{1, 2, 3, 7, 8, 64, 224};

[[nodiscard]] ::fixy::Box<WideHost> mint_wide_host() noexcept {
    return ::fixy::concurrent::mint_pool_host<kSeats, 1>(
               pool_host_rig::HostCtx{tree::eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
               ::fixy::concurrent::WorkerPlan<kSeats>::flat(::fixy::concurrent::WorkerCount{kSeats}))
        .expect("the test starts each seat of its host");
}

// A sum and an inclusive scan of 256 grains and a short last grain, so 224
// ranges each hold one grain at least, have the bits of the forms of one
// thread for each count of ranges.
void test_sums_and_scans_for_each_count(WideHost const& host) {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    HeapArray<float> const drawn = tree::draw_floats(256 * kGrain + 7, 0x7B1A0001u);
    View<float const> const run{drawn.view()};
    float const single = ::fixy::sum_by_tree(run);
    HeapArray<float> single_scan = ::foundation::core::mint_heap_array(
        tree::test_alloc(),
        ::foundation::core::HeapCount<float>::expect_fits(run.size(), "the count of the test fits a layout"), 0.0f);
    single_scan = ::foundation::core::with_mut(std::move(single_scan), [run](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::scan_inclusive_sums(run, std::move(out)).is_ok());
    });
    for (std::uint32_t const ranges : kRanges) {
        auto const parts = tree::independent_ranges(host, ranges);
        float const parallel = ::fixy::concurrent::sum_by_tree_in_parallel(ctx, parts, tree::test_alloc(), run);
        CRUCIBLE_TEST_ASSERT(kTest, tree::same_bits(parallel, single));
        HeapArray<float> scanned = ::foundation::core::mint_heap_array(
            tree::test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(run.size(), "the count of the test fits a layout"), 0.0f);
        scanned = ::foundation::core::with_mut(std::move(scanned), [&ctx, &parts, run](auto out) noexcept {
            CRUCIBLE_TEST_ASSERT(
                kTest, ::fixy::concurrent::scan_sums_in_parallel(
                           ctx, parts, tree::test_alloc(), ::foundation::core::ScanKind::Inclusive, run, std::move(out))
                           .is_ok());
        });
        CRUCIBLE_TEST_ASSERT(kTest,
                             tree::same_runs(View<float const>{scanned.view()}, View<float const>{single_scan.view()}));
    }
    ::fixy::check::pass(kTest, "  a sum and a scan of {} grains give one set of bits for 1 to 224 ranges\n", 257);
}

// A pointwise add of two planes of 448 rows writes the bits of write_pointwise
// for each count of ranges.
void test_pointwise_for_each_count(WideHost const& host) {
    pointwise::BgCtx const ctx{tree::eff::testing::bg()};
    constexpr std::size_t kRows = 448;
    constexpr std::size_t kColumns = 64;
    constexpr std::size_t kPlane = kRows * kColumns;
    pointwise::Case<2, 2> const planes{
        pointwise::Plane{.sizes = {kRows, kColumns}, .strides = {kColumns, 1}, .offset = 0},
        {pointwise::Plane{.sizes = {kRows, kColumns}, .strides = {kColumns, 1}, .offset = kPlane},
         pointwise::Plane{.sizes = {kRows, kColumns}, .strides = {kColumns, 1}, .offset = 2 * kPlane}},
        3 * kPlane};
    for (std::uint32_t const ranges : kRanges) {
        CRUCIBLE_TEST_ASSERT(kTest, pointwise::parallel_agrees<float>(ctx, tree::independent_ranges(host, ranges),
                                                                      planes, pointwise::Add{}));
    }
    ::fixy::check::pass(kTest, "  a pointwise add of {} rows gives one set of bits for 1 to 224 ranges\n", kRows);
}

// A combine that spins a count of turns that its operands give, and mixes them
// with no association, so a combine in another tree gives other bits.
struct SpinningMix final {
    [[nodiscard]] std::uint64_t operator()(std::uint64_t const& left, std::uint64_t const& right) const noexcept {
        std::uint64_t const turns = (left ^ right) % 8;
        for (std::uint64_t turn = 0; turn < turns; ++turn)
            CRUCIBLE_SPIN_PAUSE;
        return left * 0x9E3779B97F4A7C15ULL + (right ^ (right >> 29));
    }
};

// One hundred reduces of drawn runs of nine grains and a short last grain on
// each of 2, 3, 7 and 8 ranges: each one gives the value of the reduce of one
// thread.
void test_reduces_under_drawn_spins(WideHost const& host) {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    ::crucible::test::PhiloxStream stream{0x7B1A0002u};
    std::uint32_t mismatches = 0;
    for (std::uint32_t round = 0; round < 100; ++round) {
        HeapArray<std::uint64_t> const drawn = ::foundation::core::mint_heap_array_with<std::uint64_t>(
            tree::test_alloc(), ::foundation::core::HeapCount<std::uint64_t>::constant<9 * kGrain + 7>(),
            [&stream](std::size_t) noexcept { return stream.next_wide(); });
        View<std::uint64_t const> const run{drawn.view()};
        std::uint64_t const single =
            ::foundation::core::reduce_by_tree(run, SpinningMix{}).expect("the run has elements");
        for (std::uint32_t const ranges : ::fixy::FixedArray<std::uint32_t, 4>{2, 3, 7, 8}) {
            std::uint64_t const parallel =
                ::fixy::concurrent::reduce_by_tree_in_parallel(ctx, tree::independent_ranges(host, ranges),
                                                               tree::test_alloc(), run, SpinningMix{})
                    .expect("the combine waits for no sibling")
                    .expect("the run has elements");
            if (parallel != single) ++mismatches;
        }
    }
    CRUCIBLE_TEST_ASSERT(kTest, mismatches == 0);
    ::fixy::check::pass(kTest, "  100 drawn reduces under drawn spins give the value of one thread on 2 to 8 ranges\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_concurrent_loop_bits:\n");
    ::fixy::Box<WideHost> const host = mint_wide_host();
    test_sums_and_scans_for_each_count(*host);
    test_pointwise_for_each_count(*host);
    test_reduces_under_drawn_spins(*host);
    ::fixy::check::pass(kTest, "test_concurrent_loop_bits: ALL PASSED\n");
    return 0;
}
