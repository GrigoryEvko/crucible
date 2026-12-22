#pragma once

// The memory of the program, as the engine of the model checker reads and writes it.
//
//   WordSize    the bytes of an atomic cell
//   address_of, address_of_object
//               the number of an address
//   copy_bytes, fill_bytes, read_word, write_word
//               the bytes behind an address
//   run_body, run_hook
//               the code behind an address
//
// The engine works on numbers alone.  The functions of this file are the ones that turn
// a number into memory, so nothing checks them, and a wrong answer here makes each proof
// of the checker wrong.  They assume these facts:
//
//   1. One thread of the process runs.  Each other real thread sleeps in the kernel for
//      ever (test/model/Fibers.h).  So no access here races, and none needs an atomic
//      operation, also outside an execution.
//   2. An address comes from the compiler or from the linker, for an access that the
//      program makes at that moment, or from an object of the runtime.  A wrong one of the
//      program is a fault, which the runtime reports as a failure of the execution.
//   3. The low byte of a word comes first, as on each host of the project.
//   4. A body lives until the end of its thread, because its caller waits for that end.
//      A hook and its argument live until the end of the thread that registered it.

#include "Runtime.h"

#include <fixy/Core.h>
#include <foundation/Quarantine.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace crucible::test::model {

// The address offset bytes after first.
[[nodiscard]] constexpr Address address_after(Address first, std::uint64_t offset) noexcept {
    return Address{first.raw() + offset};
}

enum class WordSize : std::size_t {
    one = 1,
    two = 2,
    four = 4,
    eight = 8,
};
[[nodiscard]] constexpr std::size_t bytes_of(WordSize size) noexcept { return static_cast<std::size_t>(size); }
// The low bytes of value, as a word of size holds them.  An atomic operation wraps.
[[nodiscard]] constexpr std::uint64_t cut_to(WordSize size, std::uint64_t value) noexcept {
    return value & (~std::uint64_t{0} >> (64 - 8 * bytes_of(size)));
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[model-program-memory]: the compiler and the linker give the memory and the code of the program as raw addresses")

[[nodiscard]] inline Address address_of(void const volatile* first) noexcept {
    return Address{reinterpret_cast<std::uint64_t>(first)};
}
template <class Object>
[[nodiscard]] Address address_of_object(Object const& object) noexcept {
    return address_of(__builtin_addressof(object));
}

inline void copy_bytes(Address target, Address source, std::size_t size) noexcept {
    std::memcpy(reinterpret_cast<void*>(target.raw()), reinterpret_cast<void const*>(source.raw()), size);
}
inline void fill_bytes(Address first, std::size_t size, int pattern) noexcept {
    std::memset(reinterpret_cast<void*>(first.raw()), pattern, size);
}

inline void run_body(Address body) noexcept { return (*reinterpret_cast<BodyRef const*>(body.raw()))(); }
inline void run_hook(ExitHook const& hook) noexcept {
    return reinterpret_cast<void (*)(void*)>(hook.call.raw())(reinterpret_cast<void*>(hook.argument.raw()));
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

[[nodiscard]] inline std::uint64_t read_word(Address address, WordSize size) noexcept {
    std::uint64_t word = 0;
    copy_bytes(address_of_object(word), address, bytes_of(size));
    return word;
}
inline void write_word(Address address, WordSize size, std::uint64_t word) noexcept {
    copy_bytes(address, address_of_object(word), bytes_of(size));
}

}  // namespace crucible::test::model
