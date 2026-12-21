// The grain loop of fixy/concurrent/Spawn.h (for_each_grain_range, design note
// 7): each GrainError comes before a range starts and writes nothing, a Run
// plan lends each range the part of a cut output beside its range, and a
// RunAndCarries plan permits the run of its output and refuses a shift of it.
// The parallel tree forms give an error for a region of another count of
// slots.  The forms give the bits of one thread on each thread count in
// test_concurrent_parallel_tree.cpp and its neighbors.

#include <fixy/Core.h>
#include <fixy/concurrent/ParallelTree.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Scan.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "parallel_tree_test.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;
namespace spawn = ::fixy::spawn;
namespace tree = ::crucible::test::parallel_tree;

using core::HeapArray;
using core::View;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// A grain of 8 units, so the plan of 37 units holds 5 grains, and grain 4
// holds 5 units.
constexpr std::size_t kGrain = 8;
constexpr std::size_t kUnits = 37;
constexpr std::size_t kGrains = 5;

// The value that no write of a loop gives.
constexpr float kUnwritten = -1.0f;

// The tag of a region of slots of a parallel form.
struct Slots {
    using permission_row = tree::eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// The answer of a loop that a test expects: the loop ran, or one error.
enum class LoopAnswer : std::uint8_t {
    Ran = 0,
    RunCountMismatch = 1,
    OutputCountMismatch = 2,
    PartialOverlap = 3,
    RangePastGrains = 4,
};

// The answer of one error of a loop.
[[nodiscard]] constexpr LoopAnswer answer_of(core::GrainError error) noexcept {
    switch (error) {
        case core::GrainError::RunCountMismatch:
            return LoopAnswer::RunCountMismatch;
        case core::GrainError::OutputCountMismatch:
            return LoopAnswer::OutputCountMismatch;
        case core::GrainError::PartialOverlap:
            return LoopAnswer::PartialOverlap;
        case core::GrainError::RangePastGrains:
            return LoopAnswer::RangePastGrains;
        default:
            return LoopAnswer::Ran;
    }
}

// True when the result of a loop is the answer expected.
[[nodiscard]] bool gives(core::Result<core::Unit, core::GrainError> const& result, LoopAnswer expected) noexcept {
    if (expected == LoopAnswer::Ran) return result.is_ok();
    return result.is_err_and(
        [expected](core::GrainError const& error) noexcept { return answer_of(error) == expected; });
}

// True when each value of the run is kUnwritten.
[[nodiscard]] bool is_unwritten(View<float const> run) noexcept {
    for (float const value : run) {
        if (!tree::same_bits(value, kUnwritten)) return false;
    }
    return true;
}

// True when slot g holds the tree sum of grain g of the run, and the output
// holds two times each element of the run.
[[nodiscard]] bool holds_the_sums_and_the_doubles(View<float const> run, View<float const> slots,
                                                  View<float const> doubled) noexcept {
    for (std::size_t grain = 0; grain < kGrains; ++grain) {
        std::size_t const begin = grain * kGrain;
        std::size_t const size = kUnits - begin < kGrain ? kUnits - begin : kGrain;
        float const sum = core::sum_by_tree(run.window(begin, size).expect("the grain fits the run"));
        if (!tree::same_bits(*slots.get(grain).expect("the slot fits the slots"), sum)) return false;
    }
    for (std::size_t unit = 0; unit < kUnits; ++unit) {
        float const twice = 2.0f * *run.get(unit).expect("the unit fits the run");
        if (!tree::same_bits(*doubled.get(unit).expect("the unit fits the output"), twice)) return false;
    }
    return true;
}

// Runs a Run plan of kUnits units, in `ranges` ranges, with a run of run_units
// floats, slots of slot_count floats and one cut output of out_count floats,
// each at kUnwritten.  The body of each range writes two times each element
// of its grains into its part of the output, and the tree sum of each grain
// into its slot.  True when the loop gives the answer expected, an error
// writes nothing, and a loop that ran writes each sum and each double.
[[nodiscard]] bool run_plan_gives(std::uint32_t ranges, std::size_t run_units, std::size_t slot_count,
                                  std::size_t out_count, LoopAnswer expected) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    HeapArray<float> const elements = tree::draw_floats(run_units, 0x6A410001u);
    View<float const> const run{elements.view()};
    HeapArray<float> slots = core::mint_heap_array(
        tree::test_alloc(), core::HeapCount<float>::expect_fits(slot_count, "the count of the test fits a layout"),
        kUnwritten);
    HeapArray<float> doubled = core::mint_heap_array(
        tree::test_alloc(), core::HeapCount<float>::expect_fits(out_count, "the count of the test fits a layout"),
        kUnwritten);
    bool is_expected = false;
    slots =
        core::with_mut(std::move(slots), [&ctx, ranges, run, expected, &doubled, &is_expected](auto slot_run) noexcept {
            doubled = core::with_mut(
                std::move(doubled), [&ctx, ranges, run, expected, &slot_run, &is_expected](auto out) noexcept {
                    auto const result = spawn::for_each_grain_range<core::GrainInputs::Run>(
                        ctx, tree::waiting_ranges(ranges), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
                        core::GrainPlan<kGrain>{core::ElementCount{kUnits}}, run, std::move(slot_run),
                        spawn::cuts(std::move(out)), [](auto range, auto part) noexcept {
                            View<float const> const all = range.run();
                            std::size_t unit = range.first().raw() * kGrain;
                            for (float& value : part) {
                                value = 2.0f * *all.get(unit).expect("the part lies in the grains of the run");
                                ++unit;
                            }
                            core::sum_grains_by_tree(std::move(range));
                        });
                    is_expected = gives(result, expected);
                });
        });
    View<float const> const slot_view{slots.view()};
    View<float const> const doubled_view{doubled.view()};
    if (expected != LoopAnswer::Ran) return is_expected && is_unwritten(slot_view) && is_unwritten(doubled_view);
    return is_expected && holds_the_sums_and_the_doubles(run, slot_view, doubled_view);
}

// A Run plan gives RunCountMismatch for a run of another count than the plan,
// and OutputCountMismatch for slots or a cut output of another count, with no
// write.  A correct call writes each slot and each part of the output, on 1,
// 2, 4 and 16 ranges, so a range of no grain and a range of one grain run too.
void test_run_plan_gives_each_error() {
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(1, kUnits, kGrains, kUnits, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(2, kUnits, kGrains, kUnits, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(4, kUnits, kGrains, kUnits, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(16, kUnits, kGrains, kUnits, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(2, kUnits - 1, kGrains, kUnits, LoopAnswer::RunCountMismatch));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(2, kUnits + 1, kGrains, kUnits, LoopAnswer::RunCountMismatch));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(2, kUnits, kGrains - 1, kUnits, LoopAnswer::OutputCountMismatch));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(2, kUnits, kGrains + 1, kUnits, LoopAnswer::OutputCountMismatch));
    CRUCIBLE_TEST_ASSERT(kTest, run_plan_gives(2, kUnits, kGrains, kUnits - 1, LoopAnswer::OutputCountMismatch));
    ::fixy::check::pass(kTest, "test_concurrent_grain_loop: a Run plan gives each of its errors\n");
}

// Runs a RunAndCarries plan of kUnits units in two ranges over a buffer of
// kUnits + 1 floats: the run is the floats [0, kUnits), and the output is the
// floats [shift, shift + kUnits) of the same buffer.  The carries are zeros.
// True when the loop gives the answer expected, and an error writes nothing.
[[nodiscard]] bool scan_plan_gives(std::size_t shift, LoopAnswer expected) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    HeapArray<float> buffer = tree::draw_floats(kUnits + 1, 0x6A410002u);
    HeapArray<float> const drawn = tree::draw_floats(kUnits + 1, 0x6A410002u);
    HeapArray<float> carries =
        core::mint_heap_array(tree::test_alloc(), core::HeapCount<float>::constant<kGrains>(), 0.0f);
    bool is_expected = false;
    carries = core::with_mut(std::move(carries), [&ctx, shift, expected, &buffer, &is_expected](auto carried) noexcept {
        buffer =
            core::with_mut(std::move(buffer), [&ctx, shift, expected, &carried, &is_expected](auto whole) noexcept {
                View<float const> const run = View<float const>{whole.view()}.window(0, kUnits).expect("the run fits");
                auto [head, rest] = core::split_at(std::move(whole), shift).expect("the shift fits the buffer");
                static_cast<void>(head);
                auto [out, tail] = core::split_at(std::move(rest), kUnits).expect("the output fits the buffer");
                static_cast<void>(tail);
                auto const result = spawn::for_each_grain_range<core::GrainInputs::RunAndCarries>(
                    ctx, tree::waiting_ranges(2), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
                    core::GrainPlan<kGrain>{core::ElementCount{kUnits}}, run, std::move(carried),
                    spawn::cuts(std::move(out)),
                    [](auto range) noexcept { core::scan_inclusive_sum_grains(std::move(range)); });
                is_expected = gives(result, expected);
            });
    });
    if (expected == LoopAnswer::Ran) return is_expected;
    return is_expected && tree::same_runs(View<float const>{buffer.view()}, View<float const>{drawn.view()});
}

// A RunAndCarries plan permits an output that is the run, and refuses an
// output at a shift of the run with PartialOverlap and no write: the scan of a
// grain would read inputs that another range wrote.
void test_scan_plan_refuses_a_shift_of_its_run() {
    CRUCIBLE_TEST_ASSERT(kTest, scan_plan_gives(0, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, scan_plan_gives(1, LoopAnswer::PartialOverlap));
    ::fixy::check::pass(kTest, "test_concurrent_grain_loop: a RunAndCarries plan refuses a shift of its run\n");
}

// The parallel forms with a region of slots give an error for a region of
// another count, before a range starts: OutputCountMismatch of a sum and of a
// reduce, and LengthMismatch of a scan, which writes no output.
void test_forms_refuse_slots_of_another_count() {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    constexpr std::size_t count = 3 * ::fixy::concurrent::parallel_tree_grain;
    HeapArray<float> const elements = tree::draw_floats(count, 0x6A410003u);
    View<float const> const run{elements.view()};
    bool is_sum_refused = false;
    bool is_reduce_refused = false;
    bool is_scan_refused = false;
    HeapArray<float> slots = core::mint_heap_array(tree::test_alloc(), core::HeapCount<float>::constant<2>(), 0.0f);
    slots = ::fixy::with_region<Slots>(std::move(slots), [&ctx, run, &is_sum_refused](auto partials) noexcept {
        auto parts =
            ::fixy::concurrent::sum_by_tree_in_parallel(ctx, tree::waiting_ranges(2), run, std::move(partials));
        is_sum_refused = parts.sum.is_err_and(
            [](core::GrainError const& error) noexcept { return error == core::GrainError::OutputCountMismatch; });
        return std::move(parts.partials);
    });
    slots = ::fixy::with_region<Slots>(std::move(slots), [&ctx, run, &is_reduce_refused](auto partials) noexcept {
        auto parts = ::fixy::concurrent::reduce_by_tree_in_parallel(
            ctx, tree::waiting_ranges(2), run, std::move(partials),
            [](float const& left, float const& right) noexcept -> float { return left + right; });
        is_reduce_refused = parts.value.is_err_and(
            [](core::GrainError const& error) noexcept { return error == core::GrainError::OutputCountMismatch; });
        return std::move(parts.partials);
    });
    HeapArray<float> scanned = core::mint_heap_array(
        tree::test_alloc(), core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        kUnwritten);
    scanned = core::with_mut(std::move(scanned), [&ctx, run, &slots, &is_scan_refused](auto out) noexcept {
        slots =
            ::fixy::with_region<Slots>(std::move(slots), [&ctx, run, &out, &is_scan_refused](auto carries) noexcept {
                auto parts = ::fixy::concurrent::scan_sums_in_parallel(
                    ctx, tree::waiting_ranges(2), core::ScanKind::Inclusive, run, std::move(out), std::move(carries));
                is_scan_refused = parts.result.is_err_and(
                    [](core::ScanError const& error) noexcept { return error == core::ScanError::LengthMismatch; });
                return std::move(parts.carries);
            });
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_sum_refused);
    CRUCIBLE_TEST_ASSERT(kTest, is_reduce_refused);
    CRUCIBLE_TEST_ASSERT(kTest, is_scan_refused);
    CRUCIBLE_TEST_ASSERT(kTest, is_unwritten(View<float const>{scanned.view()}));
    ::fixy::check::pass(kTest, "test_concurrent_grain_loop: a form refuses slots of another count\n");
}

// The rows and the columns of the matrix of a test of the loop of cuts.  Its
// buffers hold one more row, so a window can start one row later.
constexpr std::size_t kRows = 21;
constexpr std::size_t kColumns = 3;

// The place of the window of a test of the loop of cuts.
enum class WindowPlace : std::uint8_t {
    // The rows of a buffer that no output writes.
    Apart = 0,
    // The rows of the strided output itself.
    InPlace = 1,
    // The rows of the buffer of the strided output from its second row.
    Shifted = 2,
};

// Runs a loop of cuts of kRows units in `ranges` ranges.  The cut outputs are a
// strided view of the first kRows rows of a buffer and a run of mark_count
// marks, each at kUnwritten.  The window holds window_rows rows at its place.
// The body of each range writes two times each element of its window into
// its rows, and 1 into each of its marks.  True when the loop gives the answer
// expected, an error writes nothing, and a loop that ran writes each element
// and each mark.
[[nodiscard]] bool cut_loop_gives(std::uint32_t ranges, std::size_t window_rows, std::size_t mark_count,
                                  WindowPlace place, LoopAnswer expected) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    constexpr std::size_t count = (kRows + 1) * kColumns;
    HeapArray<float> const source = tree::draw_floats(count, 0x6A410004u);
    HeapArray<float> const before = tree::draw_floats(count, 0x6A410005u);
    HeapArray<float> target = tree::draw_floats(count, 0x6A410005u);
    HeapArray<float> marks = core::mint_heap_array(
        tree::test_alloc(), core::HeapCount<float>::expect_fits(mark_count, "the count of the test fits a layout"),
        kUnwritten);
    ::fixy::FixedArray<std::size_t, 2> const sizes{kRows, kColumns};
    ::fixy::FixedArray<std::size_t, 2> const window_sizes{window_rows, kColumns};
    ::fixy::FixedArray<std::size_t, 2> const strides{kColumns, 1};
    bool is_expected = false;
    target = core::with_mut(std::move(target), [&](auto run) noexcept {
        View<float const> const target_run{run.view()};
        marks = core::with_mut(std::move(marks), [&](auto mark_run) noexcept {
            auto out = core::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0)
                           .expect("a dense matrix has no overlap");
            View<float const> const window_run =
                place == WindowPlace::Apart ? View<float const>{source.view()} : target_run;
            std::size_t const offset = place == WindowPlace::Shifted ? kColumns : 0;
            auto const window = core::mint_strided_view(window_run, window_sizes.view(), strides.view(), offset)
                                    .expect("the window fits its buffer");
            auto const result = spawn::for_each_cut(
                ctx, tree::waiting_ranges(ranges), ::fixy::concurrent::WorkBudget{.read_bytes = 64},
                core::GrainPlan<1>{core::ElementCount{kRows}}, spawn::cuts(std::move(out), std::move(mark_run)),
                spawn::windows(window), [](auto rows, auto part, auto const& read) noexcept {
                    static_cast<void>(::fixy::walk(
                        [](float& written, float const& value) noexcept { written = 2.0f * value; }, rows, read));
                    for (float& mark : part) {
                        mark = 1.0f;
                    }
                });
            is_expected = gives(result, expected);
        });
    });
    View<float const> const target_view{target.view()};
    View<float const> const mark_view{marks.view()};
    if (expected != LoopAnswer::Ran) {
        return is_expected && is_unwritten(mark_view) && tree::same_runs(target_view, View<float const>{before.view()});
    }
    View<float const> const read_view =
        place == WindowPlace::Apart ? View<float const>{source.view()} : View<float const>{before.view()};
    bool is_written = true;
    for (std::size_t element = 0; element < count; ++element) {
        float const old = *View<float const>{before.view()}.get(element).expect("the element fits");
        float const wanted =
            element < kRows * kColumns ? 2.0f * *read_view.get(element).expect("the element fits") : old;
        is_written = is_written && tree::same_bits(*target_view.get(element).expect("the element fits"), wanted);
    }
    for (float const mark : mark_view) {
        is_written = is_written && tree::same_bits(mark, 1.0f);
    }
    return is_expected && is_written;
}

// A loop of cuts writes each part of each output on 1, 2, 8 and 16 ranges, with
// a window apart and a window in place.  It gives OutputCountMismatch for an
// output of another count, RunCountMismatch for a window of another count of
// rows, and PartialOverlap for a window one row past the output, each with no
// write.
void test_cut_loop_gives_each_error() {
    CRUCIBLE_TEST_ASSERT(kTest, cut_loop_gives(1, kRows, kRows, WindowPlace::Apart, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, cut_loop_gives(2, kRows, kRows, WindowPlace::Apart, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, cut_loop_gives(8, kRows, kRows, WindowPlace::Apart, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, cut_loop_gives(16, kRows, kRows, WindowPlace::Apart, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest, cut_loop_gives(8, kRows, kRows, WindowPlace::InPlace, LoopAnswer::Ran));
    CRUCIBLE_TEST_ASSERT(kTest,
                         cut_loop_gives(2, kRows, kRows - 1, WindowPlace::Apart, LoopAnswer::OutputCountMismatch));
    CRUCIBLE_TEST_ASSERT(kTest, cut_loop_gives(2, kRows + 1, kRows, WindowPlace::Apart, LoopAnswer::RunCountMismatch));
    CRUCIBLE_TEST_ASSERT(kTest, cut_loop_gives(2, kRows, kRows, WindowPlace::Shifted, LoopAnswer::PartialOverlap));
    ::fixy::check::pass(kTest, "test_concurrent_grain_loop: a loop of cuts gives each of its errors\n");
}

}  // namespace

int main() {
    test_run_plan_gives_each_error();
    test_scan_plan_refuses_a_shift_of_its_run();
    test_forms_refuse_slots_of_another_count();
    test_cut_loop_gives_each_error();
    ::fixy::check::pass(kTest, "test_concurrent_grain_loop: all tests passed\n");
    return 0;
}
