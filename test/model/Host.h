#pragma once

// What the model checker takes from the loader and from the C library, and the switch of
// a stack.
//
//   switch_stack      the switch from one stack to the next
//   program_part      the segments of the program, from the loader
//   CommandOutput     the output of a command
//
// Each function is one act on a number or a text.  The rules of the fibers and of the
// report stand in Fibers.h and Lines.h, in base types.  The memory, the threads and the
// signals come from doors of the base (fixy/os/RangeSnapshot.h, fixy/os/ThreadBlock.h,
// fixy/os/CounterTrap.h, foundation/os/GuardedRegion.h and foundation/os/SignalDoor.h).

#include "ProgramMemory.h"

#include <fixy/Core.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Region.h>

#include <link.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace crucible::test::model {

// The page of x86-64.
inline constexpr std::size_t kPageBytes = 4096;

enum class PartKind : std::uint8_t {
    // A segment that the program can write.
    writable,
    // The part of a segment that the loader made read-only after the relocations.
    locked,
    // The thread-local block.
    thread_block,
    other,
};
struct ProgramPart final {
    Address first{std::uint64_t{0}};
    std::size_t size = 0;
    PartKind kind = PartKind::other;
};

}  // namespace crucible::test::model

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[model-host]: the loader and the C library give the program and a stream as raw addresses, and the switch of a stack is assembly")

extern "C" [[gnu::visibility("hidden")]] void crucible_model_switch(std::uint64_t saved, std::uint64_t load,
                                                                    std::uint64_t thread_pointer) noexcept;

namespace crucible::test::model {

// Saves the registers that a call keeps, writes the stack pointer to the address saved,
// and goes on at the stack load with the thread pointer thread_pointer.  Runtime.cpp holds
// its code, because a shared library keeps an assembly function of one unit.
inline void switch_stack(Address saved, Address load, Address thread_pointer) noexcept {
    return crucible_model_switch(saved.raw(), load.raw(), thread_pointer.raw());
}
// The code of a fiber, from its start to the end of its thread.  Runtime.cpp defines it.
[[noreturn]] void run_fiber() noexcept;
[[nodiscard]] inline Address fiber_entry() noexcept { return Address{reinterpret_cast<std::uint64_t>(&run_fiber)}; }

// The program is the first object that the loader names.  Each call reads it again,
// because its thread-local block is the one of the caller.
[[nodiscard]] inline dl_phdr_info program_of_loader() noexcept {
    static constinit dl_phdr_info program{};
    dl_iterate_phdr(
        [](dl_phdr_info* info, std::size_t, void*) noexcept {
            program = *info;
            return 1;
        },
        nullptr);
    return program;
}
// The address where the loader put the program, the thread-local block of the caller,
// which is zero for a program with none, and the parts of the program.
[[nodiscard]] inline Address program_base() noexcept { return Address{program_of_loader().dlpi_addr}; }
[[nodiscard]] inline Address own_thread_block() noexcept { return address_of(program_of_loader().dlpi_tls_data); }
[[nodiscard]] inline std::size_t program_part_count() noexcept { return program_of_loader().dlpi_phnum; }
[[nodiscard]] inline ProgramPart program_part(std::size_t place) noexcept {
    dl_phdr_info const program = program_of_loader();
    Elf64_Phdr const part = program.dlpi_phdr[place];
    bool const is_writable = part.p_type == PT_LOAD && (part.p_flags & PF_W) != 0;
    return ProgramPart{.first = Address{program.dlpi_addr + part.p_vaddr},
                       .size = part.p_memsz,
                       .kind = is_writable                 ? PartKind::writable
                             : part.p_type == PT_GNU_RELRO ? PartKind::locked
                             : part.p_type == PT_TLS       ? PartKind::thread_block
                                                           : PartKind::other};
}

// The characters that a command writes to its standard output.
class CommandOutput final {
public:
    CommandOutput() noexcept = default;
    ~CommandOutput() {
        if (stream_ != nullptr) pclose(stream_);
    }
    CommandOutput(CommandOutput const&) = delete("the object owns its pipe");
    CommandOutput& operator=(CommandOutput const&) = delete("the object owns its pipe");

    // One object starts one command.
    void start(::fixy::CText command) noexcept { stream_ = popen(::foundation::core::foreign_c_str(command), "r"); }

    // The next character, or no value at the end and for a command that did not start.
    [[nodiscard]] ::fixy::Option<char> next() noexcept {
        int const character = stream_ == nullptr ? EOF : std::getc(stream_);
        return character == EOF
                 ? ::fixy::Option<char>{}
                 : ::fixy::some(::fixy::bit_cast<char>(::fixy::wrapping_narrow<std::uint8_t>(character)));
    }

private:
    FILE* stream_ = nullptr;
};

}  // namespace crucible::test::model

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
