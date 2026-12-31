// Sentinel TU for fixy/Bands.h.  Each band is the Graded carrier over a
// pinned grade, so the pins are the carrier's own: a band costs
// sizeof(T) at every tier, its diagnostic surface is the substrate's,
// at_bottom and weaken are the singleton identity, and relax rebinds
// the type down the chain only.  Two bands, ScopedFence and Vendor, pin a
// partial order instead of a chain, so relax there also refuses a move
// across to an incomparable element.
//
// The tiers are walked by reflection over each band's enum, so a new
// tier is covered the moment it is declared.

#include <fixy/Bands.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>

#include <foundation/algebra/Graded.h>
#include <foundation/algebra/GradedTrait.h>
#include <foundation/algebra/Modality.h>
#include <foundation/reflect/Enumerate.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <meta>
#include <type_traits>
#include <utility>

namespace {

namespace fa = ::foundation::algebra;

// The context of the test, which makes the key of each band (the keys of
// fixy/Bands.h).
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

struct TwoWords {
    std::uint64_t lo{0};
    std::uint64_t hi{0};
    constexpr bool operator==(TwoWords const&) const noexcept = default;
};

struct MoveOnlyValue {
    int v{0};
    constexpr MoveOnlyValue() = default;
    constexpr explicit MoveOnlyValue(int x) noexcept : v{x} {}
    MoveOnlyValue(MoveOnlyValue const&) = delete;
    MoveOnlyValue& operator=(MoveOnlyValue const&) = delete;
    constexpr MoveOnlyValue(MoveOnlyValue&&) noexcept = default;
    constexpr MoveOnlyValue& operator=(MoveOnlyValue&&) noexcept = default;
};

// The mint of a band at each tier.  A band whose tier a gate reads takes
// the key of its lattice, and each other band takes no key.
template <class B>
[[nodiscard]] constexpr B mint_each_band(fixy::band_value_t<B> value) noexcept {
    if constexpr (!fixy::EvidenceBand<B>) {
        return fixy::mint_band<B>(std::move(value));
    } else if constexpr (fixy::IsBandOf<fixy::DetSafeLattice, B>) {
        return fixy::mint_band<B>(fixy::mint_det_safe_key(kTest), std::move(value));
    } else if constexpr (fixy::IsBandOf<fixy::AllocClassLattice, B>) {
        return fixy::mint_band<B>(fixy::mint_alloc_class_key(kTest), std::move(value));
    } else if constexpr (fixy::IsBandOf<fixy::WaitLattice, B>) {
        return fixy::mint_band<B>(fixy::mint_wait_key(kTest), std::move(value));
    } else if constexpr (fixy::IsBandOf<fixy::PageBackingLattice, B>) {
        return fixy::mint_band<B>(fixy::mint_page_backing_key(kTest), std::move(value));
    } else {
        return fixy::mint_band<B>(fixy::mint_opaque_lifetime_key(kTest), std::move(value));
    }
}

// The five lattices whose tier a gate reads as evidence.
template <typename L>
inline constexpr bool is_gated_lattice =
    std::is_same_v<L, fixy::DetSafeLattice> || std::is_same_v<L, fixy::AllocClassLattice>
    || std::is_same_v<L, fixy::WaitLattice> || std::is_same_v<L, fixy::DurabilityLattice>
    || std::is_same_v<L, fixy::PageBackingLattice>;

// A band over every tier of a lattice costs sizeof(T), aligns as T, is
// a Graded specialization with the substrate's diagnostic surface,
// answers the tier queries with the tier it was named with, and takes
// its tier at mint_band alone.  A tier above the bottom of a gated lattice
// takes a key, and each other tier takes none.
template <typename L, template <auto, class> class Band>
[[nodiscard]] consteval bool every_tier_is_a_band() noexcept {
    using E = typename L::element_type;
    static constexpr auto enumerators = std::define_static_array(std::meta::enumerators_of(^^E));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto en : enumerators) {
        constexpr E tier = [:en:];
        using BInt = Band<tier, int>;
        using BTwo = Band<tier, TwoWords>;
        using BMove = Band<tier, MoveOnlyValue>;
        if (sizeof(BInt) != sizeof(int)) return false;
        if (sizeof(BTwo) != sizeof(TwoWords)) return false;
        if (alignof(BTwo) != alignof(TwoWords)) return false;
        if (sizeof(BMove) != sizeof(MoveOnlyValue)) return false;
        if (!fa::IsGraded<BInt>) return false;
        if (!fa::is_graded_specialization_v<BInt const&>) return false;
        if (BInt::modality != fa::ModalityKind::Absolute) return false;
        if (BInt::modality_name() != "Absolute") return false;
        if (BInt::lattice_name() != L::template At<tier>::name()) return false;
        if (!::fixy::ends_with(BInt::value_type_name(), "int")) return false;
        if (!std::is_same_v<typename BInt::value_type, int>) return false;
        if (!std::is_same_v<typename BInt::lattice_type, typename L::template At<tier>>) return false;
        if (!fixy::IsBand<BInt>) return false;
        if (!fixy::IsBandOf<L, BInt>) return false;
        if (!fixy::is_band_of_v<L, BTwo const&>) return false;
        if (fixy::band_tier_v<BInt> != tier) return false;
        if (!std::is_same_v<fixy::band_lattice_t<BInt>, L>) return false;
        if (!std::is_same_v<fixy::band_tier_t<BInt>, E>) return false;
        if (!std::is_same_v<fixy::band_value_t<BMove>, MoveOnlyValue>) return false;
        if (!std::is_copy_constructible_v<BInt>) return false;
        if (std::is_copy_constructible_v<BMove>) return false;
        if (!std::is_move_constructible_v<BMove>) return false;
        if (std::is_default_constructible_v<BInt>) return false;
        if (std::is_constructible_v<BInt, int, typename BInt::grade_type>) return false;
        if (fixy::EvidenceBand<BInt> != (is_gated_lattice<L> && tier != L::bottom())) return false;
        if (mint_each_band<BInt>(7).peek() != 7) return false;
        // A band satisfies its own tier and the bottom, and every tier
        // above it is not satisfied.
        if (!fixy::satisfies_v<BInt, tier>) return false;
        if (!fixy::satisfies_v<BInt, L::bottom()>) return false;
        if (tier != L::top() && fixy::satisfies_v<BInt, L::top()>) return false;
    }
#pragma GCC diagnostic pop
    return true;
}

static_assert(every_tier_is_a_band<fixy::DetSafeLattice, fixy::DetSafe>());
static_assert(every_tier_is_a_band<fixy::AllocClassLattice, fixy::AllocClass>());
static_assert(every_tier_is_a_band<fixy::PageBackingLattice, fixy::PageBacking>());
static_assert(every_tier_is_a_band<fixy::CipherTierLattice, fixy::CipherTier>());
static_assert(every_tier_is_a_band<fixy::WaitLattice, fixy::Wait>());
static_assert(every_tier_is_a_band<fixy::ToleranceLattice, fixy::NumericalTier>());
static_assert(every_tier_is_a_band<fixy::DurabilityLattice, fixy::OpaqueLifetime>());
static_assert(every_tier_is_a_band<fixy::VendorLattice, fixy::Vendor>());
static_assert(every_tier_is_a_band<fixy::ResidencyHeatLattice, fixy::ResidencyHeat>());

// The tier aliases resolve to the band carriers.  The header checks that
// each tier has an alias.  The DetSafe and Vendor aliases are pinned here
// one by one, so two aliases that change places are refused as well.
static_assert(std::is_same_v<fixy::det_safe::Pure<int>, fixy::DetSafe<fixy::DetSafeTier_v::Pure, int>>);
static_assert(std::is_same_v<fixy::det_safe::PhiloxRng<int>, fixy::DetSafe<fixy::DetSafeTier_v::PhiloxRng, int>>);
static_assert(
    std::is_same_v<fixy::det_safe::MonoClock<int>, fixy::DetSafe<fixy::DetSafeTier_v::MonotonicClockRead, int>>);
static_assert(std::is_same_v<fixy::det_safe::WallClock<int>, fixy::DetSafe<fixy::DetSafeTier_v::WallClockRead, int>>);
static_assert(std::is_same_v<fixy::det_safe::EntropyRead<int>, fixy::DetSafe<fixy::DetSafeTier_v::EntropyRead, int>>);
static_assert(std::is_same_v<fixy::det_safe::FsMtime<int>, fixy::DetSafe<fixy::DetSafeTier_v::FilesystemMtime, int>>);
static_assert(
    std::is_same_v<fixy::det_safe::NDS<int>, fixy::DetSafe<fixy::DetSafeTier_v::NonDeterministicSyscall, int>>);
static_assert(std::is_same_v<fixy::vendor::None<int>, fixy::Vendor<fixy::VendorBackend_v::None, int>>);
static_assert(std::is_same_v<fixy::vendor::Cpu<int>, fixy::Vendor<fixy::VendorBackend_v::CPU, int>>);
static_assert(std::is_same_v<fixy::vendor::Amd<int>, fixy::Vendor<fixy::VendorBackend_v::AMD, int>>);
static_assert(std::is_same_v<fixy::vendor::Tpu<int>, fixy::Vendor<fixy::VendorBackend_v::TPU, int>>);
static_assert(std::is_same_v<fixy::vendor::Trn<int>, fixy::Vendor<fixy::VendorBackend_v::TRN, int>>);
static_assert(std::is_same_v<fixy::vendor::Cer<int>, fixy::Vendor<fixy::VendorBackend_v::CER, int>>);
static_assert(std::is_same_v<fixy::vendor::Portable<int>, fixy::Vendor<fixy::VendorBackend_v::Portable, int>>);
static_assert(std::is_same_v<fixy::alloc_class::Arena<void*>, fixy::AllocClass<fixy::AllocClassTag_v::Arena, void*>>);
static_assert(std::is_same_v<fixy::cipher_tier::Warm<int>, fixy::CipherTier<fixy::CipherTierTag_v::Warm, int>>);
static_assert(std::is_same_v<fixy::wait::Block<int>, fixy::Wait<fixy::WaitStrategy_v::Block, int>>);
static_assert(std::is_same_v<fixy::numerical_tier::Bitexact<int>, fixy::NumericalTier<fixy::Tolerance::BITEXACT, int>>);
static_assert(
    std::is_same_v<fixy::opaque_lifetime::PerFleet<int>, fixy::OpaqueLifetime<fixy::Lifetime_v::PER_FLEET, int>>);
static_assert(std::is_same_v<fixy::vendor::Nv<int>, fixy::Vendor<fixy::VendorBackend_v::NV, int>>);
static_assert(
    std::is_same_v<fixy::residency_heat::Warm<int>, fixy::ResidencyHeat<fixy::ResidencyHeatTag_v::Warm, int>>);

// Two bands over one payload at different tiers, or over different
// lattices at the same ordinal, are different types.
static_assert(!std::is_same_v<fixy::det_safe::Pure<int>, fixy::det_safe::PhiloxRng<int>>);
static_assert(!std::is_same_v<fixy::residency_heat::Hot<int>, fixy::cipher_tier::Hot<int>>);
static_assert(!std::is_same_v<fixy::vendor::Nv<int>, fixy::vendor::Amd<int>>);

// One query answers the band question for every band.
static_assert(fixy::is_band_of_v<fixy::DetSafeLattice, fixy::det_safe::Pure<int>>);
static_assert(!fixy::is_band_of_v<fixy::DetSafeLattice, fixy::cipher_tier::Hot<int>>);
static_assert(!fixy::is_band_v<int>);
static_assert(!fixy::is_band_v<fixy::RecipeSpec<int>>);

// mint_band is the construction door: the value is held at the one tier
// the type names.
constexpr auto pure_from_bottom = fixy::mint_band<fixy::det_safe::Pure<int>>(fixy::mint_det_safe_key(kTest), 42);
static_assert(pure_from_bottom.peek() == 42);
static_assert(fixy::tier_of(pure_from_bottom) == fixy::DetSafeTier_v::Pure);

// weaken on the pinned singleton is the identity: the only grade it can
// be asked for is the one it holds, so the tier cannot move.
constexpr auto pure_weakened = pure_from_bottom.weaken(fixy::det_safe::Pure<int>::lattice_type::top());
static_assert(std::is_same_v<decltype(pure_weakened), fixy::det_safe::Pure<int> const>);
static_assert(pure_weakened.peek() == 42);
static_assert(fixy::tier_of(pure_weakened) == fixy::DetSafeTier_v::Pure);

// relax walks down the chain one class at a time and stays admissible
// at the next consumer; it never walks up.
[[nodiscard]] consteval bool relax_walks_down_the_tolerance_chain() noexcept {
    auto bitexact = fixy::mint_band<fixy::NumericalTier<fixy::Tolerance::BITEXACT, int>>(42);
    auto fp64 = fixy::relax<fixy::Tolerance::ULP_FP64>(std::move(bitexact));
    auto fp32 = fixy::relax<fixy::Tolerance::ULP_FP32>(std::move(fp64));
    auto fp16 = fixy::relax<fixy::Tolerance::ULP_FP16>(std::move(fp32));
    auto fp8 = fixy::relax<fixy::Tolerance::ULP_FP8>(std::move(fp16));
    auto int8 = fixy::relax<fixy::Tolerance::ULP_INT8>(std::move(fp8));
    auto relaxed = fixy::relax<fixy::Tolerance::RELAXED>(std::move(int8));
    static_assert(std::is_same_v<decltype(relaxed), fixy::NumericalTier<fixy::Tolerance::RELAXED, int>>);
    return std::move(relaxed).consume() == 42;
}
static_assert(relax_walks_down_the_tolerance_chain());

template <typename B, auto Target>
concept can_relax_rvalue = requires(B&& b) { fixy::relax<Target>(std::move(b)); };
template <typename B, auto Target>
concept can_relax_lvalue = requires(B const& b) { fixy::relax<Target>(b); };

using PureMoveOnly = fixy::det_safe::Pure<MoveOnlyValue>;
static_assert(can_relax_rvalue<PureMoveOnly, fixy::DetSafeTier_v::PhiloxRng>,
              "relax on an rvalue must accept a move-only T.  The rvalue "
              "overload moves through consume(), so it must not carry a "
              "copy_constructible requirement.");
static_assert(!can_relax_lvalue<PureMoveOnly, fixy::DetSafeTier_v::PhiloxRng>,
              "relax on a const lvalue must reject a move-only T.  Without "
              "the copy_constructible requirement the rejection surfaces as a "
              "deleted-copy error inside the substrate instead.");
static_assert(!can_relax_rvalue<fixy::det_safe::PhiloxRng<int>, fixy::DetSafeTier_v::Pure>);
static_assert(!can_relax_rvalue<fixy::opaque_lifetime::PerRequest<int>, fixy::Lifetime_v::PER_FLEET>,
              "A request-scoped value dies with the request; nothing widens it "
              "to fleet scope.");

// The direction of the order at the production fences.  A heap block
// does not claim an arena, a cold value does not claim a warmer tier,
// and a parked wait does not reach a consumer that budgets a spin.
static_assert(!can_relax_rvalue<fixy::alloc_class::Heap<int>, fixy::AllocClassTag_v::Arena>);
static_assert(!can_relax_rvalue<fixy::cipher_tier::Cold<int>, fixy::CipherTierTag_v::Warm>);
static_assert(!can_relax_rvalue<fixy::residency_heat::Cold<int>, fixy::ResidencyHeatTag_v::Warm>);
static_assert(!can_relax_rvalue<fixy::wait::Park<int>, fixy::WaitStrategy_v::SpinPause>);
static_assert(!fixy::satisfies_v<fixy::wait::Park<int>, fixy::WaitStrategy_v::SpinPause>);

template <typename A, typename B>
concept member_swaps_with = requires(A& lhs, B& rhs) { lhs.swap(rhs); };

// A direct probe.  std::equality_comparable_with also asks for a common
// reference, which two bands never have, so it answers no even with an
// operator== that crosses the tiers.
template <typename A, typename B>
concept compares_with = requires(A const& lhs, B const& rhs) { lhs == rhs; };

// Two tiers of one band are two types that never meet.  No assignment,
// conversion, swap or comparison crosses a tier, and relax and
// satisfies_v answer as the outer order does.  At one tier the
// assignment and the swap exist, so each refusal is not vacuous.
template <typename L, template <auto, class> class Band>
[[nodiscard]] consteval bool tiers_stay_apart() noexcept {
    using E = typename L::element_type;
    static constexpr auto enumerators = std::define_static_array(std::meta::enumerators_of(^^E));
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
    template for (constexpr auto held_info : enumerators) {
        constexpr E held = [:held_info:];
        using Held = Band<held, int>;
        template for (constexpr auto other_info : enumerators) {
            constexpr E other = [:other_info:];
            using Other = Band<other, int>;
            constexpr bool is_same_tier = held == other;
            constexpr bool is_below = L::leq(other, held);
            if (std::is_assignable_v<Held&, Other const&> != is_same_tier) return false;
            if (std::is_assignable_v<Held&, Other&&> != is_same_tier) return false;
            if (std::is_constructible_v<Held, Other> != is_same_tier) return false;
            if (std::is_swappable_with_v<Held&, Other&> != is_same_tier) return false;
            if (member_swaps_with<Held, Other> != is_same_tier) return false;
            if (!is_same_tier && compares_with<Held, Other>) return false;
            if (can_relax_rvalue<Held, other> != is_below) return false;
            if (fixy::satisfies_v<Held, other> != is_below) return false;
        }
    }
#pragma GCC diagnostic pop
    return true;
}

static_assert(tiers_stay_apart<fixy::DetSafeLattice, fixy::DetSafe>());
static_assert(tiers_stay_apart<fixy::AllocClassLattice, fixy::AllocClass>());
static_assert(tiers_stay_apart<fixy::PageBackingLattice, fixy::PageBacking>());
static_assert(tiers_stay_apart<fixy::CipherTierLattice, fixy::CipherTier>());
static_assert(tiers_stay_apart<fixy::WaitLattice, fixy::Wait>());
static_assert(tiers_stay_apart<fixy::ToleranceLattice, fixy::NumericalTier>());
static_assert(tiers_stay_apart<fixy::DurabilityLattice, fixy::OpaqueLifetime>());
static_assert(tiers_stay_apart<fixy::MemoryScopeLattice, fixy::ScopedFence>());
static_assert(tiers_stay_apart<fixy::VendorLattice, fixy::Vendor>());
static_assert(tiers_stay_apart<fixy::ResidencyHeatLattice, fixy::ResidencyHeat>());

// The Cipher consumer's gate, written against the generic surface: a
// generic W is admitted when it is a lifetime band that satisfies the
// required scope.
template <typename W, fixy::Lifetime_v Required>
concept commit_admits = fixy::is_band_of_v<fixy::DurabilityLattice, W> && fixy::satisfies_v<W, Required>;

static_assert(commit_admits<fixy::opaque_lifetime::PerFleet<int>, fixy::Lifetime_v::PER_REQUEST>);
static_assert(commit_admits<fixy::opaque_lifetime::PerFleet<int>, fixy::Lifetime_v::PER_FLEET>);
static_assert(!commit_admits<fixy::opaque_lifetime::PerRequest<int>, fixy::Lifetime_v::PER_FLEET>,
              "A request-scoped value does not satisfy the fleet-scoped "
              "requirement, so request-scoped state cannot leak into durable "
              "fleet-wide storage.");
static_assert(!commit_admits<fixy::det_safe::Pure<int>, fixy::Lifetime_v::PER_REQUEST>);

// A RecipeSpec carries both axes at run time.
static_assert(sizeof(fixy::RecipeSpec<int>) >= sizeof(int) + 2);
constexpr fixy::RecipeSpec<int> kahan_fp16 =
    fixy::mint_recipe_spec(42, fixy::Tolerance::ULP_FP16, fixy::RecipeFamily::Kahan);
static_assert(kahan_fp16.peek() == 42);
static_assert(fixy::tolerance_of(kahan_fp16) == fixy::Tolerance::ULP_FP16);
static_assert(fixy::recipe_family_of(kahan_fp16) == fixy::RecipeFamily::Kahan);
static_assert(fixy::admits(kahan_fp16, fixy::Tolerance::ULP_FP8, fixy::RecipeFamily::Kahan));
static_assert(!fixy::admits(kahan_fp16, fixy::Tolerance::BITEXACT, fixy::RecipeFamily::Kahan));
static_assert(!fixy::admits(kahan_fp16, fixy::Tolerance::ULP_FP16, fixy::RecipeFamily::Pairwise));
static_assert(fixy::admits(fixy::mint_recipe_spec(7, fixy::Tolerance::BITEXACT, fixy::RecipeFamily::Any),
                           fixy::Tolerance::ULP_FP32, fixy::RecipeFamily::Kahan),
              "The wildcard family at the strictest tier admits every request.");

}  // namespace

int main() {
    // The header's own cells hold at compile time; here every operation
    // runs with non-constant operands so the substrate's contract
    // predicates run under runtime semantics.
    volatile int raw = 7;
    const int seed = raw;

    auto pure = fixy::mint_band<fixy::det_safe::Pure<int>>(fixy::mint_det_safe_key(kTest), seed);
    if (pure.peek() != seed) {
        std::fprintf(stderr, "test_bands: mint_band<Pure<int>>(seed) lost its value\n");
        return 1;
    }
    if (fixy::tier_of(pure) != fixy::DetSafeTier_v::Pure) {
        std::fprintf(stderr, "test_bands: tier_of(Pure<int>) is not Pure\n");
        return 1;
    }

    auto philox = fixy::relax<fixy::DetSafeTier_v::PhiloxRng>(pure);
    if (philox.peek() != seed || fixy::tier_of(philox) != fixy::DetSafeTier_v::PhiloxRng) {
        std::fprintf(stderr, "test_bands: relax<PhiloxRng>(Pure) is wrong\n");
        return 1;
    }
    auto mono = fixy::relax<fixy::DetSafeTier_v::MonotonicClockRead>(std::move(philox));
    if (std::move(mono).consume() != seed) {
        std::fprintf(stderr, "test_bands: consume after two relax steps lost the value\n");
        return 1;
    }

    auto from_bottom = fixy::mint_band<fixy::cipher_tier::Hot<TwoWords>>(TwoWords{1, 2});
    auto weakened = from_bottom.weaken(fixy::cipher_tier::Hot<TwoWords>::lattice_type::top());
    if (!(weakened.peek() == TwoWords{1, 2})) {
        std::fprintf(stderr, "test_bands: weaken on the singleton changed the value\n");
        return 1;
    }

    auto fleet = fixy::mint_band<fixy::opaque_lifetime::PerFleet<MoveOnlyValue>>(fixy::mint_opaque_lifetime_key(kTest),
                                                                                 MoveOnlyValue{seed});
    auto request = fixy::relax<fixy::Lifetime_v::PER_REQUEST>(std::move(fleet));
    if (std::move(request).consume().v != seed) {
        std::fprintf(stderr, "test_bands: relax of a move-only fleet value lost it\n");
        return 1;
    }

    auto arena = fixy::mint_band<fixy::alloc_class::Arena<std::unique_ptr<int>>>(fixy::mint_alloc_class_key(kTest),
                                                                                 std::make_unique<int>(seed));
    if (*arena.peek() != seed) {
        std::fprintf(stderr, "test_bands: Arena<unique_ptr<int>> lost its value\n");
        return 1;
    }
    std::unique_ptr<int> released = std::move(arena).consume();
    if (*released != seed) {
        std::fprintf(stderr, "test_bands: consume of Arena<unique_ptr<int>> lost it\n");
        return 1;
    }

    // The one band over a partial order.  Relaxing down a trunk keeps the
    // value; the refusals across trunks are compile-time and live in
    // test/fixy/neg/neg_bands_*_cross_trunk.cpp, because an incomparable
    // move is not a runtime answer.
    auto device_wide = fixy::mint_band<fixy::scoped_fence::Gpu<int>>(seed);
    if (fixy::tier_of(device_wide) != fixy::MemoryScope_v::Gpu) {
        std::fprintf(stderr, "test_bands: tier_of(Gpu<int>) is not Gpu\n");
        return 1;
    }
    auto block = fixy::relax<fixy::MemoryScope_v::Cta>(device_wide);
    if (block.peek() != seed || fixy::tier_of(block) != fixy::MemoryScope_v::Cta) {
        std::fprintf(stderr, "test_bands: relax<Cta>(Gpu) is wrong\n");
        return 1;
    }
    // Both trunks reach the shared bottom, and neither reaches the other.
    auto outer_shareable = fixy::mint_band<fixy::scoped_fence::Outer<int>>(seed);
    auto inner_shareable = fixy::relax<fixy::MemoryScope_v::Inner>(std::move(outer_shareable));
    if (std::move(inner_shareable).consume() != seed) {
        std::fprintf(stderr, "test_bands: relax<Inner>(Outer) lost the value\n");
        return 1;
    }
    const bool device_covers_block = fixy::satisfies_v<decltype(device_wide), fixy::MemoryScope_v::Cta>;
    const bool device_covers_inner = fixy::satisfies_v<decltype(device_wide), fixy::MemoryScope_v::Inner>;
    if (!device_covers_block || device_covers_inner) {
        std::fprintf(stderr, "test_bands: scope admission crossed a trunk\n");
        return 1;
    }

    // The second partial order.  A portable value relaxes to one named
    // backend and then to None.  The refusals of a move up or across are
    // compile-time and live in test/fixy/neg/neg_bands_vendor_*.cpp.
    auto portable = fixy::mint_band<fixy::vendor::Portable<int>>(seed);
    auto on_cpu = fixy::relax<fixy::VendorBackend_v::CPU>(portable);
    if (on_cpu.peek() != seed || fixy::tier_of(on_cpu) != fixy::VendorBackend_v::CPU) {
        std::fprintf(stderr, "test_bands: relax<CPU>(Portable) is wrong\n");
        return 1;
    }
    auto unbound = fixy::relax<fixy::VendorBackend_v::None>(std::move(on_cpu));
    if (std::move(unbound).consume() != seed) {
        std::fprintf(stderr, "test_bands: relax<None>(CPU) lost the value\n");
        return 1;
    }
    const bool portable_covers_nv = fixy::satisfies_v<decltype(portable), fixy::VendorBackend_v::NV>;
    const bool nv_covers_amd = fixy::satisfies_v<fixy::vendor::Nv<int>, fixy::VendorBackend_v::AMD>;
    if (!portable_covers_nv || nv_covers_amd) {
        std::fprintf(stderr, "test_bands: vendor admission crossed two named backends\n");
        return 1;
    }

    auto hot = fixy::mint_band<fixy::residency_heat::Hot<MoveOnlyValue>>(MoveOnlyValue{seed});
    auto cold = fixy::relax<fixy::ResidencyHeatTag_v::Cold>(std::move(hot));
    if (std::move(cold).consume().v != seed) {
        std::fprintf(stderr, "test_bands: relax<Cold>(Hot) lost a move-only value\n");
        return 1;
    }

    volatile int raw_tier = 3;
    const auto tol = static_cast<fixy::Tolerance>(raw_tier);
    fixy::RecipeSpec<int> spec = fixy::mint_recipe_spec(seed, tol, fixy::RecipeFamily::Kahan);
    if (fixy::tolerance_of(spec) != fixy::Tolerance::ULP_FP16
        || !fixy::admits(spec, fixy::Tolerance::ULP_FP8, fixy::RecipeFamily::Kahan)) {
        std::fprintf(stderr, "test_bands: RecipeSpec admission is wrong at runtime\n");
        return 1;
    }
    if (::foundation::core::enum_name_text(fixy::tolerance_of(spec)) != "ULP_FP16") {
        std::fprintf(stderr, "test_bands: the reflected tolerance name is wrong\n");
        return 1;
    }

    auto blocked = fixy::mint_band<fixy::wait::Block<int>>(seed);
    auto warm = fixy::mint_band<fixy::cipher_tier::Warm<int>>(seed);
    auto fp32 = fixy::mint_band<fixy::numerical_tier::Fp32<int>>(seed);
    if (blocked.peek() + warm.peek() + fp32.peek() != 3 * seed) {
        std::fprintf(stderr, "test_bands: a band lost its value\n");
        return 1;
    }
    return 0;
}
