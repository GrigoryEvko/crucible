// Microbench of the tree reduce, the tree products and the scans of
// foundation/core on one thread, and the cost of the parallel segmented sum on
// one core.  bench_core_sort holds the rows of the sorts.
//
// Each row is one call.  The rows of 1024 and 65536 floats read data that
// the private cache of the core holds after the first call, the row of 2^20
// floats reads the L3, and the row of 2^24 floats reads memory.  The left
// fold is the order that the tree replaces: one chain of adds, which the
// latency of an add bounds.  The raw bottom-up tree is the reference of
// reduce_by_tree with a combine: the same tree, level by level over leaves of
// 256 elements, so the same bits, which the bench checks before the row.
// Each call that writes takes its output through a frame door: a HeapArray
// moves in and out.
//
// The rows of the products read two runs of 1024 and of 65536 floats, and
// square matrices of 64 and of 256 floats on each side, by the tree and by the
// fused chains, whose bits differ.  Each product row has
// its references beside it, and the name of each reference row tells its kind.
// The raw tree of the products has the same bits as sum_products_by_tree, and
// the bench checks the bits before the rows.  The left fold of the products is
// the order that the tree replaces.  The raw dot of 8 vector accumulators is
// the speed roof: the form of the dot kernel of a BLAS, with other bits.  The
// raw i-k-j loop is the floor of a plain loop of a matrix product.  It is a
// left fold over k with other bits, which the compiler vectorizes over n.  The
// bench checks that each reference with other bits stays inside a loose bound
// of the tree, so each one computes the same product.  The rate of a matrix
// row counts its products as its elements.
//
// The rows of the parallel segmented sum are a cost row: the form of
// fixy/concurrent/ParallelTree.h with 16 independent shards over 2^20 floats
// in 4096 segments of 256, beside the serial door on the same input.  The
// shards run on a host of fixy/concurrent/PoolHost.h of 16 seats, which start
// one time before the rows, and on the calling thread.  The bench has one
// core, so the workers that the parallelism rule gives share it.  The row is
// the cost of the form over the serial door: the check, the cut and the
// fan-out to the seats, with no start of a thread.  It makes no claim of a
// speedup.  The bench checks that the two
// give the same bits before the rows.
//
// Each line gives the core of its row (the core that the harness reads after
// its pin, or cpu-1 for a row with no pin), the percentiles of one call in
// nanoseconds, the coefficient of variation in thousandths, and the rate in
// elements for each microsecond at the median.  The Report family writes
// integers only.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParallelTree.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <foundation/Quarantine.h>
#include <foundation/Simd.h>
#include <foundation/core/Product.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Scan.h>
#include <foundation/core/Side.h>
#include <foundation/core/Strided.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

using ::foundation::core::HeapArray;
using ::foundation::core::View;
using ::foundation::core::with_mut;

constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The wall time of one row, in milliseconds.  A row of 2^24 floats takes
// some milliseconds for each call, so the cap still gives hundreds of
// samples.
constexpr std::size_t kRowWallMs = 2000;

// A time in nanoseconds, as the nearest integer.
[[nodiscard]] std::uint64_t nanoseconds(double value) noexcept { return static_cast<std::uint64_t>(value + 0.5); }

// The reports of the rows: 8 of the reduces, 2 of the runs and the segments,
// 12 of the products, 2 of the parallel segments and 3 of the scans.
using RowReports = fixy::FixedList<bench::Report, 27>;

// Writes one line, the name of the row, the core of the row, the percentiles
// of one call, and the rate of elements at the median, and keeps the report
// for the JSON tail.
void keep_row(RowReports& reports, fixy::TextView name, std::size_t elements, bench::Report measured) noexcept {
    double const median = measured.pct.p50 > 0.0 ? measured.pct.p50 : 1.0;
    bench::print("{}  core=cpu{}  p50={} ns  p99={} ns  max={} ns  cv={} permille  rate={} elements/us\n", name,
                 bench::printed_cpu(measured.pinned_cpu), nanoseconds(measured.pct.p50), nanoseconds(measured.pct.p99),
                 nanoseconds(measured.pct.max), static_cast<std::uint64_t>(measured.pct.cv * 1000.0 + 0.5),
                 static_cast<std::uint64_t>(static_cast<double>(elements) * 1000.0 / median + 0.5));
    bench::add_report(reports, std::move(measured));
}

// Measures one row with the pin of CRUCIBLE_BENCH_CORE and the wall cap of
// kRowWallMs.
template <typename Body>
[[nodiscard]] bench::Report measure_row(bench::Run&& run, Body&& body) {
    for (::fixy::CpuIndex const core : bench::env_core())
        static_cast<void>(run.core(core));
    static_cast<void>(run.max_wall_ms(kRowWallMs));
    return run.measure(static_cast<Body&&>(body));
}

// A float with a random sign, a random mantissa and an exponent from -12 to
// 11, from a linear congruential stream: the data of probe E4.  The mint
// builds the floats in the order of their positions.
[[nodiscard]] HeapArray<float> draw_floats(std::size_t count) noexcept {
    std::uint64_t state = 0x9E3779B97F4A7C15u;
    return ::foundation::core::mint_heap_array_with<float>(
        kAlloc, ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"),
        [&state](std::size_t) noexcept {
            state = state * 6364136223846793005u + 1442695040888963407u;
            auto const bits = static_cast<std::uint32_t>(state >> 32);
            std::uint32_t const exponent = 127u + (bits >> 23) % 24u - 12u;
            return ::fixy::bit_cast<float>((bits & 0x80000000u) | (exponent << 23) | (bits & 0x7FFFFFu));
        });
}

[[nodiscard]] View<float const> first(View<float const> all, std::size_t count) noexcept {
    return all.window(0, count).expect("the part fits the run");
}

// The left fold of the run: one chain of adds.
[[nodiscard]] float left_fold(View<float const> run) noexcept {
    float sum = 0.0f;
    for (float const value : run) {
        sum += value;
    }
    return sum;
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[raw-tree-reference]: the raw tree is the reference of reduce_by_tree with a combine")

// The largest count of the leaf of the raw tree: a power of two.
constexpr std::size_t kRawLeaf = 256;

// One level of the leaf of the raw tree: the adds of the adjacent pairs of
// the 2 * Width elements of source into target, with the lower element as the
// left operand.  The count is a constant, so the loop has no tail.
template <std::size_t Width>
[[gnu::always_inline]] inline void raw_level(float const* source, float* target) noexcept {
    for (std::size_t position = 0; position < Width; ++position) {
        target[position] = source[2 * position] + source[2 * position + 1];
    }
}

// The levels of the leaf from Width elements in source: two arrays take
// turns, so no level writes an element that it reads.
template <std::size_t Width>
[[gnu::always_inline]] inline float raw_levels(float* source, float* target) noexcept {
    if constexpr (Width == 1) {
        return source[0];
    } else {
        raw_level<Width / 2>(source, target);
        return raw_levels<Width / 2>(target, source);
    }
}

// The balanced tree of the kRawLeaf floats from first, level by level.
[[gnu::always_inline]] inline float raw_full_leaf_tree(float const* first) noexcept {
    float low[kRawLeaf / 2] = {};
    float high[kRawLeaf / 4] = {};
    raw_level<kRawLeaf / 2>(first, low);
    return raw_levels<kRawLeaf / 2>(low, high);
}

// The balanced tree of count floats from first, a power of two from 2 to
// kRawLeaf, level by level, with counts of run time.
[[gnu::always_inline]] inline float raw_leaf_tree(float const* first, std::size_t count) noexcept {
    float low[kRawLeaf / 2] = {};
    float high[kRawLeaf / 4] = {};
    std::size_t width = count / 2;
    for (std::size_t position = 0; position < width; ++position) {
        low[position] = first[2 * position] + first[2 * position + 1];
    }
    float* source = low;
    float* target = high;
    while (width > 1) {
        width /= 2;
        for (std::size_t position = 0; position < width; ++position) {
            target[position] = source[2 * position] + source[2 * position + 1];
        }
        float* const read = target;
        target = source;
        source = read;
    }
    return source[0];
}

// The balanced tree of count floats from first, a power of two: the halves
// down to the leaf of kRawLeaf elements.
[[gnu::noinline]] float raw_balanced_tree(float const* first, std::size_t count) noexcept {
    if (count == 1) return first[0];
    if (count == kRawLeaf) return raw_full_leaf_tree(first);
    if (count < kRawLeaf) return raw_leaf_tree(first, count);
    std::size_t const half = count / 2;
    float const left = raw_balanced_tree(first, half);
    float const right = raw_balanced_tree(first + half, half);
    return left + right;
}

// The tree of the order of foundation/core/Reduce.h over count floats from
// first, count at least 1: a power of two is a balanced tree, and each other
// count splits at the largest power of two below it.
[[nodiscard]] float raw_tree_of(float const* first, std::size_t count) noexcept {
    if ((count & (count - 1)) == 0) return raw_balanced_tree(first, count);
    std::size_t const split = std::size_t{1} << (63 - __builtin_clzll(count - 1));
    float const left = raw_tree_of(first, split);
    float const right = raw_tree_of(first + split, count - split);
    return left + right;
}

// The raw bottom-up tree of a run: the reference of reduce_by_tree with a
// combine of a plain add, with the same tree and so the same bits.
[[gnu::noipa, gnu::hot]] float raw_tree(View<float const> run) noexcept {
    if (run.size() == 0) return 0.0f;
    return raw_tree_of(&*run.begin(), run.size());
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[raw-loops-products]: the raw loops of the products are the references of the tree products")

// A product of two floats commutes, so the two runs of each raw dot below can
// swap with no change of a bit.

// One level of the products of the raw tree: the sums of the products of the
// adjacent pairs of the 2 * Width elements of left and right into target, with
// the lower pair as the left operand.  The count is a constant, so the loop
// has no tail.
template <std::size_t Width>
[[gnu::always_inline]] inline void raw_product_level(float const* left, float const* right, float* target) noexcept {
    for (std::size_t position = 0; position < Width; ++position) {
        target[position] = left[2 * position] * right[2 * position] + left[2 * position + 1] * right[2 * position + 1];
    }
}

// The balanced tree of the products of count pairs from left and right, a
// power of two from 2 to kRawLeaf: the level of the products, then the levels
// of the sums of raw_levels, or of raw_leaf_tree over the sums of the pairs.
[[gnu::always_inline]] inline float raw_product_leaf(float const* left, float const* right,
                                                     std::size_t count) noexcept {
    float sums[kRawLeaf / 2] = {};
    if (count == kRawLeaf) {
        float high[kRawLeaf / 4] = {};
        raw_product_level<kRawLeaf / 2>(left, right, sums);
        return raw_levels<kRawLeaf / 2>(sums, high);
    }
    std::size_t const width = count / 2;
    for (std::size_t position = 0; position < width; ++position) {
        sums[position] = left[2 * position] * right[2 * position] + left[2 * position + 1] * right[2 * position + 1];
    }
    return width == 1 ? sums[0] : raw_leaf_tree(sums, width);
}

// The balanced tree of the products of count pairs, a power of two: the
// halves down to the leaf of kRawLeaf pairs.
[[gnu::noinline]] float raw_balanced_products(float const* left, float const* right, std::size_t count) noexcept {
    if (count == 1) return left[0] * right[0];
    if (count <= kRawLeaf) return raw_product_leaf(left, right, count);
    std::size_t const half = count / 2;
    float const low = raw_balanced_products(left, right, half);
    float const high = raw_balanced_products(left + half, right + half, half);
    return low + high;
}

// The tree of the order of foundation/core/Reduce.h over the products of count
// pairs, count at least 1, with the split of raw_tree_of.
[[nodiscard]] float raw_products_of(float const* left, float const* right, std::size_t count) noexcept {
    if ((count & (count - 1)) == 0) return raw_balanced_products(left, right, count);
    std::size_t const split = std::size_t{1} << (63 - __builtin_clzll(count - 1));
    float const low = raw_products_of(left, right, split);
    float const high = raw_products_of(left + split, right + split, count - split);
    return low + high;
}

// The raw tree of the products of two runs of one count: the reference of
// sum_products_by_tree with the same tree, and so the same bits.
[[gnu::noipa, gnu::hot]] float raw_product_tree(View<float const> left, View<float const> right) noexcept {
    if (left.size() == 0) return 0.0f;
    return raw_products_of(&*left.begin(), &*right.begin(), left.size());
}

// The left fold of the products of two runs of one count: one chain of adds,
// the order that the tree replaces.
[[gnu::noipa, gnu::hot]] float raw_product_fold(View<float const> left, View<float const> right) noexcept {
    float const* const first = &*left.begin();
    float const* const second = &*right.begin();
    float sum = 0.0f;
    for (std::size_t position = 0; position < left.size(); ++position) {
        sum += first[position] * second[position];
    }
    return sum;
}

// The count of the vector accumulators of the raw dot.
constexpr std::size_t kDotAccumulators = 8;

// The lanes at an address, with no proof that a run holds them: the load of a C
// kernel.  Each load of the base takes a View, which holds the count.
template <class Vector>
[[nodiscard, gnu::always_inline]] inline Vector raw_load(float const* first) noexcept {
    typename Vector::raw_type raw;
    __builtin_memcpy(&raw, first, sizeof(raw));
    return Vector{raw};
}

// The raw dot of 8 vector accumulators: the form of the dot kernel of a BLAS.
// Accumulator j takes the vectors j, j + 8, j + 16 and on of the products, and
// a fold of the accumulators and of their lanes gives the sum, with other bits
// than the tree.  The build contracts no multiply and add, so each product
// rounds alone.  The two loads of each vector of products take more cycles of
// the core than its multiply and its add, so a fused multiply-add would lift
// no bound.  The count is a multiple of 8 vectors.
[[gnu::noipa, gnu::hot]] float raw_dot_roof(View<float const> left, View<float const> right) noexcept {
    using Vector = ::foundation::simd::vec<float, ::foundation::simd::native_lanes<float>>;
    constexpr auto lanes = static_cast<std::size_t>(::foundation::simd::native_lanes<float>);
    float const* const first = &*left.begin();
    float const* const second = &*right.begin();
    Vector sums[kDotAccumulators]{};
    for (std::size_t block = 0; block + kDotAccumulators * lanes <= left.size(); block += kDotAccumulators * lanes) {
        for (std::size_t accumulator = 0; accumulator < kDotAccumulators; ++accumulator) {
            std::size_t const at = block + accumulator * lanes;
            sums[accumulator] = sums[accumulator] + raw_load<Vector>(first + at) * raw_load<Vector>(second + at);
        }
    }
    Vector const total = ((sums[0] + sums[1]) + (sums[2] + sums[3])) + ((sums[4] + sums[5]) + (sums[6] + sums[7]));
    float sum = 0.0f;
    for (auto const lane : Vector::indices()) {
        sum += total[lane];
    }
    return sum;
}

// The raw i-k-j loop over row-major runs of side floats on each side:
// out[m, n] is the left fold over k of a[m, k] * b[k, n] from +0, with other
// bits than the tree.  The runs share no element, so the compiler vectorizes
// the loop over n with no check of an alias.
[[gnu::always_inline]] inline void raw_multiply_rows(float* __restrict out, float const* __restrict left,
                                                     float const* __restrict right, std::size_t side) noexcept {
    for (std::size_t row = 0; row < side; ++row) {
        float* const out_row = out + row * side;
        for (std::size_t column = 0; column < side; ++column) {
            out_row[column] = 0.0f;
        }
        for (std::size_t depth = 0; depth < side; ++depth) {
            float const factor = left[row * side + depth];
            float const* const right_row = right + depth * side;
            for (std::size_t column = 0; column < side; ++column) {
                out_row[column] += factor * right_row[column];
            }
        }
    }
}

// The raw i-k-j loop into the run of a frame: the reference of
// multiply_by_tree, with other bits.  Out is the unique view of a frame, so
// the loop is a template, and each instance is one symbol.
template <class Brand, std::size_t Extent>
[[gnu::noipa, gnu::hot]] void raw_multiply(::foundation::core::ViewMut<float, Brand, Extent>& out,
                                           View<float const> left, View<float const> right, std::size_t side) noexcept {
    raw_multiply_rows(&*out.begin(), &*left.begin(), &*right.begin(), side);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

void bench_reduces(RowReports& reports, View<float const> all, View<double const> wide) {
    View<float const> const small = first(all, 1024);
    View<float const> const core = first(all, 65536);
    View<float const> const shared = first(all, std::size_t{1} << 20);
    View<float const> const memory = first(all, std::size_t{1} << 24);
    keep_row(reports, "sum_by_tree float, 1024", small.size(), measure_row(bench::Run{"sum_by_tree 1024"}, [&] {
                 bench::do_not_optimize(::foundation::core::sum_by_tree(small));
             }));
    keep_row(reports, "sum_by_tree float, 65536", core.size(), measure_row(bench::Run{"sum_by_tree 65536"}, [&] {
                 bench::do_not_optimize(::foundation::core::sum_by_tree(core));
             }));
    keep_row(reports, "sum_by_tree float, 1048576", shared.size(), measure_row(bench::Run{"sum_by_tree 2^20"}, [&] {
                 bench::do_not_optimize(::foundation::core::sum_by_tree(shared));
             }));
    keep_row(reports, "sum_by_tree float, 16777216", memory.size(), measure_row(bench::Run{"sum_by_tree 2^24"}, [&] {
                 bench::do_not_optimize(::foundation::core::sum_by_tree(memory));
             }));
    keep_row(reports, "left fold float, 65536", core.size(),
             measure_row(bench::Run{"left fold 65536"}, [&] { bench::do_not_optimize(left_fold(core)); }));
    keep_row(reports, "sum_by_tree double, 65536", wide.size(),
             measure_row(bench::Run{"sum_by_tree double 65536"},
                         [&] { bench::do_not_optimize(::foundation::core::sum_by_tree(wide)); }));
    auto const add = [](float const& left, float const& right) noexcept { return left + right; };
    keep_row(reports, "reduce_by_tree float add, 65536", core.size(),
             measure_row(bench::Run{"reduce_by_tree 65536"}, [&] {
                 bench::do_not_optimize(::foundation::core::reduce_by_tree(core, add).value_or(0.0f));
             }));
    // The raw tree computes the tree of reduce_by_tree, so the two give the
    // same bits, for a count of a power of two and for each other count.
    ::fixy::FixedArray<View<float const>, 2> const checked{core, first(all, 65536 + 1000)};
    for (View<float const> const run : checked) {
        float const tree = ::foundation::core::reduce_by_tree(run, add).value_or(0.0f);
        if (::fixy::bit_cast<std::uint32_t>(tree) != ::fixy::bit_cast<std::uint32_t>(raw_tree(run))) {
            ::fixy::fatal("the raw tree gives other bits than reduce_by_tree: it is no reference");
        }
    }
    keep_row(reports, "raw bottom-up tree float add, 65536", core.size(),
             measure_row(bench::Run{"raw tree 65536"}, [&] { bench::do_not_optimize(raw_tree(core)); }));
}

void bench_runs_and_segments(RowReports& reports, View<float const> all) {
    constexpr std::size_t kCount = 65536;
    ::fixy::FixedArray<View<float const>, 8> runs{};
    for (auto const position : runs.indices())
        runs.set(position, all.window(position.raw() * kCount, kCount).expect("the run fits"));
    HeapArray<float> sums =
        ::foundation::core::mint_heap_array(kAlloc, ::foundation::core::HeapCount<float>::constant<kCount>(), 0.0f);
    View<View<float const> const> const run_view{runs.view()};
    keep_row(reports, "sum_runs_by_tree float, 8 runs of 65536", 8 * kCount,
             measure_row(bench::Run{"sum_runs_by_tree 8x65536"}, [&] {
                 sums = with_mut(std::move(sums), [&](auto out) noexcept {
                     bench::do_not_optimize(::foundation::core::sum_runs_by_tree(run_view, std::move(out)).is_ok());
                 });
             }));
    HeapArray<std::size_t> const offsets = ::foundation::core::mint_heap_array_with<std::size_t>(
        kAlloc, ::foundation::core::HeapCount<std::size_t>::constant<std::size_t{257}>(),
        [](std::size_t segment) noexcept { return segment * 256; });
    HeapArray<float> segment_sums = ::foundation::core::mint_heap_array(
        kAlloc, ::foundation::core::HeapCount<float>::constant<std::size_t{256}>(), 0.0f);
    View<float const> const segmented = first(all, kCount);
    View<std::size_t const> const offset_view{offsets.view()};
    keep_row(reports, "sum_segments_by_tree float, 256 segments of 256", kCount,
             measure_row(bench::Run{"sum_segments_by_tree 256x256"}, [&] {
                 segment_sums = with_mut(std::move(segment_sums), [&](auto out) noexcept {
                     bench::do_not_optimize(
                         ::foundation::core::sum_segments_by_tree(segmented, offset_view, std::move(out)).is_ok());
                 });
             }));
}

// True when value lies inside the loose bound of a reference with other bits:
// at most 2^-10 of the sum of the magnitudes of the products from tree.  The
// error of a correct reference at the sizes of the rows is far below it, and
// a loop that computes another sum lands outside it.  The distance is
// symmetric, so value and tree can swap with no change of meaning.
[[nodiscard]] bool is_near_tree(float value, float tree, double magnitudes) noexcept {
    double const difference = static_cast<double>(value) - static_cast<double>(tree);
    double const distance = difference < 0.0 ? -difference : difference;
    return distance <= magnitudes / 1024.0;
}

// The magnitude of the product of two floats, in double, which holds it
// exactly.
[[nodiscard]] double product_magnitude(float left, float right) noexcept {
    double const product = static_cast<double>(left) * static_cast<double>(right);
    return product < 0.0 ? -product : product;
}

// The sum of the magnitudes of the products of two runs of one count.  Each
// product commutes, so the runs can swap with no change of meaning.
[[nodiscard]] double sum_product_magnitudes(View<float const> left, View<float const> right) noexcept {
    double total = 0.0;
    for (auto const [first_value, second_value] :
         left.walk().try_zip(right.walk()).expect("the two runs have one count")) {
        total += product_magnitude(*first_value, *second_value);
    }
    return total;
}

[[nodiscard]] bool is_same_bits(float left, float right) noexcept {
    return ::fixy::bit_cast<std::uint32_t>(left) == ::fixy::bit_cast<std::uint32_t>(right);
}

// The names of the rows of one dot product: the door and its three
// references.
struct DotNames {
    ::fixy::TextView tree;
    ::fixy::TextView raw_tree;
    ::fixy::TextView fold;
    ::fixy::TextView roof;
};

// The rows of the dot product of the first count floats of all and the next
// count floats, with its three references.  Before the rows, the bench checks
// the bits of the raw tree and the bound of the roof.
void bench_dot(RowReports& reports, View<float const> all, std::size_t count, DotNames const& names) {
    View<float const> const left = first(all, count);
    View<float const> const right = all.window(count, count).expect("the second run fits");
    float const tree = ::foundation::core::sum_products_by_tree(left, right).expect("the two runs have one count");
    if (!is_same_bits(tree, raw_product_tree(left, right))) {
        ::fixy::fatal("the raw tree of the products gives other bits than sum_products_by_tree: it is no reference");
    }
    if (!is_near_tree(raw_dot_roof(left, right), tree, sum_product_magnitudes(left, right))) {
        ::fixy::fatal("the raw dot of 8 vector accumulators is outside the bound of the tree: it computes another sum");
    }
    keep_row(reports, names.tree, count, measure_row(bench::Run{names.tree}, [&] {
                 bench::do_not_optimize(::foundation::core::sum_products_by_tree(left, right).value_or(0.0f));
             }));
    keep_row(reports, names.raw_tree, count,
             measure_row(bench::Run{names.raw_tree}, [&] { bench::do_not_optimize(raw_product_tree(left, right)); }));
    keep_row(reports, names.fold, count,
             measure_row(bench::Run{names.fold}, [&] { bench::do_not_optimize(raw_product_fold(left, right)); }));
    keep_row(reports, names.roof, count,
             measure_row(bench::Run{names.roof}, [&] { bench::do_not_optimize(raw_dot_roof(left, right)); }));
}

// Two square row-major matrices of one count of floats on each side: the
// first factor holds the first side * side floats of a run, and the second
// factor the next ones.
struct Square {
    View<float const> left;
    View<float const> right;
    std::size_t side = 0;

    [[nodiscard]] std::size_t count() const noexcept { return side * side; }

    // The sum of the magnitudes of the products of the output at row and
    // column.  Complexity: O(side).
    [[nodiscard]] double output_magnitudes(std::size_t row, std::size_t column) const noexcept {
        double total = 0.0;
        for (std::size_t depth = 0; depth < side; ++depth) {
            total += product_magnitude(*left.get(row * side + depth).expect("the element fits the matrix"),
                                       *right.get(depth * side + column).expect("the element fits the matrix"));
        }
        return total;
    }
};

// Ends the process when an output of the raw loop lies outside the loose
// bound of the output of the tree at its position.  The compare is symmetric,
// so the two outputs can swap with no change of meaning.  Complexity:
// O(side^3).
void check_multiply_reference(Square const& square, View<float const> tree, View<float const> raw) noexcept {
    for (std::size_t row = 0; row < square.side; ++row) {
        for (std::size_t column = 0; column < square.side; ++column) {
            std::size_t const position = row * square.side + column;
            if (!is_near_tree(*raw.get(position).expect("the output fits"),
                              *tree.get(position).expect("the output fits"), square.output_magnitudes(row, column))) {
                ::fixy::fatal(
                    "a row of the product is outside the bound of multiply_by_tree: it computes another product");
            }
        }
    }
}

// The names of the rows of one matrix product: the two doors and the raw i-k-j
// loop.
struct MultiplyNames {
    ::fixy::TextView tree;
    ::fixy::TextView chains;
    ::fixy::TextView floor;
};

// The rows of the matrix product of two square matrices of side floats on
// each side from all, by the tree and by the fused chains, with the raw i-k-j
// loop.  Before the rows, the bench checks each output of the chains and of the
// raw loop against the bound of the tree.
void bench_multiply(RowReports& reports, View<float const> all, std::size_t side, MultiplyNames const& names) {
    Square const square{.left = first(all, side * side),
                        .right = all.window(side * side, side * side).expect("the second factor fits"),
                        .side = side};
    ::fixy::FixedArray<std::size_t, 2> const sizes{side, side};
    ::fixy::FixedArray<std::size_t, 2> const strides{side, 1};
    ::fixy::StridedView<float const, 2> const left =
        ::fixy::mint_strided_view(square.left, sizes.view(), strides.view(), 0).expect("the first factor fits");
    ::fixy::StridedView<float const, 2> const right =
        ::fixy::mint_strided_view(square.right, sizes.view(), strides.view(), 0).expect("the second factor fits");
    HeapArray<float> tree_out = ::foundation::core::mint_heap_array(
        kAlloc,
        ::foundation::core::HeapCount<float>::expect_fits(square.count(), "the count of the test fits a layout"), 0.0f);
    HeapArray<float> raw_out = ::foundation::core::mint_heap_array(
        kAlloc,
        ::foundation::core::HeapCount<float>::expect_fits(square.count(), "the count of the test fits a layout"), 0.0f);
    HeapArray<float> chains_out = ::foundation::core::mint_heap_array(
        kAlloc,
        ::foundation::core::HeapCount<float>::expect_fits(square.count(), "the count of the test fits a layout"), 0.0f);
    auto const multiply = [&] {
        tree_out = with_mut(std::move(tree_out), [&](auto run) noexcept {
            auto target = ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0)
                              .expect("the output fits");
            bench::do_not_optimize(::fixy::multiply_by_tree(target, ::fixy::side_as<::fixy::side::LeftFactor>(left),
                                                            ::fixy::side_as<::fixy::side::RightFactor>(right))
                                       .is_ok());
        });
    };
    auto const multiply_in_chains = [&] {
        chains_out = with_mut(std::move(chains_out), [&](auto run) noexcept {
            auto target = ::fixy::mint_strided_view_mut(std::move(run), sizes.view(), strides.view(), 0)
                              .expect("the output fits");
            bench::do_not_optimize(::fixy::multiply_by_fused_chains(target,
                                                                    ::fixy::side_as<::fixy::side::LeftFactor>(left),
                                                                    ::fixy::side_as<::fixy::side::RightFactor>(right))
                                       .is_ok());
        });
    };
    auto const multiply_raw = [&] {
        raw_out = with_mut(std::move(raw_out),
                           [&](auto run) noexcept { raw_multiply(run, square.left, square.right, square.side); });
    };
    multiply();
    multiply_in_chains();
    multiply_raw();
    check_multiply_reference(square, View<float const>{tree_out.view()}, View<float const>{chains_out.view()});
    check_multiply_reference(square, View<float const>{tree_out.view()}, View<float const>{raw_out.view()});
    std::size_t const products = square.count() * side;
    keep_row(reports, names.tree, products, measure_row(bench::Run{names.tree}, multiply));
    keep_row(reports, names.chains, products, measure_row(bench::Run{names.chains}, multiply_in_chains));
    keep_row(reports, names.floor, products, measure_row(bench::Run{names.floor}, multiply_raw));
}

void bench_products(RowReports& reports, View<float const> all) {
    bench_dot(reports, all, 1024,
              DotNames{.tree = "sum_products_by_tree float, 1024",
                       .raw_tree = "raw tree of the products float, 1024, same bits",
                       .fold = "left fold of the products float, 1024, other bits",
                       .roof = "raw dot of 8 vector accumulators float, 1024, speed roof, other bits"});
    bench_dot(reports, all, 65536,
              DotNames{.tree = "sum_products_by_tree float, 65536",
                       .raw_tree = "raw tree of the products float, 65536, same bits",
                       .fold = "left fold of the products float, 65536, other bits",
                       .roof = "raw dot of 8 vector accumulators float, 65536, speed roof, other bits"});
    // A count that is not a power of two takes the split of the tree, and the
    // raw tree gives its bits too.
    View<float const> const left = first(all, 65536 + 1000);
    View<float const> const right = all.window(65536 + 1000, 65536 + 1000).expect("the second run fits");
    if (!is_same_bits(::foundation::core::sum_products_by_tree(left, right).expect("the two runs have one count"),
                      raw_product_tree(left, right))) {
        ::fixy::fatal("the raw tree of the products gives other bits than sum_products_by_tree: it is no reference");
    }
    bench_multiply(reports, all, 64,
                   MultiplyNames{.tree = "multiply_by_tree float, 64x64x64",
                                 .chains = "multiply_by_fused_chains float, 64x64x64",
                                 .floor = "raw i-k-j loop float, 64x64x64, plain-loop floor, other bits"});
    bench_multiply(reports, all, 256,
                   MultiplyNames{.tree = "multiply_by_tree float, 256x256x256",
                                 .chains = "multiply_by_fused_chains float, 256x256x256",
                                 .floor = "raw i-k-j loop float, 256x256x256, plain-loop floor, other bits"});
}

// The context of the parallel form: it owns Block for the park of the caller
// on the joins of the host.
using BgCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc,
                               ::foundation::effects::Effect::Block>>;
// The context of the mint of the host: it starts the seats, takes heap
// storage, and owns the futex and Nondet of the pool.
using HostCtx = ::foundation::effects::Ctx<
    ::foundation::effects::Bg,
    ::foundation::effects::Row<::foundation::effects::Effect::Bg, ::foundation::effects::Effect::Alloc,
                               ::foundation::effects::Effect::IO, ::foundation::effects::Effect::Block,
                               ::foundation::effects::Effect::Nondet>>;

// The seats of the host of the cost row: one for each shard.
constexpr std::size_t kSegmentSeats = 16;
using SegmentHost = ::fixy::concurrent::PoolHost<kSegmentSeats, 1>;

// The cost row of the parallel segmented sum: 16 independent shards over 2^20
// floats in 4096 segments of 256, beside the serial door on the same input.
// Before the rows, the bench checks that the two give the same bits.
void bench_parallel_segments(RowReports& reports, View<float const> all) {
    constexpr std::size_t kSegments = 4096;
    constexpr std::size_t kSegmentSize = 256;
    View<float const> const elements = first(all, kSegments * kSegmentSize);
    HeapArray<std::size_t> const offsets = ::foundation::core::mint_heap_array_with<std::size_t>(
        kAlloc, ::foundation::core::HeapCount<std::size_t>::constant<kSegments + 1>(),
        [](std::size_t segment) noexcept { return segment * kSegmentSize; });
    View<std::size_t const> const offset_view{offsets.view()};
    HeapArray<float> parallel_sums =
        ::foundation::core::mint_heap_array(kAlloc, ::foundation::core::HeapCount<float>::constant<kSegments>(), 0.0f);
    HeapArray<float> serial_sums =
        ::foundation::core::mint_heap_array(kAlloc, ::foundation::core::HeapCount<float>::constant<kSegments>(), 0.0f);
    BgCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::Box<SegmentHost> const host =
        ::fixy::concurrent::mint_pool_host<kSegmentSeats, 1>(
            HostCtx{::foundation::effects::testing::bg()}, ::fixy::thread::ThreadOptions{},
            ::fixy::concurrent::WorkerPlan<kSegmentSeats>::flat(::fixy::concurrent::WorkerCount{kSegmentSeats}))
            .expect("the bench starts each seat of the host of the cost row");
    auto const parts = ::fixy::spawn::independent_parts(*host);
    auto const sum_in_parallel = [&] {
        parallel_sums = with_mut(std::move(parallel_sums), [&](auto out) noexcept {
            bench::do_not_optimize(
                ::fixy::concurrent::sum_segments_by_tree_in_parallel(ctx, parts, elements, offset_view, std::move(out))
                    .is_ok());
        });
    };
    auto const sum_serially = [&] {
        serial_sums = with_mut(std::move(serial_sums), [&](auto out) noexcept {
            bench::do_not_optimize(
                ::foundation::core::sum_segments_by_tree(elements, offset_view, std::move(out)).is_ok());
        });
    };
    sum_in_parallel();
    sum_serially();
    View<float const> const parallel_view{parallel_sums.view()};
    View<float const> const serial_view{serial_sums.view()};
    for (auto const [parallel, serial] :
         parallel_view.walk().try_zip(serial_view.walk()).expect("the two runs of sums have one count")) {
        if (!is_same_bits(*parallel, *serial)) {
            ::fixy::fatal("the parallel segmented sum gives other bits than the serial door");
        }
    }
    keep_row(reports,
             "sum_segments_by_tree_in_parallel float, 16 shards, 4096 segments of 256, cost row on one core, no "
             "speedup claim",
             elements.size(), measure_row(bench::Run{"parallel segments 4096x256, cost row"}, sum_in_parallel));
    keep_row(reports, "sum_segments_by_tree float, 4096 segments of 256, serial door of the cost row", elements.size(),
             measure_row(bench::Run{"serial segments 4096x256"}, sum_serially));
}

void bench_scans(RowReports& reports, View<float const> all) {
    View<float const> const core = first(all, 65536);
    View<float const> const shared = first(all, std::size_t{1} << 20);
    HeapArray<float> out = ::foundation::core::mint_heap_array(
        kAlloc, ::foundation::core::HeapCount<float>::expect_fits(shared.size(), "the count of the test fits a layout"),
        0.0f);
    HeapArray<float> core_out = ::foundation::core::mint_heap_array(
        kAlloc, ::foundation::core::HeapCount<float>::expect_fits(core.size(), "the count of the test fits a layout"),
        0.0f);
    keep_row(reports, "scan_inclusive_sums float, 65536", core.size(),
             measure_row(bench::Run{"inclusive scan 65536"}, [&] {
                 core_out = with_mut(std::move(core_out), [&](auto part) noexcept {
                     bench::do_not_optimize(::foundation::core::scan_inclusive_sums(core, std::move(part)).is_ok());
                 });
             }));
    keep_row(reports, "scan_exclusive_sums float, 65536", core.size(),
             measure_row(bench::Run{"exclusive scan 65536"}, [&] {
                 core_out = with_mut(std::move(core_out), [&](auto part) noexcept {
                     bench::do_not_optimize(::foundation::core::scan_exclusive_sums(core, std::move(part)).is_ok());
                 });
             }));
    keep_row(reports, "scan_inclusive_sums float, 1048576", shared.size(),
             measure_row(bench::Run{"inclusive scan 2^20"}, [&] {
                 out = with_mut(std::move(out), [&](auto whole) noexcept {
                     bench::do_not_optimize(::foundation::core::scan_inclusive_sums(shared, std::move(whole)).is_ok());
                 });
             }));
}

}  // namespace

int main() {
    bench::elevate_priority();
    HeapArray<float> const run = draw_floats(std::size_t{1} << 24);
    View<float const> const all{run.view()};
    HeapArray<double> const wide = ::foundation::core::mint_heap_array_with<double>(
        kAlloc, ::foundation::core::HeapCount<double>::constant<std::size_t{65536}>(),
        [&all](std::size_t position) noexcept {
            return static_cast<double>(*all.get(position).expect("the element fits the run"));
        });
    RowReports reports{};
    bench_reduces(reports, all, View<double const>{wide.view()});
    bench_runs_and_segments(reports, all);
    bench_products(reports, all);
    bench_parallel_segments(reports, all);
    bench_scans(reports, all);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
