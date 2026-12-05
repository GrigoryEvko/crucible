#pragma once

// The inputs of the property tests of test/fuzz/property, on the Draw of
// fixy/check/Property.h.
//
// Each random_* function takes a Draw and gives a full Crucible value with
// bounded fields: a rank of at most 8, sizes from 1 to 1024, and only the
// enumerators of each enumeration.  Each value moves toward a simple value
// as the words of the Draw move toward zero, so the shrink of a failure
// gives a small input.  The same words give the same value.
//
//   holds_on_each(test, plan, name, count, generate, holds)
//                         the property that holds is true for each input
//                         that generate draws
//   random_word32(draw)   each value of 32 bits
//   next_enumerator(value)
//                         a second enumerator, for a field that must change
//   read_at_run_time(value)
//                         the value, read at run time

#include <crucible/MerkleDag.h>
#include <crucible/NumericalRecipe.h>
#include <crucible/Types.h>
#include <fixy/Bits.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Property.h>

#include <cstddef>
#include <cstdint>

namespace crucible::fuzz::prop {

using ::fixy::check::Draw;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;

// The property NAME of the plan: holds gives true for each input that
// generate draws.  The shrink gives the least input that fails, and the
// report names the site of the call.
template <typename Generate, typename Holds>
void holds_on_each(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan, ::fixy::TextView name, RunCount count,
                   Generate&& generate, Holds&& holds,
                   ::foundation::core::Site site = ::foundation::core::Site{}) noexcept {
    ::fixy::check::property(
        test, plan, name, count,
        [&generate, &holds](Draw& draw) noexcept -> bool {
            auto const input = generate(draw);
            return holds(input);
        },
        site);
}

// The enumerator after value in the ascending order of the values, or the
// first enumerator after the last one: a value of E other than value when E
// has two enumerators or more.  A property that needs a second value of a
// field takes it here, so it makes no value that names no enumerator.
// Linear in the enumerators.
template <::fixy::Enumerated E>
[[nodiscard]] constexpr E next_enumerator(E value) noexcept {
    bool is_past = false;
    for (std::size_t index = 0; ::fixy::enum_at<E>(index).is_some(); ++index) {
        E const at = ::fixy::enum_at<E>(index).expect("the loop test holds the index below the count");
        if (is_past) return at;
        is_past = at == value;
    }
    return ::fixy::enum_at<E>(0).expect("an enumeration with enumerators has a first one");
}

// The value at the reference, read at run time.  The function is noipa, so
// the caller does not know that the result is the argument.  The optimizer
// then folds no check on the result at compile time, and it merges no two
// calls of one function on two results.
template <class T>
[[gnu::noipa, nodiscard]] T const& read_at_run_time(T const& value CRUCIBLE_LIFETIMEBOUND) noexcept {
    return value;
}
template <class T>
void read_at_run_time(T const&&) = delete("the reference names the value, and a temporary ends with the full "
                                          "expression");

// Each value of 32 bits.  The word zero gives 0.
[[nodiscard]] inline std::uint32_t random_word32(Draw& draw) noexcept {
    return draw.integer<std::uint32_t>(0, ::fixy::max_of<std::uint32_t>);
}

// A scalar type of the set that matters most to ML, with no Undefined, so
// the byte 0 of the sentinel does not come up.  The word zero gives Float.
[[nodiscard]] inline ScalarType random_scalar_type(Draw& draw) noexcept {
    static constexpr ::fixy::FixedArray<ScalarType, 10> kPool{
        ScalarType::Float,  ScalarType::Half, ScalarType::BFloat16, ScalarType::Float8_e4m3fn, ScalarType::Float8_e5m2,
        ScalarType::Double, ScalarType::Int,  ScalarType::Long,     ScalarType::Bool,          ScalarType::Byte,
    };
    return kPool.at(::fixy::Index<kPool.size()>::check(draw.integer<std::size_t>(0, kPool.size() - 1))
                        .expect("a draw below the count of the pool is an index of the pool"));
}

// A recipe of each mix of its eight fields, about 12 million recipes.  Most
// mixes mean nothing, such as a scale policy of PER_BLOCK_MX with a type that
// is no FP8, but the hash and the intern of the pool must take each of them
// with no crash and no collision.  The hash field stays zero: the caller
// calls hashed() or compute_recipe_hash.
[[nodiscard]] inline NumericalRecipe random_recipe(Draw& draw) noexcept {
    NumericalRecipe r{};
    r.accum_dtype = random_scalar_type(draw);
    r.out_dtype = random_scalar_type(draw);
    r.reduction_algo = draw.enumerator<ReductionAlgo>();
    r.rounding = draw.enumerator<::foundation::core::RoundingMode>();
    r.scale_policy = draw.enumerator<ScalePolicy>();
    r.softmax = draw.enumerator<SoftmaxRecurrence>();
    r.determinism = draw.enumerator<ReductionDeterminism>();
    r.flags = ::fixy::Bits<RecipeFlags>::from_raw(draw.integer<std::uint8_t>(0, 0xFF));
    return r;
}

// A feedback edge with small indexes: a real loop has few feedback paths.
[[nodiscard]] inline FeedbackEdge random_feedback_edge(Draw& draw) noexcept {
    FeedbackEdge e{};
    e.output_idx = draw.integer<std::uint16_t>(0, 63);
    e.input_idx = draw.integer<std::uint16_t>(0, 63);
    return e;
}

[[nodiscard]] inline LoopTermKind random_loop_term_kind(Draw& draw) noexcept { return draw.enumerator<LoopTermKind>(); }

// A tensor descriptor of rank 0 to 8, with sizes from 1 to 1024, as real
// shapes have, and strides over the full range of TensorDim, so the Refined
// contract of TensorDim admits each value.  The data pointer stays null: the
// properties hash the metadata and read no data.
[[nodiscard]] inline TensorMeta random_tensor_meta(Draw& draw) noexcept {
    std::uint8_t const ndim = draw.integer<std::uint8_t>(0, 8);
    ::fixy::FixedArray<TensorDim, kMaxTensorNDim> sizes = zero_tensor_dims();
    ::fixy::FixedArray<TensorDim, kMaxTensorNDim> strides = zero_tensor_dims();
    for (std::uint8_t d = 0; d < ndim; ++d) {
        TensorDimArray::LaneIndex const lane = TensorDimArray::LaneIndex::check(d).expect("the rank is at most 8");
        sizes.set(lane, tensor_dim(draw.integer<std::int64_t>(1, 1024)));
        strides.set(lane, tensor_dim(draw.integer<std::int64_t>(0, kMaxTensorDimExtent)));
    }
    TensorMeta m{};
    m.set_shape(mint_tensor_shape(TensorSizes{sizes.view().window(0, ndim).expect("the rank is at most 8")},
                                  TensorStrides{strides.view().window(0, ndim).expect("the rank is at most 8")})
                    .expect("two counts of one rank make a shape"));
    m.dtype = random_scalar_type(draw);
    // The device types map to the ordinals of c10, and the draw takes the
    // common set.
    static constexpr ::fixy::FixedArray<DeviceType, 4> kDevices{
        DeviceType::CPU,
        DeviceType::CUDA,
        DeviceType::MPS,
        DeviceType::Meta,
    };
    m.device_type = kDevices.at(::fixy::Index<kDevices.size()>::check(draw.integer<std::size_t>(0, 3))
                                    .expect("a draw below 4 is an index of the four devices"));
    m.device_idx = draw.integer<std::int8_t>(0, 7);
    return m;
}

}  // namespace crucible::fuzz::prop
