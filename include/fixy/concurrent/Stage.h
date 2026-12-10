#pragma once

// A stage is one node of a chain of N bodies joined by N-1 channels.  Its
// consumer end drains the channel behind it and its producer end fills the
// channel ahead of it, which is why every body has that same pair of
// parameters.
//
// Whether each channel suits the context it runs in is settled where the
// handles were bound to their contexts, and is deliberately not rechecked
// here.  Whether one stage feeds the next is a property of the chain, and
// fixy/concurrent/Pipeline.h checks it: the producer handle of one stage and
// the consumer handle of the next name the same channel, and at the mint
// they bind the same channel instance.
//
// Each stage has a private constructor.  The one friend of a Stage is
// mint_stage, the one friend of an MpmcStage is mint_mpmc_stage, and the one
// friend of a SwmrStage is mint_swmr_stage.  Each mint takes handles.  A
// mint that takes endpoints takes the handle out of each endpoint and calls
// the mint of this header.
//
// The body names the handles of a stage, so the type of a stage holds only
// the body and the context.  A body can also name the context of the thread
// of its stage, which the run mints on that thread (the context of a stage
// in fixy/concurrent/StageShape.h).  So a stage holds no context, and a wait
// or a notify of the body, such as a door of a parked channel, has only the
// effects of the context of its stage.  Each gate also refuses a handle that reaches a context, a capability
// or a bare tag of its own (StageHandlesReachNoEffect), because a body would
// take an effect from it that the context of the stage does not own.
//
// A stage can run on a thread of its own, so each gate also asks that each
// handle of the body move to another thread (StageCrossesThreads,
// foundation/Transfer.h).

#include <fixy/Ctx.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/PayloadRow.h>
#include <fixy/concurrent/StageShape.h>
#include <fixy/concurrent/WorkingSet.h>
#include <foundation/Lifetime.h>
#include <foundation/Transfer.h>
#include <foundation/core/Index.h>
#include <foundation/core/Record.h>
#include <foundation/diag/RowHash.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/Signature.h>
#include <foundation/reflect/TypeComponents.h>

#include <cstddef>
#include <type_traits>
#include <utility>

// The claims the carriers in this header make that no lattice grades.
// foundation/diag/RowHash.h folds each identity, so every carrier here
// takes a cache slot of its own rather than the zero a bare payload has.
namespace fixy::row_discipline {
struct stage;
struct mpmc_stage;
struct swmr_stage;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// Admission compares effect-only projections of the payload rows.  The
// unprojected row also carries grades that say nothing about what the context
// permits, such as a numerical tier, and matching on those would reject
// payloads the context can in fact run.

template <auto FnPtr, class Ctx>
concept StageInputRowAdmitted =
    PipelineStage<FnPtr> && ::foundation::effects::IsExecCtx<Ctx>
    && ::foundation::effects::is_subrow(^^payload_effect_row_t<pipeline_stage_input_value_t<FnPtr>>,
                                        ^^typename Ctx::row_type);

template <auto FnPtr, class Ctx>
concept StageOutputRowAdmitted =
    PipelineStage<FnPtr> && ::foundation::effects::IsExecCtx<Ctx>
    && ::foundation::effects::is_subrow(^^payload_effect_row_t<pipeline_stage_output_value_t<FnPtr>>,
                                        ^^typename Ctx::row_type);

namespace detail {

// True when each parameter of the stage body moves to another thread.  The
// walk asks Sendable of the type under each reference: a handle that the body
// takes by rvalue reference, and the context that it takes by reference to
// const.  A handle can hold a reference to const of an object of the caller,
// and it passes when that object is Shareable.  That is sound: the pipeline
// parks its caller while each stage runs, and the closure checks of the thread
// doors refuse a writer beside a pipeline that holds such a stage
// (neg_stage_reads_beside_a_writer, neg_stage_reads_while_a_body_writes).
// Complexity: linear in the count of the parameters, times the walk of
// foundation/Transfer.h.
template <auto FnPtr>
[[nodiscard]] consteval bool are_stage_parameters_sendable() {
    const std::meta::info function = std::meta::remove_pointer(^^decltype(FnPtr));
    for (const std::meta::info parameter : std::meta::parameters_of(function)) {
        // The context of the body does not move: the run mints it on the
        // thread of the stage (the context of a stage).
        if (::foundation::effects::is_exec_ctx(std::meta::remove_cvref(parameter))) continue;
        if (!::foundation::transfer::holds(std::meta::remove_cvref(parameter),
                                           ::foundation::transfer::Property::Send)) {
            return false;
        }
    }
    return true;
}

// True when a value of the class gives an effect to its holder: an execution
// context, a context that holds bare tags, a capability, or a bare tag.
// Complexity: linear in the count of the effects.
[[nodiscard]] consteval bool gives_an_effect(std::meta::info type) {
    namespace effects = ::foundation::effects;
    if (effects::is_exec_ctx(type) || effects::is_rostered_context(type)) return true;
    if (std::meta::has_template_arguments(type)) return std::meta::template_of(type) == ^^effects::Capability;
    return effect_mask_of_bare_tag(type) != 0;
}

// True when a value of the type root reaches a value that gives an effect:
// through its bases and its data members, an array, a reference or a pointer.
// The walk reads no template argument, because a handle can name a context in
// its type and hold none, and it reads no parameter of a function type.  A
// class that the walk cannot read counts as one that reaches an effect.
//
// The walk first reads what the type payload reaches, and judges none of it.
// A handle reaches the payload of its channel, and the gate of the payload
// rows weighs what a payload gives (fixy/concurrent/PayloadRow.h).  A null
// payload reaches nothing.  The root is complete.
//
// The walk asks should_skip of each class that it reaches through a borrow, and
// it reads no part of a class that should_skip names.  Complexity: linear in
// the distinct types that the two types reach, times the scan of the visited
// list, at compile time only.
template <class Skip>
[[nodiscard]] consteval bool reaches_an_effect(std::meta::info root, std::meta::info payload, Skip should_skip) {
    namespace refl = ::foundation::reflect;
    constexpr refl::SpecializationRead read = refl::SpecializationRead::Instantiating;
    refl::TypeNodeList listed;
    if (payload != std::meta::info{}) listed.push_back(refl::node_reached_indirectly(payload, read));
    bool is_root_listed = false;
    for (std::size_t next = 0;; ++next) {
        if (next == listed.size()) {
            if (is_root_listed) return false;
            listed.push_back(refl::TypeNode{refl::bare_type(root), true, true});
            is_root_listed = true;
        }
        const refl::TypeNode node = listed.begin()[next];
        bool was_read = false;
        for (std::size_t earlier = 0; earlier < next && !was_read; ++earlier) {
            was_read = listed.begin()[earlier].type == node.type;
        }
        if (was_read) continue;
        if (std::meta::is_pointer_type(node.type)) {
            listed.push_back(refl::node_reached_indirectly(std::meta::remove_pointer(node.type), read));
            continue;
        }
        if (std::meta::is_array_type(node.type)) {
            listed.push_back(refl::TypeNode{refl::bare_type(std::meta::remove_all_extents(node.type)), true, true});
            continue;
        }
        if (!std::meta::is_class_type(node.type) && !std::meta::is_union_type(node.type)) continue;
        const bool is_readable = node.may_read_members && !refl::holds_unreadable_state(node);
        if (is_root_listed && (!is_readable || gives_an_effect(node.type))) return true;
        if (!is_readable || (!node.is_held_by_value && should_skip(node.type))) continue;
        for (const refl::TypeNode& part : refl::member_components_of(node, read)) {
            listed.push_back(part);
        }
    }
}

// True when a borrow of the class reaches a value that gives an effect.  Each
// handle of a unit that borrows one class shares one walk of that class.
template <class Borrowed>
inline constexpr bool borrow_reaches_an_effect =
    detail::reaches_an_effect(^^Borrowed, std::meta::info{}, [](std::meta::info) consteval { return false; });

// True when the handle reaches a value that gives an effect, apart from the
// payload of its channel.  A borrowed class that reaches none needs no read.
[[nodiscard]] consteval bool handle_reaches_an_effect(std::meta::info handle, std::meta::info payload) {
    return detail::reaches_an_effect(handle, payload, [](std::meta::info borrowed) consteval {
        return !std::meta::extract<bool>(std::meta::substitute(^^borrow_reaches_an_effect, {borrowed}));
    });
}

// True when the parameter is a handle that reaches a value that gives an
// effect.  A body takes each handle by rvalue reference, and the context of a
// stage is an lvalue reference.
template <class Parameter>
[[nodiscard]] consteval bool does_parameter_reach_an_effect() {
    if constexpr (!std::is_rvalue_reference_v<Parameter>) {
        return false;
    } else if constexpr (is_stage_input_handle_v<Parameter>) {
        return handle_reaches_an_effect(^^Parameter, ^^stage_input_handle_value_t<Parameter>);
    } else if constexpr (is_stage_output_handle_v<Parameter>) {
        return handle_reaches_an_effect(^^Parameter, ^^stage_output_handle_value_t<Parameter>);
    } else if constexpr (is_swmr_writer_v<Parameter>) {
        return handle_reaches_an_effect(^^Parameter, ^^swmr_writer_value_t<Parameter>);
    } else {
        return handle_reaches_an_effect(^^Parameter, std::meta::info{});
    }
}

// True when no handle of the stage body reaches a value that gives an effect.
// Complexity: linear in the count of the parameters, times the walk of
// reaches_an_effect.
template <auto FnPtr, std::size_t... Is>
[[nodiscard]] consteval bool do_stage_handles_reach_no_effect(std::index_sequence<Is...>) {
    return (!detail::does_parameter_reach_an_effect<::foundation::reflect::param_type_t<FnPtr, Is>>() && ...);
}

// What a stage holds of its context: the context itself when the body names
// the context of the stage, a context that names no thread, and nothing for
// each other body (the context of a stage in fixy/concurrent/StageShape.h).
struct no_stage_ctx_ final {};

template <auto FnPtr, class Ctx>
using stored_stage_ctx_t = std::conditional_t<StageBodyTakesUnbrandedCtx<FnPtr, Ctx>, Ctx, no_stage_ctx_>;

// What a stage of the body FnPtr holds of the context of its mint.
template <auto FnPtr, class Ctx>
[[nodiscard]] constexpr stored_stage_ctx_t<FnPtr, Ctx> store_stage_ctx_(Ctx const& ctx) noexcept {
    if constexpr (StageBodyTakesUnbrandedCtx<FnPtr, Ctx>) {
        return ctx;
    } else {
        static_cast<void>(ctx);
        return no_stage_ctx_{};
    }
}

// Calls the body of the stage with its handles, and with the context that it
// names: none, or the context that the stage holds.
template <auto FnPtr, class Stored, class... Handles>
void call_stage_(Stored const& stored, Handles&&... handles) noexcept {
    if constexpr (StageArity<FnPtr>::ctx_count == 0) {
        static_cast<void>(stored);
        FnPtr(static_cast<Handles&&>(handles)...);
    } else {
        FnPtr(static_cast<Handles&&>(handles)..., stored);
    }
}

// Calls the body of the stage on the thread of the run, with the context of
// that thread when the body names one.  The thread mints that context from
// the context of the run, and narrows it to the row of the body (the context
// of a stage in fixy/concurrent/StageShape.h).
template <auto FnPtr, class Ctx, class RunCtx, class... Handles>
void call_stage_in_(stored_stage_ctx_t<FnPtr, Ctx> const& stored, RunCtx const& run, Handles&&... handles) noexcept {
    if constexpr (StageBodyTakesStageCtx<FnPtr, Ctx>) {
        namespace eff = ::foundation::effects;
        using BodyCtx = typename stage_ctx_of<FnPtr>::type;
        BodyCtx const body_ctx = eff::detail::mint_thread_context_<eff::brand_of_t<BodyCtx>>(run)
                                     .template in_row<eff::row_type_of_t<BodyCtx>>();
        FnPtr(static_cast<Handles&&>(handles)..., body_ctx);
    } else {
        static_cast<void>(run);
        call_stage_<FnPtr>(stored, static_cast<Handles&&>(handles)...);
    }
}

}  // namespace detail

// Each parameter of the body moves to the thread of the stage.  The context
// that the body names does not, apart from a context that names no thread,
// which the stage holds.
template <auto FnPtr, class Ctx>
concept StageCrossesThreads = detail::are_stage_parameters_sendable<FnPtr>()
                           && (!StageBodyTakesUnbrandedCtx<FnPtr, Ctx> || ::foundation::transfer::Sendable<Ctx>);

// The context of a run fits the stage: a body that names a context of the
// thread of its stage gets one minted from the context of the run, so the
// run has the rostered source of the stage and holds the row of the body.
template <auto FnPtr, class Ctx, class RunCtx>
concept StageRunsUnder = ::foundation::effects::IsExecCtx<RunCtx>
                      && (!StageBodyTakesStageCtx<FnPtr, Ctx> || StageBodyTakesStageCtx<FnPtr, RunCtx>);

// No handle of the body reaches a context, a capability or a bare tag, apart
// from the payload of its channel, whose row the gates above weigh.  So the
// body has only the effects of the context of its stage.
template <auto FnPtr>
concept StageHandlesReachNoEffect =
    detail::do_stage_handles_reach_no_effect<FnPtr>(std::make_index_sequence<::foundation::reflect::arity_v<FnPtr>>{});

template <auto FnPtr, class Ctx>
concept CtxFitsStage = PipelineStage<FnPtr> && ::foundation::effects::IsExecCtx<Ctx> && StageBodyTakesCtx<FnPtr, Ctx>
                    && StageInputRowAdmitted<FnPtr, Ctx> && StageOutputRowAdmitted<FnPtr, Ctx>
                    && StageCrossesThreads<FnPtr, Ctx> && StageHandlesReachNoEffect<FnPtr>;

namespace detail {

template <typename... Rows>
struct row_union_pack;

template <>
struct row_union_pack<> {
    using type = ::foundation::effects::Row<>;
};

template <typename Row0, typename... Rest>
struct row_union_pack<Row0, Rest...> {
    using rest = typename row_union_pack<Rest...>::type;
    using type = ::foundation::effects::row_union_t<Row0, rest>;
};

template <auto FnPtr, typename Is>
struct variadic_input_row_union;

template <auto FnPtr, std::size_t... Is>
struct variadic_input_row_union<FnPtr, std::index_sequence<Is...>> {
    using type = typename row_union_pack<payload_effect_row_t<pipeline_stage_input_value_at_t<FnPtr, Is>>...>::type;
};

template <auto FnPtr, typename Is>
struct variadic_output_row_union;

template <auto FnPtr, std::size_t... Is>
struct variadic_output_row_union<FnPtr, std::index_sequence<Is...>> {
    using type = typename row_union_pack<payload_effect_row_t<pipeline_stage_output_value_at_t<FnPtr, Is>>...>::type;
};

template <auto FnPtr>
struct variadic_stage_row_union {
private:
    using arity = StageArity<FnPtr>;
    using input_rows = typename variadic_input_row_union<FnPtr, std::make_index_sequence<arity::input_count>>::type;
    using output_rows = typename variadic_output_row_union<FnPtr, std::make_index_sequence<arity::output_count>>::type;

public:
    using type = ::foundation::effects::row_union_t<input_rows, output_rows>;
};

template <auto FnPtr, class Ctx>
consteval bool variadic_stage_rows_admitted() noexcept {
    if constexpr (!VariadicPipelineStage<FnPtr> || !::foundation::effects::IsExecCtx<Ctx>) {
        return false;
    } else {
        return ::foundation::effects::is_subrow(^^typename variadic_stage_row_union<FnPtr>::type,
                                                ^^typename Ctx::row_type);
    }
}

// The handles of a variadic stage body, in the order of its parameters:
// the Record that holds them, the payload of the row hash, and the working
// set of one call.
template <auto FnPtr, class Positions>
struct stage_handle_pack;

template <auto FnPtr, std::size_t... Is>
struct stage_handle_pack<FnPtr, std::index_sequence<Is...>> {
    template <std::size_t I>
    using handle_at = std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, I>>;

    using record_type = ::foundation::core::Record<handle_at<Is>...>;

    template <class Ctx>
    using row_payload = ::foundation::diag::row_payloads<Ctx, handle_at<Is>...>;

    static constexpr bool working_set_known = (HasStaticPerCallWorkingSet<handle_at<Is>> && ...);

    static constexpr std::size_t per_call_working_set = [] consteval {
        if constexpr (working_set_known) {
            std::size_t total = 0;
            ((total = saturating_ws_add(total, per_call_working_set_of_v<handle_at<Is>>)), ...);
            return total;
        } else {
            return unknown_per_call_working_set;
        }
    }();
};

// The handles name the parameters of the body: the same count, and each
// handle the type of its parameter, in the order of the parameters.
template <auto FnPtr, class... Handles>
struct can_variadic_stage_take_handles {
private:
    template <std::size_t... Is>
    static consteval bool each_handle_matches(std::index_sequence<Is...>) noexcept {
        return ((std::is_same_v<std::remove_cvref_t<Handles>,
                                std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, Is>>>)
                && ...);
    }

    static consteval bool compute() noexcept {
        if constexpr (!VariadicPipelineStage<FnPtr>) {
            return false;
        } else if constexpr (sizeof...(Handles) != StageArity<FnPtr>::handle_count) {
            return false;
        } else {
            return each_handle_matches(std::make_index_sequence<sizeof...(Handles)>{});
        }
    }

public:
    static constexpr bool value = compute();
};

}  // namespace detail

template <auto FnPtr>
    requires VariadicPipelineStage<FnPtr>
using variadic_stage_row_union_t = typename detail::variadic_stage_row_union<FnPtr>::type;

template <auto FnPtr, class Ctx>
concept CtxFitsVariadicStage = VariadicPipelineStage<FnPtr> && ::foundation::effects::IsExecCtx<Ctx>
                            && StageBodyTakesCtx<FnPtr, Ctx> && detail::variadic_stage_rows_admitted<FnPtr, Ctx>()
                            && StageCrossesThreads<FnPtr, Ctx> && StageHandlesReachNoEffect<FnPtr>;

template <auto FnPtr, class... Handles>
concept VariadicStageHandlesMatch = detail::can_variadic_stage_take_handles<FnPtr, Handles...>::value;

// Each handle comes in by move, with the exact type of its parameter.  A
// handle that is const or an lvalue deduces a type that the body does not
// name, and the mint refuses it.
template <auto FnPtr, class Ctx, class... Handles>
concept CtxFitsMpmcStage =
    CtxFitsVariadicStage<FnPtr, Ctx> && (std::is_same_v<Handles, std::remove_cvref_t<Handles>> && ...)
    && VariadicStageHandlesMatch<FnPtr, Handles...>;

template <auto FnPtr>
concept SwmrPublishStageBody =
    ::foundation::reflect::arity_v<FnPtr> == 2 && std::is_void_v<::foundation::reflect::return_type_t<FnPtr>>
    && std::is_rvalue_reference_v<::foundation::reflect::param_type_t<FnPtr, 0>>
    && !std::is_const_v<std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 0>>>
    && is_consumer_handle_v<::foundation::reflect::param_type_t<FnPtr, 0>>
    && std::is_rvalue_reference_v<::foundation::reflect::param_type_t<FnPtr, 1>>
    && !std::is_const_v<std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 1>>>
    && is_swmr_writer_v<::foundation::reflect::param_type_t<FnPtr, 1>>;

template <auto FnPtr>
    requires SwmrPublishStageBody<FnPtr>
using swmr_stage_row_union_t = ::foundation::effects::row_union_t<
    payload_effect_row_t<consumer_handle_value_t<::foundation::reflect::param_type_t<FnPtr, 0>>>,
    payload_effect_row_t<swmr_writer_value_t<::foundation::reflect::param_type_t<FnPtr, 1>>>>;

template <auto FnPtr, class Ctx>
concept CtxFitsSwmrPublishStage =
    SwmrPublishStageBody<FnPtr> && ::foundation::effects::IsExecCtx<Ctx>
    && ::foundation::effects::is_subrow(^^swmr_stage_row_union_t<FnPtr>, ^^typename Ctx::row_type)
    && StageCrossesThreads<FnPtr, Ctx> && StageHandlesReachNoEffect<FnPtr>;

template <auto FnPtr, class Ctx>
    requires CtxFitsStage<FnPtr, Ctx>
class Stage {
public:
    using ctx_type = Ctx;
    using consumer_handle_type = std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 0>>;
    using producer_handle_type = std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 1>>;
    using input_value_type = pipeline_stage_input_value_t<FnPtr>;
    using output_value_type = pipeline_stage_output_value_t<FnPtr>;
    using row_discipline = ::fixy::row_discipline::stage;
    using row_payload = ::foundation::diag::row_payloads<Ctx, consumer_handle_type, producer_handle_type>;

    // The body of the stage.  A function and no data member: the type of the
    // body can name the scope brand of a frame of a channel, and no object of
    // static storage duration holds such a brand (foundation/Brand.h).
    [[nodiscard]] static consteval auto fn_ptr() noexcept { return FnPtr; }

    static constexpr bool is_value_preserving = pipeline_stage_is_value_preserving_v<FnPtr>;

    Stage(Stage const&) = delete("Stage holds linear Permission tokens via the consumer/producer handles");
    Stage& operator=(Stage const&) = delete("Stage holds linear Permission tokens via the consumer/producer handles");
    Stage(Stage&&) noexcept = default;
    Stage& operator=(Stage&&) noexcept = default;

    // The body owns the drain loop, the retry policy on a full or empty
    // channel, and the decision to stop once its consumer sees the upstream
    // end close, through try_receive of fixy/concurrent/ChannelEnd.h.  What
    // is here is only the binding.
    //
    // The run moves the two handles into its own frame, so they end when
    // the body returns.  The end of the producer handle closes the channel
    // ahead, also when the stages run one after another on one thread.

    //
    // A body that names a context of the thread of its stage takes the run
    // with the context of the run, which gives that context (the context of
    // a stage in fixy/concurrent/StageShape.h).
    void run() && noexcept
        requires(!StageBodyTakesStageCtx<FnPtr, Ctx>)
    {
        consumer_handle_type in = std::move(in_);
        producer_handle_type out = std::move(out_);
        detail::call_stage_<FnPtr>(stored_, std::move(in), std::move(out));
    }

    template <class RunCtx>
        requires StageRunsUnder<FnPtr, Ctx, RunCtx>
    void run(RunCtx const& run_ctx) && noexcept {
        consumer_handle_type in = std::move(in_);
        producer_handle_type out = std::move(out_);
        detail::call_stage_in_<FnPtr, Ctx>(stored_, run_ctx, std::move(in), std::move(out));
    }

    // True when the context of a run fits the stage.
    template <class RunCtx>
    static constexpr bool runs_under = StageRunsUnder<FnPtr, Ctx, RunCtx>;

    [[nodiscard]] constexpr consumer_handle_type& in() & noexcept { return in_; }
    [[nodiscard]] constexpr consumer_handle_type const& in() const& noexcept { return in_; }

    [[nodiscard]] constexpr producer_handle_type& out() & noexcept { return out_; }
    [[nodiscard]] constexpr producer_handle_type const& out() const& noexcept { return out_; }

private:
    // Private because direct construction would skip the row admission and
    // produce a stage whose payload effects were never weighed against the
    // context it runs in.
    [[nodiscard]] explicit constexpr Stage(Ctx const& ctx, consumer_handle_type&& in,
                                           producer_handle_type&& out) noexcept
        : stored_{detail::store_stage_ctx_<FnPtr>(ctx)}, in_{std::move(in)}, out_{std::move(out)} {}

    // The constraint here has to be the factory's constraint written out
    // identically.  A constrained function template is befriended only when
    // the friend declaration carries the same associated constraints, so any
    // drift silently un-friends the factory.
    template <auto MintFnPtr, ::foundation::effects::IsExecCtx MintCtx>
        requires CtxFitsStage<MintFnPtr, MintCtx>
    friend constexpr auto
    mint_stage(MintCtx const&, std::remove_reference_t<::foundation::reflect::param_type_t<MintFnPtr, 0>>&&,
               std::remove_reference_t<::foundation::reflect::param_type_t<MintFnPtr, 1>>&&) noexcept;

    // No byte route builds a stage, so no stage skips the admission of its
    // mint.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    [[no_unique_address]] detail::stored_stage_ctx_t<FnPtr, Ctx> stored_;
    consumer_handle_type in_;
    producer_handle_type out_;
};

// The body's parameters are all consumer handles first and all producer
// handles after.  The stage holds one handle for each parameter, in the
// order of the parameters, so an input I is handle I and an output I is
// handle input_count + I.
template <auto FnPtr, class Ctx>
    requires CtxFitsVariadicStage<FnPtr, Ctx>
class MpmcStage {
    using handle_pack = detail::stage_handle_pack<FnPtr, std::make_index_sequence<StageArity<FnPtr>::handle_count>>;

public:
    using ctx_type = Ctx;
    using row_discipline = ::fixy::row_discipline::mpmc_stage;
    using row_payload = typename handle_pack::template row_payload<Ctx>;

    static constexpr std::size_t input_count = StageArity<FnPtr>::input_count;
    static constexpr std::size_t output_count = StageArity<FnPtr>::output_count;
    static constexpr bool is_value_preserving = false;
    // The body of the stage.  A function and no data member: the type of the
    // body can name the scope brand of a frame of a channel, and no object of
    // static storage duration holds such a brand (foundation/Brand.h).
    [[nodiscard]] static consteval auto fn_ptr() noexcept { return FnPtr; }

    template <std::size_t I>
        requires(I < input_count)
    using input_handle_type = typename handle_pack::template handle_at<I>;

    template <std::size_t I>
        requires(I < output_count)
    using output_handle_type = typename handle_pack::template handle_at<input_count + I>;

    template <std::size_t I>
        requires(I < input_count)
    using input_value_type = pipeline_stage_input_value_at_t<FnPtr, I>;

    template <std::size_t I>
        requires(I < output_count)
    using output_value_type = pipeline_stage_output_value_at_t<FnPtr, I>;

    static constexpr bool aggregate_working_set_known = handle_pack::working_set_known;

    static constexpr std::size_t aggregate_per_call_working_set = handle_pack::per_call_working_set;

    MpmcStage(MpmcStage const&) = delete("MpmcStage holds linear or fractional endpoint handles");
    MpmcStage& operator=(MpmcStage const&) = delete("MpmcStage holds linear or fractional endpoint handles");
    MpmcStage(MpmcStage&&) noexcept = default;
    MpmcStage& operator=(MpmcStage&&) noexcept = default;

    // As for Stage::run, a body that names a context of the thread of its
    // stage takes the run with the context of the run.
    void run() && noexcept
        requires(!StageBodyTakesStageCtx<FnPtr, Ctx>)
    {
        std::move(*this).run_impl_(std::make_index_sequence<input_count + output_count>{});
    }

    template <class RunCtx>
        requires StageRunsUnder<FnPtr, Ctx, RunCtx>
    void run(RunCtx const& run_ctx) && noexcept {
        std::move(*this).run_in_(run_ctx, std::make_index_sequence<input_count + output_count>{});
    }

    // True when the context of a run fits the stage.
    template <class RunCtx>
    static constexpr bool runs_under = StageRunsUnder<FnPtr, Ctx, RunCtx>;

    template <std::size_t I>
        requires(I < input_count)
    [[nodiscard]] constexpr auto& input() & noexcept {
        return handles_.at(::foundation::core::index<I>());
    }

    template <std::size_t I>
        requires(I < output_count)
    [[nodiscard]] constexpr auto& output() & noexcept {
        return handles_.at(::foundation::core::index<input_count + I>());
    }

private:
    // Private because direct construction would skip the row admission and
    // produce a stage whose payload effects were never weighed against the
    // context it runs in.
    template <class... Handles>
        requires VariadicStageHandlesMatch<FnPtr, Handles...>
    [[nodiscard]] explicit constexpr MpmcStage(Ctx const& ctx, Handles&&... handles) noexcept
        : stored_{detail::store_stage_ctx_<FnPtr>(ctx)}, handles_{std::forward<Handles>(handles)...} {}

    // The constraint here has to be the factory's constraint written out
    // identically, as for mint_stage above.
    template <auto MintFnPtr, ::foundation::effects::IsExecCtx MintCtx, class... MintHandles>
        requires CtxFitsMpmcStage<MintFnPtr, MintCtx, MintHandles...>
    friend constexpr auto mint_mpmc_stage(MintCtx const&, MintHandles&&...) noexcept;

    template <std::size_t... Is>
    void run_impl_(std::index_sequence<Is...>) && noexcept {
        run_body_(stored_, std::move(handles_.at(::foundation::core::index<Is>()))...);
    }

    template <class RunCtx, std::size_t... Is>
    void run_in_(RunCtx const& run_ctx, std::index_sequence<Is...>) && noexcept {
        run_body_in_(stored_, run_ctx, std::move(handles_.at(::foundation::core::index<Is>()))...);
    }

    // The handles move into the parameters of this call, so they end when
    // the body returns, as for Stage::run.
    template <class... Handles>
    static void run_body_(detail::stored_stage_ctx_t<FnPtr, Ctx> const& stored, Handles... handles) noexcept {
        detail::call_stage_<FnPtr>(stored, std::move(handles)...);
    }

    template <class RunCtx, class... Handles>
    static void run_body_in_(detail::stored_stage_ctx_t<FnPtr, Ctx> const& stored, RunCtx const& run_ctx,
                             Handles... handles) noexcept {
        detail::call_stage_in_<FnPtr, Ctx>(stored, run_ctx, std::move(handles)...);
    }

    // No byte route builds a stage, as for Stage.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    [[no_unique_address]] detail::stored_stage_ctx_t<FnPtr, Ctx> stored_;
    typename handle_pack::record_type handles_;
};

template <auto FnPtr, class Ctx>
    requires CtxFitsSwmrPublishStage<FnPtr, Ctx>
class SwmrStage {
public:
    using ctx_type = Ctx;
    using consumer_handle_type = std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 0>>;
    using writer_handle_type = std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 1>>;
    using input_value_type = consumer_handle_value_t<consumer_handle_type>;
    using output_value_type = swmr_writer_value_t<writer_handle_type>;
    using row_discipline = ::fixy::row_discipline::swmr_stage;
    using row_payload = ::foundation::diag::row_payloads<Ctx, consumer_handle_type, writer_handle_type>;

    static constexpr std::size_t input_count = 1;
    static constexpr std::size_t output_count = 1;
    static constexpr bool is_value_preserving = std::is_same_v<input_value_type, output_value_type>;
    // The body of the stage.  A function and no data member: the type of the
    // body can name the scope brand of a frame of a channel, and no object of
    // static storage duration holds such a brand (foundation/Brand.h).
    [[nodiscard]] static consteval auto fn_ptr() noexcept { return FnPtr; }

    template <std::size_t I>
        requires(I == 0)
    using input_value_type_at = input_value_type;

    template <std::size_t I>
        requires(I == 0)
    using output_value_type_at = output_value_type;

    static constexpr bool aggregate_working_set_known =
        HasStaticPerCallWorkingSet<consumer_handle_type> && HasStaticPerCallWorkingSet<writer_handle_type>;

    static constexpr std::size_t aggregate_per_call_working_set = [] consteval {
        if constexpr (aggregate_working_set_known) {
            return saturating_ws_add(per_call_working_set_of_v<consumer_handle_type>,
                                     per_call_working_set_of_v<writer_handle_type>);
        } else {
            return unknown_per_call_working_set;
        }
    }();

    SwmrStage(SwmrStage const&) = delete("SwmrStage owns endpoint handles");
    SwmrStage& operator=(SwmrStage const&) = delete("SwmrStage owns endpoint handles");
    SwmrStage(SwmrStage&&) noexcept = default;
    SwmrStage& operator=(SwmrStage&&) noexcept = default;

    // The handles move into the frame of the run, so they end when the body
    // returns, as for Stage::run.
    void run() && noexcept {
        consumer_handle_type in = std::move(in_);
        writer_handle_type writer = std::move(writer_);
        FnPtr(std::move(in), std::move(writer));
    }

    // The body names no context, so the run reads none.
    template <::foundation::effects::IsExecCtx RunCtx>
    void run(RunCtx const& /*run_ctx*/) && noexcept {
        std::move(*this).run();
    }

    // True when the context of a run fits the stage.
    template <class RunCtx>
    static constexpr bool runs_under = ::foundation::effects::IsExecCtx<RunCtx>;

    [[nodiscard]] constexpr consumer_handle_type const& in() const& noexcept { return in_; }
    [[nodiscard]] constexpr writer_handle_type const& out() const& noexcept { return writer_; }

private:
    // Private because direct construction would skip the row admission and
    // produce a stage whose payload effects were never weighed against the
    // context it runs in.
    [[nodiscard]] explicit constexpr SwmrStage(Ctx const& /*ctx*/, consumer_handle_type&& in,
                                               writer_handle_type&& writer) noexcept
        : in_{std::move(in)}, writer_{std::move(writer)} {}

    // The constraint here has to be the factory's constraint written out
    // identically, as for mint_stage above.
    template <auto MintFnPtr, ::foundation::effects::IsExecCtx MintCtx>
        requires CtxFitsSwmrPublishStage<MintFnPtr, MintCtx>
    friend constexpr auto
    mint_swmr_stage(MintCtx const&, std::remove_reference_t<::foundation::reflect::param_type_t<MintFnPtr, 0>>&&,
                    std::remove_reference_t<::foundation::reflect::param_type_t<MintFnPtr, 1>>&&) noexcept;

    // No byte route builds a stage, as for Stage.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
    consumer_handle_type in_;
    writer_handle_type writer_;
};

template <auto FnPtr, ::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsStage<FnPtr, Ctx>
[[nodiscard]] constexpr auto
mint_stage(Ctx const& ctx, std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 0>>&& in,
           std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 1>>&& out) noexcept {
    // The requires clause checks the two rows.  A refused row never reaches
    // this body, and the compiler names the conjunct that refused it:
    // StageInputRowAdmitted or StageOutputRowAdmitted.
    return Stage<FnPtr, Ctx>{ctx, std::move(in), std::move(out)};
}

// The stage of a body with more than one input or output, such as a
// fan-out that gives each value to two channels, or a fan-in that joins
// two channels.  The handles come in the order of the parameters of the
// body.
template <auto FnPtr, ::foundation::effects::IsExecCtx Ctx, class... Handles>
    requires CtxFitsMpmcStage<FnPtr, Ctx, Handles...>
[[nodiscard]] constexpr auto mint_mpmc_stage(Ctx const& ctx, Handles&&... handles) noexcept {
    // As for mint_stage, the requires clause checks the rows and the
    // handles, and a refused call never reaches this body.
    return MpmcStage<FnPtr, Ctx>{ctx, std::forward<Handles>(handles)...};
}

// The stage of a body that drains one channel and publishes each value
// into the writer of a single-writer cell.  The consumer handle and the
// writer come in by move, in the order of the parameters of the body.
template <auto FnPtr, ::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsSwmrPublishStage<FnPtr, Ctx>
[[nodiscard]] constexpr auto
mint_swmr_stage(Ctx const& ctx, std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 0>>&& in,
                std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 1>>&& writer) noexcept {
    // As for mint_stage, the requires clause checks the body and the rows,
    // and a refused call never reaches this body.
    return SwmrStage<FnPtr, Ctx>{ctx, std::move(in), std::move(writer)};
}

// The fake handles and the stage bodies that only checks name.  MpmcStage
// and SwmrStage have a private constructor, so the witness roster
// (the witness rows of utils/rule-table.txt) forges each stage through these
// names.  The check files of this header and of
// fixy/concurrent/Pipeline.h, test/fixy/test_armed_roster.cpp and
// test/fixy/row_hash_census.h name them too.  No code runs them.
namespace detail::stage_witness {

// A pipeline joins two stages only when their handles name one channel and
// state one capacity of it, so each fake names one and states the capacity
// 0: each channel of a witness is a rendezvous.  The writer publishes into a
// cell that no stage drains, so it names a cell of its own.
template <typename T>
struct FakeChannel {};

template <typename T>
struct FakeCell {};

template <typename T>
struct FakeConsumer {
    using channel_type = FakeChannel<T>;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] ::foundation::core::Option<T> try_pop() noexcept { return {}; }
};

template <typename T>
struct FakeProducer {
    using channel_type = FakeChannel<T>;
    static constexpr std::size_t per_call_working_set = 64;
    static constexpr std::size_t channel_capacity = 0;
    [[nodiscard]] bool try_push(T const&) noexcept { return false; }
};

// The single-writer pole of a SwmrStage.
template <typename T>
struct FakeWriter {
    using channel_type = FakeCell<T>;
    static constexpr std::size_t per_call_working_set = 64;
    void publish(T const&) noexcept {}
};

inline void stage_pass_through(FakeConsumer<int>&&, FakeProducer<int>&&) noexcept {}

inline void stage_transform_int_to_float(FakeConsumer<int>&&, FakeProducer<float>&&) noexcept {}

// A fan-in body with two consumer handles and one producer handle, and a
// body that publishes into a single-writer cell.
inline void stage_fan_in_two(FakeConsumer<int>&&, FakeConsumer<int>&&, FakeProducer<int>&&) noexcept {}

inline void stage_swmr_publish(FakeConsumer<int>&&, FakeWriter<int>&&) noexcept {}

}  // namespace detail::stage_witness

}  // namespace fixy::concurrent
