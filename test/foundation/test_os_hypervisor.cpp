// Tests of the hypervisor door of foundation/os/Hypervisor.h.
//
// The decode: crafted leaves of CPUID give the facts of a core with no
// hypervisor, which reads no hypervisor leaf, of a KVM guest with the words
// of a host of this project, of KVM at the base 0x40000100 under the leaves
// of Hyper-V, of VMware, of an unknown signature, of a word with bits that no
// feature names, and of a largest leaf of zero and of 0xFFFFFFFF.  The
// signature words are the words that the kernel gives, written here in hex,
// so the test also checks the order of the bytes.  The live read: the facts
// of this core agree with its presence.

#include <foundation/os/Hypervisor.h>

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Text.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;

#if defined(__x86_64__)

// ECX of leaf 1 with the bit of a hypervisor, and with each other bit.
constexpr std::uint32_t kGuestEcx = 0xFEDA3203U;
constexpr std::uint32_t kHostEcx = 0x7EDA3203U;

// The signature words "KVMKVMKVM\0\0\0", "Microsoft Hv", "VMwareVMware" and
// "TCGTCGTCGTCG": EBX, ECX and EDX, the low byte first.
constexpr os::CpuidWords kKvmWords{.eax = 0, .ebx = 0x4B4D564BU, .ecx = 0x564B4D56U, .edx = 0x0000004DU};
constexpr os::CpuidWords kHypervWords{.eax = 0, .ebx = 0x7263694DU, .ecx = 0x666F736FU, .edx = 0x76482074U};
constexpr os::CpuidWords kVmwareWords{.eax = 0, .ebx = 0x61774D56U, .ecx = 0x4D566572U, .edx = 0x65726177U};
constexpr os::CpuidWords kTcgWords{.eax = 0, .ebx = 0x54474354U, .ecx = 0x43544743U, .edx = 0x47435447U};

// The features of KVM on the host of this project, 0x0100FEFB: each named
// bit of 0 to 15 other than 2 and 8, and bit 24.
constexpr std::uint32_t kHostFeatures = 0x0100FEFBU;

// One leaf of a crafted table and its words.
struct LeafRow {
    std::uint32_t leaf = 0;
    os::CpuidWords words{};
};
using LeafTable = core::FixedList<LeafRow, 8>;

// Puts the words of leaf in table.
void put_leaf(LeafTable& table, std::uint32_t leaf, os::CpuidWords words) noexcept {
    bool const is_put = table.append(LeafRow{.leaf = leaf, .words = words}).is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_put);
}

// The words of signature with eax as the largest leaf.
[[nodiscard]] constexpr os::CpuidWords with_largest(os::CpuidWords signature, std::uint32_t eax) noexcept {
    signature.eax = eax;
    return signature;
}

// A reader of the leaves of table that counts its reads.  A leaf that the
// table does not hold gives zeros, as a hypervisor gives.
[[nodiscard]] auto reader_of(LeafTable const& table CRUCIBLE_LIFETIMEBOUND, std::size_t& reads) noexcept {
    return [&table, &reads](std::uint32_t leaf) noexcept -> os::CpuidWords {
        ++reads;
        for (LeafRow const& row : table.view()) {
            if (row.leaf == leaf) return row.words;
        }
        return os::CpuidWords{};
    };
}
void reader_of(LeafTable const&& table, std::size_t& reads) = delete("the reader borrows the table, and a temporary "
                                                                     "ends with the full expression");

// A position of the bytes of a signature.
using SignaturePosition = core::Index<os::HypervisorSignature::capacity>;

// The byte of signature at position, or a zero past its end.
[[nodiscard]] char byte_of(os::HypervisorSignature const& signature, std::size_t position) noexcept {
    return SignaturePosition::check(position).match(
        [&signature](SignaturePosition checked) noexcept { return signature.byte_at(checked); },
        []() noexcept { return '\0'; });
}

// True when signature spells text, then holds zeros to its end.
[[nodiscard]] bool spells(os::HypervisorSignature const& signature, core::TextView text) noexcept {
    std::size_t position = 0;
    for (char const character : text) {
        if (byte_of(signature, position) != character) return false;
        ++position;
    }
    for (; position < os::HypervisorSignature::capacity; ++position) {
        if (byte_of(signature, position) != '\0') return false;
    }
    return true;
}

// A core with no hypervisor gives no facts, and the decode reads leaf 1 only.
void test_reads_no_hypervisor_leaf_without_the_bit() {
    LeafTable table{};
    put_leaf(table, os::kFeatureLeaf, os::CpuidWords{.ecx = kHostEcx});
    put_leaf(table, os::kHypervisorBaseLeaf, with_largest(kKvmWords, 0x40000010U));
    std::size_t reads = 0;
    bool const is_none = os::decode_hypervisor_facts(reader_of(table, reads)).is_none();
    CRUCIBLE_FATAL_INVARIANT(is_none && reads == 1);
    CRUCIBLE_FATAL_INVARIANT(os::presence_of_feature_leaf(os::CpuidWords{.ecx = kHostEcx})
                             == os::HypervisorPresence::absent);
}

// A KVM guest with the words of the host of this project: the kind, the
// signature, the largest leaf, the features, no hint, and the rates.
void test_decodes_a_kvm_guest() {
    LeafTable table{};
    put_leaf(table, os::kFeatureLeaf, os::CpuidWords{.ecx = kGuestEcx});
    put_leaf(table, 0x40000000U, with_largest(kKvmWords, 0x40000010U));
    put_leaf(table, 0x40000001U, os::CpuidWords{.eax = kHostFeatures});
    put_leaf(table, 0x40000010U, os::CpuidWords{.eax = 2246623U, .ebx = 1000000U});
    std::size_t reads = 0;
    os::HypervisorFacts const facts =
        os::decode_hypervisor_facts(reader_of(table, reads)).expect("the facts of a KVM guest");
    CRUCIBLE_FATAL_INVARIANT(reads == 4);
    CRUCIBLE_FATAL_INVARIANT(facts.kind == os::HypervisorKind::kvm
                             && spells(facts.signature, core::TextView{"KVMKVMKVM"}));
    CRUCIBLE_FATAL_INVARIANT(
        facts.largest_leaf.is_some_and([](os::CpuidLeaf leaf) { return leaf.raw() == 0x40000010U; }));
    CRUCIBLE_FATAL_INVARIANT(facts.kvm.is_some_and([](os::KvmFacts const& kvm) {
        return kvm.base.raw() == 0x40000000U && kvm.features.named.test(os::KvmFeature::steal_time)
            && kvm.features.named.test(os::KvmFeature::clocksource_stable)
            && kvm.features.named.test(os::KvmFeature::nop_io_delay) && !kvm.features.named.test(os::KvmFeature::mmu_op)
            && kvm.features.unnamed_count.raw() == 0 && !kvm.hints.named.test(os::KvmHint::realtime)
            && kvm.hints.unnamed_count.raw() == 0;
    }));
    CRUCIBLE_FATAL_INVARIANT(
        facts.kvm.is_some_and([](os::KvmFacts const& kvm) { return kvm.features.named.raw() == kHostFeatures; }));
    CRUCIBLE_FATAL_INVARIANT(facts.tsc_rate.is_some_and([](os::CycleRate rate) { return rate.raw() == 2246623U; }));
    CRUCIBLE_FATAL_INVARIANT(
        facts.apic_bus_rate.is_some_and([](os::CycleRate rate) { return rate.raw() == 1000000U; }));
}

// KVM under the leaves of Hyper-V: the kind of the first signature is
// hyperv, the KVM base is 0x40000100 with its hint of a dedicated CPU, and
// the largest leaf at that base gives no leaf of the rates.
void test_finds_kvm_after_the_leaves_of_hyperv() {
    LeafTable table{};
    put_leaf(table, os::kFeatureLeaf, os::CpuidWords{.ecx = kGuestEcx});
    put_leaf(table, 0x40000000U, with_largest(kHypervWords, 0x4000000BU));
    put_leaf(table, 0x40000100U, with_largest(kKvmWords, 0x40000101U));
    put_leaf(table, 0x40000101U, os::CpuidWords{.eax = kHostFeatures, .edx = 1U});
    put_leaf(table, 0x40000110U, os::CpuidWords{.eax = 2246623U});
    std::size_t reads = 0;
    os::HypervisorFacts const facts =
        os::decode_hypervisor_facts(reader_of(table, reads)).expect("the facts of KVM under Hyper-V");
    CRUCIBLE_FATAL_INVARIANT(facts.kind == os::HypervisorKind::hyperv
                             && spells(facts.signature, core::TextView{"Microsoft Hv"}));
    CRUCIBLE_FATAL_INVARIANT(facts.kvm.is_some_and([](os::KvmFacts const& kvm) {
        return kvm.base.raw() == 0x40000100U && kvm.hints.named.test(os::KvmHint::realtime);
    }));
    CRUCIBLE_FATAL_INVARIANT(facts.tsc_rate.is_none() && facts.apic_bus_rate.is_none());
    CRUCIBLE_FATAL_INVARIANT(reads == 4);
}

// VMware gives its rates at 0x40000010 with no KVM base.  The search reads
// each base, so the decode reads leaf 1, 256 bases and the leaf of the rates.
// A zero APIC rate gives none.
void test_decodes_the_rates_of_vmware() {
    LeafTable table{};
    put_leaf(table, os::kFeatureLeaf, os::CpuidWords{.ecx = kGuestEcx});
    put_leaf(table, 0x40000000U, with_largest(kVmwareWords, 0x40000010U));
    put_leaf(table, 0x40000010U, os::CpuidWords{.eax = 3000000U, .ebx = 0U});
    std::size_t reads = 0;
    os::HypervisorFacts const facts =
        os::decode_hypervisor_facts(reader_of(table, reads)).expect("the facts of VMware");
    CRUCIBLE_FATAL_INVARIANT(facts.kind == os::HypervisorKind::vmware && facts.kvm.is_none());
    CRUCIBLE_FATAL_INVARIANT(facts.tsc_rate.is_some_and([](os::CycleRate rate) { return rate.raw() == 3000000U; }));
    CRUCIBLE_FATAL_INVARIANT(facts.apic_bus_rate.is_none());
    CRUCIBLE_FATAL_INVARIANT(reads == 1 + 256 + 1);
}

// An unknown signature gives the kind other with its bytes, and no rate: only
// KVM and VMware give the leaf of the rates.
void test_keeps_an_unknown_signature() {
    LeafTable table{};
    put_leaf(table, os::kFeatureLeaf, os::CpuidWords{.ecx = kGuestEcx});
    put_leaf(table, 0x40000000U, with_largest(kTcgWords, 0x40000010U));
    put_leaf(table, 0x40000010U, os::CpuidWords{.eax = 3000000U});
    std::size_t reads = 0;
    os::HypervisorFacts const facts =
        os::decode_hypervisor_facts(reader_of(table, reads)).expect("the facts of an unknown hypervisor");
    CRUCIBLE_FATAL_INVARIANT(facts.kind == os::HypervisorKind::other
                             && spells(facts.signature, core::TextView{"TCGTCGTCGTCG"}));
    CRUCIBLE_FATAL_INVARIANT(facts.kvm.is_none() && facts.tsc_rate.is_none());
}

// The bits that no feature names are counted, not named: bits 8 and 30 of
// the features, and bit 3 of the hints.
void test_counts_the_unnamed_bits() {
    constexpr std::uint32_t kSteal = std::uint32_t{1} << 5U;
    constexpr std::uint32_t kUnnamed = (std::uint32_t{1} << 8U) | (std::uint32_t{1} << 30U);
    LeafTable table{};
    put_leaf(table, os::kFeatureLeaf, os::CpuidWords{.ecx = kGuestEcx});
    put_leaf(table, 0x40000000U, with_largest(kKvmWords, 0x40000001U));
    put_leaf(table, 0x40000001U, os::CpuidWords{.eax = kSteal | kUnnamed, .edx = std::uint32_t{1} << 3U});
    std::size_t reads = 0;
    os::HypervisorFacts const facts =
        os::decode_hypervisor_facts(reader_of(table, reads)).expect("the facts of a KVM guest");
    CRUCIBLE_FATAL_INVARIANT(facts.kvm.is_some_and([](os::KvmFacts const& kvm) {
        return kvm.features.named.raw() == kSteal && kvm.features.unnamed_count.raw() == 2 && kvm.hints.named.none()
            && kvm.hints.unnamed_count.raw() == 1;
    }));
    CRUCIBLE_FATAL_INVARIANT(facts.tsc_rate.is_none());
}

// A KVM guest whose base leaf gives largest, which names no leaf of a
// hypervisor: the largest leaf is none, the features of KVM still read, and
// no rate reads.
void check_largest_leaf_out_of_range(std::uint32_t largest) {
    LeafTable table{};
    put_leaf(table, os::kFeatureLeaf, os::CpuidWords{.ecx = kGuestEcx});
    put_leaf(table, 0x40000000U, with_largest(kKvmWords, largest));
    put_leaf(table, 0x40000001U, os::CpuidWords{.eax = kHostFeatures});
    put_leaf(table, 0x40000010U, os::CpuidWords{.eax = 2246623U});
    std::size_t reads = 0;
    os::HypervisorFacts const facts =
        os::decode_hypervisor_facts(reader_of(table, reads)).expect("the facts of a KVM guest");
    CRUCIBLE_FATAL_INVARIANT(facts.largest_leaf.is_none() && facts.kvm.is_some());
    CRUCIBLE_FATAL_INVARIANT(facts.tsc_rate.is_none() && facts.apic_bus_rate.is_none());
}

// A largest leaf of zero, as some versions of KVM give, and of 0xFFFFFFFF,
// which an Option of a CpuidLeaf could not hold, are each out of range.
void test_refuses_a_largest_leaf_out_of_range() {
    check_largest_leaf_out_of_range(0U);
    check_largest_leaf_out_of_range(0xFFFFFFFFU);
}

#endif

// The live read: the facts of this core agree with its presence, and an
// aarch64 core gives the presence unknown.
void test_reads_the_facts_of_this_core() {
    os::HypervisorPresence const presence = os::read_hypervisor_presence();
#if defined(__x86_64__)
    bool const has_facts = os::read_hypervisor_facts().is_some();
    CRUCIBLE_FATAL_INVARIANT(presence != os::HypervisorPresence::unknown);
    CRUCIBLE_FATAL_INVARIANT(has_facts == (presence == os::HypervisorPresence::present));
#else
    CRUCIBLE_FATAL_INVARIANT(presence == os::HypervisorPresence::unknown);
#endif
}

}  // namespace

int main() {
#if defined(__x86_64__)
    test_reads_no_hypervisor_leaf_without_the_bit();
    test_decodes_a_kvm_guest();
    test_finds_kvm_after_the_leaves_of_hyperv();
    test_decodes_the_rates_of_vmware();
    test_keeps_an_unknown_signature();
    test_counts_the_unnamed_bits();
    test_refuses_a_largest_leaf_out_of_range();
#endif
    test_reads_the_facts_of_this_core();
    return 0;
}
