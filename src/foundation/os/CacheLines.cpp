// The door of foundation/os/CacheLines.h: the features of the core, the flush of one line on each
// architecture, and the walk over the lines of a run.

#include <foundation/os/CacheLines.h>

#include <foundation/os/Cpuid.h>

#include <cstddef>
#include <cstdint>

namespace foundation::os {

namespace {

// The least line of the caches of the calling core, in bytes.
[[nodiscard]] std::size_t read_least_line() noexcept {
#if defined(__x86_64__)
    return 64;
#elif defined(__aarch64__)
    // DminLine, the bits 16 to 19 of CTR_EL0: the logarithm of the words of 4 bytes in the least line.
    std::uint64_t cache_type = 0;
    __asm__("mrs %0, ctr_el0" : "=r"(cache_type));
    return std::size_t{4} << (cache_type >> 16 & 0xF);
#endif
}

// True when a flush of the core does not wait for the flush before it: CLFLUSHOPT, the bit 23 of the
// word EBX of CPUID leaf 7, and DC CIVAC on each aarch64 core.
[[nodiscard]] bool has_unordered_flush() noexcept {
#if defined(__x86_64__)
    constexpr std::uint32_t kLeafOfFeatures = 7;
    constexpr std::uint32_t kClflushopt = std::uint32_t{1} << 23;
    return read_cpuid(0, 0).eax >= kLeafOfFeatures && (read_cpuid(kLeafOfFeatures, 0).ebx & kClflushopt) != 0;
#elif defined(__aarch64__)
    return true;
#endif
}

// Calls flush with an address in each line of the run, for lines of line bytes.
template <class Flush>
void walk_lines(core::View<std::uint8_t const> bytes, std::size_t line, Flush const& flush) noexcept {
    std::uint8_t const* const first = first_of_(core::detail::BaseLayerRead{}, bytes);
    for (std::size_t offset = 0; offset < bytes.size(); offset += line)
        flush(first + offset);
    // The run can begin inside of a line.  The steps then end before the line of the last byte, so that
    // byte gets a flush of its own.
    flush(first + (bytes.size() - 1));
}

}  // namespace

LineEvictor::LineEvictor() noexcept : line_{read_least_line()}, is_unordered_{has_unordered_flush()} {}

void LineEvictor::evict(core::View<std::uint8_t const> bytes) const noexcept {
    if (bytes.size() == 0) return;
#if defined(__x86_64__)
    if (is_unordered_) {
        walk_lines(bytes, line_, [](std::uint8_t const* address) noexcept {
            __asm__ __volatile__("clflushopt %a0" : : "p"(address) : "memory");
        });
    } else {
        walk_lines(bytes, line_, [](std::uint8_t const* address) noexcept {
            __asm__ __volatile__("clflush %a0" : : "p"(address) : "memory");
        });
    }
    __asm__ __volatile__("sfence" : : : "memory");
#elif defined(__aarch64__)
    walk_lines(bytes, line_, [](std::uint8_t const* address) noexcept {
        __asm__ __volatile__("dc civac, %0" : : "r"(address) : "memory");
    });
    __asm__ __volatile__("dsb ish" : : : "memory");
#endif
}

}  // namespace foundation::os
