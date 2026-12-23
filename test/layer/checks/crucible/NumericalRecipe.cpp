// The compile-time checks of crucible/NumericalRecipe.h.

#include <crucible/NumericalRecipe.h>

#include <fixy/Core.h>
#include <foundation/core/Array.h>
#include <foundation/reflect/EnumPins.h>

#include <cstdint>
#include <type_traits>

namespace crucible {

static_assert(sizeof(NumericalRecipe) == 16, "NumericalRecipe must stay 16 bytes: both the intern table and the "
                                             "kernel nodes that point at it depend on the layout");
CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE(NumericalRecipe);

namespace {

// The sixteen bytes of a recipe image, as two words.  The low word holds the
// eight semantic bytes in the order of the packed word of compute_recipe_hash.
struct RecipeImage {
    std::uint64_t low = 0;
    std::uint64_t high = 0;
};

constexpr std::uint64_t kSentinel = RecipeHash::sentinel().raw();

// A finalizer result of 0 or of the sentinel takes the finalizer result of
// its XOR with the salt, the stand-in word.
constexpr std::uint64_t kZeroStandIn = 0 ^ detail_recipe::kReservedSalt;
constexpr std::uint64_t kSentinelStandIn = kSentinel ^ detail_recipe::kReservedSalt;

// The finalizer maps the zero word to 0, and the zero word is a recipe.  So
// compute_recipe_hash cannot give the finalizer result of each word.
static_assert(::fixy::decode<NumericalRecipe>(RecipeImage{}).is_some(),
              "the image whose bytes are zero decodes to a recipe, and the finalizer maps it to 0");

// No recipe packs to a stand-in word, so no recipe has the hash of a stand-in.
static_assert(::fixy::decode<NumericalRecipe>(RecipeImage{.low = kZeroStandIn}).is_none(),
              "a recipe packs to the stand-in word of the result 0, and two recipes share a hash");
static_assert(::fixy::decode<NumericalRecipe>(RecipeImage{.low = kSentinelStandIn}).is_none(),
              "a recipe packs to the stand-in word of the sentinel, and two recipes share a hash");

// The hash of a stand-in is not a reserved value.
static_assert(::foundation::reflect::fmix64(kZeroStandIn) != 0
                  && ::foundation::reflect::fmix64(kZeroStandIn) != kSentinel,
              "the hash of the stand-in of the result 0 is a reserved value");
static_assert(::foundation::reflect::fmix64(kSentinelStandIn) != 0
                  && ::foundation::reflect::fmix64(kSentinelStandIn) != kSentinel,
              "the hash of the stand-in of the sentinel is a reserved value");

// The low byte of the packed word of a policy is its determinism tier, at most
// 3.  The finalizer gives 0 only for the packed word kNumericsSalt, and the
// stand-in of the result 0 has the hash of a policy only for the packed word
// kNumericsSalt ^ kReservedSalt.  The low byte of each of the two words is
// above 3, so no policy reaches either case.  The mint of the hash refuses the
// sentinel.
static_assert((detail_recipe::kNumericsSalt & 0xFF) > 3
                  && ((detail_recipe::kNumericsSalt ^ detail_recipe::kReservedSalt) & 0xFF) > 3,
              "a policy packs to a reserved word of the numerics hash");

// A fold takes no zero hash and no marker, of either kind of hash.
static_assert(!foldable_hash(RecipeHash{}) && !foldable_hash(RecipeHash::sentinel()));
static_assert(!foldable_hash(NumericsHash{}) && !foldable_hash(NumericsHash::sentinel()));
static_assert(foldable_hash(RecipeHash{1}) && foldable_hash(NumericsHash{kSentinel - 1}));

// The two mints give the refined hashes, so no caller folds a bare hash.
static_assert(std::is_same_v<decltype(compute_recipe_hash(NumericalRecipe{})), FoldableRecipeHash>);
static_assert(std::is_same_v<decltype(compute_numerics_hash(NumericsPolicy{}, EagerNumerics{})), FoldableNumericsHash>);

// The constant of the default numerics is the hash of the default policy.
static_assert(kDefaultNumerics == compute_numerics_hash(NumericsPolicy{}, EagerNumerics{}));

// Each field of a policy and the eager word move the hash.
static_assert(compute_numerics_hash(NumericsPolicy{.determinism = ReductionDeterminism::BITEXACT_STRICT},
                                    EagerNumerics{})
              != kDefaultNumerics);
static_assert(compute_numerics_hash(NumericsPolicy{.accum_16bit = ScalarType::BFloat16}, EagerNumerics{})
              != kDefaultNumerics);
static_assert(compute_numerics_hash(NumericsPolicy{.accum_8bit = ScalarType::Half}, EagerNumerics{})
              != kDefaultNumerics);
static_assert(compute_numerics_hash(NumericsPolicy{}, EagerNumerics{}.with_mode(::foundation::core::kFpModeFlushToZero))
              != kDefaultNumerics);
static_assert(compute_numerics_hash(NumericsPolicy{},
                                    EagerNumerics{}.with<eager::OneDnnConvolution>(EagerPrecision::BF16))
              != kDefaultNumerics);

// The eager word is one word of the C interface.
static_assert(sizeof(EagerNumerics) == sizeof(std::uint32_t));
CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE(EagerNumerics);

// The mode of the base gives no bit of an eager word.  A flush of the results
// alone and a flush of the inputs alone change the bits of an op in different
// ways, so they give two words.
static_assert(EagerNumerics{}.with_mode(::foundation::core::kFpModeIeee) == EagerNumerics{});
static_assert(EagerNumerics{}.with_mode({.ftz = ::foundation::core::FpFtz::FlushToZero})
              != EagerNumerics{}.with_mode({.denormal_input = ::foundation::core::FpDenormalInput::DenormalsAreZero}));

// An enum of four values fills two bits.  An enum whose values leave a bit
// pattern with no name gets no field.
static_assert(eager::field_width_of<EagerPrecision>() == 2 && eager::field_width_of<EagerSwitch>() == 1);
static_assert(!eager::FillsItsField<ScalePolicy> && !eager::FillsItsField<std::uint32_t>);

// The recipe hash and the numerics hash fold the values of these enums, so
// each value is a format.  A value pin holds each value and lets a rename
// pass.
namespace fr = ::foundation::reflect;
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<ReductionAlgo>, 4>{
    {ReductionAlgo::PAIRWISE, 0},
    {ReductionAlgo::LINEAR, 1},
    {ReductionAlgo::KAHAN, 2},
    {ReductionAlgo::BLOCK_STABLE, 3}}));
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<ScalePolicy>, 6>{
    {ScalePolicy::NONE, 0},
    {ScalePolicy::PER_TENSOR_POST, 1},
    {ScalePolicy::PER_TENSOR_PRE, 2},
    {ScalePolicy::PER_BLOCK_MX, 3},
    {ScalePolicy::PER_BLOCK_NVFP4, 4},
    {ScalePolicy::PER_CHANNEL, 5}}));
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<SoftmaxRecurrence>, 4>{
    {SoftmaxRecurrence::NAIVE, 0},
    {SoftmaxRecurrence::ONLINE_LSE, 1},
    {SoftmaxRecurrence::FLASH2, 2},
    {SoftmaxRecurrence::FLASH3, 3}}));
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<ReductionDeterminism>, 4>{
    {ReductionDeterminism::UNORDERED, 0},
    {ReductionDeterminism::ORDERED, 1},
    {ReductionDeterminism::BITEXACT_TC, 2},
    {ReductionDeterminism::BITEXACT_STRICT, 3}}));
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<EagerPrecision>, 4>{
    {EagerPrecision::FULL, 0}, {EagerPrecision::TF32, 1}, {EagerPrecision::BF16, 2}, {EagerPrecision::BF16X9, 3}}));
static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<EagerSwitch>, 2>{
    {EagerSwitch::OFF, 0}, {EagerSwitch::ON, 1}}));

}  // namespace

}  // namespace crucible
