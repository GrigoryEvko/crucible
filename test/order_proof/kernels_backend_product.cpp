// The products and the sums of crucible/mimic/cpu/Kernels.h under test.

#include "backend_call.h"

#include <crucible/mimic/cpu/Kernels.h>
#include <fixy/Core.h>

#include <utility>

namespace crucible::test::order {

namespace {

namespace cpu = ::crucible::mimic::cpu;

// The factors of a product in their roles.
[[nodiscard]] auto left_factor_of(KernelCall<float> const& call) noexcept {
    return ::fixy::side_as<::fixy::side::LeftFactor>(matrix_of(call.first, call.rows, call.depth, call.first_strides));
}
[[nodiscard]] auto right_factor_of(KernelCall<float> const& call) noexcept {
    return ::fixy::side_as<::fixy::side::RightFactor>(
        matrix_of(call.second, call.depth, call.columns, call.second_strides));
}

// The sum of each element of the first input, into the one output.  The
// output takes the sizes [1, 1], and the input takes the sizes of the call.
void sum_all(KernelCall<float> const& call) noexcept {
    KernelCall<float> one = call;
    one.rows = 1;
    one.columns = 1;
    run_into_output(one, cpu::sum_all, first_of(call));
}

void sum_leading(KernelCall<float> const& call) noexcept {
    with_kernel_output(call, [&call](OrderKernelCtx const& ctx, auto run) noexcept {
        auto output = output_run_of(call, std::move(run));
        ::fixy::run_kernel(ctx, cpu::sum_leading, output, first_of(call));
    });
}

}  // namespace

bool run_backend_product_unit(Kernel kernel, KernelCall<float> const& call) noexcept {
    if (kernel == Kernel::BackendMultiply) {
        run_into_output(call, cpu::multiply, left_factor_of(call), right_factor_of(call));
    } else if (kernel == Kernel::BackendMultiplyAddBias) {
        run_into_output(call, cpu::multiply_add_bias, left_factor_of(call), right_factor_of(call),
                        ::fixy::side_as<cpu::side::Bias>(third_of(call)));
    } else if (kernel == Kernel::BackendSumAll) {
        sum_all(call);
    } else if (kernel == Kernel::BackendSumLeading) {
        sum_leading(call);
    } else {
        return false;
    }
    return true;
}

}  // namespace crucible::test::order
