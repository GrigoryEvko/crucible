// Tests of foundation/core/Scan.h: the sum scans against a naive fold of the
// blocks of the stated order, the scan in place and its door against the scan
// of two runs, the split into grains for
// 1, 2, 4, 8 and 64 shards in drawn orders, the error bound, and the plan of
// larger scans.  The data of each run is a fixed Philox stream.  The orders
// of the grains and the leaves of the plans run as properties of
// fixy/check/Property.h, which shrink a failure to a small change of the
// plain order or to a short scan.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/core/Scan.h>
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

[[nodiscard]] ::foundation::effects::Alloc test_alloc() noexcept {
    return ::foundation::effects::testing::test().alloc;
}

[[nodiscard]] float draw_float(::crucible::test::PhiloxStream& stream) noexcept {
    std::uint64_t const bits = stream.next_wide();
    auto const mantissa = static_cast<std::uint32_t>(bits & 0x7FFFFFu);
    auto const exponent = static_cast<std::uint32_t>(127 + (bits >> 23) % 24 - 12);
    auto const sign = static_cast<std::uint32_t>((bits >> 40) & 1u);
    return ::fixy::bit_cast<float>((sign << 31) | (exponent << 23) | mantissa);
}

[[nodiscard]] HeapArray<float> draw_floats(std::size_t count, std::uint64_t seed) noexcept {
    ::crucible::test::PhiloxStream stream{seed};
    return ::foundation::core::mint_heap_array_with<float>(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        [&stream](std::size_t) noexcept { return draw_float(stream); });
}

[[nodiscard]] HeapArray<float> zeros(std::size_t count) noexcept {
    return ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        0.0f);
}

[[nodiscard]] bool same_bits(float left, float right) noexcept {
    return ::fixy::bit_cast<std::uint32_t>(left) == ::fixy::bit_cast<std::uint32_t>(right);
}

// True when the two runs of floats or of doubles hold one count and the same
// bits at each position.
template <class T>
[[nodiscard]] bool same_runs(View<T const> left, View<T const> right) noexcept {
    if (left.size() != right.size()) return false;
    for (auto const [first, second] : left.walk().try_zip(right.walk()).expect("the two runs have one count")) {
        if (::crucible::test::float_bits(*first) != ::crucible::test::float_bits(*second)) return false;
    }
    return true;
}

// Runs scan on the ViewMut of the count first elements of owner, through a
// frame of the owner and a split of its ViewMut.  True when the Result of the
// scan holds a value.
template <class Owner, class Scan>
[[nodiscard]] bool scan_into(Owner& owner, std::size_t count, Scan scan) noexcept {
    auto [is_ok, back] = ::foundation::core::with_mut(std::move(owner), [&](auto whole) noexcept {
        auto [part, rest] = ::foundation::core::split_at(std::move(whole), count).expect("the part fits the owner");
        static_cast<void>(rest.size());
        return scan(std::move(part)).is_ok();
    });
    owner = std::move(back);
    return is_ok;
}

// Runs write on the ViewMut of the count elements from offset of owner,
// through a frame of the owner and two splits of its ViewMut.
template <class Owner, class Write>
void write_window(Owner& owner, std::size_t offset, std::size_t count, Write write) noexcept {
    owner = ::foundation::core::with_mut(std::move(owner), [offset, count, write](auto whole) noexcept {
        auto [low, rest] = ::foundation::core::split_at(std::move(whole), offset).expect("the offset fits the owner");
        auto [window, high] = ::foundation::core::split_at(std::move(rest), count).expect("the window fits the owner");
        static_cast<void>(low.size() + high.size());
        write(std::move(window));
    });
}

// The naive form of the order: the blocks of k from the largest, each a tree
// sum, folded from the left.  The prefix of no element is +0.
[[nodiscard]] float naive_prefix(View<float const> run, std::size_t position) noexcept {
    float fold = 0.0f;
    bool has_block = false;
    std::size_t start = 0;
    for (std::size_t block = std::size_t{1} << 62; block > 0; block /= 2) {
        if ((position & block) == 0) continue;
        float const sum = ::foundation::core::sum_by_tree(run.window(start, block).expect("the block fits the run"));
        fold = has_block ? fold + sum : sum;
        has_block = true;
        start += block;
    }
    return fold;
}

// Each output of the two sum scans is the naive fold of the order, for each
// count to 300 and for the counts around 1024, 2048 and 4096.
void test_sum_scans_agree_with_the_naive_fold() {
    HeapArray<float> const run = draw_floats(4200, 0x5CA40001u);
    View<float const> const all{run.view()};
    HeapArray<float> inclusive = zeros(4200);
    HeapArray<float> exclusive = zeros(4200);
    ::fixy::FixedArray<std::size_t, 6> const long_counts{1023, 1025, 2047, 2049, 4095, 4097};
    auto const check_count = [&](std::size_t count) noexcept {
        View<float const> const part = all.window(0, count).expect("the part fits the run");
        View<float const> const inclusive_part =
            View<float const>{inclusive.view()}.window(0, count).expect("the part fits");
        View<float const> const exclusive_part =
            View<float const>{exclusive.view()}.window(0, count).expect("the part fits");
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(inclusive, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(exclusive, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums(part, std::move(out));
                             }));
        for (std::size_t position = 0; position < count; ++position) {
            float const prefix = naive_prefix(part, position);
            float const value = *part.get(position).expect("a test reads an element at or past the count of its View");
            float const inclusive_value = position == 0 ? value : prefix + value;
            CRUCIBLE_TEST_ASSERT(kTest, same_bits(*exclusive_part.get(position).expect(
                                                      "a test reads an element at or past the count of its View"),
                                                  prefix));
            CRUCIBLE_TEST_ASSERT(kTest, same_bits(*inclusive_part.get(position).expect(
                                                      "a test reads an element at or past the count of its View"),
                                                  inclusive_value));
        }
    };
    for (std::size_t count = 0; count <= 300; ++count) {
        check_count(count);
    }
    for (std::size_t const count : long_counts) {
        check_count(count);
    }
}

// The sum scans with 2, 4, 8, 16 and 32 lanes give the bits of the generic
// recursion with an add, for each count to 600 and the counts around each
// power of two to 2^14.
void test_sum_scan_lanes_agree_with_the_recursion() {
    HeapArray<float> const run = draw_floats((std::size_t{1} << 14) + 17, 0x5CA40007u);
    View<float const> const all{run.view()};
    HeapArray<float> expected = zeros(run.size());
    HeapArray<float> got = zeros(run.size());
    auto const add = [](float const& left, float const& right) noexcept { return left + right; };
    auto const check_count = [&](std::size_t count) noexcept {
        View<float const> const part = all.window(0, count).expect("the part fits the run");
        View<float const> const want_view = View<float const>{expected.view()}.window(0, count).expect("the part fits");
        View<float const> const out_view = View<float const>{got.view()}.window(0, count).expect("the part fits");
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(expected, count, [&](auto want) noexcept {
                                 return ::foundation::core::scan_inclusive(part, std::move(want), add);
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<2>(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<4>(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<8>(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<16>(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<32>(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(expected, count, [&](auto want) noexcept {
                                 return ::foundation::core::scan_exclusive(part, std::move(want), 0.0f, add);
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums_in_lanes<2>(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums_in_lanes<16>(part, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, out_view));
    };
    for (std::size_t count = 0; count <= 600; ++count) {
        check_count(count);
    }
    for (std::size_t power = 1024; power <= std::size_t{1} << 14; power *= 2) {
        for (std::size_t count = power - 17; count <= power + 17; ++count) {
            check_count(count);
        }
    }
}

// The kinds of a run of zeros: each element +0, each element -0, the two in
// turn, and pairs of a value and its negation, which cancel to +0.
enum class ZeroRun : std::uint8_t {
    Positive = 0,
    Negative = 1,
    Alternating = 2,
    Cancelling = 3,
};

[[nodiscard]] HeapArray<float> zero_run(ZeroRun kind, std::size_t count, std::uint64_t seed) noexcept {
    ::crucible::test::PhiloxStream stream{seed};
    float last = 0.0f;
    return ::foundation::core::mint_heap_array_with<float>(
        test_alloc(), ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        [kind, &stream, &last](std::size_t position) noexcept {
            switch (kind) {
                case ZeroRun::Positive:
                    return 0.0f;
                case ZeroRun::Negative:
                    return -0.0f;
                case ZeroRun::Alternating:
                    return position % 2 == 0 ? 0.0f : -0.0f;
                case ZeroRun::Cancelling:
                default:
                    last = position % 2 == 0 ? draw_float(stream) : -last;
                    return last;
            }
        });
}

// The -0 that a sum scan in lanes adds for an absent term keeps the bits of
// each zero: each count of lanes gives the bits of the recursion on runs of
// zeros of each sign and on pairs that cancel.
void test_sum_scan_lanes_keep_the_sign_of_zero() {
    auto const add = [](float const& left, float const& right) noexcept { return left + right; };
    ::fixy::FixedArray<ZeroRun, 4> const kinds{ZeroRun::Positive, ZeroRun::Negative, ZeroRun::Alternating,
                                               ZeroRun::Cancelling};
    ::fixy::FixedArray<std::size_t, 8> const counts{0, 1, 2, 17, 100, 1023, 1024, 1025};
    for (ZeroRun const kind : kinds) {
        for (std::size_t const count : counts) {
            HeapArray<float> const run = zero_run(kind, count, 0x5CA40008u + count);
            View<float const> const in{run.view()};
            HeapArray<float> want = zeros(count);
            HeapArray<float> got = zeros(count);
            View<float const> const want_view{want.view()};
            View<float const> const got_view{got.view()};
            CRUCIBLE_TEST_ASSERT(kTest, scan_into(want, count, [&](auto out) noexcept {
                                     return ::foundation::core::scan_inclusive(in, std::move(out), add);
                                 }));
            CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                     return ::foundation::core::scan_inclusive_sums_in_lanes<4>(in, std::move(out));
                                 }));
            CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, got_view));
            CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                     return ::foundation::core::scan_inclusive_sums_in_lanes<16>(in, std::move(out));
                                 }));
            CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, got_view));
            CRUCIBLE_TEST_ASSERT(kTest, scan_into(want, count, [&](auto out) noexcept {
                                     return ::foundation::core::scan_exclusive(in, std::move(out), 0.0f, add);
                                 }));
            CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                     return ::foundation::core::scan_exclusive_sums_in_lanes<8>(in, std::move(out));
                                 }));
            CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, got_view));
            CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                     return ::foundation::core::scan_exclusive_sums(in, std::move(out));
                                 }));
            CRUCIBLE_TEST_ASSERT(kTest, same_runs(want_view, got_view));
            if (count == 0) continue;
            float const tree = ::foundation::core::reduce_by_tree(in, add).expect("the run has elements");
            CRUCIBLE_TEST_ASSERT(kTest, same_bits(::foundation::core::sum_by_tree(in), tree));
            CRUCIBLE_TEST_ASSERT(kTest, same_bits(::foundation::core::sum_by_tree_in_lanes<16>(in), tree));
        }
    }
}

// A scan in place gives the bits of a scan into a second View, and a scan of
// a longer run gives the same bits at each position of the shorter one.
void test_scan_in_place_and_under_append() {
    HeapArray<float> const run = draw_floats(3000, 0x5CA40002u);
    View<float const> const all{run.view()};
    HeapArray<float> out = zeros(3000);
    CRUCIBLE_TEST_ASSERT(kTest, scan_into(out, 3000, [&](auto part) noexcept {
                             return ::foundation::core::scan_inclusive_sums(all, std::move(part));
                         }));
    HeapArray<float> in_place = ::foundation::core::mint_heap_array_copy<float>(test_alloc(), all);
    in_place = ::foundation::core::with_mut(std::move(in_place), [](auto whole) noexcept {
        View<float const> const in{whole.view()};
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::scan_inclusive_sums(in, std::move(whole)).is_ok());
    });
    CRUCIBLE_TEST_ASSERT(kTest, same_runs(View<float const>{out.view()}, View<float const>{in_place.view()}));
    HeapArray<float> shorter = zeros(1777);
    CRUCIBLE_TEST_ASSERT(kTest, scan_into(shorter, 1777, [&](auto part) noexcept {
                             return ::foundation::core::scan_inclusive_sums(all.window(0, 1777).expect("the part fits"),
                                                                            std::move(part));
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, same_runs(View<float const>{shorter.view()},
                                          View<float const>{out.view()}.window(0, 1777).expect("the part fits")));
}

// True when the exclusive sum scan of part in place gives the bits of
// scan_exclusive_sums of part into a second run, and of scan_exclusive_sums
// with the View of the run of its output as its input.
template <class T>
[[nodiscard]] bool is_in_place_scan_of_two_runs(View<T const> const part) noexcept {
    std::size_t const count = part.size();
    HeapArray<T> two_runs = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<T>::expect_fits(count, "the count of the test fits a layout"), T{});
    bool const is_scanned = scan_into(two_runs, count, [&part](auto out) noexcept {
        return ::foundation::core::scan_exclusive_sums(part, std::move(out));
    });
    auto [is_aliased_scanned, aliased] = ::foundation::core::with_mut(
        ::foundation::core::mint_heap_array_copy<T>(test_alloc(), part), [](auto whole) noexcept {
            View<T const> const in{whole.view()};
            return ::foundation::core::scan_exclusive_sums(in, std::move(whole)).is_ok();
        });
    HeapArray<T> const in_place = ::foundation::core::with_mut(
        ::foundation::core::mint_heap_array_copy<T>(test_alloc(), part),
        [](auto whole) noexcept { ::foundation::core::scan_exclusive_sums_in_place(std::move(whole)); });
    View<T const> const got{in_place.view()};
    return is_scanned && is_aliased_scanned && same_runs(got, View<T const>{two_runs.view()})
        && same_runs(got, View<T const>{aliased.view()});
}

// The exclusive sum scan in place gives the bits of the scan of two runs: for
// the counts to 3, around a vector of 8 and of 16 lanes, around a block of 64
// elements and around a grain of the parallel forms, on drawn floats with the
// special values, on the same values as doubles, and on runs of zeros of each
// sign.
void test_exclusive_scan_in_place_gives_the_bits_of_two_runs() {
    constexpr std::size_t kParallelGrain = std::size_t{1} << 14;
    HeapArray<float> run = draw_floats(kParallelGrain + 1, 0x5CA4000Bu);
    run = ::foundation::core::with_mut(std::move(run),
                                       [](auto cells) noexcept { ::crucible::test::put_specials(cells, 0x5CA4000Cu); });
    View<float const> const all{run.view()};
    HeapArray<double> const wide = ::foundation::core::mint_heap_array_with<double>(
        test_alloc(),
        ::foundation::core::HeapCount<double>::expect_fits(all.size(), "the count of the test fits a layout"),
        [all](std::size_t position) noexcept {
            return static_cast<double>(*all.get(position).expect("the position is in the run"));
        });
    View<double const> const wide_all{wide.view()};
    auto const check_count = [all, wide_all](std::size_t count) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, is_in_place_scan_of_two_runs(all.window(0, count).expect("the part fits")));
        CRUCIBLE_TEST_ASSERT(kTest, is_in_place_scan_of_two_runs(wide_all.window(0, count).expect("the part fits")));
    };
    ::fixy::FixedArray<std::size_t, 17> const counts{0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 100};
    ::fixy::FixedArray<std::size_t, 3> const grain_counts{kParallelGrain - 1, kParallelGrain, kParallelGrain + 1};
    for (std::size_t const count : counts) {
        check_count(count);
    }
    for (std::size_t const count : grain_counts) {
        check_count(count);
    }
    ::fixy::FixedArray<ZeroRun, 4> const kinds{ZeroRun::Positive, ZeroRun::Negative, ZeroRun::Alternating,
                                               ZeroRun::Cancelling};
    for (ZeroRun const kind : kinds) {
        for (std::size_t const count : ::fixy::FixedArray<std::size_t, 6>{0, 1, 2, 17, 1024, 1025}) {
            HeapArray<float> const zeros_of_kind = zero_run(kind, count, 0x5CA4000Du + count);
            CRUCIBLE_TEST_ASSERT(kTest, is_in_place_scan_of_two_runs(View<float const>{zeros_of_kind.view()}));
        }
    }
}

// The positions 0 to count - 1 in their order.
[[nodiscard]] HeapArray<std::size_t> build_plain_order(std::size_t count) noexcept {
    return ::foundation::core::mint_heap_array_with<std::size_t>(
        test_alloc(),
        ::foundation::core::HeapCount<std::size_t>::expect_fits(count, "the count of the test fits a layout"),
        [](std::size_t index) noexcept { return index; });
}

// The plain order of each count, one closure type for each caller.
constexpr auto kPlainOrder = [](std::size_t count) noexcept { return build_plain_order(count); };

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
    order = ::foundation::core::with_mut(std::move(order), [&others, count](auto slots) noexcept {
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

[[nodiscard]] std::size_t shard_start(std::size_t total, std::size_t shards, std::size_t shard) noexcept {
    std::size_t const smaller = total / shards;
    std::size_t const larger = total % shards;
    return shard * smaller + (shard < larger ? shard : larger);
}

// The orders of a parallel scan: the order of the tree sums of the grains,
// the order of the shards, and for each shard the order of the offsets of
// its grains, at the positions of its grains.
struct ScanOrders {
    HeapArray<std::size_t> sums{};
    HeapArray<std::size_t> shards{};
    HeapArray<std::size_t> grains{};
};

// The orders of a parallel scan of grains in shards, from order_of, which
// gives an order of the positions 0 to count - 1 for a count.
template <class OrderOf>
[[nodiscard]] ScanOrders build_orders(std::size_t grains, std::size_t shards, OrderOf order_of) noexcept {
    ScanOrders orders{};
    orders.sums = order_of(grains);
    orders.shards = order_of(shards);
    orders.grains = ::foundation::core::mint_heap_array(
        test_alloc(),
        ::foundation::core::HeapCount<std::size_t>::expect_fits(grains, "the count of the test fits a layout"),
        std::size_t{0});
    for (std::size_t shard = 0; shard < shards; ++shard) {
        std::size_t const first = shard_start(grains, shards, shard);
        HeapArray<std::size_t> const local = order_of(shard_start(grains, shards, shard + 1) - first);
        orders.grains = ::foundation::core::with_mut(std::move(orders.grains), [&local, first](auto slots) noexcept {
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

// The form of the scan of the grains: the generic form with an add, or the
// sum form with SIMD lanes.
enum class GrainForm : std::uint8_t {
    Generic = 0,
    Sum = 1,
};

// The orders of a parallel scan of the run in grains of Grain, from order_of.
template <std::size_t Grain, class OrderOf>
[[nodiscard]] ScanOrders build_grain_orders(View<float const> run, std::size_t shards, OrderOf order_of) noexcept {
    return build_orders(::foundation::core::count_tree_grains<Grain>(run.size()), shards, order_of);
}

// The three phases of a parallel scan, with shards shards in the orders: the
// tree sums of the grains, their exclusive scan, and the scan of each grain
// with its carry.  The orders come from build_grain_orders of the same run
// and Grain.
template <std::size_t Grain>
[[nodiscard]] HeapArray<float> scan_by_shards(View<float const> run, ::foundation::core::ScanKind kind,
                                              std::size_t shards, ScanOrders const& orders,
                                              GrainForm form = GrainForm::Generic) noexcept {
    std::size_t const grains = ::foundation::core::count_tree_grains<Grain>(run.size());
    View<std::size_t const> const grain_orders{orders.grains.view()};
    HeapArray<float> carries = zeros(grains);
    View<float const> const carry_slots{carries.view()};
    for (std::size_t const grain : orders.sums) {
        write_window(carries, grain, 1, [run, grain](auto slot) noexcept {
            ::foundation::core::sum_grains_by_tree(
                ::foundation::core::mint_grain_range<Grain>(run, ::foundation::core::GrainId{grain}, std::move(slot))
                    .expect("a grain of the run"));
        });
    }
    carries = ::foundation::core::with_mut(std::move(carries), [](auto whole) noexcept {
        ::foundation::core::scan_exclusive_sums_in_place(std::move(whole));
    });
    HeapArray<float> out = zeros(run.size());
    auto const add = [](float const& left, float const& right) noexcept { return left + right; };
    for (std::size_t const shard : orders.shards) {
        std::size_t const first = shard_start(grains, shards, shard);
        std::size_t const count = shard_start(grains, shards, shard + 1) - first;
        for (std::size_t const offset : grain_orders.window(first, count).expect("the grains of the shard")) {
            std::size_t const grain = first + offset;
            View<float const> const carry = carry_slots.window(grain, 1).expect("the carry fits");
            std::size_t const start = grain * Grain;
            std::size_t const size = run.size() - start < Grain ? run.size() - start : Grain;
            bool const is_inclusive = kind == ::foundation::core::ScanKind::Inclusive;
            write_window(out, start, size, [run, grain, carry, form, is_inclusive, add](auto part) noexcept {
                namespace core = ::foundation::core;
                auto range = core::mint_scan_grain_range<Grain>(
                                 run, core::GrainId{grain}, core::side_as<core::side::Carries>(carry), std::move(part))
                                 .expect("a grain of the run with its carry");
                if (form == GrainForm::Sum && is_inclusive) {
                    core::scan_inclusive_sum_grains(std::move(range));
                } else if (form == GrainForm::Sum) {
                    core::scan_exclusive_sum_grains(std::move(range));
                } else if (is_inclusive) {
                    core::scan_inclusive_grains(std::move(range), add);
                } else {
                    core::scan_exclusive_grains(std::move(range), 0.0f, add);
                }
            });
        }
    }
    return out;
}

// One split of a parallel scan: the width of its grains, its kind and the
// form of the scan of its grains.
enum class ScanSplit : std::uint8_t {
    inclusive_of_1,
    inclusive_of_16,
    inclusive_of_4096,
    exclusive_of_256,
    inclusive_sums_of_16,
    exclusive_sums_of_4096
};

constexpr ::fixy::FixedArray<ScanSplit, 6> kScanSplits{
    ScanSplit::inclusive_of_1,   ScanSplit::inclusive_of_16,      ScanSplit::inclusive_of_4096,
    ScanSplit::exclusive_of_256, ScanSplit::inclusive_sums_of_16, ScanSplit::exclusive_sums_of_4096};

// The counts of the split tests, and the counts of their shards.
constexpr ::fixy::FixedArray<std::size_t, 9> kSplitCounts{1, 17, 255, 256, 257, 4097, 20000, 32767, 32768};
constexpr ::fixy::FixedArray<std::size_t, 5> kShardCounts{1, 2, 4, 8, 64};

// The scan of the part by the split in shards shards, in the orders that
// order_of gives.
template <class OrderOf>
[[nodiscard]] HeapArray<float> scan_by_split(View<float const> part, ScanSplit split, std::size_t shards,
                                             OrderOf order_of) noexcept {
    using ::foundation::core::ScanKind;
    switch (split) {
        case ScanSplit::inclusive_of_1:
            return scan_by_shards<1>(part, ScanKind::Inclusive, shards, build_grain_orders<1>(part, shards, order_of));
        case ScanSplit::inclusive_of_16:
            return scan_by_shards<16>(part, ScanKind::Inclusive, shards,
                                      build_grain_orders<16>(part, shards, order_of));
        case ScanSplit::inclusive_of_4096:
            return scan_by_shards<4096>(part, ScanKind::Inclusive, shards,
                                        build_grain_orders<4096>(part, shards, order_of));
        case ScanSplit::exclusive_of_256:
            return scan_by_shards<256>(part, ScanKind::Exclusive, shards,
                                       build_grain_orders<256>(part, shards, order_of));
        case ScanSplit::inclusive_sums_of_16:
            return scan_by_shards<16>(part, ScanKind::Inclusive, shards, build_grain_orders<16>(part, shards, order_of),
                                      GrainForm::Sum);
        case ScanSplit::exclusive_sums_of_4096:
            return scan_by_shards<4096>(part, ScanKind::Exclusive, shards,
                                        build_grain_orders<4096>(part, shards, order_of), GrainForm::Sum);
        default:
            // The enumerator draw and the sweep give only a named split.
            ::foundation::core::unreachable();
    }
}

// The inclusive and the exclusive sum scans of a part, the models of each
// split.
struct WholeScans {
    HeapArray<float> inclusive{};
    HeapArray<float> exclusive{};
};

[[nodiscard]] WholeScans scan_whole(View<float const> const part) noexcept {
    WholeScans whole{};
    whole.inclusive = zeros(part.size());
    whole.exclusive = zeros(part.size());
    CRUCIBLE_TEST_ASSERT(kTest, scan_into(whole.inclusive, part.size(), [&part](auto out) noexcept {
                             return ::foundation::core::scan_inclusive_sums(part, std::move(out));
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, scan_into(whole.exclusive, part.size(), [&part](auto out) noexcept {
                             return ::foundation::core::scan_exclusive_sums(part, std::move(out));
                         }));
    return whole;
}

// True when the scan of the split has the bits of the whole scan of its kind.
[[nodiscard]] bool has_the_bits_of_the_whole(WholeScans const& whole, ScanSplit split,
                                             HeapArray<float> const& by_split) noexcept {
    bool const is_exclusive = split == ScanSplit::exclusive_of_256 || split == ScanSplit::exclusive_sums_of_4096;
    View<float const> const model =
        is_exclusive ? View<float const>{whole.exclusive.view()} : View<float const>{whole.inclusive.view()};
    return same_runs(model, View<float const>{by_split.view()});
}

// Each split and each shard count give the bits of the scan of the whole run,
// with the sums, the shards and the grains of each shard in their plain
// order.
void test_grains_give_the_bits_of_the_scan() {
    HeapArray<float> const run = draw_floats(std::size_t{1} << 15, 0x5CA40003u);
    View<float const> const all{run.view()};
    auto const& plain = kPlainOrder;
    for (std::size_t const count : kSplitCounts) {
        View<float const> const part = all.window(0, count).expect("the part fits the run");
        WholeScans const whole = scan_whole(part);
        for (std::size_t const shards : kShardCounts) {
            for (ScanSplit const split : kScanSplits) {
                CRUCIBLE_TEST_ASSERT(
                    kTest, has_the_bits_of_the_whole(whole, split, scan_by_split(part, split, shards, plain)));
            }
        }
    }
}

// A drawn count, shard count and split, with the sums, the shards and the
// grains of each shard in drawn orders, give the bits of the scan of the
// whole run.
void test_grains_in_drawn_orders_give_the_bits_of_the_scan(PropertyPlan const& plan) {
    HeapArray<float> const run = draw_floats(std::size_t{1} << 15, 0x5CA40003u);
    View<float const> const all{run.view()};
    property(kTest, plan, "grains in drawn orders give the bits of the scan", RunCount{256},
             [all](Draw& draw) noexcept {
                 using ::foundation::core::Index;
                 std::size_t const count =
                     kSplitCounts.at(Index<9>::check(draw.integer<std::size_t>(0, 8)).expect("9 counts"));
                 std::size_t const shards =
                     kShardCounts.at(Index<5>::check(draw.integer<std::size_t>(0, 4)).expect("5 shard counts"));
                 ScanSplit const split = draw.enumerator<ScanSplit>();
                 View<float const> const part = all.window(0, count).expect("the part fits the run");
                 auto const drawn = [&draw](std::size_t order_count) noexcept { return draw_order(order_count, draw); };
                 return has_the_bits_of_the_whole(scan_whole(part), split, scan_by_split(part, split, shards, drawn));
             });
}

// The error of each output of the float scan stays inside gamma(d) times the
// sum of the magnitudes of its prefix.  The double scan of the same floats is
// the model of the exact prefix.
void test_scan_error_stays_inside_the_bound() {
    constexpr std::size_t kCount = 20000;
    HeapArray<float> const run = draw_floats(kCount, 0x5CA40005u);
    HeapArray<double> wide = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<double>::constant<kCount>(), 0.0);
    wide = ::foundation::core::with_mut(std::move(wide), [&run](auto cells) noexcept {
        std::size_t position = 0;
        for (float const value : run) {
            auto element = cells.get_mut(position).expect("a test reads an element at or past the count of its View");
            *element = static_cast<double>(value);
            ++position;
        }
    });
    View<double const> const wide_view{wide.view()};
    HeapArray<float> out = zeros(kCount);
    HeapArray<double> exact = ::foundation::core::mint_heap_array(
        test_alloc(), ::foundation::core::HeapCount<double>::constant<kCount>(), 0.0);
    CRUCIBLE_TEST_ASSERT(kTest, scan_into(out, kCount, [&](auto part) noexcept {
                             return ::foundation::core::scan_inclusive_sums(View<float const>{run.view()},
                                                                            std::move(part));
                         }));
    CRUCIBLE_TEST_ASSERT(kTest, scan_into(exact, kCount, [&](auto part) noexcept {
                             return ::foundation::core::scan_inclusive_sums(View<double const>{wide_view},
                                                                            std::move(part));
                         }));
    double absolute_sum = 0.0;
    double const unit = 1.0 / 16777216.0;
    for (std::size_t index = 0; index < kCount; ++index) {
        double const value = *wide_view.get(index).expect("a test reads an element at or past the count of its View");
        absolute_sum += value < 0.0 ? -value : value;
        double const depth = ::foundation::core::count_inclusive_scan_depth(index);
        double const gamma = depth * unit / (1.0 - depth * unit);
        double const computed = static_cast<double>(
            *out.view().get(index).expect("a test reads an element at or past the count of its View"));
        double const model =
            *exact.view().get(index).expect("a test reads an element at or past the count of its View");
        double const error = computed > model ? computed - model : model - computed;
        CRUCIBLE_TEST_ASSERT(kTest, error <= gamma * absolute_sum * (1.0 + 1.0e-6));
    }
}

// True when the plans of the inclusive and the exclusive scan of the leaves
// give the outputs of the scans, for a combine that is neither associative
// nor commutative.
[[nodiscard]] bool plans_agree_with_the_scans(View<std::uint64_t const> const in) noexcept {
    auto const mix = [](std::uint64_t const& left, std::uint64_t const& right) noexcept {
        return ::fixy::rotl(left, 7) * 0x9E3779B97F4A7C15u + (right ^ 0xD1B54A32D192ED03u);
    };
    std::size_t const count = in.size();
    ::fixy::FixedArray<::foundation::core::ScanKind, 2> const kinds{::foundation::core::ScanKind::Inclusive,
                                                                    ::foundation::core::ScanKind::Exclusive};
    bool is_agreed = true;
    for (::foundation::core::ScanKind const kind : kinds) {
        std::size_t const step_count =
            ::foundation::core::count_scan_plan_steps(count, kind).expect("the count is below the limit");
        HeapArray<::foundation::core::TreeStep> steps = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<::foundation::core::TreeStep>::expect_fits(
                step_count, "the count of the test fits a layout"),
            ::foundation::core::TreeStep{});
        HeapArray<::foundation::core::PlanNode> outputs = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<::foundation::core::PlanNode>::expect_fits(
                count, "the count of the test fits a layout"),
            ::foundation::core::PlanNode{});
        bool is_planned = false;
        steps = ::foundation::core::with_mut(std::move(steps), [&](auto step_out) noexcept {
            outputs = ::foundation::core::with_mut(std::move(outputs), [&](auto output_out) noexcept {
                is_planned =
                    ::foundation::core::write_scan_plan(kind, std::move(step_out), std::move(output_out)).is_ok();
            });
        });
        HeapArray<std::uint64_t> scratch =
            ::foundation::core::mint_heap_array(test_alloc(),
                                                ::foundation::core::HeapCount<std::uint64_t>::expect_fits(
                                                    step_count, "the count of the test fits a layout"),
                                                std::uint64_t{0});
        HeapArray<std::uint64_t> from_plan = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<std::uint64_t>::expect_fits(count, "the count of the test fits a layout"),
            std::uint64_t{0});
        HeapArray<std::uint64_t> from_scan = ::foundation::core::mint_heap_array(
            test_alloc(),
            ::foundation::core::HeapCount<std::uint64_t>::expect_fits(count, "the count of the test fits a layout"),
            std::uint64_t{0});
        View<::foundation::core::TreeStep const> const step_view{steps.view()};
        View<::foundation::core::PlanNode const> const output_view{outputs.view()};
        bool is_evaluated = false;
        scratch = ::foundation::core::with_mut(std::move(scratch), [&](auto scratch_out) noexcept {
            from_plan = ::foundation::core::with_mut(std::move(from_plan), [&](auto plan_out) noexcept {
                is_evaluated =
                    ::foundation::core::evaluate_scan_plan(step_view, output_view, in, std::move(scratch_out),
                                                           std::move(plan_out), std::uint64_t{0}, mix)
                        .is_ok();
            });
        });
        bool const is_scanned = scan_into(from_scan, count, [&](auto out) noexcept {
            if (kind == ::foundation::core::ScanKind::Inclusive) {
                return ::foundation::core::scan_inclusive(in, std::move(out), mix);
            }
            return ::foundation::core::scan_exclusive(in, std::move(out), std::uint64_t{0}, mix);
        });
        is_agreed = is_agreed && is_planned && is_evaluated && is_scanned
                 && ::foundation::core::equal(from_plan.view(), from_scan.view());
    }
    return is_agreed;
}

// The counts on each side of a power of two, and a count of no such place,
// with leaves of a fixed rule.
void test_large_plans_agree_with_the_scans() {
    ::fixy::FixedArray<std::size_t, 5> const counts{127, 128, 129, 1000, 4097};
    for (std::size_t const count : counts) {
        HeapArray<std::uint64_t> const leaves = ::foundation::core::mint_heap_array_with<std::uint64_t>(
            test_alloc(),
            ::foundation::core::HeapCount<std::uint64_t>::expect_fits(count, "the count of the test fits a layout"),
            [](std::size_t position) noexcept {
                return (position + 1) * std::uint64_t{0x9E3779B97F4A7C15u} ^ 0xC2B2AE3D27D4EB4Fu;
            });
        CRUCIBLE_TEST_ASSERT(kTest, plans_agree_with_the_scans(View<std::uint64_t const>{leaves.view()}));
    }
}

// A drawn count to 4097 and drawn leaves.  The count is 1 plus a value of a
// drawn count of bits from 0 to 12, so a small count is as frequent as a
// large one, and a failure shrinks to the least count and to zero leaves.
void test_drawn_plans_agree_with_the_scans(PropertyPlan const& plan) {
    property(
        kTest, plan, "the plan of a drawn scan gives the outputs of the scan", RunCount{256}, [](Draw& draw) noexcept {
            std::size_t const width = draw.integer<std::size_t>(0, 12);
            std::size_t const count = 1 + draw.integer<std::size_t>(0, std::size_t{1} << width);
            HeapArray<std::uint64_t> const leaves = ::foundation::core::mint_heap_array_with<std::uint64_t>(
                test_alloc(),
                ::foundation::core::HeapCount<std::uint64_t>::expect_fits(count, "the count of the test fits a layout"),
                [&draw](std::size_t) noexcept { return draw.word(); });
            return plans_agree_with_the_scans(View<std::uint64_t const>{leaves.view()});
        });
}

// ── The canonical NaN ───────────────────────────────────────────────────

// Each output of out has the output bits of the output of want at its
// position: the canonical NaN for a NaN, and the bits of want for each other
// value.
void check_scan_outputs(View<float const> want, View<float const> out) noexcept {
    for (auto const [model, output] : want.walk().try_zip(out.walk()).expect("the two runs have one count")) {
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::float_bits(*output) == ::crucible::test::output_bits(*model));
    }
}

// Each output of a sum scan that is a NaN is the canonical NaN, and each
// other output keeps the bits of the recursion with an add: for each count of
// lanes, for both kinds and for the grains.  A run of one signaling NaN has
// that NaN as its inclusive output without the rule, and a run of +inf and
// -inf gives 0xFFC00000 on x86.
void test_nan_outputs_of_the_scans_are_canonical() {
    HeapArray<float> run = draw_floats(2100, 0x5CA40040u);
    run = ::foundation::core::with_mut(std::move(run), [](auto cells) noexcept {
        ::crucible::test::put_specials(cells, 0x5CA40041u);
        auto first = cells.get_mut(0).expect("a test reads an element at or past the count of its View");
        *first = ::fixy::bit_cast<float>(0x7F800001u);
        auto second = cells.get_mut(1).expect("a test reads an element at or past the count of its View");
        *second = ::fixy::bit_cast<float>(0x7F800000u);
        auto third = cells.get_mut(2).expect("a test reads an element at or past the count of its View");
        *third = ::fixy::bit_cast<float>(0xFF800000u);
    });
    View<float const> const all{run.view()};
    HeapArray<float> expected = zeros(run.size());
    HeapArray<float> got = zeros(run.size());
    auto const add = [](float const& left, float const& right) noexcept { return left + right; };
    auto const check_count = [&](std::size_t count, std::size_t first) noexcept {
        View<float const> const part = all.window(first, count).expect("the part fits the run");
        View<float const> const want_view = View<float const>{expected.view()}.window(0, count).expect("the part fits");
        View<float const> const out_view = View<float const>{got.view()}.window(0, count).expect("the part fits");
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(expected, count, [&](auto want) noexcept {
                                 return ::foundation::core::scan_inclusive(part, std::move(want), add);
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums(part, std::move(out));
                             }));
        check_scan_outputs(want_view, out_view);
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<2>(part, std::move(out));
                             }));
        check_scan_outputs(want_view, out_view);
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<16>(part, std::move(out));
                             }));
        check_scan_outputs(want_view, out_view);
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(expected, count, [&](auto want) noexcept {
                                 return ::foundation::core::scan_exclusive(part, std::move(want), 0.0f, add);
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums(part, std::move(out));
                             }));
        check_scan_outputs(want_view, out_view);
        CRUCIBLE_TEST_ASSERT(kTest, scan_into(got, count, [&](auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums_in_lanes<4>(part, std::move(out));
                             }));
        check_scan_outputs(want_view, out_view);
    };
    for (std::size_t count = 1; count <= 300; ++count) {
        check_count(count, 0);
        check_count(count, 2);
    }
    check_count(2100, 0);
    HeapArray<float> whole = zeros(all.size());
    CRUCIBLE_TEST_ASSERT(kTest, scan_into(whole, all.size(), [&](auto out) noexcept {
                             return ::foundation::core::scan_inclusive_sums(all, std::move(out));
                         }));
    ScanOrders const plain_orders = build_grain_orders<16>(all, 4, kPlainOrder);
    HeapArray<float> const by_grains =
        scan_by_shards<16>(all, ::foundation::core::ScanKind::Inclusive, 4, plain_orders, GrainForm::Sum);
    CRUCIBLE_TEST_ASSERT(kTest, same_runs(View<float const>{whole.view()}, View<float const>{by_grains.view()}));
    CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::float_bits(*whole.view().get(0).expect(
                                    "a test reads an element at or past the count of its View"))
                                    == ::crucible::test::kCanonicalFloatNan);
}

// Where the input of a shifted scan starts: one element before the output,
// or one element after it.
enum class Shift : std::uint8_t {
    InputFirst,
    OutputFirst,
};

// The count of the run of a shifted scan: three blocks of 64 elements and a
// tail, so each count of lanes runs its vector path and its scalar tail.
constexpr std::size_t kShiftedRun = 3 * 64 + 5;

[[nodiscard]] bool is_partial_overlap(
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ScanError> const& result) noexcept {
    return result.err()
        == ::foundation::core::Option<::foundation::core::ScanError>::some(
               ::foundation::core::ScanError::PartialOverlap);
}

// Runs scan over a run of drawn elements, with an input and an output of one
// element less than the run, at the shift.  True when the scan gives
// PartialOverlap, and the run keeps its bits.
template <class Scan>
[[nodiscard]] bool is_shift_refused(Shift shift, Scan scan) noexcept {
    HeapArray<float> const drawn = draw_floats(kShiftedRun, 0x5CA40009u);
    HeapArray<float> run =
        ::foundation::core::mint_heap_array_copy<float>(test_alloc(), View<float const>{drawn.view()});
    std::size_t const in_start = shift == Shift::InputFirst ? 0 : 1;
    auto [is_refused, back] = ::foundation::core::with_mut(std::move(run), [in_start, scan](auto whole) noexcept {
        View<float const> const all{whole.view()};
        View<float const> const in = all.window(in_start, kShiftedRun - 1).expect("the input fits the run");
        auto [low, rest] = ::foundation::core::split_at(std::move(whole), 1 - in_start).expect("the cut fits the run");
        auto [out, high] =
            ::foundation::core::split_at(std::move(rest), kShiftedRun - 1).expect("the cut fits the run");
        static_cast<void>(low.size() + high.size());
        return is_partial_overlap(scan(in, std::move(out)));
    });
    return is_refused && same_runs(View<float const>{back.view()}, View<float const>{drawn.view()});
}

// Each door of a scan gives PartialOverlap for an input that shares some
// elements with its output at a shift of one element, in each direction, and
// writes nothing.  With no check, an input that starts first gives wrong
// outputs, because the scan writes out[k], which is in[k + 1], before it
// reads in[k + 1].
void test_shifted_input_gives_partial_overlap() {
    auto const add = [](float const& left, float const& right) noexcept -> float { return left + right; };
    for (Shift const shift : ::fixy::FixedArray<Shift, 2>{Shift::InputFirst, Shift::OutputFirst}) {
        CRUCIBLE_TEST_ASSERT(kTest, is_shift_refused(shift, [](View<float const> in, auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums(in, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, is_shift_refused(shift, [](View<float const> in, auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums(in, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, is_shift_refused(shift, [](View<float const> in, auto out) noexcept {
                                 return ::foundation::core::scan_inclusive_sums_in_lanes<4>(in, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, is_shift_refused(shift, [](View<float const> in, auto out) noexcept {
                                 return ::foundation::core::scan_exclusive_sums_in_lanes<16>(in, std::move(out));
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, is_shift_refused(shift, [add](View<float const> in, auto out) noexcept {
                                 return ::foundation::core::scan_inclusive(in, std::move(out), add);
                             }));
        CRUCIBLE_TEST_ASSERT(kTest, is_shift_refused(shift, [add](View<float const> in, auto out) noexcept {
                                 return ::foundation::core::scan_exclusive(in, std::move(out), 0.0f, add);
                             }));
    }
}

// Where the input and the output of a scan lie in one run.
struct ScanWindows {
    std::size_t in_start = 0;
    std::size_t out_start = 0;
    std::size_t count = 0;
};

// The inclusive sum scan of the input window of run into its output window.
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ScanError>
scan_windows(HeapArray<float>& run, ScanWindows windows) noexcept {
    auto [result, back] = ::foundation::core::with_mut(std::move(run), [windows](auto whole) noexcept {
        View<float const> const in =
            View<float const>{whole.view()}.window(windows.in_start, windows.count).expect("the input fits the run");
        auto [low, rest] = ::foundation::core::split_at(std::move(whole), windows.out_start).expect("the cut fits");
        auto [out, high] = ::foundation::core::split_at(std::move(rest), windows.count).expect("the cut fits");
        static_cast<void>(low.size() + high.size());
        return ::foundation::core::scan_inclusive_sums(in, std::move(out));
    });
    run = std::move(back);
    return result;
}

// The edges of the test of a partial overlap, with an output of count
// elements from count: an input at a shift of 1 and of count - 1 elements in
// each direction is refused.  An input that is the output, an input that
// touches the output at one end and runs of no element are scanned.
void test_overlap_edges_of_a_scan() {
    constexpr std::size_t kCount = 37;
    HeapArray<float> run = draw_floats(3 * kCount, 0x5CA4000Au);
    for (std::size_t const in_start : ::fixy::FixedArray<std::size_t, 4>{1, kCount - 1, kCount + 1, 2 * kCount - 1}) {
        CRUCIBLE_TEST_ASSERT(kTest, is_partial_overlap(scan_windows(
                                        run, ScanWindows{.in_start = in_start, .out_start = kCount, .count = kCount})));
    }
    for (std::size_t const in_start : ::fixy::FixedArray<std::size_t, 3>{0, kCount, 2 * kCount}) {
        CRUCIBLE_TEST_ASSERT(
            kTest, scan_windows(run, ScanWindows{.in_start = in_start, .out_start = kCount, .count = kCount}).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, scan_windows(run, ScanWindows{.in_start = 3, .out_start = 5, .count = 0}).is_ok());
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& /*test*/, PropertyPlan const& plan) {
    test_shifted_input_gives_partial_overlap();
    test_overlap_edges_of_a_scan();
    test_sum_scans_agree_with_the_naive_fold();
    test_sum_scan_lanes_agree_with_the_recursion();
    test_sum_scan_lanes_keep_the_sign_of_zero();
    test_scan_in_place_and_under_append();
    test_exclusive_scan_in_place_gives_the_bits_of_two_runs();
    test_grains_give_the_bits_of_the_scan();
    test_grains_in_drawn_orders_give_the_bits_of_the_scan(plan);
    test_scan_error_stays_inside_the_bound();
    test_large_plans_agree_with_the_scans();
    test_drawn_plans_agree_with_the_scans(plan);
    test_nan_outputs_of_the_scans_are_canonical();
    ::fixy::check::pass(kTest, "test_core_scan: all tests passed\n");
    return 0;
}
