// A copy before the start step memory_facts, and the same copy after it.
//
// The start step memory_facts of src/foundation/os/Memory.cpp writes the
// count from which a copy of two ranges apart stores past the caches: three
// quarters of the cache of level 3 that CPUID names.  Before the step the
// count is the largest count, so each copy stores through the caches.  A
// start function of this program runs at the step wait_facts, before
// memory_facts.  It reads the count, and it copies a block of the count of
// the step and 4 KiB more through the C symbol memmove, through the caches.
// main then reads the count of the step, and it copies a block of the same
// count, which now stores past the caches.  Each copy must give the bytes of
// its source.  A core whose CPUID names no cache of level 3 copies a block of
// 64 KiB before and after the step, through the caches both times.

#include <foundation/AlignedBytes.h>
#include <foundation/StartOrder.h>
#include <foundation/alloc/Layout.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/MemoryLevel.h>

#include <cstddef>
#include <cstdint>

namespace {

inline constexpr std::size_t kNoStreamBytes = ~std::size_t{0};
inline constexpr std::size_t kSmallCopyBytes = std::size_t{64} << 10;
inline constexpr std::size_t kPastTheCountBytes = 4096;

using Block = ::foundation::AlignedBytes<64>;

// The byte of the pattern of the source at a position.
[[nodiscard]] constexpr std::uint8_t pattern_at(std::size_t position) noexcept {
    std::size_t const mixed = position ^ (position >> 9) ^ (position >> 17);
    return static_cast<std::uint8_t>((mixed * 131U + 17U) & 0xFFU);
}

// The count of the copy of the test: the count of the step and 4 KiB more,
// from the cache of level 3 that CPUID names, or 64 KiB with no such cache.
[[nodiscard]] std::size_t copy_bytes_of_core() noexcept {
#if defined(__x86_64__)
    std::uint64_t const level3 = ::foundation::os::read_cache_bytes(::foundation::os::CoreCache::Level3);
    if (level3 != 0) return level3 / 4 * 3 + kPastTheCountBytes;
#endif
    return kSmallCopyBytes;
}

// True when a copy of count bytes through the C symbol memmove gives the
// bytes of its source.  Complexity: linear in count.
[[nodiscard]] bool copies_the_source(std::size_t count) noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    ::foundation::alloc::BlockBytes<64> const bytes =
        ::foundation::alloc::BlockBytes<64>::check(count).expect("the count of the copy is a count of bytes");
    Block source = ::foundation::mint_aligned_bytes(alloc, bytes).fill(std::uint8_t{0});
    std::size_t position = 0;
    for (std::uint8_t& byte : source.view()) {
        byte = pattern_at(position);
        ++position;
    }
    Block target = ::foundation::mint_aligned_bytes(alloc, bytes).fill(std::uint8_t{0xA5});
    Block const& reader = source;
    ::foundation::core::copy(target.view(), reader.view()).expect("the two blocks have one count");
    position = 0;
    for (std::uint8_t const byte : reader.view()) {
        if (*target.view().get(position).expect("the target holds the count") != byte) return false;
        ++position;
    }
    return true;
}

// The record of the copy before the step.
struct EarlyCopy final {
    std::size_t stream_bytes = 0;
    std::size_t copy_bytes = 0;
    bool has_source_bytes = false;
};

constinit EarlyCopy early_copy{};

// The start function of the test, at the step wait_facts of
// foundation/StartOrder.h, before the step memory_facts.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::wait_facts))]] void
copy_before_the_memory_facts() noexcept {
    early_copy.stream_bytes = ::foundation::os::memory_stream_bytes();
    early_copy.copy_bytes = copy_bytes_of_core();
    early_copy.has_source_bytes = copies_the_source(early_copy.copy_bytes);
}

}  // namespace

int main() {
    CRUCIBLE_FATAL_INVARIANT(early_copy.stream_bytes == kNoStreamBytes);
    CRUCIBLE_FATAL_INVARIANT(early_copy.has_source_bytes);
    std::size_t const stream_bytes = ::foundation::os::memory_stream_bytes();
    if (early_copy.copy_bytes == kSmallCopyBytes) {
        CRUCIBLE_FATAL_INVARIANT(stream_bytes == kNoStreamBytes);
    } else {
        CRUCIBLE_FATAL_INVARIANT(stream_bytes + kPastTheCountBytes == early_copy.copy_bytes);
    }
    CRUCIBLE_FATAL_INVARIANT(copies_the_source(early_copy.copy_bytes));
    ::foundation::core::report(::foundation::core::Sink::Out,
                               "test_os_memory_start: the copy before the start step and the copy after it give "
                               "the bytes of the source\n");
    return 0;
}
