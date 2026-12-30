#pragma once

// The parallel forms of the tree reduce and the scans of foundation/core.
// Each one gives the bits of the form of one thread in the mode of the base
// (foundation/core/FpMode.h), for each count of ranges, each count of threads,
// each schedule and each mode of the calling thread.
//
//   sum_by_tree_in_parallel(ctx, parts, elements, partials)
//   sum_by_tree_in_parallel(ctx, parts, alloc, elements)
//   reduce_by_tree_in_parallel(ctx, parts, elements, partials, combine)
//   reduce_by_tree_in_parallel(ctx, parts, alloc, elements, combine)
//   scan_sums_in_parallel(ctx, parts, kind, input, out, carries)
//   scan_sums_in_parallel(ctx, parts, alloc, kind, input, out)
//   sum_segments_by_tree_in_parallel(ctx, parts, input, offsets, sums)
//
// A form with a region takes its slots from the caller, for a caller that
// keeps one region for many calls.  A form with the allocation capability
// takes its slots from a HeapArray of its own, so the allocation shows at
// the call.  parts are the parts of the loops of fixy/concurrent/Spawn.h:
// independent_parts(host), or waiting_parts(ranges) for a stated count of
// threads.  The bodies of these forms wait for no sibling, so a run of fewer
// grains than ranges takes one range for each grain.  The combine of a reduce is
// a body of the caller.  When it can write an object that two threads can write,
// also through an element, it can count on each range, so the reduce keeps the
// stated count and gives FewerGrainsThanRanges for fewer grains.
//
// Errors
//   Each form gives the error of its serial form of foundation/core for the
//   same inputs, before a range starts and with no write.  A scan gives the
//   ScanError of the serial scan: LengthMismatch for two counts that differ,
//   and PartialOverlap for an input that shares some elements with the output
//   and is not its run.  Offsets that fail check_segment_offsets give its
//   SegmentError.  A region of another count of slots gives
//   OutputCountMismatch of a sum or a reduce, and LengthMismatch of a scan.  A
//   form with a region gives the region back with the error.
//
// Split
//   The run divides into grains of parallel_tree_grain elements, and the
//   last grain holds the rest.  The caller gives a region of one slot for
//   each grain (count_parallel_tree_partials).  for_each_grain_range of
//   fixy/concurrent/Spawn.h cuts the grains into ranges, and the body of each
//   span of whole grains that a member of the loop takes computes the grains
//   of the span into their slots.  A grain is a node of the tree (the order
//   of foundation/core/Reduce.h), and each grain writes the slot of its own
//   index, so the cut of the ranges and the member of each span change no
//   operand.  The calling thread then combines the slots in grain order by
//   the tree of the same rule, and the result has the bits of sum_by_tree or
//   reduce_by_tree of the run.
//
//   The parts pass to the loop.  Independent ranges run on the workers of the
//   host of the parts, as many as the parallelism rule gives for the size of
//   the run.  Waiting parts give each range its own thread, and a test uses
//   them to run a stated count of threads.
//
// Mode
//   Each form computes in one frame of the mode of the base (run_in_fp_mode of
//   foundation/os/FpControl.h): the loops, the combine of the slots, and the
//   whole run when the loop has one range.  Each range carries that mode to its
//   member (the mode of a job of fixy/concurrent/WorkerPool.h), and so does the
//   thread of a waiting part, which starts in the mode of its starter.  So the
//   combine of a caller runs in the mode of the base and not in the mode of the
//   caller, and the caller gets its mode back.  A caller that wants a reduce in
//   a mode of its own takes reduce_grains of the pool, whose grains run in the
//   mode of the caller.
//
// Writes of a scan
//   A scan takes three phases: the tree sum of each grain into its slot, the
//   exclusive scan of the slots on the calling thread, which makes each slot
//   the carry of its grain (the grains of foundation/core/Scan.h), and the
//   scan of each grain with its carry.  In the third phase the loop reads the
//   slots as the carries and cuts the ViewMut out at the grains of its
//   ranges, so each range writes through the ViewMut of its own grains, and
//   each output has one writer by its type.
//
// Inputs of the ranges
//   The ranges write the slots of a region, while each range reads the
//   elements of the run.  The loop compares the bytes of the run with the
//   slots one time, so a run that shares a byte with the slots ends the
//   process before a range starts (design note 7 of fixy/concurrent/Spawn.h):
//     sum_by_tree and reduce_by_tree  the elements against the partials
//     scan_sums                       the input against the carries
//   The segmented sum gives its checked segments to for_each_cut (design note
//   8 of fixy/concurrent/Spawn.h), whose check finds the elements and the
//   offsets that share a byte with the sums, and the form ends the process
//   for them the same way.  Each of these routes needs a deliberate
//   cut: a region of slots or of carries over the run of the input, sums cut
//   from the run of the elements, or offsets over the bytes of the sums
//   through a window of another element type.  No careless call makes such a
//   cut, so the compare ends the process for them, and the form gives no
//   error value.  The carries and the output of the third phase of a scan are
//   two ViewMuts, so they share no byte by their types.  The combine of
//   reduce_by_tree is a capture of the body of the ranges, so it holds no
//   borrow of a plain object (rule 9 of foundation/Closure.h): a combine that
//   reads a table reads Atomic cells, or it owns the table.
//
// Input of a scan
//   An input that shares elements with the output at a shift lets a range
//   read an element that another range writes, such as in[16383] of range 0
//   and out[16384] of range 1 over one run.  The input of a scan is a View, or
//   a ViewMut through a const reference.  A ViewMut of a brand other than the
//   brand of the output names the run of another frame (the alias proof of
//   foundation/core/Frame.h), so its type proves that the runs do not
//   overlap, and the form makes no test.  A View has no brand and proves
//   nothing.  So for a View the form asks the test of two runs of one count
//   of foundation/core/Reduce.h (is_partial_overlap_) one time, on the
//   calling thread, before a range starts.  The input can be the run of the
//   output, because each range then reads only the elements that it writes,
//   and each other share gives PartialOverlap, as the serial scan gives.  The
//   segmented sum reads the elements of each segment of its shard, which can
//   lie in the sums of another shard, so it permits no share.
//
// Scratch
//   A form with a region gives the region back, and the values of its slots
//   after the call have no meaning.  The segmented sum needs no scratch: it
//   gives the ViewMut of its sums to mint_checked_segments, and for_each_cut
//   cuts the checked segments.  Only a form with the allocation capability
//   allocates.  The form with a region lends the ViewMut of its slots to
//   for_each_grain_range through with_mut, and the body of each range gives
//   its GrainRange to the public grain door of Reduce.h or Scan.h.  A range of
//   the segmented sum gives its part of the checked segments to
//   sum_segments_by_tree, which checks nothing.
//
// Target
//   The sum forms call the SIMD kernels of foundation/core, so they are in
//   the inline namespace CRUCIBLE_SIMD_TARGET (the target namespace of
//   foundation/Platform.h).  The reduce forms with the combine of a caller
//   read no target, and they stay outside it.

#include <fixy/OwnedRegion.h>
#include <fixy/Reductions.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Scan.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FpControl.h>
#include <foundation/permissions/Permission.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

// The grain of the parallel forms: 16384 elements, 64 KiB of floats.  A
// grain is a node of the tree, so the grain changes no bit, only the count of
// the slots and the work of each slot.
inline constexpr std::size_t parallel_tree_grain = std::size_t{1} << 14;

// The count of the slots of the region of a parallel form over count
// elements.
[[nodiscard]] constexpr std::size_t count_parallel_tree_partials(std::size_t count) noexcept {
    return ::foundation::core::count_tree_grains<parallel_tree_grain>(count);
}

// The result of a parallel tree sum: the sum, or OutputCountMismatch for a
// region of another count of slots, and the region of the slots.
template <typename T, typename Whole, typename Brand>
struct [[nodiscard]] TreeSumParts {
    ::foundation::core::Result<T, ::foundation::core::GrainError> sum;
    ::fixy::OwnedRegion<T, Whole, Brand> partials;
};

// The result of a parallel tree reduce: the tree of the run, or no value for
// an empty run, or OutputCountMismatch for a region of another count of
// slots, and the region of the slots.
template <typename T, typename Whole, typename Brand>
struct [[nodiscard]] TreeReduceParts {
    ::foundation::core::Result<::foundation::core::Option<T>, ::foundation::core::GrainError> value;
    ::fixy::OwnedRegion<T, Whole, Brand> partials;
};

// The result of a parallel sum scan: the result of the serial sum scan for
// the same input and output, and the region of the carries.
template <typename T, typename Whole, typename Brand>
struct [[nodiscard]] TreeScanParts {
    ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ScanError> result;
    ::fixy::OwnedRegion<T, Whole, Brand> carries;
};

namespace detail {

namespace eff = ::foundation::effects;

// An input of a scan or of a segmented sum (the input of a scan): a View, or a
// ViewMut through a const reference, of the elements T, with or without a
// const.
template <class In, class T>
concept TreeInput =
    ::foundation::core::KernelInput<In> && std::same_as<std::remove_const_t<typename In::element_type>, T>;

// The View of const elements of an input, which each shard copies and only
// reads.  A ViewMut of a fixed extent that gave its run up, which a hidden
// second name of it reaches, ends the process before a shard starts.
template <class T, class In>
[[nodiscard]] constexpr ::foundation::core::View<T const> input_view_(In const& input) noexcept {
    if constexpr (::foundation::reflect::IsInstanceOf<In, ^^::foundation::core::ViewMut>) {
        ::foundation::core::detail::require_run_(input);
        return ::foundation::core::View<T const>{input.view()};
    } else {
        return ::foundation::core::View<T const>{input};
    }
}

// The bytes that a form reads and writes, for the parallelism rule.
template <typename T>
[[nodiscard]] constexpr WorkBudget budget_of_(std::size_t read, std::size_t written) noexcept {
    return WorkBudget{.read_bytes = ::foundation::core::saturating_mul(read, sizeof(T)),
                      .write_bytes = ::foundation::core::saturating_mul(written, sizeof(T)),
                      .item_count = read};
}

// The plan of the grains of a parallel form over a run of count elements.
[[nodiscard]] constexpr ::foundation::core::GrainPlan<parallel_tree_grain> plan_of_(std::size_t count) noexcept {
    return ::foundation::core::GrainPlan<parallel_tree_grain>{::foundation::core::ElementCount{count}};
}

// The ScanError of the serial scan for the GrainError of a grain loop of a
// scan: PartialOverlap for an output at a shift of the input, and
// LengthMismatch for each count that differs, such as a region of carries of
// another count.
[[nodiscard]] constexpr ::foundation::core::ScanError scan_error_of_(::foundation::core::GrainError error) noexcept {
    return error == ::foundation::core::GrainError::PartialOverlap ? ::foundation::core::ScanError::PartialOverlap
                                                                   : ::foundation::core::ScanError::LengthMismatch;
}

// True for a reduce whose combine can wait for a sibling: the combine can write an object
// that two threads can write, also through an element (rule 13 of foundation/Closure.h).  The
// tag of Nondet of the call comes from the combine or from an element, as in each loop
// (loop_waits of fixy/concurrent/Spawn.h).
template <class Combine, class T>
inline constexpr bool can_combine_wait_ = [] consteval {
    ::foundation::transfer::NondetTag const tag =
        ::foundation::closure::detail::nondet_tag_of(^^Combine, spawn::loop_waits<spawn::BodyCoupling::Independent, T>);
    return ::foundation::transfer::first_writable_cell(^^Combine, tag) != std::meta::info{}
        || ::foundation::transfer::first_writable_cell(^^T, tag) != std::meta::info{};
}();

// The parts of a reduce of a plan of grains grains: the parts as they are for a combine
// that can wait, and else at most one range for each grain.  Complexity: O(1).
template <class Combine, class T, class Parts>
[[nodiscard]] constexpr auto reduce_parts_(Parts const& parts, std::size_t grains) noexcept {
    if constexpr (can_combine_wait_<Combine, T>) {
        static_cast<void>(grains);
        return parts;
    } else {
        return spawn::parts_with_at_most(parts, grains);
    }
}

// Ends the process of a segmented sum whose elements or offsets share a byte
// with its sums (the inputs of the ranges).
[[noreturn]] CRUCIBLE_COLD inline void refuse_shared_segments_() noexcept {
    ::foundation::core::fatal(
        "sum_segments_by_tree_in_parallel: the elements or the offsets share a byte with the sums that the ranges "
        "write");
}

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of the elements, by the grains of the split, with the bits of
// foundation::core::sum_by_tree.  An empty run gives +0.  A region of another
// count of slots gives OutputCountMismatch before a range starts.  Elements
// that share a byte with the partials end the process before a range starts
// (the inputs of the shards).  Complexity: O(n), in the spans of the loop,
// then O(slots) on the calling thread.
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand>
    requires spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::TreeSumElement<T>
[[nodiscard]] TreeSumParts<T, Whole, Brand>
sum_by_tree_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::View<T const> elements,
                        ::fixy::OwnedRegion<T, Whole, Brand>&& partials) noexcept {
    auto const form = [&ctx, &parts, elements](::fixy::OwnedRegion<T, Whole, Brand>&& taken) noexcept {
        WorkBudget const budget = detail::budget_of_<T>(elements.size(), taken.size());
        ::foundation::core::GrainPlan<parallel_tree_grain> const plan = detail::plan_of_(elements.size());
        auto const ranges = spawn::parts_with_at_most(parts, plan.grain_count());
        auto [looped, whole] =
            ::fixy::with_mut(std::move(taken), [&ctx, &ranges, budget, plan, elements](auto slots) noexcept {
                return spawn::for_each_grain_range<::foundation::core::GrainInputs::Run>(
                    ctx, ranges, budget, plan, elements, std::move(slots), spawn::cuts(),
                    [](auto range) noexcept { ::foundation::core::sum_grains_by_tree(std::move(range)); });
            });
        ::foundation::core::View<T const> const slots = ::fixy::mint_borrowed(whole);
        auto sum = std::move(looped).map(
            [slots](::foundation::core::Unit /*looped*/) noexcept { return ::foundation::core::sum_by_tree(slots); });
        return TreeSumParts<T, Whole, Brand>{std::move(sum), std::move(whole)};
    };
    return ::foundation::os::run_in_fp_mode<::foundation::core::kFpModeIeee>(form, std::move(partials));
}

}  // namespace CRUCIBLE_SIMD_TARGET

// The tree of the elements with the combine of the caller, by the grains of
// Split, with the value of foundation::core::reduce_by_tree.  Each thread of
// the ranges takes a copy of the combine.  A region of another count of slots
// gives OutputCountMismatch before a range starts.  A combine that can wait on more
// waiting ranges than the run has grains gives FewerGrainsThanRanges, also before a
// range starts (can_combine_wait_).  Elements that share a
// byte with the partials end the process before a range starts (the inputs of
// the shards).  Complexity: O(n) combines, in the spans of the loop, then
// O(slots) on the calling thread.
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename Combine>
    requires spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::TreeValue<T>
          && ::foundation::core::TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
          && std::is_nothrow_copy_constructible_v<Combine>
[[nodiscard]] TreeReduceParts<T, Whole, Brand>
reduce_by_tree_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::View<T const> elements,
                           ::fixy::OwnedRegion<T, Whole, Brand>&& partials, Combine combine) noexcept {
    ::foundation::linear::lend_kept(combine);
    // Each value of the form is an argument and no capture.  The region that the
    // form gives back borrows slots of T, and a capture can own a T, such as the
    // size of a view or a number of the combine (FpModeBody).
    auto const form = [](Ctx const& context, Parts const& given, ::foundation::core::View<T const> run,
                         ::fixy::OwnedRegion<T, Whole, Brand>&& taken, Combine const& combiner) noexcept {
        WorkBudget const budget = detail::budget_of_<T>(run.size(), taken.size());
        ::foundation::core::GrainPlan<parallel_tree_grain> const plan = detail::plan_of_(run.size());
        auto const ranges = detail::reduce_parts_<Combine, T>(given, plan.grain_count());
        auto [looped, whole] = ::fixy::with_mut(std::move(taken), [&context, &ranges, budget, plan, run,
                                                                   combiner](auto slots) noexcept {
            return spawn::for_each_grain_range<::foundation::core::GrainInputs::Run>(
                context, ranges, budget, plan, run, std::move(slots), spawn::cuts(), [combiner](auto range) noexcept {
                    ::foundation::core::reduce_grains_by_tree(std::move(range), combiner);
                });
        });
        ::foundation::core::View<T const> const slots = ::fixy::mint_borrowed(whole);
        auto value = std::move(looped).map([slots, combiner](::foundation::core::Unit /*looped*/) noexcept {
            return ::foundation::core::reduce_by_tree(slots, combiner);
        });
        return TreeReduceParts<T, Whole, Brand>{std::move(value), std::move(whole)};
    };
    // The form only reads the elements and the combine, so they go in as const, and the
    // form can keep no borrow in them.
    return ::foundation::os::run_in_fp_mode<::foundation::core::kFpModeIeee>(
        form, ctx, parts, std::as_const(elements), std::move(partials), std::as_const(combine));
}

// Each thread copies the combine, so a combine that its call can change would have one
// state for each thread.  The write twin refuses it, as in foundation/core/Reduce.h.
template <typename Ctx, typename Parts, typename T, typename Whole, typename Brand, typename Combine>
    requires ::foundation::core::WritingTreeCombine<Combine, T>
void reduce_by_tree_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::View<T const> elements,
                                ::fixy::OwnedRegion<T, Whole, Brand>&& partials,
                                Combine combine) = delete(CRUCIBLE_WRITING_COMBINE_REFUSAL);

inline namespace CRUCIBLE_SIMD_TARGET {

// The sum scan of input into out, by the three phases of the writes of a
// scan, with the bits and the errors of scan_inclusive_sums or
// scan_exclusive_sums of foundation/core/Scan.h.  input and out hold one
// count, else the result is LengthMismatch.  input is the run of out, or it
// shares no element with out, else the result is PartialOverlap (the input
// of a scan).  A region of another count of carries gives LengthMismatch.
// Each error comes before a range starts, with no write of out, and the
// region of the carries comes back in each case.  An input that shares a byte
// with the carries ends the process before a range starts.  Complexity: O(n)
// in the spans of the loop, two times, and O(slots) on the calling thread.
template <typename Ctx, typename Parts, typename In, typename T, typename OutBrand, std::size_t OutExtent,
          typename Whole, typename Brand>
    requires spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::TreeSumElement<T> && detail::TreeInput<In, T>
[[nodiscard]] TreeScanParts<T, Whole, Brand>
scan_sums_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::ScanKind kind, In const& input,
                      ::foundation::core::ViewMut<T, OutBrand, OutExtent> out,
                      ::fixy::OwnedRegion<T, Whole, Brand>&& carries) noexcept {
    ::foundation::core::View<T const> const in = detail::input_view_<T>(input);
    if (in.size() != out.size()) [[unlikely]] {
        return TreeScanParts<T, Whole, Brand>{::foundation::core::err(::foundation::core::ScanError::LengthMismatch),
                                              std::move(carries)};
    }
    if constexpr (!::foundation::core::DisjointInput<In, OutBrand>) {
        using ::foundation::core::detail::BaseLayerRead;
        if (::foundation::core::detail::is_partial_overlap_(
                first_of_(BaseLayerRead{}, in), first_of_(BaseLayerRead{}, out.view()), in.size())) [[unlikely]] {
            return TreeScanParts<T, Whole, Brand>{
                ::foundation::core::err(::foundation::core::ScanError::PartialOverlap), std::move(carries)};
        }
    } else {
        // The brands prove that the input shares no byte with out, so the
        // scan makes no test of the overlap.  A build with the test oracles
        // checks that proof (detail::require_apart_runs_ of
        // foundation/core/Region.h).
        ::foundation::core::detail::require_apart_runs_(out, input);
    }
    auto const form = [&ctx, &parts, kind, in](::foundation::core::ViewMut<T, OutBrand, OutExtent>&& target,
                                               ::fixy::OwnedRegion<T, Whole, Brand>&& taken) noexcept {
        ::foundation::core::GrainPlan<parallel_tree_grain> const plan = detail::plan_of_(in.size());
        WorkBudget const budget = detail::budget_of_<T>(in.size(), in.size());
        auto const ranges = spawn::parts_with_at_most(parts, plan.grain_count());
        // The tree sum of each grain into its slot.
        auto [summed_result, summed] =
            ::fixy::with_mut(std::move(taken), [&ctx, &ranges, budget, plan, in](auto slots) noexcept {
                return spawn::for_each_grain_range<::foundation::core::GrainInputs::Run>(
                    ctx, ranges, budget, plan, in, std::move(slots), spawn::cuts(),
                    [](auto range) noexcept { ::foundation::core::sum_grains_by_tree(std::move(range)); });
            });
        if (summed_result.is_err()) [[unlikely]] {
            return TreeScanParts<T, Whole, Brand>{std::move(summed_result).map_err(detail::scan_error_of_),
                                                  std::move(summed)};
        }
        // The exclusive scan of the slots in place, which gives no error.
        auto scanned = ::fixy::with_mut(std::move(summed), [](auto slots) noexcept {
            ::foundation::core::scan_exclusive_sums_in_place(std::move(slots));
        });
        // The scan of each grain with its carry: the loop reads the slots as the
        // carries and cuts out at the grains of the ranges.
        auto [scan_result, back] =
            ::fixy::with_mut(std::move(scanned), [&ctx, &ranges, budget, plan, in, kind,
                                                  written = std::move(target)](auto slots) mutable noexcept {
                return spawn::for_each_grain_range<::foundation::core::GrainInputs::RunAndCarries>(
                    ctx, ranges, budget, plan, in, std::move(slots), spawn::cuts(std::move(written)),
                    [kind](auto range) noexcept {
                        if (kind == ::foundation::core::ScanKind::Inclusive) {
                            ::foundation::core::scan_inclusive_sum_grains(std::move(range));
                        } else {
                            ::foundation::core::scan_exclusive_sum_grains(std::move(range));
                        }
                    });
            });
        return TreeScanParts<T, Whole, Brand>{std::move(scan_result).map_err(detail::scan_error_of_), std::move(back)};
    };
    return ::foundation::os::run_in_fp_mode<::foundation::core::kFpModeIeee>(form, std::move(out), std::move(carries));
}

}  // namespace CRUCIBLE_SIMD_TARGET

// ── The forms that allocate their slots ─────────────────────────────────

namespace detail {

// The tag of a region that a parallel form makes over storage of its own,
// for the length of one call.
struct ParallelTreeSlots {
    using permission_row = eff::Row<>;
    using scope_door = ::fixy::RegionScopeDoor;
};

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// The tree sum of the elements, with the slots in a HeapArray that the
// allocation capability of the caller gives.  The bits are the bits of
// foundation::core::sum_by_tree.  Complexity: as the form with a region, and one
// allocation of count_parallel_tree_partials(n) slots.
template <typename Ctx, typename Parts, typename T>
    requires spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::TreeSumElement<T>
[[nodiscard]] T sum_by_tree_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::Alloc alloc,
                                        ::foundation::core::View<T const> elements) noexcept {
    // The slots live in the frame of a region scope door, which gives the
    // storage back after the sum.
    auto [sum, storage] = ::fixy::with_region<detail::ParallelTreeSlots>(
        ::foundation::core::mint_heap_array(
            alloc,
            ::foundation::core::HeapCount<T>::expect_fits(count_parallel_tree_partials(elements.size()),
                                                          "the partials of the tree of a run fit a layout"),
            T{}),
        [&ctx, &parts, elements](auto slots) noexcept {
            auto summed = sum_by_tree_in_parallel(ctx, parts, elements, std::move(slots));
            return ::foundation::core::Record{std::move(summed.sum), std::move(summed.partials)};
        });
    static_cast<void>(storage);
    // The form allocates the slots itself, one for each grain of the run, so
    // the check of the loop reads data of the form one time for each call,
    // outside each loop, and the expect never ends the process.  A type that
    // carries the count is a plan that owns its run and allocates its slots,
    // and it buys one compare and one cold branch for each call.
    return std::move(sum).expect("the form makes one slot for each grain of the run");
}

}  // namespace CRUCIBLE_SIMD_TARGET

// The tree of the elements with the combine of the caller, with the slots in
// a HeapArray that the allocation capability gives.  An empty run gives no
// value.  The one error is FewerGrainsThanRanges, for a combine that can wait on
// more waiting ranges than the run has grains.  The slot type is T, so it needs a
// value to fill the slots: the first element of the run.
template <typename Ctx, typename Parts, typename T, typename Combine>
    requires spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::TreeValue<T>
          && ::foundation::core::TreeCombine<Combine, T> && std::is_nothrow_copy_assignable_v<T>
          && std::is_nothrow_copy_constructible_v<Combine>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Option<T>, ::foundation::core::GrainError>
reduce_by_tree_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::Alloc alloc,
                           ::foundation::core::View<T const> elements, Combine combine) noexcept {
    ::foundation::linear::lend_kept(combine);
    if (elements.size() == 0) return ::foundation::core::Option<T>{::foundation::core::none};
    T const& fill = *elements.get(0).expect("the run has a first element");
    auto [value, storage] = ::fixy::with_region<detail::ParallelTreeSlots>(
        ::foundation::core::mint_heap_array(
            alloc,
            ::foundation::core::HeapCount<T>::expect_fits(count_parallel_tree_partials(elements.size()),
                                                          "the partials of the tree of a run fit a layout"),
            fill),
        [&ctx, &parts, elements, combine](auto slots) noexcept {
            auto reduced = reduce_by_tree_in_parallel(ctx, parts, elements, std::move(slots), combine);
            return ::foundation::core::Record{std::move(reduced.value), std::move(reduced.partials)};
        });
    static_cast<void>(storage);
    // The form makes one slot for each grain of the run, so its slots give no error.
    return std::move(value);
}

template <typename Ctx, typename Parts, typename T, typename Combine>
    requires ::foundation::core::WritingTreeCombine<Combine, T>
void reduce_by_tree_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::Alloc alloc,
                                ::foundation::core::View<T const> elements,
                                Combine combine) = delete(CRUCIBLE_WRITING_COMBINE_REFUSAL);

inline namespace CRUCIBLE_SIMD_TARGET {

// The sum scan of input into out, with the carries in a HeapArray that the
// allocation capability gives.  The bits and the result are the bits and the
// result of scan_inclusive_sums or scan_exclusive_sums.
template <typename Ctx, typename Parts, typename In, typename T, typename OutBrand, std::size_t OutExtent>
    requires spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::TreeSumElement<T> && detail::TreeInput<In, T>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ScanError>
scan_sums_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::Alloc alloc, ::foundation::core::ScanKind kind,
                      In const& input, ::foundation::core::ViewMut<T, OutBrand, OutExtent> out) noexcept {
    auto [result, storage] = ::fixy::with_region<detail::ParallelTreeSlots>(
        ::foundation::core::mint_heap_array(
            alloc,
            ::foundation::core::HeapCount<T>::expect_fits(count_parallel_tree_partials(input.size()),
                                                          "the partials of the tree of a run fit a layout"),
            T{}),
        [&ctx, &parts, kind, &input, &out](auto carries) noexcept {
            auto scanned = scan_sums_in_parallel(ctx, parts, kind, input, std::move(out), std::move(carries));
            return ::foundation::core::Record{std::move(scanned.result), std::move(scanned.carries)};
        });
    static_cast<void>(storage);
    return std::move(result);
}

// The tree sum of each segment, by ranges of the segments: sums[s] is the
// tree sum of the elements [offsets[s], offsets[s + 1]), with the bits of
// sum_segments_by_tree.  mint_checked_segments checks the offsets for the
// count of the sums one time, and a failure gives its SegmentError, as the
// serial sum gives, with no write.  for_each_cut then cuts the checked
// segments at the segments of its ranges, and each range sums its part with
// no second check.  The elements and the offsets share no byte with the sums
// (the inputs of the ranges), else the process ends before any write.
// Complexity: O(S) on the calling thread, and O(n + S) in the spans of the
// loop.
template <typename Ctx, typename Parts, typename In, typename T, typename SumBrand, std::size_t SumExtent>
    requires spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::TreeSumElement<T> && detail::TreeInput<In, T>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::SegmentError>
sum_segments_by_tree_in_parallel(Ctx const& ctx, Parts parts, In const& input,
                                 ::foundation::core::View<std::size_t const> offsets,
                                 ::foundation::core::ViewMut<T, SumBrand, SumExtent> sums) noexcept {
    namespace core = ::foundation::core;
    core::View<T const> const elements = detail::input_view_<T>(input);
    std::size_t const count = sums.size();
    WorkBudget const budget = detail::budget_of_<T>(elements.size(), count);
    CRUCIBLE_TRY(segments, core::mint_checked_segments(elements, offsets, std::move(sums)));
    auto const ranges = spawn::parts_with_at_most(parts, count);
    auto const looped = ::foundation::os::run_in_fp_mode<core::kFpModeIeee>(
        [&ctx, &ranges, budget, count](auto&& checked) noexcept {
            return spawn::for_each_cut(ctx, ranges, budget, core::GrainPlan<1>{core::ElementCount{count}},
                                       spawn::cuts(std::move(checked)), spawn::windows(),
                                       [](auto part) noexcept { core::sum_segments_by_tree(std::move(part)); });
        },
        std::move(segments));
    // The plan holds the count of the segments, so the one error of the loop
    // is PartialOverlap: elements or offsets that share a byte with the sums.
    // Each such route is a deliberate cut, such as sums cut from the run of
    // the elements, so the form ends the process, and the serial sum gives no
    // error for it.
    if (looped.is_err()) [[unlikely]] {
        detail::refuse_shared_segments_();
    }
    return core::Unit{};
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace fixy::concurrent
