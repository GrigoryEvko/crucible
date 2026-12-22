// The kernels of foundation/core/Product.h under test.

#include "kernel_matrices.h"
#include "kernel_units.h"

#include <fixy/Reductions.h>

#include <utility>

namespace crucible::test::order {

namespace {

template <class T>
void sum_products(KernelCall<T> const& call) noexcept {
    T const value =
        ::fixy::sum_products_by_tree(call.first, call.second).expect("the two runs of a product hold one count");
    with_output(call, [value](auto run) noexcept { ::fixy::fill(std::move(run), value); });
}

template <class T>
void sum_product_grains(KernelCall<T> const& call) noexcept {
    with_output(call, [&call](auto run) noexcept {
        ::fixy::sum_product_grains_by_tree(
            ::fixy::mint_product_grain_range<kGrain>(call.first, call.second, ::fixy::GrainId{0}, std::move(run))
                .expect("the output holds one value for each grain"));
    });
}

// Gives the output of a matrix product and its two factors in their roles to
// product, which gives the Result of a door.
template <class T, class Product>
void run_product(KernelCall<T> const& call, Product const& product) noexcept {
    with_output(call, [&call, &product](auto run) noexcept {
        auto output = output_matrix_of(call, std::move(run));
        product(
            output,
            ::fixy::side_as<::fixy::side::LeftFactor>(matrix_of(call.first, call.rows, call.depth, call.first_strides)),
            ::fixy::side_as<::fixy::side::RightFactor>(
                matrix_of(call.second, call.depth, call.columns, call.second_strides)))
            .expect("the sizes agree, and the output shares no element with a factor");
    });
}

template <class T>
void multiply(KernelCall<T> const& call) noexcept {
    run_product(call, [](auto& output, auto const& left, auto const& right) noexcept {
        return ::fixy::multiply_by_tree(output, left, right);
    });
}

template <class T>
void multiply_in_chains(KernelCall<T> const& call) noexcept {
    run_product(call, [](auto& output, auto const& left, auto const& right) noexcept {
        return ::fixy::multiply_by_fused_chains(output, left, right);
    });
}

template <class T>
void sum_strided_runs(KernelCall<T> const& call) noexcept {
    with_output(call, [&call](auto run) noexcept {
        auto output = output_run_of(call, std::move(run));
        ::fixy::sum_strided_runs_by_tree(output, matrix_of(call.first, call.rows, call.columns, call.first_strides))
            .expect("the sizes agree, and the output shares no element with the runs");
    });
}

template <class T>
[[nodiscard]] bool run_kernel_of(Kernel kernel, KernelCall<T> const& call) noexcept {
    if (kernel == Kernel::Dot) {
        sum_products(call);
    } else if (kernel == Kernel::DotGrains) {
        sum_product_grains(call);
    } else if (kernel == Kernel::Product) {
        multiply(call);
    } else if (kernel == Kernel::SumStridedRuns) {
        sum_strided_runs(call);
    } else if (kernel == Kernel::ChainedProduct) {
        multiply_in_chains(call);
    } else {
        return false;
    }
    return true;
}

}  // namespace

bool run_product_unit(Kernel kernel, KernelCall<float> const& call) noexcept { return run_kernel_of(kernel, call); }
bool run_product_unit(Kernel kernel, KernelCall<double> const& call) noexcept { return run_kernel_of(kernel, call); }

}  // namespace crucible::test::order
