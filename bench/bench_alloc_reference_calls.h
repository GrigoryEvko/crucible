#pragma once

// The calls of the pinned reference allocators for the benches of the heap
// state of the allocator of the base: bench_alloc_fast_paths.cpp and
// bench_alloc_remote_free.cpp.  A bench that links the pinned mimalloc
// defines CRUCIBLE_BENCH_MIMALLOC, and one that links the pinned jemalloc
// defines CRUCIBLE_BENCH_JEMALLOC (bench/CMakeLists.txt).
//
//   MimallocCalls   mi_malloc and mi_free of the pinned mimalloc 3.7.0
//   JemallocCalls   je_malloc and je_free of the pinned jemalloc 5.4.0
//
// allocate gives the first byte of a block of 16 bytes as an address word,
// and release gives the block back.  Only these calls hold a raw address.

#include <foundation/Quarantine.h>
#include <foundation/alloc/ChunkMap.h>

#include <cstddef>
#include <cstdint>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[reference-allocator-raw]: a reference allocator gives a raw address, which no type of the base holds")
#if defined(CRUCIBLE_BENCH_JEMALLOC)
// The calls of the pinned jemalloc with the prefix je_.  Its generated header
// is in the build directory, so the bench declares the calls itself, as
// bench_alloc_scaling_rows.h does.
extern "C" {
void* je_malloc(std::size_t size);
void je_free(void* ptr);
}
#endif
#if defined(CRUCIBLE_BENCH_MIMALLOC)
#include <mimalloc.h>
#endif

namespace bench::reference {

#if defined(CRUCIBLE_BENCH_MIMALLOC)
struct MimallocCalls {
    [[nodiscard, gnu::always_inline]] static ::foundation::alloc::AddressWord allocate() noexcept {
        return ::foundation::alloc::AddressWord{__builtin_bit_cast(std::uint64_t, mi_malloc(16))};
    }
    [[gnu::always_inline]] static void release(::foundation::alloc::AddressWord block) noexcept {
        mi_free(__builtin_bit_cast(void*, static_cast<std::uint64_t>(block)));
    }
};
#endif
#if defined(CRUCIBLE_BENCH_JEMALLOC)
struct JemallocCalls {
    [[nodiscard, gnu::always_inline]] static ::foundation::alloc::AddressWord allocate() noexcept {
        return ::foundation::alloc::AddressWord{__builtin_bit_cast(std::uint64_t, je_malloc(16))};
    }
    [[gnu::always_inline]] static void release(::foundation::alloc::AddressWord block) noexcept {
        je_free(__builtin_bit_cast(void*, static_cast<std::uint64_t>(block)));
    }
};
#endif

}  // namespace bench::reference
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
