#pragma once

// The parallel form of the pointwise walk of foundation/core/Pointwise.h.  The
// result has the bits of write_pointwise for each count of shards, each count
// of threads and each schedule.
//
//   write_pointwise_in_parallel<Shards>(ctx, parts, out, op, inputs...)
//                       writes op(input...) into the element of out at each
//                       index, as write_pointwise does, or gives ShapeMismatch
//                       and writes nothing.  out is a StridedViewMut of a
//                       static rank, which the form borrows for the call.
//                       parts are the parts of the loop of fixy/concurrent/
//                       Spawn.h: independent_parts(host) or waiting_parts()
//
// Split
//   Shard s writes the positions [start(s), start(s + 1)) of the first axis
//   of out, by the cut of for_each_cut of fixy/concurrent/Spawn.h
//   (fixy::detail::shard_start), and it reads the same positions of each
//   input.  The form reborrows out and gives the lent view to the loop in
//   cuts(), and the view of const elements of each input in windows().  The
//   loop cuts each one on the first axis with split_by of
//   foundation/core/Strided.h, so the rows of two shards share no element by
//   their types, and the rows and the windows of one shard hold the same
//   positions.  Each shard runs the walk of write_pointwise over its rows and
//   its windows.  The walk computes each element alone from the input
//   elements at its index (the lanes of Pointwise.h), so the cut changes no
//   bit.  A first axis of fewer positions than Shards leaves some shards with
//   no position, and such a shard gets no call.
//
// Alias proof
//   The form takes the plan of write_pointwise over the whole views one time,
//   on the calling thread.  An input that can name an element of out at a
//   different index makes the walk keep the stated order of walk(), in which
//   each visit reads the writes of the visits before it.  Such a walk does
//   not split, and the form calls write_pointwise on the calling thread.  An
//   input in place reads in each shard only the elements that the shard
//   writes, and an input apart reads no element that a shard writes.  A rank
//   of zero, a view with no element and a first axis of one position do not
//   split either.  The loop compares each window with out one time, and it
//   admits an input apart and an input in place, so the plan of the form and
//   the check of the loop agree.
//
// Workers
//   The parts and the count of shards pass to for_each_cut.  Independent
//   shards run on the workers of the host of the parts, as many as the
//   parallelism rule gives for the bytes of the walk.  When the rule gives one
//   worker, such as for a walk in the private cache of one core, the form
//   calls write_pointwise: one plan, and no cut of the tiles.  Waiting parts
//   give each shard its own thread, and a test uses them to run a stated
//   count of threads.  Shards is at most the cap of the factor of the
//   parallelism rule.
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

#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

namespace detail {

// A count of the shards of the parallel walk: at least one, and at most the
// cap of the factor of the parallelism rule, which for_each_cut takes.
template <std::size_t Shards>
concept PointwiseShards = (Shards > 0) && (Shards <= parallelism_rule_detail::kMaxFactor);

// The view of const elements of the plain view of an input, which each shard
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

}  // namespace detail

inline namespace CRUCIBLE_SIMD_TARGET {

// Writes op(input...) into the element of out at each index, by the split,
// with the bits of write_pointwise.  It gives ShapeMismatch, and writes
// nothing, when the sizes of an input differ from the sizes of out.
// Complexity: O(count) calls of the op in Shards shards, O(rank^2 * views)
// for the plan on the calling thread and in each shard, and O(Shards * rank)
// for the cut of the views.
template <std::size_t Shards, typename Ctx, typename Parts, class T, std::size_t Rank, class Brand, class Op,
          class... Inputs>
    requires detail::PointwiseShards<Shards> && (Rank != ::foundation::core::dynamic_rank)
          && spawn::CtxRunsParts<Parts, Ctx> && ::foundation::core::CanWritePointwise<Op, T, Rank, Inputs...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ShapeMismatch>
write_pointwise_in_parallel(Ctx const& ctx, Parts parts, ::foundation::core::StridedViewMut<T, Rank, Brand>& out, Op op,
                            Inputs const&... inputs) noexcept {
    namespace core = ::foundation::core;
    ::foundation::linear::lend_kept(op);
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
        // A walk that a sequential decision keeps on the calling thread
        // takes write_pointwise: one plan, and the tiles of one cut.
        bool const is_one_thread =
            spawn::choose_parallel_for_threads(Parts::coupling, ParallelismRule::host_facts(), budget, Shards) < 2;
        if (!is_same_shape || whole.count() == 0 || positions < 2 || is_one_thread) {
            return core::write_pointwise(out, op, inputs...);
        }
        if (core::detail::plan_pointwise_(Sequence{}, core::detail::apart_inputs_<Brand, Inputs...>, whole,
                                          core::detail::plain_view_of_(inputs)...)
                .is_shared) {
            return core::write_pointwise(out, op, inputs...);
        }

        // The body of a shard: the walk of write_pointwise over its rows of
        // out and its windows of the inputs.  The loop cuts the rows and each
        // window at the same positions of the first axis, and the check above
        // gives the whole views the same sizes, so the walk compares no size.
        using Unique = core::StridedViewMut<T, Rank, Brand>;
        auto const shard_body = [ruled = core::detail::ruled_op_<T>(op)](Unique rows, auto const&... windows) noexcept {
            core::detail::walk_pointwise_(ruled, Sequence{}, core::detail::apart_inputs_<Brand, Inputs...>,
                                          core::detail::writable_view_of_(rows), windows...);
        };
        // The form reborrows out, and the loop cuts the lent view into the
        // rows of the shards.  The body of the reborrow holds a copy of the
        // body of the shards, and its result holds no borrow.
        auto [looped,
              back] = core::reborrow(std::move(out), [&ctx, &parts, budget, positions, shard_body,
                                                      ... reads = detail::read_only_(core::detail::plain_view_of_(
                                                          inputs))](Unique lent_out) noexcept {
            return spawn::for_each_cut<Shards>(ctx, parts, budget, core::GrainPlan<1>{core::ElementCount{positions}},
                                               spawn::cuts(std::move(lent_out)), spawn::windows(reads...), shard_body);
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

}  // namespace fixy::concurrent
