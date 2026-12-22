// The processor form of the check of the order (run_on_processor.h).
//
//   order_check_on_processor LIBRARY
//
// Each case of each kernel of the library runs with each draw at each end of
// its regions.  The test reports the first disagreements and ends with a
// failure.  An access past an end of a buffer and a write into an input end
// the process by a segmentation fault.

#include "kernel_loader.h"
#include "order_cases.h"
#include "run_on_processor.h"

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/os/Args.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace order = ::crucible::test::order;

// The disagreements that the test reports in full.
constexpr std::size_t kReported = 8;

struct Totals {
    std::size_t cases = 0;
    std::size_t wrong = 0;
};

void report_wrong(order::Case const& test, std::uint64_t round, std::size_t bytes, order::ProcessorVerdict verdict,
                  order::Disagreement const& wrong) noexcept {
    ::fixy::report(::fixy::Sink::Err, "kernel {} of {} bytes, {} rows, {} columns, depth {}, round {}: ",
                   static_cast<std::uint32_t>(test.kernel), bytes, test.rows, test.columns, test.depth, round);
    if (verdict == order::ProcessorVerdict::ChangedControl) {
        ::fixy::report(::fixy::Sink::Err, "the call changed the floating-point control\n");
    } else {
        ::fixy::report(::fixy::Sink::Err, "output {} is 0x{}, and the header states 0x{}\n", wrong.element,
                       ::fixy::Hex<16>{wrong.found}, ::fixy::Hex<16>{wrong.stated});
    }
}

// Runs each case of each kernel to the last one through run(kernel, call).
template <class T, class Run>
void check_kernels(order::Kernel last, Run const& run, Totals& totals) noexcept {
    order::CallRig<T> rig{};
    for (std::uint8_t number = 0; number <= static_cast<std::uint8_t>(last); ++number) {
        order::Kernel const kernel = ::fixy::enum_from<order::Kernel>(number).expect("the kernels have no gap");
        order::for_each_case(kernel, [&](order::Case const& test) noexcept {
            ++totals.cases;
            for (std::uint64_t round = 0; round < 2 * order::kDraws; ++round) {
                order::build_round(rig, test, round);
                order::Disagreement wrong{};
                order::ProcessorVerdict const verdict = order::compare_run(
                    rig, [&run, kernel](order::KernelCall<T> const& call) noexcept { run(kernel, call); }, wrong);
                if (verdict == order::ProcessorVerdict::Agrees) continue;
                if (totals.wrong++ < kReported) report_wrong(test, round, sizeof(T), verdict, wrong);
            }
        });
    }
}

}  // namespace

int main() {
    Totals totals{};
    order::with_kernel_library(
        ::fixy::os::args().get(1).expect("the first argument is the path of a library of kernels"),
        [&totals](auto const& library) noexcept {
            auto const run_float = order::find_entry<decltype(order_run_float)>(library, "order_run_float");
            auto const run_double = order::find_entry<decltype(order_run_double)>(library, "order_run_double");
            check_kernels<float>(order::kLastFloatKernel, run_float, totals);
            check_kernels<double>(order::kLastDoubleKernel, run_double, totals);
        });
    CRUCIBLE_TEST_ASSERT(order::kOrderTest, totals.wrong == 0);
    ::fixy::check::pass(order::kOrderTest, "order_check_on_processor: {} cases agree with the stated orders\n",
                        totals.cases);
    return 0;
}
