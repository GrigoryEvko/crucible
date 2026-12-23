#pragma once

// The bridge is a free function here rather than a method on the endpoint
// so that a translation unit which only builds endpoints never pulls in the
// stage machinery.
//
// Design notes:
//   - Each mint takes its endpoints by move and refuses an lvalue, so no
//     endpoint is consumed without a std::move at the call site.
//   - Each mint takes the handle out of each endpoint and gives the handles
//     to mint_stage, mint_mpmc_stage or mint_swmr_stage of
//     fixy/concurrent/Stage.h.  Only those mints can build a stage.
//   - Each mint checks the row in the requires clause alone, as mint_stage
//     does.  A refused row never arrives in the body.

#include <fixy/channels/Endpoint.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/Stage.h>
#include <fixy/concurrent/StageShape.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/reflect/Signature.h>

#include <cstddef>
#include <type_traits>
#include <utility>

namespace fixy::channels {

namespace detail {

// The gates in detail use these names of the concurrent layer.  The
// declarations are in detail, so the names are not part of fixy::channels.
using ::fixy::concurrent::CtxFitsSwmrPublishStage;
using ::fixy::concurrent::CtxFitsVariadicStage;
using ::fixy::concurrent::is_swmr_writer_v;
using ::fixy::concurrent::StageArity;
using ::fixy::concurrent::VariadicPipelineStage;

template <class T>
struct is_endpoint : std::false_type {};

template <class Substr, Direction Dir, ::foundation::effects::IsCtx Ctx, class Handle>
struct is_endpoint<Endpoint<Substr, Dir, Ctx, Handle>> : std::true_type {
    static constexpr Direction direction = Dir;
};

}  // namespace detail

template <class E>
concept IsEndpoint = detail::is_endpoint<std::remove_cvref_t<E>>::value;

template <class E>
concept IsConsumerEndpoint =
    IsEndpoint<E> && (detail::is_endpoint<std::remove_cvref_t<E>>::direction == Direction::Consumer);

template <class E>
concept IsProducerEndpoint =
    IsEndpoint<E> && (detail::is_endpoint<std::remove_cvref_t<E>>::direction == Direction::Producer);

// An endpoint that a mint consumes must come in as an rvalue.  E is the
// deduced type of a forwarding parameter, so an lvalue argument deduces an
// lvalue reference.
template <class E>
concept IsMovedEndpoint = IsEndpoint<E> && !std::is_lvalue_reference_v<E>;

// Without this check, handing a channel of one payload type to a body that
// expects another would only fail far below, where the parameters are bound.
// Checking it here turns that into one failed constraint at the call site.

template <auto FnPtr, class ConsumerEp, class ProducerEp>
concept StageHandlesMatchEndpoints =
    ::fixy::concurrent::PipelineStage<FnPtr>
    && std::is_same_v<typename std::remove_cvref_t<ConsumerEp>::handle_type,
                      std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 0>>>
    && std::is_same_v<typename std::remove_cvref_t<ProducerEp>::handle_type,
                      std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 1>>>;

template <class... Endpoints>
struct EndpointPack {};

namespace detail {

template <auto FnPtr, class Inputs, class Outputs>
struct stage_handles_match_endpoints_extended : std::false_type {};

template <auto FnPtr, class... ConsumerEps, class... ProducerEps>
struct stage_handles_match_endpoints_extended<FnPtr, EndpointPack<ConsumerEps...>, EndpointPack<ProducerEps...>> {
private:
    using extract = StageArity<FnPtr>;

    template <class Endpoint, std::size_t I>
    static consteval bool consumer_endpoint_matches_param() noexcept {
        using endpoint = std::remove_cvref_t<Endpoint>;
        if constexpr (I >= ::foundation::reflect::arity_v<FnPtr>) {
            return false;
        } else if constexpr (!IsEndpoint<endpoint>) {
            return false;
        } else if constexpr (is_endpoint<endpoint>::direction != Direction::Consumer) {
            return false;
        } else {
            return std::is_same_v<typename endpoint::handle_type,
                                  std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, I>>>;
        }
    }

    template <class Endpoint, std::size_t I>
    static consteval bool producer_endpoint_matches_param() noexcept {
        using endpoint = std::remove_cvref_t<Endpoint>;
        if constexpr (I >= ::foundation::reflect::arity_v<FnPtr>) {
            return false;
        } else if constexpr (!IsEndpoint<endpoint>) {
            return false;
        } else if constexpr (is_endpoint<endpoint>::direction != Direction::Producer) {
            return false;
        } else {
            return std::is_same_v<typename endpoint::handle_type,
                                  std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, I>>>;
        }
    }

    template <std::size_t... Is>
    static consteval bool input_types_match(std::index_sequence<Is...>) noexcept {
        return (consumer_endpoint_matches_param<ConsumerEps...[Is], Is>() && ...);
    }

    template <std::size_t... Is>
    static consteval bool output_types_match(std::index_sequence<Is...>) noexcept {
        constexpr std::size_t offset = extract::input_count;
        return (producer_endpoint_matches_param<ProducerEps...[Is], offset + Is>() && ...);
    }

    static consteval bool compute() noexcept {
        if constexpr (!VariadicPipelineStage<FnPtr>) {
            return false;
        } else if constexpr (extract::input_count != sizeof...(ConsumerEps)
                             || extract::output_count != sizeof...(ProducerEps)) {
            return false;
        } else {
            return input_types_match(std::make_index_sequence<sizeof...(ConsumerEps)>{})
                && output_types_match(std::make_index_sequence<sizeof...(ProducerEps)>{});
        }
    }

public:
    static constexpr bool value = compute();
};

}  // namespace detail

template <auto FnPtr, class Inputs, class Outputs>
concept StageHandlesMatchEndpointsExtended =
    detail::stage_handles_match_endpoints_extended<FnPtr, Inputs, Outputs>::value;

namespace detail {

// The endpoints of the pack at Offset and after it, one for each index of Seq.
template <std::size_t Offset, class Seq, class... Endpoints>
struct endpoint_pack_part;

template <std::size_t Offset, std::size_t... Is, class... Endpoints>
struct endpoint_pack_part<Offset, std::index_sequence<Is...>, Endpoints...> {
    using type = EndpointPack<Endpoints...[Offset + Is]...>;
};

template <std::size_t N, class... Endpoints>
using endpoint_take_pack_t = typename endpoint_pack_part<0, std::make_index_sequence<N>, Endpoints...>::type;

template <std::size_t N, class... Endpoints>
using endpoint_drop_pack_t =
    typename endpoint_pack_part<N, std::make_index_sequence<sizeof...(Endpoints) - N>, Endpoints...>::type;

template <auto FnPtr, class Ctx, class... Endpoints>
struct mpmc_stage_from_endpoints_gate {
private:
    using arity = StageArity<FnPtr>;

    static consteval bool compute() noexcept {
        if constexpr (!VariadicPipelineStage<FnPtr> || !::foundation::effects::IsCtx<Ctx>
                      || sizeof...(Endpoints) != ::foundation::reflect::arity_v<FnPtr>) {
            return false;
        } else {
            using inputs = endpoint_take_pack_t<arity::input_count, std::remove_cvref_t<Endpoints>...>;
            using outputs = endpoint_drop_pack_t<arity::input_count, std::remove_cvref_t<Endpoints>...>;
            return (IsMovedEndpoint<Endpoints> && ...)
                && CtxFitsVariadicStage<FnPtr, Ctx> && StageHandlesMatchEndpointsExtended<FnPtr, inputs, outputs>;
        }
    }

public:
    static constexpr bool value = compute();
};

template <auto FnPtr, class Ctx, class ConsumerEp, class Writer>
struct swmr_stage_from_endpoint_gate {
private:
    static consteval bool compute() noexcept {
        using consumer_ep = std::remove_cvref_t<ConsumerEp>;
        using writer = std::remove_cvref_t<Writer>;
        if constexpr (!CtxFitsSwmrPublishStage<FnPtr, Ctx> || !IsConsumerEndpoint<consumer_ep>
                      || !IsMovedEndpoint<ConsumerEp> || std::is_lvalue_reference_v<Writer>
                      || !is_swmr_writer_v<writer>) {
            return false;
        } else {
            return std::is_same_v<typename consumer_ep::handle_type,
                                  std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 0>>>
                && std::is_same_v<writer, std::remove_reference_t<::foundation::reflect::param_type_t<FnPtr, 1>>>;
        }
    }

public:
    static constexpr bool value = compute();
};

}  // namespace detail

template <auto FnPtr, class Ctx, class... Endpoints>
concept CtxFitsMpmcStageFromEndpoints = detail::mpmc_stage_from_endpoints_gate<FnPtr, Ctx, Endpoints...>::value;

template <auto FnPtr, class Ctx, class ConsumerEp, class Writer>
concept CtxFitsSwmrStageFromEndpoint = detail::swmr_stage_from_endpoint_gate<FnPtr, Ctx, ConsumerEp, Writer>::value;

template <auto FnPtr, class Ctx, class ConsumerEp, class ProducerEp>
concept CtxFitsStageFromEndpoints =
    ::fixy::concurrent::CtxFitsStage<FnPtr, Ctx> && IsConsumerEndpoint<ConsumerEp> && IsProducerEndpoint<ProducerEp>
    && IsMovedEndpoint<ConsumerEp> && IsMovedEndpoint<ProducerEp>
    && StageHandlesMatchEndpoints<FnPtr, ConsumerEp, ProducerEp>;

template <auto FnPtr, ::foundation::effects::IsCtx Ctx, class ConsumerEp, class ProducerEp>
    requires CtxFitsStageFromEndpoints<FnPtr, Ctx, ConsumerEp, ProducerEp>
[[nodiscard]] constexpr auto mint_stage_from_endpoints(Ctx const& ctx, ConsumerEp&& in_ep,
                                                       ProducerEp&& out_ep) noexcept {
    return ::fixy::concurrent::mint_stage<FnPtr>(ctx, std::move(in_ep).into_handle(), std::move(out_ep).into_handle());
}

template <auto FnPtr, ::foundation::effects::IsCtx Ctx, class... Endpoints>
    requires CtxFitsMpmcStageFromEndpoints<FnPtr, Ctx, Endpoints...>
[[nodiscard]] constexpr auto mint_mpmc_stage_from_endpoints(Ctx const& ctx, Endpoints&&... endpoints) noexcept {
    return ::fixy::concurrent::mint_mpmc_stage<FnPtr>(ctx, std::move(endpoints).into_handle()...);
}

template <auto FnPtr, ::foundation::effects::IsCtx Ctx, class ConsumerEp, class Writer>
    requires CtxFitsSwmrStageFromEndpoint<FnPtr, Ctx, ConsumerEp, Writer>
[[nodiscard]] constexpr auto mint_swmr_stage_from_endpoint(Ctx const& ctx, ConsumerEp&& in_ep,
                                                           Writer&& writer) noexcept {
    return ::fixy::concurrent::mint_swmr_stage<FnPtr>(ctx, std::move(in_ep).into_handle(), std::move(writer));
}

// The armed cell of detail::is_endpoint is in test/fixy/test_armed_roster.cpp.
// Its witnesses are endpoints over two channels, and a header that names
// them builds the two channel types in each translation unit that
// includes it.

}  // namespace fixy::channels
