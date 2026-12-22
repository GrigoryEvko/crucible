// The entries of a library of kernels (kernel_call.h).

#include "kernel_units.h"

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstdint>

namespace order = ::crucible::test::order;

void order_run_float(order::Kernel kernel, order::KernelCall<float> const& call) noexcept {
    bool const is_run = order::run_reduce_unit(kernel, call) || order::run_scan_unit(kernel, call)
                     || order::run_product_unit(kernel, call) || order::run_backend_product_unit(kernel, call)
                     || order::run_backend_select_unit(kernel, call) || order::run_backend_difference_unit(kernel, call)
                     || order::run_backend_scale_unit(kernel, call);
    if (!is_run) ::fixy::fatal("the library holds no kernel {} of float", static_cast<std::uint32_t>(kernel));
}

void order_run_double(order::Kernel kernel, order::KernelCall<double> const& call) noexcept {
    bool const is_run = order::run_reduce_unit(kernel, call) || order::run_scan_unit(kernel, call)
                     || order::run_product_unit(kernel, call);
    if (!is_run) ::fixy::fatal("the library holds no kernel {} of double", static_cast<std::uint32_t>(kernel));
}

std::uint64_t order_entry_address() noexcept {
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[kernel-entry-address]: the model steps the entry at its address")
    return __builtin_bit_cast(std::uint64_t, &order_run_float);
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
}
