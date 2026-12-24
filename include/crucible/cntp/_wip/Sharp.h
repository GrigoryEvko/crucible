#pragma once

// Nothing here links libsharp, programs a switch dataplane or implements the
// software collective that the SharpFallback values name.  The dispatch path
// proves the request shape and then reports deferral or unavailability.

#include <crucible/NumericalRecipe.h>
#include <crucible/cog/CogIdentity.h>
#include <crucible/cog/OffloadTarget.h>
#include <crucible/cog/TargetCaps.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/Qtt.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <foundation/Pinned.h>
#include <foundation/effects/Ctx.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace crucible::cntp::_wip::sharp {

namespace wip_source {
struct Sharp {};
}  // namespace wip_source

namespace detail {

class SharpDoor;

// The key of the tag of a declared plan or dispatch.  It has no public
// constructor, no copy and no move, and its one friend is the door of the
// three mints of SHARP.  So only that door writes it, as a prvalue at the
// keyed retag.
class SharpKey {
    constexpr SharpKey() noexcept = default;
    friend class SharpDoor;

public:
    SharpKey(SharpKey const&) = delete("only the door of the mints of SHARP writes the key, at the retag");
    SharpKey(SharpKey&&) = delete("only the door of the mints of SHARP writes the key, at the retag");
    SharpKey& operator=(SharpKey const&) = delete("a key holds no value to assign");
    SharpKey& operator=(SharpKey&&) = delete("a key holds no value to assign");
    ~SharpKey() = default;
};

}  // namespace detail

namespace declared {

// The tag of a plan and of a dispatch that a mint of SHARP checked: a keyed
// tag (fixy/Tagged.h), earned from the source tag of SHARP.  The two payload
// types differ, so one tag serves the two.  Only the door of
// mint_sharp_fabric_plan, eligibility_check and fallback_dispatch writes its
// key.
struct Sharp {
    using retag_key = detail::SharpKey;
    using earned_from = wip_source::Sharp;
};

}  // namespace declared

// False: no SHARP runtime is linked and no switch reduces.  mint_sharp_context
// builds a context from the flags of the plan alone, allreduce_via_sharp
// returns a deferral or an unavailable error, and dispatch_sharp_allreduce
// returns a fallback.  Each of the three carries a CRUCIBLE_STUB deprecation, so each
// call site sees the stub at compile time.
inline constexpr bool sharp_backend_implemented = false;

enum class SharpError : std::uint8_t {
    None = 0,
    ZeroSwitchCog,
    NonSwitchCog,
    MissingSwitchSharpCapability,
    EmptyParticipantSet,
    ParticipantCountMismatch,
    RecipeNotAssociative,
    RecipeNotCommutative,
    BitexactStrictForbidden,
    UnsupportedScalarType,
    RuntimeUnavailable,
    DispatchDeferred,
    VendorBackendUnavailable,
    OutputShapeMismatch,
};

enum class SharpFallback : std::uint8_t {
    None = 0,
    RingOrTree,
    BitexactTree,
    SoftwareCollectiveCatalog,
};

struct AssociativeTrue {
    static constexpr bool associative = true;
};
struct AssociativeFalse {
    static constexpr bool associative = false;
};
struct CommutativeTrue {
    static constexpr bool commutative = true;
};
struct CommutativeFalse {
    static constexpr bool commutative = false;
};

struct SharpRecipeLaws {
    bool associative = false;
    bool commutative = false;
};

struct SharpDispatchResult {
    SharpFallback fallback = SharpFallback::RingOrTree;
    std::uint32_t participant_count = 0;
    std::uint64_t element_count = 0;
};

using SharpParticipantCount = ::fixy::Positive<std::uint16_t>;
using DeclaredSharpDispatch = ::fixy::Tagged<SharpDispatchResult, declared::Sharp>;

// The participant count takes no default, so a plan names the count that
// its caller admitted and no plan exists before it.
struct SharpFabricPlan {
    cog::CogIdentity fabric_switch{};
    SharpParticipantCount participant_count;
    bool runtime_loaded = false;
    bool allow_backend_dispatch = false;
};

// mint_sharp_fabric_plan is the one function that returns a declared plan.
using DeclaredSharpFabricPlan = ::fixy::Tagged<SharpFabricPlan, declared::Sharp>;

template <class Ctx>
concept CtxFitsSharpMint = ::foundation::effects::IsCtx<Ctx>
                        && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Init>;

template <class Ctx>
concept CtxFitsSharpDispatch = ::foundation::effects::IsCtx<Ctx>
                            && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Bg>;

class SharpContextHandle;
using SharpContext = ::fixy::Linear<SharpContextHandle>;

// The handle of a SHARP context on one switch.  The constructor is private
// and mint_sharp_context is its one door.  A handle names one context, so it
// moves and does not copy: a copy would let a second owner be minted from
// the first.
class SharpContextHandle {
public:
    SharpContextHandle(SharpContextHandle const&) = delete("a SHARP context handle names one context");
    SharpContextHandle& operator=(SharpContextHandle const&) = delete("a SHARP context handle names one context");
    SharpContextHandle(SharpContextHandle&&) noexcept = default;
    SharpContextHandle& operator=(SharpContextHandle&&) noexcept = default;
    ~SharpContextHandle() = default;

    [[nodiscard]] constexpr cog::Uuid switch_uuid() const noexcept { return switch_uuid_; }
    [[nodiscard]] constexpr SharpParticipantCount participant_count() const noexcept { return participant_count_; }
    [[nodiscard]] constexpr bool runtime_loaded() const noexcept { return runtime_loaded_; }
    [[nodiscard]] constexpr bool allow_backend_dispatch() const noexcept { return allow_backend_dispatch_; }

private:
    constexpr SharpContextHandle(cog::Uuid switch_uuid, SharpParticipantCount participant_count, bool runtime_loaded,
                                 bool allow_backend_dispatch) noexcept
        : switch_uuid_{switch_uuid},
          participant_count_{participant_count},
          runtime_loaded_{runtime_loaded},
          allow_backend_dispatch_{allow_backend_dispatch} {}

    // A Result<SharpContext, SharpError>.  The type of a Result needs a
    // complete handle, so the return type is deduced at the definition.
    template <class Ctx>
        requires CtxFitsSharpMint<Ctx>
    friend constexpr auto mint_sharp_context(Ctx const&, DeclaredSharpFabricPlan plan) noexcept;

    cog::Uuid switch_uuid_{};
    SharpParticipantCount participant_count_;
    bool runtime_loaded_ = false;
    bool allow_backend_dispatch_ = false;
};

template <class Recipe>
concept DeclaresAssociative = requires {
    { Recipe::associative } -> std::convertible_to<bool>;
};

template <class Recipe>
concept DeclaresCommutative = requires {
    { Recipe::commutative } -> std::convertible_to<bool>;
};

template <class Recipe>
concept DeclaresReductionDeterminism = requires {
    { Recipe::determinism } -> std::convertible_to<ReductionDeterminism>;
};

template <class Recipe>
concept SharpEligibleRecipe =
    DeclaresAssociative<Recipe> && DeclaresCommutative<Recipe> && DeclaresReductionDeterminism<Recipe>
    && Recipe::associative && Recipe::commutative && Recipe::determinism != ReductionDeterminism::BITEXACT_STRICT;

[[nodiscard]] ::fixy::TextView sharp_error_name(SharpError error) noexcept;
[[nodiscard]] ::fixy::TextView sharp_fallback_name(SharpFallback fallback) noexcept;

[[nodiscard]] constexpr bool sharp_scalar_supported(ScalarType dtype) noexcept {
    switch (dtype) {
        case ScalarType::Half:
        case ScalarType::Float:
        case ScalarType::Double:
        case ScalarType::BFloat16:
            return true;
        // A switch reduces no integer, bool, complex, eight-bit or four-bit
        // float, and no undefined type.
        case ScalarType::Byte:
        case ScalarType::Char:
        case ScalarType::Short:
        case ScalarType::Int:
        case ScalarType::Long:
        case ScalarType::ComplexHalf:
        case ScalarType::ComplexFloat:
        case ScalarType::ComplexDouble:
        case ScalarType::Bool:
        case ScalarType::Float8_e5m2:
        case ScalarType::Float8_e4m3fn:
        case ScalarType::Float8_e5m2fnuz:
        case ScalarType::Float8_e4m3fnuz:
        case ScalarType::Float8_e8m0fnu:
        case ScalarType::Float4_e2m1fn_x2:
        case ScalarType::Float8_e5m3fnu:
        case ScalarType::Undefined:
        default:
            return false;
    }
}

[[nodiscard]] constexpr ::fixy::Result<SharpParticipantCount, SharpError>
admit_sharp_participant_count(std::uint16_t count) noexcept {
    return ::fixy::admit_refined<::fixy::positive>(count, SharpError::EmptyParticipantSet);
}

// SHARP reduces inside a switch whose capabilities advertise it.
inline constexpr cog::OffloadTargetRefusals<SharpError> sharp_target_refusals{
    .undiscovered = SharpError::ZeroSwitchCog,
    .wrong_kind = SharpError::NonSwitchCog,
    .missing_feature = SharpError::MissingSwitchSharpCapability,
};

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, SharpError>
validate_sharp_switch(cog::CogIdentity const& fabric_switch, cog::NvSwitchTargetCaps const& caps) noexcept {
    return cog::validate_offload_target<cog::SwitchFeature::Sharp, cog::CogKind::NvSwitch>(fabric_switch, caps,
                                                                                           sharp_target_refusals);
}

// A switch reduces a recipe that is associative and commutative, that fixes
// no order of the reduction, and whose accumulator type the switch supports.
[[nodiscard]] ::fixy::Result<::fixy::Unit, SharpError> validate_sharp_recipe(SharpRecipeLaws laws,
                                                                             NumericalRecipe const& recipe) noexcept;

[[nodiscard]] constexpr SharpFallback fallback_for_ineligible(SharpError error) noexcept {
    switch (error) {
        case SharpError::BitexactStrictForbidden:
            return SharpFallback::BitexactTree;
        case SharpError::RecipeNotAssociative:
        case SharpError::RecipeNotCommutative:
        case SharpError::UnsupportedScalarType:
        case SharpError::MissingSwitchSharpCapability:
        case SharpError::RuntimeUnavailable:
        case SharpError::DispatchDeferred:
        case SharpError::VendorBackendUnavailable:
            return SharpFallback::RingOrTree;
        // No error, or an error of the participants, of the switch or of the
        // shape: the catalog of the software collectives.
        case SharpError::None:
        case SharpError::EmptyParticipantSet:
        case SharpError::ParticipantCountMismatch:
        case SharpError::ZeroSwitchCog:
        case SharpError::NonSwitchCog:
        case SharpError::OutputShapeMismatch:
        default:
            return SharpFallback::SoftwareCollectiveCatalog;
    }
}

template <class Recipe>
    requires SharpEligibleRecipe<Recipe>
[[nodiscard]] constexpr SharpRecipeLaws sharp_recipe_laws() noexcept {
    return SharpRecipeLaws{
        .associative = Recipe::associative,
        .commutative = Recipe::commutative,
    };
}

// The refined count already holds this bound.  The check reads it again,
// so a count that entered through mint_refined_trusted is still refused
// here.
[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, SharpError>
validate_sharp_fabric_plan(SharpFabricPlan const& plan, cog::NvSwitchTargetCaps const& caps) noexcept {
    CRUCIBLE_TRY(_, validate_sharp_switch(plan.fabric_switch, caps));
    if (plan.participant_count.value() == 0u) {
        return ::fixy::err(SharpError::EmptyParticipantSet);
    }
    return ::fixy::Unit{};
}

template <class Ctx>
    requires CtxFitsSharpMint<Ctx>
[[nodiscard]] constexpr ::fixy::Result<DeclaredSharpFabricPlan, SharpError>
mint_sharp_fabric_plan(Ctx const& ctx, cog::CogIdentity fabric_switch, cog::NvSwitchTargetCaps const& caps,
                       SharpParticipantCount participant_count, bool runtime_loaded = false,
                       bool allow_backend_dispatch = false) noexcept;

// The dispatch of a recipe that a switch reduces: no fallback, and the
// participant count of the plan.  The error of validate_sharp_recipe for
// each other recipe.
[[nodiscard]] ::fixy::Result<DeclaredSharpDispatch, SharpError>
eligibility_check(NumericalRecipe const& recipe, SharpRecipeLaws laws, DeclaredSharpFabricPlan plan) noexcept;

[[nodiscard]] constexpr DeclaredSharpDispatch fallback_dispatch(SharpError reason, DeclaredSharpFabricPlan plan,
                                                                std::uint64_t element_count = 0) noexcept;

namespace detail {

// The door of the three mints of SHARP: the one class that writes the key of
// declared::Sharp.  Its one member is private, and the three mints are its
// friends.  O(1): the retag moves the payload.
class SharpDoor {
    template <class Payload>
    [[nodiscard]] static constexpr ::fixy::Tagged<Payload, declared::Sharp> declare_(Payload payload) noexcept {
        return ::fixy::retag<declared::Sharp>(::fixy::mint_tagged<wip_source::Sharp>(payload), SharpKey{});
    }

    template <class Ctx>
        requires CtxFitsSharpMint<Ctx>
    friend constexpr ::fixy::Result<DeclaredSharpFabricPlan, SharpError>
    crucible::cntp::_wip::sharp::mint_sharp_fabric_plan(Ctx const& ctx, cog::CogIdentity fabric_switch,
                                                        cog::NvSwitchTargetCaps const& caps,
                                                        SharpParticipantCount participant_count, bool runtime_loaded,
                                                        bool allow_backend_dispatch) noexcept;
    friend ::fixy::Result<DeclaredSharpDispatch, SharpError>
    crucible::cntp::_wip::sharp::eligibility_check(NumericalRecipe const& recipe, SharpRecipeLaws laws,
                                                   DeclaredSharpFabricPlan plan) noexcept;
    friend constexpr DeclaredSharpDispatch
    crucible::cntp::_wip::sharp::fallback_dispatch(SharpError reason, DeclaredSharpFabricPlan plan,
                                                   std::uint64_t element_count) noexcept;
};

}  // namespace detail

template <class Ctx>
    requires CtxFitsSharpMint<Ctx>
[[nodiscard]] constexpr ::fixy::Result<DeclaredSharpFabricPlan, SharpError>
mint_sharp_fabric_plan(Ctx const&, cog::CogIdentity fabric_switch, cog::NvSwitchTargetCaps const& caps,
                       SharpParticipantCount participant_count, bool runtime_loaded,
                       bool allow_backend_dispatch) noexcept {
    const SharpFabricPlan plan{
        .fabric_switch = fabric_switch,
        .participant_count = participant_count,
        .runtime_loaded = runtime_loaded,
        .allow_backend_dispatch = allow_backend_dispatch,
    };
    CRUCIBLE_TRY(_, validate_sharp_fabric_plan(plan, caps));
    return detail::SharpDoor::declare_(plan);
}

template <class Ctx>
    requires CtxFitsSharpMint<Ctx>
[[deprecated("CRUCIBLE_STUB: no SHARP runtime opens a context. The flags of the plan alone decide the result")]]
[[nodiscard]] constexpr auto
mint_sharp_context(Ctx const&, DeclaredSharpFabricPlan plan) noexcept {
    using Minted = ::fixy::Result<SharpContext, SharpError>;
    auto const& raw = plan.value();
    if (!raw.runtime_loaded) {
        return Minted{::fixy::err(SharpError::RuntimeUnavailable)};
    }
    if (!raw.allow_backend_dispatch) {
        return Minted{::fixy::err(SharpError::DispatchDeferred)};
    }
    return Minted{::fixy::mint_linear<SharpContextHandle>(SharpContextHandle{
        raw.fabric_switch.uuid,
        raw.participant_count,
        raw.runtime_loaded,
        raw.allow_backend_dispatch,
    })};
}

[[nodiscard]] constexpr DeclaredSharpDispatch fallback_dispatch(SharpError reason, DeclaredSharpFabricPlan plan,
                                                                std::uint64_t element_count) noexcept {
    return detail::SharpDoor::declare_(SharpDispatchResult{
        .fallback = fallback_for_ineligible(reason),
        .participant_count = plan.value().participant_count.value(),
        .element_count = element_count,
    });
}

// A reducer takes a SHARP context, and only mint_sharp_context makes one.  The
// end of a reducer is the door of its context: the destructor drops it.
class[[= ::foundation::linear::scope_end_door{}]] SharpReducer : public ::foundation::Pinned<SharpReducer> {
    SharpContext context_;

public:
    explicit SharpReducer(SharpContext context) noexcept : context_{std::move(context)} {}
    ~SharpReducer() { drop(std::move(context_)); }

    // The output is the run of a frame, and the reduce is its one writer.
    template <class Ctx, class Brand, std::size_t Extent>
        requires CtxFitsSharpDispatch<Ctx>
    [[nodiscard, deprecated("CRUCIBLE_STUB: no switch reduces. A valid request returns DispatchDeferred, "
                            "RuntimeUnavailable or VendorBackendUnavailable")]]
    ::fixy::Result<DeclaredSharpDispatch, SharpError>
    allreduce_via_sharp(Ctx const&, ::fixy::View<float const> input, ::fixy::ViewMut<float, Brand, Extent> output,
                        NumericalRecipe const& recipe, SharpRecipeLaws laws, DeclaredSharpFabricPlan plan) noexcept {
        return run_allreduce_(input, output.view(), recipe, laws, plan);
    }

private:
    // The body of allreduce_via_sharp, in Sharp.cpp.  It checks the shapes,
    // the recipe and the plan against the context, and then gives the error
    // that tells why no switch reduces.  No switch writes the output, so the
    // body reads only its count.
    [[nodiscard]] ::fixy::Result<DeclaredSharpDispatch, SharpError>
    run_allreduce_(::fixy::View<float const> input, ::fixy::View<float const> output, NumericalRecipe const& recipe,
                   SharpRecipeLaws laws, DeclaredSharpFabricPlan plan) const noexcept;
};

namespace detail {

// The body of dispatch_sharp_allreduce, in Sharp.cpp.  It checks the shapes
// and the recipe, and then gives the fallback that tells why no switch
// reduces.  No switch writes the output, so the body reads only its count.
[[nodiscard]] ::fixy::Result<DeclaredSharpDispatch, SharpError>
dispatch_sharp_allreduce_(::fixy::View<float const> input, ::fixy::View<float const> output,
                          NumericalRecipe const& recipe, SharpRecipeLaws laws, DeclaredSharpFabricPlan plan) noexcept;

}  // namespace detail

// The output is the run of a frame, and the dispatch is its one writer.
template <class Brand, std::size_t Extent>
[[nodiscard, deprecated("CRUCIBLE_STUB: no switch reduces. Returns a fallback for every request")]]
::fixy::Result<DeclaredSharpDispatch, SharpError>
dispatch_sharp_allreduce(::fixy::View<float const> input, ::fixy::ViewMut<float, Brand, Extent> output,
                         NumericalRecipe const& recipe, SharpRecipeLaws laws, DeclaredSharpFabricPlan plan) noexcept {
    return detail::dispatch_sharp_allreduce_(input, output.view(), recipe, laws, plan);
}

}  // namespace crucible::cntp::_wip::sharp
