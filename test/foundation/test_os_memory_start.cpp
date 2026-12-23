// A copy before the start step memory_facts, and the same copy after it.
//
// The start step memory_facts of src/foundation/os/Memory.cpp writes the
// count from which a copy of two ranges apart stores past the caches, by the
// rule of foundation/os/StreamStart.h.  Before the step the count is the
// largest count, so each copy stores through the caches.  A start function of
// this program runs at the step wait_facts, before memory_facts.  It reads the
// count, and it copies a block of the count of the step and 4 KiB more through
// the C symbol memmove, through the caches.  main then reads the count of the
// step, and it copies a block of the same count, which now stores past the
// caches.  Each copy must give the bytes of its source.  A core with no such
// start copies a block of 64 KiB before and after the step, through the caches
// both times.  The step also writes the count of a clear, which is the largest
// count before it and the one of the calling core after it.

#include <foundation/AlignedBytes.h>
#include <foundation/StartOrder.h>
#include <foundation/alloc/Layout.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Algorithms.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/StreamStart.h>

#include <cstddef>
#include <cstdint>

namespace {

using ::foundation::os::kNoStreamStart;

inline constexpr std::size_t kSmallCopyBytes = std::size_t{64} << 10;
inline constexpr std::size_t kPastTheCountBytes = 4096;

using Block = ::foundation::AlignedBytes<64>;

// The byte of the pattern of the source at a position.
[[nodiscard]] constexpr std::uint8_t pattern_at(std::size_t position) noexcept {
    std::size_t const mixed = position ^ (position >> 9) ^ (position >> 17);
    return static_cast<std::uint8_t>((mixed * 131U + 17U) & 0xFFU);
}

// The count of the copy of the test: the count of the step and 4 KiB more, or
// 64 KiB for a core with no start.
[[nodiscard]] std::size_t copy_bytes_of_core() noexcept {
#if defined(__x86_64__)
    std::size_t const start = ::foundation::os::read_stream_starts().copy;
    if (start != kNoStreamStart) return start + kPastTheCountBytes;
#endif
    return kSmallCopyBytes;
}

// The count of a clear that the step writes: the one of the calling core.
[[nodiscard]] std::size_t clear_bytes_of_core() noexcept {
#if defined(__x86_64__)
    return ::foundation::os::read_stream_starts().clear;
#else
    return kNoStreamStart;
#endif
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
    std::size_t clear_bytes = 0;
    std::size_t copy_bytes = 0;
    bool has_source_bytes = false;
};

constinit EarlyCopy early_copy{};

// The start function of the test, at the step wait_facts of
// foundation/StartOrder.h, before the step memory_facts.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::wait_facts))]] void
copy_before_the_memory_facts() noexcept {
    early_copy.stream_bytes = ::foundation::os::memory_stream_bytes();
    early_copy.clear_bytes = ::foundation::os::memory_clear_bytes();
    early_copy.copy_bytes = copy_bytes_of_core();
    early_copy.has_source_bytes = copies_the_source(early_copy.copy_bytes);
}

}  // namespace

int main() {
    CRUCIBLE_FATAL_INVARIANT(early_copy.stream_bytes == kNoStreamStart);
    CRUCIBLE_FATAL_INVARIANT(early_copy.clear_bytes == kNoStreamStart);
    CRUCIBLE_FATAL_INVARIANT(::foundation::os::memory_clear_bytes() == clear_bytes_of_core());
    CRUCIBLE_FATAL_INVARIANT(early_copy.has_source_bytes);
    std::size_t const stream_bytes = ::foundation::os::memory_stream_bytes();
    if (early_copy.copy_bytes == kSmallCopyBytes) {
        CRUCIBLE_FATAL_INVARIANT(stream_bytes == kNoStreamStart);
    } else {
        CRUCIBLE_FATAL_INVARIANT(stream_bytes + kPastTheCountBytes == early_copy.copy_bytes);
    }
    CRUCIBLE_FATAL_INVARIANT(copies_the_source(early_copy.copy_bytes));
    ::foundation::core::report(::foundation::core::Sink::Out,
                               "test_os_memory_start: the copy before the start step and the copy after it give "
                               "the bytes of the source\n");
    return 0;
}
