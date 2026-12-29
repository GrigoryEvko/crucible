#pragma once

// The parallel form of the pointwise walk of foundation/core/Pointwise.h.  The
// result has the bits of write_pointwise in the mode of the base
// (foundation/core/FpMode.h), for each count of ranges, each count of threads,
// each schedule and each mode of the calling thread.
//
//   write_pointwise_in_parallel(ctx, parts, out, op, inputs...)
//                       writes op(input...) into the element of out at each
//                       index, as write_pointwise does, or gives ShapeMismatch
//                       and writes nothing.  out is a StridedViewMut of a
//                       static rank, which the form borrows for the call.
//                       parts are the parts of the loop of fixy/concurrent/
//                       Spawn.h: independent_parts(host), or
//                       waiting_parts(ranges) for a stated count of threads
//
// Split
//   The positions of the first axis of out are the units of for_each_cut of
//   fixy/concurrent/Spawn.h, which cuts them into ranges (shard_start of
//   foundation/core/Arithmetic.h).  The members of the loop take spans of
//   whole positions, and the span of a member writes its positions of out and
//   reads the same positions of each input.  The form reborrows out and gives
//   the lent view to the loop in cuts(), and the view of const elements of
//   each input in windows().  The loop lends the rows of a span on the first
//   axis, and the words of its ranges give each position to one span, so the
//   rows of two spans share no element, and the rows and the windows of one
//   span hold the same positions.  Each span runs the walk of write_pointwise
//   over its rows and its windows.  The walk computes each element alone from
//   the input elements at its index (the lanes of Pointwise.h), so the cut
//   changes no bit.
//
// Mode
//   The form runs in one frame of the mode of the base (run_in_fp_mode of
//   foundation/os/FpControl.h), also when it does not split.  Each range
//   carries that mode to its member (the mode of a job of
//   fixy/concurrent/WorkerPool.h), and so does the thread of a waiting part,
//   which starts in the mode of its starter.  So the op runs in the mode of the
//   base and not in the mode of the caller, and the caller gets its mode back.
//
// Alias proof
//   The form takes the plan of write_pointwise over the whole views one time,
//   on the calling thread.  An input that can name an element of out at a
//   different index makes the walk keep the stated order of walk(), in which
//   each visit reads the writes of the visits before it.  Such a walk does
//   not split, and the form calls write_pointwise on the calling thread.  An
//   input in place reads in each span only the elements that the span
//   writes, and an input apart reads no element that a span writes.  A rank
//   of zero, a view with no element and a first axis of one position do not
//   split either.  The loop compares each window with out one time, and it
//   admits an input apart and an input in place, so the plan of the form and
//   the check of the loop agree.
//
// Workers
//   The parts pass to for_each_cut.  Independent ranges run on the workers of
//   the host of the parts, as many as the parallelism rule gives for the
//   bytes of the walk.  When the parts give one range (count_loop_ranges of
//   Spawn.h), such as for a walk in the private cache of one core, the form
//   calls write_pointwise: one plan, and no cut of the tiles.  Waiting parts
//   give each range its own thread, and a test uses them to run a stated
//   count of threads.
//
// Target
//   The form calls the lane path of the walk, so it is in the inline namespace
//   CRUCIBLE_SIMD_TARGET (the target namespace of foundation/Platform.h).

#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Spawn.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/Pointwise.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Reduce.h>
#include <foundation/core/Strided.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/FpControl.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

namespace detail {

// The view of const elements of the plain view of an input, which each span
// only reads.
template <class T, std::size_t Rank>
[[nodiscard]] constexpr ::foundation::core::StridedView<T const, Rank>
read_only_(::foundation::core::StridedView<T, Rank> const& view) noexcept {
    return ::foundation::core::StridedView<T const, Rank>{view};
}

// The bytes that a walk over the elements of out reads and writes, for the
// parallelism rule.  A broadcast input reads fewer bytes, so the sum is an
// upper bound.
template <class... Inputs, class T, std::size_t Rank>
[[nodiscard]] constexpr WorkBudget pointwise_budget_(::foundation::core::StridedView<T, Rank> const& out) noexcept {
    std::size_t const count = out.count();
    std::size_t read = 0;
    ((read = ::foundation::core::saturating_add(
          read, ::foundation::core::saturating_mul(count, sizeof(::foundation::core::pointwise_element_t<Inputs>)))),
     ...);
    return WorkBudget{
        .read_bytes = read, .write_bytes = ::foundation::core::saturating_mul(count, sizeof(T)), .item_count = count};
}

inline namespace CRUCIBLE_SIMD_TARGET {

// The walk of the form, in the mode of the calling thread: the split, or
// write_pointwise for a walk that does not split.
template <typename Ctx, typename Parts, class T, std::size_t Rank, class Brand, class Op, class... Inputs>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ShapeMismatch>
write_pointwise_in_ranges_(Ctx const& ctx, Parts parts, ::foundation::core::StridedViewMut<T, Rank, Brand>& out,
                           Op const& op, Inputs const&... inputs) noexcept {
    namespace core = ::foundation::core;
    if constexpr (Rank == 0) {
        static_cast<void>(ctx);
        static_cast<void>(parts);
        return core::write_pointwise(out, op, inputs...);
    } else {
        using Sequence = std::index_sequence_for<Inputs...>;
        core::Index<Rank> const first_axis{core::index<0>()};
        core::StridedView<T, Rank> const whole = core::detail::plain_view_of_(out);
        core::detail::StridedLanes<Rank> const& shape = core::detail::strided_lanes_of_(whole);
        bool const is_same_shape =
            (core::detail::same_sizes_(shape, core::detail::strided_lanes_of_(core::detail::plain_view_of_(inputs)))
             && ...);
        std::size_t const positions = whole.size(first_axis);
        WorkBudget const budget = detail::pointwise_budget_<Inputs...>(whole);
        // A walk of one range of the loop takes write_pointwise on the calling
        // thread: one plan, and the tiles of one cut.  The walk of a range waits for
        // no other range, so waiting parts take at most one range for each position.
        auto const ranges = spawn::parts_with_at_most(parts, positions);
        bool const is_one_thread = spawn::count_loop_ranges(ranges, budget, positions) < 2;
        if (!is_same_shape || whole.count() == 0 || positions < 2 || is_one_thread) {
            return core::write_pointwise(out, op, inputs...);
        }
        if (core::detail::plan_pointwise_(Sequence{}, core::detail::apart_inputs_<Brand, Inputs...>, whole,
                                          core::detail::plain_view_of_(inputs)...)
                .is_shared) {
            return core::write_pointwise(out, op, inputs...);
        }

        // The body of a span: the walk of write_pointwise over its rows of out
        // and its windows of the inputs.  The loop cuts the rows and each
        // window at the same positions of the first axis, and the check above
        // gives the whole views the same sizes, so the walk compares no size.
        using Unique = core::StridedViewMut<T, Rank, Brand>;
        auto const span_body = [ruled = core::detail::ruled_op_<T>(op)](Unique rows, auto const&... windows) noexcept {
            core::detail::walk_pointwise_(ruled, Sequence{}, core::detail::apart_inputs_<Brand, Inputs...>,
                                          core::detail::writable_view_of_(rows), windows...);
        };
        // The form reborrows out, and the loop cuts the lent view into the
        // rows of the spans.  The body of the reborrow holds a copy of the
        // body of the spans, and its result holds no borrow.
        auto [looped, back] = core::reborrow(
            std::move(out),
            [&ctx, &ranges, budget, positions, span_body,
             ... reads = detail::read_only_(core::detail::plain_view_of_(inputs))](Unique lent_out) noexcept {
                return spawn::for_each_cut(ctx, ranges, budget, core::GrainPlan<1>{core::ElementCount{positions}},
                                           spawn::cuts(std::move(lent_out)), spawn::windows(reads...), span_body);
            });
        out = std::move(back);
        // The plan gives the loop the count of the first axis of out, each
        // input has the sizes of out, and the plan admits only an input apart
        // or in place.  So the loop gives no GrainError, and the map keeps
        // the type of the result of write_pointwise.
        return std::move(looped).map_err([](core::GrainError /*error*/) noexcept { return core::ShapeMismatch{}; });
    }
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// Writes op(input...) into the element of out at each index, by the split,
// with the bits of write_pointwise in the mode of the base (the mode).  It
// gives ShapeMismatch, and writes nothing, when the sizes of an input differ
// from the sizes of out.  Complexity: O(count) calls of the op in the spans of
// the loop, O(rank^2 * views) for the plan on the calling thread and in each
// span, and O(rank) for the cut of the views of each span.
template <typename Ctx, typename Parts, class T, std::size_t Rank, class Brand, class Op, class... Inputs>
    requires(Rank != ::foundation::core::dynamic_rank)
         && spawn::CtxRunsRanges<Parts, Ctx> && ::foundation::core::CanWritePointwise<Op, T, Rank, Inputs...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ShapeMismatch>
write_pointwise_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::StridedViewMut<T, Rank, Brand>& out, Op op,
                            Inputs const&... inputs) noexcept {
    ::foundation::linear::lend_kept(op);
    return ::foundation::os::run_in_fp_mode<::foundation::core::kFpModeIeee>(
        [&ctx, &parts, &op](::foundation::core::StridedViewMut<T, Rank, Brand>& target,
                            Inputs const&... reads) noexcept {
            return detail::write_pointwise_in_ranges_(ctx, parts, target, op, reads...);
        },
        out, inputs...);
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace fixy::concurrent
