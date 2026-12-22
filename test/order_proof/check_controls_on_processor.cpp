// The controls of the processor form of the check of the order (controls.h).
//
//   order_check_controls_on_processor LIBRARY
//
// Each wrong control must give a wrong output or a segmentation fault in one
// of the rounds, and each right control must agree in each round.  The control
// SumReadsTable is right for each input, so this form accepts it, and the
// model form alone refuses it.  A control of an instruction that the host does
// not have does not run, and the test names it.

#include "controls.h"
#include "kernel_loader.h"
#include "run_on_processor.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>
#include <fixy/os/Signal.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/X86Level.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace order = ::crucible::test::order;

// The rounds of each control.  A control has one case, so it takes more rounds
// than a case of a kernel.
constexpr std::uint64_t kRounds = 128;

// Runs the rounds of a control, and gives the first verdict that is no
// agreement.
template <class Run>
[[nodiscard]] order::ProcessorVerdict run_rounds(order::ControlCase const& control, Run const& run) noexcept {
    order::CallRig<float> rig{};
    for (std::uint64_t round = 0; round < kRounds; ++round) {
        order::build_round(rig, order::case_of(control), round);
        order::Disagreement wrong{};
        order::ProcessorVerdict const verdict = order::compare_run(
            rig, [&run, &control](order::KernelCall<float> const& call) noexcept { run(control.control, call); },
            wrong);
        if (verdict != order::ProcessorVerdict::Agrees) return verdict;
    }
    return order::ProcessorVerdict::Agrees;
}

// The bit AVX512_BF16 of the word EAX of the subleaf 1 of leaf 7 of CPUID.
constexpr std::uint32_t kBfloatBit = std::uint32_t{1} << 5;

// True when the host has the instruction of the control.
[[nodiscard]] bool can_run(order::Control control) noexcept {
    namespace os = ::foundation::os;
    if (control != order::Control::DotOfBfloat) return true;
    return os::runs_x86_vector_extension(os::read_x86_feature_words(), os::X86VectorExtension::avx512f)
        && (os::read_cpuid(7, 1).eax & kBfloatBit) != 0;
}

// Checks one control, and gives true when the check saw what it must see.
template <class Run>
[[nodiscard]] bool is_seen(order::ControlCase const& control, Run const& run) noexcept {
    if (control.processor == order::ProcessorOutcome::Faults) {
        ::fixy::check::expect_dies_by(
            order::kOrderTest, [&control, &run] noexcept { static_cast<void>(run_rounds(control, run)); },
            ::fixy::signal::FatalSignal::segmentation_fault);
        return true;
    }
    order::ProcessorVerdict const verdict = run_rounds(control, run);
    order::ProcessorVerdict const wanted = control.processor == order::ProcessorOutcome::Agrees
                                             ? order::ProcessorVerdict::Agrees
                                             : order::ProcessorVerdict::WrongOutput;
    if (verdict == wanted) return true;
    ::fixy::report(::fixy::Sink::Err, "the control {} gives the verdict {}, and it must give {}\n", control.name,
                   static_cast<std::uint32_t>(verdict), static_cast<std::uint32_t>(wanted));
    return false;
}

}  // namespace

int main() {
    std::size_t unseen = 0;
    order::with_kernel_library(
        ::fixy::os::args().get(1).expect("the first argument is the path of the library of the controls"),
        [&unseen](auto const& library) noexcept {
            auto const run = order::find_entry<decltype(order_run_control)>(library, "order_run_control");
            for (order::ControlCase const& control : order::kControls) {
                if (!can_run(control.control)) {
                    ::fixy::report(::fixy::Sink::Out, "the host has no instruction of the control {}\n", control.name);
                    continue;
                }
                if (!is_seen(control, run)) ++unseen;
            }
        });
    CRUCIBLE_TEST_ASSERT(order::kOrderTest, unseen == 0);
    ::fixy::check::pass(order::kOrderTest, "order_check_controls_on_processor: each control gives its verdict\n");
    return 0;
}
