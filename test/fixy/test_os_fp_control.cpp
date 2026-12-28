// The FP control door of foundation/os/FpControl.h: the encoding of each
// mode, the scope and its epochs, and one kernel that runs with flush to
// zero and without it on the same thread and gives the bits of each mode.
//
// The kernels of the first tests are calls that the optimizer cannot read, so
// no product folds at compile time.  The order test gives the optimizer the
// operations on both sides of a scope, and each one keeps the mode of its side.

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

#include "foreign_fp_write.h"

#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
using ::foreign_fp::ForeignWrite;
using ::foreign_fp::write_from_outside;

// The bits of 1e-30f * 1e-10f with round to nearest and no flush: the
// subnormal 71362 * 2^-149, far from the bounds of the subnormal range, so
// the two points where the targets detect tininess give one answer.
constexpr std::uint32_t kSubnormalProductBits = 0x000116C2u;

[[gnu::noipa, nodiscard]] float multiply(float value, float factor) noexcept { return value * factor; }

[[gnu::noipa, nodiscard]] float add(float value, float addend) noexcept { return value + addend; }

[[nodiscard]] std::uint32_t bits_of(float value) noexcept { return ::fixy::bit_cast<std::uint32_t>(value); }

[[nodiscard]] float float_of(std::uint32_t bits) noexcept { return ::fixy::bit_cast<float>(bits); }

// The kernel: one product whose exact value is subnormal.
[[nodiscard]] std::uint32_t run_subnormal_kernel() noexcept { return bits_of(multiply(1e-30F, 1e-10F)); }

// The mode of index 0 to 15: two bits of rounding, one of FTZ, one of DAZ.
[[nodiscard]] core::FpMode mode_of_index(unsigned index) noexcept {
    return core::FpMode{
        .rounding = ::fixy::enum_from<core::RoundingMode>(static_cast<std::uint8_t>(index & 3u))
                        .expect("two bits name each of the four directions"),
        .ftz = (index & 4u) != 0 ? core::FpFtz::FlushToZero : core::FpFtz::PreserveSubnormals,
        .denormal_input =
            (index & 8u) != 0 ? core::FpDenormalInput::DenormalsAreZero : core::FpDenormalInput::HonorDenormals,
    };
}

// Each mode that this target encodes goes into a word and comes back out.
void test_each_mode_comes_back() {
    os::FpControlWord const word = os::FpControlWord::read();
    int encoded = 0;
    for (unsigned index = 0; index < 16; ++index) {
        core::FpMode const mode = mode_of_index(index);
        if (!os::is_encodable_fp_mode(mode)) continue;
        CRUCIBLE_FATAL_INVARIANT(word.with_mode(mode).mode() == mode);
        ++encoded;
    }
#if defined(__x86_64__)
    CRUCIBLE_FATAL_INVARIANT(encoded == 16);
#else
    CRUCIBLE_FATAL_INVARIANT(encoded == 8);
#endif
    CRUCIBLE_FATAL_INVARIANT(os::is_encodable_fp_mode(core::kFpModeIeee));
    CRUCIBLE_FATAL_INVARIANT(os::is_encodable_fp_mode(core::kFpModeFlushToZero));
    // The process starts in the mode of IEEE 754.
    CRUCIBLE_FATAL_INVARIANT(word.mode() == core::kFpModeIeee);
}

// The kernel runs one time with flush to zero and one time without it, on
// the same thread.  Each run gives the bits of its mode, and the end of a
// scope gives the register back.
void test_the_kernel_gives_the_bits_of_each_mode() {
    CRUCIBLE_FATAL_INVARIANT(run_subnormal_kernel() == kSubnormalProductBits);
    os::with_fp_scope<core::kFpModeFlushToZero>([](os::FpScope<core::kFpModeFlushToZero> const&) noexcept {
        CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().mode() == core::kFpModeFlushToZero);
        CRUCIBLE_FATAL_INVARIANT(run_subnormal_kernel() == 0u);
        os::with_fp_scope<core::kFpModeIeee>([](os::FpScope<core::kFpModeIeee> const&) noexcept {
            CRUCIBLE_FATAL_INVARIANT(run_subnormal_kernel() == kSubnormalProductBits);
        });
        CRUCIBLE_FATAL_INVARIANT(run_subnormal_kernel() == 0u);
    });
    CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().mode() == core::kFpModeIeee);
    CRUCIBLE_FATAL_INVARIANT(run_subnormal_kernel() == kSubnormalProductBits);
}

// DAZ reads a subnormal input as zero.  x86_64 has a bit of its own for it,
// and aarch64 without FEAT_AFP flushes the inputs with the results.
void test_a_subnormal_input_reads_as_zero() {
    float const subnormal = float_of(kSubnormalProductBits);
    CRUCIBLE_FATAL_INVARIANT(bits_of(multiply(subnormal, 1e20F)) != 0u);
    os::with_fp_scope<core::kFpModeFlushToZero>([subnormal](os::FpScope<core::kFpModeFlushToZero> const&) noexcept {
        CRUCIBLE_FATAL_INVARIANT(bits_of(multiply(subnormal, 1e20F)) == 0u);
    });
#if defined(__x86_64__)
    constexpr core::FpMode kInputsOnly{.denormal_input = core::FpDenormalInput::DenormalsAreZero};
    os::with_fp_scope<kInputsOnly>([subnormal](os::FpScope<kInputsOnly> const&) noexcept {
        CRUCIBLE_FATAL_INVARIANT(bits_of(multiply(subnormal, 1e20F)) == 0u);
        CRUCIBLE_FATAL_INVARIANT(run_subnormal_kernel() == kSubnormalProductBits);
    });
#endif
}

// The rounding field: 1 + 2^-24 is a tie, which the nearest mode rounds to
// even and the upward mode rounds up.
void test_the_rounding_of_each_direction() {
    float const half_ulp = float_of(0x33800000u);
    CRUCIBLE_FATAL_INVARIANT(bits_of(add(1.0F, half_ulp)) == 0x3F800000u);
    constexpr core::FpMode kUpward{.rounding = core::RoundingMode::RP};
    constexpr core::FpMode kDownward{.rounding = core::RoundingMode::RM};
    os::with_fp_scope<kUpward>([half_ulp](os::FpScope<kUpward> const&) noexcept {
        CRUCIBLE_FATAL_INVARIANT(bits_of(add(1.0F, half_ulp)) == 0x3F800001u);
    });
    os::with_fp_scope<kDownward>([half_ulp](os::FpScope<kDownward> const&) noexcept {
        CRUCIBLE_FATAL_INVARIANT(bits_of(add(-1.0F, -half_ulp)) == 0xBF800001u);
        CRUCIBLE_FATAL_INVARIANT(bits_of(add(1.0F, half_ulp)) == 0x3F800000u);
    });
    CRUCIBLE_FATAL_INVARIANT(bits_of(add(1.0F, half_ulp)) == 0x3F800000u);
}

// The bits of one operation outside a scope and of the same one inside it.
struct TwoSides {
    std::uint32_t outside = 0;
    std::uint32_t inside = 0;
};

using FlushScope = os::FpScope<core::kFpModeFlushToZero>;
constexpr core::FpMode kUpward{.rounding = core::RoundingMode::RP};

// The functions of the order test.  A caller does not see into them, so their
// operands are unknown.  But GCC reads each operation and each scope in them,
// so it is free to merge and to move the operations as far as the scope lets
// it.
[[gnu::noipa, nodiscard]] TwoSides multiply_before_and_inside(float value, float factor) noexcept {
    float const outside = value * factor;
    float const inside = os::with_fp_scope<core::kFpModeFlushToZero>(
        [value, factor](FlushScope const&) noexcept { return value * factor; });
    return TwoSides{.outside = bits_of(outside), .inside = bits_of(inside)};
}

[[gnu::noipa, nodiscard]] TwoSides multiply_inside_and_after(float value, float factor) noexcept {
    float const inside = os::with_fp_scope<core::kFpModeFlushToZero>(
        [value, factor](FlushScope const&) noexcept { return value * factor; });
    float const outside = value * factor;
    return TwoSides{.outside = bits_of(outside), .inside = bits_of(inside)};
}

[[gnu::noipa, nodiscard]] TwoSides add_before_and_upward(float value, float addend) noexcept {
    float const outside = value + addend;
    float const inside =
        os::with_fp_scope<kUpward>([value, addend](os::FpScope<kUpward> const&) noexcept { return value + addend; });
    return TwoSides{.outside = bits_of(outside), .inside = bits_of(inside)};
}

// Only a rare path uses the product, so GCC would like to compute it there,
// after the end of the scope.
[[gnu::noipa, nodiscard]] float multiply_for_a_rare_path(float value, float factor, bool is_rare) noexcept {
    float const inside = os::with_fp_scope<core::kFpModeFlushToZero>(
        [value, factor](FlushScope const&) noexcept { return value * factor; });
    if (is_rare) [[unlikely]]
        return inside;
    return 0.5F;
}

// The product does not change in the loop, so GCC would like to compute it
// one time before the first scope.
[[gnu::noipa, nodiscard]] std::uint32_t multiply_in_a_loop(float value, float factor, std::uint32_t rounds) noexcept {
    std::uint32_t seen = 0;
    for (std::uint32_t round = 0; round < rounds; ++round) {
        seen |= bits_of(os::with_fp_scope<core::kFpModeFlushToZero>(
            [value, factor](FlushScope const&) noexcept { return value * factor; }));
    }
    return seen;
}

[[gnu::noipa, nodiscard]] TwoSides multiply_before_and_in_ieee(float value, float factor) noexcept {
    float const outside = value * factor;
    float const inside = os::with_fp_scope<core::kFpModeIeee>(
        [value, factor](os::FpScope<core::kFpModeIeee> const&) noexcept { return value * factor; });
    return TwoSides{.outside = bits_of(outside), .inside = bits_of(inside)};
}

// The same product in a scope and in an inner scope of another mode.
[[gnu::noipa, nodiscard]] TwoSides multiply_in_two_scopes(float value, float factor) noexcept {
    return os::with_fp_scope<core::kFpModeFlushToZero>([value, factor](FlushScope const&) noexcept {
        float const outer = value * factor;
        float const inner = os::with_fp_scope<core::kFpModeIeee>(
            [value, factor](os::FpScope<core::kFpModeIeee> const&) noexcept { return value * factor; });
        return TwoSides{.outside = bits_of(outer), .inside = bits_of(inner)};
    });
}

// Each operation runs in the mode of its side of a scope, also when GCC can
// read both sides (the order).
void test_each_operation_stays_on_its_side() {
    constexpr float kValue = 1e-30F;
    constexpr float kFactor = 1e-10F;
    TwoSides const before = multiply_before_and_inside(kValue, kFactor);
    CRUCIBLE_FATAL_INVARIANT(before.outside == kSubnormalProductBits && before.inside == 0u);
    TwoSides const after = multiply_inside_and_after(kValue, kFactor);
    CRUCIBLE_FATAL_INVARIANT(after.outside == kSubnormalProductBits && after.inside == 0u);
    TwoSides const upward = add_before_and_upward(1.0F, float_of(0x33800000u));
    CRUCIBLE_FATAL_INVARIANT(upward.outside == 0x3F800000u && upward.inside == 0x3F800001u);
    CRUCIBLE_FATAL_INVARIANT(bits_of(multiply_for_a_rare_path(kValue, kFactor, true)) == 0u);
    CRUCIBLE_FATAL_INVARIANT(multiply_in_a_loop(kValue, kFactor, 4) == 0u);
    TwoSides const nested = multiply_in_two_scopes(kValue, kFactor);
    CRUCIBLE_FATAL_INVARIANT(nested.outside == 0u && nested.inside == kSubnormalProductBits);
    // A caller that flushes, as a program with torch.set_flush_denormal(True).
    TwoSides const flushed = os::with_fp_scope<core::kFpModeFlushToZero>(
        [](FlushScope const&) noexcept { return multiply_before_and_in_ieee(kValue, kFactor); });
    CRUCIBLE_FATAL_INVARIANT(flushed.outside == 0u && flushed.inside == kSubnormalProductBits);
}

// The epoch of a scope is the innermost epoch of its thread while the scope
// lives and no inner scope is open.
void test_the_epoch_of_the_innermost_scope() {
    std::uint64_t const outer_epoch =
        os::with_fp_scope<core::kFpModeIeee>([](os::FpScope<core::kFpModeIeee> const& outer) noexcept {
            std::uint64_t const epoch = outer.epoch();
            CRUCIBLE_FATAL_INVARIANT(epoch != 0 && os::is_innermost_fp_scope(epoch));
            os::with_fp_scope<core::kFpModeFlushToZero>(
                [epoch](os::FpScope<core::kFpModeFlushToZero> const& inner) noexcept {
                    CRUCIBLE_FATAL_INVARIANT(inner.epoch() != epoch);
                    CRUCIBLE_FATAL_INVARIANT(os::is_innermost_fp_scope(inner.epoch()));
                    CRUCIBLE_FATAL_INVARIANT(!os::is_innermost_fp_scope(epoch));
                });
            CRUCIBLE_FATAL_INVARIANT(os::is_innermost_fp_scope(epoch));
            return epoch;
        });
    CRUCIBLE_FATAL_INVARIANT(!os::is_innermost_fp_scope(outer_epoch));
    CRUCIBLE_FATAL_INVARIANT(!os::is_innermost_fp_scope(0));
}

// A foreign write under a scope of the mode of the caller ends with the
// scope: the register holds the mode of before after the end.
void test_a_foreign_write_ends_with_the_scope() {
    core::FpMode const before = os::FpControlWord::read().mode();
    CRUCIBLE_FATAL_INVARIANT(before == core::kFpModeIeee);
    os::with_fp_scope<core::kFpModeIeee>([](os::FpScope<core::kFpModeIeee> const&) noexcept {
        write_from_outside(::foreign_fp::kSetFlush);
        CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().mode() != core::kFpModeIeee);
    });
    CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().mode() == core::kFpModeIeee);
}

// A caller that unmasked the invalid exception gets no trap from an operation
// inside a scope of its own mode, and it gets its mask back after the scope.
// aarch64 can leave the traps out, so the case is one of x86_64.
void test_no_exception_traps_in_a_scope() {
#if defined(__x86_64__)
    // The mask of the invalid exception and the sticky flags of the register,
    // which feenableexcept and fedisableexcept of the C library write.
    constexpr std::uint32_t kInvalidMask = std::uint32_t{1} << 7;
    constexpr std::uint32_t kFlags = 0x3F;
    float const infinity = float_of(0x7F800000u);
    write_from_outside(ForeignWrite{.cleared = kInvalidMask | kFlags});
    std::uint64_t const word_of_caller = os::FpControlWord::read().bits();
    std::uint32_t const product = os::with_fp_scope<core::kFpModeIeee>(
        [infinity](os::FpScope<core::kFpModeIeee> const&) noexcept { return bits_of(multiply(0.0F, infinity)); });
    std::uint64_t const word_after = os::FpControlWord::read().bits();
    write_from_outside(ForeignWrite{.cleared = kFlags, .set = kInvalidMask});
    CRUCIBLE_FATAL_INVARIANT(word_after == word_of_caller);
    // The product is a NaN: its bits with no sign are above an infinity.
    CRUCIBLE_FATAL_INVARIANT((product & 0x7FFFFFFFu) > 0x7F800000u);
#endif
}

// A thread that gives a job away gives the control of its innermost frame, also
// after a scope starts or ends.  The job runs in that control, with an epoch of
// its own when the taker holds another control, and the taker gets its control
// and its epoch back.
void test_a_job_runs_in_the_control_of_its_giver() {
    os::FpThreadControl giver{};
    os::FpControlWord const outside = giver.current();
    CRUCIBLE_FATAL_INVARIANT(outside.has_same_control(os::FpControlWord::at_process_start()));
    os::FpControlWord const upward =
        os::run_in_fp_mode<kUpward>([](os::FpThreadControl& control) noexcept { return control.current(); }, giver);
    CRUCIBLE_FATAL_INVARIANT(upward.mode() == kUpward && giver.current().has_same_control(outside));

    os::with_fp_scope<core::kFpModeFlushToZero>([&upward](os::FpScope<core::kFpModeFlushToZero> const& scope) noexcept {
        std::uint32_t sum = 0;
        bool has_own_epoch = false;
        std::uint64_t const epoch = scope.epoch();
        auto const job = [](std::uint32_t& result, bool& is_apart, std::uint64_t const& of_taker) noexcept {
            result = bits_of(add(1.0F, 0x1p-24F));
            is_apart = !os::is_innermost_fp_scope(of_taker);
        };
        // The door takes only a closure of the base, so the test calls the run behind it.
        os::detail::run_job_in_control_(upward, job, sum, has_own_epoch, epoch);
        CRUCIBLE_FATAL_INVARIANT(sum == 0x3F800001u && has_own_epoch);
        CRUCIBLE_FATAL_INVARIANT(os::FpControlWord::read().mode() == core::kFpModeFlushToZero);
        CRUCIBLE_FATAL_INVARIANT(os::is_innermost_fp_scope(epoch));

        os::detail::run_job_in_control_(os::FpControlWord::read_control(), job, sum, has_own_epoch, epoch);
        CRUCIBLE_FATAL_INVARIANT(sum == 0x3F800000u && !has_own_epoch);
    });
}

}  // namespace

int main() {
    test_each_mode_comes_back();
    test_a_job_runs_in_the_control_of_its_giver();
    test_the_kernel_gives_the_bits_of_each_mode();
    test_a_subnormal_input_reads_as_zero();
    test_the_rounding_of_each_direction();
    test_each_operation_stays_on_its_side();
    test_the_epoch_of_the_innermost_scope();
    test_a_foreign_write_ends_with_the_scope();
    test_no_exception_traps_in_a_scope();
    return 0;
}
