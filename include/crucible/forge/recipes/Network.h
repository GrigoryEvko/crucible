#pragma once

#include <crucible/NumericalRecipe.h>
#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <fixy/Tagged.h>
#include <fixy/Tags.h>
#include <foundation/Platform.h>

#include <cstdint>
#include <concepts>
#include <type_traits>

namespace crucible::forge::recipes {

inline constexpr std::uint8_t kNetworkRecipeMaxChunks = 64;

enum class NetworkRecipeError : std::uint8_t {
    None = 0,
    InvalidChunkCount,
    EmptyParticipantSet,
    NonPowerOfTwoParticipantSet,
    AlgorithmForbiddenByRecipe,
};

enum class NetworkCollectiveAlgorithm : std::uint8_t {
    Ring = 0,
    DeterministicTree,
    Sharp,
    RecursiveHalvingDoubling,
    TopKCompressed,
    Quantized,
    FecProtected,
};

enum class NetworkEquivalenceClass : std::uint8_t {
    ApproximateRelative = 0,
    OrderedTolerance,
    TensorCoreUlp,
    ByteIdentical,
};

inline constexpr auto kNetworkChunkRange = ::fixy::in_range<std::uint8_t{1}, kNetworkRecipeMaxChunks>;
using NetworkChunkCount = ::fixy::Refined<kNetworkChunkRange, std::uint8_t>;
using NetworkParticipantCount = ::fixy::Positive<std::uint16_t>;

struct NetworkRecipeConstraints {
    bool ring_eligible = true;
    bool deterministic_tree_eligible = true;
    bool sharp_eligible = false;
    bool recursive_halving_doubling_eligible = false;
    bool requires_sorted_participants = false;
    bool lossy_compression_allowed = false;
    bool quantization_allowed = false;
    bool fec_allowed = true;
    NetworkChunkCount max_chunk_count = ::fixy::mint_refined<kNetworkChunkRange>(kNetworkRecipeMaxChunks);
    NetworkEquivalenceClass equivalence = NetworkEquivalenceClass::OrderedTolerance;
};

struct NetworkReductionLaws {
    bool associative = false;
    bool commutative = false;
};

namespace detail {

class NetworkRecipeDoor;

// The key of the tag of declared constraints.  It has no public constructor,
// no copy and no move, and its one friend is the door of query_constraints.
// So only that door writes it, as a prvalue at the keyed retag.
class NetworkRecipeKey {
    constexpr NetworkRecipeKey() noexcept = default;
    friend class NetworkRecipeDoor;

public:
    NetworkRecipeKey(NetworkRecipeKey const&) = delete("only the door of query_constraints writes the key");
    NetworkRecipeKey(NetworkRecipeKey&&) = delete("only the door of query_constraints writes the key");
    NetworkRecipeKey& operator=(NetworkRecipeKey const&) = delete("a key holds no value to assign");
    NetworkRecipeKey& operator=(NetworkRecipeKey&&) = delete("a key holds no value to assign");
    ~NetworkRecipeKey() = default;
};

}  // namespace detail

namespace declared {

// The tag of constraints that query_constraints derived from a recipe: a keyed
// tag (fixy/Tagged.h), earned from the source tag of the network recipe
// registry.  Only the door of that function writes its key, so no file tags
// constraints that no recipe gives, such as lossy compression under a recipe
// of BITEXACT_STRICT.
struct NetworkRecipe {
    using retag_key = detail::NetworkRecipeKey;
    using earned_from = ::fixy::tags::source::NetworkRecipeRegistry;
};

}  // namespace declared

using DeclaredNetworkRecipeConstraints = ::fixy::Tagged<NetworkRecipeConstraints, declared::NetworkRecipe>;

[[nodiscard]] ::fixy::TextView network_recipe_error_name(NetworkRecipeError error) noexcept;

[[nodiscard]] ::fixy::TextView network_collective_algorithm_name(NetworkCollectiveAlgorithm algorithm) noexcept;

[[nodiscard]] ::fixy::TextView network_equivalence_class_name(NetworkEquivalenceClass eq) noexcept;

[[nodiscard]] constexpr bool is_power_of_two_participant_count(NetworkParticipantCount participants) noexcept {
    auto const count = participants.value();
    return count != 0u && (count & static_cast<std::uint16_t>(count - 1u)) == 0u;
}

[[nodiscard]] constexpr ::fixy::Result<NetworkChunkCount, NetworkRecipeError>
admit_network_chunk_count(std::uint8_t count) noexcept {
    if (count == 0u || count > kNetworkRecipeMaxChunks) {
        return ::fixy::err(NetworkRecipeError::InvalidChunkCount);
    }
    return ::fixy::mint_refined<kNetworkChunkRange>(count);
}

[[nodiscard]] constexpr ::fixy::Result<NetworkParticipantCount, NetworkRecipeError>
admit_network_participant_count(std::uint16_t count) noexcept {
    if (count == 0u) {
        return ::fixy::err(NetworkRecipeError::EmptyParticipantSet);
    }
    return ::fixy::mint_refined<::fixy::positive>(count);
}

[[nodiscard]] constexpr NetworkEquivalenceClass equivalence_class_for(ReductionDeterminism determinism) noexcept {
    switch (determinism) {
        case ReductionDeterminism::UNORDERED:
            return NetworkEquivalenceClass::ApproximateRelative;
        case ReductionDeterminism::ORDERED:
            return NetworkEquivalenceClass::OrderedTolerance;
        case ReductionDeterminism::BITEXACT_TC:
            return NetworkEquivalenceClass::TensorCoreUlp;
        case ReductionDeterminism::BITEXACT_STRICT:
            return NetworkEquivalenceClass::ByteIdentical;
        default:
            return NetworkEquivalenceClass::ApproximateRelative;
    }
}

[[nodiscard]] constexpr DeclaredNetworkRecipeConstraints query_constraints(NumericalRecipe const& recipe,
                                                                           NetworkReductionLaws laws) noexcept;

namespace detail {

// The door of query_constraints: the one class that writes the key of
// declared::NetworkRecipe.  Its one member is private, and the derivation of
// the constraints of a recipe is its friend.  O(1): the retag moves the
// constraints.
class NetworkRecipeDoor {
    [[nodiscard]] static constexpr DeclaredNetworkRecipeConstraints
    declare_(NetworkRecipeConstraints constraints) noexcept {
        return ::fixy::retag<declared::NetworkRecipe>(
            ::fixy::mint_tagged<::fixy::tags::source::NetworkRecipeRegistry>(constraints), NetworkRecipeKey{});
    }

    friend constexpr DeclaredNetworkRecipeConstraints
    crucible::forge::recipes::query_constraints(NumericalRecipe const& recipe, NetworkReductionLaws laws) noexcept;
};

}  // namespace detail

[[nodiscard]] constexpr DeclaredNetworkRecipeConstraints query_constraints(NumericalRecipe const& recipe,
                                                                           NetworkReductionLaws laws) noexcept {
    NetworkRecipeConstraints constraints{};
    constraints.equivalence = equivalence_class_for(recipe.determinism);
    constraints.requires_sorted_participants = recipe.determinism == ReductionDeterminism::BITEXACT_STRICT;
    constraints.sharp_eligible =
        laws.associative && laws.commutative && recipe.determinism != ReductionDeterminism::BITEXACT_STRICT;
    constraints.recursive_halving_doubling_eligible = true;
    constraints.lossy_compression_allowed =
        recipe.determinism == ReductionDeterminism::UNORDERED || recipe.determinism == ReductionDeterminism::ORDERED;
    constraints.quantization_allowed = constraints.lossy_compression_allowed;
    if (recipe.determinism == ReductionDeterminism::BITEXACT_STRICT) {
        constraints.max_chunk_count = ::fixy::mint_refined_constant<kNetworkChunkRange, std::uint8_t{1}>();
    }
    return detail::NetworkRecipeDoor::declare_(constraints);
}

[[nodiscard]] constexpr DeclaredNetworkRecipeConstraints query_constraints(NumericalRecipe const& recipe) noexcept {
    return query_constraints(recipe, NetworkReductionLaws{});
}

namespace detail {

// Unit when the recipe permits the algorithm, and the refusal of the recipe
// when it does not.
[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, NetworkRecipeError>
permitted_or_refused(bool is_permitted) noexcept {
    if (!is_permitted) {
        return ::fixy::err(NetworkRecipeError::AlgorithmForbiddenByRecipe);
    }
    return ::fixy::Unit{};
}

}  // namespace detail

[[nodiscard]] constexpr ::fixy::Result<::fixy::Unit, NetworkRecipeError>
algorithm_eligible(DeclaredNetworkRecipeConstraints constraints, NetworkCollectiveAlgorithm algorithm,
                   NetworkParticipantCount participants) noexcept {
    auto const& raw = constraints.value();
    switch (algorithm) {
        case NetworkCollectiveAlgorithm::Ring:
            return detail::permitted_or_refused(raw.ring_eligible);
        case NetworkCollectiveAlgorithm::DeterministicTree:
            return detail::permitted_or_refused(raw.deterministic_tree_eligible);
        case NetworkCollectiveAlgorithm::Sharp:
            return detail::permitted_or_refused(raw.sharp_eligible);
        case NetworkCollectiveAlgorithm::RecursiveHalvingDoubling:
            if (!raw.recursive_halving_doubling_eligible) {
                return ::fixy::err(NetworkRecipeError::AlgorithmForbiddenByRecipe);
            }
            if (!is_power_of_two_participant_count(participants)) {
                return ::fixy::err(NetworkRecipeError::NonPowerOfTwoParticipantSet);
            }
            return ::fixy::Unit{};
        case NetworkCollectiveAlgorithm::TopKCompressed:
            return detail::permitted_or_refused(raw.lossy_compression_allowed);
        case NetworkCollectiveAlgorithm::Quantized:
            return detail::permitted_or_refused(raw.quantization_allowed);
        case NetworkCollectiveAlgorithm::FecProtected:
            return detail::permitted_or_refused(raw.fec_allowed);
        default:
            return ::fixy::err(NetworkRecipeError::AlgorithmForbiddenByRecipe);
    }
}

template <class Recipe>
concept DeclaresNetworkRecipe = requires {
    { Recipe::determinism } -> std::convertible_to<ReductionDeterminism>;
    { Recipe::associative } -> std::convertible_to<bool>;
    { Recipe::commutative } -> std::convertible_to<bool>;
    { Recipe::participant_count_power_of_two } -> std::convertible_to<bool>;
};

template <class Algorithm>
concept DeclaresNetworkAlgorithm = requires {
    { Algorithm::kind } -> std::convertible_to<NetworkCollectiveAlgorithm>;
};

[[nodiscard]] constexpr bool compile_time_algorithm_eligible(ReductionDeterminism determinism, bool associative,
                                                             bool commutative, bool participant_count_power_of_two,
                                                             NetworkCollectiveAlgorithm algorithm) noexcept {
    switch (algorithm) {
        case NetworkCollectiveAlgorithm::Ring:
        case NetworkCollectiveAlgorithm::DeterministicTree:
        case NetworkCollectiveAlgorithm::FecProtected:
            return true;
        case NetworkCollectiveAlgorithm::Sharp:
            return associative && commutative && determinism != ReductionDeterminism::BITEXACT_STRICT;
        case NetworkCollectiveAlgorithm::RecursiveHalvingDoubling:
            return participant_count_power_of_two;
        case NetworkCollectiveAlgorithm::TopKCompressed:
        case NetworkCollectiveAlgorithm::Quantized:
            return determinism == ReductionDeterminism::UNORDERED || determinism == ReductionDeterminism::ORDERED;
        default:
            return false;
    }
}

template <class Recipe, class Algorithm>
concept NetworkRecipeEligible =
    DeclaresNetworkRecipe<Recipe> && DeclaresNetworkAlgorithm<Algorithm>
    && compile_time_algorithm_eligible(Recipe::determinism, Recipe::associative, Recipe::commutative,
                                       Recipe::participant_count_power_of_two, Algorithm::kind);

struct RingAlgorithm {
    static constexpr NetworkCollectiveAlgorithm kind = NetworkCollectiveAlgorithm::Ring;
};
struct DeterministicTreeAlgorithm {
    static constexpr NetworkCollectiveAlgorithm kind = NetworkCollectiveAlgorithm::DeterministicTree;
};
struct SharpAlgorithm {
    static constexpr NetworkCollectiveAlgorithm kind = NetworkCollectiveAlgorithm::Sharp;
};
struct RecursiveHalvingDoublingAlgorithm {
    static constexpr NetworkCollectiveAlgorithm kind = NetworkCollectiveAlgorithm::RecursiveHalvingDoubling;
};
struct TopKCompressedAlgorithm {
    static constexpr NetworkCollectiveAlgorithm kind = NetworkCollectiveAlgorithm::TopKCompressed;
};
struct QuantizedAlgorithm {
    static constexpr NetworkCollectiveAlgorithm kind = NetworkCollectiveAlgorithm::Quantized;
};
struct FecProtectedAlgorithm {
    static constexpr NetworkCollectiveAlgorithm kind = NetworkCollectiveAlgorithm::FecProtected;
};

}  // namespace crucible::forge::recipes
