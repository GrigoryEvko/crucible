// The kernels of foundation/core/Scan.h under test.

#include "kernel_units.h"

#include <fixy/Reductions.h>

#include <cstddef>
#include <utility>

namespace crucible::test::order {

namespace {

// The combine of a caller, for the forms that take one.
struct CallerAdd final {
    template <class T>
    [[nodiscard]] T operator()(T const& left, T const& right) const noexcept {
        return left + right;
    }
};

// Ends the process for the refusal that no call of the test gives.
template <class Outcome>
void expect_apart(Outcome outcome) noexcept {
    std::move(outcome).expect("the input and the output hold one count and share no element");
}

template <class T>
void scan_exclusive_of_caller(KernelCall<T> const& call) noexcept {
    with_output(call, [&call](auto run) noexcept {
        T const empty = *call.scalar.get(0).expect("the call holds the empty value");
        expect_apart(::fixy::scan_exclusive(call.first, std::move(run), empty, CallerAdd{}));
    });
}

// The scan of each grain with its carry, which the second input holds.
template <class T, class Scan>
void scan_grains(KernelCall<T> const& call, Scan const& scan) noexcept {
    with_output(call, [&call, &scan](auto run) noexcept {
        scan(::fixy::mint_scan_grain_range<kGrain>(call.first, ::fixy::GrainId{0},
                                                   ::fixy::side_as<::fixy::side::Carries>(call.second), std::move(run))
                 .expect("the output holds one value for each element of the grains"));
    });
}

template <class T>
[[nodiscard]] bool run_kernel_of(Kernel kernel, KernelCall<T> const& call) noexcept {
    if (kernel == Kernel::ScanInclusiveSums) {
        with_output(call, [&call](auto run) noexcept {
            expect_apart(::fixy::scan_inclusive_sums(call.first, std::move(run)));
        });
    } else if (kernel == Kernel::ScanExclusiveSums) {
        with_output(call, [&call](auto run) noexcept {
            expect_apart(::fixy::scan_exclusive_sums(call.first, std::move(run)));
        });
    } else if (kernel == Kernel::ScanInclusive) {
        with_output(call, [&call](auto run) noexcept {
            expect_apart(::fixy::scan_inclusive(call.first, std::move(run), CallerAdd{}));
        });
    } else if (kernel == Kernel::ScanExclusive) {
        scan_exclusive_of_caller(call);
    } else if (kernel == Kernel::ScanExclusiveInPlace) {
        with_output(call, [](auto run) noexcept { ::fixy::scan_exclusive_sums_in_place(std::move(run)); });
    } else if (kernel == Kernel::ScanInclusiveGrains) {
        scan_grains(call, [](auto range) noexcept { ::fixy::scan_inclusive_sum_grains(std::move(range)); });
    } else if (kernel == Kernel::ScanExclusiveGrains) {
        scan_grains(call, [](auto range) noexcept { ::fixy::scan_exclusive_sum_grains(std::move(range)); });
    } else {
        return false;
    }
    return true;
}

}  // namespace

bool run_scan_unit(Kernel kernel, KernelCall<float> const& call) noexcept { return run_kernel_of(kernel, call); }
bool run_scan_unit(Kernel kernel, KernelCall<double> const& call) noexcept { return run_kernel_of(kernel, call); }

}  // namespace crucible::test::order
