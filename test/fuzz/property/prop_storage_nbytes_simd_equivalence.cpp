// ═══════════════════════════════════════════════════════════════════
// prop_storage_nbytes_simd_equivalence — randomized oracle for the SIMD path
//
// Property:
//   For every TensorMeta drawn at random, the SIMD path
//   compute_storage_nbytes_simd produces the IDENTICAL uint64_t
//   to compute_storage_nbytes_scalar.
//
// What this catches that the unit test doesn't:
//
//   * Adversarial inputs the unit test forgot.  100k iterations
//     across the input space catches edge cases (e.g.,
//     specifically-tuned negative strides that make max-min
//     subtraction overflow, ndim transitions across the 4-lane
//     and 8-lane boundaries, sizes that make pre-screen exactly
//     reach INT64_MAX, etc.).
//   * Compiler reorderings that perturb the SIMD multiply or
//     pre-screen reduce_max.
//   * Future GCC/libstdc++ updates that change std::simd's
//     reduce_max behavior or select semantics — would surface as
//     CI red the moment new code lands.
//
// ─── How it works ───────────────────────────────────────────────────
//
// Each iteration draws a random TensorMeta with parameters that
// span the algorithmic space:
//   * ndim in [0, 8]
//   * a kind for each size (SizeKind): one, a common size, up to
//     2^40, or near the largest extent of a dimension
//   * a kind for each stride (StrideKind): narrow, common, below
//     zero, up to 2^40 on each side, or near the largest extent
//   * a size of zero at a drawn position, in one descriptor of four
//   * eight common dtypes
//
// Compares scalar vs SIMD bit-for-bit.  Failure prints the
// triggering input + both return values for trivial reproduction.
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/StorageNbytes.h>
#include <crucible/TensorMeta.h>
#include <crucible/Types.h>

#include <cstddef>
#include <cstdint>

namespace {

using ::crucible::fuzz::prop::Draw;

// The kinds of a drawn size of one or more.
enum class SizeKind : std::uint8_t {
    one,  // the dimension adds no extent
    common,  // the sizes of real shapes
    wide,  // up to 2^40, so a product with a wide stride overflows
    largest,  // the largest extent of a dimension, or some less
};

// The kinds of a drawn stride.
enum class StrideKind : std::uint8_t {
    narrow,  // zero to 16, so the extent of the largest size comes near 2^63
    common,  // the strides of real shapes
    reversed,  // a common stride below zero
    wide,  // up to 2^40 on each side of zero
    largest,  // the largest extent of a dimension, or some less
};

// A size of one kind, each kind as often as the others.
[[nodiscard]] std::int64_t draw_size(Draw& draw) noexcept {
    switch (draw.enumerator<SizeKind>()) {
        case SizeKind::one:
            return 1;
        case SizeKind::common:
            return draw.integer<std::int64_t>(2, 1024);
        case SizeKind::wide:
            return draw.integer<std::int64_t>(1, std::int64_t{1} << 40);
        case SizeKind::largest:
            return crucible::kMaxTensorDimExtent - draw.integer<std::int64_t>(0, 16);
        default:
            ::fixy::unreachable();
    }
}

// A stride of one kind, each kind as often as the others.
[[nodiscard]] std::int64_t draw_stride(Draw& draw) noexcept {
    switch (draw.enumerator<StrideKind>()) {
        case StrideKind::narrow:
            return draw.integer<std::int64_t>(0, 16);
        case StrideKind::common:
            return draw.integer<std::int64_t>(1, 1024);
        case StrideKind::reversed:
            return -draw.integer<std::int64_t>(1, 1024);
        case StrideKind::wide:
            return draw.integer<std::int64_t>(-(std::int64_t{1} << 40), std::int64_t{1} << 40);
        case StrideKind::largest:
            return crucible::kMaxTensorDimExtent - draw.integer<std::int64_t>(0, 16);
        default:
            ::fixy::unreachable();
    }
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible;
    using namespace crucible::detail;
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "StorageNbytes SIMD bit-equivalence", RunCount{1000},
        [](Draw& draw) noexcept {
            TensorMeta meta{};
            // ndim in [0, 8] — covers scalar (ndim=0), single-dim,
            // and full 8-dim cases.
            const auto ndim = draw.integer<std::uint8_t>(0, 8);

            // dtype: pick one of the common scalar types.
            // Match the ordinals that exist in Types.h.
            const uint32_t dtype_idx = draw.integer<std::uint32_t>(0, 7);
            switch (dtype_idx) {
                case 0:
                    meta.dtype = ScalarType::Byte;
                    break;
                case 1:
                    meta.dtype = ScalarType::Char;
                    break;
                case 2:
                    meta.dtype = ScalarType::Short;
                    break;
                case 3:
                    meta.dtype = ScalarType::Int;
                    break;
                case 4:
                    meta.dtype = ScalarType::Long;
                    break;
                case 5:
                    meta.dtype = ScalarType::Half;
                    break;
                case 6:
                    meta.dtype = ScalarType::Float;
                    break;
                default:
                    meta.dtype = ScalarType::Double;
            }

            ::fixy::FixedArray<TensorDim, kMaxTensorNDim> sizes = zero_tensor_dims();
            ::fixy::FixedArray<TensorDim, kMaxTensorNDim> strides = zero_tensor_dims();
            for (uint8_t d = 0; d < ndim; ++d) {
                const TensorDimArray::LaneIndex lane =
                    TensorDimArray::LaneIndex::check(d).expect("the rank is at most 8");
                sizes.set(lane, tensor_dim(draw_size(draw)));
                strides.set(lane, tensor_dim(draw_stride(draw)));
            }
            // One descriptor of four has a size of zero, at a drawn position.
            // So the zero often stands after an extent that overflows.
            if (ndim > 0 && draw.integer<std::uint32_t>(0, 3) == 3) {
                const auto zero = draw.integer<std::size_t>(0, std::size_t{ndim} - 1);
                sizes.set(TensorDimArray::LaneIndex::check(zero).expect("a position below the rank"), tensor_dim(0));
            }
            meta.set_shape(
                mint_tensor_shape(TensorSizes{sizes.view().window(0, ndim).expect("the rank is at most 8")},
                                  TensorStrides{strides.view().window(0, ndim).expect("the rank is at most 8")})
                    .expect("two counts of one rank make a shape"));
            return meta;
        },
        [](const TensorMeta& meta) {
            // Each routine returns fixy::Saturated<uint64_t>.  The
            // defaulted operator== compares value AND clamped flag —
            // exactly the DetSafe contract this fuzzer enforces.  Both
            // paths must agree on whether saturation occurred, not just
            // the surface value, or the SIMD path silently masks an
            // overflow the scalar oracle catches (or vice-versa).
            const auto external = external_tensor_meta(meta);
            const auto scalar = compute_storage_nbytes_scalar(external);
            const auto simd_v = compute_storage_nbytes_simd(external);

            if (scalar != simd_v) {
                ::fixy::report(::fixy::Sink::Err,
                               "\nSIMD/scalar divergence:\n"
                               "  scalar={}(clamped={}) simd={}(clamped={})\n"
                               "  ndim={} dtype={}\n"
                               "  sizes=[",
                               scalar.value(), static_cast<int>(scalar.was_clamped()), simd_v.value(),
                               static_cast<int>(simd_v.was_clamped()), static_cast<unsigned>(meta.ndim),
                               static_cast<int>(meta.dtype));
                // The separator after each dimension but the last.
                const auto separator_after = [&meta](uint8_t const d) noexcept {
                    return d + 1 < meta.ndim ? ::fixy::TextView{","} : ::fixy::TextView{};
                };
                for (uint8_t d = 0; d < meta.ndim; ++d) {
                    ::fixy::report(::fixy::Sink::Err, "{}{}", meta.sizes[d].value(), separator_after(d));
                }
                ::fixy::report(::fixy::Sink::Err, "] strides=[");
                for (uint8_t d = 0; d < meta.ndim; ++d) {
                    ::fixy::report(::fixy::Sink::Err, "{}{}", meta.strides[d].value(), separator_after(d));
                }
                ::fixy::report(::fixy::Sink::Err, "]\n");
                return false;
            }
            return true;
        });
    return 0;
}
