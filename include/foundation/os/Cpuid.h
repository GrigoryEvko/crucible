#pragma once

// The CPUID door of the base: one read of a leaf of the CPUID instruction of
// x86_64.
//
// CPUID gives the features of the core and the rate of its time-stamp
// counter.  The spin-hint door of foundation/os/SpinHint.h reads the wait
// features, and the spin budget of fixy/os/SpinBudget.h reads the vendor and
// the rate of the counter.  The hypervisor door of foundation/os/Hypervisor.h
// reads the hypervisor bit of leaf 1 and each leaf of a hypervisor, and it
// is the one reader of them.  The cell of 128 bits of
// foundation/os/WideAtomic.h reads the bits AVX and CMPXCHG16B and the
// vendor, to know if a vector move of 16 bytes is one access.  The level door of
// foundation/os/X86Level.h reads the features of each x86-64 level, and the
// word XCR0 of XGETBV, which tells the register states that the OS saves.
// The memory symbols of src/foundation/os/Memory.cpp read the bytes of the
// cache of level 3 of the leaf of the deterministic cache parameters, and the
// calibration of the host reads the bytes of each cache of one core.
// The two instructions need no system header and no system call.  On aarch64
// the header declares nothing, and the auxiliary vector of
// foundation/os/Auxiliary.h gives the features.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <cstdint>

namespace foundation::os {

#if defined(__x86_64__)

// The four words that CPUID gives for one leaf and one subleaf.
struct CpuidWords {
    std::uint32_t eax = 0;
    std::uint32_t ebx = 0;
    std::uint32_t ecx = 0;
    std::uint32_t edx = 0;
};

// The words of the leaf LEAF and the subleaf SUBLEAF.  A leaf above the
// largest leaf of the core gives the words of the largest basic leaf, so a
// caller reads the largest leaf first (the word EAX of leaf 0, or of leaf
// 0x80000000 for the extended leaves).
[[nodiscard]] inline CpuidWords read_cpuid(std::uint32_t leaf, std::uint32_t subleaf) noexcept {
    CpuidWords words{};
    asm volatile("cpuid"
                 : "=a"(words.eax), "=b"(words.ebx), "=c"(words.ecx), "=d"(words.edx)
                 : "a"(leaf), "c"(subleaf));
    return words;
}

// The word of the extended control register XCR0, which XGETBV gives.  Each
// bit of XCR0 names a state of the registers that the OS saves at a switch of
// the context.  The instruction exists only when CPUID sets the bit OSXSAVE
// (bit 27 of the word ECX of leaf 1), so a caller reads that bit first.  The
// asm names the instruction, so the unit needs no -mxsave.
[[nodiscard]] inline std::uint64_t read_xcr0() noexcept {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
    asm volatile("xgetbv" : "=a"(low), "=d"(high) : "c"(0U));
    return (std::uint64_t{high} << 32) | low;
}

// The leaves of the deterministic cache parameters: leaf 4 of Intel, and
// leaf 0x8000001D of AMD, which the bit TOPOEXT (bit 22 of the word ECX of
// leaf 0x80000001) states.  The two leaves share one layout: each subleaf
// describes one cache, and the first subleaf of the kind 0 ends the list.
inline constexpr std::uint32_t kLeafOfIntelCaches = 4;
inline constexpr std::uint32_t kLeafOfAmdCaches = 0x8000001DU;
inline constexpr std::uint32_t kTopologyExtensionsBit = 1U << 22;
inline constexpr std::uint32_t kMostCacheSubleaves = 16;

// The kind of the cache of a subleaf: 0 for no cache, 1 for data, 2 for
// code, and 3 for data and code.
[[nodiscard]] constexpr std::uint32_t cache_kind_of(CpuidWords words) noexcept { return words.eax & 0x1FU; }

// The level of the cache of a subleaf, 1 to 3.
[[nodiscard]] constexpr std::uint32_t cache_level_of(CpuidWords words) noexcept { return (words.eax >> 5) & 0x7U; }

// The bytes of the cache of a subleaf: its ways, its partitions, the bytes of
// its line and its sets, each of which the subleaf gives as a count less one.
// A subleaf of no cache gives 0.  The four largest counts give 2^64, so a
// product that does not fit 64 bits names no real cache, and it gives 0.
[[nodiscard]] constexpr std::uint64_t cache_bytes_of(CpuidWords words) noexcept {
    if (cache_kind_of(words) == 0) return 0;
    std::uint64_t const ways = ((words.ebx >> 22) & 0x3FFU) + 1U;
    std::uint64_t const partitions = ((words.ebx >> 12) & 0x3FFU) + 1U;
    std::uint64_t const line = (words.ebx & 0xFFFU) + 1U;
    std::uint64_t const sets = std::uint64_t{words.ecx} + 1U;
    std::uint64_t bytes = 0;
    if (__builtin_mul_overflow(ways * partitions, line * sets, &bytes)) return 0;
    return bytes;
}

// A cache of the core that the leaf of the deterministic cache parameters
// names: the data cache of level 1, and the caches of level 2 and 3 for data
// and code.
enum class CoreCache : std::uint8_t {
    Level1Data,
    Level2,
    Level3,
};

// The level and the kind of the subleaf of a cache of the core: the kind 1
// for data, and 3 for data and code.
[[nodiscard]] constexpr std::uint32_t cache_level_of(CoreCache cache) noexcept {
    return cache == CoreCache::Level1Data ? 1 : (cache == CoreCache::Level2 ? 2 : 3);
}
[[nodiscard]] constexpr std::uint32_t cache_kind_of(CoreCache cache) noexcept {
    return cache == CoreCache::Level1Data ? 1 : 3;
}

// The bytes of a cache of the core that the leaf of the deterministic cache
// parameters names, or 0 when it names none.  On AMD the cache of level 3 is
// the cache of one complex of cores.  A hypervisor can give other words than
// the host.  Complexity: at most 20 reads of CPUID.
[[nodiscard]] inline std::uint64_t read_cache_bytes(CoreCache cache) noexcept {
    std::uint32_t leaf = 0;
    if (read_cpuid(0x80000000U, 0).eax >= kLeafOfAmdCaches
        && (read_cpuid(0x80000001U, 0).ecx & kTopologyExtensionsBit) != 0) {
        leaf = kLeafOfAmdCaches;
    } else if (read_cpuid(0, 0).eax >= kLeafOfIntelCaches) {
        leaf = kLeafOfIntelCaches;
    } else {
        return 0;
    }
    for (std::uint32_t subleaf = 0; subleaf < kMostCacheSubleaves; ++subleaf) {
        CpuidWords const words = read_cpuid(leaf, subleaf);
        if (cache_kind_of(words) == 0) return 0;
        if (cache_level_of(words) == cache_level_of(cache) && cache_kind_of(words) == cache_kind_of(cache)) {
            return cache_bytes_of(words);
        }
    }
    return 0;
}

#endif

}  // namespace foundation::os
