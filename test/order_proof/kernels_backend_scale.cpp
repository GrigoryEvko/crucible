// The kernels of crucible/mimic/cpu/Kernels.h that scale their output in place
// or square a difference, under test.

#include "backend_call.h"

#include <crucible/mimic/cpu/Kernels.h>
#include <fixy/Core.h>

namespace crucible::test::order {

namespace cpu = ::crucible::mimic::cpu;

bool run_backend_scale_unit(Kernel kernel, KernelCall<float> const& call) noexcept {
    if (kernel == Kernel::BackendDivideInPlace) {
        run_into_output(call, cpu::divide_in_place, ::fixy::side_as<cpu::side::Denominator>(scalar_of(call)));
    } else if (kernel == Kernel::BackendAddScaledInPlace) {
        run_into_output(call, cpu::add_scaled_in_place, ::fixy::side_as<cpu::side::Scale>(scalar_of(call)),
                        ::fixy::side_as<cpu::side::Other>(first_of(call)));
    } else if (kernel == Kernel::BackendSquareDifference) {
        run_into_output(call, cpu::square_difference, ::fixy::side_as<cpu::side::Minuend>(first_of(call)),
                        ::fixy::side_as<cpu::side::Subtrahend>(second_of(call)));
    } else {
        return false;
    }
    return true;
}

}  // namespace crucible::test::order
