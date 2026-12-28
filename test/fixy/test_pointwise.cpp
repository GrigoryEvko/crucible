// Tests of the pointwise walk of the strided views
// (foundation/core/Pointwise.h).
//
// Each property draws a shape, a unique layout of the output and a layout of
// each input, and puts the views in one run.  An input can take a region of
// its own, the layout of the output (the in-place form), or a region that
// overlaps the output in a different place.  The run holds bit patterns with
// NaN, infinity, zero of each sign and denormal numbers.  The oracle is walk()
// of foundation/core/Strided.h with the op on scalars over a copy of the run,
// in the stated row-major order.  The oracle applies the NAN rule of
// Pointwise.h in each step with a test of its own: the canonical NaN for each
// NaN output of a float or a double, unless the op keeps its bits.  The
// property compares the two runs bit for bit, each NaN too.  The sizes
// include inner lengths below, at and above each lane count, so the whole
// blocks, the masked blocks and each loop of a view get runs.  The run ends
// at the last element of its last region, so a read past a view is a read
// past the allocation, which the address sanitizer of a Debug build finds.
//
// The directed cases fill a run with NaNs of different payloads and signs,
// signaling NaNs too, or with infinities of the two signs, and take each path
// of the walk with layouts of their own.
//
// This unit holds run_properties, which the shared main of
// test/property_main.cpp calls, and the unit tests.  The units that
// pointwise_rig.h names hold the properties and the directed cases.

#include "pointwise_rig.h"
#include "property_main.h"

#include "../foundation/shared_run_owner.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using ::test_pointwise::Add;
using ::test_pointwise::Divide;
using ::test_pointwise::Negate;
using ::test_pointwise::pass;
using ::test_pointwise::same_bits;
using ::test_pointwise::ScalarAdd;

static_assert(::foundation::core::LaneOpOf<Divide, float, float, float>, "the divide property runs the lane path");
static_assert(!::foundation::core::LaneOpOf<ScalarAdd, float, float, float>, "ScalarAdd takes the scalar path");

// ── Unit tests ──────────────────────────────────────────────────────────

// An input of another frame, with a brand of its own, takes the proof of the
// brands, and a dense add over two frames writes each sum.
void branded_inputs(::fixy::TestRunnerCtx const& test) noexcept {
    auto values = ::fixy::mint_keyed(::fixy::fixed_array_owner<float, 40>);
    auto addends = ::fixy::mint_keyed(::fixy::fixed_array_owner<float, 40>);
    values.with_mut([](auto run) noexcept {
        float next = 0.5f;
        for (float& value : run) {
            value = next;
            next += 1.0f;
        }
    });
    addends.with_mut([](auto run) noexcept {
        for (float& addend : run) {
            addend = 100.0f;
        }
    });
    ::fixy::FixedArray<std::size_t, 2> const sizes{2, 20};
    ::fixy::FixedArray<std::size_t, 2> const strides{20, 1};
    bool const is_written = values.with_mut([&](auto target_run) noexcept {
        return addends.with_mut([&](auto source_run) noexcept {
            auto const source = ::fixy::mint_strided_view_mut(std::move(source_run), sizes.view(), strides.view(), 0)
                                    .expect("a dense matrix has no overlap");
            auto out = ::fixy::mint_strided_view_mut(std::move(target_run), sizes.view(), strides.view(), 0)
                           .expect("a dense matrix has no overlap");
            ::fixy::StridedView<float const, 2> const in_place = out.view();
            return ::foundation::core::write_pointwise(out, Add{}, in_place, source).is_ok();
        });
    });
    bool is_summed = true;
    float expected = 100.5f;
    for (::fixy::Index<40> const position : values.indices()) {
        float const value = values.read(position);
        is_summed = is_summed && ::fixy::bit_cast<std::uint32_t>(value) == ::fixy::bit_cast<std::uint32_t>(expected);
        expected += 1.0f;
    }
    CRUCIBLE_TEST_ASSERT(test, is_written && is_summed);
    pass(test, "  branded_inputs: PASSED\n");
}

// Views of different sizes give ShapeMismatch, and the walk writes nothing.
void shape_mismatch(::fixy::TestRunnerCtx const& test) noexcept {
    ::fixy::FixedArray<int, 12> const others{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    ::fixy::FixedArray<std::size_t, 2> const sizes{3, 4};
    ::fixy::FixedArray<std::size_t, 2> const strides{4, 1};
    ::fixy::FixedArray<std::size_t, 2> const other_sizes{4, 3};
    ::fixy::FixedArray<std::size_t, 2> const other_strides{3, 1};
    ::fixy::StridedView<int const, 2> const wrong =
        ::fixy::mint_strided_view(others.view(), other_sizes.view(), other_strides.view(), 0).expect("it fits");
    auto const [is_refused, values] = ::fixy::build_fixed_array<int, 12>([&](auto run) noexcept {
        auto out = ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0).expect("dense");
        return ::foundation::core::write_pointwise(out, Negate{}, wrong).is_err();
    });
    CRUCIBLE_TEST_ASSERT(test, is_refused && values == (::fixy::FixedArray<int, 12>{}));
    pass(test, "  shape_mismatch: PASSED\n");
}

// An op with no input fills each element of the output, and a view with no
// element and a view of rank zero take one path each.
void fill_and_edges(::fixy::TestRunnerCtx const& test) noexcept {
    ::fixy::FixedArray<std::size_t, 1> const sizes{7};
    ::fixy::FixedArray<std::size_t, 1> const strides{3};
    ::fixy::View<std::size_t const> const no_axes{};
    auto const [is_filled, values] = ::fixy::build_fixed_array<double, 21>([&](auto run) noexcept {
        auto out = ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0).expect("it fits");
        return ::foundation::core::write_pointwise(out, [] noexcept { return 2.5; }).is_ok();
    });
    double total = 0.0;
    for (double const value : values) {
        total += value;
    }
    CRUCIBLE_TEST_ASSERT(test,
                         is_filled && ::fixy::bit_cast<std::uint64_t>(total) == ::fixy::bit_cast<std::uint64_t>(17.5));

    auto point = ::fixy::mint_keyed(::fixy::fixed_array_owner<double, 3>, ::fixy::FixedArray<double, 3>{1.0, 2.0, 3.0});
    ::fixy::FixedArray<double, 3> const source{4.0, 5.0, 6.0};
    ::fixy::StridedView<double const> const one =
        ::fixy::mint_strided_view(source.view(), no_axes, no_axes, 2).expect("one element fits");
    bool const is_one = point.with_mut([&](auto run) noexcept {
        auto out = ::fixy::mint_strided_view_mut(std::move(run), no_axes, no_axes, 1).expect("one element fits");
        return ::foundation::core::write_pointwise(out, Negate{}, one).is_ok();
    });
    ::fixy::FixedArray<double, 3> const one_expected{1.0, -6.0, 3.0};
    bool const is_negated = point.with_view([&one_expected](auto run) noexcept {
        return same_bits(::fixy::View<double const>{run}, ::fixy::View<double const>{one_expected.view()});
    });
    CRUCIBLE_TEST_ASSERT(test, is_one && is_negated);
    pass(test, "  fill_and_edges: PASSED\n");
}

// A walk of inputs over views of a static rank of one: the plan has room for
// one axis, so it takes the lanes and no tile.  A dense input and a step-two
// input give out[i] = (0.5 + i) + (20.5 + 2i).
void static_rank_one(::fixy::TestRunnerCtx const& test) noexcept {
    ::fixy::FixedArray<float, 60> const sources = ::fixy::build_fixed_array<float, 60>([](auto run) noexcept {
        float next = 0.5f;
        for (float& source : run) {
            source = next;
            next += 1.0f;
        }
    });
    ::fixy::FixedArray<float, 20> const expected = ::fixy::build_fixed_array<float, 20>([](auto run) noexcept {
        float sum = 21.0f;
        for (float& element : run) {
            element = sum;
            sum += 3.0f;
        }
    });
    ::fixy::FixedArray<std::size_t, 1> const sizes{20};
    ::fixy::FixedArray<std::size_t, 1> const dense{1};
    ::fixy::FixedArray<std::size_t, 1> const step_two{2};
    ::fixy::StridedView<float const, 1> const first =
        ::fixy::mint_strided_view(sources.view(), sizes.view(), dense.view(), 0).expect("the input fits");
    ::fixy::StridedView<float const, 1> const second =
        ::fixy::mint_strided_view(sources.view(), sizes.view(), step_two.view(), 20).expect("the input fits");
    auto const [is_written, values] = ::fixy::build_fixed_array<float, 20>([&](auto run) noexcept {
        auto out = ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), dense.view(), 0).expect("dense");
        return ::foundation::core::write_pointwise(out, Add{}, first, second).is_ok();
    });
    CRUCIBLE_TEST_ASSERT(
        test,
        is_written && same_bits(::fixy::View<float const>{values.view()}, ::fixy::View<float const>{expected.view()}));
    pass(test, "  static_rank_one: PASSED\n");
}

// ── Two frames of one run ─────────────────────────────────────────────

using SharedFloats = ::foundation::core::shared_run_probe::SharedRunOwner<float>;

// Negates source into out out of line, so the optimizer proves no overlap of
// the planted runs at the call, and the oracle of the walk stops the child.
template <class Out, class Source>
[[gnu::noipa]] void negate_out_of_line(Out& out, Source const& source) noexcept {
    static_cast<void>(::foundation::core::write_pointwise(out, Negate{}, source).is_ok());
}

// A run of 81 numbered floats.  Two owners of its parts [Source, Source + 40)
// and [Target, Target + 40) open two frames, and write_pointwise negates the
// source into the target, each a dense view of 2 by 20.  The two views have
// two brands.  Gives the run back.
template <std::size_t Source, std::size_t Target>
[[nodiscard]] ::fixy::HeapArray<float> negate_through_two_owners() noexcept {
    ::fixy::HeapArray<float> run = ::fixy::mint_heap_array_with<float>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<float>::constant<81>(),
        [](std::size_t position) noexcept { return static_cast<float>(position); });
    return ::fixy::with_mut(std::move(run), [](auto whole) noexcept {
        SharedFloats const all = SharedFloats::of(std::move(whole));
        static_cast<void>(::fixy::with_mut(all.share(Source, 40), [&all](auto source_run) noexcept {
            static_cast<void>(::fixy::with_mut(all.share(Target, 40), [&source_run](auto target_run) noexcept {
                ::fixy::FixedArray<std::size_t, 2> const sizes{2, 20};
                ::fixy::FixedArray<std::size_t, 2> const strides{20, 1};
                auto const source =
                    ::fixy::mint_strided_view_mut(std::move(source_run), sizes.view(), strides.view(), 0)
                        .expect("a dense matrix has no overlap");
                auto out = ::fixy::mint_strided_view_mut(std::move(target_run), sizes.view(), strides.view(), 0)
                               .expect("a dense matrix has no overlap");
                negate_out_of_line(out, source);
            }));
        }));
    });
}

// Two owners of one run give two frames of two brands over it, so the walk
// takes the proof of the brands and compares no run.  Over two parts that
// share no byte, the walk negates each element, in each build.  Over two parts
// that share a byte, a build with the test oracles ends the process before
// the walk writes.  A build with no oracle runs no such call.
void shared_run_of_two_brands(::fixy::TestRunnerCtx const& test) noexcept {
    ::fixy::HeapArray<float> const negated = negate_through_two_owners<0, 40>();
    bool is_negated = true;
    std::size_t position = 0;
    for (float const element : negated.view()) {
        float const expected =
            position >= 40 && position < 80 ? -static_cast<float>(position - 40) : static_cast<float>(position);
        is_negated =
            is_negated && ::fixy::bit_cast<std::uint32_t>(element) == ::fixy::bit_cast<std::uint32_t>(expected);
        ++position;
    }
    CRUCIBLE_TEST_ASSERT(test, is_negated);
    if constexpr (::foundation::has_test_oracles) {
        ::fixy::check::expect_dies(
            test, [] noexcept { static_cast<void>(negate_through_two_owners<0, 1>()); },
            ::fixy::TextView{"two runs of two brands share a byte"});
    }
    pass(test, "  shared_run_of_two_brands: PASSED\n");
}

// The op of an element that views the element of out before its own place.
struct NextOfPrevious final {
    int operator()(::fixy::View<int const> const& previous) const noexcept {
        int value = 0;
        for (int const element : previous) {
            value = element;
        }
        return value + 1;
    }
};

// An input of elements that hold a borrow takes the loop of plain pointers
// (RestrictPointwise), also when its run shares no byte with out.  Each input
// element views the element of out before the place that it writes, so the op
// reads each element that the loop wrote one step before, and out[i] becomes
// i.
void borrowed_elements(::fixy::TestRunnerCtx const& test) noexcept {
    static_assert(!::foundation::core::detail::RestrictPointwise<int, ::fixy::View<int const> const>);
    static_assert(::foundation::core::detail::RestrictPointwise<float, float const, double const>);
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::HeapArray<int> out = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<int>::constant<33>(), 0);
    ::fixy::View<int const> const elements{out.view()};
    ::fixy::HeapArray<::fixy::View<int const>> const before = ::fixy::mint_heap_array_with<::fixy::View<int const>>(
        alloc, ::fixy::HeapCount<::fixy::View<int const>>::constant<32>(),
        [elements](std::size_t position) noexcept { return elements.window(position, 1).expect("one element fits"); });
    ::fixy::FixedArray<std::size_t, 1> const sizes{32};
    ::fixy::FixedArray<std::size_t, 1> const dense{1};
    ::fixy::StridedView<::fixy::View<int const> const, 1> const views =
        ::fixy::mint_strided_view(before.view(), sizes.view(), dense.view(), 0).expect("the input fits");
    bool is_written = false;
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[element-input-views](stale-borrow): an element of an input views the run of out, a borrow from before the frame.  The frame owns the heap block of out until its end, so the block lives through each read")
    out = ::fixy::with_mut(std::move(out), [&](auto whole) noexcept {
        auto target = ::fixy::mint_strided_view_mut(std::move(whole), sizes.view(), dense.view(), 1).expect("dense");
        is_written = ::foundation::core::write_pointwise(target, NextOfPrevious{}, views).is_ok();
    });
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    bool is_counted = true;
    int expected = 0;
    for (int const element : out.view()) {
        is_counted = is_counted && element == expected;
        ++expected;
    }
    CRUCIBLE_TEST_ASSERT(test, is_written && is_counted);
    pass(test, "  borrowed_elements: PASSED\n");
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    branded_inputs(test);
    shape_mismatch(test);
    fill_and_edges(test);
    static_rank_one(test);
    shared_run_of_two_brands(test);
    borrowed_elements(test);
    ::test_pointwise::test_the_float_cases(test, plan);
    ::test_pointwise::test_the_float_multiply_add(test, plan);
    ::test_pointwise::test_the_double_cases(test, plan);
    ::test_pointwise::test_the_double_multiply_add(test, plan);
    ::test_pointwise::test_the_integer_cases(test, plan);
    ::test_pointwise::test_the_int64_negate(test, plan);
    ::test_pointwise::test_the_uint64_multiply_add(test, plan);
    ::test_pointwise::test_the_rows(test, plan);
    pass(test, "test_pointwise: all tests passed\n");
    return 0;
}
