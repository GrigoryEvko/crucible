// The kernels of foundation/core/Reduce.h under test.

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

// Writes the one element of the output.
template <class T>
void write_one(KernelCall<T> const& call, T value) noexcept {
    with_output(call, [value](auto run) noexcept { ::fixy::fill(std::move(run), value); });
}

// The scalar of the call, such as the value of an empty segment.
template <class T>
[[nodiscard]] T scalar_of(KernelCall<T> const& call) noexcept {
    return *call.scalar.get(0).expect("the call holds its scalar");
}

template <class T>
void sum_runs(KernelCall<T> const& call) noexcept {
    with_output(call, [&call](auto run) noexcept {
        ::fixy::sum_runs_by_tree(call.runs, std::move(run)).expect("each run holds the count of the sums");
    });
}

template <class T>
void sum_segments(KernelCall<T> const& call) noexcept {
    with_output(call, [&call](auto run) noexcept {
        ::fixy::sum_segments_by_tree(call.first, call.offsets, std::move(run)).expect("the offsets are in order");
    });
}

template <class T>
void reduce_segments(KernelCall<T> const& call) noexcept {
    with_output(call, [&call](auto run) noexcept {
        ::fixy::reduce_segments_by_tree(call.first, call.offsets, std::move(run), scalar_of(call), CallerAdd{})
            .expect("the offsets are in order");
    });
}

template <class T>
void sum_grains(KernelCall<T> const& call) noexcept {
    with_output(call, [&call](auto run) noexcept {
        ::fixy::sum_grains_by_tree(::fixy::mint_grain_range<kGrain>(call.first, ::fixy::GrainId{0}, std::move(run))
                                       .expect("the output holds one value for each grain"));
    });
}

template <class T>
[[nodiscard]] bool run_kernel_of(Kernel kernel, KernelCall<T> const& call) noexcept {
    if (kernel == Kernel::Sum) {
        write_one(call, ::fixy::sum_by_tree(call.first));
    } else if (kernel == Kernel::SumInTwoLanes) {
        write_one(call, ::fixy::sum_by_tree_in_lanes<2>(call.first));
    } else if (kernel == Kernel::SumInFourLanes) {
        write_one(call, ::fixy::sum_by_tree_in_lanes<4>(call.first));
    } else if (kernel == Kernel::SumInEightLanes) {
        write_one(call, ::fixy::sum_by_tree_in_lanes<8>(call.first));
    } else if (kernel == Kernel::SumInSixteenLanes) {
        write_one(call, ::fixy::sum_by_tree_in_lanes<16>(call.first));
    } else if (kernel == Kernel::SumInThirtyTwoLanes) {
        write_one(call, ::fixy::sum_by_tree_in_lanes<32>(call.first));
    } else if (kernel == Kernel::Reduce) {
        write_one(call, ::fixy::reduce_by_tree(call.first, CallerAdd{}).expect("the run holds an element"));
    } else if (kernel == Kernel::SumRuns) {
        sum_runs(call);
    } else if (kernel == Kernel::SumSegments) {
        sum_segments(call);
    } else if (kernel == Kernel::ReduceSegments) {
        reduce_segments(call);
    } else if (kernel == Kernel::SumGrains) {
        sum_grains(call);
    } else {
        return false;
    }
    return true;
}

}  // namespace

bool run_reduce_unit(Kernel kernel, KernelCall<float> const& call) noexcept { return run_kernel_of(kernel, call); }
bool run_reduce_unit(Kernel kernel, KernelCall<double> const& call) noexcept { return run_kernel_of(kernel, call); }

}  // namespace crucible::test::order
