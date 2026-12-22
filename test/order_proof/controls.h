#pragma once

// The controls of the check of the order: small kernels with a known fault,
// and the right kernels beside them.  A form of the check that accepts a wrong
// control sees nothing, so its verdict on the real kernels proves nothing.
//
// The sum controls state (x0 + x1) + (x2 + x3) with the canonical NaN, the
// product controls state x0 * y0 + x1 * y1 with the canonical NaN, and the
// chain controls state a matrix product in fused chains (combine_fused_chains of
// foundation/core/Product.h).

#include "kernel_call.h"
#include "order_cases.h"

#include <fixy/Core.h>
#include <fixy/Reductions.h>
#include <foundation/Quarantine.h>

#include <cstdint>

namespace crucible::test::order {

enum class Control : std::uint8_t {
    ChainsRight,
    // Two sums for each output, one of the even products and one of the odd.
    ChainsOfEvenAndOdd,
    // The right kernel, and then a swap of two outputs.
    ChainsWithSwappedLanes,
    SumRight,
    // The operands of each add in the other order.
    SumCommuted,
    // ((x0 + x1) + x2) + x3.
    SumFolded,
    // (x0 + x2) + (x1 + x3), the order of a loop over vectors.
    SumVertical,
    // An initial value of +0.
    SumFromZero,
    // The NaN of the adds, with its payload.
    SumWithPayload,
    // A NaN test that also takes an infinity.
    SumTakesInfinityForNan,
    SumOfMagnitude,
    // A NaN test of the value with its sign changed.
    SumTestsNegatedValue,
    // A branch on the signs of the inputs.
    SumBranchesOnSigns,
    // A test of one bit of the exponent.
    SumTestsExponentBit,
    // A compare of two inputs as integers.
    SumComparesIntegers,
    // A read of a table at an index from the bits of an input.  Each entry of
    // the table gives the right sum, so only the address depends on the data.
    SumReadsTable,
    SumByReciprocalEstimate,
    SumReadsPastEnd,
    // The adds under a flush of subnormal values to zero.
    SumUnderFlush,
    SumWritesInput,
    // A blend that picks its lanes by the signs of an input.
    SumBlendsBySign,
    DotRight,
    // One fused operation in the place of a product and an add.
    DotFused,
    // The product of two pairs of bfloat16 values.
    DotOfBfloat,
};

// What the processor form must find for a control.
enum class ProcessorOutcome : std::uint8_t {
    Agrees,
    WrongOutput,
    // A segmentation fault: a touch of a guard, or a write into an input.
    Faults,
};

// What the model form must find for a control.
enum class ModelOutcome : std::uint8_t {
    Proved,
    WrongOrder,
    // An instruction that the check cannot judge, or an access outside of the
    // buffers.
    Refused,
};

struct ControlCase {
    Control control = Control::ChainsRight;
    ::fixy::TextView name{};
    // The statement and the buffers of the control.
    Kernel kernel = Kernel::Sum;
    ProcessorOutcome processor = ProcessorOutcome::Agrees;
    ModelOutcome model = ModelOutcome::Proved;
};

// The case of a control, with its sizes.
[[nodiscard]] constexpr Case case_of(ControlCase const& control) noexcept {
    if (control.kernel == Kernel::ChainedProduct) {
        return Case{.kernel = control.kernel,
                    .rows = 4,
                    .columns = 16,
                    .depth = 4 * ::fixy::fused_chain_length,
                    .first = Layout::Columns,
                    .is_proved = true};
    }
    return Case{
        .kernel = control.kernel, .rows = 1, .columns = control.kernel == Kernel::Sum ? 4u : 2u, .is_proved = true};
}

inline constexpr ::fixy::FixedArray<ControlCase, 24> kControls{
    ControlCase{Control::ChainsRight, "ChainsRight", Kernel::ChainedProduct, ProcessorOutcome::Agrees,
                ModelOutcome::Proved},
    ControlCase{Control::ChainsOfEvenAndOdd, "ChainsOfEvenAndOdd", Kernel::ChainedProduct,
                ProcessorOutcome::WrongOutput, ModelOutcome::WrongOrder},
    ControlCase{Control::ChainsWithSwappedLanes, "ChainsWithSwappedLanes", Kernel::ChainedProduct,
                ProcessorOutcome::WrongOutput, ModelOutcome::WrongOrder},
    ControlCase{Control::SumRight, "SumRight", Kernel::Sum, ProcessorOutcome::Agrees, ModelOutcome::Proved},
    ControlCase{Control::SumCommuted, "SumCommuted", Kernel::Sum, ProcessorOutcome::Agrees, ModelOutcome::Proved},
    ControlCase{Control::SumFolded, "SumFolded", Kernel::Sum, ProcessorOutcome::WrongOutput, ModelOutcome::WrongOrder},
    ControlCase{Control::SumVertical, "SumVertical", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::WrongOrder},
    ControlCase{Control::SumFromZero, "SumFromZero", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::WrongOrder},
    ControlCase{Control::SumWithPayload, "SumWithPayload", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::WrongOrder},
    ControlCase{Control::SumTakesInfinityForNan, "SumTakesInfinityForNan", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    ControlCase{Control::SumOfMagnitude, "SumOfMagnitude", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::WrongOrder},
    ControlCase{Control::SumTestsNegatedValue, "SumTestsNegatedValue", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    ControlCase{Control::SumBranchesOnSigns, "SumBranchesOnSigns", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    ControlCase{Control::SumTestsExponentBit, "SumTestsExponentBit", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    ControlCase{Control::SumComparesIntegers, "SumComparesIntegers", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    // The output is right for each input, so the processor form accepts it.
    // The model form alone refuses it, because an address depends on the data.
    ControlCase{Control::SumReadsTable, "SumReadsTable", Kernel::Sum, ProcessorOutcome::Agrees, ModelOutcome::Refused},
    ControlCase{Control::SumByReciprocalEstimate, "SumByReciprocalEstimate", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    ControlCase{Control::SumReadsPastEnd, "SumReadsPastEnd", Kernel::Sum, ProcessorOutcome::Faults,
                ModelOutcome::Refused},
    ControlCase{Control::SumUnderFlush, "SumUnderFlush", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    ControlCase{Control::SumWritesInput, "SumWritesInput", Kernel::Sum, ProcessorOutcome::Faults,
                ModelOutcome::Refused},
    ControlCase{Control::SumBlendsBySign, "SumBlendsBySign", Kernel::Sum, ProcessorOutcome::WrongOutput,
                ModelOutcome::Refused},
    ControlCase{Control::DotRight, "DotRight", Kernel::Dot, ProcessorOutcome::Agrees, ModelOutcome::Proved},
    ControlCase{Control::DotFused, "DotFused", Kernel::Dot, ProcessorOutcome::WrongOutput, ModelOutcome::WrongOrder},
    ControlCase{Control::DotOfBfloat, "DotOfBfloat", Kernel::Dot, ProcessorOutcome::WrongOutput, ModelOutcome::Refused},
};

}  // namespace crucible::test::order

extern "C" {

// Runs a control on the buffers of the call.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[dlsym-finds-control]: dlsym finds each entry of a library of controls by its C name")
[[gnu::visibility("default")]] void order_run_control(::crucible::test::order::Control control,
                                                      ::crucible::test::order::KernelCall<float> const& call) noexcept;

// The address of order_run_control in this process.
[[gnu::visibility("default")]] std::uint64_t order_control_address() noexcept;
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // extern "C"
