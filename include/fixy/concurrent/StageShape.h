#pragma once

// Recognizes the pipeline-stage signature: a void function taking one
// or more consumer handles, then one or more producer handles, each by
// non-const rvalue reference.  The order is the data-flow order, so a
// producer parameter ahead of a consumer parameter is not a stage.
//
// Context of a stage
//   After the handles, a stage can name its context.  The context is the
//   context of the thread of the stage, stage_context_t<Ctx, Tag>: the
//   rostered source of the context Ctx of the stage, the brand
//   stage_thread<Tag> of a tag that the author of the body gives, and a row
//   that the row of Ctx holds.  The run mints it on the thread of the stage
//   from the context of the run, so no context crosses from the caller, and
//   the effects of the body are in the row that admitted the stage.  The
//   brand is a stage brand, so a body cannot claim the brand of another
//   thread, such as the thread that drives a test.  A pipeline refuses two
//   stages that name one tag, so two stages of one pipeline have two brands.
//   Two pipelines can name one tag: the brand proves a thread of a stage of
//   that tag, not one thread.
//
//   Until each context names a thread, a body can also name the context of
//   the stage itself, when that context names no thread (its brand is
//   unnamed_thread).  Its thread then gets the context of the run.
//
//   A body that takes a handle of the context form
//   (fixy/concurrent/HandleTraits.h), such as a parked handle, names the
//   context, because each door of such a handle takes it.
//
// The shape this header recognizes is the shape of a stage, so the
// header sits beside the stage.

#include <fixy/concurrent/HandleTraits.h>
#include <foundation/effects/Ctx.h>
#include <foundation/reflect/Signature.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

namespace detail {

namespace refl = ::foundation::reflect;

template <auto FnPtr, std::size_t I>
inline constexpr bool stage_param_rvalue_nonconst_v =
    std::is_rvalue_reference_v<refl::param_type_t<FnPtr, I>>
    && !std::is_const_v<std::remove_reference_t<refl::param_type_t<FnPtr, I>>>;

template <auto FnPtr, std::size_t I>
inline constexpr bool stage_input_param_v =
    stage_param_rvalue_nonconst_v<FnPtr, I> && is_stage_input_handle_v<refl::param_type_t<FnPtr, I>>;

template <auto FnPtr, std::size_t I>
inline constexpr bool stage_output_param_v =
    stage_param_rvalue_nonconst_v<FnPtr, I> && is_stage_output_handle_v<refl::param_type_t<FnPtr, I>>;

// True when the parameter is a handle whose doors take the context of the
// body.
template <auto FnPtr, std::size_t I>
inline constexpr bool stage_ctx_handle_param_v =
    is_ctx_consumer_handle_v<refl::param_type_t<FnPtr, I>> || is_ctx_producer_handle_v<refl::param_type_t<FnPtr, I>>;

// The context of a stage, Ctx const& (the context of a stage).
template <auto FnPtr, std::size_t I>
inline constexpr bool stage_ctx_param_v =
    std::is_lvalue_reference_v<refl::param_type_t<FnPtr, I>>
    && std::is_const_v<std::remove_reference_t<refl::param_type_t<FnPtr, I>>>
    && ::foundation::effects::IsExecCtx<std::remove_cvref_t<refl::param_type_t<FnPtr, I>>>;

struct stage_arity_counts {
    std::size_t input_count = 0;
    std::size_t output_count = 0;
    std::size_t ctx_handle_count = 0;
    std::size_t ctx_count = 0;
    bool ordered = true;
};

// The kinds of the parameters come in the order inputs, outputs, context.
template <auto FnPtr, std::size_t I>
consteval void consume_stage_param(stage_arity_counts& counts, bool& seen_output) noexcept {
    if constexpr (stage_input_param_v<FnPtr, I>) {
        if (seen_output || counts.ctx_count != 0) counts.ordered = false;
        if (stage_ctx_handle_param_v<FnPtr, I>) ++counts.ctx_handle_count;
        ++counts.input_count;
    } else if constexpr (stage_output_param_v<FnPtr, I>) {
        if (counts.ctx_count != 0) counts.ordered = false;
        if (stage_ctx_handle_param_v<FnPtr, I>) ++counts.ctx_handle_count;
        seen_output = true;
        ++counts.output_count;
    } else if constexpr (stage_ctx_param_v<FnPtr, I>) {
        if (counts.ctx_count != 0) counts.ordered = false;
        ++counts.ctx_count;
    } else {
        counts.ordered = false;
    }
}

template <auto FnPtr, std::size_t... Is>
consteval stage_arity_counts compute_stage_arity(std::index_sequence<Is...>) noexcept {
    stage_arity_counts counts{};
    bool seen_output = false;
    // The call has a qualifier, so no lookup by its arguments adds an overload
    // of another file, and a gate that reads the arity of a stage stays closed.
    (detail::consume_stage_param<FnPtr, Is>(counts, seen_output), ...);
    return counts;
}

}  // namespace detail

template <auto FnPtr>
struct StageArity {
private:
    static constexpr detail::stage_arity_counts counts =
        detail::compute_stage_arity<FnPtr>(std::make_index_sequence<::foundation::reflect::arity_v<FnPtr>>{});

public:
    static constexpr std::size_t input_count = counts.input_count;
    static constexpr std::size_t output_count = counts.output_count;
    // The count of the handles whose doors take the context of the body.
    static constexpr std::size_t ctx_handle_count = counts.ctx_handle_count;
    // One when the body names its context, and zero otherwise.
    static constexpr std::size_t ctx_count = counts.ctx_count;
    static constexpr std::size_t handle_count = counts.input_count + counts.output_count;
    static constexpr bool ordered = counts.ordered;
};

// A body that takes a handle of the context form names its context, because
// it can call no door of the handle without it.
template <auto FnPtr>
concept StageNamesCtxOfItsHandles = StageArity<FnPtr>::ctx_handle_count == 0 || StageArity<FnPtr>::ctx_count == 1;

template <auto FnPtr>
concept VariadicPipelineStage =
    ::foundation::reflect::arity_v<FnPtr> >= 2 && std::is_void_v<::foundation::reflect::return_type_t<FnPtr>>
    && StageNamesCtxOfItsHandles<FnPtr> && StageArity<FnPtr>::ordered && StageArity<FnPtr>::input_count > 0
    && StageArity<FnPtr>::output_count > 0
    && StageArity<FnPtr>::handle_count + StageArity<FnPtr>::ctx_count == ::foundation::reflect::arity_v<FnPtr>;

namespace detail {

// The type of the context that the body of a stage names.
template <auto FnPtr>
struct stage_ctx_of;

template <auto FnPtr>
    requires(StageArity<FnPtr>::ctx_count == 1)
struct stage_ctx_of<FnPtr> {
    using type = std::remove_cvref_t<refl::param_type_t<FnPtr, StageArity<FnPtr>::handle_count>>;
};

}  // namespace detail

// The brand of the thread of a stage whose body names the tag Tag (the
// context of a stage).  A brand is a type with no value.
template <class Tag>
struct stage_thread final {};

// The context of the thread of a stage of the tag Tag, from the context Ctx
// of the stage: the rostered source of Ctx, the brand stage_thread<Tag>, and
// the row of Ctx.  A body can name a narrower row.
template <class Ctx, class Tag>
using stage_context_t = ::foundation::effects::child_context_t<Ctx, stage_thread<Tag>>;

namespace detail {

// True when the type is a specialization of stage_thread.  The function is no
// template, so no unit can specialize its answer.
[[nodiscard]] consteval bool is_stage_brand(std::meta::info type) {
    std::meta::info const bare = std::meta::dealias(type);
    return std::meta::has_template_arguments(bare) && std::meta::template_of(bare) == ^^stage_thread;
}

// True when BodyCtx is a context of the thread of a stage of the context Ctx:
// a stage brand, the rostered source of Ctx, and a row that the row of Ctx
// holds.  Ctx gives the contexts of its child threads, so the source of the
// body context compares with the source of a child context of Ctx.
template <class BodyCtx, class Ctx>
[[nodiscard]] consteval bool is_stage_context_of() {
    namespace eff = ::foundation::effects;
    if constexpr (!eff::IsExecCtx<BodyCtx> || !eff::CtxGivesThreadContexts<Ctx>) {
        return false;
    } else if constexpr (!eff::IsThreadSource<eff::cap_type_of_t<BodyCtx>>) {
        return false;
    } else {
        using Brand = eff::brand_of_t<BodyCtx>;
        return is_stage_brand(^^Brand)
            && std::is_same_v<eff::cap_type_of_t<BodyCtx>, eff::cap_type_of_t<eff::child_context_t<Ctx, Brand>>>
            && eff::is_subrow(^^eff::row_type_of_t<BodyCtx>, ^^eff::row_type_of_t<Ctx>);
    }
}

}  // namespace detail

// A body that names a context of the thread of its stage (the context of a
// stage): the run mints that context on the thread of the stage.
template <auto FnPtr, class Ctx>
concept StageBodyTakesStageCtx =
    StageArity<FnPtr>::ctx_count == 1 && detail::is_stage_context_of<typename detail::stage_ctx_of<FnPtr>::type, Ctx>();

// A body that names the context of its stage itself, a context that names no
// thread.  Each context names a thread at the end of the move to the brands,
// and this form goes then.
template <auto FnPtr, class Ctx>
concept StageBodyTakesUnbrandedCtx =
    StageArity<FnPtr>::ctx_count == 1 && std::is_same_v<typename detail::stage_ctx_of<FnPtr>::type, Ctx>
    && ::foundation::effects::CtxOfThread<Ctx, ::foundation::effects::unnamed_thread>;

// A body that names its context names a context of the thread of its stage,
// so the stage gives the body the context of its own thread and no other.
template <auto FnPtr, class Ctx>
concept StageBodyTakesCtx =
    StageArity<FnPtr>::ctx_count == 0 || StageBodyTakesStageCtx<FnPtr, Ctx> || StageBodyTakesUnbrandedCtx<FnPtr, Ctx>;

// The brand of the thread of a stage whose body names a context of the thread
// of its stage, and void for each other body.
template <auto FnPtr>
[[nodiscard]] consteval std::meta::info stage_brand_of() {
    if constexpr (StageArity<FnPtr>::ctx_count == 1) {
        using BodyCtx = typename detail::stage_ctx_of<FnPtr>::type;
        if constexpr (::foundation::effects::IsExecCtx<BodyCtx>) {
            using Brand = ::foundation::effects::brand_of_t<BodyCtx>;
            if (detail::is_stage_brand(^^Brand)) return std::meta::dealias(^^Brand);
        }
    }
    return ^^void;
}

template <auto FnPtr>
concept PipelineStage =
    VariadicPipelineStage<FnPtr> && StageArity<FnPtr>::input_count == 1 && StageArity<FnPtr>::output_count == 1;

template <auto FnPtr, std::size_t I>
    requires VariadicPipelineStage<FnPtr> && (I < StageArity<FnPtr>::input_count)
using pipeline_stage_input_value_at_t = stage_input_handle_value_t<::foundation::reflect::param_type_t<FnPtr, I>>;

template <auto FnPtr, std::size_t I>
    requires VariadicPipelineStage<FnPtr> && (I < StageArity<FnPtr>::output_count)
using pipeline_stage_output_value_at_t =
    stage_output_handle_value_t<::foundation::reflect::param_type_t<FnPtr, StageArity<FnPtr>::input_count + I>>;

template <auto FnPtr>
    requires PipelineStage<FnPtr>
using pipeline_stage_input_value_t = pipeline_stage_input_value_at_t<FnPtr, 0>;

template <auto FnPtr>
    requires PipelineStage<FnPtr>
using pipeline_stage_output_value_t = pipeline_stage_output_value_at_t<FnPtr, 0>;

template <auto FnPtr>
    requires PipelineStage<FnPtr>
inline constexpr bool pipeline_stage_is_value_preserving_v =
    std::is_same_v<pipeline_stage_input_value_t<FnPtr>, pipeline_stage_output_value_t<FnPtr>>;

}  // namespace fixy::concurrent
