#pragma once

// The hypervisor door of the base: the facts that a guest reads about its
// hypervisor through CPUID (foundation/os/Cpuid.h).
//
//   read_hypervisor_presence()   present or absent from bit 31 of ECX of leaf
//                                1, one CPUID.  On aarch64 it gives unknown
//   read_hypervisor_facts()      the kind, the signature, the largest leaf,
//                                the KVM features and hints, and the rates of
//                                the TSC and of the APIC bus, or none when no
//                                hypervisor is present.  x86_64 only
//   decode_hypervisor_facts(read_leaf)
//                                the same facts from a reader of leaves, with
//                                no CPUID: the parse that a test feeds with
//                                crafted words
//
// Order of the reads
//   The door reads bit 31 of ECX of leaf 1 first.  With no such bit, it reads
//   no leaf at 0x40000000 or above, because a core with no hypervisor gives
//   the words of its largest basic leaf there.  Leaf 0x40000000 gives the
//   largest hypervisor leaf in EAX and 12 bytes of signature in EBX, ECX and
//   EDX.
//
// KVM
//   A hypervisor that also offers the leaves of another, such as KVM with the
//   enlightenments of Hyper-V, puts the KVM leaves at a later base.  The door
//   looks for the KVM signature at 0x40000000 + k * 0x100 below 0x40010000,
//   as kvm_cpuid_base of Linux does.  At the KVM base B, EAX of leaf B + 1
//   holds the features and EDX the hints.  The door names each bit that Linux
//   names (asm/kvm_para.h), and it counts each other set bit, so a new bit is
//   never read as a known one.
//
// Rates
//   KVM and VMware give the rates of the TSC and of the APIC bus in kHz in EAX
//   and EBX of leaf B + 0x10, when the largest leaf at B reaches it.  A kHz is
//   one cycle in each millisecond, so the type is a quantity of cycles per
//   millisecond.  A zero word gives no rate.
//
// Cost
//   Each CPUID in a guest is an exit to the hypervisor, of some microseconds.
//   read_hypervisor_facts reads at most 259 leaves, so a caller reads it one
//   time at start and keeps the facts.  read_hypervisor_presence reads one
//   leaf.

#include <foundation/Linear.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/FlagBits.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Scalar.h>
#include <foundation/os/Cpuid.h>
#include <foundation/reflect/EnumName.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation::os {

// Whether the code runs under a hypervisor.  unknown where the core has no
// such bit, as on aarch64.
enum class HypervisorPresence : std::uint8_t {
    present,
    absent,
    unknown,
};

#if defined(__x86_64__)

// The leaf of the signature of the first hypervisor, and the bounds and the
// step of the search for the KVM base.
inline constexpr std::uint32_t kHypervisorBaseLeaf = 0x40000000U;
inline constexpr std::uint32_t kHypervisorSearchEnd = 0x40010000U;

// The end of the range of the leaves that Intel and AMD keep for a
// hypervisor, 0x40000000 to 0x4FFFFFFF.
inline constexpr std::uint32_t kHypervisorLeafEnd = 0x50000000U;
inline constexpr std::uint32_t kHypervisorBaseStep = 0x100U;

// The leaf of the features and of the rates, after a base.
inline constexpr std::uint32_t kHypervisorFeatureOffset = 1U;
inline constexpr std::uint32_t kHypervisorTimingOffset = 0x10U;

// The leaf of the features of the core, and its bit of a hypervisor.
inline constexpr std::uint32_t kFeatureLeaf = 1U;
inline constexpr std::uint32_t kHypervisorPresentBit = std::uint32_t{1} << 31U;

// The number of a leaf of CPUID.
using CpuidLeaf = core::Id<struct CpuidLeafTag, std::uint32_t>;

// The kind of a hypervisor, from its signature.  other for a signature that
// no row names: the signature then tells the hypervisor.
enum class HypervisorKind : std::uint8_t {
    kvm,
    hyperv,
    vmware,
    xen,
    other,
};

// The 12 bytes of the signature of a hypervisor: the words EBX, ECX and EDX
// of its base leaf, four bytes in each word, the low byte first.  The bytes
// can hold zeros, as the signature of KVM does.
class HypervisorSignature final {
public:
    static constexpr std::size_t capacity = 12;

    constexpr HypervisorSignature() noexcept = default;

    // The signature in the words EBX, ECX and EDX of a base leaf.
    explicit constexpr HypervisorSignature(CpuidWords const& base_leaf) noexcept
        : ebx_{base_leaf.ebx}, ecx_{base_leaf.ecx}, edx_{base_leaf.edx} {}

    // The byte at position.
    [[nodiscard]] constexpr char byte_at(core::Index<capacity> position) const noexcept {
        std::size_t const raw = position.raw();
        std::uint32_t const word = raw < 4 ? ebx_ : (raw < 8 ? ecx_ : edx_);
        return core::bit_cast<char>(core::wrapping_narrow<std::uint8_t>(word >> (8U * (raw % 4U))));
    }

    [[nodiscard]] friend constexpr bool operator==(HypervisorSignature const&,
                                                   HypervisorSignature const&) noexcept = default;

private:
    std::uint32_t ebx_ = 0;
    std::uint32_t ecx_ = 0;
    std::uint32_t edx_ = 0;
};

// The features of KVM in EAX of leaf B + 1, each the bit of asm/kvm_para.h.
enum class KvmFeature : std::uint32_t {
    clocksource = std::uint32_t{1} << 0U,
    nop_io_delay = std::uint32_t{1} << 1U,
    mmu_op = std::uint32_t{1} << 2U,
    clocksource2 = std::uint32_t{1} << 3U,
    async_pf = std::uint32_t{1} << 4U,
    steal_time = std::uint32_t{1} << 5U,
    pv_eoi = std::uint32_t{1} << 6U,
    pv_unhalt = std::uint32_t{1} << 7U,
    pv_tlb_flush = std::uint32_t{1} << 9U,
    async_pf_vmexit = std::uint32_t{1} << 10U,
    pv_send_ipi = std::uint32_t{1} << 11U,
    poll_control = std::uint32_t{1} << 12U,
    pv_sched_yield = std::uint32_t{1} << 13U,
    async_pf_int = std::uint32_t{1} << 14U,
    msi_ext_dest_id = std::uint32_t{1} << 15U,
    hc_map_gpa_range = std::uint32_t{1} << 16U,
    migration_control = std::uint32_t{1} << 17U,
    clocksource_stable = std::uint32_t{1} << 24U,
};

// The hints of KVM in EDX of leaf B + 1.  realtime tells that each vCPU has a
// physical CPU of its own.
enum class KvmHint : std::uint32_t {
    realtime = std::uint32_t{1} << 0U,
};

// The domain of a count of the set bits of a word that no enumerator of E
// names.
template <::foundation::reflect::ScopedEnum E>
struct UnnamedBitOf final {};

// The bits of a word of CPUID: the bits that E names, and the count of the
// other set bits.
template <::foundation::reflect::ScopedEnum E>
struct KnownBits {
    core::Bits<E> named{};
    core::CountOf<UnnamedBitOf<E>, std::uint32_t> unnamed_count{0U};
};

namespace detail {

// The mask of each bit that an enumerator of E names.
template <::foundation::reflect::ScopedEnum E>
inline constexpr std::underlying_type_t<E> named_mask_of = [] {
    std::underlying_type_t<E> mask = 0;
    ::foundation::reflect::for_each_single_bit_enumerator_value<E>(
        [&mask](E flag) noexcept { mask = mask | static_cast<std::underlying_type_t<E>>(flag); });
    return mask;
}();

}  // namespace detail

// The bits of word, split into the bits that E names and the count of the
// others.
template <::foundation::reflect::ScopedEnum E>
[[nodiscard]] constexpr KnownBits<E> known_bits_of(std::underlying_type_t<E> word) noexcept {
    std::underlying_type_t<E> const mask = detail::named_mask_of<E>;
    return KnownBits<E>{
        .named = core::Bits<E>::from_raw(word & mask),
        // popcount gives 0 to 32, so its bits are the count.
        .unnamed_count = core::CountOf<UnnamedBitOf<E>, std::uint32_t>{core::wrapping_narrow<std::uint32_t>(
            core::popcount(word & ~mask))},
    };
}

// A rate in cycles for each millisecond: a rate in kHz.
using CycleRate = core::Quantity<core::unit::Quotient<core::unit::Cycle, core::unit::Millisecond>, std::uint32_t>;

// The facts of KVM at its base leaf.
struct KvmFacts {
    CpuidLeaf base{kHypervisorBaseLeaf};
    KnownBits<KvmFeature> features{};
    KnownBits<KvmHint> hints{};
};

// The facts of a hypervisor (the header).  The largest leaf is none when EAX
// of the base leaf names no leaf of the range of a hypervisor, such as the
// zero that some versions of KVM give.
struct HypervisorFacts {
    HypervisorKind kind = HypervisorKind::other;
    HypervisorSignature signature{};
    core::Option<CpuidLeaf> largest_leaf{};
    core::Option<KvmFacts> kvm{};
    core::Option<CycleRate> tsc_rate{};
    core::Option<CycleRate> apic_bus_rate{};
};

namespace detail {

// The signature that text spells, with the zero after it.
[[nodiscard]] consteval HypervisorSignature signature_of_text(char const (&text)[HypervisorSignature::capacity + 1]) {
    auto const word_at = [&text](std::size_t first) {
        std::uint32_t word = 0;
        for (std::size_t offset = 0; offset < 4; ++offset) {
            word = word | (std::uint32_t{core::bit_cast<std::uint8_t>(text[first + offset])} << (8U * offset));
        }
        return word;
    };
    return HypervisorSignature{CpuidWords{.eax = 0, .ebx = word_at(0), .ecx = word_at(4), .edx = word_at(8)}};
}

// A signature and the kind that it names.
struct SignatureRow {
    HypervisorSignature signature{};
    HypervisorKind kind = HypervisorKind::other;
};

inline constexpr HypervisorSignature kKvmSignature = signature_of_text("KVMKVMKVM\0\0\0");

inline constexpr SignatureRow kSignatureRows[] = {
    {kKvmSignature, HypervisorKind::kvm},
    {signature_of_text("Microsoft Hv"), HypervisorKind::hyperv},
    {signature_of_text("VMwareVMware"), HypervisorKind::vmware},
    {signature_of_text("XenVMMXenVMM"), HypervisorKind::xen},
};

// The kind that signature names.  Complexity: at most four compares.
[[nodiscard]] constexpr HypervisorKind kind_of_signature(HypervisorSignature const& signature) noexcept {
    for (SignatureRow const& row : kSignatureRows) {
        if (row.signature == signature) return row.kind;
    }
    return HypervisorKind::other;
}

// The leaf of the rates after base, when the largest leaf at base reaches it.
// A largest leaf outside the range of a hypervisor names no leaf, so it gives
// none.
[[nodiscard]] constexpr core::Option<std::uint32_t> timing_leaf_of(std::uint32_t base, std::uint32_t largest) noexcept {
    std::uint32_t const timing = base + kHypervisorTimingOffset;
    if (largest < timing || largest >= kHypervisorLeafEnd) return core::Option<std::uint32_t>{};
    return core::Option<std::uint32_t>::some(timing);
}

// The rate of word, or none for zero.
[[nodiscard]] constexpr core::Option<CycleRate> rate_of_word(std::uint32_t word) noexcept {
    if (word == 0) return core::Option<CycleRate>{};
    return core::Option<CycleRate>::some(CycleRate{word});
}

}  // namespace detail

// The presence that the words of leaf 1 give.
[[nodiscard]] constexpr HypervisorPresence presence_of_feature_leaf(CpuidWords const& feature_leaf) noexcept {
    return (feature_leaf.ecx & kHypervisorPresentBit) != 0 ? HypervisorPresence::present : HypervisorPresence::absent;
}

// The facts of the hypervisor from read_leaf, which gives the words of a leaf
// with the subleaf 0, or none when leaf 1 names no hypervisor (the header).
// The decode calls read_leaf many times with no consume, so read_leaf holds no
// linear value by value (HoldsNoLinearValue of foundation/Linear.h).
// Complexity: at most 259 reads of a leaf.
template <class ReadLeaf>
    requires ::foundation::linear::LentNothrowCallTo<CpuidWords, ReadLeaf&, std::uint32_t>
          && ::foundation::linear::HoldsNoLinearValue<ReadLeaf>
[[nodiscard]] constexpr core::Option<HypervisorFacts> decode_hypervisor_facts(ReadLeaf&& read_leaf) noexcept {
    ::foundation::linear::lend_kept(read_leaf);
    auto const read = [&read_leaf](std::uint32_t leaf) noexcept -> CpuidWords {
        return ::foundation::linear::call_lent(read_leaf, leaf);
    };
    if (presence_of_feature_leaf(read(kFeatureLeaf)) != HypervisorPresence::present) {
        return core::Option<HypervisorFacts>{};
    }
    CpuidWords const first = read(kHypervisorBaseLeaf);
    HypervisorFacts facts{};
    facts.signature = HypervisorSignature{first};
    facts.kind = detail::kind_of_signature(facts.signature);
    if (first.eax >= kHypervisorBaseLeaf && first.eax < kHypervisorLeafEnd) {
        facts.largest_leaf = core::Option<CpuidLeaf>::some(CpuidLeaf{first.eax});
    }
    std::uint32_t kvm_largest = 0;
    for (std::uint32_t base = kHypervisorBaseLeaf; base < kHypervisorSearchEnd; base += kHypervisorBaseStep) {
        CpuidWords const words = base == kHypervisorBaseLeaf ? first : read(base);
        if (HypervisorSignature{words} != detail::kKvmSignature) continue;
        CpuidWords const features = read(base + kHypervisorFeatureOffset);
        facts.kvm = core::Option<KvmFacts>::some(KvmFacts{
            .base = CpuidLeaf{base},
            .features = known_bits_of<KvmFeature>(features.eax),
            .hints = known_bits_of<KvmHint>(features.edx),
        });
        kvm_largest = words.eax;
        break;
    }
    core::Option<std::uint32_t> timing{};
    for (KvmFacts const& kvm : facts.kvm)
        timing = detail::timing_leaf_of(kvm.base.raw(), kvm_largest);
    if (facts.kvm.is_none() && facts.kind == HypervisorKind::vmware) {
        timing = detail::timing_leaf_of(kHypervisorBaseLeaf, first.eax);
    }
    for (std::uint32_t const leaf : timing) {
        CpuidWords const rates = read(leaf);
        facts.tsc_rate = detail::rate_of_word(rates.eax);
        facts.apic_bus_rate = detail::rate_of_word(rates.ebx);
    }
    return core::Option<HypervisorFacts>::some(facts);
}

// The facts of the hypervisor of this core, or none when no hypervisor is
// present (the header).  The body is in src/foundation/os/Hypervisor.cpp.
[[nodiscard]] core::Option<HypervisorFacts> read_hypervisor_facts() noexcept;

#endif

// Whether the code runs under a hypervisor (the header).
[[nodiscard]] inline HypervisorPresence read_hypervisor_presence() noexcept {
#if defined(__x86_64__)
    return presence_of_feature_leaf(read_cpuid(kFeatureLeaf, 0));
#else
    return HypervisorPresence::unknown;
#endif
}

}  // namespace foundation::os
