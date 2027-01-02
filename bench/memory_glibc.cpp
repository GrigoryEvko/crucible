// The doors of bench_memory to memcpy, memmove, memset and memcmp of the C
// library of the host (glibc).
//
// The unit builds the shared library bench_memory_glibc, which links no part
// of the base.  So each call of the four names in it goes through the PLT of
// the library to the body that the IFUNC of glibc picks for the host, and not
// to the hidden symbols of the program.  Each door is one call of its name,
// with a count that the caller gives, so the compiler cannot expand the call.
// A program with AddressSanitizer or ThreadSanitizer binds the four names to
// the interceptors of its sanitizer, so only a build of the bench preset
// measures glibc.  The fifth door is __memcmpeq, the equality of glibc from
// version 2.35 on: 0 for two equal ranges, and another value with no order for
// two ranges that differ.
//
// bench_text_search takes two more doors from the library: memchr and memmem, the searches of
// glibc.  Each gives the position of the match, or the size of the text for no match.
#include <foundation/Quarantine.h>

#include <cstddef>
#include <string.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[glibc-memory-rows]: the reference rows call memcpy, memmove, memset, memcmp, memchr and memmem of the C library of the host, from a shared library that links no part of the base")

// The doors, as bench/bench_memory.cpp declares them.
extern "C" {
void bench_memory_glibc_copy(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_glibc_move(void* to, void const* from, std::size_t size) noexcept;
void bench_memory_glibc_fill(void* to, int value, std::size_t size) noexcept;
int bench_memory_glibc_compare(void const* left, void const* right, std::size_t size) noexcept;
int bench_memory_glibc_equal(void const* left, void const* right, std::size_t size) noexcept;
std::size_t bench_memory_glibc_find_byte(char const* text, std::size_t size, char byte) noexcept;
std::size_t bench_memory_glibc_find_text(char const* text, std::size_t size, char const* needle,
                                         std::size_t needle_size) noexcept;
}

extern "C" {

[[gnu::visibility("default")]] void bench_memory_glibc_copy(void* to, void const* from, std::size_t size) noexcept {
    memcpy(to, from, size);
}

[[gnu::visibility("default")]] void bench_memory_glibc_move(void* to, void const* from, std::size_t size) noexcept {
    memmove(to, from, size);
}

[[gnu::visibility("default")]] void bench_memory_glibc_fill(void* to, int value, std::size_t size) noexcept {
    memset(to, value, size);
}

[[gnu::visibility("default")]] int bench_memory_glibc_compare(void const* left, void const* right,
                                                              std::size_t size) noexcept {
    return __builtin_memcmp(left, right, size);
}

[[gnu::visibility("default")]] int bench_memory_glibc_equal(void const* left, void const* right,
                                                            std::size_t size) noexcept {
    return __memcmpeq(left, right, size);
}

[[gnu::visibility("default")]] std::size_t bench_memory_glibc_find_byte(char const* text, std::size_t size,
                                                                        char byte) noexcept {
    void const* const found = memchr(text, byte, size);
    // The place stands at or after the start of the text, so its difference has the same bits without a sign.
    return found == nullptr ? size : __builtin_bit_cast(std::size_t, static_cast<char const*>(found) - text);
}

[[gnu::visibility("default")]] std::size_t
bench_memory_glibc_find_text(char const* text, std::size_t size, char const* needle, std::size_t needle_size) noexcept {
    void const* const found = memmem(text, size, needle, needle_size);
    return found == nullptr ? size : __builtin_bit_cast(std::size_t, static_cast<char const*>(found) - text);
}

}  // extern "C"

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
