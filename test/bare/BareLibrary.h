#pragma once

// A program of the base with no C library.
//
//   run_bare_program()       the program.  Its value is the exit code
//   argument_at(position)    an argument of the process, or no value past the last one
//   read_guard_words()       the two random words that stand behind the thread pointer
//   read_random_words()      the same words as the kernel gave them (AT_RANDOM)
//   storage_of_program()     the image of the thread storage, from which a start of a thread fills a block
//   end_thread_of_library()  runs the destructor of the key of the calling thread, as its last act
//
// The program links test/bare/BareLibrary.cpp and foundation, and nothing else: no C library, no start file and
// no loader (test/bare/CMakeLists.txt).  A program with threads also links fixy and test/bare/BareThreads.cpp.
// The library gives the program what the kernel does not:
//
// Start
//   The kernel enters at _start, with the arguments, the environment and the auxiliary vector on the stack.  The
//   library then does these steps:
//     1. It applies the relocations of the program, because the kernel puts the program at a random address, and it
//        makes the relocated data read-only.
//     2. It finds the thread storage in the program headers (AT_PHDR), copies its first bytes into a block, and
//        gives the thread pointer the address of the block.
//     3. It sets the canary of the stack and the pointer guard from the 16 random bytes of the kernel.
//     4. It runs the start functions of the program in the order of the linker.  The base checks the kernel and
//        reads the auxiliary vector there (foundation/StartOrder.h).
//     5. It calls run_bare_program and ends the process with its value.
//   Each function of the base that a call reaches can hold a canary, which it reads through the thread pointer.  So
//   before step 4 the library runs only inline functions of the base inside its own code, and the memory symbols,
//   which hold no canary.
//
// Raw calls
//   The library issues four system calls with assembly of its own, and not through the doors of the base: mprotect
//   makes the relocated data read-only, arch_prctl sets the thread pointer, write gives the text of a start that
//   cannot go on, and exit_group ends the process.  The first three run before a door of the base can run.  The base
//   has no door for an exit of a whole program, because the C library flushes its streams there, and this program has
//   none.
//
// Architectures
//   The library has an arm for x86-64 and one for aarch64.  No preset runs the program on aarch64: the preset
//   aarch64 has the full UBSan set, whose runtime needs a C library.  A change of that arm needs a run by hand, with
//   a build with no sanitizer under qemu-user.
//
// Symbols
//   The base asks for seven symbols of a C library: __stack_chk_fail, __errno_location, pthread_key_create,
//   pthread_setspecific, __cxa_thread_atexit_impl, pthread_atfork and fork.  A link with an eighth one fails, so a
//   new need shows itself: of foundation in test_bare_program, and of the threads of fixy in test_bare_threads.
//   fork gives the error enosys.

#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

namespace crucible::test::bare {

[[nodiscard]] std::uint8_t run_bare_program() noexcept;

[[nodiscard]] ::foundation::core::Option<::foundation::core::TextView> argument_at(std::size_t position) noexcept;

struct RandomWords final {
    std::uint64_t canary = 0;
    std::uint64_t pointer_guard = 0;

    [[nodiscard]] friend constexpr bool operator==(RandomWords const&, RandomWords const&) noexcept = default;
};

[[nodiscard]] RandomWords read_guard_words() noexcept;
[[nodiscard]] RandomWords read_random_words() noexcept;

// The image of the thread storage in the program: an address whose first file_bytes have values.  The rest of a
// storage is zero.
struct ThreadStorage final {
    std::uint64_t image = 0;
    std::uint64_t file_bytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t alignment = 1;
};
[[nodiscard]] ThreadStorage storage_of_program() noexcept;

void end_thread_of_library() noexcept;

}  // namespace crucible::test::bare
