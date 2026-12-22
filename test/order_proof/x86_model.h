#pragma once

// The run of one kernel in the model of x86-64.
//
// sail-x86 is a formal model of x86-64 in the language Sail, and
// `setup sail-x86` compiles it into a library (utils/assay/setup/sail_x86.py).
// The model steps the machine code of a kernel in this process: it reads the
// code and the data of the loaded library at their addresses.  Each float
// operation and each access to memory goes to the recorder.

#include "x86_code.h"
#include "x86_recorder.h"

#include <cstdint>

namespace crucible::test::order {

// The level of x86-64 of the machine.
enum class X86Level : std::uint8_t {
    V2,
    V3,
    V4,
};

// The call of an entry of the library.
struct ModelCall {
    X86Level level = X86Level::V3;
    // The base address of the loaded library, and the offset of the entry.
    std::uint64_t base = 0;
    std::uint64_t entry = 0;
    // The two arguments of the entry.
    std::uint64_t first_argument = 0;
    std::uint64_t second_argument = 0;
    // The first address and the end of the stack of the run.
    std::uint64_t stack_begin = 0;
    std::uint64_t stack_end = 0;
};

// Runs the call from a clean state to its return, or to the first refusal of
// the recorder.  Gives the offset of the last instruction.
[[nodiscard]] std::uint64_t step_kernel(X86Code const& code, X86Recorder& recorder, ModelCall const& call) noexcept;

// The address of the block of this thread that a kernel reads through FS.
[[nodiscard]] std::uint64_t thread_block_address() noexcept;

}  // namespace crucible::test::order
