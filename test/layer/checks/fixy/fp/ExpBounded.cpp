// The compile-time checks of fixy/fp/ExpBounded.h.
//
// Each pin here is also a case of test/fixy/test_fp_elementary.cpp, which runs
// the code of each level, so the constant evaluation and the code give the
// same bits.

#include <fixy/fp/ExpBounded.h>

#include <foundation/core/Scalar.h>

#include <cstdint>

namespace fixy::fp::detail::exp_bounded_self_test {

[[nodiscard]] consteval std::uint64_t bits_of(double value) noexcept {
    return ::foundation::core::bit_cast<std::uint64_t>(value);
}

[[nodiscard]] consteval double double_of(std::uint64_t bits) noexcept {
    return ::foundation::core::bit_cast<double>(bits);
}

// The identity, e, a result past 2^512 and its mirror, and the largest input
// with a finite result.  The next input overflows, which a constant evaluation
// refuses, so only the run-time test takes it.
static_assert(bits_of(::fixy::fp::exp_bounded_v1(0.0)) == 0x3FF0000000000000ULL, "version 1 must give 1 at 0.");
static_assert(bits_of(::fixy::fp::exp_bounded_v1(1.0)) == 0x4005BF0A8B145769ULL, "version 1 must give the pinned e.");
static_assert(bits_of(::fixy::fp::exp_bounded_v1(512.0)) == 0x6E19476504BA852EULL,
              "version 1 must take the path past the range at 512.");
static_assert(bits_of(::fixy::fp::exp_bounded_v1(-512.0)) == 0x11C44109EDB20931ULL,
              "version 1 must take the path past the range at -512.");
static_assert(bits_of(::fixy::fp::exp_bounded_v1(double_of(0x40862E42FEFA39EFULL))) == 0x7FEFFFFFFFFFFF2AULL,
              "version 1 must give the pinned value at the largest input with a finite result.");

// A subnormal result and the smallest one, which round at their own precision
// one time.
static_assert(bits_of(::fixy::fp::exp_bounded_v1(-740.0)) == 0x0000000000000055ULL,
              "version 1 must give the pinned subnormal at -740.");
static_assert(bits_of(::fixy::fp::exp_bounded_v1(double_of(0xC0874910D52D3051ULL))) == 0x0000000000000001ULL,
              "version 1 must give the smallest subnormal value at the underflow edge.");

}  // namespace fixy::fp::detail::exp_bounded_self_test
