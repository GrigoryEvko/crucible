// The C symbols memcpy, memmove, memset and memcmp of the base, on the forms
// of foundation/os/MemoryForms.h at the level of the build.
//
// GCC emits a call of these symbols for each copy of a struct and for each
// builtin of a count that is not constant, also under ASan and TSan.  This
// file is the library foundation_memory, and foundation gives each program
// and each shared library that links it the library as a whole archive
// (CMakeLists.txt).  The definitions are then in a regular object of each
// link, and a regular object wins over each shared definition: the one of
// glibc, and the interceptor of libasan and of libtsan.  A member of a plain
// archive would lose to them, because the link takes a shared definition
// first when the runtime comes first on the line.
//
// Each symbol is hidden.  So each call of the link binds to it, and no
// program and no shared library of the base exports it.  Python, PyTorch and
// each other library of the process keep the symbols of glibc.
//
// GCC can also expand a copy or a fill of a count that is not constant into
// its own form, with no call: at -march=native on a core with fast short rep
// movsb, code that GCC compiles for size, such as cold code, holds an inline
// rep movsb or rep stosb.  Such a site runs no body of this file, so a count
// of the calls of these symbols does not count it.
//
// memcpy runs the body of memmove, so an overlap of its two ranges gives the
// bytes of the source at run time.  That is no permission to overlap them:
// GCC treats each call of memcpy as a call with two ranges apart at the call
// site, so a caller of the base passes no overlapping ranges to memcpy.
// Where an overlap can occur, the base calls memmove.
//
// The start step memory_facts of foundation/StartOrder.h reads the cache of
// level 3 that CPUID names, and it writes three quarters of it as the count
// from which a copy of two ranges apart stores past the caches
// (memory_stream_bytes_ of MemoryForms.h).  Before the step the count is the
// largest count, so a copy of an earlier start step stores through the
// caches, with the same bytes (test/foundation/test_os_memory_start.cpp).
//
// The unit compiles with -ffreestanding and -fno-tree-loop-distribute-patterns
// (CMakeLists.txt), so GCC turns no loop of a form into a call of the symbol
// that the form implements.  Under ASan and TSan each access of a form
// carries the check of the build, so the runtime sees each copy of the base.
// The file includes no system header.

#include <foundation/StartOrder.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/MemoryForms.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os::detail {

// The count of the start fact, with no store past the caches before the start
// step: a copy before the step gives the same bytes.
[[gnu::visibility("hidden")]] constinit std::size_t memory_stream_bytes_ = ~std::size_t{0};

namespace {

// The hook of the start fact, at the start step memory_facts of
// foundation/StartOrder.h: three quarters of the cache of level 3 that CPUID
// names, as the count of glibc, or no count when CPUID names no such cache.
// A hypervisor can give the words of another cache, which changes the speed
// of a long copy and never its bytes.  The hook holds the words of CPUID in
// its frame, and a guard of the frame would import __stack_chk_fail of glibc
// into the memory symbols, which import nothing.  The hook holds no buffer
// and runs one time, so it takes no guard.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::memory_facts)),
  gnu::no_stack_protector]] void
load_memory_facts() noexcept {
#if defined(__x86_64__)
    std::uint64_t const level3 = read_cache_bytes(CoreCache::Level3);
    if (level3 == 0) return;
    __atomic_store_n(&memory_stream_bytes_, level3 / 4 * 3, __ATOMIC_RELEASE);
#endif
}

}  // namespace

}  // namespace foundation::os::detail

extern "C" {

[[gnu::visibility("hidden")]] void* memcpy(void* to, void const* from, std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void* memmove(void* to, void const* from, std::size_t size) noexcept;
[[gnu::visibility("hidden")]] void* memset(void* to, int value, std::size_t size) noexcept;
[[gnu::visibility("hidden")]] int memcmp(void const* left, void const* right, std::size_t size) noexcept;

}  // extern "C"

void* memcpy(void* to, void const* from, std::size_t size) noexcept {
    ::foundation::os::detail::copy_bytes_(static_cast<unsigned char*>(to), static_cast<unsigned char const*>(from),
                                          size);
    return to;
}

void* memmove(void* to, void const* from, std::size_t size) noexcept {
    ::foundation::os::detail::copy_bytes_(static_cast<unsigned char*>(to), static_cast<unsigned char const*>(from),
                                          size);
    return to;
}

// The C interface gives the byte as an int, and the fill takes its low 8
// bits, as the C standard states.  The bits of the int as unsigned, masked to
// 8 bits, give the byte with no cast that drops bits in silence.
void* memset(void* to, int value, std::size_t size) noexcept {
    unsigned const bits = __builtin_bit_cast(unsigned, value);
    ::foundation::os::detail::fill_bytes_(static_cast<unsigned char*>(to), static_cast<unsigned char>(bits & 0xFFU),
                                          size);
    return to;
}

int memcmp(void const* left, void const* right, std::size_t size) noexcept {
    return ::foundation::os::detail::compare_bytes_(static_cast<unsigned char const*>(left),
                                                    static_cast<unsigned char const*>(right), size);
}
