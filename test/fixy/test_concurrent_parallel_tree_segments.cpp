// The parallel segmented sum of fixy/concurrent/ParallelTree.h, run for real
// on 1, 2, 4, 8 and 16 threads (parallel_tree_test.h).  Each sum must have the
// bits of sum_segments_by_tree of one thread.

#include <fixy/Core.h>
#include <fixy/concurrent/ParallelTree.h>
#include <foundation/core/Reduce.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "parallel_tree_test.h"

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

namespace spawn = ::fixy::spawn;
namespace tree = ::crucible::test::parallel_tree;

using ::foundation::core::HeapArray;
using ::foundation::core::View;

// The parallel segmented sum gives the bits of sum_segments_by_tree, for
// segments of drawn lengths, some of them empty.
template <std::size_t Shards, class Parts>
void check_segments(Parts const& parts, View<float const> all, ::crucible::test::PhiloxStream& stream) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    constexpr std::size_t kSegments = 300;
    std::size_t position = 0;
    HeapArray<std::size_t> const offsets = ::foundation::core::mint_heap_array_with<std::size_t>(
        tree::test_alloc(), ::foundation::core::ElementCount{kSegments + 1},
        [&stream, &position](std::size_t) noexcept {
            std::size_t const offset = position;
            position += stream.below(4) == 0 ? 0 : stream.below(9000);
            return offset;
        });
    View<std::size_t const> const offset_view = offsets.view();
    View<float const> const part =
        all.window(0, *offset_view.get(kSegments).expect("a test reads an element at or past the count of its View"))
            .expect("fits");
    HeapArray<float> parallel =
        ::foundation::core::mint_heap_array(tree::test_alloc(), ::foundation::core::ElementCount{kSegments}, 0.0f);
    HeapArray<float> single =
        ::foundation::core::mint_heap_array(tree::test_alloc(), ::foundation::core::ElementCount{kSegments}, 0.0f);
    View<std::size_t const> const checked{offset_view};
    parallel = ::foundation::core::with_mut(std::move(parallel), [&](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, (::fixy::concurrent::sum_segments_by_tree_in_parallel<Shards>(
                                         ctx, parts, part, checked, std::move(out))
                                         .is_ok()));
    });
    single = ::foundation::core::with_mut(std::move(single), [&](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::sum_segments_by_tree(part, checked, std::move(out)).is_ok());
    });
    CRUCIBLE_TEST_ASSERT(kTest, tree::same_runs(View<float const>{parallel.view()}, View<float const>{single.view()}));
}

void test_segments_on_each_thread_count() {
    HeapArray<float> const run = tree::draw_floats(300 * 9000, 0x9A4A0002u);
    View<float const> const all{run.view()};
    ::crucible::test::PhiloxStream stream{0x9A4A0003u};
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    check_segments<1>(spawn::waiting_parts(), all, stream);
    check_segments<2>(spawn::waiting_parts(), all, stream);
    check_segments<4>(spawn::waiting_parts(), all, stream);
    check_segments<8>(spawn::waiting_parts(), all, stream);
    check_segments<16>(spawn::waiting_parts(), all, stream);
    check_segments<8>(spawn::independent_parts(*host), all, stream);
}

// Elements that are a ViewMut of another frame share no byte with the sums, so
// the segmented sum takes them.  The sums have the bits of
// sum_segments_by_tree of one thread.
[[nodiscard]] bool segments_of_branded_elements_match() {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    constexpr std::size_t kSegments = 3;
    constexpr std::size_t kElements = 2 * ::fixy::concurrent::parallel_tree_grain + 5;
    HeapArray<std::size_t> const offsets = ::foundation::core::mint_heap_array_with<std::size_t>(
        tree::test_alloc(), ::foundation::core::ElementCount{kSegments + 1}, [](std::size_t index) noexcept {
            return index == kSegments ? kElements : index * ::fixy::concurrent::parallel_tree_grain;
        });
    View<std::size_t const> const checked{offsets.view()};
    HeapArray<float> source = tree::draw_floats(kElements, 0x9A4A000Au);
    HeapArray<float> parallel =
        ::foundation::core::mint_heap_array(tree::test_alloc(), ::foundation::core::ElementCount{kSegments}, 0.0f);
    HeapArray<float> single =
        ::foundation::core::mint_heap_array(tree::test_alloc(), ::foundation::core::ElementCount{kSegments}, 0.0f);
    View<float const> const drawn{source.view()};
    single = ::foundation::core::with_mut(std::move(single), [drawn, checked](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::sum_segments_by_tree(drawn, checked, std::move(out)).is_ok());
    });
    source = ::foundation::core::with_mut(std::move(source), [&ctx, &parallel, checked](auto elements) noexcept {
        parallel = ::foundation::core::with_mut(std::move(parallel), [&ctx, &elements, checked](auto sums) noexcept {
            static_assert(::foundation::core::DisjointInput<decltype(elements), typename decltype(sums)::brand_type>);
            CRUCIBLE_TEST_ASSERT(kTest, (::fixy::concurrent::sum_segments_by_tree_in_parallel<2>(
                                             ctx, spawn::waiting_parts(), elements, checked, std::move(sums))
                                             .is_ok()));
        });
    });
    return tree::same_runs(View<float const>{parallel.view()}, View<float const>{single.view()});
}

// The value of each sum before a refused segmented sum, which no write
// changes.
constexpr float kUnwritten = 7.0f;

// True when each element of run has the bits of kUnwritten.
[[nodiscard]] bool is_unwritten(View<float const> run) noexcept {
    for (float const& element : run) {
        if (!tree::same_bits(element, kUnwritten)) return false;
    }
    return true;
}

using SumResult = ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::SegmentError>;

// The form of a segmented sum that a test of a refusal runs.
enum class SumForm : std::uint8_t {
    Serial,
    Parallel,
};

// The segmented sum in the form of the elements by the offsets into three
// sums, and its result.  A refused sum writes no sum.  The two forms share
// one frame door, so the test makes one instance of the parallel sum for each
// count of shards.
template <std::size_t Shards, class Parts>
[[nodiscard]] SumResult sum_in_form(Parts const& parts, View<float const> elements, View<std::size_t const> offsets,
                                    SumForm form) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    HeapArray<float> sums =
        ::foundation::core::mint_heap_array(tree::test_alloc(), ::foundation::core::ElementCount{3}, kUnwritten);
    auto [result, back] =
        ::foundation::core::with_mut(std::move(sums), [&ctx, &parts, elements, offsets, form](auto out) noexcept {
            if (form == SumForm::Serial)
                return ::foundation::core::sum_segments_by_tree(elements, offsets, std::move(out));
            return ::fixy::concurrent::sum_segments_by_tree_in_parallel<Shards>(ctx, parts, elements, offsets,
                                                                                std::move(out));
        });
    CRUCIBLE_TEST_ASSERT(kTest, result.is_ok() || is_unwritten(View<float const>{back.view()}));
    return result;
}

// The parallel and the serial segmented sum by the offsets give the error.
template <std::size_t Shards, class Parts>
[[nodiscard]] bool does_refusal_match(Parts const& parts, View<float const> elements, View<std::size_t const> offsets,
                                      ::foundation::core::SegmentError error) noexcept {
    SumResult const parallel = sum_in_form<Shards>(parts, elements, offsets, SumForm::Parallel);
    SumResult const serial = sum_in_form<Shards>(parts, elements, offsets, SumForm::Serial);
    return parallel == serial
        && parallel.err() == ::foundation::core::Option<::foundation::core::SegmentError>::some(error);
}

// Offsets of each SegmentError over a run of two grains and one element, with
// three sums: one offset too few, an offset below the one before it, and a
// last offset past the run.
template <std::size_t Shards, class Parts>
[[nodiscard]] bool do_refusals_match(Parts const& parts, View<float const> elements) noexcept {
    constexpr std::size_t kGrain = ::fixy::concurrent::parallel_tree_grain;
    ::fixy::FixedArray<std::size_t, 3> const too_few{0, kGrain, 2 * kGrain};
    ::fixy::FixedArray<std::size_t, 4> const out_of_order{0, 2 * kGrain, kGrain, 2 * kGrain + 1};
    ::fixy::FixedArray<std::size_t, 4> const past_end{0, kGrain, 2 * kGrain, 2 * kGrain + 2};
    return does_refusal_match<Shards>(parts, elements, too_few.view(), ::foundation::core::SegmentError::CountMismatch)
        && does_refusal_match<Shards>(parts, elements, out_of_order.view(),
                                      ::foundation::core::SegmentError::OffsetsOutOfOrder)
        && does_refusal_match<Shards>(parts, elements, past_end.view(),
                                      ::foundation::core::SegmentError::OffsetPastEnd);
}

// Each refusal of the parallel segmented sum is the result of the serial sum,
// on 1 thread and on 8 threads.  The refusal comes before a shard starts, so
// the count of threads changes no result.
void test_refusals_match_the_serial_sum() {
    HeapArray<float> const run = tree::draw_floats(2 * ::fixy::concurrent::parallel_tree_grain + 1, 0x9A4A000Cu);
    View<float const> const elements{run.view()};
    CRUCIBLE_TEST_ASSERT(kTest, do_refusals_match<1>(spawn::waiting_parts(), elements));
    CRUCIBLE_TEST_ASSERT(kTest, do_refusals_match<8>(spawn::waiting_parts(), elements));
}

}  // namespace

int main() {
    test_refusals_match_the_serial_sum();
    CRUCIBLE_TEST_ASSERT(kTest, segments_of_branded_elements_match());
    test_segments_on_each_thread_count();
    ::fixy::check::pass(kTest, "test_concurrent_parallel_tree_segments: all tests passed\n");
    return 0;
}
