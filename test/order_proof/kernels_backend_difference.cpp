// The kernel scale_product_of_difference of crucible/mimic/cpu/Kernels.h under
// test.  Each of its three strided inputs doubles the forms of its loop, so its
// compile is the most expensive one of the library, and it has its own unit.

#include "backend_call.h"

#include <crucible/mimic/cpu/Kernels.h>
#include <fixy/Core.h>

namespace crucible::test::order {

namespace cpu = ::crucible::mimic::cpu;

bool run_backend_difference_unit(Kernel kernel, KernelCall<float> const& call) noexcept {
    if (kernel != Kernel::BackendScaleProductOfDifference) return false;
    run_into_output(call, cpu::scale_product_of_difference, ::fixy::side_as<cpu::side::Minuend>(first_of(call)),
                    ::fixy::side_as<cpu::side::Subtrahend>(second_of(call)),
                    ::fixy::side_as<cpu::side::Scale>(scalar_of(call)),
                    ::fixy::side_as<cpu::side::Factor>(third_of(call)));
    return true;
}

}  // namespace crucible::test::order
