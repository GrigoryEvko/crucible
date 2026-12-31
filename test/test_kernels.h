#pragma once

// Compiled kernels for a test of the kernel cache.
//
// The cache never reads a kernel, so the address of a kernel stands for it.
// Each kernel is an object of a shared arena of the KernelArena brand, as each
// KernelShare that a cache takes names.

#include <crucible/KernelCache.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/SharedArena.h>
#include <foundation/effects/Effect.h>

#include <cstddef>

namespace crucible::test {

// The arena of the kernels of a test.
using Kernels = ::fixy::SharedArena<KernelArena>;

// A new arena of kernels.  Its first block holds some hundreds of kernels.
[[nodiscard]] inline Kernels make_kernel_arena() noexcept {
    return ::fixy::mint_shared_arena<KernelArena>(::foundation::effects::testing::test().alloc,
                                                  ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{4096});
}

// A new kernel, at an address of its own.  The share keeps it after the arena
// of the test ends.
[[nodiscard]] inline KernelShare make_kernel(Kernels& kernels) noexcept {
    return kernels.make<CompiledKernel const>(::foundation::effects::testing::test().alloc);
}

// True when the lookup found the kernel.
[[nodiscard]] inline bool is_found(KernelCache::FoundKernel const& found, KernelShare const& kernel) noexcept {
    return found.match([&kernel](KernelRef const& held) noexcept { return ::fixy::same_object(held, kernel.ref()); },
                       []() noexcept { return false; });
}

}  // namespace crucible::test
