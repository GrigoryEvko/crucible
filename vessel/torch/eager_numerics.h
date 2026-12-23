#pragma once

// The eager word of PyTorch: the numerics that the user asks PyTorch for, in one
// EagerNumerics word (crucible/NumericalRecipe.h).  The Vigil folds the word into
// the hash of each region, so a region records under the numerics that its user
// asked for.
//
// The word holds these settings:
//
//   - The precision of each pair of a backend and a kind of op, from the context
//     of PyTorch
//   - The permission of a float16 accumulator in a dot product of the CPU, and
//     the deterministic algorithms, from the context of PyTorch
//   - The flush of denormal floats and the direction of the rounding, from the
//     FP control register of the thread (foundation/os/FpControl.h).  PyTorch
//     has no getter for it: torch.set_flush_denormal writes the register and
//     keeps no state.  A library of the host process can set it with fesetround.
//
// Settings that stay out of the word
//   The count of the threads, the switch of oneDNN and the switch of NNPACK can
//   change the bits of an eager op, but they tell how a host computes the op, and
//   not what the user asks for.  The hash of a region is its key in the store, so
//   with the count of the threads in the word, two hosts with different core
//   counts would share no region.  A replay runs the kernels of PyTorch, which
//   read these three at each call.  So a replay gives the bits of the eager op
//   under each value of them, also when a value changes after the record.  The
//   engine of the quantized ops stays out too: the vessel refuses a quantized
//   tensor.  The kernel of the attention needs no field, because each choice
//   records other ops.
//
//   A GPU has more settings that a user asks for, such as the float16
//   accumulator of cuBLAS and the deterministic mode of cuDNN.  A replay runs on
//   the CPU only.  A replay on a GPU needs these settings in the word first.
//
// The vessel reads the word at the attach and at each region entry
// (DispatchResult::enters_region), never for each op.  Only the questions to the
// context of PyTorch stand in an ABI region.  They give numbers, and the code
// outside the region maps them.

#include <crucible/NumericalRecipe.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <foundation/Quarantine.h>
#include <foundation/os/FpControl.h>
#include <foundation/reflect/EnumPins.h>

#include <ATen/Context.h>

#include <array>
#include <cstdint>
#include <utility>

namespace crucible::vessel {

// The ordinals of at::Float32Precision.
enum class C10Precision : int32_t {
    NONE = 0,
    IEEE = 1,
    TF32 = 2,
    BF16 = 3,
    DEFAULT = 4,
    BF16X9 = 5,
};

// What the context of PyTorch tells the word: the ordinal of the precision of
// each pair, and the two modes.
struct ContextNumerics {
    int32_t cuda_matmul = 0;
    int32_t cuda_convolution = 0;
    int32_t cuda_recurrent = 0;
    int32_t onednn_matmul = 0;
    int32_t onednn_convolution = 0;
    int32_t onednn_recurrent = 0;
    bool can_add_in_half = false;
    bool is_deterministic = false;
};

// The answers of the context of PyTorch.
//
// No read raises an error.  float32Precision, which each kernel asks too, raises
// only for a pair that its table does not hold.  The table holds the six pairs
// from the start of the process, and no setter adds or removes a pair.  The
// getters of the earlier interface raise when a program uses both interfaces, so
// this read does not ask them.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[reader-asks-context]: the reader asks the context of PyTorch for its precisions and its modes")
[[nodiscard]] inline ContextNumerics ask_context_numerics() noexcept {
    // A precision that a later PyTorch adds, renames or renumbers ends the compile.
    static_assert(::foundation::reflect::pin_enum(std::array<::foundation::reflect::enum_pin<at::Float32Precision>, 6>{
                      {{"NONE", std::to_underlying(C10Precision::NONE)},
                       {"IEEE", std::to_underlying(C10Precision::IEEE)},
                       {"TF32", std::to_underlying(C10Precision::TF32)},
                       {"BF16", std::to_underlying(C10Precision::BF16)},
                       {"DEFAULT", std::to_underlying(C10Precision::DEFAULT)},
                       {"BF16X9", std::to_underlying(C10Precision::BF16X9)}}}),
                  "at::Float32Precision drifted from C10Precision");
    const at::Context& context = at::globalContext();
    const auto ordinal = [&context](auto backend, auto kind) noexcept {
        return std::to_underlying(context.float32Precision(backend, kind));
    };
    return ContextNumerics{.cuda_matmul = ordinal(at::Float32Backend::CUDA, at::Float32Op::MATMUL),
                           .cuda_convolution = ordinal(at::Float32Backend::CUDA, at::Float32Op::CONV),
                           .cuda_recurrent = ordinal(at::Float32Backend::CUDA, at::Float32Op::RNN),
                           .onednn_matmul = ordinal(at::Float32Backend::MKLDNN, at::Float32Op::MATMUL),
                           .onednn_convolution = ordinal(at::Float32Backend::MKLDNN, at::Float32Op::CONV),
                           .onednn_recurrent = ordinal(at::Float32Backend::MKLDNN, at::Float32Op::RNN),
                           .can_add_in_half = context.allowFP16ReductionCPU(),
                           .is_deterministic = context.deterministicAlgorithms()};
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The precision that a kernel uses for an ordinal of at::Float32Precision.  Each
// kernel compares its precision with TF32, BF16 and BF16X9 alone, so NONE and
// IEEE select the same code.  float32Precision resolves DEFAULT before it
// returns.
[[nodiscard]] constexpr crucible::EagerPrecision precision_of_ordinal(int32_t ordinal) noexcept {
    switch (::fixy::enum_from<C10Precision>(ordinal).expect("C10Precision names each precision of PyTorch")) {
        case C10Precision::NONE:
        case C10Precision::IEEE:
            return crucible::EagerPrecision::FULL;
        case C10Precision::TF32:
            return crucible::EagerPrecision::TF32;
        case C10Precision::BF16:
            return crucible::EagerPrecision::BF16;
        case C10Precision::BF16X9:
            return crucible::EagerPrecision::BF16X9;
        case C10Precision::DEFAULT:
        default:
            ::fixy::unreachable();
    }
}

[[nodiscard]] constexpr crucible::EagerSwitch switch_of(bool is_on) noexcept {
    return is_on ? crucible::EagerSwitch::ON : crucible::EagerSwitch::OFF;
}

// The word of the calling thread.  The FP control register belongs to the
// thread, and the recording thread is the producer thread of the Vigil, so the
// word is the word that its ops run with.
[[nodiscard]] inline crucible::EagerNumerics read_eager_numerics() noexcept {
    const ContextNumerics asked = ask_context_numerics();
    return crucible::EagerNumerics{}
        .with<crucible::eager::CudaMatmul>(precision_of_ordinal(asked.cuda_matmul))
        .with<crucible::eager::CudaConvolution>(precision_of_ordinal(asked.cuda_convolution))
        .with<crucible::eager::CudaRecurrent>(precision_of_ordinal(asked.cuda_recurrent))
        .with<crucible::eager::OneDnnMatmul>(precision_of_ordinal(asked.onednn_matmul))
        .with<crucible::eager::OneDnnConvolution>(precision_of_ordinal(asked.onednn_convolution))
        .with<crucible::eager::OneDnnRecurrent>(precision_of_ordinal(asked.onednn_recurrent))
        .with<crucible::eager::HalfAccumulator>(switch_of(asked.can_add_in_half))
        .with<crucible::eager::DeterministicAlgorithms>(switch_of(asked.is_deterministic))
        .with_mode(::foundation::os::FpControlWord::read().mode());
}

// The read of a region entry.  A dispatch reports a region entry once for
// each iteration of a region, so the read is cold, and the body stays out of
// the record path of each op.
[[gnu::cold, gnu::noinline]] inline void observe_eager_numerics(crucible::Vigil& vigil,
                                                                crucible::VigilFgCtx const& fg) noexcept {
    vigil.observe_eager_numerics(fg, read_eager_numerics());
}

}  // namespace crucible::vessel
