// The compile-time checks of fixy/fp/LogBounded.h.
//
// Each pin here is also a case of test/fixy/test_fp_elementary.cpp, which runs
// the code of each level, so the constant evaluation and the code give the
// same bits.

#include <fixy/fp/LogBounded.h>

#include <foundation/core/Scalar.h>

#include <cstdint>

namespace fixy::fp::detail::log_bounded_self_test {

[[nodiscard]] consteval std::uint64_t bits_of(double value) noexcept {
    return ::foundation::core::bit_cast<std::uint64_t>(value);
}

[[nodiscard]] consteval double double_of(std::uint64_t bits) noexcept {
    return ::foundation::core::bit_cast<double>(bits);
}

// The identity and the next double above 1 on the path near 1, 2, the smallest
// subnormal, which takes a shift of its bits, and the largest finite value.
static_assert(bits_of(::fixy::fp::log_bounded_v1(1.0)) == 0x0000000000000000ULL, "version 1 must give +0 at 1.");
static_assert(bits_of(::fixy::fp::log_bounded_v1(double_of(0x3FF0000000000001ULL))) == 0x3CAFFFFFFFFFFFFFULL,
              "version 1 must give the pinned value at the next double above 1.");
static_assert(bits_of(::fixy::fp::log_bounded_v1(2.0)) == 0x3FE62E42FEFA39EFULL, "version 1 must give ln2 at 2.");
static_assert(bits_of(::fixy::fp::log_bounded_v1(double_of(0x0000000000000001ULL))) == 0xC0874385446D71C3ULL,
              "version 1 must give the pinned value at the smallest subnormal.");
static_assert(bits_of(::fixy::fp::log_bounded_v1(double_of(0x7FEFFFFFFFFFFFFFULL))) == 0x40862E42FEFA39EFULL,
              "version 1 must give the pinned value at the largest finite value.");

// The edges of the domain: -0 gives -inf, and a negative value a NaN.
static_assert(bits_of(::fixy::fp::log_bounded_v1(-0.0)) == 0xFFF0000000000000ULL, "version 1 must give -inf at -0.");
static_assert(bits_of(::fixy::fp::log_bounded_v1(-1.0)) == 0x7FF8000000000000ULL,
              "version 1 must give the canonical NaN below 0.");

}  // namespace fixy::fp::detail::log_bounded_self_test
