// The statistical primitives the benchmark harness reports through, the
// saturating counter delta the performance snapshot exposes, and the
// affinity that a Run sets on the calling thread.
//
// Each primitive follows a published definition, and the expected values
// below come from those definitions rather than from the current
// implementation:
//
//   percentile interpolation follows R type 7 (Hyndman and Fan, 1996)
//   the confidence interval follows Efron's bootstrap (1979)
//   the comparison follows the Mann-Whitney U test (1947)
//
// The affinity checks call Run::measure, so the harness tries to load the
// BPF sense hub when the crucible target defines CRUCIBLE_HAVE_BPF.  A host
// without the capabilities prints a warning, and the checks do not read
// the hub.

#include <algorithm>
#include <bit>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <thread>
#include <type_traits>
#include <vector>

#include <sched.h>

#include "bench_harness.h"
#include "door_keys.h"
#include <crucible/perf/SenseHub.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Futex.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Sched.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace {

// Both the confidence interval and the comparison refuse to run on
// fewer than thirty samples.  kSampleN sits well above that line, so the
// resampling distribution is representative; kSmallN sits below it, to
// reach the refusal itself.
//
// The resample count, the alpha and the seed all match the harness
// defaults, so these tests exercise the same path the benchmarks do
// rather than a configuration nothing else uses.
constexpr std::size_t kSampleN = 100;
constexpr std::size_t kSmallN = 10;
constexpr std::size_t kBootstrapB = 1000;
constexpr double kAlpha = 0.05;
constexpr std::uint64_t kDefaultSeed = 0xBEEFCAFEDEADF00Dull;

int g_failures = 0;

// A failure records itself and lets the run continue, so one invocation
// reports every broken invariant rather than only the first.
#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "[FAIL] %s:%d  CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                                 \
        }                                                                                 \
    } while (0)

// The tolerance is absolute rather than relative, which is sound only
// because every value compared in this file is of order one to a
// hundred.
[[nodiscard]] bool approx(double a, double b, double eps = 1e-9) noexcept { return std::abs(a - b) <= eps; }

// For the places where a seeded generator is expected to reproduce a
// value exactly.  Comparing the bit patterns says what is meant and
// also avoids the project-wide ban on double equality.
[[nodiscard]] bool bit_same(double a, double b) noexcept {
    return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

// Several tests compare results against each other, so they have to be
// reading the same input.  Building it once removes the chance of two
// call sites drifting apart.
// The samples of a run of count samples, each the value that make gives its
// position.
template <class Make>
[[nodiscard]] ::fixy::HeapArray<double> run_of(std::size_t count, Make make) {
    return ::fixy::mint_heap_array_with<double>(
        ::foundation::effects::testing::test().alloc,
        ::fixy::HeapCount<double>::expect_fits(count, "the count of the test fits a layout"), make);
}

// The ramp 1, 2, ..., kSampleN.
[[nodiscard]] ::fixy::View<const double> ramp_1_to_N() {
    static const ::fixy::HeapArray<double> ramp =
        run_of(kSampleN, [](std::size_t position) noexcept { return static_cast<double>(position + 1); });
    return ::fixy::View<const double>{ramp.view()};
}

// The interval may be returned either wrapped in an optional or as a
// bare struct whose zeroed members mean "none".  These probes accept
// both, because only the branch matching the deduced type is
// instantiated and the other never has to compile.
template <typename CI_t>
void check_ci_is_empty(const CI_t& ci) {
    if constexpr (requires { ci.value(); }) {
        CHECK(!ci.has_value());
    } else {
        CHECK(bit_same(ci.lo, 0.0));
        CHECK(bit_same(ci.hi, 0.0));
    }
}

template <typename CI_t>
void check_ci_stable(const CI_t& a, const CI_t& b) {
    if constexpr (requires { a.value(); }) {
        CHECK(a.has_value());
        CHECK(b.has_value());
        if (a.has_value() && b.has_value()) {
            CHECK(bit_same(a->lo, b->lo));
            CHECK(bit_same(a->hi, b->hi));
            CHECK(a->lo > 0.0);
            CHECK(a->hi >= a->lo);
        }
    } else {
        CHECK(bit_same(a.lo, b.lo));
        CHECK(bit_same(a.hi, b.hi));
        // The input ramps from one upwards, so any interval that
        // brackets its median is strictly positive.
        CHECK(a.lo > 0.0);
        CHECK(a.hi >= a.lo);
    }
}

// A copy of the values as a run of samples, the type that the percentiles and
// the bootstrap read.
[[nodiscard]] ::fixy::HeapArray<double> samples_of(::fixy::View<const double> values) {
    return run_of(values.size(), [&values](std::size_t position) noexcept {
        return *values.get(position).expect("a position below the count of the values");
    });
}

// The percentile frac of sorted values.
[[nodiscard]] double interp_of(::fixy::View<const double> sorted, double frac) {
    return bench::percentile_interp(sorted, frac);
}

// The percentiles of the values.
[[nodiscard]] bench::Percentiles percentiles_of(::fixy::View<const double> values) {
    ::fixy::HeapArray<double> samples = samples_of(values);
    return bench::Percentiles::compute(samples);
}

// The bootstrap interval of the percentile frac of the values.
[[nodiscard]] bench::CI bootstrap_of(::fixy::View<const double> values, double frac, std::size_t resamples,
                                     double alpha = kAlpha, std::uint64_t seed = kDefaultSeed) {
    return bench::bootstrap_ci(values, frac, resamples, alpha, seed);
}

// The comparison reads only the samples and the percentiles, so a report
// can be assembled directly instead of running a measurement.
[[nodiscard]] bench::Report make_report_from(::fixy::TextView name, ::fixy::View<const double> samples) {
    bench::Report r;
    r.name = bench::name_of(name);
    r.samples = samples_of(samples);
    r.pct = bench::Percentiles::compute(r.samples);
    return r;
}

// The values of a fixed array as a View of the samples.
template <std::size_t Count>
[[nodiscard]] ::fixy::View<const double> view_of(::fixy::FixedArray<double, Count> const& values
                                                 CRUCIBLE_LIFETIMEBOUND) {
    return ::fixy::View<const double>{values.view()};
}
template <class Whole>
void view_of(Whole const&&) = delete("the View borrows the values, and a temporary ends with the full expression");

void test_percentile_interp() {
    // An empty input gives zero.
    CHECK(approx(interp_of(::fixy::View<const double>{}, 0.5), 0.0));

    {
        const ::fixy::FixedArray<double, 1> one{42.5};
        CHECK(approx(interp_of(view_of(one), 0.0), 42.5));
        CHECK(approx(interp_of(view_of(one), 0.5), 42.5));
        CHECK(approx(interp_of(view_of(one), 1.0), 42.5));
    }

    // With five samples every quartile lands on a sample, so these
    // expectations involve no interpolation at all.
    {
        const ::fixy::FixedArray<double, 5> x{1.0, 2.0, 3.0, 4.0, 5.0};
        CHECK(approx(interp_of(view_of(x), 0.00), 1.0));
        CHECK(approx(interp_of(view_of(x), 0.25), 2.0));
        CHECK(approx(interp_of(view_of(x), 0.50), 3.0));
        CHECK(approx(interp_of(view_of(x), 0.75), 4.0));
        CHECK(approx(interp_of(view_of(x), 1.00), 5.0));
    }

    // With four samples the median falls between two of them, which is
    // where the interpolation rule actually shows.
    {
        const ::fixy::FixedArray<double, 4> x{1.0, 2.0, 3.0, 4.0};
        CHECK(approx(interp_of(view_of(x), 0.5), 2.5));
    }
}

void test_percentiles_compute() {
    {
        const bench::Percentiles p = percentiles_of(::fixy::View<const double>{});
        CHECK(p.n == 0);
        CHECK(approx(p.p50, 0.0));
        CHECK(approx(p.p99, 0.0));
        CHECK(approx(p.min, 0.0));
        CHECK(approx(p.max, 0.0));
        CHECK(approx(p.mean, 0.0));
        CHECK(approx(p.stddev, 0.0));
        CHECK(approx(p.cv, 0.0));
    }

    // A sample with no spread: every percentile is the same value and
    // the deviation is zero, which is the case a divide-by-spread bug
    // would show up in.
    {
        const ::fixy::FixedArray<double, 5> uniform{5.0, 5.0, 5.0, 5.0, 5.0};
        const bench::Percentiles p = percentiles_of(view_of(uniform));
        CHECK(p.n == 5);
        CHECK(approx(p.p50, 5.0));
        CHECK(approx(p.p75, 5.0));
        CHECK(approx(p.p90, 5.0));
        CHECK(approx(p.p95, 5.0));
        CHECK(approx(p.p99, 5.0));
        CHECK(approx(p.p99_9, 5.0));
        CHECK(approx(p.p99_99, 5.0));
        CHECK(approx(p.min, 5.0));
        CHECK(approx(p.max, 5.0));
        CHECK(approx(p.mean, 5.0));
        CHECK(approx(p.stddev, 0.0, 1e-12));
        CHECK(approx(p.cv, 0.0, 1e-12));
    }

    // The expected deviation is the square root of 2.5, which is the
    // variance with Bessel's correction: (4+1+0+1+4)/4.  The input is
    // given out of order so that a missing internal sort shows up in the
    // minimum and maximum.
    {
        const ::fixy::FixedArray<double, 5> sym{3.0, 1.0, 4.0, 5.0, 2.0};
        const bench::Percentiles p = percentiles_of(view_of(sym));
        CHECK(p.n == 5);
        CHECK(approx(p.min, 1.0));
        CHECK(approx(p.max, 5.0));
        CHECK(approx(p.mean, 3.0));
        CHECK(approx(p.p50, 3.0));
        CHECK(approx(p.stddev, std::sqrt(2.5), 1e-9));
        CHECK(approx(p.cv, std::sqrt(2.5) / 3.0, 1e-9));
    }
}

// The bounds depend on the draws of the Philox stream, so the exact
// interval is not pinned.  The same seed reproduces the same bounds bit for
// bit, and the interval of the median of the ramp 1 to 100 holds its median
// 50.5.
void test_bootstrap_ci() {
    {
        const ::fixy::HeapArray<double> small =
            run_of(kSmallN, [](std::size_t position) noexcept { return static_cast<double>(position + 1); });
        auto result = bootstrap_of(::fixy::View<const double>{small.view()}, 0.5, /*resamples=*/100);
        check_ci_is_empty(result);
    }

    {
        const ::fixy::View<const double> big = ramp_1_to_N();
        auto a = bootstrap_of(big, 0.5, kBootstrapB, kAlpha, kDefaultSeed);
        auto b = bootstrap_of(big, 0.5, kBootstrapB, kAlpha, kDefaultSeed);
        check_ci_stable(a, b);
        CHECK(a.lo <= 50.5 && a.hi >= 50.5);
    }
}

void test_compare() {
    {
        const ::fixy::View<const double> v = ramp_1_to_N();
        const bench::Report a = make_report_from("a", v);
        const bench::Report b = make_report_from("b", v);
        const bench::Compare c = bench::compare(a, b);

        CHECK(!c.distinguishable);
        CHECK(approx(c.delta_p50_pct, 0.0, 1e-9));
        CHECK(approx(c.delta_p99_pct, 0.0, 1e-9));
        CHECK(approx(c.delta_mean_pct, 0.0, 1e-9));
    }

    // A shift this small may or may not cross the significance
    // threshold, depending on whether the variance formula applies a tie
    // adjustment and a continuity correction.  Asserting
    // distinguishability either way would pin an implementation detail,
    // so only the sign of the shift and the finiteness of the statistic
    // are checked.
    {
        const ::fixy::HeapArray<double> va =
            run_of(kSampleN, [](std::size_t position) noexcept { return static_cast<double>(position + 1); });
        const ::fixy::HeapArray<double> vb =
            run_of(kSampleN, [](std::size_t position) noexcept { return static_cast<double>(position + 1) + 0.01; });
        const bench::Report a = make_report_from("a", ::fixy::View<const double>{va.view()});
        const bench::Report b = make_report_from("b+shift", ::fixy::View<const double>{vb.view()});
        const bench::Compare c = bench::compare(a, b);

        CHECK(c.delta_p50_pct > 0.0);
        CHECK(std::isfinite(c.z));
        CHECK(std::isfinite(c.u));
    }

    // The shift here is enormous, and the sample count is still below
    // the threshold.  Size of effect must not buy its way past the
    // refusal.
    {
        constexpr std::size_t kSmallCmpN = 20;
        const ::fixy::HeapArray<double> small_a =
            run_of(kSmallCmpN, [](std::size_t position) noexcept { return static_cast<double>(position); });
        const ::fixy::HeapArray<double> small_b =
            run_of(kSmallCmpN, [](std::size_t position) noexcept { return static_cast<double>(position) + 100.0; });
        const bench::Report a = make_report_from("small_a", ::fixy::View<const double>{small_a.view()});
        const bench::Report b = make_report_from("small_b", ::fixy::View<const double>{small_b.view()});
        const bench::Compare c = bench::compare(a, b);

        CHECK(!c.distinguishable);
    }

    // Both arms hold the same two values in equal numbers, which is the
    // worst case for ranking.  Rank-sum symmetry makes the two U values
    // equal to their common mean, so the statistic's numerator is zero
    // and the result is zero no matter which variance formula divides
    // it.
    {
        const auto one_or_two = [](std::size_t position) noexcept { return position % 2 == 0 ? 1.0 : 2.0; };
        const ::fixy::HeapArray<double> tie_a = run_of(kSampleN, one_or_two);
        const ::fixy::HeapArray<double> tie_b = run_of(kSampleN, one_or_two);
        const bench::Report a = make_report_from("tie_a", ::fixy::View<const double>{tie_a.view()});
        const bench::Report b = make_report_from("tie_b", ::fixy::View<const double>{tie_b.view()});
        const bench::Compare c = bench::compare(a, b);

        CHECK(!c.distinguishable);
        CHECK(std::abs(c.z) < 2.576);
        CHECK(approx(c.z, 0.0, 1e-9));
    }
}

// The difference of two snapshots gives the growth of each counter, and the
// newer value of each slot that stands at a level.  A counter that went
// backwards gives zero.  The two failure modes it guards against are wrapping
// to near the unsigned maximum, and clamping the whole snapshot instead of the
// one slot that underflowed.
void test_snapshot_subtract() {
    using ::crucible::perf::is_level;
    using ::crucible::perf::Snapshot;
    using ::crucible::perf::NUM_COUNTERS;
    using Slot = ::fixy::Index<NUM_COUNTERS>;
    using Slots = ::fixy::IndexRange<NUM_COUNTERS>;

    {
        Snapshot pre{};
        Snapshot post{};
        for (Slot const i : Slots{}) {
            std::uint64_t const before = i.raw() * 10u;
            pre.counters.set(i, before);
            std::uint64_t const after = pre.counters.at(i) + i.raw() + 1u;
            post.counters.set(i, after);
        }
        const Snapshot d = post - pre;
        for (Slot const i : Slots{}) {
            CHECK(d.counters.at(i) == (is_level(i) ? post.counters.at(i) : i.raw() + 1u));
        }
    }

    // Exactly one slot underflows, so the neighbours are what proves the
    // clamp is per-slot.
    {
        Snapshot pre{};
        Snapshot post{};
        for (Slot const i : Slots{}) {
            pre.counters.set(i, 100u);
            post.counters.set(i, 150u);
        }
        // A slot in the middle rather than at either end, so that an
        // off-by-one in the clamp cannot be mistaken for correct.
        constexpr Slot k = ::fixy::index<17>();
        static_assert(!is_level(k));
        pre.counters.set(k, 200u);
        post.counters.set(k, 50u);

        const Snapshot d = post - pre;
        for (Slot const i : Slots{}) {
            if (i == k) {
                CHECK(d.counters.at(i) == 0u);
            } else {
                CHECK(d.counters.at(i) == (is_level(i) ? 150u : 50u));
            }
        }
    }

    // The largest underflow representable, at every slot at once.
    {
        Snapshot pre{};
        Snapshot post{};
        for (Slot const i : Slots{}) {
            pre.counters.set(i, UINT64_MAX);
            post.counters.set(i, 0u);
        }
        const Snapshot d = post - pre;
        for (Slot const i : Slots{}) {
            CHECK(d.counters.at(i) == 0u);
        }
    }

    {
        const Snapshot empty_a{};
        const Snapshot empty_b{};
        const Snapshot d = empty_a - empty_b;
        for (Slot const i : Slots{}) {
            CHECK(d.counters.at(i) == 0u);
        }
    }

    {
        Snapshot s{};
        s.counters.set(::fixy::index<::crucible::perf::SCHED_CTX_VOL>(), 12345u);
        s.counters.set(::fixy::index<::crucible::perf::MEM_MMAP_COUNT>(), 67u);
        CHECK(s[::crucible::perf::SCHED_CTX_VOL] == 12345u);
        CHECK(s[::crucible::perf::MEM_MMAP_COUNT] == 67u);
    }
}

// The array clobber stops the optimizer eliding writes into a buffer a
// benchmark has filled.  That it succeeds cannot be asserted from here,
// because the property is the absence of an elision; the blocking comes
// from an attribute on the empty function body, and the alternative of
// an inline-asm memory clobber was dropped because that idiom miscompiles
// under this compiler.
//
// What the tests below can hold the function to is the rest of its
// contract: callable on every element type and container a benchmark
// would pass, noexcept, and leaving the contents exactly as they were.

void test_clobber_array_noexcept() {
    using std::is_same_v;

    ::fixy::FixedArray<int, 4> arr_int{1, 2, 3, 4};
    static_assert(noexcept(bench::clobber_array(arr_int.view())));

    ::fixy::FixedArray<int, 4> const arr_const{1, 2, 3, 4};
    static_assert(noexcept(bench::clobber_array(arr_const.view())));

    static_assert(is_same_v<decltype(bench::clobber_array(arr_int.view())), void>);
    static_assert(is_same_v<decltype(bench::clobber_array(arr_const.view())), void>);
}

void test_clobber_array_does_not_mutate() {
    ::fixy::FixedArray<int, 5> data{10, 20, 30, 40, 50};
    bench::clobber_array(data.view());
    CHECK(data.at(::fixy::index<0>()) == 10);
    CHECK(data.at(::fixy::index<1>()) == 20);
    CHECK(data.at(::fixy::index<2>()) == 30);
    CHECK(data.at(::fixy::index<3>()) == 40);
    CHECK(data.at(::fixy::index<4>()) == 50);

    // The same data through a View of const elements.
    bench::clobber_array(::fixy::View<int const>{data.view()});
    CHECK(data.at(::fixy::index<0>()) == 10);
    CHECK(data.at(::fixy::index<4>()) == 50);
}

void test_clobber_array_various_types() {
    // These three doubles are exact in binary, so a change of any kind
    // would show even through the tolerance comparator.
    auto dbls =
        ::fixy::mint_keyed(::fixy::fixed_array_owner<double, 3>, ::fixy::FixedArray<double, 3>{1.5, -2.25, 3.125});
    dbls.with_mut([](auto cells) noexcept { bench::clobber_array(cells); });
    CHECK(approx(dbls.read(::fixy::index<0>()), 1.5));
    CHECK(approx(dbls.read(::fixy::index<1>()), -2.25));
    CHECK(approx(dbls.read(::fixy::index<2>()), 3.125));

    struct Pair {
        int a = 0;
        double b = 0.0;
    };
    ::fixy::FixedArray<Pair, 3> pairs{Pair{1, 1.5}, Pair{2, 2.5}, Pair{3, 3.5}};
    bench::clobber_array(pairs.view());
    CHECK(pairs.at(::fixy::index<0>()).a == 1);
    CHECK(approx(pairs.at(::fixy::index<2>()).b, 3.5));

    // The element type a benchmark's timestamp buffer actually uses.
    ::fixy::FixedArray<std::uint64_t, 8> cycles{};
    for (::fixy::Index<8> const index : cycles.indices()) {
        cycles.set(index, index.raw() * 100);
    }
    bench::clobber_array(cycles.view());
    for (::fixy::Index<8> const index : cycles.indices()) {
        CHECK(cycles.at(index) == index.raw() * 100);
    }
}

void test_clobber_array_empty_and_single() {
    // A zero-length array is not permitted, so the empty run is a window of
    // length zero over a one-element one.
    static_cast<void>(::fixy::build_fixed_array<int, 1>([](auto cells) noexcept {
        auto const empty = ::fixy::take_window(std::move(cells), 0, 0).expect("an empty window");
        CHECK(empty.size() == 0);
        bench::clobber_array(empty);
        CHECK(empty.size() == 0);
    }));

    ::fixy::FixedArray<int, 1> one{42};
    bench::clobber_array(one.view());
    CHECK(one.at(::fixy::index<0>()) == 42);
}

void test_clobber_array_source_container_diversity() {
    {
        ::fixy::FixedArray<int, 3> a{7, 8, 9};
        bench::clobber_array(a.view());
        CHECK(a.at(::fixy::index<1>()) == 8);
    }

    {
        ::fixy::HeapArray<int> v = ::fixy::mint_heap_array_with<int>(
            ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<int>::constant<4>(),
            [](std::size_t position) noexcept { return static_cast<int>(position + 1) * 100; });
        bench::clobber_array(v.view());
        CHECK(v.size() == 4);
        CHECK(*v.get(2).expect("a position below the count") == 300);
    }

    {
        constexpr std::size_t N = 16;
        ::fixy::HeapArray<int> heap = ::fixy::mint_heap_array_with<int>(
            ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<int>::constant<N>(),
            [](std::size_t position) noexcept { return static_cast<int>(position); });
        bench::clobber_array(::fixy::View<int const>{heap.view()});
        CHECK(*heap.get(5).expect("a position below the count") == 5);
        CHECK(*heap.get(15).expect("a position below the count") == 15);
    }
}

// The sink of a timed body (the sink of bench/bench_harness.h).  An integer,
// an enumeration and a pointer take a general register, a float and a double
// a vector register, a small class whose copy is a copy of its bytes a
// general register or memory, and each other type memory.  Each form changes
// no bit of its value, the const form and the form that is not const.  That
// the optimizer keeps the computation of a value is the absence of an
// elision, so a run cannot show it.  The commit of the sink gives the
// disassembly of such a loop.
enum class SinkProbe : std::uint8_t {
    First = 3,
    Second = 7,
};

struct ThreeBytes {
    std::uint8_t first = 1;
    std::uint8_t second = 2;
    std::uint8_t third = 3;
};

struct TwoWords {
    std::uint32_t low = 5;
    std::uint32_t high = 9;
};

void test_sink_keeps_each_value() {
    using bench::SinkOperand;
    static_assert(bench::sink_operand_of<std::uint64_t> == SinkOperand::GeneralRegister);
    static_assert(bench::sink_operand_of<bool> == SinkOperand::GeneralRegister);
    static_assert(bench::sink_operand_of<SinkProbe> == SinkOperand::GeneralRegister);
    static_assert(bench::sink_operand_of<int const*> == SinkOperand::GeneralRegister);
    static_assert(bench::sink_operand_of<float> == SinkOperand::VectorRegister);
    static_assert(bench::sink_operand_of<double> == SinkOperand::VectorRegister);
    static_assert(bench::sink_operand_of<TwoWords> == SinkOperand::RegisterOrMemory);
    static_assert(bench::sink_operand_of<long double> == SinkOperand::Memory);
    static_assert(bench::sink_operand_of<ThreeBytes> == SinkOperand::Memory);
    static_assert(bench::sink_operand_of<::fixy::FixedArray<std::uint64_t, 64>> == SinkOperand::Memory);

    ::fixy::check::run_counted_checks(kTest, "test_sink_keeps_each_value", [](::fixy::check::Tally& checks) noexcept {
        std::uint64_t word = 0x0123456789ABCDEFULL;
        static_assert(noexcept(bench::do_not_optimize(word)));
        static_assert(std::is_same_v<decltype(bench::do_not_optimize(word)), void>);
        bench::do_not_optimize(word);
        bench::do_not_optimize(word + 1);
        CRUCIBLE_TEST_EXPECT(checks, word == 0x0123456789ABCDEFULL);

        SinkProbe probe = SinkProbe::Second;
        bench::do_not_optimize(probe);
        CRUCIBLE_TEST_EXPECT(checks, probe == SinkProbe::Second);

        TwoWords pair{};
        bench::do_not_optimize(pair);
        bench::do_not_optimize(TwoWords{});
        CRUCIBLE_TEST_EXPECT(checks, pair.low == 5 && pair.high == 9);

        // The bits of a float and of a double, so the compare is exact.
        float ratio = 0.375f;
        double scale = -2.25;
        bench::do_not_optimize(ratio);
        bench::do_not_optimize(scale);
        CRUCIBLE_TEST_EXPECT(checks, ::fixy::bit_cast<std::uint32_t>(ratio) == ::fixy::bit_cast<std::uint32_t>(0.375f));
        CRUCIBLE_TEST_EXPECT(checks, ::fixy::bit_cast<std::uint64_t>(scale) == ::fixy::bit_cast<std::uint64_t>(-2.25));

        ThreeBytes three{};
        bench::do_not_optimize(three);
        bench::do_not_optimize(ThreeBytes{});
        CRUCIBLE_TEST_EXPECT(checks, three.first == 1 && three.second == 2 && three.third == 3);

        ::fixy::FixedArray<std::uint64_t, 64> words{};
        for (::fixy::Index<64> const index : words.indices())
            words.set(index, index.raw() * 3);
        bench::do_not_optimize(words);
        ::fixy::FixedArray<std::uint64_t, 64> const& read = words;
        bench::do_not_optimize(read);
        for (::fixy::Index<64> const index : words.indices()) {
            CRUCIBLE_TEST_EXPECT(checks, words.at(index) == index.raw() * 3);
        }

        // A loop that gives its sum to the form that is not const computes each
        // sum, so the last sum is the sum of each step.
        std::uint64_t sum = 0;
        for (std::uint64_t step = 0; step < 1000; ++step) {
            sum += step;
            bench::do_not_optimize(sum);
        }
        CRUCIBLE_TEST_EXPECT(checks, sum == 499500u);
    });
}

// A row whose median call takes less than kCycleFloor cycles of the TSC is
// not valid (the cycle floor of bench/bench_harness.h).  One cycle a call is
// the time of a body with one load, so the floor does not mark it.  A report
// with no calibration of the TSC has no cycles, and the floor does not judge
// it.  The time of a real body changes with the load of the host, so each
// report here states its cycles.  The probe of test/bench_windows compiles a
// body that loses its work, and its check reads the timed loop.  The input
// sink of an object in memory changes no bit of the object.
void test_cycle_floor_marks_a_row() {
    ::fixy::check::run_counted_checks(kTest, "test_cycle_floor_marks_a_row", [](::fixy::check::Tally& checks) noexcept {
        bench::Report lost_work{};
        lost_work.p50_cycles = 0.49;
        CRUCIBLE_TEST_EXPECT(checks, lost_work.is_below_cycle_floor());
        bench::Report one_load{};
        one_load.p50_cycles = 0.99;
        CRUCIBLE_TEST_EXPECT(checks, !one_load.is_below_cycle_floor());
        bench::Report at_the_floor{};
        at_the_floor.p50_cycles = bench::kCycleFloor;
        CRUCIBLE_TEST_EXPECT(checks, !at_the_floor.is_below_cycle_floor());
        bench::Report not_calibrated{};
        CRUCIBLE_TEST_EXPECT(checks, !not_calibrated.is_below_cycle_floor());

        std::uint64_t cell = 0x5A5A5A5A5A5A5A5AULL;
        static_assert(noexcept(bench::mark_changed(cell)));
        bench::mark_changed(cell);
        CRUCIBLE_TEST_EXPECT(checks, cell == 0x5A5A5A5A5A5A5A5AULL);
        TwoWords pair{};
        bench::mark_changed(pair);
        CRUCIBLE_TEST_EXPECT(checks, pair.low == 5 && pair.high == 9);
    });
}

// A report shows the share of its mispredicted indirect branches, and a share over
// kIndirectMissBound marks its row.  A report with few branches for its calls, and a
// report with no count, show no share and get no mark.
void test_indirect_branches_mark_a_row() {
    ::fixy::check::run_counted_checks(
        kTest, "test_indirect_branches_mark_a_row", [](::fixy::check::Tally& checks) noexcept {
            auto const report_of = [](std::uint64_t retired, std::uint64_t mispredicted,
                                      std::size_t samples = 1000) noexcept {
                bench::Report report{};
                report.pct.n = samples;
                report.batch = 4;
                report.keep_branches(
                    ::fixy::some(bench::IndirectBranches{.retired = retired, .mispredicted = mispredicted}));
                return report;
            };
            bench::Report const missed = report_of(4000, 2000);
            double const share = missed.indirect_miss_share().value_or(0.0);
            CRUCIBLE_TEST_EXPECT(checks, share > 0.499 && share < 0.501);
            CRUCIBLE_TEST_EXPECT(checks, missed.has_mispredicted_calls());
            bench::Report const at_the_bound = report_of(4000, 40);
            CRUCIBLE_TEST_EXPECT(checks, at_the_bound.indirect_miss_share().is_some());
            CRUCIBLE_TEST_EXPECT(checks, !at_the_bound.has_mispredicted_calls());
            bench::Report const few = report_of(bench::kLeastBranches - 1, bench::kLeastBranches - 1);
            CRUCIBLE_TEST_EXPECT(checks, few.indirect_miss_share().is_none() && !few.has_mispredicted_calls());
            bench::Report const rare = report_of(4000, 4000, 1000000);
            CRUCIBLE_TEST_EXPECT(checks, rare.indirect_miss_share().is_none() && !rare.has_mispredicted_calls());
            bench::Report const not_counted{};
            CRUCIBLE_TEST_EXPECT(checks, not_counted.counted_branches().is_none() && few.counted_branches().is_some());
            CRUCIBLE_TEST_EXPECT(checks,
                                 not_counted.indirect_miss_share().is_none() && !not_counted.has_mispredicted_calls());
        });
}

// One of the functions that the next test calls through an address.
template <std::uint64_t Step>
[[nodiscard, gnu::noinline]] std::uint64_t add_step(std::uint64_t sum) noexcept {
    return sum + Step;
}

// A Run counts the indirect branches of its body.  The body takes the target of each
// call from a random number, so no processor predicts the calls, and the row has the
// mark.  A host with no counter gives no share.  The counter of a virtual machine can
// lose the events of a run, and the row then shows no share too.
void test_run_counts_mispredicted_calls() {
    ::fixy::check::run_counted_checks(
        kTest, "test_run_counts_mispredicted_calls", [](::fixy::check::Tally& checks) noexcept {
            using StepCall = ::fixy::CallRef<std::uint64_t(std::uint64_t) noexcept>;
            StepCall const by_one = StepCall::of<&add_step<1>>();
            StepCall const by_three = StepCall::of<&add_step<3>>();
            StepCall const by_five = StepCall::of<&add_step<5>>();
            StepCall const by_seven = StepCall::of<&add_step<7>>();
            ::fixy::FixedArray<::fixy::Ref<StepCall const>, 4> steps{
                ::fixy::erase_brand(::fixy::to(by_one)), ::fixy::erase_brand(::fixy::to(by_three)),
                ::fixy::erase_brand(::fixy::to(by_five)), ::fixy::erase_brand(::fixy::to(by_seven))};
            // The compiler does not know the targets after the sink, so each call stays
            // a call through an address.
            bench::mark_changed(steps);
            std::uint64_t random = 88172645463325252ULL;
            std::uint64_t sum = 0;
            bench::Report const report = bench::Run("random calls").samples(2000).batch(8).measure([&]() noexcept {
                random ^= random << 13;
                random ^= random >> 7;
                random ^= random << 17;
                sum = (*steps.at(::foundation::core::Index<4>::mask(random >> 32)))(sum);
            });
            CRUCIBLE_TEST_EXPECT(checks, sum != 0);
            CRUCIBLE_TEST_EXPECT(checks, report.indirect_miss_share().is_none() || report.has_mispredicted_calls());
        });
}

// A row through measure_with holds its state for the run, calls the body on
// it once for each iteration, and gives the state back beside the report.
// The count of the calls is the warmup and the timed iterations, so it is at
// least the count of the samples.
void test_measure_with_gives_the_state_back() {
    ::fixy::check::run_counted_checks(
        kTest, "test_measure_with_gives_the_state_back", [](::fixy::check::Tally& checks) noexcept {
            auto [report, calls] = bench::measure_with(bench::Run("state").samples(8).warmup(2), std::uint64_t{0},
                                                       [](std::uint64_t& count) noexcept {
                                                           ++count;
                                                           bench::mark_changed(count);
                                                       });
            CRUCIBLE_TEST_EXPECT(checks, calls >= 10);
            CRUCIBLE_TEST_EXPECT(checks, report.pct.p50 >= 0.0);
        });
}

// The page offsets of the frames in which the body of a Run ran, each one
// time, in the order of their first call.
struct FramePlaces {
    ::fixy::FixedList<std::uint64_t, 8> offsets{};
};

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[reads-addresses-stack]: the test reads the addresses of stack frames and of a home of a row")

// The page offset of an address.
[[nodiscard]] std::uint64_t page_offset_of(void const* address) noexcept {
    return std::bit_cast<std::uintptr_t>(address) % bench::kRowHomeBytes;
}

// The page offset of an object.
template <typename T>
[[nodiscard]] std::uint64_t page_offset_of_object(T const& object) noexcept {
    return page_offset_of(&object);
}

// Keeps the page offset of the frame of the caller, one time.  The function
// is always inline, so the frame is the frame of its caller.
[[gnu::always_inline]] inline void note_frame(FramePlaces& places) noexcept {
    const std::uint64_t offset = page_offset_of(__builtin_frame_address(0));
    for (std::uint64_t const known : places.offsets) {
        if (known == offset) return;
    }
    static_cast<void>(places.offsets.append(offset));
}

// A body of a Run with its state on the stack, which keeps the page offset of
// its frame in places.  Each call gives a closure of the same type.
[[nodiscard]] auto plain_frame_body(FramePlaces& places) noexcept {
    return [&places]() noexcept { note_frame(places); };
}

// Calls measure from a frame that is about one kilobyte deeper on the stack.
template <typename Measure>
[[gnu::noinline]] bench::Report measure_deeper(Measure const& measure) {
    ::fixy::FixedArray<std::uint8_t, 1000> pad{};
    bench::mark_changed(pad);
    return measure();
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// True when the two records hold the same offsets in the same order.
[[nodiscard]] bool has_same_places(FramePlaces const& first, FramePlaces const& second) noexcept {
    if (first.offsets.size() != second.offsets.size()) return false;
    for (std::size_t position = 0; position < first.offsets.size(); ++position) {
        if (*first.offsets.get(position).expect("the position is below the size")
            != *second.offsets.get(position).expect("the two sizes are equal"))
            return false;
    }
    return true;
}

// A home of a row starts at a page, and its step runs in frames at the same
// page offsets when the caller of the Run is at two depths of the stack (the
// home of a row of bench/bench_harness.h).  A body with its state on the
// stack runs at page offsets that move with the depth, so the test can see a
// move.
void test_row_home_holds_fixed_page_offsets() {
    ::fixy::check::run_counted_checks(
        kTest, "test_row_home_holds_fixed_page_offsets", [](::fixy::check::Tally& checks) noexcept {
            auto home = bench::build_row_home([]() noexcept { return FramePlaces{}; },
                                              [](FramePlaces& places) noexcept { note_frame(places); });
            CRUCIBLE_TEST_EXPECT(checks, page_offset_of_object(home->state) == 0);
            bench::Run run{"frame of a home"};
            static_cast<void>(run.samples(16).warmup(1).batch(1).no_pin());

            static_cast<void>(run.measure(*home));
            const FramePlaces home_at_top = home->state;
            home->state = FramePlaces{};
            static_cast<void>(measure_deeper([&run, &home]() { return run.measure(*home); }));
            CRUCIBLE_TEST_EXPECT(checks, home_at_top.offsets.size() != 0);
            CRUCIBLE_TEST_EXPECT(checks, has_same_places(home_at_top, home->state));

            FramePlaces plain_at_top{};
            static_cast<void>(run.measure(plain_frame_body(plain_at_top)));
            FramePlaces plain_deeper{};
            static_cast<void>(
                measure_deeper([&run, &plain_deeper]() { return run.measure(plain_frame_body(plain_deeper)); }));
            CRUCIBLE_TEST_EXPECT(checks, plain_at_top.offsets.size() != 0);
            CRUCIBLE_TEST_EXPECT(checks, !has_same_places(plain_at_top, plain_deeper));
        });
}

// The calls of the step of test_run_in_home_times_a_home, and the calls in
// which the state of the step was not at the start of a page.
std::uint64_t g_home_step_calls = 0;
std::uint64_t g_home_state_misplaced = 0;

// run_in_home builds the home of a row at a page, and times the step on the
// state of that home.
void test_run_in_home_times_a_home() {
    ::fixy::check::run_counted_checks(
        kTest, "test_run_in_home_times_a_home", [](::fixy::check::Tally& checks) noexcept {
            g_home_step_calls = 0;
            g_home_state_misplaced = 0;
            const bench::Report report = bench::run_in_home(
                "home of a row", []() noexcept { return std::uint64_t{0}; },
                [](std::uint64_t& count) noexcept {
                    ++count;
                    bench::mark_changed(count);
                    ++g_home_step_calls;
                    g_home_state_misplaced += page_offset_of_object(count) == 0 ? std::uint64_t{0} : std::uint64_t{1};
                });
            CRUCIBLE_TEST_EXPECT(checks, g_home_step_calls >= report.samples.size());
            CRUCIBLE_TEST_EXPECT(checks, report.samples.size() != 0);
            CRUCIBLE_TEST_EXPECT(checks, g_home_state_misplaced == 0);
        });
}

// The number of CPUs in the affinity of the calling thread, or zero when
// the kernel refuses the query.
std::size_t affinity_cpu_count() {
    cpu_set_t set{};
    if (::sched_getaffinity(0, sizeof(set), &set) != 0) return 0;
    return static_cast<std::size_t>(CPU_COUNT(&set));
}

// The affinity count that a worker thread started from the calling thread
// sees.  A new thread inherits the affinity of the thread that starts it.
std::size_t worker_affinity_cpu_count() {
    std::size_t worker_count = 0;
    std::jthread worker{[&worker_count] { worker_count = affinity_cpu_count(); }};
    worker.join();
    return worker_count;
}

// The body of a Run runs under the pin to one CPU, and the thread gets back
// its affinity when the measurement ends.  The pin goes through the gated
// door of fixy/os/Sched.h, which records a pin event, so a CpuPinned proof
// of an earlier pin on the thread stops being in force.  The proof check
// runs on a thread of its own, so the pin of the proof to CPU 0 does not
// stay on the thread of the other checks.  A cpuset without CPU 0 refuses
// the proof, and that check then does nothing.
void test_run_pins_through_the_door_and_restores() {
    const std::size_t unpinned_count = affinity_cpu_count();
    std::size_t body_cpu_count = 0;
    const bench::Report pinned = bench::Run("one cpu").samples(8).warmup(1).measure(
        [&body_cpu_count]() noexcept { body_cpu_count = affinity_cpu_count(); });
    if (pinned.pinned_cpu.is_some()) CHECK(body_cpu_count == 1u);
    CHECK(affinity_cpu_count() == unpinned_count);

    bool was_proof_checked = false;
    bool is_proof_in_force = true;
    std::jthread proof_thread{[&was_proof_checked, &is_proof_in_force]() noexcept {
        const ::fixy::BgLoadCtx background{::foundation::effects::testing::bg()};
        auto proof = ::fixy::sched::mint_affinity<::foundation::algebra::lattices::AffinityMask::single(0)>(
            background, crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>);
        if (proof.is_err()) return;
        const bench::Report report = bench::Run("pin event").samples(8).warmup(1).measure([]() noexcept {});
        if (report.pinned_cpu.is_none()) return;
        was_proof_checked = true;
        is_proof_in_force = std::move(proof).expect("the test above found the pin").is_in_force();
    }};
    proof_thread.join();
    if (was_proof_checked) CHECK(!is_proof_in_force);
}

// Run::fan_out starts the measuring thread on a CPU that isolcpus did not
// isolate, and keeps the affinity of the thread, so a worker that the body
// starts can use each CPU of that affinity.  Under the default pin each
// worker gets the one CPU of the pin.  A pin from pin_calling_thread holds
// until restore() gives the affinity back.
void test_fan_out_keeps_the_worker_affinity() {
    constexpr ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::fixy::AffinityMask allowed = bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
    const ::fixy::AffinityMask isolated = (*bench::detail::harness_topology()).isolated_cpus();
    std::size_t free_cpus = 0;
    for (const ::fixy::CpuIndex cpu : allowed) {
        if (!isolated.holds(cpu)) ++free_cpus;
    }
    const std::size_t unpinned_count = affinity_cpu_count();

    std::size_t fanned_worker_count = 0;
    const bench::Report fanned = bench::Run("fan out").fan_out().samples(8).warmup(1).measure(
        [&fanned_worker_count]() noexcept { fanned_worker_count = worker_affinity_cpu_count(); });
    if (free_cpus > 0) {
        CHECK(fanned.pinned_cpu_count == free_cpus);
        CHECK(fanned.pinned_cpu.is_none());
        CHECK(fanned_worker_count == unpinned_count);
    } else {
        // A claim of loop bench: each allowed CPU is isolated, so the measuring
        // thread takes the core of slot 0, and the count is the count of the
        // cores of the claim.
        const bench::Cores claim = bench::Cores::of_calling_thread();
        CHECK(fanned.pinned_cpu_count == claim.count());
        CHECK(fanned.pinned_cpu == claim.of_slot(bench::kMeasuringSlot));
    }
    CHECK(affinity_cpu_count() == unpinned_count);

    std::size_t pinned_worker_count = 0;
    const bench::Report pinned = bench::Run("one cpu").samples(8).warmup(1).measure(
        [&pinned_worker_count]() noexcept { pinned_worker_count = worker_affinity_cpu_count(); });
    if (pinned.pinned_cpu.is_some()) {
        CHECK(pinned.pinned_cpu_count == 1u);
        CHECK(pinned_worker_count == 1u);
    }

    bench::Run::PinResult held = bench::Run("held pin").pin_calling_thread();
    if (held.cpu.is_some()) {
        CHECK(affinity_cpu_count() == 1u);
        CHECK(held.restore().is_ok());
    }
    CHECK(affinity_cpu_count() == unpinned_count);

    // The end of a result restores a pin that no code restored.
    {
        const bench::Run::PinResult ended = bench::Run("pin of a scope").pin_calling_thread();
        if (ended.cpu.is_some()) CHECK(affinity_cpu_count() == 1u);
    }
    CHECK(affinity_cpu_count() == unpinned_count);
}

// The core of a run stays in the affinity of the process.  Two benches that
// loop bench gives the cores 224 and 226 measure on those two cores, also when
// CRUCIBLE_BENCH_CORE names a third core, and a core that the affinity holds
// is taken as asked.  The masks are planted, so the test reads no affinity of
// the host.
// Runs a body on a thread of its own, through the joined thread door of the
// base, and joins the thread.  The join orders each write of the body before
// the return, so the body can borrow the locals of its caller.
template <class Body>
void run_on_own_thread(Body body) {
    namespace eff = ::foundation::effects;
    using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    ::fixy::thread::run_joined(Starter{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, std::move(body))
        .expect("the thread door starts a thread with the default options");
}

// The planted mask of the CPUs from first to last, both included, in steps of
// step.  Complexity: linear in the CPUs of the range.
[[nodiscard]] ::fixy::AffinityMask planted_cpus(std::uint16_t first, std::uint16_t last, std::uint16_t step) {
    ::fixy::AffinityMask cpus{};
    for (std::uint32_t cpu = first; cpu <= last; cpu += step)
        cpus = ::fixy::AffinityLattice::join(cpus,
                                             ::fixy::AffinityMask::single(::fixy::wrapping_narrow<std::uint16_t>(cpu)));
    return cpus;
}

// The planted mask of a list of CPUs, each below the capacity of a mask.
template <class... Listed>
[[nodiscard]] ::fixy::AffinityMask planted_list(Listed... listed) {
    ::fixy::AffinityMask cpus{};
    ((cpus = ::fixy::AffinityLattice::join(
          cpus, ::fixy::AffinityMask::single(::fixy::wrapping_narrow<std::uint16_t>(listed)))),
     ...);
    return cpus;
}

// True when the mask holds the CPU of the number.
[[nodiscard]] bool has_cpu(::fixy::AffinityMask const& cpus, std::uint32_t number) {
    return cpus.holds(::fixy::CpuIndex{number});
}

// The cores of a planted run: the isolated CPUs of the affinity, in the order
// of a planted order of loop bench.
[[nodiscard]] bench::Cores planted_cores_in(::fixy::AffinityMask const& allowed, ::fixy::AffinityMask const& isolated,
                                            bench::CoreOrder const& order) {
    return bench::Cores::of(::fixy::side_as<bench::side::AllowedCpus>(allowed),
                            ::fixy::side_as<bench::side::IsolatedCpus>(isolated), order);
}

// The cores of a planted run with no order of loop bench, in ascending order.
[[nodiscard]] bench::Cores planted_cores(::fixy::AffinityMask const& allowed, ::fixy::AffinityMask const& isolated) {
    return planted_cores_in(allowed, isolated, bench::CoreOrder{});
}

// The isolated CPUs of the bench VM: the even CPUs 224 to 254.
[[nodiscard]] ::fixy::AffinityMask planted_isolated() { return planted_cpus(224, 254, 2); }

// The core of a planted run, as a number for a check, or -1 for no core.
[[nodiscard]] std::int64_t core_of_run(::fixy::AffinityMask const& allowed, ::fixy::Option<::fixy::CpuIndex> asked) {
    return bench::printed_cpu(bench::detail::core_of_run(planted_cores(allowed, planted_isolated()), allowed, asked));
}

// The asked core of the number.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> asked_cpu(std::uint32_t number) {
    return ::fixy::Option<::fixy::CpuIndex>::some(::fixy::CpuIndex{number});
}

void test_core_of_run_stays_in_the_affinity() {
    ::fixy::AffinityMask const first = planted_list(224);
    ::fixy::AffinityMask const second = planted_list(226);
    CHECK(core_of_run(first, ::fixy::none) == 224);
    CHECK(core_of_run(second, ::fixy::none) == 226);
    CHECK(core_of_run(first, asked_cpu(246)) == 224);
    CHECK(core_of_run(second, asked_cpu(246)) == 226);
    CHECK(core_of_run(first, asked_cpu(246)) != core_of_run(second, asked_cpu(246)));
    ::fixy::AffinityMask const both = planted_list(224, 226);
    CHECK(core_of_run(both, asked_cpu(226)) == 226);
    CHECK(core_of_run(::fixy::AffinityMask{}, asked_cpu(224)) == -1);
}

// A claim of loop bench of four cores, 240 to 246, as the affinity of the
// process.  The measuring thread takes the first core, each slot takes its own
// core, and no slot past the claim gets one.  Two claims at the same time give
// no core to two threads.  An affinity with no isolated CPU, as under ctest,
// gives no core to any slot.
void test_slots_take_distinct_cores() {
    ::fixy::AffinityMask const claim = planted_cpus(240, 246, 2);
    const bench::Cores cores = planted_cores(claim, planted_isolated());
    CHECK(cores.count() == 4u);
    CHECK(core_of_run(claim, ::fixy::none) == 240);
    const auto core_of_slot = [&cores](std::uint32_t slot) noexcept {
        return bench::printed_cpu(cores.of_slot(bench::ThreadSlot{slot}));
    };
    CHECK(core_of_slot(0) == 240 && core_of_slot(1) == 242 && core_of_slot(2) == 244 && core_of_slot(3) == 246);
    CHECK(core_of_slot(4) == -1);

    ::fixy::AffinityMask const other = planted_list(224, 226);
    const bench::Cores second = planted_cores(other, planted_isolated());
    for (std::uint32_t slot = 0; slot < 2; ++slot) {
        CHECK(second.of_slot(bench::ThreadSlot{slot}).is_none_or([&claim](::fixy::CpuIndex cpu) noexcept {
            return !claim.holds(cpu);
        }));
    }

    ::fixy::AffinityMask const shared = ::fixy::AffinityMask::range(0, 223);
    const bench::Cores none = planted_cores(shared, planted_isolated());
    CHECK(none.count() == 0u);
    CHECK(none.of_slot(bench::kMeasuringSlot).is_none());
}

// The order of a text of loop bench, or an empty order with a failed check
// when the parse refuses the text.
[[nodiscard]] bench::CoreOrder planted_order(::fixy::TextView text) {
    ::fixy::Option<bench::CoreOrder> parsed = bench::parse_core_order(text);
    CHECK(parsed.is_some());
    return std::move(parsed).value_or(bench::CoreOrder{});
}

// The CPU of a slot of a planted run, or -1 past the last slot.
[[nodiscard]] std::int64_t core_at(bench::Cores const& cores, bench::ThreadSlot slot) noexcept {
    return bench::printed_cpu(cores.of_slot(slot));
}

// A claim of loop bench of the cores 240 to 246, with the order "246,240,244"
// of the steal record.  Slot 0, the measuring thread, takes cpu246, the first
// core of the order, and the core of the run with no asked core is cpu246.
// The slots then take 240 and 244, and the core that the order does not name,
// 242, comes last.  An order that names a CPU outside the claim skips it.  A
// text with no number, a number that parse() refuses, a CPU past the last CPU
// of a mask, or a CPU twice is refused.  An empty text is an empty order.
void test_slots_follow_the_order_of_the_claim() {
    using Slot = bench::ThreadSlot;
    ::fixy::AffinityMask const claim = planted_cpus(240, 246, 2);
    const bench::Cores ordered = planted_cores_in(claim, planted_isolated(), planted_order("246,240,244"));
    CHECK(ordered.count() == 4u && ordered.source() == bench::SlotOrder::Claim);
    CHECK(core_at(ordered, bench::kMeasuringSlot) == 246);
    CHECK(core_at(ordered, Slot{1}) == 240 && core_at(ordered, Slot{2}) == 244 && core_at(ordered, Slot{3}) == 242);
    CHECK(core_at(ordered, Slot{4}) == -1);
    CHECK(bench::printed_cpu(bench::detail::core_of_run(ordered, claim, ::fixy::none)) == 246);
    ::fixy::AffinityMask const later = ordered.from_slot(Slot{1});
    CHECK(later.popcount() == 3u && !has_cpu(later, 246) && has_cpu(later, 242));
    const bench::Spread spread = bench::Spread::of_claim(ordered);
    CHECK(bench::printed_cpu(spread.of_slot(bench::kMeasuringSlot)) == 246);
    CHECK(bench::printed_cpu(spread.of_slot(Slot{3})) == 242);

    const bench::Cores outside = planted_cores_in(claim, planted_isolated(), planted_order("250,242"));
    CHECK(outside.source() == bench::SlotOrder::Claim && core_at(outside, bench::kMeasuringSlot) == 242);
    CHECK(core_at(outside, Slot{1}) == 240 && core_at(outside, Slot{3}) == 246 && outside.count() == 4u);

    const bench::Cores ascending = planted_cores(claim, planted_isolated());
    CHECK(ascending.source() == bench::SlotOrder::Ascending && core_at(ascending, bench::kMeasuringSlot) == 240);

    CHECK(planted_order("").size() == 0u);
    CHECK(planted_order("7").size() == 1u);
    CHECK(bench::parse_core_order("240,,242").is_none());
    CHECK(bench::parse_core_order("240,").is_none());
    CHECK(bench::parse_core_order(",240").is_none());
    CHECK(bench::parse_core_order("240;242").is_none());
    CHECK(bench::parse_core_order(" 240").is_none());
    CHECK(bench::parse_core_order("240,240").is_none());
    CHECK(bench::parse_core_order("1024").is_none());
    CHECK(bench::parse_core_order("-1").is_none());
}

// The CPU of a slot of a spread, or -1 past the last slot.
[[nodiscard]] std::int64_t cpu_at(bench::Spread const& spread, bench::ThreadSlot slot) noexcept {
    return bench::printed_cpu(spread.of_slot(slot));
}

// The spread of a run with no claim takes one CPU of each core first, then
// the SMT siblings, and the core of cpu0 last in each rank.  The shared CPUs
// of luks-a are 0 to 223, with the siblings 2k and 2k + 1: a run of 32
// threads takes the even CPUs 2 to 64, a run of 112 threads takes each core
// with cpu0 last, and slot 112 takes cpu3.  The bench host has 384 CPUs, with
// the sibling of CPU c at c + 192: slots 0 to 191 take the cores of the two
// sockets, and a run of 224 threads takes 32 siblings last.  A CPU whose
// lower sibling is not in the affinity is the first CPU of its core.  A host
// whose sysfs gives no group spreads in ascending order.  A claim gives its
// cores in ascending order.
void test_spread_of_a_run() {
    using Slot = bench::ThreadSlot;
    const auto pairs = [](::fixy::CpuIndex cpu) noexcept {
        return ::fixy::AffinityMask::range(::fixy::wrapping_narrow<std::uint16_t>(cpu.raw() & ~1U),
                                           ::fixy::wrapping_narrow<std::uint16_t>(cpu.raw() | 1U));
    };
    ::fixy::AffinityMask const shared = ::fixy::AffinityMask::range(0, 223);
    const bench::Spread luks = bench::Spread::of_topology(shared, pairs);
    CHECK(luks.count() == 224u && luks.source() == bench::SpreadSource::Topology);
    CHECK(cpu_at(luks, Slot{0}) == 2 && cpu_at(luks, Slot{1}) == 4 && cpu_at(luks, Slot{31}) == 64);
    CHECK(cpu_at(luks, Slot{110}) == 222 && cpu_at(luks, Slot{111}) == 0 && cpu_at(luks, Slot{112}) == 3);
    CHECK(cpu_at(luks, Slot{222}) == 223 && cpu_at(luks, Slot{223}) == 1 && cpu_at(luks, Slot{224}) == -1);

    const auto sockets = [](::fixy::CpuIndex cpu) noexcept {
        const std::uint16_t core = ::fixy::wrapping_narrow<std::uint16_t>(cpu.raw() % 192);
        return planted_list(core, core + 192U);
    };
    ::fixy::AffinityMask const host = ::fixy::AffinityMask::range(0, 383);
    const bench::Spread bench_host = bench::Spread::of_topology(host, sockets);
    CHECK(bench_host.count() == 384u);
    CHECK(cpu_at(bench_host, Slot{0}) == 1 && cpu_at(bench_host, Slot{63}) == 64);
    CHECK(cpu_at(bench_host, Slot{190}) == 191 && cpu_at(bench_host, Slot{191}) == 0);
    CHECK(cpu_at(bench_host, Slot{192}) == 193 && cpu_at(bench_host, Slot{223}) == 224);
    CHECK(cpu_at(bench_host, Slot{383}) == 192);

    ::fixy::AffinityMask const odd = planted_list(1, 3, 4);
    const bench::Spread partial = bench::Spread::of_topology(odd, pairs);
    CHECK(partial.count() == 3u && cpu_at(partial, Slot{0}) == 3 && cpu_at(partial, Slot{1}) == 4
          && cpu_at(partial, Slot{2}) == 1);

    const bench::Spread flat =
        bench::Spread::of_topology(odd, [](::fixy::CpuIndex) noexcept { return ::fixy::AffinityMask{}; });
    CHECK(cpu_at(flat, Slot{0}) == 1 && cpu_at(flat, Slot{2}) == 4);

    ::fixy::AffinityMask const claim = planted_cpus(240, 246, 2);
    const bench::Spread claimed = bench::Spread::of_claim(planted_cores(claim, planted_isolated()));
    CHECK(claimed.count() == 4u && claimed.source() == bench::SpreadSource::Claim);
    CHECK(cpu_at(claimed, Slot{0}) == 240 && cpu_at(claimed, Slot{3}) == 246 && cpu_at(claimed, Slot{4}) == -1);
}

// The measuring thread of a fan-out takes the core of slot 0 when each allowed
// CPU is isolated, a claim of loop bench, because no load balancer spreads the
// threads there.  An affinity with a CPU that is not isolated gives no core,
// and the threads spread over those CPUs.  The masks are planted.  The old
// fan-out gave no pin on a claim, so each thread of the body stayed on one
// core.
void test_fan_out_core_of_a_claim() {
    const auto fan_out_core_of = [](::fixy::AffinityMask const& allowed, ::fixy::TextView order) noexcept {
        return bench::printed_cpu(bench::detail::fan_out_core(
            ::fixy::side_as<bench::side::AllowedCpus>(allowed),
            ::fixy::side_as<bench::side::IsolatedCpus>(planted_isolated()), planted_order(order)));
    };
    ::fixy::AffinityMask const claim = planted_list(240, 242, 244);
    CHECK(fan_out_core_of(claim, "244,240,242") == 244);
    CHECK(fan_out_core_of(claim, "") == 240);
    ::fixy::AffinityMask const mixed = ::fixy::AffinityLattice::join(claim, planted_list(2));
    CHECK(fan_out_core_of(mixed, "244,240,242") == -1);
    CHECK(fan_out_core_of(::fixy::AffinityMask{}, "") == -1);
}

// A claim of nine cores of the bench VM spans its two L3 groups, the even CPUs
// 224 to 238 and 240 to 254.  In a claim of eight cores of one group and one
// core of the other, loop bench puts the lone core last in the order of the
// claim, the noisiest core.  The measuring thread of a row takes the core of
// slot 0, the quietest core, and not the lone core.  With no order of loop
// bench, slot 0 is the lowest core.  An empty claim gives none.  The shards of
// a row take the first cores of the order apart from the measuring core.
void test_measuring_core_of_a_claim() {
    const auto measuring_in = [](::fixy::AffinityMask const& claim, ::fixy::TextView order) noexcept {
        return bench::printed_cpu(
            planted_cores_in(claim, planted_isolated(), planted_order(order)).of_slot(bench::kMeasuringSlot));
    };
    ::fixy::AffinityMask const eight_and_one =
        ::fixy::AffinityLattice::join(planted_list(224), planted_cpus(240, 254, 2));
    CHECK(measuring_in(eight_and_one, "242,240,244,246,248,250,252,254,224") == 242);
    CHECK(measuring_in(eight_and_one, "") == 224);
    ::fixy::AffinityMask const one_group = planted_cpus(240, 246, 2);
    CHECK(measuring_in(one_group, "244,240,246,242") == 244);
    CHECK(measuring_in(::fixy::AffinityMask{}, "") == -1);
    ::fixy::AffinityMask const two_apart =
        ::fixy::AffinityLattice::join(planted_list(224, 226), planted_cpus(240, 252, 2));

    using CoreCount = ::fixy::Quantity<::fixy::unit::Element, std::size_t>;
    const bench::Cores ordered = planted_cores_in(two_apart, planted_isolated(), planted_order("246,224,250,240"));
    ::fixy::AffinityMask const shards = ordered.first_slots_apart(::fixy::CpuIndex{224}, CoreCount{2});
    CHECK(shards == planted_list(246, 250));
    ::fixy::AffinityMask const all = ordered.first_slots_apart(::fixy::CpuIndex{224}, CoreCount{64});
    CHECK(all.popcount() == 8u && !has_cpu(all, 224));

    // The L3 group of cpu0 on the host holds cpu0, or sysfs gives no L3.
    ::fixy::AffinityMask const host_group = bench::read_l3_group(::fixy::CpuIndex{0});
    CHECK(host_group.is_empty() || has_cpu(host_group, 0));
}

// The CPU of a thread is field 39 of its stat file, and the fields start after
// the last closing parenthesis, because the name of a thread can hold one.
void test_processor_of_stat() {
    const ::fixy::TextView stat =
        "77 (bad) name) S 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 "
        "29 30 31 32 33 34 35 36 37 38 241 40 41 42\n";
    CHECK(bench::detail::processor_of_stat(stat).value_or(0) == 241u);
    CHECK(bench::detail::processor_of_stat("no parenthesis 1 2 3").is_none());
}

#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
// The top set of the off-CPU spikes of a run counts each event and keeps the
// five longest spikes, longest first, each with its CPU.  A spike that is
// not longer than the shortest kept one of a full set goes, and equal spikes
// keep the order of their arrival.
void test_offcpu_top_keeps_the_longest() {
    bench::detail::OffCpuTop top{};
    CHECK(top.kept == 0u && top.count == 0u);
    constexpr ::fixy::FixedArray<std::uint64_t, 8> kOffNs{40, 10, 90, 10, 70, 5, 90, 20};
    std::uint32_t cpu = 1;
    for (std::uint64_t const off_ns : kOffNs) {
        top.keep(bench::detail::OffCpuSpike{.off_ns = off_ns, .cpu = cpu});
        ++cpu;
    }
    CHECK(top.count == 8u && top.kept == 5u);
    constexpr ::fixy::FixedArray<std::uint64_t, 5> kLongest{90, 90, 70, 40, 20};
    constexpr ::fixy::FixedArray<std::uint32_t, 5> kCpus{3, 7, 5, 1, 8};
    for (auto const place : kLongest.indices()) {
        CHECK(top.longest.at(place).off_ns == kLongest.at(place));
        CHECK(top.longest.at(place).cpu == kCpus.at(place));
    }
}
#endif

// An environment text holds each variable as NAME=VALUE with a zero after
// it.  A variable is found by its whole name: a name that is a prefix of
// another name finds nothing, and a value can be empty or hold an equals
// sign.  The last variable needs no zero after it.
void test_environment_values() {
    ::fixy::FixedText<256> environment{};
    constexpr ::fixy::FixedArray<::fixy::TextView, 5> kVariables{
        ::fixy::TextView{"PATH=/usr/bin"}, ::fixy::TextView{"CRUCIBLE_BENCH_CORE=7"},
        ::fixy::TextView{"CRUCIBLE_BENCH_JSON="}, ::fixy::TextView{"CRUCIBLE_BENCH_HARDENING=a=b"},
        ::fixy::TextView{"CRUCIBLE_BENCH_SAMPLES=300"}};
    std::size_t written = 0;
    for (::fixy::TextView const variable : kVariables) {
        CHECK(environment.append(variable).is_ok());
        ++written;
        if (written < kVariables.size()) CHECK(environment.append('\0').is_ok());
    }
    const auto value_of = [&environment](::fixy::TextView name) noexcept {
        return bench::detail::value_in(environment.view(), name);
    };
    CHECK(value_of("CRUCIBLE_BENCH_CORE").value_or("none") == ::fixy::TextView{"7"});
    CHECK(value_of("CRUCIBLE_BENCH_JSON").value_or("none") == ::fixy::TextView{});
    CHECK(value_of("CRUCIBLE_BENCH_HARDENING").value_or("none") == ::fixy::TextView{"a=b"});
    CHECK(value_of("CRUCIBLE_BENCH_SAMPLES").value_or("none") == ::fixy::TextView{"300"});
    CHECK(value_of("PATH").value_or("none") == ::fixy::TextView{"/usr/bin"});
    CHECK(value_of("CRUCIBLE_BENCH").is_none());
    CHECK(value_of("CRUCIBLE_BENCH_CORE_ORDER").is_none());
    CHECK(value_of("USR").is_none());
    CHECK(bench::detail::value_in(::fixy::TextView{}, "PATH").is_none());
}

// The texts of the columns of a report.  A time takes two decimals in the
// largest unit in which it is at least 1, rounded as printf %.2f rounds the
// exact binary value, and a value whose digits do not fit writes nan.  A
// JSON name escapes each character that a JSON string refuses.  A name holds
// at most kNameBytes bytes, and a longer one ends the process.
void name_of_a_long_text() {
    constexpr ::fixy::TextView kLong{
        "a name of more than 128 bytes, which no row of a bench may take, because the column of the name and the "
        "reader of the JSON tail.."};
    static_cast<void>(bench::name_of(kLong));
}

void test_texts_of_reports() {
    // A text of the base, held while its view is compared.
    const auto is_text = [](auto const& text, ::fixy::TextView expected) noexcept { return text.view() == expected; };
    CHECK(is_text(bench::detail::ns_text(12.345), "12.35ns"));
    CHECK(is_text(bench::detail::ns_text(999.994), "999.99ns"));
    // The unit comes from the value before the rounding, as before.
    CHECK(is_text(bench::detail::ns_text(999.995), "1000.00ns"));
    CHECK(is_text(bench::detail::ns_text(0.0), "0.00ns"));
    CHECK(is_text(bench::detail::ns_text(1500.0), "1.50µs"));
    CHECK(is_text(bench::detail::ns_text(2.5e6), "2.50ms"));
    CHECK(is_text(bench::detail::ns_text(3.0e9), "3.00s"));
    CHECK(is_text(bench::detail::ns_text(1e40), "nans"));
    CHECK(is_text(bench::detail::json_name_of("plain"), "\"plain\""));
    CHECK(is_text(bench::detail::json_name_of("a\"b\\c\n\t\x01"), "\"a\\\"b\\\\c\\n\\t\\u0001\""));
    CHECK(is_text(bench::detail::json_name_of(""), "\"\""));
    CHECK(is_text(bench::format_name("{} P={}", ::fixy::TextView{"single"}, 4), "single P=4"));
    CHECK(is_text(bench::name_of("row"), "row"));
    ::fixy::check::expect_dies(kTest, name_of_a_long_text, ::fixy::TextView{"the name of a bench row holds 129 bytes"});
}

// A scaling_cur_freq file holds the frequency in kHz and a newline.  The
// frequency in Hz is that number times 1000, and a text with no number, a
// sign or an empty text gives 0, as for a CPU with no cpufreq directory.
void test_freq_of_text() {
    CHECK(bench::detail::freq_hz_of_text("3450000\n") == 3450000000u);
    CHECK(bench::detail::freq_hz_of_text("  800000\n") == 800000000u);
    CHECK(bench::detail::freq_hz_of_text("1") == 1000u);
    CHECK(bench::detail::freq_hz_of_text("") == 0u);
    CHECK(bench::detail::freq_hz_of_text("-5\n") == 0u);
    CHECK(bench::detail::freq_hz_of_text("unknown\n") == 0u);
    CHECK(bench::detail::read_cpu_freq_hz(::fixy::none) == 0u);
}

// A worker pins itself to the core of its slot, and a thread that starts
// inside run_on_core takes that core as its affinity and keeps it.  The
// calling thread gets its affinity back after run_on_core.  The core is the
// first CPU of the affinity of the test, so the checks run on each host.  No
// core pins nothing, and a core past the capacity of a mask is refused.
void test_pins_of_the_threads_of_a_run() {
    const std::size_t unpinned_count = affinity_cpu_count();
    const ::fixy::Option<::fixy::CpuIndex> first = []() noexcept {
        constexpr ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
        return bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup)).first();
    }();
    CRUCIBLE_LET_ELSE(first_cpu, ::fixy::Option<::fixy::CpuIndex>{first}, );
    std::size_t worker_count = 0;
    bool is_pinned = false;
    run_on_own_thread([&worker_count, &is_pinned, first_cpu]() noexcept {
        is_pinned = bench::pin_calling_thread_to(first_cpu).is_ok();
        worker_count = affinity_cpu_count();
    });
    CHECK(is_pinned && worker_count == 1u);
    CHECK(bench::pin_calling_thread_to(::fixy::CpuIndex{::fixy::AffinityMask::kEndCore}).is_err());

    std::size_t started_count = 0;
    const std::size_t held_count = bench::run_on_core(first, [&started_count]() noexcept {
        run_on_own_thread([&started_count]() noexcept { started_count = affinity_cpu_count(); });
        return affinity_cpu_count();
    });
    CHECK(held_count == 1u && started_count == 1u);
    CHECK(affinity_cpu_count() == unpinned_count);
    // The one read of the current CPU of the harness gives the core of the
    // hold.
    const ::fixy::Option<::fixy::CpuIndex> held_cpu =
        bench::run_on_core(first, []() noexcept { return bench::detail::calling_cpu(); });
    CHECK(held_cpu == first);
    const std::size_t free_count = bench::run_on_core(::fixy::none, []() noexcept { return affinity_cpu_count(); });
    CHECK(free_count == unpinned_count);
}

// The CPU on which a planted load ran, and the CPU on which its value ended.
struct SetupPlaces {
    ::fixy::Option<::fixy::CpuIndex> loaded_on{};
    ::fixy::Option<::fixy::CpuIndex> ended_on{};
};

// A value that writes down the CPU on which it ends, as the senses of the
// harness free their BPF programs on the CPU of their end.
class PlantedSenses final {
public:
    explicit PlantedSenses(SetupPlaces& places) noexcept : places_{::fixy::erase_brand(::fixy::to(places))} {
        places_->loaded_on = bench::detail::calling_cpu();
    }
    ~PlantedSenses() { places_->ended_on = bench::detail::calling_cpu(); }
    PlantedSenses(PlantedSenses const&) = delete("the planted value ends one time");
    PlantedSenses& operator=(PlantedSenses const&) = delete("the planted value ends one time");

private:
    ::fixy::Ref<SetupPlaces> places_;
};

// The harness loads and frees its BPF programs on the setup core, and the
// measuring thread is on its own core before and after each of the two, with the
// affinity that it had.  With no setup core, both stay on the measuring core.
// The two cores are the first and the last CPU of the affinity of the test.
void test_setup_core_takes_the_load_and_the_free() {
    CHECK(bench::parse_setup_core("224") == ::fixy::Option<::fixy::CpuIndex>::some(::fixy::CpuIndex{224}));
    CHECK(bench::parse_setup_core("").is_none() && bench::parse_setup_core("224,226").is_none());
    CHECK(bench::parse_setup_core("cpu224").is_none());

    constexpr ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::fixy::AffinityMask allowed = bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
    const ::fixy::Option<::fixy::CpuIndex> measuring = allowed.first();
    ::fixy::Option<::fixy::CpuIndex> setup{};
    for (::fixy::CpuIndex const cpu : allowed) {
        setup = ::fixy::some(cpu);
    }
    CHECK(measuring.is_some() && setup.is_some());
    const auto places_with = [measuring](::fixy::Option<::fixy::CpuIndex> named) noexcept {
        SetupPlaces places{};
        const bool is_kept = bench::run_on_core(measuring, [&places, named, measuring]() noexcept {
            const auto is_home = [measuring]() noexcept {
                return bench::detail::calling_cpu() == measuring && affinity_cpu_count() == 1u;
            };
            bool is_home_while_held = false;
            {
                bench::detail::HeldOnSetupCore<PlantedSenses> const held{
                    named, [&places]() noexcept { return PlantedSenses{places}; }};
                is_home_while_held = is_home() && places.ended_on.is_none();
            }
            return is_home_while_held && is_home();
        });
        CHECK(is_kept);
        return places;
    };
    const SetupPlaces moved = places_with(setup);
    CHECK(moved.loaded_on == setup && moved.ended_on == setup);
    const SetupPlaces kept = places_with(::fixy::none);
    CHECK(kept.loaded_on == measuring && kept.ended_on == measuring);
}

// The median and the spread of the medians of the windows of a run, on
// planted medians.  An odd count gives the middle value, and an even count
// the mean of the two middle values, as percentile_interp does.  The spread
// is the largest median minus the smallest, as a part of the median.  Equal
// medians give no spread, and a median of zero gives no spread and no
// division.  The order of the medians changes nothing.
void test_spread_of_planted_windows() {
    const auto spread_of = [](auto const& medians) noexcept { return bench::spread_of_windows(medians.view()); };
    const bench::WindowSpread none = bench::spread_of_windows(::fixy::View<double const>{});
    CHECK(none.windows == 0u && approx(none.median, 0.0) && approx(none.spread, 0.0));

    const bench::WindowSpread one = spread_of(::fixy::FixedArray<double, 1>{10.0});
    CHECK(one.windows == 1u && approx(one.median, 10.0) && approx(one.spread, 0.0));

    const bench::WindowSpread five = spread_of(::fixy::FixedArray<double, 5>{12.0, 10.0, 11.0, 13.0, 14.0});
    CHECK(five.windows == 5u && approx(five.median, 12.0) && approx(five.spread, 4.0 / 12.0));

    const bench::WindowSpread even = spread_of(::fixy::FixedArray<double, 4>{4.0, 2.0, 8.0, 6.0});
    CHECK(even.windows == 4u && approx(even.median, 5.0) && approx(even.spread, 6.0 / 5.0));

    const bench::WindowSpread ties = spread_of(::fixy::FixedArray<double, 5>{3.0, 1.0, 3.0, 2.0, 3.0});
    CHECK(approx(ties.median, 3.0) && approx(ties.spread, 2.0 / 3.0));

    const bench::WindowSpread flat = spread_of(::fixy::FixedArray<double, 3>{5.0, 5.0, 5.0});
    CHECK(approx(flat.median, 5.0) && approx(flat.spread, 0.0));

    const bench::WindowSpread zero = spread_of(::fixy::FixedArray<double, 2>{0.0, 0.0});
    CHECK(zero.windows == 2u && approx(zero.median, 0.0) && approx(zero.spread, 0.0));

    const bench::WindowSpread reversed = spread_of(::fixy::FixedArray<double, 5>{14.0, 13.0, 12.0, 11.0, 10.0});
    CHECK(approx(reversed.median, five.median) && approx(reversed.spread, five.spread));
}

// The median of a part of a run, as the drift and the windows read it, on
// planted samples in the order of a loop.  An even part gives the mean of its
// two middle values, an odd part its middle value, a part of one sample that
// sample, and an empty part 0, as percentile_interp of a sorted part does.
void test_median_of_a_part() {
    ::fixy::FixedArray<double, 6> const samples{5.0, 1.0, 4.0, 2.0, 3.0, 9.0};
    const auto median_of = [&samples](std::size_t first, std::size_t end) noexcept {
        ::fixy::View<double const> const part =
            samples.view().window(first, end - first).expect("the part fits the planted samples");
        return bench::median_of_part(
            ::fixy::mint_heap_array_copy<double>(::foundation::effects::testing::test().alloc, part));
    };
    CHECK(approx(median_of(0, 6), 3.5));
    CHECK(approx(median_of(1, 4), 2.0));
    CHECK(approx(median_of(0, 1), 5.0));
    CHECK(approx(median_of(2, 2), 0.0));
    CHECK(approx(median_of(3, 6), 3.0));
}

// A Run splits its sampled loop into windows of about 2 ms (the windows of
// bench/bench_harness.h).  Ten samples of an empty body give five windows and
// keep the ten samples.  Three samples give one window for each sample.  A
// body of about a millisecond with a cap of 50 ms fits too few samples for
// more windows, so it keeps five windows, ends each window at its part of the
// time after its first 13 samples, and takes at least 65 and far fewer than
// its 1000 samples.  A run of 12 samples under a cap of 1 ms keeps each of its
// 12 samples.  A run with no cap whose warmup plans a loop of many windows
// gets more than five windows, each with its loss of the measuring thread.
void test_run_measures_in_windows() {
    const bench::Report ten = bench::Run("ten samples").samples(10).warmup(1).batch(1).measure([]() noexcept {});
    CHECK(ten.pct.n == 10u && ten.windows.windows == bench::kWindows);
    const bench::Report three = bench::Run("three samples").samples(3).warmup(1).batch(1).measure([]() noexcept {});
    CHECK(three.pct.n == 3u && three.windows.windows == 3u);

    constexpr std::uint64_t kSpinSteps = 2000000;
    const auto spin = []() noexcept {
        std::uint64_t sum = 0;
        for (std::uint64_t step = 0; step < kSpinSteps; ++step) {
            sum += step;
            bench::do_not_optimize(sum);
        }
    };
    const bench::Report capped = bench::Run("capped").samples(1000).warmup(1).batch(1).max_wall_ms(50).measure(spin);
    CHECK(capped.windows.windows == bench::kWindows);
    CHECK(capped.pct.n >= bench::kWindows * bench::kMinWindowSamples && capped.pct.n < 1000u);
    const bench::Report short_run =
        bench::Run("short capped").samples(12).warmup(1).batch(1).max_wall_ms(1).measure(spin);
    CHECK(short_run.pct.n == 12u && short_run.windows.windows == bench::kWindows);

    constexpr std::uint64_t kShortSpinSteps = 100000;
    const auto short_spin = []() noexcept {
        std::uint64_t sum = 0;
        for (std::uint64_t step = 0; step < kShortSpinSteps; ++step) {
            sum += step;
            bench::do_not_optimize(sum);
        }
    };
    const bench::Report long_run =
        bench::Run("long").samples(2000).warmup(50).batch(1).max_wall_ms(0).measure(short_spin);
    CHECK(long_run.pct.n == 2000u && long_run.windows.windows > bench::kWindows);
    CHECK(long_run.window_count == long_run.windows.windows && long_run.window_count <= bench::kMaxWindows);
    CHECK(long_run.window_lost_ns.size() >= long_run.window_count && long_run.window_ns > 0u);
}

// The count of the windows of a loop from its plan (window_count_of): five
// windows with no plan, one window for each sample of a run of fewer than
// five samples, the planned time over 2 ms, at most 256 windows, and five
// windows when a cap leaves time for too few samples for more.
void test_window_count_of_a_plan() {
    using bench::detail::window_count_of;
    constexpr std::uint64_t kMs = 1000000;
    CHECK(window_count_of(10, 0, 0) == bench::kWindows);
    CHECK(window_count_of(3, 0, 0) == 3u);
    CHECK(window_count_of(1000000, 171 * kMs, 171 * kMs) == 85u);
    CHECK(window_count_of(100000000, 10000 * kMs, 10000 * kMs) == bench::kMaxWindows);
    CHECK(window_count_of(1000, 1000 * kMs, 49 * kMs) == bench::kWindows);
    CHECK(window_count_of(12, 12 * kMs, 0) == bench::kWindows);
    CHECK(window_count_of(300, 100 * kMs, 100 * kMs) == 300u / bench::kMinWindowSamples);
    CHECK(bench::detail::planned_loop_ns(1000, 0, 10, 1) == 0u);
    CHECK(bench::detail::planned_loop_ns(2000000, 100, 1000, 4) == 80000000u);
}

// The judgment of each window on planted losses (the judgment of each window
// of bench/bench_harness.h), in microseconds of 50 windows:
//   - a steal of 500 us of the measuring thread in window 10 drops window 10
//     alone,
//   - a steal of another thread at the end of window 19, which its clock shows
//     in window 20, drops windows 19 and 20,
//   - a loss of 100 us stays clean, and a loss of 101 us does not,
//   - a loop that lost 41 % of its time in bursts of 2.95 ms every 7.3 ms keeps
//     19 of 54 windows, fewer than the 32 that a report needs, so it is
//     refused.
void test_clean_windows_of_planted_losses() {
    constexpr std::size_t kCount = 50;
    constexpr std::uint64_t kUs = 1000;
    ::fixy::FixedArray<std::uint64_t, kCount> own{};
    ::fixy::FixedArray<std::uint64_t, kCount> other{};
    own.set(::fixy::index<10>(), 500 * kUs);
    const bench::WindowLosses alone{.own = own.view(), .others = {}, .threads = 0};
    CHECK(bench::clean_windows_of(alone) == kCount - 1);
    CHECK(!bench::is_clean_window(alone, 10) && bench::is_clean_window(alone, 9) && bench::is_clean_window(alone, 11));
    CHECK(!bench::is_clean_window(alone, kCount));

    ::fixy::FixedArray<std::uint64_t, kCount> quiet{};
    other.set(::fixy::index<20>(), 300 * kUs);
    const bench::WindowLosses remote{.own = quiet.view(), .others = other.view(), .threads = 1};
    CHECK(bench::clean_windows_of(remote) == kCount - 2);
    CHECK(!bench::is_clean_window(remote, 19) && !bench::is_clean_window(remote, 20));
    CHECK(bench::is_clean_window(remote, 18) && bench::is_clean_window(remote, 21));

    ::fixy::FixedArray<std::uint64_t, kCount> bounded{};
    bounded.set(::fixy::index<3>(), bench::kWindowLostBoundNs);
    bounded.set(::fixy::index<4>(), bench::kWindowLostBoundNs + 1);
    const bench::WindowLosses edge{.own = bounded.view(), .others = {}, .threads = 0};
    CHECK(bench::is_clean_window(edge, 3) && !bench::is_clean_window(edge, 4));

    constexpr std::size_t kBurstWindows = 54;
    constexpr std::uint64_t kWindowUs = 2000;
    ::fixy::FixedArray<std::uint64_t, kBurstWindows> bursts{};
    std::uint64_t lost_us = 0;
    for (auto const window : ::fixy::IndexRange<kBurstWindows>{}) {
        std::uint64_t const start = window.raw() * kWindowUs;
        std::uint64_t const end = start + kWindowUs;
        std::uint64_t overlap = 0;
        for (std::uint64_t burst = 0; burst < 15; ++burst) {
            std::uint64_t const burst_start = 7300 * burst;
            std::uint64_t const burst_end = burst_start + 2950;
            std::uint64_t const low = burst_start > start ? burst_start : start;
            std::uint64_t const high = burst_end < end ? burst_end : end;
            overlap += high > low ? high - low : 0;
        }
        bursts.set(window, overlap * kUs);
        lost_us += overlap;
    }
    CHECK(lost_us * 100 / (kBurstWindows * kWindowUs) == 40u);
    const bench::WindowLosses stolen{.own = bursts.view(), .others = {}, .threads = 0};
    CHECK(bench::clean_windows_of(stolen) == 19u);
    bench::Report refused{};
    refused.is_window_judged = true;
    refused.window_count = kBurstWindows;
    refused.clean_windows = bench::clean_windows_of(stolen);
    CHECK(!refused.has_clean_windows());
    refused.clean_windows = bench::kCleanWindowsNeeded;
    CHECK(refused.has_clean_windows());

    // A short loop of five windows needs each of its five windows clean.
    CHECK(bench::clean_windows_needed(bench::kWindows) == bench::kWindows);
    CHECK(bench::clean_windows_needed(bench::kMaxWindows) == bench::kCleanWindowsNeeded);
    bench::Report short_loop{};
    short_loop.is_window_judged = true;
    short_loop.window_count = bench::kWindows;
    short_loop.clean_windows = bench::kWindows;
    CHECK(short_loop.has_clean_windows());
    short_loop.clean_windows = bench::kWindows - 1;
    CHECK(!short_loop.has_clean_windows());
}

// The percentiles of a planted sample set, whose p50 is the time, and each
// other time a multiple of it.
[[nodiscard]] bench::Percentiles planted_percentiles(double time) noexcept {
    bench::Percentiles pct{};
    pct.p50 = time;
    pct.p75 = 2 * time;
    pct.p90 = 3 * time;
    pct.p95 = 4 * time;
    pct.p99 = 5 * time;
    pct.p99_9 = 6 * time;
    pct.p99_99 = 7 * time;
    pct.min = time / 2;
    pct.max = 8 * time;
    pct.mean = 1.5 * time;
    pct.stddev = time / 4;
    pct.cv = 0.125;
    pct.n = 3;
    return pct;
}

[[nodiscard]] bool holds_planted_times(bench::Percentiles const& pct, double time) noexcept {
    return approx(pct.p50, time) && approx(pct.p75, 2 * time) && approx(pct.p90, 3 * time) && approx(pct.p95, 4 * time)
        && approx(pct.p99, 5 * time) && approx(pct.p99_9, 6 * time) && approx(pct.p99_99, 7 * time)
        && approx(pct.min, time / 2) && approx(pct.max, 8 * time) && approx(pct.mean, 1.5 * time)
        && approx(pct.stddev, time / 4) && approx(pct.cv, 0.125) && pct.n == 3;
}

// A body of 1024 operations whose windows judged its report: loop bench then
// reads the clean percentiles, so they must hold the time of one operation as
// the percentiles of all samples do.  The two sets differ, so a test of one
// of them cannot pass for the other.
void test_per_operation_divides_each_time() {
    bench::Report body{};
    body.name = bench::name_of("a body of 1024 operations");
    body.batch = 2;
    body.is_window_judged = true;
    body.window_count = bench::kMaxWindows;
    body.clean_windows = bench::kCleanWindowsNeeded;
    CHECK(body.has_clean_windows());
    body.pct = planted_percentiles(3072.0);
    body.clean_pct = planted_percentiles(2048.0);
    body.windows.median = 4096.0;
    body.windows.spread = 0.25;
    body.cycles_per_op = 5120.0;
    body.p50_cycles = 6144.0;
    body.drift_pct = 1.5;
    body.wall_ns = 1e6;
    body.samples = run_of(3, [](std::size_t index) noexcept { return 1024.0 * static_cast<double>(index + 1); });
    double const step_of_body = body.step_ns();

    bench::Report const one = bench::per_operation(std::move(body), ::fixy::ElementCount{1024});
    CHECK(holds_planted_times(one.clean_pct, 2.0));
    CHECK(holds_planted_times(one.pct, 3.0));
    CHECK(approx(one.windows.median, 4.0) && approx(one.windows.spread, 0.25));
    CHECK(approx(one.cycles_per_op, 5.0) && approx(one.p50_cycles, 6.0));
    CHECK(one.batch == 2048u);
    CHECK(step_of_body > 0.0 && approx(one.step_ns() * 1024.0, step_of_body));
    CHECK(approx(one.drift_pct, 1.5) && approx(one.wall_ns, 1e6));
    CHECK(one.has_clean_windows() && one.name == bench::name_of("a body of 1024 operations"));
    double expected = 1.0;
    for (double const sample : one.samples) {
        CHECK(approx(sample, expected));
        expected += 1.0;
    }
    CHECK(approx(expected, 4.0));
}

// The report of samples that a bench took itself: their percentiles, the time
// of their loop, and no window and no reading of steal, so loop bench judges
// the steal of the whole run.
void test_report_of_samples() {
    ::fixy::HeapArray<double> samples =
        run_of(5, [](std::size_t index) noexcept { return static_cast<double>(5 - index); });
    bench::Report const report =
        bench::report_of_samples(bench::name_of("five samples"), ::fixy::ElementCount{10}, samples);
    CHECK(report.name == bench::name_of("five samples") && report.batch == 10u);
    CHECK(report.pct.n == 5 && approx(report.pct.p50, 3.0) && approx(report.pct.max, 5.0));
    CHECK(approx(report.wall_ns, 150.0));
    CHECK(!report.is_window_judged && report.pause.steal_cores == 0u);
}

// The windows judge their lost time only when the check of the whole loop
// judged the lost time of the measuring thread.  On planted lost times, the
// windows over the bound of 1 ms count under that basis, and none counts
// under each other basis.  A body that sleeps 2 ms in each sample loses that
// time in each window, but the measuring thread slept, so the check of the
// whole loop judges its run delay, and the windows judge nothing.
void test_windows_judge_no_sleep() {
    namespace eff = ::foundation::effects;
    const ::fixy::FixedArray<std::uint64_t, 3> lost{0, 2000000, 500000};
    CHECK(bench::detail::paused_windows_of(lost.view(), bench::PauseBasis::LostTime) == 1u);
    CHECK(bench::detail::paused_windows_of(lost.view(), bench::PauseBasis::RunDelay) == 0u);
    CHECK(bench::detail::paused_windows_of(lost.view(), bench::PauseBasis::NotMeasured) == 0u);

    constexpr std::uint64_t kSleepNs = 2000000;
    const ::fixy::InitLoadCtx startup{eff::testing::init()};
    const auto sleeper = ::fixy::time::mint_bounded_sleep<kSleepNs>(startup);
    const bench::Report slept = bench::Run("sleeps").samples(5).warmup(1).batch(1).measure(
        [&sleeper]() noexcept { static_cast<void>(sleeper.sleep_for(kSleepNs)); });
    CHECK(slept.pause.basis == bench::PauseBasis::RunDelay);
    CHECK(slept.window_basis == bench::PauseBasis::NotMeasured && slept.paused_windows == 0u);
}

// The thread 100 of the planted readings is the measuring thread, and the
// thread 7 is the other thread of the run.
constexpr ::fixy::process::ThreadId kMeasuringTid{100};
constexpr ::fixy::process::ThreadId kOtherTid{7};

// A planted reading of the measuring thread, which lists the measuring thread
// with its own run delay and the thread 7 with no run delay.
[[nodiscard]] bench::PauseReading with_threads(bench::PauseReading reading) {
    reading.basis = bench::PauseBasis::LostTime;
    reading.own.tid = kMeasuringTid;
    static_cast<void>(reading.others.append(reading.own));
    static_cast<void>(reading.others.append(bench::ThreadDelay{.tid = kOtherTid}));
    return reading;
}

// The planted reading after a window in which the thread 7 waited on its run
// queue in some arrivals.
[[nodiscard]] bench::PauseReading with_other_delay(bench::PauseReading reading, bench::ThreadDelay const& delay) {
    reading.others = ::fixy::with_mut(std::move(reading.others), [&delay](auto threads) noexcept {
        for (bench::ThreadDelay& thread : threads) {
            if (thread.tid == delay.tid) thread = delay;
        }
    });
    if (delay.tid != kOtherTid && delay.tid != kMeasuringTid) static_cast<void>(reading.others.append(delay));
    return reading;
}

[[nodiscard]] bench::Pause planted_pause(::fixy::Side<bench::side::ReadingBefore, bench::PauseReading> const& before,
                                         ::fixy::Side<bench::side::ReadingAfter, bench::PauseReading> const& after) {
    return bench::detail::pause_between(before, after);
}

// The verdict of the pause check on planted readings of the measuring thread.  A
// thread that never slept is judged by its lost time, and a thread that slept by
// its run delay.  A run delay is a pause only with a mean wait of more than
// 100 us for each arrival.
void test_pause_between_planted_readings() {
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    const bench::PauseReading start =
        with_threads({.wall_ns = 1000000, .cpu_ns = 500000, .voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::Pause stolen = planted_pause(
        ::fixy::side_as<ReadingBefore>(start),
        ::fixy::side_as<ReadingAfter>(
            with_threads({.wall_ns = 11000000, .cpu_ns = 8000000, .voluntary_switches = bench::VoluntarySwitches{4}})));
    CHECK(stolen.basis == bench::PauseBasis::LostTime && stolen.wall_ns == 10000000u);
    CHECK(stolen.lost_ns == 2500000u && stolen.own_ns() == 2500000u && stolen.is_over_bound());

    const bench::PauseReading quiet = with_threads({.voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::Pause clean = planted_pause(
        ::fixy::side_as<ReadingBefore>(quiet),
        ::fixy::side_as<ReadingAfter>(
            with_threads({.wall_ns = 10000000, .cpu_ns = 9950000, .voluntary_switches = bench::VoluntarySwitches{4}})));
    CHECK(clean.lost_ns == 50000u && !clean.is_over_bound());

    const bench::Pause slept =
        planted_pause(::fixy::side_as<ReadingBefore>(with_threads(
                          {.voluntary_switches = bench::VoluntarySwitches{4}, .own = {.run_delay_ns = 100}})),
                      ::fixy::side_as<ReadingAfter>(with_threads({.wall_ns = 10000000,
                                                                  .cpu_ns = 5000000,
                                                                  .voluntary_switches = bench::VoluntarySwitches{5},
                                                                  .own = {.run_delay_ns = 200100}})));
    CHECK(slept.basis == bench::PauseBasis::RunDelay && slept.own_ns() == 200000u && !slept.is_over_bound());

    // A thread that slept and then waited 2 ms in 4 arrivals lost its core.
    // The same 2 ms in 100 arrivals are the wakes of a parked thread.
    const bench::Pause shared =
        planted_pause(::fixy::side_as<ReadingBefore>(quiet),
                      ::fixy::side_as<ReadingAfter>(with_threads({.wall_ns = 10000000,
                                                                  .voluntary_switches = bench::VoluntarySwitches{5},
                                                                  .own = {.run_delay_ns = 2000000, .arrivals = 4}})));
    CHECK(shared.basis == bench::PauseBasis::RunDelay && shared.is_over_bound());
    const bench::Pause parked =
        planted_pause(::fixy::side_as<ReadingBefore>(quiet),
                      ::fixy::side_as<ReadingAfter>(with_threads({.wall_ns = 10000000,
                                                                  .voluntary_switches = bench::VoluntarySwitches{5},
                                                                  .own = {.run_delay_ns = 2000000, .arrivals = 100}})));
    CHECK(parked.own_ns() == 2000000u && !parked.is_over_bound());
}

// The verdict of the pause check on planted readings of the other threads.
// Another thread is judged by its run delay.  A thread that only one reading
// holds, and the measuring thread in the list of the threads, count nothing.  A
// reading that failed gives no pause.
void test_pause_of_other_threads_between_planted_readings() {
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    const bench::PauseReading quiet = with_threads({.voluntary_switches = bench::VoluntarySwitches{4}});
    // The thread 7 waited 1.5 ms in 3 arrivals, and the thread 9 waited 5 ms in
    // 1000 arrivals.  The check names the thread 7, whose delay is a pause.  The
    // thread 8 is only in the later reading, so it counts nothing.
    const bench::PauseReading busy =
        with_threads({.wall_ns = 10000000, .cpu_ns = 10000000, .voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::PauseReading late = with_other_delay(
        with_other_delay(with_other_delay(busy, {.tid = kOtherTid, .run_delay_ns = 1500000, .arrivals = 3}),
                         {.tid = ::fixy::process::ThreadId{9}, .run_delay_ns = 5000000, .arrivals = 1000}),
        {.tid = ::fixy::process::ThreadId{8}, .run_delay_ns = 9000000, .arrivals = 1});
    const bench::PauseReading early = with_other_delay(quiet, {.tid = ::fixy::process::ThreadId{9}});
    const bench::Pause delayed =
        planted_pause(::fixy::side_as<ReadingBefore>(early), ::fixy::side_as<ReadingAfter>(late));
    CHECK(delayed.own_ns() == 0u && delayed.other.run_delay_ns == 1500000u && delayed.other.arrivals == 3u);
    CHECK(delayed.other.tid == kOtherTid && delayed.is_over_bound());

    // With no delay that is a pause, the check names the longest delay, and the
    // run stays valid.
    const bench::Pause woken =
        planted_pause(::fixy::side_as<ReadingBefore>(early),
                      ::fixy::side_as<ReadingAfter>(with_other_delay(
                          busy, {.tid = ::fixy::process::ThreadId{9}, .run_delay_ns = 5000000, .arrivals = 1000})));
    CHECK(woken.other.tid == ::fixy::process::ThreadId{9} && !woken.is_over_bound());

    const bench::Pause unread =
        planted_pause(::fixy::side_as<ReadingBefore>(bench::PauseReading{}),
                      ::fixy::side_as<ReadingAfter>(
                          with_threads({.wall_ns = 10000000, .voluntary_switches = bench::VoluntarySwitches{4}})));
    CHECK(unread.basis == bench::PauseBasis::NotMeasured && !unread.is_over_bound());
}

// A planted text of /proc/stat: the line of all CPUs, three lines of CPUs, and
// a line of the interrupts.  The steal is the eighth number after the name.
constexpr ::fixy::TextView kPlantedStat{"cpu  10 0 20 900 0 0 0 7 0 0\n"
                                        "cpu2 1 0 2 90 0 0 0 3 0 0\n"
                                        "cpu22 1 0 2 90 0 0 0 5 0 0\n"
                                        "cpu224 1 0 2 90 0 0 0 41 0 0\n"
                                        "intr 1234 0 0 0\n"};

// The steal column of a CPU of a planted /proc/stat: the line of its number,
// and not the line of a CPU whose number starts with it, nor the line of all
// CPUs.  A CPU with no line gives none, and so does a line that is cut.
void test_steal_ticks_of_planted_stat() {
    const ::fixy::TextView text = kPlantedStat;
    CHECK(bench::detail::steal_ticks_of_stat(text, 2).value_or(99) == 3u);
    CHECK(bench::detail::steal_ticks_of_stat(text, 22).value_or(99) == 5u);
    CHECK(bench::detail::steal_ticks_of_stat(text, 224).value_or(99) == 41u);
    CHECK(bench::detail::steal_ticks_of_stat(text, 7).is_none());
    CHECK(bench::detail::steal_ticks_of_stat(::fixy::TextView{"cpu3 1 2 3\n"}, 3).is_none());
    CHECK(bench::detail::steal_ticks_of_stat(::fixy::TextView{"cpu3 1 0 2 90 0 0 0 4"}, 3).is_none());
    CHECK(bench::detail::steal_ticks_of_stat(::fixy::TextView{"cpu3 1 0 2 90 0 0 0 4\n"}, 3).value_or(99) == 4u);
    CHECK(bench::detail::steal_ticks_of_stat(::fixy::TextView{}, 0).is_none());
    CHECK(bench::detail::run_state_of_status(::fixy::TextView{"Name:\tx\nState:\tR (running)\n"})
          == bench::ThreadRunState::Running);
    CHECK(bench::detail::run_state_of_status(::fixy::TextView{"State:\tS (sleeping)\n"})
          == bench::ThreadRunState::Waiting);
    CHECK(bench::detail::run_state_of_status(::fixy::TextView{"Name:\tx\n"}) == bench::ThreadRunState::Unread);
}

// The ranges of a planted numa_maps of a process: pages of a file, a written page of a file,
// private pages on two nodes, a range with no page, the page of the clock of the kernel, a
// stack, and one huge page of 2 MiB on node 1.
constexpr ::fixy::TextView kPlantedNumaMaps{
    "5604245a9000 prefer (many):1 file=/usr/bin/cat mapped=6 active=0 N0=6 kernelpagesize_kB=4\n"
    "5604245b2000 prefer (many):1 file=/usr/bin/cat anon=1 dirty=1 active=0 N0=1 kernelpagesize_kB=4\n"
    "56042b4f2000 prefer (many):1 heap anon=9 dirty=9 active=0 N0=2 N1=7 kernelpagesize_kB=4\n"
    "7f6c3b2ae000 prefer (many):1\n"
    "7f6c3b2b2000 prefer (many):1 mapped=1 mapmax=397 active=0 N0=1 kernelpagesize_kB=4\n"
    "7f6c3c000000 bind:1 huge anon=1 dirty=1 N1=1 kernelpagesize_kB=2048\n"
    "7fff6e2d4000 prefer (many):1 stack anon=5 dirty=5 active=0 N1=5 kernelpagesize_kB=4\n"};

// The pages of each node count in units of 4 KiB.  The pages of a file and the page of the
// kernel count for no node.  A text that is cut gives none.  The node 1 is no node 11.  The
// pages of this process read on each kernel with memory nodes, and the process holds some
// private pages.
void test_node_pages_of_planted_maps() {
    bench::detail::NodePages const from_one =
        bench::detail::node_pages_of_text(kPlantedNumaMaps, 1).value_or(bench::detail::NodePages{});
    CHECK(from_one.near == 7u + 512u + 5u && from_one.far == 2u);
    bench::detail::NodePages const from_zero =
        bench::detail::node_pages_of_text(kPlantedNumaMaps, 0).value_or(bench::detail::NodePages{});
    CHECK(from_zero.near == 2u && from_zero.far == 7u + 512u + 5u);
    bench::detail::NodePages const from_eleven =
        bench::detail::node_pages_of_text(::fixy::TextView{"1000 default anon=4 N1=1 N11=3 kernelpagesize_kB=4\n"}, 11)
            .value_or(bench::detail::NodePages{});
    CHECK(from_eleven.near == 3u && from_eleven.far == 1u);
    CHECK(bench::detail::node_pages_of_text(::fixy::TextView{"1000 default anon=4 N1=4"}, 1).is_none());
    CHECK(bench::detail::node_pages_of_text(::fixy::TextView{}, 1).is_some());
    for (bench::detail::NodePages const& own : bench::detail::read_node_pages())
        CHECK(own.near + own.far > 0u);
}

// The steal reader of the pause check reads the line of the first CPU of the
// affinity of the test from the real /proc/stat, which it holds open.  Each
// online CPU has a line, so the reading holds one entry for that CPU, and a
// second read gives no fewer ticks.  The steal itself is not checked, because
// the host sets it.  A claim with no core reads no steal.
void test_core_steals_read_the_real_stat() {
    const ::fixy::Option<::fixy::CpuIndex> first = []() noexcept {
        constexpr ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
        return bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup)).first();
    }();
    CRUCIBLE_LET_ELSE(first_cpu, ::fixy::Option<::fixy::CpuIndex>{first}, );
    // The file opens beneath the proc root of a set of the host roots.
    ::foundation::os::RootSet const roots =
        ::fixy::fs::mint_root_set(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, ::fixy::fs::RootPlan{});
    bench::detail::PauseFiles files{
        .stat = bench::detail::open_proc_file(roots.ref(), ::fixy::absolute_path("/proc/stat"))};
    ::fixy::FixedList<bench::CoreSteal, bench::kStealCores> unclaimed{};
    bench::detail::read_core_steals(files, unclaimed);
    CHECK(unclaimed.size() == 0u);
    static_cast<void>(files.cores.append(first_cpu));
    ::fixy::FixedList<bench::CoreSteal, bench::kStealCores> early{};
    ::fixy::FixedList<bench::CoreSteal, bench::kStealCores> late{};
    bench::detail::read_core_steals(files, early);
    bench::detail::read_core_steals(files, late);
    CHECK(early.size() == 1u && late.size() == 1u);
    for (bench::CoreSteal const& core : early)
        CHECK(core.cpu == first_cpu.raw());
    bench::Pause pause{};
    bench::detail::count_steal(early.view(), late.view(), pause);
    CHECK(pause.steal_cores == 1u);
}

// The reading of the threads of the process holds the calling thread.  It
// reads its own status while it runs, so its state is R, and its thread CPU
// clock has counted the time of the test so far.
void test_thread_delays_read_the_calling_thread() {
    ::fixy::FixedList<bench::ThreadDelay, bench::kPauseThreads> delays{};
    bench::detail::read_thread_delays(delays);
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const ::fixy::process::ThreadId self = ::fixy::process::current_thread(startup);
    std::size_t found = 0;
    for (bench::ThreadDelay const& delay : delays) {
        if (delay.tid != self) continue;
        ++found;
        CHECK(delay.state == bench::ThreadRunState::Running && delay.cpu_ns > 0u && delay.wall_ns > 0u);
    }
    CHECK(found == 1u);
}

// A planted reading with the steal ticks of one more core of the claim.
[[nodiscard]] bench::PauseReading with_steal(bench::PauseReading reading, bench::CoreSteal const& core) {
    static_cast<void>(reading.steal.append(core));
    return reading;
}

// The steal of the cores of the claim between two planted readings: the cores
// that both readings hold, the cores of them with steal, and the sum of the
// ticks.  The steal counts also when a reading of the measuring thread failed.
void test_pause_between_counts_steal() {
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    const bench::PauseReading quiet = with_threads({.voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::PauseReading after_steal =
        with_threads({.wall_ns = 10000000, .cpu_ns = 10000000, .voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::Pause stolen =
        planted_pause(::fixy::side_as<ReadingBefore>(
                          with_steal(with_steal(quiet, {.cpu = 224, .ticks = 40}), {.cpu = 226, .ticks = 9})),
                      ::fixy::side_as<ReadingAfter>(with_steal(
                          with_steal(with_steal(after_steal, {.cpu = 224, .ticks = 42}), {.cpu = 226, .ticks = 9}),
                          {.cpu = 228, .ticks = 5})));
    CHECK(stolen.steal_cores == 2u && stolen.stolen_cores == 1u && stolen.steal_ticks == 2u && stolen.has_steal());
    CHECK(!stolen.is_over_bound());
    const bench::Pause unmeasured =
        planted_pause(::fixy::side_as<ReadingBefore>(with_steal(bench::PauseReading{}, {.cpu = 224, .ticks = 1})),
                      ::fixy::side_as<ReadingAfter>(with_steal(bench::PauseReading{}, {.cpu = 224, .ticks = 3})));
    CHECK(unmeasured.basis == bench::PauseBasis::NotMeasured && unmeasured.steal_ticks == 2u);
}

// The spinning threads between two planted readings.  A spinning thread is
// judged by its lost time, and a thread that waited at the first reading or
// switched in the window parks.
void test_pause_between_counts_spinning_threads() {
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    const bench::PauseReading quiet = with_threads({.voluntary_switches = bench::VoluntarySwitches{4}});
    // The thread 7 runs at the first reading and makes no voluntary switch: it
    // ran 8 ms of its 10 ms, so it lost 2 ms.  The thread 9 waits at the first
    // reading, and the thread 11 switches in the window: both park.
    using bench::ThreadRunState;
    const bench::ThreadDelay running{
        .tid = kOtherTid, .state = ThreadRunState::Running, .cpu_ns = 1000, .wall_ns = 1000};
    const bench::ThreadDelay waiting{.tid = ::fixy::process::ThreadId{9}, .state = ThreadRunState::Waiting};
    const bench::ThreadDelay switching{.tid = ::fixy::process::ThreadId{11},
                                       .state = ThreadRunState::Running,
                                       .switches = bench::VoluntarySwitches{3}};
    const bench::PauseReading early =
        with_other_delay(with_other_delay(with_other_delay(quiet, running), waiting), switching);
    const bench::PauseReading busy =
        with_threads({.wall_ns = 10000000, .cpu_ns = 10000000, .voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::PauseReading late = with_other_delay(
        with_other_delay(
            with_other_delay(
                busy, {.tid = kOtherTid, .state = ThreadRunState::Running, .cpu_ns = 8001000, .wall_ns = 10001000}),
            {.tid = ::fixy::process::ThreadId{9}, .state = ThreadRunState::Waiting}),
        {.tid = ::fixy::process::ThreadId{11},
         .state = ThreadRunState::Running,
         .switches = bench::VoluntarySwitches{4}});
    const bench::Pause spun = planted_pause(::fixy::side_as<ReadingBefore>(early), ::fixy::side_as<ReadingAfter>(late));
    CHECK(spun.spinning_threads == 1u && spun.parked_threads == 2u && spun.spin_lost_ns == 2000000u);
    CHECK(spun.spin_paused_threads == 1u && spun.is_over_bound() && !spun.has_steal());

    // The same spinning thread that ran 9.5 ms of 10 ms lost 0.5 ms, under the
    // bound.
    const bench::Pause near = planted_pause(
        ::fixy::side_as<ReadingBefore>(with_other_delay(quiet, running)),
        ::fixy::side_as<ReadingAfter>(with_other_delay(
            busy, {.tid = kOtherTid, .state = ThreadRunState::Running, .cpu_ns = 9501000, .wall_ns = 10001000})));
    CHECK(near.spinning_threads == 1u && near.spin_lost_ns == 500000u && !near.is_over_bound());

    // The thread is read before the clocks of the measuring thread at the first
    // reading, and after them at the second, so its window is 12 ms and the
    // window of the measuring thread 10 ms.  It ran 10 ms of its 12 ms, so it
    // lost 2 ms, which the window of the measuring thread would hide.
    const bench::Pause hidden = planted_pause(
        ::fixy::side_as<ReadingBefore>(with_other_delay(quiet, running)),
        ::fixy::side_as<ReadingAfter>(with_other_delay(
            busy, {.tid = kOtherTid, .state = ThreadRunState::Running, .cpu_ns = 10001000, .wall_ns = 12001000})));
    CHECK(hidden.wall_ns == 10000000u && hidden.spin_lost_ns == 2000000u && hidden.is_over_bound());
}

// The bound of the loss of a spinning thread is 1 ms, or the share of the
// claim of its window when that is larger: 0.1 % of 2 s is 2 ms.  A thread
// that lost 3 ms of a window of 5 s stays under its bound of 5 ms, and a loss
// of 6 ms passes it.
void test_spin_bound_follows_the_share_of_the_claim() {
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    using bench::ThreadRunState;
    CHECK(bench::spin_bound_ns(0, bench::Tick::NohzFull) == bench::kPauseBoundNs);
    CHECK(bench::spin_bound_ns(100000000, bench::Tick::NohzFull) == bench::kPauseBoundNs);
    CHECK(bench::spin_bound_ns(2000000000, bench::Tick::NohzFull) == 2000000u);
    constexpr std::uint64_t kLongNs = 5000000000;
    const bench::PauseReading quiet = with_threads({.voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::PauseReading start =
        with_other_delay(quiet, {.tid = kOtherTid, .state = ThreadRunState::Running, .cpu_ns = 1000, .wall_ns = 1000});
    const bench::PauseReading end =
        with_threads({.wall_ns = kLongNs, .cpu_ns = kLongNs, .voluntary_switches = bench::VoluntarySwitches{4}});
    const auto lost_of = [&](std::uint64_t lost_ns) noexcept {
        return planted_pause(::fixy::side_as<ReadingBefore>(start),
                             ::fixy::side_as<ReadingAfter>(with_other_delay(end, {.tid = kOtherTid,
                                                                                  .state = ThreadRunState::Running,
                                                                                  .cpu_ns = 1000 + kLongNs - lost_ns,
                                                                                  .wall_ns = 1000 + kLongNs})));
    };
    const bench::Pause admitted = lost_of(3000000);
    CHECK(admitted.spin_lost_ns == 3000000u && admitted.spin_paused_threads == 0u && !admitted.is_over_bound());
    const bench::Pause dropped = lost_of(6000000);
    CHECK(dropped.spin_lost_ns == 6000000u && dropped.spin_paused_threads == 1u && dropped.is_over_bound());
}

// On a CPU with the timer tick, a thread can lose 1 % of its window.  In a loop
// of 400 ms the measuring thread and a spinning thread can each lose 2.4 ms, the
// 6 us of each tick, and a loss of 4.1 ms of either one refuses the run.  With no
// tick, a loss of 2.4 ms refuses it too.  A short window keeps the bound of 1 ms.
void test_lost_bound_follows_the_tick() {
    using bench::Tick;
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    using bench::ThreadRunState;
    CHECK(bench::own_lost_bound_ns(400000000, Tick::NohzFull) == bench::kPauseBoundNs);
    CHECK(bench::own_lost_bound_ns(400000000, Tick::Periodic) == 4000000u);
    CHECK(bench::own_lost_bound_ns(50000000, Tick::Periodic) == bench::kPauseBoundNs);
    CHECK(bench::spin_bound_ns(400000000, Tick::Periodic) == 4000000u);
    constexpr std::uint64_t kLoopNs = 400000000;
    const auto lost_of = [](Tick tick, std::uint64_t own_ns, std::uint64_t other_ns) noexcept {
        const bench::PauseReading quiet =
            with_threads({.tick = tick, .voluntary_switches = bench::VoluntarySwitches{4}});
        const bench::PauseReading end = with_threads(
            {.wall_ns = kLoopNs, .cpu_ns = kLoopNs - own_ns, .voluntary_switches = bench::VoluntarySwitches{4}});
        return planted_pause(
            ::fixy::side_as<ReadingBefore>(with_other_delay(
                quiet, {.tid = kOtherTid, .state = ThreadRunState::Running, .cpu_ns = 1000, .wall_ns = 1000})),
            ::fixy::side_as<ReadingAfter>(with_other_delay(end, {.tid = kOtherTid,
                                                                 .state = ThreadRunState::Running,
                                                                 .cpu_ns = 1000 + kLoopNs - other_ns,
                                                                 .wall_ns = 1000 + kLoopNs})));
    };
    const bench::Pause ticked = lost_of(Tick::Periodic, 2400000, 2400000);
    CHECK(ticked.tick == Tick::Periodic && ticked.lost_share_ppm() == 6000u && !ticked.is_over_bound());
    CHECK(lost_of(Tick::Periodic, 4100000, 0).is_over_bound());
    const bench::Pause spun = lost_of(Tick::Periodic, 0, 4100000);
    CHECK(spun.spin_paused_threads == 1u && spun.is_over_bound());
    CHECK(lost_of(Tick::NohzFull, 2400000, 0).is_over_bound());
    CHECK(lost_of(Tick::NohzFull, 0, 2400000).is_over_bound());
}

// A plant replaces the count of voluntary switches of a reading and keeps
// its clocks and its run delays.  A reading that did not read stays
// NotMeasured, so the plant gives no pause for it.
void test_planted_switches_replace_only_the_count() {
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    using bench::detail::with_planted_switches;
    const auto start = ::fixy::side_as<ReadingBefore>(
        with_threads({.wall_ns = 1000000, .cpu_ns = 500000, .voluntary_switches = bench::VoluntarySwitches{4}}));
    const auto end = ::fixy::side_as<ReadingAfter>(with_threads({.wall_ns = 11000000,
                                                                 .cpu_ns = 8000000,
                                                                 .voluntary_switches = bench::VoluntarySwitches{4},
                                                                 .own = {.run_delay_ns = 2500000, .arrivals = 2}}));
    const bench::Pause slept = planted_pause(with_planted_switches(start, bench::VoluntarySwitches{0}),
                                             with_planted_switches(end, bench::VoluntarySwitches{1}));
    CHECK(slept.basis == bench::PauseBasis::RunDelay && slept.wall_ns == 10000000u && slept.lost_ns == 2500000u);
    CHECK(slept.own.run_delay_ns == 2500000u && slept.own.arrivals == 2u && slept.is_over_bound());

    const auto slept_end = ::fixy::side_as<ReadingAfter>(
        with_threads({.wall_ns = 11000000, .cpu_ns = 8000000, .voluntary_switches = bench::VoluntarySwitches{9}}));
    const bench::Pause stolen = planted_pause(with_planted_switches(start, bench::VoluntarySwitches{3}),
                                              with_planted_switches(slept_end, bench::VoluntarySwitches{3}));
    CHECK(stolen.basis == bench::PauseBasis::LostTime && stolen.own_ns() == 2500000u);

    const bench::Pause unread = planted_pause(
        with_planted_switches(::fixy::side_as<ReadingBefore>(bench::PauseReading{}), bench::VoluntarySwitches{0}),
        with_planted_switches(end, bench::VoluntarySwitches{1}));
    CHECK(unread.basis == bench::PauseBasis::NotMeasured && !unread.is_over_bound());
}

// The report of a Run with a planted pause of 2 ms, or none when the host
// gives no CPU to pin.  A hog thread starts before the measurement and
// sleeps.  In the sampled loop, the body asks for the hog and spins until it
// is done.  The hog pins itself to the CPU of the measuring thread and takes
// that CPU for 2 ms of its own CPU time, so the measuring thread cannot run
// for those 2 ms.  The steal column of /proc/stat counts ticks of 10 ms and
// reads such a pause as zero.  At the next call, the body sleeps for 50 us.
// The thread then makes a voluntary switch in the window, as a block of the
// thread in the kernel can make it on a loaded host.  The Run takes the
// planted counts of voluntary switches in place of the counts of the kernel.
[[nodiscard]] ::fixy::Option<bench::Report> measure_planted_pause(bench::PlantedSwitches planted) {
    namespace eff = ::foundation::effects;
    using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    constexpr std::uint64_t kHogNs = 2000000;
    constexpr std::uint64_t kPollNs = 50000;
    constexpr std::uint64_t kSleepNs = 50000;
    constexpr std::uint32_t kTriggerCall = 40;
    CRUCIBLE_LET_ELSE(
        first_cpu,
        []() noexcept {
            constexpr ::fixy::InitLoadCtx startup{eff::testing::init()};
            return bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup)).first();
        }(),
        ::fixy::none);
    ::fixy::Atomic<bool> is_hog_asked{false};
    ::fixy::Atomic<bool> is_hog_pinned{false};
    ::fixy::Atomic<bool> is_hog_done{false};
    // The hog runs beside the measure, and it reaches the measure only
    // through the three atomic cells.
    auto hog = [&is_hog_asked, &is_hog_pinned, &is_hog_done, first_cpu]() noexcept {
        const ::fixy::InitLoadCtx startup{eff::testing::init()};
        const auto sleeper = ::fixy::time::mint_bounded_sleep<kPollNs>(startup);
        while (!is_hog_asked.load_acquire()) {
            static_cast<void>(sleeper.sleep_for(kPollNs));
        }
        is_hog_pinned.store_release(bench::pin_calling_thread_to(first_cpu).is_ok());
        const auto cpu = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(startup);
        const auto now = [&cpu]() noexcept {
            return cpu.read(eff::testing::test().nondet).expect("the read of the CPU time of the thread").peek();
        };
        const std::uint64_t start = now();
        while (now() - start < kHogNs) {}
        is_hog_done.store_release(true);
    };
    auto measure = [&is_hog_asked, &is_hog_done, first_cpu, planted]() noexcept {
        const ::fixy::InitLoadCtx startup{eff::testing::init()};
        const auto sleeper = ::fixy::time::mint_bounded_sleep<kSleepNs>(startup);
        std::uint32_t calls = 0;
        bench::Report report = bench::Run("planted pause")
                                   .core(first_cpu)
                                   .samples(200)
                                   .warmup(1)
                                   .batch(1)
                                   .pause_switches_for_test(kTest, planted)
                                   .measure([&]() noexcept {
                                       ++calls;
                                       if (calls == kTriggerCall + 1) static_cast<void>(sleeper.sleep_for(kSleepNs));
                                       if (calls != kTriggerCall) return;
                                       is_hog_asked.store_release(true);
                                       while (!is_hog_done.load_acquire()) {
                                           CRUCIBLE_SPIN_PAUSE;
                                       }
                                   });
        // A body that never asked for the hog lets it end here, so the join
        // after the measure ends.
        is_hog_asked.store_release(true);
        return report;
    };
    auto values = ::fixy::thread::run_beside(Starter{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                             std::move(hog), measure)
                      .expect("the thread door starts the thread of the planted pause");
    auto [hog_end, paused] = std::move(values);
    if (paused.pinned_cpu.is_none()) return ::fixy::none;
    CHECK(is_hog_pinned.load_acquire() && is_hog_done.load_acquire());
    return ::fixy::some(std::move(paused));
}

// The planted pause, with planted counts that tell the Run that the measuring
// thread did not sleep.  The sleep of the body and a block of the thread in
// the kernel thus cannot change the basis, and the check judges the thread by
// its lost time.  The pause check reports at least 1.9 ms of lost time and
// marks the run.  The test runs on loaded CPUs, so it checks only lower
// bounds.
void test_planted_pause_is_caught() {
    measure_planted_pause(
        bench::PlantedSwitches{.before = bench::VoluntarySwitches{0}, .after = bench::VoluntarySwitches{0}})
        .match(
            [](bench::Report paused) noexcept {
                CHECK(paused.pause.basis == bench::PauseBasis::LostTime);
                CHECK(paused.pause.lost_ns >= 1900000u);
                CHECK(paused.pause.own_ns() >= 1900000u);
                CHECK(paused.pause.is_over_bound());
                // The window of the planted pause has its own check, and it
                // marks that window (the windows of bench/bench_harness.h).
                CHECK(paused.window_basis == bench::PauseBasis::LostTime && paused.paused_windows >= 1u);
                ::fixy::report(::fixy::Sink::Err,
                               "test_bench_harness: the planted pause of 2 ms lost {} us of {} us, with a run delay "
                               "of {} us in {} arrivals\n",
                               paused.pause.lost_ns / 1000, paused.pause.wall_ns / 1000,
                               paused.pause.own.run_delay_ns / 1000, paused.pause.own.arrivals);
            },
            []() noexcept {});
}

// The planted pause, with planted counts that tell the Run that the measuring
// thread slept, so the check judges the thread by its run delay.  The thread
// waits to run while the hog holds its CPU, so its run delay holds the planted
// pause, over the fixed bound of the measuring thread.  The verdict of a run
// delay also needs a mean wait of more than kWaitBoundNs for each arrival
// (is_run_delay_paused), and a loaded CPU adds arrivals with short waits: a
// run of the gate read 5455 us of run delay in 68 arrivals, a mean of 80 us.
// A longer planted pause need not beat that mean, because the arrivals of the
// load grow with the time of the pause.  So the run is marked whenever the arrivals
// leave the mean wait over its bound, and the planted wait always passes the
// fixed bound.  The windows are not judged for a thread that slept.
void test_planted_sleep_is_judged_by_run_delay() {
    measure_planted_pause(
        bench::PlantedSwitches{.before = bench::VoluntarySwitches{0}, .after = bench::VoluntarySwitches{1}})
        .match(
            [](bench::Report paused) noexcept {
                CHECK(paused.pause.basis == bench::PauseBasis::RunDelay);
                CHECK(paused.pause.own.run_delay_ns >= 1900000u);
                CHECK(paused.pause.own.run_delay_ns > bench::kPauseBoundNs);
                CHECK(paused.pause.own_ns() == paused.pause.own.run_delay_ns);
                bool const is_mean_over_bound =
                    paused.pause.own.run_delay_ns > paused.pause.own.arrivals * bench::kWaitBoundNs;
                CHECK(paused.pause.is_over_bound() || !is_mean_over_bound);
                CHECK(paused.window_basis == bench::PauseBasis::NotMeasured && paused.paused_windows == 0u);
                ::fixy::report(::fixy::Sink::Err,
                               "test_bench_harness: the planted sleep ran {} us of run delay in {} arrivals\n",
                               paused.pause.own.run_delay_ns / 1000, paused.pause.own.arrivals);
            },
            []() noexcept {});
}

// The run delay and the CPU time of the measuring thread fit in its wall
// window, under a planted load (the order of the own reads).  Twelve sleepers
// share the CPU of the measuring thread, and each spins 30 us after each nap
// of 5 us, so the CPU has more work than time.  The measuring thread then
// waits long times behind them, also in a gap of a reading.  Each reading
// reads the files of the measuring thread inside its clock pair, so each wait
// that its run delay counts is inside the wall window, where the thread did
// not run.  The rates of the clock of the scheduler and of the monotonic clock
// differ at most by the slew of NTP, 500 parts per million, and the loop lasts
// at most kWindowCapMs, so kReadErrorNs bounds the difference of the two.
// With the files read outside the clock pair, 1 run of 10 read a run delay of
// 89733 us in a window of 72808 us.
void test_run_delay_fits_the_wall_window_under_load() {
    namespace eff = ::foundation::effects;
    constexpr std::uint64_t kNapNs = 5000;
    constexpr std::uint64_t kSleeperSpinNs = 30000;
    constexpr std::uint64_t kSpinNs = 20000;
    constexpr std::size_t kWindowCapMs = 200;
    constexpr std::uint64_t kReadErrorNs = 100000;
    constexpr std::uint32_t kSleepers = 12;
    CRUCIBLE_LET_ELSE(
        first_cpu,
        []() noexcept {
            constexpr ::fixy::InitLoadCtx startup{eff::testing::init()};
            return bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup)).first();
        }(),
        static_cast<void>(0));
    ::fixy::Atomic<bool> is_measured{false};
    // A body of run_beside_each gets no context, and a context names the
    // thread of its owner, so each sleeper makes its own.
    auto sleeper = [&is_measured, first_cpu](::fixy::thread::BesideIndex /*index*/) noexcept {
        const ::fixy::InitLoadCtx startup{eff::testing::init()};
        const auto nap = ::fixy::time::mint_bounded_sleep<kNapNs>(startup);
        const auto cpu = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(startup);
        const auto now = [&cpu]() noexcept {
            return cpu.read(eff::testing::test().nondet).expect("the read of the CPU time of the thread").peek();
        };
        if (bench::pin_calling_thread_to(first_cpu).is_err()) return;
        while (!is_measured.load_acquire()) {
            static_cast<void>(nap.sleep_for(kNapNs));
            const std::uint64_t start = now();
            while (now() - start < kSleeperSpinNs) {}
        }
    };
    auto measure = [&is_measured, first_cpu]() noexcept {
        const ::fixy::InitLoadCtx startup{eff::testing::init()};
        const auto cpu = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(startup);
        bench::Report report = bench::Run("loaded window")
                                   .core(first_cpu)
                                   .samples(300)
                                   .warmup(1)
                                   .batch(1)
                                   .max_wall_ms(kWindowCapMs)
                                   .measure([&cpu]() noexcept {
                                       const auto now = [&cpu]() noexcept {
                                           return cpu.read(eff::testing::test().nondet)
                                               .expect("the read of the CPU time of the thread")
                                               .peek();
                                       };
                                       const std::uint64_t start = now();
                                       while (now() - start < kSpinNs) {}
                                   });
        is_measured.store_release(true);
        return report;
    };
    using Count = ::fixy::thread::BesideCount<kSleepers>;
    bench::Report const loaded =
        ::fixy::thread::run_beside_each(
            eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>{eff::testing::bg()},
            ::fixy::thread::ThreadOptions{}, Count::check(kSleepers).expect("the count is the bound"), sleeper, measure)
            .expect("the thread door starts the sleepers");
    if (loaded.pinned_cpu.is_none() || loaded.pause.basis == bench::PauseBasis::NotMeasured) return;
    bench::Pause const& pause = loaded.pause;
    std::uint64_t const ran_ns = pause.wall_ns - pause.lost_ns;
    CHECK(pause.own.run_delay_ns + ran_ns <= pause.wall_ns + kReadErrorNs);
    ::fixy::report(::fixy::Sink::Err,
                   "test_bench_harness: the loaded window of {} us ran {} us and waited {} us in {} arrivals\n",
                   pause.wall_ns / 1000, ran_ns / 1000, pause.own.run_delay_ns / 1000, pause.own.arrivals);
}

// A run delay planted in each reading, between the clock pair and the files
// of the measuring thread (Run::pause_gap_for_test), stays out of the run
// delay and lands in the lost time (the order of the own reads).  A hog
// spins on the CPU of the measuring thread for the whole Run, and each
// reading spins at its gap until it has lost kGapNs of its wall time to the
// hog, so each reading waits at least kGapNs on the run queue.  The first
// reading reads its clocks before the gap and its files after it, and the
// second reading reads its files before the gap and its clocks after it.  So
// the two waits are inside the wall window and outside the two reads of the
// schedstat.  With the files read outside the clock pair, the two waits would
// count in the run delay and not in the window, and the run delay with the
// CPU time would pass the window by at least two times kGapNs.
void test_planted_gap_stays_out_of_the_run_delay() {
    namespace eff = ::foundation::effects;
    using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    constexpr std::uint64_t kGapNs = 3000000;
    constexpr std::uint64_t kReadErrorNs = 100000;
    CRUCIBLE_LET_ELSE(
        first_cpu,
        []() noexcept {
            constexpr ::fixy::InitLoadCtx startup{eff::testing::init()};
            return bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup)).first();
        }(),
        static_cast<void>(0));
    ::fixy::Atomic<bool> is_measured{false};
    ::fixy::Atomic<bool> is_hog_pinned{false};
    // The hog spins on the CPU of the measuring thread until the Run ends, so
    // the reading loses its CPU to the hog at each planted gap.
    auto hog = [&is_measured, &is_hog_pinned, first_cpu]() noexcept {
        is_hog_pinned.store_release(bench::pin_calling_thread_to(first_cpu).is_ok());
        while (!is_measured.load_acquire()) {
            CRUCIBLE_SPIN_PAUSE;
        }
    };
    auto measure = [&is_measured, first_cpu]() noexcept {
        bench::Report report = bench::Run("planted gap")
                                   .core(first_cpu)
                                   .samples(100)
                                   .warmup(1)
                                   .batch(1)
                                   .max_wall_ms(200)
                                   .pause_gap_for_test(kTest, bench::PlantedGap{.lost_ns = kGapNs})
                                   .measure([]() noexcept {});
        is_measured.store_release(true);
        return report;
    };
    auto values = ::fixy::thread::run_beside(Starter{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                             std::move(hog), measure)
                      .expect("the thread door starts the thread of the planted gap");
    auto [hog_end, gapped] = std::move(values);
    if (gapped.pinned_cpu.is_none() || gapped.pause.basis == bench::PauseBasis::NotMeasured) return;
    CHECK(is_hog_pinned.load_acquire());
    bench::Pause const& pause = gapped.pause;
    std::uint64_t const ran_ns = pause.wall_ns - pause.lost_ns;
    CHECK(pause.own.run_delay_ns + ran_ns <= pause.wall_ns + kReadErrorNs);
    // Each planted wait is inside the window, so the lost time holds both.
    CHECK(pause.lost_ns >= 2 * kGapNs * 9 / 10);
    ::fixy::report(::fixy::Sink::Err,
                   "test_bench_harness: the planted gaps of 2 x {} us gave a window of {} us, lost {} us, a run "
                   "delay of {} us in {} arrivals\n",
                   kGapNs / 1000, pause.wall_ns / 1000, pause.lost_ns / 1000, pause.own.run_delay_ns / 1000,
                   pause.own.arrivals);
}

// A planted reading with the steal clock of one more core.
[[nodiscard]] bench::PauseReading with_clock(bench::PauseReading reading, bench::ClockSteal const& core) {
    static_cast<void>(reading.clock_steal.append(core));
    return reading;
}

// The steal clock judges a Run that no window judges, by the largest steal of
// one core over its sampled loop against the bound of one clean window
// (Pause::has_steal).  The ticks of the same core grew by 2, as the ticks of a
// core that idled before the loop grow at its first tick, and the clock still
// passes a core that lost 50 us.  A core that lost 150 us, a core whose read
// was not whole, and a core that one reading lacks each make the Run stolen.
// With no clock, the ticks judge, and with neither the Run has no source.
void test_steal_clock_judges_a_run_with_no_windows() {
    using bench::side::ReadingAfter;
    using bench::side::ReadingBefore;
    const bench::PauseReading quiet = with_threads({.voluntary_switches = bench::VoluntarySwitches{4}});
    const bench::PauseReading ticked = with_steal(quiet, {.cpu = 224, .ticks = 40});
    const bench::PauseReading later = with_steal(quiet, {.cpu = 224, .ticks = 42});
    const auto pause_of = [&ticked, &later](bench::ClockSteal const& early, bench::ClockSteal const& late) {
        return planted_pause(::fixy::side_as<ReadingBefore>(with_clock(ticked, early)),
                             ::fixy::side_as<ReadingAfter>(with_clock(later, late)));
    };
    const bench::Pause near =
        pause_of({.cpu = 224, .is_whole = true, .ns = 1000}, {.cpu = 224, .is_whole = true, .ns = 1000 + 50000});
    CHECK(near.steal_source == bench::StealSource::Clock && near.steal_ticks == 2u);
    CHECK(near.clock_cores == 1u && near.clock_stolen_cores == 1u && near.clock_steal_max_ns == 50000u);
    CHECK(!near.has_steal());
    const bench::Pause stolen =
        pause_of({.cpu = 224, .is_whole = true, .ns = 1000}, {.cpu = 224, .is_whole = true, .ns = 1000 + 150000});
    CHECK(stolen.clock_steal_ns == 150000u && stolen.has_steal());
    const bench::Pause torn =
        pause_of({.cpu = 224, .is_whole = true, .ns = 1000}, {.cpu = 224, .is_whole = false, .ns = 0});
    CHECK(torn.clock_unknown_cores == 1u && torn.clock_cores == 0u && torn.has_steal());
    const bench::Pause lacking =
        pause_of({.cpu = 224, .is_whole = true, .ns = 1000}, {.cpu = 226, .is_whole = true, .ns = 1000});
    CHECK(lacking.clock_unknown_cores == 1u && lacking.has_steal());
    const bench::Pause by_ticks =
        planted_pause(::fixy::side_as<ReadingBefore>(ticked), ::fixy::side_as<ReadingAfter>(later));
    CHECK(by_ticks.steal_source == bench::StealSource::Ticks && by_ticks.has_steal());
    const bench::Pause unsourced =
        planted_pause(::fixy::side_as<ReadingBefore>(quiet), ::fixy::side_as<ReadingAfter>(quiet));
    CHECK(unsourced.steal_source == bench::StealSource::None && !unsourced.has_steal());
}

// The steal of a window is the largest steal of one core of the claim between
// the clock at its start and at its end, and it is not known when a read of a
// core was not whole or the two ends hold other cores.  A window of a report
// with parked threads is clean when it and the window after it each lost at
// most the bound, so a steal in window 3 makes the windows 2 and 3 not clean.
void test_steal_windows_judge_the_window_and_the_next() {
    const ::fixy::FixedArray<bench::ClockSteal, 2> start{bench::ClockSteal{.cpu = 0, .is_whole = true, .ns = 10},
                                                         bench::ClockSteal{.cpu = 1, .is_whole = true, .ns = 20}};
    const ::fixy::FixedArray<bench::ClockSteal, 2> end{bench::ClockSteal{.cpu = 0, .is_whole = true, .ns = 40},
                                                       bench::ClockSteal{.cpu = 1, .is_whole = true, .ns = 520}};
    CHECK(bench::largest_steal_between(start.view(), end.view()) == 500u);
    const ::fixy::FixedArray<bench::ClockSteal, 2> torn{bench::ClockSteal{.cpu = 0, .is_whole = false},
                                                        bench::ClockSteal{.cpu = 1, .is_whole = true, .ns = 520}};
    CHECK(bench::largest_steal_between(start.view(), torn.view()) == bench::kStealNotKnown);
    const ::fixy::FixedArray<bench::ClockSteal, 1> fewer{bench::ClockSteal{.cpu = 0, .is_whole = true, .ns = 40}};
    CHECK(bench::largest_steal_between(start.view(), fewer.view()) == bench::kStealNotKnown);

    const ::fixy::FixedArray<std::uint64_t, 6> steal{0, 0, 0, 500000, 0, bench::kStealNotKnown};
    CHECK(bench::is_clean_steal_window(steal.view(), 0) && bench::is_clean_steal_window(steal.view(), 1));
    CHECK(!bench::is_clean_steal_window(steal.view(), 2) && !bench::is_clean_steal_window(steal.view(), 3));
    CHECK(!bench::is_clean_steal_window(steal.view(), 4) && !bench::is_clean_steal_window(steal.view(), 5));
    CHECK(!bench::is_clean_steal_window(steal.view(), 6));
    const ::fixy::FixedArray<std::uint64_t, 2> bound{bench::kWindowLostBoundNs, bench::kWindowLostBoundNs + 1};
    CHECK(!bench::is_clean_steal_window(bound.view(), 0) && !bench::is_clean_steal_window(bound.view(), 1));
    const ::fixy::FixedArray<std::uint64_t, 1> at_bound{bench::kWindowLostBoundNs};
    CHECK(bench::is_clean_steal_window(at_bound.view(), 0));
}

// How the thread of measure_parked comes to its wait: at once, or late, after
// a spin of kLateParkNs in the state R, as a thread that the load of the host
// keeps from its wait.
enum class ParkStart : std::uint8_t {
    at_once,
    late
};

// The cap of the sampled loop of the Run of measure_parked, and the spin of a
// late thread before its wait, two times the cap.  So a Run that starts while
// the late thread spins ends while the thread still spins.
constexpr std::size_t kParkedCapMs = 200;
constexpr std::uint64_t kLateParkNs = 2 * kParkedCapMs * 1000000;

// Polls the states of the threads of the process until the thread of
// measure_parked has published its id at its wait and the harness reads that
// thread in a state other than R.  The poll ends the process after kMostPolls
// polls, with a nap of kNapNs between two polls: 10 s and the time of the
// reads.  Complexity: O(n) in the threads of the process for each poll.
void wait_for_park(::fixy::Atomic<::fixy::process::ThreadId> const& waiting_tid) noexcept {
    constexpr std::uint64_t kNapNs = 100000;
    constexpr std::uint32_t kMostPolls = 100000;
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    const auto nap = ::fixy::time::mint_bounded_sleep<kNapNs>(startup);
    for (std::uint32_t poll = 0; poll < kMostPolls; ++poll) {
        const ::fixy::process::ThreadId tid = waiting_tid.load_acquire();
        ::fixy::FixedList<bench::ThreadDelay, bench::kPauseThreads> delays{};
        if (tid != ::fixy::process::ThreadId{}) bench::detail::read_thread_delays(delays);
        for (bench::ThreadDelay const& delay : delays) {
            if (delay.tid == tid && delay.state == bench::ThreadRunState::Waiting) return;
        }
        static_cast<void>(nap.sleep_for(kNapNs));
    }
    ::fixy::fatal("the parked thread of the fixture did not wait after {} polls of {} us", kMostPolls, kNapNs / 1000);
}

// The report of one Run with a thread that parks, and the steal that the test
// plants in place of the steal clock (Run::steal_for_test), or no plant.  The
// parked thread blocks in one futex wait, and the end of the Run wakes it.
// The Run starts only after the harness reads the thread in that wait
// (wait_for_park).  So the first reading holds the thread parked at each load
// of the host, and the loop reads the steal at each end of a window.
[[nodiscard]] bench::Report measure_parked(::fixy::Option<bench::PlantedSteal> plant, ParkStart start) {
    namespace eff = ::foundation::effects;
    using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
    using Waiter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block, eff::Effect::Nondet>>;
    ::fixy::Atomic<::fixy::process::ThreadId> waiting_tid{::fixy::process::ThreadId{}};
    ::fixy::futex::FutexWord end_word{0};
    auto parked = [&waiting_tid, &end_word, start]() noexcept {
        const ::fixy::InitLoadCtx startup{eff::testing::init()};
        const Waiter waiter{eff::testing::bg()};
        if (start == ParkStart::late) {
            const auto wall = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(startup);
            const auto now = [&wall]() noexcept {
                return wall.read(eff::testing::test().nondet).expect("a read of the monotonic clock").peek();
            };
            const std::uint64_t begin = now();
            while (now() - begin < kLateParkNs) {}
        }
        waiting_tid.store_release(::fixy::process::current_thread(startup));
        while (end_word.load_acquire() == 0) {
            static_cast<void>(
                ::fixy::futex::wait(waiter, end_word, 0).expect("the parked thread waits on the word of the end"));
        }
    };
    auto measure = [&waiting_tid, &end_word, plant]() noexcept {
        const Waiter waker{eff::testing::bg()};
        wait_for_park(waiting_tid);
        bench::Run run = bench::Run("parked steal").samples(400).warmup(1).batch(1).max_wall_ms(kParkedCapMs);
        for (bench::PlantedSteal const& steal : plant) {
            static_cast<void>(run.steal_for_test(kTest, steal));
        }
        bench::Report report = run.measure([]() noexcept {});
        end_word.store_release(1);
        static_cast<void>(::fixy::futex::wake_all(waker, end_word).expect("the kernel wakes the parked thread"));
        return report;
    };
    auto values = ::fixy::thread::run_beside(Starter{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                             std::move(parked), measure)
                      .expect("the thread door starts the parked thread");
    auto [parked_end, report] = std::move(values);
    return std::move(report);
}

// The steal clock judges each window of a report whose thread parks
// (WindowRule::Park).  A planted steal of 500 us on two cores in window 3
// makes the windows 2 and 3 not clean, and each other window clean.  The
// steal of the whole loop is over the bound of one window, but the windows
// decide.  A planted read of core 0 that is not whole at the end of window 1
// leaves the windows 1 and 2 with no known steal, so the windows 0, 1 and 2
// are not clean.  With no plant, a Run under ctest has no claim and no clock,
// so no window judges the report, as before the clock.
void test_planted_steal_judges_parked_windows() {
    constexpr std::uint64_t kStolenNs = 500000;
    bench::Report const stolen = measure_parked(
        ::fixy::some(bench::PlantedSteal{.cores = 2, .stolen_window = 3, .stolen_ns = kStolenNs}), ParkStart::at_once);
    if (stolen.pause.basis == bench::PauseBasis::NotMeasured) return;
    CHECK(stolen.pause.parked_threads >= 1u);
    CHECK(stolen.pause.steal_source == bench::StealSource::Clock && stolen.pause.clock_cores == 2u);
    CHECK(stolen.pause.clock_steal_max_ns == kStolenNs && stolen.pause.has_steal());
    CHECK(stolen.window_rule == bench::WindowRule::Park && stolen.is_window_judged);
    CHECK(stolen.window_count >= bench::kWindows && stolen.window_steal_ns.size() == stolen.window_count);
    CHECK(*stolen.window_steal_ns.view().get(3).expect("the report has window 3") == kStolenNs);
    CHECK(*stolen.window_steal_ns.view().get(2).expect("the report has window 2") == 0u);
    CHECK(stolen.clean_windows + 2 == stolen.window_count && stolen.steal_unknown_windows == 0u);

    bench::Report const torn =
        measure_parked(::fixy::some(bench::PlantedSteal{.cores = 2, .torn_window = 1}), ParkStart::at_once);
    if (torn.pause.basis == bench::PauseBasis::NotMeasured) return;
    CHECK(torn.window_rule == bench::WindowRule::Park && torn.steal_unknown_windows == 2u);
    CHECK(*torn.window_steal_ns.view().get(1).expect("the report has window 1") == bench::kStealNotKnown);
    CHECK(torn.clean_windows + 3 == torn.window_count);

    bench::Report const unplanted = measure_parked(::fixy::none, ParkStart::at_once);
    CHECK(unplanted.pause.parked_threads >= 1u && unplanted.pause.spinning_threads == 0u);
    CHECK(unplanted.window_rule == bench::WindowRule::None && !unplanted.is_window_judged);
    ::fixy::report(::fixy::Sink::Err,
                   "test_bench_harness: the planted steal of {} us in window 3 left {} of {} windows clean\n",
                   kStolenNs / 1000, stolen.clean_windows, stolen.window_count);
}

// A thread that comes late to its wait still parks in the report.  The late
// thread spins in the state R for two times the cap of the Run before its
// wait, as a thread that the load of the host keeps from its wait.  The
// fixture starts the Run only after the harness reads the thread in its wait,
// so the first reading holds the thread parked.  A Run that starts at once
// reads the thread in R at its first reading, and the thread makes no switch
// before the last reading, so the report counts it as spun.
void test_late_park_counts_the_thread_parked() {
    bench::Report const late = measure_parked(::fixy::none, ParkStart::late);
    if (late.pause.basis == bench::PauseBasis::NotMeasured) return;
    CHECK(late.pause.parked_threads >= 1u && late.pause.spinning_threads == 0u);
    CHECK(late.window_rule == bench::WindowRule::None && !late.is_window_judged);
}

// The judgment of planted readings of the control.  Four windows of 10, 20, 30 and
// 40 samples have five readings.  A reading with a slow part makes the window
// before it and the window after it slow, and the report counts their samples.
void test_control_judges_planted_readings() {
    using Readings = ::fixy::FixedArray<bench::ControlReading, 5>;
    constexpr bench::ControlReading kFast{.chain = 1000, .wide = 2000};
    const ::fixy::FixedArray<std::size_t, 4> ends{10, 30, 60, 100};
    const auto judge = [&ends](Readings const& readings,
                               bench::ControlScale scale = {.ns_per_tick = 0.5, .grain_ticks = 1}) {
        return bench::judge_control(readings.view(), ends.view(), scale);
    };

    const bench::Control quiet = judge(Readings{kFast, kFast, kFast, kFast, kFast});
    CHECK(quiet.readings == 5u && quiet.slow_windows == 0u && quiet.slow_samples == 0u);
    // The chain has 2048 adds in 500 ns, and the wide adds are 8192 in 2000 ticks
    // of 2.048 cycles.
    CHECK(quiet.core_ghz > 4.095 && quiet.core_ghz < 4.097);
    CHECK(quiet.adds_per_cycle > 1.99 && quiet.adds_per_cycle < 2.01);
    CHECK(quiet.slowest_chain > 0.999 && quiet.slowest_chain < 1.001);

    // Other work on the core at the reading 2: only the wide adds are slow.
    const bench::Control neighbour =
        judge(Readings{kFast, kFast, bench::ControlReading{.chain = 1000, .wide = 3900}, kFast, kFast});
    CHECK(neighbour.slow_windows == 2u && neighbour.slow_samples == 50u);
    CHECK(neighbour.slowest_wide > 1.94 && neighbour.slowest_wide < 1.96 && neighbour.slowest_chain < 1.001);

    // A lower clock at the first reading makes only the first window slow.
    const bench::Control clock =
        judge(Readings{bench::ControlReading{.chain = 1100, .wide = 2200}, kFast, kFast, kFast, kFast});
    CHECK(clock.slow_windows == 1u && clock.slow_samples == 10u);
    CHECK(clock.slowest_chain > 1.09 && clock.slowest_chain < 1.11);

    // A part at the bound of 5 % is not slow, and a part over it is.
    const Readings at_bound{kFast, kFast, kFast, kFast, bench::ControlReading{.chain = 1050, .wide = 2100}};
    CHECK(judge(at_bound).slow_windows == 0u);
    const Readings over_bound{kFast, kFast, kFast, kFast, bench::ControlReading{.chain = 1051, .wide = 2000}};
    CHECK(judge(over_bound).slow_windows == 1u);
    // A TSC with a coarse step allows two steps.
    CHECK(judge(over_bound, bench::ControlScale{.grain_ticks = 40}).slow_windows == 0u);

    // A run that is slow from its first reading to its last one has no better
    // reading of its own.  An earlier run of the process with two times the adds in
    // one cycle makes each of its windows slow.
    const bench::Control slow_run =
        judge(Readings{kFast, kFast, kFast, kFast, kFast},
              bench::ControlScale{.ns_per_tick = 0.5, .grain_ticks = 1, .best_adds_per_cycle = 4.0});
    CHECK(slow_run.slow_windows == 4u && slow_run.slow_samples == 100u);
    CHECK(slow_run.slowest_wide > 1.99 && slow_run.slowest_wide < 2.01);

    // Memory reads of 800, 1000, 1100, 4000 and 1200 ticks have the median 1100, so
    // each window with the reading 3 has a mean of over 1.4 times the median.  Eight
    // reads in 1100 ticks of 0.5 ns take 68.75 ns each.
    constexpr auto kMemory = [](std::uint32_t ticks) {
        return bench::ControlReading{.chain = 1000, .wide = 2000, .memory = ticks};
    };
    const Readings slow_reads{kMemory(800), kMemory(1000), kMemory(1100), kMemory(4000), kMemory(1200)};
    CHECK(bench::median_memory_ticks(slow_reads.view()) == 1100u);
    const bench::Control reads = judge(slow_reads);
    CHECK(reads.slow_windows == 0u && reads.slow_memory_windows == 2u && reads.slow_memory_samples == 70u);
    CHECK(reads.memory_ns > 68.7 && reads.memory_ns < 68.8);
    CHECK(reads.slowest_memory > 2.36 && reads.slowest_memory < 2.37);
    // One slow reading beside a quiet one is not over the bound of the mean.
    const Readings one_read{kMemory(1000), kMemory(1000), kMemory(1700), kMemory(1000), kMemory(1000)};
    CHECK(judge(one_read).slow_memory_windows == 0u);
    // An earlier run with a median of 500 ticks makes each window slow.
    const Readings even{kMemory(1000), kMemory(1000), kMemory(1000), kMemory(1000), kMemory(1000)};
    CHECK(judge(even).slow_memory_windows == 0u);
    CHECK(judge(even, bench::ControlScale{.ns_per_tick = 0.5, .grain_ticks = 1, .best_memory_ticks = 500})
              .slow_memory_windows
          == 4u);

    const bench::Control none = bench::judge_control(::fixy::View<const bench::ControlReading>{},
                                                     ::fixy::View<const std::size_t>{}, bench::ControlScale{});
    CHECK(none.readings == 0u && none.slow_windows == 0u);
}

// A Run reads the control before its first window and after each window.  A
// planted slow reading at the place 2 makes the windows 1 and 2 of its report slow,
// and a plant with no slow reading makes none.
void test_planted_slow_control_marks_its_windows() {
    const auto measure = [](bench::PlantedControl planted) {
        return bench::Run("planted control")
            .samples(500)
            .warmup(1)
            .batch(1)
            .control_for_test(kTest, planted)
            .measure([]() noexcept {});
    };
    const bench::Report slow = measure(bench::PlantedControl{.slow_reading = 2});
    CHECK(slow.window_count >= bench::kWindows && slow.control.readings == slow.window_count + 1);
    CHECK(slow.control.slow_windows == 2u);
    CHECK(slow.control.slow_samples > 0u && slow.control.slow_samples < slow.pct.n);
    CHECK(slow.control.slowest_wide > 1.99 && slow.control.slowest_wide < 2.01);

    const bench::Report first = measure(bench::PlantedControl{.slow_reading = 0});
    CHECK(first.control.slow_windows == 1u);

    const bench::Report memory = measure(bench::PlantedControl{.slow_memory = 2});
    CHECK(memory.control.slow_memory_windows == 2u && memory.control.slow_windows == 0u);
    CHECK(memory.control.slow_memory_samples > 0u && memory.control.slow_memory_samples < memory.pct.n);

    const bench::Report quiet = measure(bench::PlantedControl{});
    CHECK(quiet.control.slow_windows == 0u && quiet.control.slow_samples == 0u);
    CHECK(quiet.control.slow_memory_windows == 0u);
}

// A Run with no plant reads the control on the host: each window has its two
// readings, and the report gives a clock of the core and the adds in one cycle.
void test_run_reads_the_control_of_the_host() {
    const bench::Report report =
        bench::Run("control of the host").samples(500).warmup(1).batch(1).measure([]() noexcept {});
    CHECK(report.control.readings == report.window_count + 1);
    CHECK(report.control.core_ghz > 0.1 && report.control.core_ghz < 20.0);
    CHECK(report.control.adds_per_cycle > 0.5 && report.control.adds_per_cycle < 16.0);
    CHECK(report.control.slow_windows <= report.window_count);
    CHECK(report.control.memory_ns > 1.0 && report.control.memory_ns < 100000.0);
}

}  // namespace

int main() {
    std::fprintf(stderr, "test_bench_harness: start\n");

    test_percentile_interp();
    test_percentiles_compute();
    test_bootstrap_ci();
    test_compare();
    test_snapshot_subtract();
    test_clobber_array_noexcept();
    test_clobber_array_does_not_mutate();
    test_clobber_array_various_types();
    test_clobber_array_empty_and_single();
    test_clobber_array_source_container_diversity();
    test_sink_keeps_each_value();
    test_cycle_floor_marks_a_row();
    test_indirect_branches_mark_a_row();
    test_run_counts_mispredicted_calls();
    test_measure_with_gives_the_state_back();
    test_row_home_holds_fixed_page_offsets();
    test_run_in_home_times_a_home();
    test_run_pins_through_the_door_and_restores();
    test_fan_out_keeps_the_worker_affinity();
    test_core_of_run_stays_in_the_affinity();
    test_slots_take_distinct_cores();
    test_slots_follow_the_order_of_the_claim();
    test_spread_of_a_run();
    test_measuring_core_of_a_claim();
    test_fan_out_core_of_a_claim();
    test_pins_of_the_threads_of_a_run();
    test_setup_core_takes_the_load_and_the_free();
    test_pause_between_planted_readings();
    test_pause_of_other_threads_between_planted_readings();
    test_steal_ticks_of_planted_stat();
    test_node_pages_of_planted_maps();
    test_core_steals_read_the_real_stat();
    test_thread_delays_read_the_calling_thread();
    test_pause_between_counts_steal();
    test_pause_between_counts_spinning_threads();
    test_spin_bound_follows_the_share_of_the_claim();
    test_lost_bound_follows_the_tick();
    test_planted_switches_replace_only_the_count();
    test_planted_pause_is_caught();
    test_planted_sleep_is_judged_by_run_delay();
    test_run_delay_fits_the_wall_window_under_load();
    test_planted_gap_stays_out_of_the_run_delay();
    test_steal_clock_judges_a_run_with_no_windows();
    test_steal_windows_judge_the_window_and_the_next();
    test_planted_steal_judges_parked_windows();
    test_late_park_counts_the_thread_parked();
    test_control_judges_planted_readings();
    test_planted_slow_control_marks_its_windows();
    test_run_reads_the_control_of_the_host();
    test_processor_of_stat();
    test_environment_values();
    test_texts_of_reports();
    test_freq_of_text();
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    test_offcpu_top_keeps_the_longest();
#endif
    test_spread_of_planted_windows();
    test_median_of_a_part();
    test_run_measures_in_windows();
    test_window_count_of_a_plan();
    test_clean_windows_of_planted_losses();
    test_per_operation_divides_each_time();
    test_report_of_samples();
    test_windows_judge_no_sleep();

    // The count of the groups that main runs.  The group of the off-CPU top
    // runs only in a build with BPF.
#if defined(CRUCIBLE_HAVE_BPF) && CRUCIBLE_HAVE_BPF
    constexpr int kNumGroups = 40;
#else
    constexpr int kNumGroups = 39;
#endif
    if (g_failures == 0) {
        ::fixy::check::pass(kTest, "test_bench_harness: PASS ({} groups, 0 failures)\n", kNumGroups);
        return 0;
    }
    std::fprintf(stderr, "test_bench_harness: FAIL (%d groups, %d CHECK failure(s))\n", kNumGroups, g_failures);
    return 1;
}
