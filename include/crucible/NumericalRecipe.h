#pragma once

// A recipe pins every algorithmic choice a backend is allowed to make. One
// kernel compiled against one recipe therefore agrees with itself across
// chips, to within the tolerance the recipe's determinism tier declares.

#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Refined.h>
#include <foundation/Brand.h>
#include <foundation/Platform.h>
#include <foundation/core/FpMode.h>
#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/Mix.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

// The values of the four enums below are folded into the recipe hash and
// the numerics hash of each region, so each value is written out, and a
// value pin in the check file of this header holds it.  A new enumerator
// takes the next free value.

// The shape of the accumulator's walk across the reduction axis.
enum class ReductionAlgo : uint8_t {
    PAIRWISE = 0,  // pairwise tree
    LINEAR = 1,  // sequential left fold
    KAHAN = 2,  // compensated summation
    BLOCK_STABLE = 3,  // block tree, for formats carrying an explicit per-block scale
};

// The policy belongs in the recipe because it decides where in the
// accumulator pipeline the scale is applied, and that changes the result.
enum class ScalePolicy : uint8_t {
    NONE = 0,
    PER_TENSOR_POST = 1,  // one scalar scale on the final output
    PER_TENSOR_PRE = 2,  // one scalar scale on the inputs, before the multiply
    PER_BLOCK_MX = 3,  // one scale per 32-element block
    PER_BLOCK_NVFP4 = 4,  // one scale per 16-element block
    PER_CHANNEL = 5,  // one scale per output channel
};

// Each variant rounds its intermediates differently, so the bit patterns
// differ at reduced precision. The recipe names the one a backend must
// realize rather than leaving the choice to the backend.
enum class SoftmaxRecurrence : uint8_t {
    NAIVE = 0,  // two passes: subtract the max, exponentiate, normalize
    ONLINE_LSE = 1,  // single-pass log-sum-exp
    FLASH2 = 2,
    FLASH3 = 3,  // warp-specialized
};

// The ladder is ordered. Each tier is at least as deterministic as the one
// before it and costs more.
//
//   UNORDERED        no guarantee at all
//   ORDERED          reduction topology pinned to a canonical index order,
//                    tile shapes free, and a few units in the last place
//   BITEXACT_TC      short tensor-core fragments with a pinned outer scalar
//                    reduction, and at most one unit in the last place.  The
//                    bound holds only for exact fragments: integer MMA, FP64
//                    or FP32 MMA, or inputs split so that each product is
//                    exact.  FP16 and BF16 fragments give different bits on
//                    different vendors and generations, so a recipe of such
//                    fragments is UNORDERED
//   BITEXACT_STRICT  a scalar fused-multiply-add chain throughout, with no
//                    tensor cores, and byte-identical across architectures
enum class ReductionDeterminism : uint8_t {
    UNORDERED = 0,
    ORDERED = 1,
    BITEXACT_TC = 2,
    BITEXACT_STRICT = 3,
};

// The recipe hash folds the whole flags byte, so the four unused bits must
// stay zero in existing recipes or their hashes move. A new flag takes the
// next free bit and leaves the assigned ones alone.
//
//   FLUSH_TO_ZERO          clamp denormals to zero in the accumulator, which
//                          some tensor-core units cannot represent
//   SPLIT_K_ATOMIC_OK      a reduction split across blocks may use atomic
//                          adds, which no bit-exact tier permits
//   ALLOW_DENORMAL         accept denormal inputs instead of requiring the
//                          caller to clamp them
//   ATTN_MASK_ADD_IN_FP32  add the attention mask at full precision even when
//                          the accumulator is narrower, which is what keeps
//                          the masked region from underflowing
enum class RecipeFlags : uint8_t {
    FLUSH_TO_ZERO = 1 << 0,
    SPLIT_K_ATOMIC_OK = 1 << 1,
    ALLOW_DENORMAL = 1 << 2,
    ATTN_MASK_ADD_IN_FP32 = 1 << 3,
};

struct alignas(16) NumericalRecipe {
    ScalarType accum_dtype = ScalarType::Float;
    ScalarType out_dtype = ScalarType::Undefined;
    ReductionAlgo reduction_algo = ReductionAlgo::PAIRWISE;
    // The IEEE 754 rounding direction, in the FP mode vocabulary of the core.
    ::foundation::core::RoundingMode rounding = ::foundation::core::RoundingMode::RN;
    ScalePolicy scale_policy = ScalePolicy::NONE;
    SoftmaxRecurrence softmax = SoftmaxRecurrence::ONLINE_LSE;
    ReductionDeterminism determinism = ReductionDeterminism::ORDERED;
    ::fixy::Bits<RecipeFlags> flags{};
    // Filled in when the recipe is interned, not at construction.
    RecipeHash hash;
};

// The hash covers the eight semantic bytes and excludes the hash field
// itself. Excluding it is what makes the operation idempotent: a recipe read
// back from disk with its hash already set rehashes to the same value.
//
// The packed word carries no pointer and no address, so the result is the
// same in every process and on every machine.
//
// A reflective per-member fold is the obvious alternative and loses twice.
// The eight bytes pack exactly into one word, so a single finalizer already
// gives full avalanche over the whole identity, and a fold over reflected
// members would include the hash field and break idempotence.

namespace detail_recipe {
// ScalarType::Undefined is -1. Casting it straight to uint64_t sign-extends
// and overwrites every other field in the packed word. Reinterpreting the one
// byte first keeps the value at 0xFF.
template <typename E>
[[nodiscard, gnu::pure]] constexpr uint8_t enum_byte(E e) noexcept {
    static_assert(sizeof(E) == 1, "enum_byte expects a one-byte scoped enum; a wider enum field needs a wider "
                                  "hash fold");
    return ::fixy::bit_cast<uint8_t>(e);
}

// The finalizer is a bijection, and it maps the zero word to zero.  The recipe
// whose eight bytes are zero then gets the hash 0, which is the hash of a
// recipe that no pool interned.  One other word gets UINT64_MAX, the sentinel.
// A finalizer result of 0 or UINT64_MAX takes the finalizer result of its XOR
// with this salt.  The accumulator byte of the salt and of its complement names
// no ScalarType.  No recipe then packs to either word, and no two recipes share
// a hash.  The check file of this header does a check of these facts.
inline constexpr uint64_t kReservedSalt = 0x5245434950454944ULL;  // "RECIPEID"

// The eight fields of the word of a recipe, one byte each from bit 0.
struct AccumDtypeField final {};
struct OutDtypeField final {};
struct ReductionField final {};
struct RoundingField final {};
struct ScalePolicyField final {};
struct SoftmaxField final {};
struct DeterminismField final {};
struct RecipeFlagsField final {};

using RecipeWord =
    ::fixy::PackedWord<uint64_t, ::fixy::BitField<AccumDtypeField, 8>, ::fixy::BitField<OutDtypeField, 8>,
                       ::fixy::BitField<ReductionField, 8>, ::fixy::BitField<RoundingField, 8>,
                       ::fixy::BitField<ScalePolicyField, 8>, ::fixy::BitField<SoftmaxField, 8>,
                       ::fixy::BitField<DeterminismField, 8>, ::fixy::BitField<RecipeFlagsField, 8>>;
}  // namespace detail_recipe

// A hash that the fold of a content hash takes: not zero and not the
// end-of-region marker.  Zero is the hash of no recipe and of no policy, and
// the marker is reserved, so a fold of either value gives the hash of a
// different region.  compute_recipe_hash and compute_numerics_hash are the two
// doors that make such a hash, and each fold door of crucible/MerkleDag.h
// takes one.  So a fold tests no hash again.
struct IsFoldableHash {
    template <class Hash>
        requires requires(Hash const& hash) {
            { hash.raw() } -> std::same_as<uint64_t>;
            { hash.is_sentinel() } -> std::same_as<bool>;
        }
    constexpr bool operator()(Hash const& hash) const noexcept {
        return hash.raw() != 0 && !hash.is_sentinel();
    }
};

inline constexpr IsFoldableHash foldable_hash{};

// The hash of a recipe that a fold takes, and the hash of the numerics of a
// run that a fold takes.
using FoldableRecipeHash = ::fixy::Refined<foldable_hash, RecipeHash>;
using FoldableNumericsHash = ::fixy::Refined<foldable_hash, NumericsHash>;

// The salt keeps the packed word of each recipe off zero and off the marker
// (the check file of this header), so the checked mint of the result is the
// one test of the hash.
[[nodiscard, gnu::pure]] constexpr FoldableRecipeHash compute_recipe_hash(const NumericalRecipe& r) noexcept {
    using detail_recipe::enum_byte;
    namespace field = detail_recipe;
    const uint64_t packed = detail_recipe::RecipeWord{}
                                .with_fitting<field::AccumDtypeField>(enum_byte(r.accum_dtype))
                                .with_fitting<field::OutDtypeField>(enum_byte(r.out_dtype))
                                .with_fitting<field::ReductionField>(enum_byte(r.reduction_algo))
                                .with_fitting<field::RoundingField>(enum_byte(r.rounding))
                                .with_fitting<field::ScalePolicyField>(enum_byte(r.scale_policy))
                                .with_fitting<field::SoftmaxField>(enum_byte(r.softmax))
                                .with_fitting<field::DeterminismField>(enum_byte(r.determinism))
                                .with_fitting<field::RecipeFlagsField>(r.flags.raw())
                                .bits();
    const uint64_t mixed = ::foundation::reflect::fmix64(packed);
    const bool is_reserved = mixed == 0 || mixed == RecipeHash::sentinel().raw();
    return ::fixy::mint_refined<foldable_hash>(
        RecipeHash{is_reserved ? ::foundation::reflect::fmix64(mixed ^ detail_recipe::kReservedSalt) : mixed});
}

[[nodiscard, gnu::pure]] constexpr NumericalRecipe hashed(NumericalRecipe r) noexcept {
    r.hash = compute_recipe_hash(r).value();
    return r;
}

// The numerics policy of a run: the part of the numerics that the ops of a
// region do not show.  The content hash of a region already folds the dtype
// and the device of each tensor, so the policy holds only the choices that a
// kernel of Crucible makes past them: the determinism tier, the accumulator
// of each class of narrow float, and the flags.  One region can hold ops of
// different dtypes, such as bf16 activations and f32 master weights, so the
// policy is a value of the run and not a recipe of one op.  The recipe of
// one op is the policy, the dtype and the device together, and the compile of
// a kernel derives it.
struct NumericsPolicy {
    ReductionDeterminism determinism = ReductionDeterminism::ORDERED;
    // The accumulator of Half and BFloat16.
    ScalarType accum_16bit = ScalarType::Float;
    // The accumulator of the fp8 formats.
    ScalarType accum_8bit = ScalarType::Float;
    ::fixy::Bits<RecipeFlags> flags{};

    [[nodiscard]] friend constexpr bool operator==(NumericsPolicy const&, NumericsPolicy const&) noexcept = default;
};

// The precision of the products and the sums inside a float32 op of the front
// end.  The front end gives one to each pair of a backend and a kind of op.
enum class EagerPrecision : uint8_t {
    FULL = 0,  // float32
    TF32 = 1,  // the 19 bits of a tensor core
    BF16 = 2,
    BF16X9 = 3,  // nine bf16 products for each float32 product
};

// If the user permits or asks for one mode of the ops of the front end.
enum class EagerSwitch : uint8_t {
    OFF = 0,
    ON = 1,
};

// The numerics that a user of the front end asks for.  Each tag names one
// setting, and value_type is the type of its value.
namespace eager {
// The precision of each kind of op on a GPU, and in oneDNN.
struct CudaMatmul final {
    using value_type = EagerPrecision;
};
struct CudaConvolution final {
    using value_type = EagerPrecision;
};
struct CudaRecurrent final {
    using value_type = EagerPrecision;
};
struct OneDnnMatmul final {
    using value_type = EagerPrecision;
};
struct OneDnnConvolution final {
    using value_type = EagerPrecision;
};
struct OneDnnRecurrent final {
    using value_type = EagerPrecision;
};
// If a float16 dot product of the CPU can add in float16.
struct HalfAccumulator final {
    using value_type = EagerSwitch;
};
// If an op that has a deterministic algorithm uses it.
struct DeterministicAlgorithms final {
    using value_type = EagerSwitch;
};
// The floating-point mode of the thread (foundation/core/FpMode.h).
struct FlushResults final {
    using value_type = ::foundation::core::FpFtz;
};
struct FlushInputs final {
    using value_type = ::foundation::core::FpDenormalInput;
};
struct Rounding final {
    using value_type = ::foundation::core::RoundingMode;
};

// An enum whose values fill a field of a word, so each bit pattern of the field
// is a value: a dense enum whose count of enumerators is a power of two.
template <class Value>
concept FillsItsField =
    ::foundation::reflect::DenseEnum<Value> && ::fixy::popcount(::foundation::reflect::enum_count<Value>) == 1;

// The count of the bits of the field of a value.
template <FillsItsField Value>
[[nodiscard]] consteval std::size_t field_width_of() {
    return ::fixy::narrow<std::size_t>(::fixy::bit_width(::foundation::reflect::enum_count<Value> - 1))
        .expect("a width is not negative");
}

// The field of a setting in the word.
template <class Setting>
using Field = ::fixy::BitField<Setting, field_width_of<typename Setting::value_type>()>;

// The word of the settings.  Its fields are the one list of the settings.  Each
// bit pattern of a field is a value of its setting, so a word names a request
// when no bit stands above the last field.
using Word =
    ::fixy::PackedWord<uint32_t, Field<CudaMatmul>, Field<CudaConvolution>, Field<CudaRecurrent>, Field<OneDnnMatmul>,
                       Field<OneDnnConvolution>, Field<OneDnnRecurrent>, Field<HalfAccumulator>,
                       Field<DeterministicAlgorithms>, Field<FlushResults>, Field<FlushInputs>, Field<Rounding>>;
}  // namespace eager

// The numerics that a user of the front end asks for, in one word.  The front
// end reads it at the attach and at each region entry.  The word folds into the
// hash of each region beside the policy, so a region records under the numerics
// that its user asked for.
//
// What the word holds
//   The hash of a region is its key in the store, and a region keeps its key on
//   each host and for each count of threads.  So the word holds what the user
//   asks for: a precision, a mode of the floats, a deterministic algorithm.  It
//   does not hold how a host computes that: the count of the threads, or the
//   library that the front end selects for an op.  These can change the bits of
//   an eager op too, but they are no part of the request.
class EagerNumerics final {
public:
    // Each setting at its value 0.
    constexpr EagerNumerics() noexcept = default;

    constexpr explicit EagerNumerics(eager::Word word) noexcept : word_{word} {}

    [[nodiscard]] constexpr uint32_t bits() const noexcept { return word_.bits(); }

    // The same word with one setting at a value.  The type of the value gives
    // the width of the field, so no bit of the value goes.
    template <class Setting>
    [[nodiscard]] constexpr EagerNumerics with(typename Setting::value_type value) const noexcept {
        return EagerNumerics{word_.template with_low_bits<Setting>(std::to_underlying(value))};
    }

    // The same word with the three settings of a floating-point mode.
    [[nodiscard]] constexpr EagerNumerics with_mode(::foundation::core::FpMode mode) const noexcept {
        return with<eager::FlushResults>(mode.ftz)
            .with<eager::FlushInputs>(mode.denormal_input)
            .with<eager::Rounding>(mode.rounding);
    }

    [[nodiscard]] friend constexpr bool operator==(EagerNumerics, EagerNumerics) noexcept = default;

private:
    eager::Word word_{};
};

// The numerics of the word of a C caller, or no value when the word holds a bit
// that no setting names.
[[nodiscard]] constexpr ::fixy::Option<EagerNumerics> decode_eager_word(uint32_t bits) noexcept {
    using Decoded = ::fixy::Option<EagerNumerics>;
    return eager::Word::from_bits(bits).match(
        [](eager::Word word) noexcept { return Decoded::some(EagerNumerics{word}); },
        [] noexcept { return Decoded{::fixy::none}; });
}

namespace detail_recipe {
// The salt of the hash of a numerics policy, so the word of a policy and the
// word of a recipe of the same bytes give two hashes.
inline constexpr uint64_t kNumericsSalt = 0x4E554D4552494353ULL;  // "NUMERICS"

// The fields of the word of a numerics policy: four bytes from bit 0, and the
// eager word in the high 32 bits.
struct PolicyDeterminismField final {};
struct Accum16Field final {};
struct Accum8Field final {};
struct PolicyFlagsField final {};
struct EagerField final {};

using PolicyWord = ::fixy::PackedWord<uint64_t, ::fixy::BitField<PolicyDeterminismField, 8>,
                                      ::fixy::BitField<Accum16Field, 8>, ::fixy::BitField<Accum8Field, 8>,
                                      ::fixy::BitField<PolicyFlagsField, 8>, ::fixy::BitField<EagerField, 32>>;
}  // namespace detail_recipe

// The hash of the policy and the eager word.  The four bytes of the policy and
// the 32 bits of the word pack into one word, and the finalizer of a recipe
// mixes it.  The result is never 0 and never the sentinel, so a region with a
// policy never has the hash of a region with none.  The checked mint of the
// result is the one test of that fact.  The packed word holds no address, so
// the hash is the same in each process.
[[nodiscard, gnu::pure]] constexpr FoldableNumericsHash compute_numerics_hash(const NumericsPolicy& policy,
                                                                              EagerNumerics eager) noexcept {
    using detail_recipe::enum_byte;
    namespace field = detail_recipe;
    const uint64_t packed = detail_recipe::PolicyWord{}
                                .with_fitting<field::PolicyDeterminismField>(enum_byte(policy.determinism))
                                .with_fitting<field::Accum16Field>(enum_byte(policy.accum_16bit))
                                .with_fitting<field::Accum8Field>(enum_byte(policy.accum_8bit))
                                .with_fitting<field::PolicyFlagsField>(policy.flags.raw())
                                .with_fitting<field::EagerField>(eager.bits())
                                .bits();
    const uint64_t mixed = ::foundation::reflect::fmix64(packed ^ detail_recipe::kNumericsSalt);
    const bool is_reserved = mixed == 0 || mixed == NumericsHash::sentinel().raw();
    return ::fixy::mint_refined<foldable_hash>(
        NumericsHash{is_reserved ? ::foundation::reflect::fmix64(mixed ^ detail_recipe::kReservedSalt) : mixed});
}

// The numerics of the default policy and of the eager word with no bit set.
// A pipeline holds them until its start gives the numerics of its run.
inline constexpr FoldableNumericsHash kDefaultNumerics = compute_numerics_hash(NumericsPolicy{}, EagerNumerics{});

// Only BITEXACT_STRICT promises the same bytes on each vendor.  BITEXACT_TC
// holds only for exact fragments, and a recipe does not record the fragment
// kind.  Thus a BITEXACT_TC recipe is not bit-exact here.
[[nodiscard, gnu::pure]] constexpr bool is_bitexact(ReductionDeterminism d) noexcept {
    return d == ReductionDeterminism::BITEXACT_STRICT;
}

[[nodiscard, gnu::pure]] constexpr bool permits_tensor_cores(ReductionDeterminism d) noexcept {
    // Only the strictest tier bans them outright. BITEXACT_TC still permits
    // them, but constrains the fragment length and the outer reduction order.
    return d != ReductionDeterminism::BITEXACT_STRICT;
}

[[nodiscard, gnu::pure]] constexpr bool allows_block_scaled_formats(ReductionDeterminism d) noexcept {
    // Vendors apply a block scale at different points, and the divergence
    // that causes is larger than a bit-exact tier admits. ORDERED is the
    // strongest tier a per-block scale policy can reach.
    return d == ReductionDeterminism::UNORDERED || d == ReductionDeterminism::ORDERED;
}

// The family tag of each arena that holds the recipes of a pool
// (crucible/RecipePool.h).  No product class owns such an arena, and a test
// makes its own, so the tag is no member tag.  Two arenas of the family share
// the brand, so a Ref of one fits a field that names the other.  That instance
// identity needs a run-time id, or a pool type that takes the brand of its
// own arena.
struct[[= ::foundation::brand::arena_family_brand{}]] RecipeArena final {};

// A recipe that a pool interned, with the brand of the arena of the pool.
using RecipeRef = ::fixy::Ref<NumericalRecipe const, RecipeArena>;

}  // namespace crucible
