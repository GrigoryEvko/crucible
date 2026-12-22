#pragma once

// The call of a kernel across the edge of a library of kernels.
//
// The kernels under test compile into one shared library for each level of the
// machine.  Each library exports the entries at the end of this header.  An
// entry takes the kernel and the buffers of one call.  The inputs are Views.
// The output is a plain address, because each frame that lends a ViewMut
// belongs to one side of the edge.

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::order {

// The kernels of a library: the forms of foundation/core/Reduce.h, Scan.h and
// Product.h, and then the kernels of crucible/mimic/cpu/Kernels.h, which
// exist for float only.
enum class Kernel : std::uint8_t {
    Sum,
    SumInTwoLanes,
    SumInFourLanes,
    SumInEightLanes,
    SumInSixteenLanes,
    SumInThirtyTwoLanes,
    Reduce,
    SumRuns,
    SumSegments,
    ReduceSegments,
    SumGrains,
    DotGrains,
    ScanInclusiveSums,
    ScanExclusiveSums,
    ScanInclusive,
    ScanExclusive,
    ScanExclusiveInPlace,
    ScanInclusiveGrains,
    ScanExclusiveGrains,
    Dot,
    Product,
    SumStridedRuns,
    BackendMultiply,
    BackendMultiplyAddBias,
    BackendClampBelowAtZero,
    BackendZeroAtOrBelowThreshold,
    BackendSquareDifference,
    BackendDivideInPlace,
    BackendScaleProductOfDifference,
    BackendFill,
    BackendAddScaledInPlace,
    BackendSumAll,
    BackendSumLeading,
    // A matrix product in chains of kChainLeaves fused operations, with the
    // tree over the chains.  Only the library of the controls holds one.
    ChainedProduct,
};

// The last kernel that a library of kernels holds for float and for double.
inline constexpr Kernel kLastFloatKernel = Kernel::BackendSumLeading;
inline constexpr Kernel kLastDoubleKernel = Kernel::SumStridedRuns;

// The leaves of one chain of a chained product.
inline constexpr std::size_t kChainLeaves = 16;

// The elements of each grain of the grain forms.
inline constexpr std::size_t kGrain = 32;

// The largest count of the runs of a call.
inline constexpr std::size_t kMaxRuns = 33;

// The strides of a matrix, in elements: from a row to the next, and from a
// column to the next.
struct Strides {
    std::size_t row = 0;
    std::size_t column = 0;
};

// The buffers and the sizes of one call.  A kernel reads the parts that it
// needs.  rows and columns are the sizes of the output of a matrix form, and
// depth is the count of the products of one output.  columns is the count of
// the elements of a form of one run, and rows is the count of the runs, or of
// the segments, of a form of more.
template <class T>
struct KernelCall {
    ::fixy::View<T const> first{};
    ::fixy::View<T const> second{};
    ::fixy::View<T const> third{};
    ::fixy::View<T const> scalar{};
    ::fixy::View<::fixy::View<T const> const> runs{};
    ::fixy::View<std::size_t const> offsets{};
    std::uint64_t output_address = 0;
    std::size_t output_count = 0;
    std::size_t rows = 0;
    std::size_t columns = 0;
    std::size_t depth = 0;
    Strides first_strides{};
    Strides second_strides{};
    Strides third_strides{};
    Strides output_strides{};
};

}  // namespace crucible::test::order

extern "C" {

// Runs the kernel on the buffers of the call.  A kernel that the library does
// not hold, and a call that the kernel refuses, end the process.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[dlsym-finds-kernel]: dlsym finds each entry of a library of kernels by its C name")
[[gnu::visibility("default")]] void order_run_float(::crucible::test::order::Kernel kernel,
                                                    ::crucible::test::order::KernelCall<float> const& call) noexcept;
[[gnu::visibility("default")]] void order_run_double(::crucible::test::order::Kernel kernel,
                                                     ::crucible::test::order::KernelCall<double> const& call) noexcept;

// The address of order_run_float in this process.
[[gnu::visibility("default")]] std::uint64_t order_entry_address() noexcept;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // extern "C"
