#pragma once

// The processor form of the check: a case runs on this processor with drawn
// values, and each output must hold the bits of its stated value.
//
// The draws of a case hold the values that show a fault of an order, or of the
// edge of a kernel:
//   Spread      random values whose exponents differ, so each other
//               association of a sum changes its bits
//   Specials    the values of Spread with NaNs of different payloads,
//               infinities, zeros and the largest value among them
//   MinusZeros  each value is -0, so an initial value of +0 changes a sum
//   Subnormals  subnormal values and small normal ones, so a flush to zero
//               changes a sum or a product
// Each draw runs with the buffers at each end of their regions (call_rig.h).
// The control bits of the floating-point control word must be the same before
// and after the call.

#include "call_rig.h"
#include "float_bits.h"
#include "kernel_call.h"
#include "order_cases.h"
#include "value_algebra.h"

#include <fixy/Core.h>
#include <foundation/os/FpControl.h>

#include "../foundation/philox_stream.h"

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

enum class Draw : std::uint8_t {
    Spread = 0,
    Specials = 1,
    MinusZeros = 2,
    Subnormals = 3,
};
inline constexpr std::size_t kDraws = 4;

// The fields of the format of an element.
template <class T>
struct FloatFormat {
    static constexpr int fraction = sizeof(T) == sizeof(float) ? 23 : 52;
    static constexpr std::uint64_t sign = std::uint64_t{1} << (sizeof(T) * 8 - 1);
    static constexpr std::uint64_t fraction_mask = (std::uint64_t{1} << fraction) - 1;
    static constexpr std::uint64_t quiet = std::uint64_t{1} << (fraction - 1);
    static constexpr std::uint64_t middle_exponent = sizeof(T) == sizeof(float) ? 127 : 1023;
    static constexpr std::uint64_t infinity = (2 * middle_exponent + 1) << fraction;
};

// A value of a draw.  Complexity: O(1).
template <class T>
[[nodiscard]] T draw_value(PhiloxStream& stream, Draw draw) noexcept {
    using Format = FloatFormat<T>;
    std::uint64_t const random = stream.next_wide();
    std::uint64_t const sign_and_fraction = random & (Format::sign | Format::fraction_mask);
    auto const with_exponent = [sign_and_fraction](std::uint64_t exponent) noexcept {
        return float_of<T>(sign_and_fraction | exponent << Format::fraction);
    };
    std::uint64_t const pick = stream.below(16);
    if (draw == Draw::MinusZeros) return -T{};
    if (draw == Draw::Subnormals) return with_exponent(pick < 12 ? 0 : 1 + stream.below(2));
    if (draw == Draw::Specials) {
        if (pick == 0) return float_of<T>(random & Format::sign);
        if (pick == 1) return float_of<T>((random & Format::sign) | Format::infinity);
        // A quiet NaN with its sign and a payload.
        if (pick == 2) return float_of<T>(sign_and_fraction | Format::infinity | Format::quiet);
        if (pick == 3) return with_exponent(2 * Format::middle_exponent);
    }
    return with_exponent(Format::middle_exponent - 12 + stream.below(25));
}

// What a run of a case shows.
enum class ProcessorVerdict : std::uint8_t {
    Agrees = 0,
    // An output does not hold its stated bits.
    WrongOutput = 1,
    // The call changed the control bits of the floating-point control word.
    ChangedControl = 2,
};

// The first output that disagrees, for the report.
struct Disagreement {
    std::size_t element = 0;
    std::uint64_t found = 0;
    std::uint64_t stated = 0;
};

// True when the bits found are a value that the statement gives.  The form of
// a caller states no bits of a NaN.
template <class T>
[[nodiscard]] bool is_stated(Kernel kernel, T found, T stated) noexcept {
    if (word_of(found) == word_of(stated)) return true;
    return is_caller_combine(kernel) && ::fixy::fp::is_nan(found) && ::fixy::fp::is_nan(stated);
}

// Runs the case of the rig one time through run(call) and compares each
// output.  An output with no statement must keep its value.
template <class T, class Run>
[[nodiscard]] ProcessorVerdict compare_run(CallRig<T> const& rig, Run const& run, Disagreement& first_wrong) noexcept {
    ::foundation::os::FpControlWord const before = ::foundation::os::FpControlWord::read();
    run(rig.call());
    bool const has_control = ::foundation::os::FpControlWord::read().has_same_control(before);
    ::fixy::View<T const> const output = rig.output();
    ::fixy::FixedArray<bool, kMaxElements> is_named{};
    bool is_right = true;
    auto const compare = [&](std::size_t element, T stated) noexcept {
        T const found = *output.get(element).expect("a statement names an output past the buffer");
        if (is_stated(rig.test().kernel, found, stated) || !is_right) return;
        is_right = false;
        first_wrong = Disagreement{element, word_of(found), word_of(stated)};
    };
    using Algebra = ValueAlgebra<T, CallRig<T>>;
    Algebra algebra{rig};
    state_case(rig.test(), rig.call(), algebra, [&](StatedOutput<Algebra> const& stated) noexcept {
        compare(stated.element, stated.node);
        is_named.set(::fixy::Index<kMaxElements>::check(stated.element).expect("the rig holds the output"), true);
    });
    for (std::size_t element = 0; element < output.size(); ++element) {
        if (*is_named.get(element).expect("the rig holds the output")) continue;
        std::uint32_t const place = ::fixy::narrow<std::uint32_t>(element).expect("an element fits 32 bits");
        compare(element, rig.leaf_value(Place{BufferKind::Output, 0, place}));
    }
    if (!is_right) return ProcessorVerdict::WrongOutput;
    return has_control ? ProcessorVerdict::Agrees : ProcessorVerdict::ChangedControl;
}

// Builds the rig for the round number round of a case, with a stream of its
// own.  Eight rounds hold each draw at each end of the regions.
template <class T>
void build_round(CallRig<T>& rig, Case const& test, std::uint64_t round) noexcept {
    PhiloxStream stream{0x0D3E000000000000u + round * 0x10001u + static_cast<std::uint64_t>(test.kernel)};
    constexpr ::fixy::FixedArray<Draw, kDraws> draws{Draw::Spread, Draw::Specials, Draw::MinusZeros, Draw::Subnormals};
    Draw const draw = *draws.get(round % kDraws).expect("each round has a draw");
    Placement const placement = (round / kDraws) % 2 == 0 ? Placement::AtStart : Placement::AtEnd;
    rig.build(test, placement, [&stream, draw](Place const&) noexcept { return draw_value<T>(stream, draw); });
}

}  // namespace crucible::test::order
