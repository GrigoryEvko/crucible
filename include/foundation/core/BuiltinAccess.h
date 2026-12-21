#pragma once

// The accesses of the target builtins, for the sanitizers.
//
// AddressSanitizer and ThreadSanitizer check each load and each store that
// GCC emits for an object of the program.  A store past the caches
// (__builtin_ia32_movntdq) and a masked load or a masked store of AVX-512BW
// are target builtins, and GCC emits no check for the bytes that they read or
// write.  So a race on those bytes, or a write past a block, gives no report.
//
//   check_builtin_read(first, count)    gives the sanitizer a read of the
//                                       count bytes from first
//   check_builtin_write(first, count)   gives the sanitizer a write of them
//
// A form calls the function right before the builtin, with the bytes that the
// builtin accesses.  A masked builtin gives only the bytes that its mask
// keeps.  Under AddressSanitizer a poisoned byte of the range ends the
// process with a report, and under ThreadSanitizer the range takes part in
// the search for races.  In each other build the two functions are empty, so
// a call costs nothing.  The first frame of a report is one of the two
// functions, and the next frame is the form that called it.
//
// The checks are builtins of GCC, which name the functions of the runtime of
// the sanitizer.  They take a pointer to bytes that are not const, also for a
// read.  Complexity: linear in the count under a sanitizer, and constant in
// each other build.

#include <cstddef>

namespace foundation::core {

#if defined(__SANITIZE_ADDRESS__)

[[gnu::always_inline]] inline void check_builtin_read(void const* first, std::size_t count) noexcept {
    __builtin___asan_loadN(__builtin_bit_cast(void*, first), static_cast<long>(count));
}
[[gnu::always_inline]] inline void check_builtin_write(void* first, std::size_t count) noexcept {
    __builtin___asan_storeN(first, static_cast<long>(count));
}

#elif defined(__SANITIZE_THREAD__)

[[gnu::always_inline]] inline void check_builtin_read(void const* first, std::size_t count) noexcept {
    __builtin___tsan_read_range(__builtin_bit_cast(void*, first), static_cast<long>(count));
}
[[gnu::always_inline]] inline void check_builtin_write(void* first, std::size_t count) noexcept {
    __builtin___tsan_write_range(first, static_cast<long>(count));
}

#else

[[gnu::always_inline]] inline void check_builtin_read(void const*, std::size_t) noexcept {}
[[gnu::always_inline]] inline void check_builtin_write(void*, std::size_t) noexcept {}

#endif

}  // namespace foundation::core
