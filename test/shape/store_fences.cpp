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
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Region.h>
#include <foundation/os/MemoryLevel.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::shape {

using ::foundation::os::MemoryLine;
using ::foundation::core::foreign_first;
using Lines = ::foundation::core::View<MemoryLine>;
using Flag = ::foundation::core::Atomic<std::uint32_t>;
// The target and the source of a probe.  Each copy takes the count of the target.
using Target = ::foundation::core::View<unsigned char>;
using Source = ::foundation::core::View<unsigned char const>;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[store-fence-marker]: the forms take raw addresses, a marker instruction names each release store for the reader of the code, and the control stores past the caches with no fence")

[[gnu::always_inline]] inline void mark_release_store() noexcept {
    asm volatile("testl $0x5efe7ce, %%eax" : : : "cc", "memory");
}

// The check does not read the code of a call, so each probe holds the code of its
// forms in line (gnu::flatten).
[[gnu::flatten]] void copy_past_caches(Target to, Source from) noexcept;
[[gnu::flatten]] void copy_then_publish(Target to, Source from, Flag& flag) noexcept;
[[gnu::flatten]] void fill_past_caches(Target to, unsigned char value) noexcept;
[[gnu::flatten]] void end_batch_then_publish(Target to, Source from, Flag& flag) noexcept;
[[gnu::flatten]] void leave_batch_then_publish(Target to, Source from, Flag& flag) noexcept;
[[gnu::flatten]] void store_lines_then_publish(Lines lines, Flag& flag) noexcept;
[[gnu::flatten]] void store_lines_with_no_fence(Lines lines, Flag& flag) noexcept;

// A copy of the forms whose stream threshold each long size reaches.
void copy_past_caches(Target to, Source from) noexcept {
    ::foundation::os::detail::copy_bytes_(foreign_first(to), foreign_first(from), to.size(), 0);
}

void copy_then_publish(Target to, Source from, Flag& flag) noexcept {
    ::foundation::os::detail::copy_bytes_(foreign_first(to), foreign_first(from), to.size(), 0);
    mark_release_store();
    flag.store_release(1);
}

void fill_past_caches(Target to, unsigned char value) noexcept {
    ::foundation::os::detail::fill_bytes_<::foundation::os::StoreClass::past_caches>(foreign_first(to), value,
                                                                                     to.size());
}

// A batch of stores past the caches.  The body of a run of a batch has no
// fence.  The end of the batch fences its stores, and so does the end of its
// scope.
void end_batch_then_publish(Target to, Source from, Flag& flag) noexcept {
    ::foundation::os::StreamBatch batch{};
    ::foundation::os::detail::copy_up_<::foundation::os::detail::LoopStores::past_caches_unfenced>(
        foreign_first(to), foreign_first(from), to.size());
    static_cast<void>(std::move(batch).end());
    mark_release_store();
    flag.store_release(1);
}

void leave_batch_then_publish(Target to, Source from, Flag& flag) noexcept {
    {
        ::foundation::os::StreamBatch const batch{};
        ::foundation::os::detail::copy_up_<::foundation::os::detail::LoopStores::past_caches_unfenced>(
            foreign_first(to), foreign_first(from), to.size());
    }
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
