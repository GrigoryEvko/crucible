#pragma once

// The units of a library of kernels, and the output of a call that each unit
// writes.  Each unit holds the kernels of one header of the library, or a part
// of the kernels of the backend, whose compile is the most expensive.  So the
// units of a level compile at the same time, and each one stays below the
// limit of a compile.

#include "host_memory.h"
#include "kernel_call.h"

#include <fixy/Core.h>

namespace crucible::test::order {

// Each unit runs the kernel when it holds it, and gives false otherwise.
[[nodiscard]] bool run_reduce_unit(Kernel kernel, KernelCall<float> const& call) noexcept;
[[nodiscard]] bool run_reduce_unit(Kernel kernel, KernelCall<double> const& call) noexcept;
[[nodiscard]] bool run_scan_unit(Kernel kernel, KernelCall<float> const& call) noexcept;
[[nodiscard]] bool run_scan_unit(Kernel kernel, KernelCall<double> const& call) noexcept;
[[nodiscard]] bool run_product_unit(Kernel kernel, KernelCall<float> const& call) noexcept;
[[nodiscard]] bool run_product_unit(Kernel kernel, KernelCall<double> const& call) noexcept;
[[nodiscard]] bool run_backend_product_unit(Kernel kernel, KernelCall<float> const& call) noexcept;
[[nodiscard]] bool run_backend_select_unit(Kernel kernel, KernelCall<float> const& call) noexcept;
[[nodiscard]] bool run_backend_difference_unit(Kernel kernel, KernelCall<float> const& call) noexcept;
[[nodiscard]] bool run_backend_scale_unit(Kernel kernel, KernelCall<float> const& call) noexcept;

// Calls body with the ViewMut of the output elements of the call.
template <class T, class Body>
void with_output(KernelCall<T> const& call, Body const& body) noexcept {
    write_at<T>(call.output_address, call.output_count, body);
}

}  // namespace crucible::test::order
