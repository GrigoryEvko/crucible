#pragma once

// The rate of the time-stamp counter that CPUID gives (foundation/os/Cpuid.h).
//
//   decode_counter_rate(source)   the rate from a source of leaves
//   read_counter_rate()           the rate of the calling core
//
// Leaf 0x15 of an Intel core gives the crystal clock in ECX, in hertz, and the
// ratio of the counter to it as EBX / EAX.  Each other case gives the rate of
// zero, and the caller then measures the rate (fixy/os/SpinBudget.h):
//   - a core of another vendor, which gives other words in that leaf
//   - a guest, because the leaf gives the rate of the host at most.  A
//     presence other than absent counts as a guest
//   - a core whose largest leaf is below 0x15
//   - a word of zero, and a rate of 2^32 ticks or more in each nanosecond,
//     which tick_rate_of of foundation/os/WaitBudget.h refuses
//
// This header is in the layer F0_doors of utils/rule-table.txt.  On aarch64 it
// declares nothing.

#include <foundation/Platform.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/Hypervisor.h>
#include <foundation/os/WaitBudget.h>

#include <cstdint>

namespace foundation::os {

#if defined(__x86_64__)

// The rate that leaf 0x15 of source gives, or the rate of zero (the header).
// Complexity: at most 3 reads of a leaf.
template <LeafSource Source>
[[nodiscard]] CRUCIBLE_INLINE constexpr TickRate decode_counter_rate(Source const& source) noexcept {
    constexpr std::uint32_t kLeafOfTheCounter = 0x15;
    constexpr std::uint64_t kNanosecondsPerSecond = 1000000000U;
    CpuidWords const base = source.words(0, 0);
    if (vendor_of(base) != CpuVendor::intel || base.eax < kLeafOfTheCounter) return TickRate{};
    if (presence_of_feature_leaf(source.words(kFeatureLeaf, 0)) != HypervisorPresence::absent) return TickRate{};
    CpuidWords const counter = source.words(kLeafOfTheCounter, 0);
    if (counter.eax == 0 || counter.ebx == 0 || counter.ecx == 0) return TickRate{};
    return tick_rate_of(SpinCounterTicks{std::uint64_t{counter.ecx} * counter.ebx},
                        WaitNanoseconds{std::uint64_t{counter.eax} * kNanosecondsPerSecond});
}

// The rate that leaf 0x15 of the calling core gives (decode_counter_rate).
[[nodiscard]] inline TickRate read_counter_rate() noexcept { return decode_counter_rate(CoreLeaves{}); }

#endif

}  // namespace foundation::os
