// Tests of foundation/core/Reduce.h: the tree sum against a naive tree of
// the same rule, for each count of lanes and for the counts around each
// power of two; the split into grains in random orders and for 1, 2, 4, 8
// and 64 shards; the error bound; the sum of runs and the segments.  The
// data of each run is a fixed Philox stream.  The orders of the grains and
// the cuts of the segments run as properties of fixy/check/Property.h, which
// shrink a failure to a small change of the plain order or of the plain cuts.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Effect.h>

#include "nan_outputs.h"
#include "philox_stream.h"
#include "property_main.h"

#include <cstddef>
#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;
using ::foundation::core::HeapArray;
using ::foundation::core::View;
using ::foundation::core::with_mut;

[[nodiscard]] ::foundation::effects::Alloc test_alloc() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

// A float with a random sign, a random mantissa and an exponent from -12 to
// 11, as probe E4 drew them: the association of a sum changes its bits.
[[nodiscard]] float draw_float(::crucible::test::PhiloxStream& stream) noexcept {
    std::uint64_t const bits = stream.next_wide();
    auto const mantissa = static_cast<std::uint32_t>(bits & 0x7FFFFFu);
    auto const exponent = static_cast<std::uint32_t>(127 + (bits >> 23) % 24 - 12);
    auto const sign = static_cast<std::uint32_t>((bits >> 40) & 1u);
    return ::fixy::bit_cast<float>((sign << 31) | (exponent << 23) | mantissa);
}

[[nodiscard]] double draw_double(::crucible::test::PhiloxStream& stream) noexcept {
    std::uint64_t const bits = stream.next_wide();
    std::uint64_t const mantissa = stream.next_wide() & ((std::uint64_t{1} << 52) - 1);
    std::uint64_t const exponent = 1023 + bits % 40 - 20;
    std::uint64_t const sign = (bits >> 40) & 1u;
    return ::fixy::bit_cast<double>((sign << 63) | (exponent << 52) | mantissa);
}

[[nodiscard]] HeapArray<float> draw_floats(std::size_t count, std::uint64_t seed) noexcept {
    ::crucible::test::PhiloxStream stream{seed};
    return ::foundation::core::mint_heap_array_with<float>(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        [&stream](std::size_t) noexcept { return draw_float(stream); });
}

[[nodiscard]] HeapArray<double> draw_doubles(std::size_t count, std::uint64_t seed) noexcept {
    ::crucible::test::PhiloxStream stream{seed};
    return ::foundation::core::mint_heap_array_with<double>(
        test_alloc(), ::foundation::core::HeapCount<double>::expect_fits(count, "the count of the test fits a layout"),
        [&stream](std::size_t) noexcept { return draw_double(stream); });
}

[[nodiscard]] bool same_bits(float left, float right) noexcept {
    return ::fixy::bit_cast<std::uint32_t>(left) == ::fixy::bit_cast<std::uint32_t>(right);
}

[[nodiscard]] bool same_bits(double left, double right) noexcept {
    return ::fixy::bit_cast<std::uint64_t>(left) == ::fixy::bit_cast<std::uint64_t>(right);
}

// The naive tree of the rule: split at the largest power of two below the
// count, the left part first.  It finds the split with a loop and not with
// the bit operations of the header.
template <class T>
[[nodiscard]] T naive_tree(View<T const> run) noexcept {
    if (run.size() == 1) return *run.get(0).expect("a test reads an element at or past the count of its View");
    std::size_t split = 1;
    while (split * 2 < run.size()) {
        split *= 2;
    }
    T const left = naive_tree(run.window(0, split).expect("the left part fits"));
    T const right = naive_tree(run.window(split, run.size() - split).expect("the right part fits"));
    return left + right;
}

// The left fold, the order that the tree replaces.
[[nodiscard]] float left_fold(View<float const> run) noexcept {
    float sum = 0.0f;
    for (float const value : run) {
        sum += value;
    }
    return sum;
}

// The counts of a property test: each count to 600, and the counts around
// each power of two from 2^10 to the limit.
template <class Body>
void for_each_count(std::size_t limit, Body body) noexcept {
    for (std::size_t count = 0; count <= 600 && count <= limit; ++count) {
        body(count);
    }
    for (std::size_t power = std::size_t{1} << 10; power <= limit; power *= 2) {
        for (std::size_t count = power - 17; count <= power + 17 && count <= limit; ++count) {
            body(count);
        }
    }
}

// A row of the caller, and the best row of a part of the run.
struct ScoredRow final {
    std::uint32_t score = 0;
};
struct BestRow final {
    ::foundation::core::Option<::foundation::core::Ref<ScoredRow const>> row{};
    std::uint64_t count = 0;
};

// The value of a combine can name an object of the caller, because it has no part of the type of
// that object.  Here the tree finds the first row with the highest score.
void test_value_names_an_object_of_the_caller() {
    constexpr std::size_t kRows = 37;
    ::foundation::core::FixedArray<ScoredRow, kRows> rows{};
    ::foundation::core::FixedArray<BestRow, kRows> leaves{};
    for (::foundation::core::Index<kRows> const index : ::foundation::core::IndexRange<kRows>{})
        rows.set(index, ScoredRow{.score = static_cast<std::uint32_t>(index.raw() * 17 % 31)});
    ::foundation::core::FixedArray<ScoredRow, kRows> const& kept = rows;
    for (::foundation::core::Index<kRows> const index : ::foundation::core::IndexRange<kRows>{}) {
        leaves.set(index, BestRow{.row = ::foundation::core::some(
                                      ::foundation::core::erase_brand(::foundation::core::to(kept.at(index)))),
                                  .count = 1});
    }
    auto const score_of = [](BestRow const& best) noexcept {
        return best.row.match([](::foundation::core::Ref<ScoredRow const> row) noexcept { return row->score; },
                              []() noexcept { return std::uint32_t{0}; });
    };
    BestRow const best = ::foundation::core::reduce_by_tree(leaves.view(), [score_of](BestRow const& left,
                                                                                      BestRow const& right) noexcept {
                             return BestRow{.row = score_of(left) < score_of(right) ? right.row : left.row,
                                            .count = left.count + right.count};
                         }).expect("the run has rows");
    // 17 * 20 = 340 = 10 * 31 + 30, and 30 is the highest remainder.
    CRUCIBLE_TEST_ASSERT(kTest, best.count == kRows && score_of(best) == 30);
}

// sum_by_tree, reduce_by_tree with an add, each count of lanes and the naive tree
// give the same bits for each count.
void test_sum_by_tree_agrees_with_the_naive_tree() {
    HeapArray<float> const run = draw_floats(std::size_t{1} << 16, 0x7E570001u);
    View<float const> const all{run.view()};
    auto const add = [](float const& left, float const& right) noexcept { return left + right; };
    for_each_count(all.size(), [&](std::size_t count) noexcept {
        View<float const> const part = all.window(0, count).expect("the part fits the run");
        float const sum = ::foundation::core::sum_by_tree(part);
        if (count == 0) {
            CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, 0.0f));
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::reduce_by_tree(part, add).is_none());
            return;
        }
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, naive_tree(part)));
        CRUCIBLE_TEST_ASSERT(
            kTest, same_bits(sum, ::foundation::core::reduce_by_tree(part, add).expect("the part has elements")));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<2>(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<4>(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<8>(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<16>(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<32>(part)));
    });
}

void test_sum_by_tree_of_doubles_agrees_with_the_naive_tree() {
    HeapArray<double> const run = draw_doubles(std::size_t{1} << 13, 0x7E570002u);
    View<double const> const all{run.view()};
    for_each_count(all.size(), [&](std::size_t count) noexcept {
        View<double const> const part = all.window(0, count).expect("the part fits the run");
        double const sum = ::foundation::core::sum_by_tree(part);
        if (count == 0) {
            CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, 0.0));
            return;
        }
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, naive_tree(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<2>(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<4>(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<8>(part)));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, ::foundation::core::sum_by_tree_in_lanes<16>(part)));
    });
}

// The positive control of the bit tests: on the data of probe E4, a left
// fold of 2^20 floats gives bits that differ from the tree.  So the data can
// show a change of the order.
void test_left_fold_differs_from_the_tree() {
    HeapArray<float> const run = draw_floats(std::size_t{1} << 20, 0x7E570003u);
    View<float const> const all{run.view()};
    CRUCIBLE_TEST_ASSERT(kTest, !same_bits(left_fold(all), ::foundation::core::sum_by_tree(all)));
}

// The positions 0 to count - 1 in their order.
[[nodiscard]] HeapArray<std::size_t> build_plain_order(std::size_t count) noexcept {
    return ::foundation::core::mint_heap_array_with<std::size_t>(
        test_alloc(),
        ::foundation::core::HeapCount<std::size_t>::expect_fits(count, "the count of the test fits a layout"),
        [](std::size_t index) noexcept { return index; });
}

// The positions 0 to count - 1 in an order that the run draws: a shuffle
// from the last position down, in which the word zero keeps a position in
// place.  So a failure shrinks toward the plain order.  The run draws each
// swap before the frame of the order opens.  Complexity: O(count).
[[nodiscard]] HeapArray<std::size_t> draw_order(std::size_t count, Draw& draw) noexcept {
    std::size_t const swap_count = count < 2 ? 0 : count - 1;
    HeapArray<std::size_t> const others = ::foundation::core::mint_heap_array_with<std::size_t>(
        test_alloc(),
        ::foundation::core::HeapCount<std::size_t>::expect_fits(swap_count, "the count of the test fits a layout"),
        [&draw, count](std::size_t step) noexcept {
            std::size_t const index = count - step;
            return index - 1 - draw.integer<std::size_t>(0, index - 1);
        });
    HeapArray<std::size_t> order = build_plain_order(count);
    order = with_mut(std::move(order), [&others, count](auto slots) noexcept {
        std::size_t index = count;
        for (std::size_t const other : others) {
            std::size_t const kept =
                *slots.get(index - 1).expect("a test reads an element at or past the count of its View");
            auto last = slots.get_mut(index - 1).expect("a test reads an element at or past the count of its View");
            *last = *slots.get(other).expect("a test reads an element at or past the count of its View");
            auto drawn = slots.get_mut(other).expect("a test reads an element at or past the count of its View");
            *drawn = kept;
            --index;
        }
    });
    return order;
}

// The start of a shard of a proportional split, as mint_split cuts a region.
[[nodiscard]] std::size_t shard_start(std::size_t total, std::size_t shards, std::size_t shard) noexcept {
    std::size_t const smaller = total / shards;
    std::size_t const larger = total % shards;
    return shard * smaller + (shard < larger ? shard : larger);
}

// The orders of a split into shards: the order of the shards, and for each
// shard the order of the offsets of its grains, at the positions of its
// grains.
struct ShardOrders {
    HeapArray<std::size_t> shards{};
    HeapArray<std::size_t> grains{};
};

// The orders of a split of grains into shards: the order of the shards, and
// the order of the grains of each shard, from order_of, which gives an order
// of the positions 0 to count - 1 for a count.
template <class OrderOf>
[[nodiscard]] ShardOrders build_orders(std::size_t grains, std::size_t shards, OrderOf order_of) noexcept {
    ShardOrders orders{};
    orders.shards = order_of(shards);
    orders.grains = ::foundation::core::mint_heap_array(
        test_alloc(),
        ::foundation::core::HeapCount<std::size_t>::expect_fits(grains, "the count of the test fits a layout"),
        std::size_t{0});
    for (std::size_t shard = 0; shard < shards; ++shard) {
        std::size_t const first = shard_start(grains, shards, shard);
        HeapArray<std::size_t> const local = order_of(shard_start(grains, shards, shard + 1) - first);
        orders.grains = with_mut(std::move(orders.grains), [&local, first](auto slots) noexcept {
            std::size_t position = first;
            for (std::size_t const offset : local) {
                auto slot = slots.get_mut(position).expect("a test reads an element at or past the count of its View");
                *slot = offset;
                ++position;
            }
        });
    }
    return orders;
}

// The partials of a split into grains of Grain, computed by shards shards in
// the orders.  Each shard takes a proportional cut of the grains, as a
// parallel loop does, and computes its grains in its order.  Each grain
// writes its partial through a frame of its own.
template <std::size_t Grain>
[[nodiscard]] float sum_by_shards(View<float const> run, std::size_t shards, ShardOrders const& orders) noexcept {
    std::size_t const grains = ::foundation::core::count_tree_grains<Grain>(run.size());
    HeapArray<float> partials = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(grains, "the count of the test fits a layout"),
        0.0f);
    View<std::size_t const> const grain_orders{orders.grains.view()};
    partials = with_mut(std::move(partials), [run, grains, shards, &orders, grain_orders](auto slots) noexcept {
        for (std::size_t const shard : orders.shards) {
            std::size_t const first = shard_start(grains, shards, shard);
            std::size_t const count = shard_start(grains, shards, shard + 1) - first;
            for (std::size_t const offset : grain_orders.window(first, count).expect("the grains of the shard")) {
                ::fixy::FixedArray<float, 1> const one =
                    ::fixy::build_fixed_array<float, 1>([run, first, offset](auto own) noexcept {
                        ::foundation::core::sum_grains_by_tree(
                            ::foundation::core::mint_grain_range<Grain>(
                                run, ::foundation::core::GrainId{first + offset}, std::move(own))
                                .expect("a grain of the run"));
                    });
                auto partial =
                    slots.get_mut(first + offset).expect("a test reads an element at or past the count of its View");
                *partial = *one.get(0).expect("a test reads an element at or past the count of its array");
            }
        }
    });
    return ::foundation::core::sum_by_tree(View<float const>{partials.view()});
}

// The width of the grains of a split.
enum class GrainWidth : std::uint8_t {
    width_1,
    width_16,
    width_256,
    width_4096
};

// The tree sum of the run, split into grains of the width by shards shards,
// in the orders that order_of gives.
template <class OrderOf>
[[nodiscard]] float sum_by_shards_of_width(View<float const> run, std::size_t shards, GrainWidth width,
                                           OrderOf order_of) noexcept {
    namespace core = ::foundation::core;
    switch (width) {
        case GrainWidth::width_1:
            return sum_by_shards<1>(run, shards,
                                    build_orders(core::count_tree_grains<1>(run.size()), shards, order_of));
        case GrainWidth::width_16:
            return sum_by_shards<16>(run, shards,
                                     build_orders(core::count_tree_grains<16>(run.size()), shards, order_of));
        case GrainWidth::width_256:
            return sum_by_shards<256>(run, shards,
                                      build_orders(core::count_tree_grains<256>(run.size()), shards, order_of));
        case GrainWidth::width_4096:
            return sum_by_shards<4096>(run, shards,
                                       build_orders(core::count_tree_grains<4096>(run.size()), shards, order_of));
        default:
            // The enumerator draw and the sweep give only a named width.
            ::foundation::core::unreachable();
    }
}

// The counts of the split tests: each side of each power of two that a grain
// width takes, to the count of the run.
constexpr ::fixy::FixedArray<std::size_t, 17> kSplitCounts{1,    2,    3,    15,    16,    17,    255,    256,   257,
                                                           4095, 4096, 4097, 65535, 65536, 65537, 131071, 131072};
constexpr ::fixy::FixedArray<std::size_t, 5> kShardCounts{1, 2, 4, 8, 64};
constexpr ::fixy::FixedArray<GrainWidth, 4> kGrainWidths{GrainWidth::width_1, GrainWidth::width_16,
                                                         GrainWidth::width_256, GrainWidth::width_4096};

// Each grain width and each shard count give the bits of the tree sum of the
// run, with the shards and the grains of each shard in their plain order.
void test_grains_split_the_tree_at_its_nodes() {
    HeapArray<float> const run = draw_floats(std::size_t{1} << 17, 0x7E570004u);
    View<float const> const all{run.view()};
    auto const plain = [](std::size_t count) noexcept { return build_plain_order(count); };
    for (std::size_t const count : kSplitCounts) {
        View<float const> const part = all.window(0, count).expect("the part fits the run");
        float const sum = ::foundation::core::sum_by_tree(part);
        for (std::size_t const shards : kShardCounts) {
            for (GrainWidth const width : kGrainWidths) {
                CRUCIBLE_TEST_ASSERT(kTest, same_bits(sum, sum_by_shards_of_width(part, shards, width, plain)));
            }
        }
    }
}

// A drawn count, shard count and grain width, with the shards and the grains
// of each shard in drawn orders, give the bits of the tree sum of the run.
void test_grains_in_drawn_orders_split_the_tree_at_its_nodes(PropertyPlan const& plan) {
    HeapArray<float> const run = draw_floats(std::size_t{1} << 17, 0x7E570004u);
    View<float const> const all{run.view()};
    property(
        kTest, plan, "grains in drawn orders give the bits of the tree sum", RunCount{256}, [all](Draw& draw) noexcept {
            using ::foundation::core::Index;
            std::size_t const count =
                kSplitCounts.at(Index<17>::check(draw.integer<std::size_t>(0, 16)).expect("17 counts"));
            std::size_t const shards =
                kShardCounts.at(Index<5>::check(draw.integer<std::size_t>(0, 4)).expect("5 shard counts"));
            GrainWidth const width = draw.enumerator<GrainWidth>();
            View<float const> const part = all.window(0, count).expect("the part fits the run");
            auto const drawn = [&draw](std::size_t order_count) noexcept { return draw_order(order_count, draw); };
            return same_bits(::foundation::core::sum_by_tree(part), sum_by_shards_of_width(part, shards, width, drawn));
        });
}

// The generic grains with an order-sensitive combine: the tree of the
// partials is the tree of the run.
void test_generic_grains_keep_the_order_of_operands() {
    ::crucible::test::PhiloxStream stream{0x7E570006u};
    HeapArray<std::uint64_t> const run = ::foundation::core::mint_heap_array_with<std::uint64_t>(
        test_alloc(), ::foundation::core::HeapCount<std::uint64_t>::constant<std::size_t{5000}>(),
        [&stream](std::size_t) noexcept { return stream.next_wide(); });
    auto const mix = [](std::uint64_t const& left, std::uint64_t const& right) noexcept {
        return ::fixy::rotl(left, 7) * 0x9E3779B97F4A7C15u + (right ^ 0xD1B54A32D192ED03u);
    };
    View<std::uint64_t const> const all{run.view()};
    ::fixy::FixedArray<std::size_t, 5> const counts{1, 63, 64, 65, 5000};
    for (std::size_t const count : counts) {
        View<std::uint64_t const> const part = all.window(0, count).expect("the part fits the run");
        std::uint64_t const whole = ::foundation::core::reduce_by_tree(part, mix).expect("the part has elements");
        std::size_t const grains = ::foundation::core::count_tree_grains<64>(count);
        HeapArray<std::uint64_t> partials = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<std::uint64_t>::expect_fits(grains, "the count of the test fits a layout"),
            std::uint64_t{0});
        partials = with_mut(std::move(partials), [&](auto out) noexcept {
            ::foundation::core::reduce_grains_by_tree(
                ::foundation::core::mint_grain_range<64>(part, ::foundation::core::GrainId{0}, std::move(out))
                    .expect("each grain of the part"),
                mix);
        });
        std::uint64_t const split =
            ::foundation::core::reduce_by_tree(View<std::uint64_t const>{partials.view()}, mix).expect("one grain");
        CRUCIBLE_TEST_ASSERT(kTest, whole == split);
    }
}

// The error of the float tree sum stays inside gamma(d) * sum |x_i|.  The
// double tree sum of the same floats is the model of the exact sum: its own
// error is below 2^-29 of the bound of the float sum.
void test_error_stays_inside_the_bound() {
    for_each_count(std::size_t{1} << 16, [](std::size_t count) noexcept {
        if (count == 0) return;
        HeapArray<float> const run = draw_floats(count, 0x7E570007u + count);
        HeapArray<double> wide = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<double>::expect_fits(count, "the count of the test fits a layout"), 0.0);
        double absolute_sum = 0.0;
        wide = with_mut(std::move(wide), [&run, &absolute_sum](auto wide_view) noexcept {
            std::size_t position = 0;
            for (float const value : run) {
                auto element =
                    wide_view.get_mut(position).expect("a test reads an element at or past the count of its View");
                *element = static_cast<double>(value);
                absolute_sum += value < 0.0f ? -static_cast<double>(value) : static_cast<double>(value);
                ++position;
            }
        });
        double const exact = ::foundation::core::sum_by_tree(View<double const>{wide.view()});
        double const computed = static_cast<double>(::foundation::core::sum_by_tree(View<float const>{run.view()}));
        double const depth = ::foundation::core::count_tree_depth(count);
        double const unit = 1.0 / 16777216.0;
        double const gamma = depth * unit / (1.0 - depth * unit);
        double const error = computed > exact ? computed - exact : exact - computed;
        CRUCIBLE_TEST_ASSERT(kTest, error <= gamma * absolute_sum * (1.0 + 1.0e-6));
    });
}

// The sum of runs is the tree of the runs at each element, in run order.
void test_sum_of_runs_takes_the_tree_of_the_runs() {
    constexpr std::size_t kRuns = 7;
    constexpr std::size_t kCount = 517;
    HeapArray<float> const first = draw_floats(kCount, 0x7E570010u);
    HeapArray<float> const second = draw_floats(kCount, 0x7E570011u);
    HeapArray<float> const third = draw_floats(kCount, 0x7E570012u);
    HeapArray<float> const fourth = draw_floats(kCount, 0x7E570013u);
    HeapArray<float> const fifth = draw_floats(kCount, 0x7E570014u);
    HeapArray<float> const sixth = draw_floats(kCount, 0x7E570015u);
    HeapArray<float> const seventh = draw_floats(kCount, 0x7E570016u);
    ::fixy::FixedArray<View<float const>, kRuns> const runs{
        View<float const>{first.view()},  View<float const>{second.view()}, View<float const>{third.view()},
        View<float const>{fourth.view()}, View<float const>{fifth.view()},  View<float const>{sixth.view()},
        View<float const>{seventh.view()}};
    HeapArray<float> sums = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::constant<kCount>(), 0.0f);
    ::fixy::FixedArray<std::size_t, 4> const run_counts{1, 2, 3, 7};
    for (std::size_t const used : run_counts) {
        View<View<float const> const> const some_runs =
            View<View<float const> const>{runs.view()}.window(0, used).expect("the runs fit");
        sums = with_mut(std::move(sums), [&](auto out) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::sum_runs_by_tree(some_runs, std::move(out)).is_ok());
        });
        HeapArray<float> column = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(used, "the count of the test fits a layout"), 0.0f);
        column = with_mut(std::move(column), [&sums, some_runs, used](auto cells) noexcept {
            View<float const> const column_view = cells.view();
            for (std::size_t offset = 0; offset < kCount; ++offset) {
                for (std::size_t run = 0; run < used; ++run) {
                    auto cell = cells.get_mut(run).expect("a test reads an element at or past the count of its View");
                    *cell = *some_runs.get(run)
                                 .expect("a test reads an element at or past the count of its View")
                                 ->get(offset)
                                 .expect("a test reads an element at or past the count of its View");
                }
                CRUCIBLE_TEST_ASSERT(kTest, same_bits(*sums.view().get(offset).expect(
                                                          "a test reads an element at or past the count of its View"),
                                                      naive_tree(View<float const>{column_view})));
            }
        });
    }
    HeapArray<float> const short_run = draw_floats(kCount - 1, 0x7E570017u);
    ::fixy::FixedArray<View<float const>, 2> const uneven{View<float const>{first.view()},
                                                          View<float const>{short_run.view()}};
    sums = with_mut(std::move(sums), [&](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(
            kTest, ::foundation::core::sum_runs_by_tree(View<View<float const> const>{uneven.view()}, std::move(out))
                       .is_err());
    });
}

// Each segment takes the tree sum of its window, and an empty one gives +0.
void test_segments_take_the_tree_of_their_window() {
    HeapArray<float> const run = draw_floats(5000, 0x7E570020u);
    View<float const> const all{run.view()};
    ::fixy::FixedArray<std::size_t, 7> const offsets{3, 3, 20, 1044, 1045, 4096, 5000};
    HeapArray<float> sums = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::constant<std::size_t{6}>(), 1.0f);
    sums = with_mut(std::move(sums), [&](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::sum_segments_by_tree(
                                        all, View<std::size_t const>{offsets.view()}, std::move(out))
                                        .is_ok());
    });
    for (std::size_t segment = 0; segment < 6; ++segment) {
        std::size_t const start =
            *offsets.get(segment).expect("a test reads an element at or past the count of its array");
        std::size_t const end =
            *offsets.get(segment + 1).expect("a test reads an element at or past the count of its array");
        float const expected =
            ::foundation::core::sum_by_tree(all.window(start, end - start).expect("the segment fits the run"));
        CRUCIBLE_TEST_ASSERT(kTest, same_bits(*sums.view().get(segment).expect(
                                                  "a test reads an element at or past the count of its View"),
                                              expected));
    }
    CRUCIBLE_TEST_ASSERT(
        kTest, same_bits(*sums.view().get(0).expect("a test reads an element at or past the count of its View"), 0.0f));
    ::fixy::FixedArray<std::size_t, 3> const past_end{0, 10, 5001};
    sums = with_mut(std::move(sums), [&](auto out) noexcept {
        auto [two, rest] = ::foundation::core::split_at(std::move(out), 2).expect("two sums fit");
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::sum_segments_by_tree(
                                        all, View<std::size_t const>{past_end.view()}, std::move(two))
                                        .is_err());
        static_cast<void>(rest.size());
    });
}

// The cuts of a test of the split of checked segments: drawn positions in no
// order, some past the count of the segments, so split_by clamps them.
template <std::size_t Parts>
struct SegmentCuts {
    ::fixy::FixedArray<std::size_t, Parts> positions{};

    [[nodiscard]] std::size_t operator()(::foundation::core::Index<Parts> cut) const noexcept {
        return positions.view().at(cut);
    }
};

// True when the two runs hold the same bits.
[[nodiscard]] bool same_runs(View<float const> left, View<float const> right) noexcept {
    if (left.size() != right.size()) return false;
    std::size_t position = 0;
    for (float const value : left) {
        if (!same_bits(value, *right.get(position).expect("the runs have one count"))) return false;
        ++position;
    }
    return true;
}

// True when the mint of the segments of all by offsets into six outputs
// gives the error, and the outputs keep their values.
[[nodiscard]] bool mint_refuses(View<float const> all, View<std::size_t const> offsets,
                                ::foundation::core::SegmentError error) noexcept {
    HeapArray<float> outputs = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::constant<std::size_t{6}>(), 7.0f);
    bool is_refused = false;
    outputs = with_mut(std::move(outputs), [all, offsets, error, &is_refused](auto out) noexcept {
        is_refused =
            ::foundation::core::mint_checked_segments(all, offsets, std::move(out))
                .is_err_and([error](::foundation::core::SegmentError const& given) noexcept { return given == error; });
    });
    for (float const value : outputs.view()) {
        is_refused = is_refused && same_bits(value, 7.0f);
    }
    return is_refused;
}

// mint_checked_segments gives each SegmentError with no write.  Checked
// segments that split_by cuts at drawn cuts give, part by part, the bits of
// the whole segments: each part ends at the start of the next segment, or at
// the end of the last one.  The sum and the reduce with an add agree.  Each
// cut is a position from 0 to 8, and the plain cuts are each zero.
void test_checked_segments_split_with_their_facts(PropertyPlan const& plan) {
    namespace core = ::foundation::core;
    HeapArray<float> const run = draw_floats(5000, 0x7E570021u);
    View<float const> const all{run.view()};
    ::fixy::FixedArray<std::size_t, 7> const offsets{3, 3, 20, 1044, 1045, 4096, 5000};
    View<std::size_t const> const checked{offsets.view()};
    auto const add = [](float const& left, float const& right) noexcept -> float { return left + right; };
    HeapArray<float> sums =
        core::mint_heap_array(test_alloc(), core::HeapCount<float>::constant<std::size_t{6}>(), 1.0f);
    sums = with_mut(std::move(sums), [all, checked](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, core::sum_segments_by_tree(all, checked, std::move(out)).is_ok());
    });
    HeapArray<float> trees =
        core::mint_heap_array(test_alloc(), core::HeapCount<float>::constant<std::size_t{6}>(), 1.0f);
    trees = with_mut(std::move(trees), [all, checked, add](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, core::reduce_segments_by_tree(all, checked, std::move(out), 0.0f, add).is_ok());
    });
    View<float const> const whole_sums{sums.view()};
    View<float const> const whole_trees{trees.view()};
    property(kTest, plan, "checked segments split at drawn cuts give the bits of the whole segments", RunCount{256},
             [all, checked, add, whole_sums, whole_trees](Draw& draw) noexcept {
                 std::size_t const first = draw.integer<std::size_t>(0, 8);
                 std::size_t const second = draw.integer<std::size_t>(0, 8);
                 std::size_t const third = draw.integer<std::size_t>(0, 8);
                 std::size_t const fourth = draw.integer<std::size_t>(0, 8);
                 SegmentCuts<4> const cuts{.positions = {first, second, third, fourth}};
                 HeapArray<float> parts =
                     core::mint_heap_array(test_alloc(), core::HeapCount<float>::constant<std::size_t{6}>(), 1.0f);
                 parts = with_mut(std::move(parts), [all, checked, &cuts](auto out) noexcept {
                     auto segments =
                         core::mint_checked_segments(all, checked, std::move(out)).expect("the offsets pass");
                     auto [... pieces] = core::split_by<4>(std::move(segments), cuts);
                     (core::sum_segments_by_tree(std::move(pieces)), ...);
                 });
                 HeapArray<float> reduced =
                     core::mint_heap_array(test_alloc(), core::HeapCount<float>::constant<std::size_t{6}>(), 1.0f);
                 reduced = with_mut(std::move(reduced), [all, checked, &cuts, add](auto out) noexcept {
                     auto segments =
                         core::mint_checked_segments(all, checked, std::move(out)).expect("the offsets pass");
                     auto [... pieces] = core::split_by<4>(std::move(segments), cuts);
                     (core::reduce_segments_by_tree(std::move(pieces), 0.0f, add), ...);
                 });
                 return same_runs(View<float const>{parts.view()}, whole_sums)
                     && same_runs(View<float const>{reduced.view()}, whole_trees);
             });
    ::fixy::FixedArray<std::size_t, 6> const too_few{3, 3, 20, 1044, 1045, 4096};
    ::fixy::FixedArray<std::size_t, 7> const out_of_order{3, 20, 3, 1044, 1045, 4096, 5000};
    ::fixy::FixedArray<std::size_t, 7> const past_end{3, 3, 20, 1044, 1045, 4096, 5001};
    CRUCIBLE_TEST_ASSERT(kTest,
                         mint_refuses(all, View<std::size_t const>{too_few.view()}, core::SegmentError::CountMismatch));
    CRUCIBLE_TEST_ASSERT(
        kTest, mint_refuses(all, View<std::size_t const>{out_of_order.view()}, core::SegmentError::OffsetsOutOfOrder));
    CRUCIBLE_TEST_ASSERT(
        kTest, mint_refuses(all, View<std::size_t const>{past_end.view()}, core::SegmentError::OffsetPastEnd));
}

// True when a sum of runs gave the error kind.
[[nodiscard]] bool
is_refused_with(::foundation::core::Result<::foundation::core::Unit, ::foundation::core::RunsError> const& result,
                ::foundation::core::RunsError kind) noexcept {
    return result.match([](::foundation::core::Unit const&) noexcept { return false; },
                        [kind](::foundation::core::RunsError const& error) noexcept { return error == kind; });
}

// The sum of runs into the count sums from offset of buffer, through a frame
// of the buffer and two splits of its ViewMut.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::RunsError>
sum_runs_into(HeapArray<float>& buffer, View<View<float const> const> runs, std::size_t offset,
              std::size_t count) noexcept {
    auto [result, back] = with_mut(std::move(buffer), [runs, offset, count](auto whole) noexcept {
        auto [low, rest] = ::foundation::core::split_at(std::move(whole), offset).expect("the offset fits");
        auto [window, high] = ::foundation::core::split_at(std::move(rest), count).expect("the window fits");
        static_cast<void>(low.size() + high.size());
        return ::foundation::core::sum_runs_by_tree(runs, std::move(window));
    });
    buffer = std::move(back);
    return result;
}

// The sums can be the View of one run: each vector of sums is written after
// the reads of each run at its positions.  A View of sums that shares some
// elements with a run, and does not start where the run starts, is refused
// with no write, in each direction of the shift.
void test_sum_of_runs_refuses_a_partial_overlap() {
    constexpr std::size_t kCount = 300;
    HeapArray<float> buffer = draw_floats(kCount + 2, 0x7E570040u);
    HeapArray<float> const other = draw_floats(kCount, 0x7E570041u);
    HeapArray<float> before = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::constant<kCount + 2>(), 0.0f);
    before = with_mut(std::move(before), [&buffer](auto cells) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest,
                             ::foundation::core::copy(std::move(cells), View<float const>{buffer.view()}).is_ok());
    });
    View<float const> const run_view = buffer.view().window(1, kCount).expect("the run fits the buffer");
    ::fixy::FixedArray<View<float const>, 2> const runs{View<float const>{run_view}, View<float const>{other.view()}};
    View<View<float const> const> const both{runs.view()};
    using ::foundation::core::RunsError;
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[sums-write-block](stale-borrow): the sums write the block that a run reads, and the overlap check judges it")
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(sum_runs_into(buffer, both, 2, kCount), RunsError::PartialOverlap));
    CRUCIBLE_TEST_ASSERT(kTest, is_refused_with(sum_runs_into(buffer, both, 0, kCount), RunsError::PartialOverlap));
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    for (std::size_t position = 0; position < kCount + 2; ++position) {
        CRUCIBLE_TEST_ASSERT(
            kTest,
            same_bits(*buffer.view().get(position).expect("a test reads an element at or past the count of its View"),
                      *before.view().get(position).expect("a test reads an element at or past the count of its View")));
    }
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[sum-runs-refuses-partial-overlap](stale-borrow): the sums write the block that a run reads, and the overlap check judges it")
    CRUCIBLE_TEST_ASSERT(kTest, sum_runs_into(buffer, both, 1, kCount).is_ok());
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    for (std::size_t offset = 0; offset < kCount; ++offset) {
        float const expected =
            *before.view().get(1 + offset).expect("a test reads an element at or past the count of its View")
            + *other.view().get(offset).expect("a test reads an element at or past the count of its View");
        CRUCIBLE_TEST_ASSERT(
            kTest, same_bits(*run_view.get(offset).expect("a test reads an element at or past the count of its View"),
                             expected));
    }
}

// ── The canonical NaN ───────────────────────────────────────────────────

using ::crucible::test::float_bits;
using ::crucible::test::output_bits;

// Each form of the tree sum of part gives the output bits of the naive tree.
template <class T>
void check_sum_outputs(View<T const> part) noexcept {
    auto const expected = output_bits(naive_tree(part));
    CRUCIBLE_TEST_ASSERT(kTest, float_bits(::foundation::core::sum_by_tree(part)) == expected);
    CRUCIBLE_TEST_ASSERT(kTest, float_bits(::foundation::core::sum_by_tree_in_lanes<2>(part)) == expected);
    CRUCIBLE_TEST_ASSERT(kTest, float_bits(::foundation::core::sum_by_tree_in_lanes<4>(part)) == expected);
    CRUCIBLE_TEST_ASSERT(kTest, float_bits(::foundation::core::sum_by_tree_in_lanes<8>(part)) == expected);
    CRUCIBLE_TEST_ASSERT(kTest, float_bits(::foundation::core::sum_by_tree_in_lanes<16>(part)) == expected);
}

// The short runs whose sum is a NaN with other bits on x86 without the rule:
// +inf plus -inf, which gives 0xFFC00000, a NaN with a payload, a signaling
// NaN alone, and a NaN with its sign bit set.  An infinity that is not a NaN
// keeps its bits.
template <class T, class Word>
void check_short_runs(Word infinity, Word sign, Word quiet) noexcept {
    ::fixy::FixedArray<T, 2> const infinities{::fixy::bit_cast<T>(infinity), ::fixy::bit_cast<T>(sign | infinity)};
    ::fixy::FixedArray<T, 2> const payload{::fixy::bit_cast<T>(quiet | Word{0x12345}), T{1}};
    ::fixy::FixedArray<T, 1> const signaling{::fixy::bit_cast<T>(infinity | Word{1})};
    ::fixy::FixedArray<T, 2> const negative{::fixy::bit_cast<T>(sign | quiet), T{2}};
    ::fixy::FixedArray<T, 2> const infinite{::fixy::bit_cast<T>(infinity), T{1}};
    check_sum_outputs(View<T const>{infinities.view()});
    check_sum_outputs(View<T const>{payload.view()});
    check_sum_outputs(View<T const>{signaling.view()});
    check_sum_outputs(View<T const>{negative.view()});
    check_sum_outputs(View<T const>{infinite.view()});
    CRUCIBLE_TEST_ASSERT(kTest,
                         float_bits(::foundation::core::sum_by_tree(View<T const>{infinite.view()})) == infinity);
}

// Each output of a sum form that is a NaN is the canonical NaN, and each
// other output keeps the bits of its adds: the tree sums for each count of
// lanes, the segments, the grains and the sum of runs.
void test_nan_outputs_are_canonical() {
    check_short_runs<float>(std::uint32_t{0x7F800000u}, std::uint32_t{0x80000000u}, std::uint32_t{0x7FC00000u});
    check_short_runs<double>(std::uint64_t{0x7FF0000000000000u}, std::uint64_t{0x8000000000000000u},
                             std::uint64_t{0x7FF8000000000000u});
    CRUCIBLE_TEST_ASSERT(kTest,
                         float_bits(::foundation::core::quiet_nan_of<float>) == ::crucible::test::kCanonicalFloatNan);
    HeapArray<float> run = draw_floats(4099, 0x7E570030u);
    run = with_mut(std::move(run), [](auto cells) noexcept { ::crucible::test::put_specials(cells, 0x7E570031u); });
    HeapArray<double> wide = draw_doubles(1000, 0x7E570032u);
    wide = with_mut(std::move(wide), [](auto cells) noexcept { ::crucible::test::put_specials(cells, 0x7E570033u); });
    View<float const> const all{run.view()};
    for_each_count(all.size(), [&](std::size_t count) noexcept {
        if (count == 0) return;
        check_sum_outputs(all.window(0, count).expect("the part fits the run"));
    });
    View<double const> const all_wide{wide.view()};
    for (std::size_t count = 1; count <= all_wide.size(); count += 7) {
        check_sum_outputs(all_wide.window(0, count).expect("the part fits the run"));
    }
    ::fixy::FixedArray<std::size_t, 8> const offsets{0, 1, 2, 17, 64, 300, 1100, 4099};
    HeapArray<float> sums = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::constant<std::size_t{7}>(), 0.0f);
    sums = with_mut(std::move(sums), [&](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::sum_segments_by_tree(
                                        all, View<std::size_t const>{offsets.view()}, std::move(out))
                                        .is_ok());
    });
    for (std::size_t segment = 0; segment < 7; ++segment) {
        std::size_t const start =
            *offsets.get(segment).expect("a test reads an element at or past the count of its array");
        std::size_t const end =
            *offsets.get(segment + 1).expect("a test reads an element at or past the count of its array");
        float const expected = naive_tree(all.window(start, end - start).expect("the segment fits the run"));
        CRUCIBLE_TEST_ASSERT(kTest, float_bits(*sums.view().get(segment).expect(
                                        "a test reads an element at or past the count of its View"))
                                        == output_bits(expected));
    }
    std::size_t const grains = ::foundation::core::count_tree_grains<16>(all.size());
    HeapArray<float> partials = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(grains, "the count of the test fits a layout"),
        0.0f);
    partials = with_mut(std::move(partials), [&](auto out) noexcept {
        ::foundation::core::sum_grains_by_tree(
            ::foundation::core::mint_grain_range<16>(all, ::foundation::core::GrainId{0}, std::move(out))
                .expect("each grain of the run"));
    });
    for (std::size_t grain = 0; grain < grains; ++grain) {
        std::size_t const start = grain * 16;
        std::size_t const size = all.size() - start < 16 ? all.size() - start : 16;
        float const expected = naive_tree(all.window(start, size).expect("the grain fits the run"));
        CRUCIBLE_TEST_ASSERT(kTest, float_bits(*partials.view().get(grain).expect(
                                        "a test reads an element at or past the count of its View"))
                                        == output_bits(expected));
    }
    ::fixy::FixedArray<View<float const>, 3> const runs{all.window(0, 1000).expect("a run fits"),
                                                        all.window(1000, 1000).expect("a run fits"),
                                                        all.window(2000, 1000).expect("a run fits")};
    HeapArray<float> run_sums = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::constant<std::size_t{1000}>(), 0.0f);
    run_sums = with_mut(std::move(run_sums), [&](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(
            kTest,
            ::foundation::core::sum_runs_by_tree(View<View<float const> const>{runs.view()}, std::move(out)).is_ok());
    });
    for (std::size_t offset = 0; offset < 1000; ++offset) {
        float const pair = *all.get(offset).expect("a test reads an element at or past the count of its View")
                         + *all.get(1000 + offset).expect("a test reads an element at or past the count of its View");
        float const expected =
            pair + *all.get(2000 + offset).expect("a test reads an element at or past the count of its View");
        CRUCIBLE_TEST_ASSERT(kTest, float_bits(*run_sums.view().get(offset).expect(
                                        "a test reads an element at or past the count of its View"))
                                        == output_bits(expected));
    }
}

// The answer of a mint of a range of grains that a test expects: a range, or
// one error.
enum class MintAnswer : std::uint8_t {
    Range = 0,
    RangePastGrains = 1,
    OutputCountMismatch = 2,
    RunCountMismatch = 3,
    PartialOverlap = 4,
};

// The answer of one error of a mint.
[[nodiscard]] constexpr MintAnswer answer_of(::foundation::core::GrainError error) noexcept {
    switch (error) {
        case ::foundation::core::GrainError::RangePastGrains:
            return MintAnswer::RangePastGrains;
        case ::foundation::core::GrainError::OutputCountMismatch:
            return MintAnswer::OutputCountMismatch;
        case ::foundation::core::GrainError::RunCountMismatch:
            return MintAnswer::RunCountMismatch;
        case ::foundation::core::GrainError::PartialOverlap:
            return MintAnswer::PartialOverlap;
        // Only a loop of waiting ranges gives this error, and no mint does.
        case ::foundation::core::GrainError::FewerGrainsThanRanges:
        default:
            return MintAnswer::Range;
    }
}

// True when mint, given an output of outputs floats, gives the answer
// expected.
template <class Mint>
[[nodiscard]] bool mint_gives(std::size_t outputs, Mint const& mint, MintAnswer expected) noexcept {
    HeapArray<float> out = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(outputs, "the count of the test fits a layout"),
        0.0f);
    bool is_expected = false;
    out = with_mut(std::move(out), [&mint, expected, &is_expected](auto run) noexcept {
        auto const result = mint(std::move(run));
        bool const is_error = result.is_err_and(
            [expected](::foundation::core::GrainError const& error) noexcept { return answer_of(error) == expected; });
        is_expected = expected == MintAnswer::Range ? result.is_ok() : is_error;
    });
    return is_expected;
}

// Each mint of a range of grains checks the range one time and gives each
// GrainError: a range past the grains of its run, an output of another
// count, and two runs of different counts.  A run of 37 elements holds the 5
// grains of 8, and grains 3 and 4 hold 13 elements.
void test_grain_ranges_give_their_errors() {
    namespace core = ::foundation::core;
    using core::GrainId;
    HeapArray<float> const elements = draw_floats(37, 0x7E57000Au);
    View<float const> const run{elements.view()};
    View<float const> const shorter = run.window(0, 36).expect("the part fits the run");
    View<float const> const carries = run.window(0, 2).expect("the part fits the run");
    MintAnswer const is_range = MintAnswer::Range;
    MintAnswer const past = MintAnswer::RangePastGrains;
    MintAnswer const output = MintAnswer::OutputCountMismatch;
    MintAnswer const runs = MintAnswer::RunCountMismatch;
    auto const sum_from = [run](std::size_t first) noexcept {
        return
            [run, first](auto out) noexcept { return core::mint_grain_range<8>(run, GrainId{first}, std::move(out)); };
    };
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(2, sum_from(3), is_range));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(2, sum_from(4), past));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(0, sum_from(5), is_range));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(0, sum_from(6), past));
    auto const product_of = [run](View<float const> right, std::size_t first) noexcept {
        return [run, right, first](auto out) noexcept {
            return core::mint_product_grain_range<8>(run, right, GrainId{first}, std::move(out));
        };
    };
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(5, product_of(run, 0), is_range));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(5, product_of(shorter, 0), runs));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(3, product_of(run, 3), past));
    auto const scan_from = [run](View<float const> carried, std::size_t first) noexcept {
        return [run, carried, first](auto out) noexcept {
            return core::mint_scan_grain_range<8>(run, GrainId{first}, core::side_as<core::side::Carries>(carried),
                                                  std::move(out));
        };
    };
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(13, scan_from(carries, 3), is_range));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(12, scan_from(carries, 3), output));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(16, scan_from(carries, 3), output));
    CRUCIBLE_TEST_ASSERT(kTest, mint_gives(5, scan_from(carries, 4), past));
    ::fixy::check::pass(kTest, "test_core_reduce: each mint of a range of grains gives each of its errors\n");
}

// True when the mint of a scan range gives the answer expected, for the grains
// [first, first + count) of 8 of a run of 37 floats and an output that is the
// part of the same run from the element at shift.  The grains 0 to 3 hold 8
// elements each, and grain 4 holds 5.
[[nodiscard]] bool scan_in_place_gives(std::size_t first, std::size_t count, std::size_t shift,
                                       MintAnswer expected) noexcept {
    namespace core = ::foundation::core;
    std::size_t const end = (first + count) * 8 < 37 ? (first + count) * 8 : 37;
    std::size_t const elements = end > first * 8 ? end - first * 8 : 0;
    HeapArray<float> const carries = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        0.0f);
    HeapArray<float> storage = draw_floats(37, 0x7E57000Bu);
    bool is_expected = false;
    storage =
        with_mut(std::move(storage), [first, shift, elements, expected, &carries, &is_expected](auto whole) noexcept {
            View<float const> const run{whole.view()};
            auto [head, rest] = core::split_at(std::move(whole), shift).expect("the shift fits the run");
            static_cast<void>(head);
            auto [out, tail] = core::split_at(std::move(rest), elements).expect("the output fits the run");
            static_cast<void>(tail);
            auto const result = core::mint_scan_grain_range<8>(
                run, core::GrainId{first}, core::side_as<core::side::Carries>(View<float const>{carries.view()}),
                std::move(out));
            bool const is_error = result.is_err_and(
                [expected](core::GrainError const& error) noexcept { return answer_of(error) == expected; });
            is_expected = expected == MintAnswer::Range ? result.is_ok() : is_error;
        });
    return is_expected;
}

// A scan range permits an output that is the run of the elements of its
// grains, or that shares none of them, and refuses each other share with
// PartialOverlap: the scan of a grain would read an input that it wrote.
void test_scan_range_refuses_a_partial_overlap() {
    MintAnswer const is_range = MintAnswer::Range;
    MintAnswer const overlap = MintAnswer::PartialOverlap;
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(0, 4, 0, is_range));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(0, 4, 1, overlap));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(0, 4, 5, overlap));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(3, 2, 24, is_range));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(3, 2, 23, overlap));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(3, 2, 0, is_range));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(1, 1, 16, is_range));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(1, 1, 15, overlap));
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_gives(5, 0, 37, is_range));
    ::fixy::check::pass(kTest, "test_core_reduce: a scan range refuses an output at a shift of its elements\n");
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& /*test*/, PropertyPlan const& plan) {
    test_sum_by_tree_agrees_with_the_naive_tree();
    test_sum_by_tree_of_doubles_agrees_with_the_naive_tree();
    test_value_names_an_object_of_the_caller();
    test_left_fold_differs_from_the_tree();
    test_grains_split_the_tree_at_its_nodes();
    test_grains_in_drawn_orders_split_the_tree_at_its_nodes(plan);
    test_generic_grains_keep_the_order_of_operands();
    test_error_stays_inside_the_bound();
    test_sum_of_runs_takes_the_tree_of_the_runs();
    test_segments_take_the_tree_of_their_window();
    test_checked_segments_split_with_their_facts(plan);
    test_nan_outputs_are_canonical();
    test_sum_of_runs_refuses_a_partial_overlap();
    test_grain_ranges_give_their_errors();
    test_scan_range_refuses_a_partial_overlap();
    ::fixy::check::pass(kTest, "test_core_reduce: all tests passed\n");
    return 0;
}
