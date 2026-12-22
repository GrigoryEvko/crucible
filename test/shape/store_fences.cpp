// The probes of the store fence of the memory forms
// (test/shape/check_store_fences.py).
//
// Each function stores past the caches.  The check compiles the file at each
// x86-64 level and reads each path from such a store: a store fence stands
// before the end of the function and before the marker of a release store.
// The marker is a test with an immediate of its own and no effect.  It stands
// right before the release store, because on x86-64 that store is a plain
// mov, which the check cannot tell from the other stores of a form.

#include <foundation/Quarantine.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/MemoryForms.h>
#include <foundation/core/Region.h>
#include <foundation/os/MemoryLevel.h>

#include <cstddef>
#include <cstdint>

namespace crucible::shape {

using ::foundation::os::MemoryLine;
using Lines = ::foundation::core::View<MemoryLine>;
using Flag = ::foundation::core::Atomic<std::uint32_t>;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[store-fence-marker]: the forms take raw addresses, a marker instruction names each release store for the reader of the code, and the control stores past the caches with no fence")

[[gnu::always_inline]] inline void mark_release_store() noexcept {
    asm volatile("testl $0x5efe7ce, %%eax" : : : "cc", "memory");
}

void copy_past_caches(unsigned char* to, unsigned char const* from, std::size_t size) noexcept;
void copy_then_publish(unsigned char* to, unsigned char const* from, std::size_t size, Flag& flag) noexcept;
void store_lines_then_publish(Lines lines, Flag& flag) noexcept;
void store_lines_with_no_fence(Lines lines, Flag& flag) noexcept;

// A copy of the forms whose stream threshold each long size reaches.
void copy_past_caches(unsigned char* to, unsigned char const* from, std::size_t size) noexcept {
    ::foundation::os::detail::copy_bytes_(to, from, size, 0);
}

void copy_then_publish(unsigned char* to, unsigned char const* from, std::size_t size, Flag& flag) noexcept {
    ::foundation::os::detail::copy_bytes_(to, from, size, 0);
    mark_release_store();
    flag.store_release(1);
}

// A run of stores of lines, which ends before the release store.
void store_lines_then_publish(Lines lines, Flag& flag) noexcept {
    {
        ::foundation::os::PastCacheStores stores{};
        for (MemoryLine& line : lines) {
            stores.store(line, MemoryLine{7});
        }
    }
    mark_release_store();
    flag.store_release(1);
}

// The control: the same stores with no run around them, so no fence.
void store_lines_with_no_fence(Lines lines, Flag& flag) noexcept {
    MemoryLine const value{7};
    for (MemoryLine& line : lines) {
        ::foundation::os::detail::stream_line_(__builtin_bit_cast(std::uint64_t*, &line),
                                               ::foundation::core::foreign_first(value.words()));
    }
    mark_release_store();
    flag.store_release(1);
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

}  // namespace crucible::shape
