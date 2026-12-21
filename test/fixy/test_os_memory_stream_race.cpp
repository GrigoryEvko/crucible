// A store past the caches in one thread and a plain store of the same byte in
// another thread, with no order between them.
//
// A store past the caches is a builtin of the target, and GCC gives it no
// check of ThreadSanitizer.  A form gives each such chunk to the sanitizer
// first (foundation/core/BuiltinAccess.h).  The first thread of this program
// stores past the caches, and the second thread writes one byte in the middle
// of the range.  The first and the last chunks of a copy are plain stores,
// which carry a check of their own, so the byte is far from the two ends.
// ThreadSanitizer must report a data race between the byte and the form.
//
// The byte comes first in each run, and the second thread stays alive until
// the end of the stores, because ThreadSanitizer gives no report of a race
// with an access whose stack it no longer holds.  The two threads step a count
// with relaxed order for that.  Such a step publishes nothing, so it gives
// the two accesses no order.
//
//   test_os_memory_stream_race        the memcpy of the base, of 4 KiB more
//                                     than its stream threshold
//   test_os_memory_stream_race lines  a run of PastCacheStores over 8 KiB
//
// test/fixy/CMakeLists.txt registers the program only in a build with
// ThreadSanitizer, and each test passes only on the report.

#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/MemoryLevel.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
using ::foundation::core::HeapArray;
using ::foundation::core::HeapCount;
using ::foundation::os::MemoryLine;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>>;
using Count = ::fixy::thread::BesideCount<2>;

// The lines of a range of PastCacheStores: 8 KiB.
constexpr std::size_t kLines = 128;

// The lines of a copy that stores past the caches: 4 KiB more than the stream
// threshold.  A host that names no cache of level 3 has no threshold, and the
// copy of 8 KiB then takes the plain stores, whose race gives a report too.
[[nodiscard]] std::size_t lines_of_copy() noexcept {
    std::size_t const stream_bytes = os::memory_stream_bytes();
    return stream_bytes == ~std::size_t{0} ? kLines : stream_bytes / sizeof(MemoryLine) + kLines / 2;
}

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[stream-store-race]: raw stores past the caches in one thread and a raw store of one byte in another, with no order, test that ThreadSanitizer sees each store past the caches")

// Each address goes through a number, which a body beside the caller can
// hold.
[[gnu::noipa]] void copy_past_caches(std::uintptr_t to, std::uintptr_t from, std::size_t size) noexcept {
    __builtin_memcpy(__builtin_bit_cast(std::uint8_t*, to), __builtin_bit_cast(std::uint8_t const*, from), size);
}

[[gnu::noipa]] void store_lines_past_caches(std::uintptr_t to, std::size_t lines) noexcept {
    os::PastCacheStores stores{};
    MemoryLine* const first = __builtin_bit_cast(MemoryLine*, to);
    for (std::size_t line = 0; line < lines; ++line) {
        stores.store(first[line], MemoryLine{7});
    }
}

[[gnu::noipa]] void write_middle_byte(std::uintptr_t to, std::size_t size) noexcept {
    *__builtin_bit_cast(std::uint8_t*, to + size / 2) = 1;
}

[[nodiscard]] std::uintptr_t address_of(HeapArray<MemoryLine>& lines) noexcept {
    return __builtin_bit_cast(std::uintptr_t, ::foundation::core::foreign_first(lines.view()));
}

CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The steps of the two threads: the byte is written, and the stores ended.
using Steps = ::foundation::core::Atomic<std::uint32_t, ::foundation::core::Counter>;

void wait_for_steps(Steps const& steps, std::uint32_t count) noexcept {
    while (steps.load_acquire() < count) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

}  // namespace

int main() {
    bool const uses_lines = ::fixy::os::args().get(1).is_some_and(
        [](::foundation::core::CText word) noexcept { return word.view() == ::foundation::core::TextView{"lines"}; });
    eff::Alloc const alloc = eff::testing::test().alloc;
    std::size_t const lines = uses_lines ? kLines : lines_of_copy();
    HeapCount<MemoryLine> const count = HeapCount<MemoryLine>::expect_fits(lines, "the lines of a range fit a layout");
    HeapArray<MemoryLine> source = ::foundation::core::mint_heap_array(alloc, count, MemoryLine{3});
    HeapArray<MemoryLine> target = ::foundation::core::mint_heap_array(alloc, count, MemoryLine{});
    std::uintptr_t const to = address_of(target);
    std::uintptr_t const from = address_of(source);
    Steps steps{0};
    ::fixy::thread::run_beside_each(
        StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, Count::check(2).expect("two threads"),
        [to, from, lines, uses_lines, &steps](::fixy::thread::BesideIndex index) noexcept {
            if (index.raw() == 1) {
                write_middle_byte(to, lines * sizeof(MemoryLine));
                static_cast<void>(steps.fetch_add_relaxed(1));
                wait_for_steps(steps, 2);
                return;
            }
            wait_for_steps(steps, 1);
            if (uses_lines) {
                store_lines_past_caches(to, lines);
            } else {
                copy_past_caches(to, from, lines * sizeof(MemoryLine));
            }
            static_cast<void>(steps.fetch_add_relaxed(1));
        },
        []() noexcept {})
        .expect("the door starts the threads");
    ::foundation::core::report(::foundation::core::Sink::Out, "the stores past the caches gave no report\n");
    return 0;
}
