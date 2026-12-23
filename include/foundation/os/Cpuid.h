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
// The start of the stores past the caches (foundation/os/StreamStart.h) reads
// the vendor and the facts of the cache of level 3, and the calibration of the
// host reads the bytes of each cache of one core.
// The two instructions need no system header and no system call.  On aarch64
// the header declares nothing, and the auxiliary vector of
// foundation/os/Auxiliary.h gives the features.
//
// Leaf sources
//   A decode_ function of this header and of the headers above takes a source
//   of leaves (LeafSource): an object whose member words(leaf, subleaf) gives
//   the words of a leaf.  The read_ function beside it gives the decode the
//   leaves of the calling core (CoreLeaves).  So a test gives the decode the
//   leaves of a processor that the host is not
//   (test/foundation/processor_profiles.h), and it tests each bound that the
//   decode puts on the leaves.  Each decode always inlines, so a plain read
//   costs the CPUID instructions and no call.
//
//   A source is an object and not a body that the decode calls.  The gate of a
//   lent body is in foundation/Linear.h, whose reflection does not compile
//   with -ffreestanding, and the unit of the memory symbols takes that flag.
//
// This header is in the layer F0_doors of utils/rule-table.txt.

#include <foundation/Platform.h>

#include <cstdint>
#include <type_traits>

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

// A source of leaves (leaf sources).  A decode reads it through a const
// reference, so it consumes and changes nothing of the source.
template <class Source>
concept LeafSource = requires(Source const& source, std::uint32_t leaf, std::uint32_t subleaf) {
    requires noexcept(source.words(leaf, subleaf));
    requires std::is_same_v<decltype(source.words(leaf, subleaf)), CpuidWords>;
};

// The leaves of the calling core, and the register states that its OS saves.
//
// The start of the library of the memory symbols reads these leaves
// (src/foundation/os/Memory.cpp).  That library calls no function of the C
// library, so each function on the way from its start to a leaf stays in its
// caller in each build.  A function of its own could get a stack canary, whose
// check is such a call.  So these functions name the attribute, and not the
// mark CRUCIBLE_INLINE, which forces nothing in a build with a sanitizer.
struct CoreLeaves final {
    [[nodiscard, gnu::always_inline]] CpuidWords words(std::uint32_t leaf, std::uint32_t subleaf) const noexcept {
        return read_cpuid(leaf, subleaf);
    }

    // The word XCR0, for a core whose CPUID sets OSXSAVE (read_xcr0).
    [[nodiscard, gnu::always_inline]] std::uint64_t saved_states() const noexcept { return read_xcr0(); }
};

// The vendor of a core, from the text of leaf 0.  unknown for a text that no
// row names, such as a text that a hypervisor makes.
enum class CpuVendor : std::uint8_t {
    unknown = 0,
    intel,
    amd,
    hygon,
    centaur,
    shanghai,
};

namespace detail {

// The text of a vendor in the words of leaf 0, and the vendor.
struct VendorRow {
    std::uint32_t ebx = 0;
    std::uint32_t edx = 0;
    std::uint32_t ecx = 0;
    CpuVendor vendor = CpuVendor::unknown;
};

// The row of a text of 12 characters.  Leaf 0 gives the characters in EBX,
// then in EDX, then in ECX, the low byte first.
[[nodiscard]] consteval VendorRow vendor_row(char const (&text)[13], CpuVendor vendor) {
    auto const word_at = [&text](std::uint32_t first) {
        std::uint32_t word = 0;
        for (std::uint32_t offset = 0; offset < 4; ++offset) {
            word |= std::uint32_t{__builtin_bit_cast(std::uint8_t, text[first + offset])} << (8 * offset);
        }
        return word;
    };
    return VendorRow{.ebx = word_at(0), .edx = word_at(4), .ecx = word_at(8), .vendor = vendor};
}

inline constexpr VendorRow kVendorRows[] = {
    vendor_row("GenuineIntel", CpuVendor::intel),    vendor_row("AuthenticAMD", CpuVendor::amd),
    vendor_row("HygonGenuine", CpuVendor::hygon),    vendor_row("CentaurHauls", CpuVendor::centaur),
    vendor_row("  Shanghai  ", CpuVendor::shanghai),
};

}  // namespace detail

// The vendor that the words of leaf 0 name.  Complexity: one pass of the 5
// rows.
[[nodiscard]] constexpr CpuVendor vendor_of(CpuidWords words) noexcept {
    for (detail::VendorRow const& row : detail::kVendorRows) {
        if (row.ebx == words.ebx && row.edx == words.edx && row.ecx == words.ecx) return row.vendor;
    }
    return CpuVendor::unknown;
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

// The most threads that share the cache of a subleaf, which bits 14 to 25 of
// EAX give as a count less one.  Intel counts the thread numbers that the
// cache can have, so its count can be more than the threads of the core.  A
// subleaf of no cache gives 0.
[[nodiscard]] constexpr std::uint32_t cache_threads_of(CpuidWords words) noexcept {
    if (cache_kind_of(words) == 0) return 0;
    return ((words.eax >> 14) & 0xFFFU) + 1U;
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

// The facts of a cache of the core: its bytes, and the most threads that share
// it.  A fact that the core does not give is 0.
struct CacheFacts {
    std::uint64_t bytes = 0;
    std::uint32_t threads = 0;
    std::uint32_t pad_after_threads = 0;

    [[nodiscard]] friend constexpr bool operator==(CacheFacts const&, CacheFacts const&) noexcept = default;
};

// The facts of a cache of the core that the leaf of the deterministic cache
// parameters names, from the leaves of source, or no fact when the leaf names
// none.  On AMD the cache of level 3 is the cache of one complex of cores.  A
// hypervisor can give other words than the host, and a list with no end, so
// the walk ends after kMostCacheSubleaves subleaves.  The place of the function
// is a rule of the memory symbols (CoreLeaves).  Complexity: at most 19 reads
// of a leaf.
template <LeafSource Source>
[[nodiscard, gnu::always_inline]] constexpr CacheFacts decode_cache_facts(Source const& source,
                                                                          CoreCache cache) noexcept {
    std::uint32_t leaf = 0;
    if (source.words(0x80000000U, 0).eax >= kLeafOfAmdCaches
        && (source.words(0x80000001U, 0).ecx & kTopologyExtensionsBit) != 0) {
        leaf = kLeafOfAmdCaches;
    } else if (source.words(0, 0).eax >= kLeafOfIntelCaches) {
        leaf = kLeafOfIntelCaches;
    } else {
        return CacheFacts{};
    }
    for (std::uint32_t subleaf = 0; subleaf < kMostCacheSubleaves; ++subleaf) {
        CpuidWords const words = source.words(leaf, subleaf);
        if (cache_kind_of(words) == 0) return CacheFacts{};
        if (cache_level_of(words) == cache_level_of(cache) && cache_kind_of(words) == cache_kind_of(cache)) {
            return CacheFacts{.bytes = cache_bytes_of(words), .threads = cache_threads_of(words)};
        }
    }
    return CacheFacts{};
}

// The facts of a cache of the calling core (decode_cache_facts).
[[nodiscard, gnu::always_inline]] inline CacheFacts read_cache_facts(CoreCache cache) noexcept {
    return decode_cache_facts(CoreLeaves{}, cache);
}

// The bytes of a cache of the calling core, or 0 when the core names no such
// cache.
[[nodiscard]] inline std::uint64_t read_cache_bytes(CoreCache cache) noexcept { return read_cache_facts(cache).bytes; }

#endif

}  // namespace foundation::os
