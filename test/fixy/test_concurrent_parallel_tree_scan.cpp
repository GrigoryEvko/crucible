// The parallel sum scans of fixy/concurrent/ParallelTree.h, run for real on
// 1, 2, 4, 8 and 16 threads (parallel_tree_test.h).  Each output must have
// the bits of scan_inclusive_sums and scan_exclusive_sums of one thread.

#include <fixy/Core.h>
#include <fixy/concurrent/ParallelTree.h>
#include <foundation/core/Scan.h>

#include "../foundation/golden_digest.h"
#include "../foundation/nan_outputs.h"
#include "../foundation/shared_run_owner.h"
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

// The parallel sum scan of kind of part into parallel, and the scan of one
// thread into single, each through a frame of its owner.
template <class Parts>
void scan_both(tree::BgCtx const& ctx, Parts const& parts, ::foundation::core::ScanKind kind, View<float const> part,
               HeapArray<float>& parallel, HeapArray<float>& single) noexcept {
    parallel = ::foundation::core::with_mut(std::move(parallel), [&ctx, &parts, kind, part](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, (::fixy::concurrent::scan_sums_in_parallel(ctx, parts, tree::test_alloc(), kind,
                                                                               part, std::move(out))
                                         .is_ok()));
    });
    single = ::foundation::core::with_mut(std::move(single), [kind, part](auto out) noexcept {
        if (kind == ::foundation::core::ScanKind::Inclusive) {
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::scan_inclusive_sums(part, std::move(out)).is_ok());
        } else {
            CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::scan_exclusive_sums(part, std::move(out)).is_ok());
        }
    });
}

// The parallel sum scans give the bits of the scans of one thread for each
// count.  The digest of the parallel scans goes out under name, which each
// shard count of one list of counts shares, so the runner of repetitions
// finds two shard counts that give two digests.
template <class Parts, std::size_t Counts>
void check_scans(Parts const& parts, View<float const> all, ::fixy::FixedArray<std::size_t, Counts> const& counts,
                 ::fixy::TextView name) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    std::uint64_t digest = ::crucible::test::golden::kFnvOffset;
    for (std::size_t const count : counts) {
        View<float const> const part = all.window(0, count).expect("the part fits the run");
        HeapArray<float> parallel_scan = ::foundation::core::mint_heap_array(
            tree::test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"), 0.0f);
        HeapArray<float> single_scan = ::foundation::core::mint_heap_array(
            tree::test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"), 0.0f);
        scan_both(ctx, parts, ::foundation::core::ScanKind::Inclusive, part, parallel_scan, single_scan);
        CRUCIBLE_TEST_ASSERT(
            kTest, tree::same_runs(View<float const>{parallel_scan.view()}, View<float const>{single_scan.view()}));
        digest = ::crucible::test::golden::fold_outputs(digest, View<float const>{parallel_scan.view()});
        scan_both(ctx, parts, ::foundation::core::ScanKind::Exclusive, part, parallel_scan, single_scan);
        CRUCIBLE_TEST_ASSERT(
            kTest, tree::same_runs(View<float const>{parallel_scan.view()}, View<float const>{single_scan.view()}));
        digest = ::crucible::test::golden::fold_outputs(digest, View<float const>{parallel_scan.view()});
    }
    ::fixy::check::output_digest(kTest, name, ::fixy::check::OutputDigest{digest});
}

void test_scans_on_each_thread_count() {
    HeapArray<float> const run = tree::draw_floats(tree::kLongest, 0x9A4A0005u);
    View<float const> const all{run.view()};
    ::fixy::TextView const scans{"parallel sum scans of the counts kCounts"};
    ::fixy::Box<pool_host_rig::Host> const host = pool_host_rig::mint_host();
    check_scans(tree::waiting_ranges(1), all, tree::kCounts, scans);
    check_scans(tree::waiting_ranges(2), all, tree::kCounts, scans);
    check_scans(tree::waiting_ranges(4), all, tree::kCounts, scans);
    check_scans(tree::waiting_ranges(8), all, tree::kCounts, scans);
    check_scans(tree::waiting_ranges(16), all, tree::kWideCounts,
                ::fixy::TextView{"parallel sum scans of the counts kWideCounts"});
    check_scans(tree::independent_ranges(*host, 8), all, tree::kCounts, scans);
}

// Each output of the parallel scan and of the scan of one thread has the
// output bits of the scan of one thread: the canonical NaN for a NaN (the
// values outside the bound of foundation/core/Reduce.h).
void check_canonical_outputs(View<float const> parallel, View<float const> single) noexcept {
    for (auto const [left, right] : parallel.walk().try_zip(single.walk()).expect("the two runs have one count")) {
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::float_bits(*left) == ::crucible::test::output_bits(*right));
        CRUCIBLE_TEST_ASSERT(kTest, ::crucible::test::float_bits(*right) == ::crucible::test::output_bits(*right));
    }
}

// A run with NaNs and infinities gives the canonical NaN at each NaN output
// of both kinds, on each thread count.
template <class Parts>
void check_nan_scans(Parts const& parts, View<float const> all) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    ::fixy::FixedArray<::foundation::core::ScanKind, 2> const kinds{::foundation::core::ScanKind::Inclusive,
                                                                    ::foundation::core::ScanKind::Exclusive};
    for (std::size_t const count : tree::kCounts) {
        View<float const> const part = all.window(0, count).expect("the part fits the run");
        HeapArray<float> parallel_scan = ::foundation::core::mint_heap_array(
            tree::test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"), 0.0f);
        HeapArray<float> single_scan = ::foundation::core::mint_heap_array(
            tree::test_alloc(),
            ::foundation::core::HeapCount<float>::expect_fits(count, "the count of the test fits a layout"), 0.0f);
        for (::foundation::core::ScanKind const kind : kinds) {
            scan_both(ctx, parts, kind, part, parallel_scan, single_scan);
            check_canonical_outputs(View<float const>{parallel_scan.view()}, View<float const>{single_scan.view()});
        }
    }
}

// The count of a run of two grains and one element, so two shards of the
// scan each get the elements of one grain or more.
constexpr std::size_t kTwoGrains = 2 * ::fixy::concurrent::parallel_tree_grain + 1;

// The control: the input can be the run of out, because each shard then reads
// only the elements that it writes.  The scan in place gives the bits of the
// scan of one thread into a run of its own.
[[nodiscard]] bool scan_in_place_matches() {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    HeapArray<float> run = tree::draw_floats(kTwoGrains, 0x9A4A0008u);
    HeapArray<float> single = ::foundation::core::mint_heap_array(
        tree::test_alloc(), ::foundation::core::HeapCount<float>::constant<kTwoGrains>(), 0.0f);
    View<float const> const drawn{run.view()};
    single = ::foundation::core::with_mut(std::move(single), [drawn](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::scan_inclusive_sums(drawn, std::move(out)).is_ok());
    });
    run = ::foundation::core::with_mut(std::move(run), [&ctx](auto out) noexcept {
        View<float const> const in{out.view()};
        CRUCIBLE_TEST_ASSERT(kTest, (::fixy::concurrent::scan_sums_in_parallel(
                                         ctx, tree::waiting_ranges(2), tree::test_alloc(),
                                         ::foundation::core::ScanKind::Inclusive, in, std::move(out))
                                         .is_ok()));
    });
    return tree::same_runs(View<float const>{run.view()}, View<float const>{single.view()});
}

// The type route: an input that is a ViewMut of another frame proves by its
// brand that it shares no element with out (the alias proof of
// foundation/core/Frame.h), so the scan makes no test of the overlap.  The
// result has the bits of the scan of one thread.
[[nodiscard]] bool scan_branded_input_matches() {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    HeapArray<float> source = tree::draw_floats(kTwoGrains, 0x9A4A0009u);
    HeapArray<float> parallel = ::foundation::core::mint_heap_array(
        tree::test_alloc(), ::foundation::core::HeapCount<float>::constant<kTwoGrains>(), 0.0f);
    HeapArray<float> single = ::foundation::core::mint_heap_array(
        tree::test_alloc(), ::foundation::core::HeapCount<float>::constant<kTwoGrains>(), 0.0f);
    View<float const> const drawn{source.view()};
    single = ::foundation::core::with_mut(std::move(single), [drawn](auto out) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, ::foundation::core::scan_inclusive_sums(drawn, std::move(out)).is_ok());
    });
    source = ::foundation::core::with_mut(std::move(source), [&ctx, &parallel](auto input) noexcept {
        parallel = ::foundation::core::with_mut(std::move(parallel), [&ctx, &input](auto out) noexcept {
            static_assert(::foundation::core::DisjointInput<decltype(input), typename decltype(out)::brand_type>);
            CRUCIBLE_TEST_ASSERT(kTest, (::fixy::concurrent::scan_sums_in_parallel(
                                             ctx, tree::waiting_ranges(2), tree::test_alloc(),
                                             ::foundation::core::ScanKind::Inclusive, input, std::move(out))
                                             .is_ok()));
        });
    });
    return tree::same_runs(View<float const>{parallel.view()}, View<float const>{single.view()});
}

// The tag of a region of carries that the test gives the form with a region.
struct TestCarries {
    using permission_row = tree::eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

// The value of each output before a refused scan, which no write changes.
constexpr float kUnwritten = 7.0f;

// True when each element of run has the bits of kUnwritten.
[[nodiscard]] bool is_unwritten(View<float const> run) noexcept {
    for (float const& element : run) {
        if (!tree::same_bits(element, kUnwritten)) return false;
    }
    return true;
}

using ScanResult = ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ScanError>;

// The serial sum scan of kind of in into out.
template <class Out>
[[nodiscard]] ScanResult scan_serially(::foundation::core::ScanKind kind, View<float const> in, Out out) noexcept {
    if (kind == ::foundation::core::ScanKind::Inclusive) {
        return ::foundation::core::scan_inclusive_sums(in, std::move(out));
    }
    return ::foundation::core::scan_exclusive_sums(in, std::move(out));
}

// Where the input and the output of a scan lie in one run of drawn elements.
struct ScanCut {
    std::size_t in_start = 0;
    std::size_t in_count = 0;
    std::size_t out_start = 0;
    std::size_t out_count = 0;
};

// The form of a scan that a test of a refusal runs.
enum class ScanForm : std::uint8_t {
    Serial,
    Parallel,
};

// Runs the sum scan of kind in the form over a copy of drawn, with the input
// and the output at the cut, and gives its result.  A refused scan leaves the
// copy as drawn.  The two forms share one frame door, so the test makes one
// instance of the parallel scan for each count of shards.
template <class Parts>
[[nodiscard]] ScanResult scan_at_cut(Parts const& parts, View<float const> drawn, ScanCut cut,
                                     ::foundation::core::ScanKind kind, ScanForm form) noexcept {
    HeapArray<float> run = ::foundation::core::mint_heap_array_copy<float>(tree::test_alloc(), drawn);
    auto [result, back] = ::foundation::core::with_mut(std::move(run), [&parts, cut, kind, form](auto whole) noexcept {
        tree::BgCtx const ctx{tree::eff::testing::bg()};
        View<float const> const in =
            View<float const>{whole.view()}.window(cut.in_start, cut.in_count).expect("the input fits the run");
        auto [low, rest] = ::foundation::core::split_at(std::move(whole), cut.out_start).expect("the cut fits the run");
        auto [out, high] = ::foundation::core::split_at(std::move(rest), cut.out_count).expect("the cut fits the run");
        static_cast<void>(low.size() + high.size());
        if (form == ScanForm::Serial) return scan_serially(kind, in, std::move(out));
        return ::fixy::concurrent::scan_sums_in_parallel(ctx, parts, tree::test_alloc(), kind, in, std::move(out));
    });
    CRUCIBLE_TEST_ASSERT(kTest, result.is_ok() || tree::same_runs(View<float const>{back.view()}, drawn));
    return result;
}

// A cut that each scan refuses, and the error of the refusal.
struct Refusal {
    ScanCut cut;
    ::foundation::core::ScanError error = ::foundation::core::ScanError::LengthMismatch;
};

// The refusals over a run of 2 * kTwoGrains + 2 elements and an output of
// kTwoGrains elements: an input of one element less and one element more,
// apart from the output, and an input at a shift of one element before and
// after the output.  With no test of the overlap, shard 0 of the input after
// the output reads in[16383], which is the element out[16384] that shard 1
// writes.
constexpr ::fixy::FixedArray<Refusal, 4> kRefusals{
    Refusal{.cut = {.in_start = kTwoGrains + 1, .in_count = kTwoGrains - 1, .out_start = 0, .out_count = kTwoGrains},
            .error = ::foundation::core::ScanError::LengthMismatch},
    Refusal{.cut = {.in_start = kTwoGrains + 1, .in_count = kTwoGrains + 1, .out_start = 0, .out_count = kTwoGrains},
            .error = ::foundation::core::ScanError::LengthMismatch},
    Refusal{.cut = {.in_start = 0, .in_count = kTwoGrains, .out_start = 1, .out_count = kTwoGrains},
            .error = ::foundation::core::ScanError::PartialOverlap},
    Refusal{.cut = {.in_start = 1, .in_count = kTwoGrains, .out_start = 0, .out_count = kTwoGrains},
            .error = ::foundation::core::ScanError::PartialOverlap},
};

// Each refusal of the parallel scan is the error of the serial scan for each
// kind, with no write.
template <class Parts>
[[nodiscard]] bool do_refusals_match(Parts const& parts, View<float const> drawn) noexcept {
    bool is_each = true;
    for (::foundation::core::ScanKind const kind : ::fixy::FixedArray<::foundation::core::ScanKind, 2>{
             ::foundation::core::ScanKind::Inclusive, ::foundation::core::ScanKind::Exclusive}) {
        for (Refusal const& refusal : kRefusals) {
            ScanResult const parallel = scan_at_cut(parts, drawn, refusal.cut, kind, ScanForm::Parallel);
            ScanResult const serial = scan_at_cut(parts, drawn, refusal.cut, kind, ScanForm::Serial);
            is_each = is_each && parallel == serial
                   && parallel.err() == ::foundation::core::Option<::foundation::core::ScanError>::some(refusal.error);
        }
    }
    return is_each;
}

// The form with a region gives the error of the serial scan with no write,
// and the region of the carries back.
[[nodiscard]] bool does_region_form_refuse(View<float const> drawn) noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    View<float const> const in = drawn.window(0, kTwoGrains - 1).expect("the input fits the run");
    HeapArray<float> region_out = ::foundation::core::mint_heap_array(
        tree::test_alloc(), ::foundation::core::HeapCount<float>::constant<kTwoGrains>(), kUnwritten);
    HeapArray<float> carry_slots = ::foundation::core::mint_heap_array(
        tree::test_alloc(),
        ::foundation::core::HeapCount<float>::expect_fits(::fixy::concurrent::count_parallel_tree_partials(in.size()),
                                                          "the count of the test fits a layout"),
        0.0f);
    auto [region_form, region_back] =
        ::foundation::core::with_mut(std::move(region_out), [&ctx, in, &carry_slots](auto out) noexcept {
            auto [result, carries_back] =
                ::fixy::with_region<TestCarries>(std::move(carry_slots), [&ctx, in, &out](auto carries) noexcept {
                    auto parts = ::fixy::concurrent::scan_sums_in_parallel(ctx, tree::waiting_ranges(2),
                                                                           ::foundation::core::ScanKind::Inclusive, in,
                                                                           std::move(out), std::move(carries));
                    return ::foundation::core::Record{std::move(parts.result), std::move(parts.carries)};
                });
            carry_slots = std::move(carries_back);
            return std::move(result);
        });
    ScanResult const want = ::foundation::core::err(::foundation::core::ScanError::LengthMismatch);
    return region_form == want && carry_slots.size() == ::fixy::concurrent::count_parallel_tree_partials(in.size())
        && is_unwritten(View<float const>{region_back.view()});
}

// Each refusal of the parallel scan is the result of the serial scan, on 1
// thread and on 8 threads.  The refusal comes before a shard starts, so the
// count of threads changes no result.
void test_refusals_match_the_serial_scan() {
    HeapArray<float> const run = tree::draw_floats(2 * kTwoGrains + 2, 0x9A4A000Bu);
    View<float const> const drawn{run.view()};
    CRUCIBLE_TEST_ASSERT(kTest, do_refusals_match(tree::waiting_ranges(1), drawn));
    CRUCIBLE_TEST_ASSERT(kTest, do_refusals_match(tree::waiting_ranges(8), drawn));
    CRUCIBLE_TEST_ASSERT(kTest, does_region_form_refuse(drawn));
}

using SharedFloats = ::foundation::core::shared_run_probe::SharedRunOwner<float>;

// Scans input into out out of line, so the optimizer proves no overlap of the
// planted runs at the call, and the oracle of the scan stops the child.  True
// when the scan gives no error.
template <class Input, class Out>
[[gnu::noipa]] bool scan_out_of_line(tree::BgCtx const& ctx, Input const& input, Out out) noexcept {
    return ::fixy::concurrent::scan_sums_in_parallel(ctx, tree::waiting_ranges(2), tree::test_alloc(),
                                                     ::foundation::core::ScanKind::Inclusive, input, std::move(out))
        .is_ok();
}

// A run of two runs of kTwoGrains floats.  Two owners of its parts [Source,
// Source + kTwoGrains) and [Target, Target + kTwoGrains) open two frames, and
// the parallel scan reads the source into the target.  The input and out have
// two brands, so the scan makes no test of the overlap.  True when the scan
// gives no error.
template <std::size_t Source, std::size_t Target>
[[nodiscard]] bool scan_through_two_owners() noexcept {
    tree::BgCtx const ctx{tree::eff::testing::bg()};
    HeapArray<float> run = tree::draw_floats(2 * kTwoGrains, 0x9A4A000Cu);
    bool is_scanned = false;
    run = ::foundation::core::with_mut(std::move(run), [&ctx, &is_scanned](auto whole) noexcept {
        SharedFloats const all = SharedFloats::of(std::move(whole));
        static_cast<void>(::foundation::core::with_mut(all.share(Source, kTwoGrains), [&ctx, &all, &is_scanned](
                                                                                          auto input) noexcept {
            static_cast<void>(::foundation::core::with_mut(all.share(Target, kTwoGrains), [&ctx, &input, &is_scanned](
                                                                                              auto out) noexcept {
                static_assert(::foundation::core::DisjointInput<decltype(input), typename decltype(out)::brand_type>);
                is_scanned = scan_out_of_line(ctx, input, std::move(out));
            }));
        }));
    });
    return is_scanned;
}

void test_input_of_a_scan() {
    CRUCIBLE_TEST_ASSERT(kTest, scan_in_place_matches());
    CRUCIBLE_TEST_ASSERT(kTest, scan_branded_input_matches());
    // Two parts of one run that share no byte scan in each build.  Two parts
    // that share a byte end the process before a range starts, in a build with
    // the test oracles.  A build with no oracle runs no such call.
    CRUCIBLE_TEST_ASSERT(kTest, (scan_through_two_owners<0, kTwoGrains>()));
    if constexpr (::foundation::has_test_oracles) {
        ::fixy::check::expect_dies(
            kTest, [] noexcept { static_cast<void>(scan_through_two_owners<0, 1>()); },
            ::fixy::TextView{"two runs of two brands share a byte"});
    }
}

void test_nan_scans_are_canonical() {
    HeapArray<float> run = tree::draw_floats(tree::kLongest, 0x9A4A0006u);
    run = ::fixy::with_mut(std::move(run), [](auto elements) noexcept {
        ::crucible::test::put_specials(elements, 0x9A4A0007u);
        auto first = elements.get_mut(0).expect("a test reads an element at or past the count of its View");
        *first = ::fixy::bit_cast<float>(0x7F800001u);
    });
    View<float const> const all{run.view()};
    check_nan_scans(tree::waiting_ranges(1), all);
    check_nan_scans(tree::waiting_ranges(4), all);
    check_nan_scans(tree::waiting_ranges(8), all);
}

}  // namespace

int main() {
    test_refusals_match_the_serial_scan();
    test_input_of_a_scan();
    test_scans_on_each_thread_count();
    test_nan_scans_are_canonical();
    ::fixy::check::pass(kTest, "test_concurrent_parallel_tree_scan: all tests passed\n");
    return 0;
}
