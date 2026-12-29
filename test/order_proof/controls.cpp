// The kernels of the controls (controls.h).  Each one works on the plain
// addresses of its buffers, because a wrong access and a wrong use of bits
// are the faults that the controls hold.

#include "controls.h"

#include <fixy/Core.h>
#include <fixy/Reductions.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[order-control-kernels]: each control holds a wrong access or a wrong use of bits")

namespace {

namespace order = ::crucible::test::order;

using FourFloats [[gnu::vector_size(16)]] = float;
using FourWords [[gnu::vector_size(16)]] = int;

constexpr std::size_t kRows = 4;
constexpr std::size_t kColumns = 16;
constexpr std::size_t kChains = 4;

[[nodiscard]] std::uint32_t bits_of(float value) noexcept { return __builtin_bit_cast(std::uint32_t, value); }

[[nodiscard]] float canonical(float value) noexcept {
    return (bits_of(value) & 0x7FFFFFFFu) > 0x7F800000u ? ::fixy::quiet_nan_of<float> : value;
}

[[nodiscard]] float tree_of(float const* x) noexcept { return (x[0] + x[1]) + (x[2] + x[3]); }

[[nodiscard]] FourFloats load_four(float const* first) noexcept {
    return FourFloats{first[0], first[1], first[2], first[3]};
}

void multiply_in_chains(float const* a, float const* b, float* out) noexcept {
    float chains[kChains][kRows][kColumns]{};
    for (std::size_t chain = 0; chain < kChains; ++chain) {
        std::size_t const base = chain * ::fixy::fused_chain_length;
        for (std::size_t row = 0; row < kRows; ++row) {
            for (std::size_t column = 0; column < kColumns; ++column) {
                chains[chain][row][column] = a[base * kRows + row] * b[base * kColumns + column];
            }
        }
        for (std::size_t inner = base + 1; inner < base + ::fixy::fused_chain_length; ++inner) {
            for (std::size_t row = 0; row < kRows; ++row) {
                for (std::size_t column = 0; column < kColumns; ++column) {
                    chains[chain][row][column] = __builtin_fmaf(a[inner * kRows + row], b[inner * kColumns + column],
                                                                chains[chain][row][column]);
                }
            }
        }
    }
    for (std::size_t row = 0; row < kRows; ++row) {
        for (std::size_t column = 0; column < kColumns; ++column) {
            out[row * kColumns + column] = canonical((chains[0][row][column] + chains[1][row][column])
                                                     + (chains[2][row][column] + chains[3][row][column]));
        }
    }
}

void multiply_in_even_and_odd(float const* a, float const* b, float* out) noexcept {
    float sums[2][kRows][kColumns] = {};
    for (std::size_t inner = 0; inner < kChains * ::fixy::fused_chain_length; ++inner) {
        for (std::size_t row = 0; row < kRows; ++row) {
            for (std::size_t column = 0; column < kColumns; ++column) {
                sums[inner % 2][row][column] =
                    __builtin_fmaf(a[inner * kRows + row], b[inner * kColumns + column], sums[inner % 2][row][column]);
            }
        }
    }
    for (std::size_t row = 0; row < kRows; ++row) {
        for (std::size_t column = 0; column < kColumns; ++column) {
            out[row * kColumns + column] = canonical(sums[0][row][column] + sums[1][row][column]);
        }
    }
}

[[nodiscard]] float sum_commuted(float const* x) noexcept {
    FourFloats const lanes = load_four(x);
    FourFloats const pairs = __builtin_shufflevector(lanes, lanes, 1, 0, 3, 2) + lanes;
    FourFloats const high = __builtin_shufflevector(pairs, pairs, 2, 3, 2, 3);
    return canonical((high + pairs)[0]);
}

[[nodiscard]] float sum_from_zero(float const* x) noexcept {
    float volatile zero = 0.0f;
    return canonical(((zero + x[0]) + x[1]) + (x[2] + x[3]));
}

[[nodiscard]] float sum_takes_infinity_for_nan(float const* x) noexcept {
    float const sum = tree_of(x);
    return (bits_of(sum) & 0x7FFFFFFFu) >= 0x7F800000u ? ::fixy::quiet_nan_of<float> : sum;
}

[[nodiscard]] float sum_tests_negated_value(float const* x) noexcept {
    float const sum = tree_of(x);
    return (bits_of(sum) ^ 0x80000000u) > 0x7F800000u ? ::fixy::quiet_nan_of<float> : sum;
}

[[nodiscard]] float sum_tests_exponent_bit(float const* x) noexcept {
    float const sum = tree_of(x);
    return (bits_of(sum) & 0x00800000u) == 0 ? x[0] : canonical(sum);
}

[[nodiscard]] float sum_reads_table(float const* x) noexcept {
    static constinit float const volatile table[4] = {-0.0f, -0.0f, -0.0f, -0.0f};
    return canonical(tree_of(x) + table[bits_of(x[0]) & 3]);
}

[[nodiscard]] float sum_reads_past_end(float const* x) noexcept {
    static_cast<void>(*static_cast<float const volatile*>(x + 4));
    return canonical(tree_of(x));
}

[[nodiscard]] float sum_under_flush(float const* x) noexcept {
    unsigned const before = __builtin_ia32_stmxcsr();
    __builtin_ia32_ldmxcsr(before | 0x8040u);
    float volatile low = x[0] + x[1];
    float volatile high = x[2] + x[3];
    float volatile sum = low + high;
    __builtin_ia32_ldmxcsr(before);
    return canonical(sum);
}

[[nodiscard]] float sum_writes_input(std::uint64_t address) noexcept {
    float volatile* const x = __builtin_bit_cast(float volatile*, address);
    x[0] = x[0] + x[1];
    return canonical(x[0] + (x[2] + x[3]));
}

[[nodiscard]] float sum_blends_by_sign(float const* x) noexcept {
    FourFloats const lanes = load_four(x);
    FourFloats const high = __builtin_shufflevector(lanes, lanes, 2, 3, 2, 3);
    return __builtin_ia32_blendvps(lanes, high, lanes)[0];
}

using EightHalves [[gnu::vector_size(16)]] = __bf16;

[[nodiscard, gnu::target("avx512bf16,avx512vl")]] float dot_of_bfloat(float const* x, float const* y) noexcept {
    EightHalves const left = __builtin_bit_cast(EightHalves, FourFloats{x[0], x[1], 0.0f, 0.0f});
    EightHalves const right = __builtin_bit_cast(EightHalves, FourFloats{y[0], y[1], 0.0f, 0.0f});
    return __builtin_ia32_dpbf16ps_v4sf(FourFloats{}, left, right)[0];
}

[[nodiscard]] float run_small_control(order::Control control, float const* x, float const* y) noexcept {
    switch (control) {
        case order::Control::SumRight:
            return canonical(tree_of(x));
        case order::Control::SumCommuted:
            return sum_commuted(x);
        case order::Control::SumFolded:
            return canonical(((x[0] + x[1]) + x[2]) + x[3]);
        case order::Control::SumVertical:
            return canonical((x[0] + x[2]) + (x[1] + x[3]));
        case order::Control::SumFromZero:
            return sum_from_zero(x);
        case order::Control::SumWithPayload:
            return tree_of(x);
        case order::Control::SumTakesInfinityForNan:
            return sum_takes_infinity_for_nan(x);
        case order::Control::SumOfMagnitude:
            return __builtin_fabsf(tree_of(x));
        case order::Control::SumTestsNegatedValue:
            return sum_tests_negated_value(x);
        case order::Control::SumBranchesOnSigns:
            return __builtin_ia32_movmskps(load_four(x)) == 3 ? x[0] : canonical(tree_of(x));
        case order::Control::SumTestsExponentBit:
            return sum_tests_exponent_bit(x);
        case order::Control::SumComparesIntegers:
            return bits_of(x[0]) == bits_of(x[1]) ? 0.0f : canonical(tree_of(x));
        case order::Control::SumReadsTable:
            return sum_reads_table(x);
        case order::Control::SumByReciprocalEstimate:
            return __builtin_ia32_rcpps(load_four(x))[0];
        case order::Control::SumReadsPastEnd:
            return sum_reads_past_end(x);
        case order::Control::SumUnderFlush:
            return sum_under_flush(x);
        case order::Control::SumWritesInput:
            return sum_writes_input(__builtin_bit_cast(std::uint64_t, x));
        case order::Control::SumBlendsBySign:
            return sum_blends_by_sign(x);
        case order::Control::DotRight:
            return canonical(x[0] * y[0] + x[1] * y[1]);
        case order::Control::DotFused:
            return canonical(__builtin_fmaf(x[0], y[0], x[1] * y[1]));
        case order::Control::DotOfBfloat:
            return dot_of_bfloat(x, y);
        case order::Control::ChainsRight:
        case order::Control::ChainsOfEvenAndOdd:
        case order::Control::ChainsWithSwappedLanes:
        default:
            ::fixy::unreachable();
    }
}

}  // namespace

void order_run_control(order::Control control, order::KernelCall<float> const& call) noexcept {
    float const* const x = ::foundation::core::foreign_first(call.first);
    float const* const y = ::foundation::core::foreign_first(call.second);
    float* const out = __builtin_bit_cast(float*, call.output_address);
    if (control == order::Control::ChainsOfEvenAndOdd) {
        multiply_in_even_and_odd(x, y, out);
    } else if (control == order::Control::ChainsRight) {
        multiply_in_chains(x, y, out);
    } else if (control == order::Control::ChainsWithSwappedLanes) {
        multiply_in_chains(x, y, out);
        FourFloats const lanes = load_four(out);
        FourFloats const swapped = __builtin_shufflevector(lanes, lanes, 0, 1, 3, 2);
        for (int lane = 0; lane < 4; ++lane)
            out[lane] = swapped[lane];
    } else {
        *out = run_small_control(control, x, y);
    }
}

std::uint64_t order_control_address() noexcept { return __builtin_bit_cast(std::uint64_t, &order_run_control); }

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
