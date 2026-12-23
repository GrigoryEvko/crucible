// A copy past the caches in one thread, published to a second thread with a
// release store, through the memmove of the base.
//
// A copy of two ranges apart of at least memory_stream_bytes() stores past
// the caches with non-temporal stores, which are weakly ordered.  The copy
// ends them with a store fence before it returns, so a release store after
// the copy publishes its bytes, as it does after a plain copy.  The first
// thread of this program copies a block of 32 MiB, or of the count of the
// start fact and 4 KiB more when that count is larger, and then stores a
// flag with release order.  The second thread waits for the flag with
// acquire loads, and then compares the target with the source.  Each byte
// must be the byte of the source.  A core whose CPUID names no cache of
// level 3 copies through the caches, and the test then states the same
// order for a plain copy.  Each body holds the two addresses as integers,
// which a body beside the caller can hold, and the copy and the compare run
// in an opt-out region of the class PROBE.

#include <fixy/os/ThreadTasks.h>
#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/alloc/Layout.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/MemoryLevel.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Count = ::fixy::thread::BesideCount<2>;
using Bytes = ::foundation::alloc::BlockBytes<64>;

inline constexpr std::size_t kNoStreamBytes = ~std::size_t{0};
inline constexpr std::size_t kLeastCopyBytes = std::size_t{32} << 20;
inline constexpr std::size_t kPastTheCountBytes = 4096;

// The count of the copy: 32 MiB, or the count of the start fact and 4 KiB
// more when that count is larger, so the copy stores past the caches.
[[nodiscard]] std::size_t copy_bytes_of_core() noexcept {
    std::size_t const stream_bytes = ::foundation::os::memory_stream_bytes();
    if (stream_bytes == kNoStreamBytes || stream_bytes + kPastTheCountBytes <= kLeastCopyBytes) return kLeastCopyBytes;
    return stream_bytes + kPastTheCountBytes;
}

}  // namespace

int main() {
    eff::Alloc const alloc = eff::testing::test().alloc;
    std::size_t const count = copy_bytes_of_core();
    Bytes const bytes = Bytes::check(count).expect("the count of the copy is a count of bytes");
    ::foundation::AlignedBytes<64> source = ::foundation::mint_aligned_bytes(alloc, bytes).fill(std::uint8_t{0x3C});
    ::foundation::AlignedBytes<64> target = ::foundation::mint_aligned_bytes(alloc, bytes).fill(std::uint8_t{0xA5});
    ::foundation::core::Atomic<std::uint32_t> published{0};
    ::foundation::core::Atomic<std::uint32_t> differs{0};
    CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[stream-copy-publish]: a raw copy past the caches in one thread, which a release store publishes, tests that its store fence keeps the order of a plain copy")
    std::uintptr_t const to = __builtin_bit_cast(std::uintptr_t, ::foundation::core::foreign_first(target.view()));
    std::uintptr_t const from = __builtin_bit_cast(std::uintptr_t, ::foundation::core::foreign_first(source.view()));
    ::fixy::thread::run_beside_each(
        StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, Count::check(2).expect("two threads"),
        [to, from, count, &published, &differs](::fixy::thread::BesideIndex index) noexcept {
            if (index.raw() == 0) {
                __builtin_memmove(__builtin_bit_cast(std::uint8_t*, to), __builtin_bit_cast(std::uint8_t const*, from),
                                  count);
                published.store_release(1);
                return;
            }
            while (published.load_acquire() == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
            int const order = __builtin_memcmp(__builtin_bit_cast(std::uint8_t const*, to),
                                               __builtin_bit_cast(std::uint8_t const*, from), count);
            differs.store_release(order == 0 ? 0U : 1U);
        },
        []() noexcept {})
        .expect("the door starts the threads");
    CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
    CRUCIBLE_FATAL_INVARIANT(differs.load_acquire() == 0);
    ::foundation::core::report(::foundation::core::Sink::Out,
                               "test_os_memory_publish: the published copy gives the bytes of the source\n");
    return 0;
}
