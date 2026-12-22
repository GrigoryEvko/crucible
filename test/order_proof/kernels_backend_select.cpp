// The kernels of crucible/mimic/cpu/Kernels.h that select a value or fill the
// output, under test.

#include "backend_call.h"

#include <crucible/mimic/cpu/Kernels.h>
#include <fixy/Core.h>

namespace crucible::test::order {

namespace cpu = ::crucible::mimic::cpu;

bool run_backend_select_unit(Kernel kernel, KernelCall<float> const& call) noexcept {
    if (kernel == Kernel::BackendClampBelowAtZero) {
        run_into_output(call, cpu::clamp_below_at_zero, first_of(call));
    } else if (kernel == Kernel::BackendZeroAtOrBelowThreshold) {
        run_into_output(call, cpu::zero_at_or_below_threshold, ::fixy::side_as<cpu::side::Value>(first_of(call)),
                        ::fixy::side_as<cpu::side::Gate>(second_of(call)),
                        ::fixy::side_as<cpu::side::Threshold>(scalar_of(call)));
    } else if (kernel == Kernel::BackendFill) {
        run_into_output(call, cpu::fill, ::fixy::side_as<cpu::side::FillValue>(scalar_of(call)));
    } else {
        return false;
    }
    return true;
}

}  // namespace crucible::test::order
