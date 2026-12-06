// SPDX-License-Identifier: Apache-2.0
//
// Every predicate here is checked against a reference oracle that
// reaches the same answer by a different route: widening into a larger
// integer rather than asking the compiler about overflow, and counting set
// bits rather than clearing the lowest one.  The difference in algorithm is what
// makes the check worth anything.  An oracle that restated the
// production body would agree with it about every bug it has.
//
// The inputs come from the draws of the properties of fixy/check/Property.h.
// A seed and a run give the same inputs on each machine, and each property
// takes the key of its name, so a failure names one predicate.  Each
// integer is a value of each magnitude of its width, so small values, the
// values near each power of two and the ends of the width occur.
//
// Ten thousand inputs per predicate is enough to flush the boundary
// bugs these predicates are prone to: an off-by-one in a length, the
// wrong comparison on the boundary element, a missed promotion while
// widening, the wrong sign on a termination test.
//
// These predicates are what the contract macros rest on.  A call site
// that guards itself with one is trusting that the predicate means
// what its name says.  A comparison that admits one value too many
// would let unsafe inputs through a gate that still reads as though it
// closed.  The named compile-time witnesses pin a handful of cases;
// this harness pins the input space up to statistical cover.
//
// A mismatch ends the test with the name of the property, the run and the
// shrunk inputs, which is enough to restate the case as a compile-time
// witness.

#include "decide_oracle.h"
#include "property_main.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <foundation/contracts/Decide.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

namespace dc = foundation::decide;
namespace dco = decide_oracle;

using ::fixy::check::Draw;
using ::fixy::check::property;
using ::fixy::check::PropertyPlan;
using ::fixy::check::RunCount;

// Raising this is free.  Lowering it weakens the statistical claim.
constexpr RunCount kRuns{10000};

// The widths the sum is swept over.  The narrow signed widths are the
// point of the sweep: a hand-rolled check that widened one operand and
// not the other would agree with the compiler's on the wide types and
// disagree here.  The roster is a Pack, the walk below folds over its
// types, and it is the only place the widths are listed.
using PairWidths = ::fixy::Pack<std::uint8_t, std::uint16_t, std::uint32_t, std::uint64_t, std::int8_t, std::int16_t,
                                std::int32_t, std::int64_t>;

// Calls check.operator()<T>() for each T in the roster, in order.
template <typename Roster>
struct WidthWalk;

template <typename... Widths>
struct WidthWalk<::fixy::Pack<Widths...>> {
    template <typename Check>
    static void run(Check& check) {
        (check.template operator()<Widths>(), ...);
    }
};

// True when no_overflow_sum of two drawn values of T agrees with its oracle.
// The values are of each magnitude, so a sum near each end of T occurs.
template <typename T>
[[nodiscard]] bool sum_agrees_with_the_oracle(Draw& draw) noexcept {
    T const left = draw.magnitude<T>();
    T const right = draw.magnitude<T>();
    return dc::no_overflow_sum(left, right) == dco::no_overflow_sum_oracle(left, right);
}

void fuzz_no_overflow_sum(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "no_overflow_sum agrees with its oracle at each width", kRuns, [](Draw& draw) noexcept {
        bool is_agreed = true;
        auto check = [&draw, &is_agreed]<typename T>() noexcept {
            is_agreed = sum_agrees_with_the_oracle<T>(draw) && is_agreed;
        };
        WidthWalk<PairWidths>::run(check);
        return is_agreed;
    });
}

// A value of T of each magnitude is almost never a power of two, so half the
// runs draw a power of two: 2^0 to 2^Highest.  T has 32 bits, so the shift
// stays in T.
template <typename T, int Highest>
    requires(sizeof(T) == 4)
[[nodiscard]] T draw_power_or_value(Draw& draw) noexcept {
    if (draw.boolean()) {
        int const exponent = draw.integer<int>(0, Highest);
        return T{1} << exponent;
    }
    return draw.magnitude<T>();
}

// The signed width also reaches the rejection of a value that is not
// positive, which the unsigned one cannot.
void fuzz_is_power_of_two_le(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    property(test, plan, "is_power_of_two_le agrees with its oracle at 32 bits", kRuns, [](Draw& draw) noexcept {
        std::uint32_t const unsigned_value = draw_power_or_value<std::uint32_t, 31>(draw);
        std::uint32_t const unsigned_bound = draw.magnitude<std::uint32_t>();
        std::int32_t const signed_value = draw_power_or_value<std::int32_t, 30>(draw);
        std::int32_t const signed_bound = draw.magnitude<std::int32_t>();
        return dc::is_power_of_two_le<std::uint32_t>(unsigned_value, unsigned_bound)
                == dco::is_power_of_two_le_oracle<std::uint32_t>(unsigned_value, unsigned_bound)
            && dc::is_power_of_two_le<std::int32_t>(signed_value, signed_bound)
                   == dco::is_power_of_two_le_oracle<std::int32_t>(signed_value, signed_bound);
    });
}

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, PropertyPlan const& plan) {
    fuzz_no_overflow_sum(test, plan);
    fuzz_is_power_of_two_le(test, plan);
    ::fixy::check::pass(test, "test_decide_fuzz: {} runs of each of two properties passed\n", kRuns.raw());
    return 0;
}
