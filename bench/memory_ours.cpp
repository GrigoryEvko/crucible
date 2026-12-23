// The doors of bench_memory to memcpy, memmove, memset and memcmp of the
// base, in the call shape of the doors of glibc in bench/memory_glibc.cpp.
//
// The unit builds the shared library bench_memory_ours, which links
// foundation_memory as a whole archive and no other part of the base.  So
// each call of the four names in it goes directly to the hidden symbols of
// src/foundation/os/Memory.cpp in the library.  A call of a door from the
// bench goes through the PLT of the library, as a call of a door of glibc
// does.  So the rows of the two libraries compare the two bodies with one
// jump of a PLT in each, also at the counts where one jump is a large part
// of the call.  The fifth door is the equality of two runs, which has no C
// symbol in the base (equate_run of foundation/core/MemoryRuns.h).
#include <foundation/Quarantine.h>
#include <foundation/core/MemoryRuns.h>

#include <cstddef>
#include <string.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[base-memory-rows]: the control rows call memcpy, memmove, memset and memcmp of the base in the call shape of the reference rows, from a shared library that links only the memory symbols of the base")

// The doors, as bench/bench_memory.cpp declares them.
extern "C" {
void bench_memory_ours_copy(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_ours_move(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_ours_fill(void* to, int value, std::size_t size) noexcept;
int bench_memory_ours_compare(void const* left, void const* right, std::size_t size) noexcept;
::foundation::os::RunEquality bench_memory_ours_equal(void const* left, void const* right, std::size_t size) noexcept;
}

extern "C" {

[[gnu::visibility("default")]] void bench_memory_ours_copy(void* to, void const* from, std::size_t size) noexcept {
    memcpy(to, from, size);
}

[[gnu::visibility("default")]] void bench_memory_ours_move(void* to, void const* from, std::size_t size) noexcept {
    memmove(to, from, size);
}

[[gnu::visibility("default")]] void bench_memory_ours_fill(void* to, int value, std::size_t size) noexcept {
    memset(to, value, size);
}

[[gnu::visibility("default")]] int bench_memory_ours_compare(void const* left, void const* right,
                                                             std::size_t size) noexcept {
    return __builtin_memcmp(left, right, size);
}

[[gnu::visibility("default")]] ::foundation::os::RunEquality
bench_memory_ours_equal(void const* left, void const* right, std::size_t size) noexcept {
    return ::foundation::os::equate_run(static_cast<unsigned char const*>(left),
                                        static_cast<unsigned char const*>(right), size);
}

}  // extern "C"

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
