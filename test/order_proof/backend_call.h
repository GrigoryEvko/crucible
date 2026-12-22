#pragma once

// The call of a kernel of crucible/mimic/cpu/Kernels.h under an FP scope of the
// IEEE mode and a kernel context, for the units of the backend.

#include "kernel_matrices.h"
#include "kernel_units.h"

#include <crucible/mimic/cpu/Kernels.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/core/FpMode.h>
#include <foundation/os/FpControl.h>

#include <utility>

namespace crucible::test::order {

// The brand of the kernel contexts of the units.
struct OrderKernelBrand final {};

using OrderKernelCtx = ::fixy::Kernel<OrderKernelBrand, ::foundation::core::kFpModeIeee>;

// Calls body(ctx, run) with a kernel context and the run of the output.
template <class Body>
void with_kernel_output(KernelCall<float> const& call, Body const& body) noexcept {
    namespace os = ::foundation::os;
    constexpr auto mode = ::foundation::core::kFpModeIeee;
    os::with_fp_scope<mode>([&call, &body](os::FpScope<mode> const& scope) noexcept {
        OrderKernelCtx const ctx = ::fixy::mint_kernel_context<OrderKernelBrand>(scope);
        with_output(call, [&call, &body, &ctx](auto run) noexcept { body(ctx, std::move(run)); });
    });
}

// Runs the kernel into the output matrix of the call, with the inputs.
template <class Backend, class... Inputs>
void run_into_output(KernelCall<float> const& call, Backend const& backend, Inputs const&... inputs) noexcept {
    with_kernel_output(call, [&](OrderKernelCtx const& ctx, auto run) noexcept {
        auto output = output_matrix_of(call, std::move(run));
        ::fixy::run_kernel(ctx, backend, output, inputs...);
    });
}

// The inputs of the sizes of the output.
[[nodiscard]] inline ::fixy::StridedView<float const, 2> first_of(KernelCall<float> const& call) noexcept {
    return matrix_of(call.first, call.rows, call.columns, call.first_strides);
}
[[nodiscard]] inline ::fixy::StridedView<float const, 2> second_of(KernelCall<float> const& call) noexcept {
    return matrix_of(call.second, call.rows, call.columns, call.second_strides);
}
[[nodiscard]] inline ::fixy::StridedView<float const, 2> third_of(KernelCall<float> const& call) noexcept {
    return matrix_of(call.third, call.rows, call.columns, call.third_strides);
}

// The scalar of the call, such as a threshold.
[[nodiscard]] inline float scalar_of(KernelCall<float> const& call) noexcept {
    return *call.scalar.get(0).expect("the call holds its scalar");
}

}  // namespace crucible::test::order
