// The model form of the check of the order (prove_case.h).
//
//   order_prover LIBRARY TABLE LEVEL TYPE FIRST LAST
//   order_prover LIBRARY TABLE LEVEL control
//
// LEVEL is v2, v3 or v4, TYPE is float or double, and FIRST and LAST are the
// numbers of the first and the last kernel of the run (kernel_call.h).  The
// word "last" as LAST names the last kernel of the type.  Each proved case of
// these kernels must be the stated order.  The second form runs
// the controls (controls.h), and each one must give its stated outcome.
//
// The control SumReadsTable has the right output for each input.  The
// processor form accepts it, and this form alone refuses it.

#include "controls.h"
#include "kernel_loader.h"
#include "order_cases.h"
#include "prove_case.h"
#include "run_on_processor.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <foundation/core/Parse.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace order = ::crucible::test::order;

struct Totals {
    std::size_t cases = 0;
    std::size_t failures = 0;
};

[[nodiscard]] ::fixy::CText argument(std::size_t place) noexcept {
    return ::fixy::os::args().get(place).expect("order_prover LIBRARY TABLE LEVEL TYPE FIRST LAST");
}

[[nodiscard]] order::X86Level level_argument() noexcept {
    ::fixy::TextView const text = argument(3).view();
    if (text == ::fixy::TextView{"v2"}) return order::X86Level::V2;
    if (text == ::fixy::TextView{"v3"}) return order::X86Level::V3;
    if (text == ::fixy::TextView{"v4"}) return order::X86Level::V4;
    ::fixy::fatal("the level is v2, v3 or v4");
}

[[nodiscard]] std::uint8_t number_argument(std::size_t place) noexcept {
    return ::foundation::core::parse<std::uint8_t>(argument(place).view()).expect("a kernel has a number");
}

// True for a case that the check must refuse.  x86-64-v2 has no fused
// multiply-add, so the library computes it there with integer operations on
// the bits of the values.  The check cannot judge these, and only the
// processor form checks such a case at this level.  A product in fused chains
// has a fused operation from the depth 2 on.
[[nodiscard]] constexpr bool is_refused_at(order::X86Level level, order::Case const& test) noexcept {
    return level == order::X86Level::V2
        && (test.kernel == order::Kernel::BackendAddScaledInPlace
            || (test.kernel == order::Kernel::ChainedProduct && test.depth >= 2));
}

// Proves each proved case of a kernel.  The kernel first runs one time on the
// processor, because its first call does the work of the first call of a
// thread, such as the claim of the slot of the thread.
template <class T, class Run>
void prove_kernel(order::OrderProver& prover, order::CallRig<T>& rig, order::Kernel kernel, Run const& run,
                  order::CodeEntry entry, Totals& totals) noexcept {
    bool has_run = false;
    order::X86Level const level = level_argument();
    order::for_each_case(kernel, [&](order::Case const& test) noexcept {
        if (!test.is_proved) return;
        bool const is_refused = is_refused_at(level, test);
        if (!has_run) {
            order::build_round(rig, test, 0);
            run(kernel, rig.call());
            has_run = true;
        }
        ++totals.cases;
        order::CaseProof const proof = prover.prove(rig, test, entry, static_cast<std::uint8_t>(kernel));
        bool const is_expected = is_refused ? proof.verdict == order::CaseVerdict::Refused
                                            : proof.verdict == order::CaseVerdict::Proved && proof.has_each_path;
        if (is_expected) return;
        ++totals.failures;
        ::fixy::report(::fixy::Sink::Err,
                       "kernel {} of {} bytes, {} rows, {} columns, depth {}: ", static_cast<std::uint32_t>(kernel),
                       sizeof(T), test.rows, test.columns, test.depth);
        if (proof.verdict == order::CaseVerdict::Proved && is_refused) {
            ::fixy::report(::fixy::Sink::Err, "the check proves a kernel of is_refused_at, so remove it there\n");
        } else if (proof.verdict == order::CaseVerdict::Proved) {
            ::fixy::report(::fixy::Sink::Err, "no oracle takes one of the paths of the statement\n");
        } else {
            prover.report(proof, order::kWidthOf<T>);
        }
    });
}

template <class T, class Run>
void prove_kernels(order::OrderProver& prover, Run const& run, order::CodeEntry entry, order::Kernel last_of_type,
                   Totals& totals) noexcept {
    order::CallRig<T> rig{};
    // The word "last" names the last kernel of the type, so a new kernel is in
    // the last part of its type with no change of the build.
    bool const is_open = argument(6).view() == ::fixy::TextView{"last"};
    std::uint8_t const last = is_open ? static_cast<std::uint8_t>(last_of_type) : number_argument(6);
    for (std::uint8_t number = number_argument(5); number <= last; ++number) {
        order::Kernel const kernel = ::fixy::enum_from<order::Kernel>(number).expect("the kernels have no gap");
        prove_kernel(prover, rig, kernel, run, entry, totals);
    }
}

void prove_controls(order::OrderProver& prover, Totals& totals) noexcept {
    order::CallRig<float> rig{};
    for (order::ControlCase const& control : order::kControls) {
        ++totals.cases;
        order::CaseProof const proof = prover.prove(rig, order::case_of(control), order::CodeEntry::RunControl,
                                                    static_cast<std::uint8_t>(control.control));
        if (static_cast<std::uint8_t>(proof.verdict) == static_cast<std::uint8_t>(control.model)) continue;
        ++totals.failures;
        ::fixy::report(::fixy::Sink::Err, "the control {} gives the verdict {}, and it must give {}\n", control.name,
                       static_cast<std::uint32_t>(proof.verdict), static_cast<std::uint32_t>(control.model));
        if (proof.verdict != order::CaseVerdict::Proved) prover.report(proof, order::Width::Single);
    }
}

}  // namespace

int main() {
    Totals totals{};
    order::with_kernel_library(argument(1), [&totals](auto const& library) noexcept {
        ::fixy::TextView const type = argument(4).view();
        if (type == ::fixy::TextView{"control"}) {
            auto const address = order::find_entry<decltype(order_control_address)>(library, "order_control_address");
            order::OrderProver prover{argument(2), order::CodeEntry::RunControl, address(), level_argument()};
            prove_controls(prover, totals);
            return;
        }
        auto const address = order::find_entry<decltype(order_entry_address)>(library, "order_entry_address");
        order::OrderProver prover{argument(2), order::CodeEntry::RunFloat, address(), level_argument()};
        if (type == ::fixy::TextView{"float"}) {
            auto const run = order::find_entry<decltype(order_run_float)>(library, "order_run_float");
            prove_kernels<float>(prover, run, order::CodeEntry::RunFloat, order::kLastFloatKernel, totals);
        } else {
            auto const run = order::find_entry<decltype(order_run_double)>(library, "order_run_double");
            prove_kernels<double>(prover, run, order::CodeEntry::RunDouble, order::kLastDoubleKernel, totals);
        }
    });
    CRUCIBLE_TEST_ASSERT(order::kOrderTest, totals.failures == 0);
    ::fixy::check::pass(order::kOrderTest, "order_prover: {} cases have their verdicts\n", totals.cases);
    return 0;
}
