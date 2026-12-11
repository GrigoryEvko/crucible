#pragma once

// The parallel form of the pointwise walk of foundation/core/Pointwise.h.  The
// result has the bits of write_pointwise for each count of shards, each count
// of threads and each schedule.
//
//   write_pointwise_in_parallel<Coupling, Shards>(ctx, out, op, inputs...)
//                       writes op(input...) into the element of out at each
//                       index, as write_pointwise does, or gives ShapeMismatch
//                       and writes nothing.  out is a StridedViewMut of a
//                       static rank, which the form borrows for the call
//   write_pointwise_in_parallel_with_thread_options<Coupling, Shards>(
//       ctx, test, options, out, op, inputs...)
//                       the same walk with the options of the threads of the
//                       shards, for a test or a bench, such as the placement
//                       OneCpuEach that gives each shard its own core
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
// Threads
//   The coupling and the count of shards pass to for_each_cut.  Independent
//   shards run on the threads that the parallelism rule gives for the bytes
//   of the walk.  When the rule gives one thread, such as for a walk in the
//   private cache of one core, the form calls write_pointwise: one plan, and
//   no cut of the tiles.  WaitOnEachOther gives each shard its own thread, and
//   a test uses it to run a stated count of threads.  The form starts the
//   threads of each call, so a walk of few elements costs more than the walk
//   of one thread.  Shards is at most the cap of the factor of the parallelism
//   rule.
//
// Target
//   The form calls the lane path of the walk, so it is in the inline namespace
//   CRUCIBLE_SIMD_TARGET (the target namespace of foundation/Platform.h).

#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/Spawn.h>
#include <fixy/os/ThreadTasks.h>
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

// A context of the parallel walk: an execution context that owns Bg, which
// the threads of for_each_cut need.
template <typename Ctx>
concept CtxFitsParallelPointwise = ::foundation::effects::IsCtx<Ctx>
                                && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Bg>;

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

inline namespace CRUCIBLE_SIMD_TARGET {

// The body of the two forms below.  loop runs the shards: it takes the
// budget, the plan of the positions of the first axis, the cut output, the
// windows and the body of a shard, and it calls for_each_cut, or the door of
// a test with the options of the threads.  It is a part of the two forms and
// no door, so it stands in the namespace detail, and no caller outside the
// base names it.
template <spawn::BodyCoupling Coupling, std::size_t Shards, class Loop, class T, std::size_t Rank, class Brand,
          class Op, class... Inputs>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ShapeMismatch>
write_pointwise_in_parallel_body_(Loop const& loop, ::foundation::core::StridedViewMut<T, Rank, Brand>& out, Op op,
                                  Inputs const&... inputs) noexcept {
    namespace core = ::foundation::core;
    if constexpr (Rank == 0) {
        static_cast<void>(loop);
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
            spawn::choose_parallel_for_threads(Coupling, ParallelismRule::host_facts(), budget, Shards) < 2;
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
        auto [looped, back] = core::reborrow(
            std::move(out),
            [&loop, budget, positions, shard_body,
             ... reads = detail::read_only_(core::detail::plain_view_of_(inputs))](Unique lent_out) noexcept {
                return ::foundation::linear::call_lent(loop, budget, core::GrainPlan<1>{core::ElementCount{positions}},
                                                       spawn::cuts(std::move(lent_out)), spawn::windows(reads...),
                                                       shard_body);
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
// with the bits of write_pointwise.  It gives ShapeMismatch, and writes
// nothing, when the sizes of an input differ from the sizes of out.
// Complexity: O(count) calls of the op in Shards shards, O(rank^2 * views)
// for the plan on the calling thread and in each shard, and O(Shards * rank)
// for the cut of the views.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, class T, std::size_t Rank, class Brand,
          class Op, class... Inputs>
    requires detail::PointwiseShards<Shards> && (Rank != ::foundation::core::dynamic_rank)
          && detail::CtxFitsParallelPointwise<Ctx> && ::foundation::core::CanWritePointwise<Op, T, Rank, Inputs...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ShapeMismatch>
write_pointwise_in_parallel(Ctx const& ctx, ::foundation::core::StridedViewMut<T, Rank, Brand>& out, Op op,
                            Inputs const&... inputs) noexcept {
    ::foundation::linear::lend_kept(op);
    auto const loop = [&ctx](WorkBudget budget, ::foundation::core::GrainPlan<1> plan, auto outputs, auto windows,
                             auto body) noexcept {
        return spawn::for_each_cut<Coupling, Shards>(ctx, budget, plan, std::move(outputs), windows, std::move(body));
    };
    return detail::write_pointwise_in_parallel_body_<Coupling, Shards>(loop, out, op, inputs...);
}

// write_pointwise_in_parallel with the options of the threads of the shards,
// for a test or a bench.  The placement OneCpuEach of fixy/os/ThreadTasks.h
// gives each shard its own CPU of the mask of the options, so the shards of a
// bench on isolated cores run on one core each.  The test context is the
// authority of the options, as for for_each_cut_with_thread_options of
// fixy/concurrent/Spawn.h, so code that ships cannot give them.  The bits of
// out are the bits of write_pointwise for each option.
template <spawn::BodyCoupling Coupling, std::size_t Shards, typename Ctx, typename TestCtx, class T, std::size_t Rank,
          class Brand, class Op, class... Inputs>
    requires detail::PointwiseShards<Shards> && (Rank != ::foundation::core::dynamic_rank)
          && detail::CtxFitsParallelPointwise<Ctx>
          && ::foundation::effects::CtxOwnsCapability<TestCtx, ::foundation::effects::Effect::Test>
          && ::foundation::core::CanWritePointwise<Op, T, Rank, Inputs...>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::core::ShapeMismatch>
write_pointwise_in_parallel_with_thread_options(Ctx const& ctx, TestCtx const& test,
                                                ::fixy::thread::ThreadOptions const& options,
                                                ::foundation::core::StridedViewMut<T, Rank, Brand>& out, Op op,
                                                Inputs const&... inputs) noexcept {
    ::foundation::linear::lend_kept(op);
    auto const loop = [&ctx, &test, &options](WorkBudget budget, ::foundation::core::GrainPlan<1> plan, auto outputs,
                                              auto windows, auto body) noexcept {
        return spawn::for_each_cut_with_thread_options<Coupling, Shards>(ctx, test, budget, plan, std::move(outputs),
                                                                         windows, std::move(body), options);
    };
    return detail::write_pointwise_in_parallel_body_<Coupling, Shards>(loop, out, op, inputs...);
}

}  // namespace CRUCIBLE_SIMD_TARGET

}  // namespace fixy::concurrent
