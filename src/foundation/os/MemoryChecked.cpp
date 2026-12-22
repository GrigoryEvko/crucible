// The C symbols __memcpy_chk, __memmove_chk and __memset_chk of the base.
//
// GCC emits a call of one of them for a memcpy, a memmove or a memset of code
// that compiles with _FORTIFY_SOURCE through string.h, when it knows the size
// of the target at the call.  The base spells no such call: its typed entries
// compare the size themselves (foundation/core/MemoryRuns.h).  So only code
// outside of the base reaches these symbols, such as a pinned reference of a
// bench.
//
// Each symbol compares the count with the size of the target that GCC gives,
// and it ends the process with both numbers when the count is larger.  Else it
// runs the body of the symbol of src/foundation/os/Memory.cpp, with the checks
// of the build.  The compare stays in the lean build too, because the count
// comes from code that no type of the base proves.
//
// The file is a member of the library foundation_memory beside Memory.cpp, so
// each definition is a regular object of its link and wins over the one of
// glibc.  It is its own member because it imports the report, and Memory.cpp
// imports nothing.  The file includes no system header.

#include <foundation/core/MemoryBodies.h>
#include <foundation/core/MemoryForms.h>

#include <cstddef>

extern "C" {

[[gnu::visibility("hidden")]] void* __memcpy_chk(void* to, void const* from, std::size_t size,
                                                 std::size_t held) noexcept;
[[gnu::visibility("hidden")]] void* __memmove_chk(void* to, void const* from, std::size_t size,
                                                  std::size_t held) noexcept;
[[gnu::visibility("hidden")]] void* __memset_chk(void* to, int value, std::size_t size, std::size_t held) noexcept;

}  // extern "C"

// memcpy of the lean build runs the body of memmove, and a build with the
// oracles refuses an overlap, as the symbol memcpy does.
void* __memcpy_chk(void* to, void const* from, std::size_t size, std::size_t held) noexcept {
    namespace memory = ::foundation::os::detail;
    if (held < size) [[unlikely]]
        memory::refuse_past_object_(to, size, held);
    unsigned char* const target = static_cast<unsigned char*>(to);
    unsigned char const* const source = static_cast<unsigned char const*>(from);
    if constexpr (memory::kMemoryProfile.checks_overlap) {
        memory::copy_apart_by_fact_out_(target, source, size);
    } else {
        memory::move_bytes_out_(target, source, size);
    }
    return to;
}

void* __memmove_chk(void* to, void const* from, std::size_t size, std::size_t held) noexcept {
    namespace memory = ::foundation::os::detail;
    if (held < size) [[unlikely]]
        memory::refuse_past_object_(to, size, held);
    memory::move_bytes_out_(static_cast<unsigned char*>(to), static_cast<unsigned char const*>(from), size);
    return to;
}

// The C interface gives the byte as an int, and the fill takes its low 8 bits,
// as memset of src/foundation/os/Memory.cpp does.
void* __memset_chk(void* to, int value, std::size_t size, std::size_t held) noexcept {
    namespace memory = ::foundation::os::detail;
    if (held < size) [[unlikely]]
        memory::refuse_past_object_(to, size, held);
    unsigned const bits = __builtin_bit_cast(unsigned, value);
    memory::fill_bytes_out_(static_cast<unsigned char*>(to), static_cast<unsigned char>(bits & 0xFFU), size);
    return to;
}
