// Tests of the floating-point mode of the parallel forms (the mode of
// fixy/concurrent/ParallelTree.h and fixy/concurrent/ParallelPointwise.h).
//
// A sum, a reduce, a scan, a sum of segments and a pointwise walk have the bits
// of the form of one thread in the mode of the base, for each mode of the
// caller, and the caller has its mode back after each call.  Each check runs on
// two hosts: the seats of one started in the mode of the base, and the seats of
// the other one started under a flush of subnormal values.  The runs hold
// numbers whose sum changes with the direction of the rounding, and subnormal
// numbers whose sum changes with a flush.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Reductions.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelPointwise.h>
#include <fixy/concurrent/ParallelTree.h>
#include <fixy/concurrent/PoolHost.h>
#include <foundation/core/FpMode.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Scan.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FpControl.h>

#include "parallel_pointwise_rig.h"
#include "parallel_tree_test.h"
#include "pool_host_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace eff = ::foundation::effects;
namespace tree = ::crucible::test::parallel_tree;
namespace pointwise = ::test_parallel_pointwise;

using Host = ::pool_host_rig::Host;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr std::size_t kGrain = cc::parallel_tree_grain;
constexpr core::FpMode kUpward{.rounding = core::RoundingMode::RP};

[[nodiscard]] core::FpMode read_mode() noexcept { return os::FpControlWord::read().mode(); }

// The runs of the forms, with the results of one thread in the mode of the
// base.
struct FormRuns {
    // Drawn numbers: another direction of the rounding gives another sum.
    core::HeapArray<float> const drawn;
    // Subnormal numbers: a flush gives another sum.
    core::HeapArray<float> const tiny;
    core::HeapArray<float> const scan_of_tiny;
    float const sum_of_drawn;
    float const sum_of_tiny;
};

[[nodiscard]] core::HeapArray<float> make_zeros(std::size_t count) noexcept {
    return core::mint_heap_array(
        tree::test_alloc(), core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"), 0.0F);
}

[[nodiscard]] FormRuns make_runs() noexcept {
    constexpr std::size_t kCount = 9 * kGrain + 7;
    core::HeapArray<float> drawn = tree::draw_floats(kCount, 0x7B1A0003u);
    core::HeapArray<float> tiny = core::mint_heap_array_with<float>(
        tree::test_alloc(), core::HeapCount<float>::expect_fits(kCount, "the count of the test fits a layout"),
        [](std::size_t) noexcept { return 0x1.86Ap-133F; });
    core::View<float const> const run{tiny.view()};
    core::HeapArray<float> scan = make_zeros(kCount);
    scan = core::with_mut(std::move(scan), [run](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, core::scan_inclusive_sums(run, std::move(out)).is_ok());
    });
    float const sum_of_drawn = ::fixy::sum_by_tree(core::View<float const>{drawn.view()});
    float const sum_of_tiny = ::fixy::sum_by_tree(run);
    return FormRuns{std::move(drawn), std::move(tiny), std::move(scan), sum_of_drawn, sum_of_tiny};
}

// The runs show the two other modes: the sums of one thread differ there.
void test_the_runs_show_a_mode(FormRuns const& runs) {
    float const upward =
        os::run_in_fp_mode<kUpward>([](core::View<float const> run) noexcept { return ::fixy::sum_by_tree(run); },
                                    core::View<float const>{runs.drawn.view()});
    float const flushed = os::run_in_fp_mode<core::kFpModeFlushToZero>(
        [](core::View<float const> run) noexcept { return ::fixy::sum_by_tree(run); },
        core::View<float const>{runs.tiny.view()});
    CRUCIBLE_TEST_ASSERT(kTest, !tree::same_bits(upward, runs.sum_of_drawn));
    CRUCIBLE_TEST_ASSERT(kTest, !tree::same_bits(flushed, runs.sum_of_tiny));
}

// A combine that owns a number of the type of the elements.  With the factor 1
// it is an add.
struct AddWithFactor final {
    float factor = 0.0F;
    [[nodiscard]] float operator()(float left, float right) const noexcept { return left + right * factor; }
};

// True when the sum, the reduce, the scan and the sum of two segments on the
// parts have the bits of one thread in the mode of the base.
template <class Parts>
[[nodiscard]] bool each_tree_form_agrees(Parts const& parts, FormRuns const& runs) noexcept {
    tree::BgCtx const ctx{eff::testing::bg()};
    core::View<float const> const drawn{runs.drawn.view()};
    core::View<float const> const tiny{runs.tiny.view()};
    bool is_equal =
        tree::same_bits(cc::sum_by_tree_in_parallel(ctx, parts, tree::test_alloc(), drawn), runs.sum_of_drawn)
        && tree::same_bits(cc::sum_by_tree_in_parallel(ctx, parts, tree::test_alloc(), tiny), runs.sum_of_tiny);
    float const reduced =
        cc::reduce_by_tree_in_parallel(ctx, parts, tree::test_alloc(), tiny, AddWithFactor{.factor = 1.0F})
            .expect("the combine waits for no sibling")
            .expect("the run has elements");
    is_equal = is_equal && tree::same_bits(reduced, runs.sum_of_tiny);
    core::HeapArray<float> scanned = make_zeros(tiny.size());
    scanned = core::with_mut(std::move(scanned), [&ctx, &parts, tiny](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, cc::scan_sums_in_parallel(ctx, parts, tree::test_alloc(), core::ScanKind::Inclusive,
                                                              tiny, std::move(out))
                                        .is_ok());
    });
    is_equal =
        is_equal
        && tree::same_runs(core::View<float const>{scanned.view()}, core::View<float const>{runs.scan_of_tiny.view()});
    core::FixedArray<std::size_t, 3> const offsets{0, tiny.size(), tiny.size()};
    core::HeapArray<float> sums = make_zeros(2);
    sums = core::with_mut(std::move(sums), [&ctx, &parts, &offsets, tiny](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, cc::sum_segments_by_tree_in_parallel(
                                        ctx, parts, tiny, core::View<std::size_t const>{offsets.view()}, std::move(out))
                                        .is_ok());
    });
    return is_equal && tree::same_bits(*sums.get(0).expect("two sums"), runs.sum_of_tiny);
}

struct Product final {
    [[nodiscard]] float operator()(float left, float right) const noexcept { return left * right; }
};

// The products of two planes whose products are subnormal, on the parts.
template <pointwise::Form Way, class Parts>
[[nodiscard]] auto write_products(Parts const& parts) noexcept {
    constexpr std::size_t kRows = 64;
    constexpr std::size_t kColumns = 48;
    constexpr std::size_t kPlane = kRows * kColumns;
    pointwise::Case<2, 2> const planes{
        pointwise::Plane{.sizes = {kRows, kColumns}, .strides = {kColumns, 1}, .offset = 0},
        {pointwise::Plane{.sizes = {kRows, kColumns}, .strides = {kColumns, 1}, .offset = kPlane},
         pointwise::Plane{.sizes = {kRows, kColumns}, .strides = {kColumns, 1}, .offset = 2 * kPlane}},
        3 * kPlane};
    pointwise::BgCtx const ctx{eff::testing::bg()};
    return pointwise::write_case<Way>(
        ctx, parts, planes, Product{},
        core::mint_heap_array_with<float>(tree::test_alloc(), core::HeapCount<float>::constant<3 * kPlane>(),
                                          [](std::size_t) noexcept { return 0x1.8p-70F; }),
        std::make_index_sequence<2>{});
}

// The turns of the counts of ranges.  A form or a seat in a wrong mode shows in the
// first turn, and the later ones meet seats that ran a call before.
constexpr std::uint32_t kTurns = 4;

// The forms for the calling thread, on 1, 2, 3, 7 and 8 ranges of the host in
// each turn, and a sum on threads that start in the call.  The mode of the
// thread is own after each round.
void run_forms(Host const& host, FormRuns const& runs, pointwise::Written<float> const& products,
               core::FpMode own) noexcept {
    constexpr ::fixy::FixedArray<std::uint32_t, 5> kRanges{1, 2, 3, 7, 8};
    for (std::uint32_t turn = 0; turn < kTurns; ++turn) {
        for (std::uint32_t const ranges : kRanges) {
            auto const parts = tree::independent_ranges(host, ranges);
            CRUCIBLE_TEST_ASSERT(kTest, each_tree_form_agrees(parts, runs));
            auto const written = write_products<pointwise::Form::Parallel>(parts);
            CRUCIBLE_TEST_ASSERT(kTest, written.is_written
                                            && tree::same_runs(core::View<float const>{written.run.view()},
                                                               core::View<float const>{products.run.view()}));
            CRUCIBLE_TEST_ASSERT(kTest, read_mode() == own);
        }
    }
    tree::BgCtx const ctx{eff::testing::bg()};
    float const on_started_threads = cc::sum_by_tree_in_parallel(ctx, tree::waiting_ranges(3), tree::test_alloc(),
                                                                 core::View<float const>{runs.tiny.view()});
    CRUCIBLE_TEST_ASSERT(kTest, tree::same_bits(on_started_threads, runs.sum_of_tiny) && read_mode() == own);
}

// The forms for a caller in Mode, against the products of one thread in the
// mode of the base.
template <core::FpMode Mode>
void test_forms_of_a_caller(Host const& host, FormRuns const& runs) {
    auto const products = write_products<pointwise::Form::OneThread>(tree::waiting_ranges(1));
    os::run_in_fp_mode<Mode>(run_forms, host, runs, products, Mode);
}

// Each check on one host, for a caller of each mode.
void test_a_host(Host const& host, FormRuns const& runs, ::fixy::TextView start) {
    test_forms_of_a_caller<core::kFpModeIeee>(host, runs);
    test_forms_of_a_caller<core::kFpModeFlushToZero>(host, runs);
    test_forms_of_a_caller<kUpward>(host, runs);
    ::fixy::check::pass(kTest, "  seats that started {}: each form has its bits for each caller\n", start);
}

}  // namespace

int main() {
    ::fixy::check::pass(kTest, "test_parallel_fp_mode:\n");
    FormRuns const runs = make_runs();
    test_the_runs_show_a_mode(runs);
    {
        ::fixy::Box<Host> const host = ::pool_host_rig::mint_host();
        test_a_host(*host, runs, "in the mode of the base");
    }
    ::fixy::Box<Host> const flushed =
        os::run_in_fp_mode<core::kFpModeFlushToZero>([]() noexcept { return ::pool_host_rig::mint_host(); });
    test_a_host(*flushed, runs, "under a flush");
    ::fixy::check::pass(kTest, "test_parallel_fp_mode: ALL PASSED\n");
    return 0;
}
