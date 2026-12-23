#pragma once

// The processors that the test of the processor facts reads
// (test_os_processor_profiles.cpp): the leaves of CPUID and the word XCR0 of
// each one, and the facts that a correct reader finds in them.
//
// Two processors are the base of the others.  amd_guest holds the words of a
// host of this project, a Zen 4c core under KVM.  intel_server holds crafted
// words of an Intel server core with no hypervisor.  Each other profile
// changes the facts that its line names.  The expected facts come from the
// Intel SDM (volume 2A, CPUID), the AMD APM (volume 3, appendix E), the psABI
// of x86-64 and the rule of foundation/os/StreamStart.h, and not from a run of
// the readers.

#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/List.h>
#include <foundation/core/Text.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/Hypervisor.h>
#include <foundation/os/StreamStart.h>
#include <foundation/os/X86Level.h>

#include <cstddef>
#include <cstdint>

#if defined(__x86_64__)

namespace crucible::test::profiles {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
using os::CpuidWords;
using os::X86Feature;
using os::X86Level;

// The subleaf of a row that answers each subleaf of its leaf.
inline constexpr std::uint32_t kEachSubleaf = ~std::uint32_t{0};

// One leaf and one subleaf, and their words.
struct LeafRow {
    std::uint32_t leaf = 0;
    std::uint32_t subleaf = kEachSubleaf;
    CpuidWords words{};
};

// The answer of a core for a leaf past its largest leaf: Intel gives the
// words of the largest basic leaf, and AMD gives zeros.
enum class PastEnd : std::uint8_t {
    largest_basic_leaf,
    zeros,
};

// A word of a leaf.
enum class Register : std::uint8_t {
    ebx,
    ecx,
};

// The bit of one feature.
struct FeatureBit {
    std::uint32_t leaf = 0;
    Register word = Register::ecx;
    std::uint8_t position = 0;
};

// A crafted processor.  It is a source of leaves with XCR0
// (LeafAndStateSource of foundation/os/X86Level.h).  Each with_ function and
// each without_ function gives a changed copy.
class Processor final {
public:
    constexpr Processor() noexcept = default;
    constexpr Processor(PastEnd past_end, std::uint64_t states) noexcept : states_{states}, past_end_{past_end} {}

    // The words of leaf and subleaf, as the core gives them.  Complexity: two
    // passes of the rows.
    [[nodiscard]] constexpr CpuidWords words(std::uint32_t leaf, std::uint32_t subleaf) const noexcept {
        constexpr std::uint32_t kFirstHypervisorLeaf = 0x40000000U;
        constexpr std::uint32_t kFirstExtendedLeaf = 0x80000000U;
        std::uint32_t const largest_basic = row_words_(0, 0).eax;
        bool const is_basic = leaf < kFirstHypervisorLeaf;
        bool const is_extended = leaf >= kFirstExtendedLeaf;
        bool const is_past =
            (is_basic && leaf > largest_basic) || (is_extended && leaf > row_words_(kFirstExtendedLeaf, 0).eax);
        if (!is_past) return row_words_(leaf, subleaf);
        return past_end_ == PastEnd::zeros ? CpuidWords{} : row_words_(largest_basic, subleaf);
    }

    [[nodiscard]] constexpr std::uint64_t saved_states() const noexcept { return states_; }

    [[nodiscard]] constexpr Processor with_states(std::uint64_t states) const noexcept {
        Processor made = *this;
        made.states_ = states;
        return made;
    }

    // The row of the leaf and the subleaf of row is row.
    [[nodiscard]] constexpr Processor with_row(LeafRow const& row) const noexcept {
        Processor made{past_end_, states_};
        bool is_put = false;
        for (LeafRow const& held : rows_.view()) {
            bool const is_same = held.leaf == row.leaf && held.subleaf == row.subleaf;
            made.put_(is_same ? row : held);
            is_put = is_put || is_same;
        }
        if (!is_put) made.put_(row);
        return made;
    }

    // Each row of leaf goes, so the leaf gives zeros.
    [[nodiscard]] constexpr Processor without_leaf(std::uint32_t leaf) const noexcept {
        Processor made{past_end_, states_};
        for (LeafRow const& held : rows_.view()) {
            if (held.leaf != leaf) made.put_(held);
        }
        return made;
    }

    // The word EAX of each row of leaf is eax: the largest leaf in leaf 0 and
    // in leaf 0x80000000, and the signature of the core in leaf 1.
    [[nodiscard]] constexpr Processor with_eax(std::uint32_t leaf, std::uint32_t eax) const noexcept {
        Processor made{past_end_, states_};
        for (LeafRow held : rows_.view()) {
            if (held.leaf == leaf) held.words.eax = eax;
            made.put_(held);
        }
        return made;
    }

    [[nodiscard]] constexpr Processor with_feature(FeatureBit bit) const noexcept { return changed_(bit, true); }
    [[nodiscard]] constexpr Processor without_feature(FeatureBit bit) const noexcept { return changed_(bit, false); }

    // Leaf 0 spells the vendor text: EBX, then EDX, then ECX, the low byte
    // first.  A text of fewer than 12 characters ends with zeros.
    [[nodiscard]] constexpr Processor with_vendor(core::TextView text) const noexcept {
        CpuidWords spelled{.eax = row_words_(0, 0).eax};
        std::uint32_t position = 0;
        for (char const character : text) {
            std::uint32_t const byte = std::uint32_t{core::bit_cast<std::uint8_t>(character)} << (8 * (position % 4));
            if (position < 4) {
                spelled.ebx |= byte;
            } else if (position < 8) {
                spelled.edx |= byte;
            } else {
                spelled.ecx |= byte;
            }
            ++position;
        }
        return with_row(LeafRow{.leaf = 0, .words = spelled});
    }

private:
    [[nodiscard]] constexpr CpuidWords row_words_(std::uint32_t leaf, std::uint32_t subleaf) const noexcept {
        for (LeafRow const& row : rows_.view()) {
            if (row.leaf == leaf && (row.subleaf == kEachSubleaf || row.subleaf == subleaf)) return row.words;
        }
        return CpuidWords{};
    }

    constexpr void put_(LeafRow const& row) noexcept {
        bool const is_put = rows_.append(row).is_ok();
        CRUCIBLE_FATAL_INVARIANT(is_put);
    }

    [[nodiscard]] constexpr Processor changed_(FeatureBit bit, bool is_set) const noexcept {
        std::uint32_t const mask = std::uint32_t{1} << bit.position;
        Processor made{past_end_, states_};
        for (LeafRow held : rows_.view()) {
            if (held.leaf == bit.leaf && (held.subleaf == kEachSubleaf || held.subleaf == 0)) {
                std::uint32_t& word = bit.word == Register::ebx ? held.words.ebx : held.words.ecx;
                word = is_set ? word | mask : word & ~mask;
            }
            made.put_(held);
        }
        return made;
    }

    core::FixedList<LeafRow, 20> rows_{};
    std::uint64_t states_ = 0;
    PastEnd past_end_ = PastEnd::zeros;
};

// The facts of a hypervisor that a reader finds.  A base or a rate of zero is
// a fact that the leaves do not give.
struct ExpectedHypervisor {
    os::HypervisorKind kind = os::HypervisorKind::other;
    std::uint32_t kvm_base = 0;
    std::uint32_t counter_kilohertz = 0;
};

// The facts that a correct reader finds in a processor.
struct ExpectedFacts {
    X86Level level = X86Level::v4;
    // The first feature of v4 that the core does not run.
    X86Feature missing = X86Feature::none;
    os::CacheFacts level1{};
    os::CacheFacts level2{};
    os::CacheFacts level3{};
    std::size_t stream_start = os::kNoStreamStart;
    std::size_t clear_start = os::kNoStreamStart;
    // The ticks of one millisecond, or none when CPUID gives no rate.
    core::Option<std::uint64_t> counter_ticks{};
    core::Option<ExpectedHypervisor> hypervisor{};
};

// A processor, its name, and what it stands for.
struct Profile {
    core::TextView name{""};
    core::TextView stands_for{""};
    Processor processor{};
    ExpectedFacts facts{};
};

// The bits that the profiles change.
inline constexpr FeatureBit kSse42{.leaf = 1, .word = Register::ecx, .position = 20};
inline constexpr FeatureBit kPopcnt{.leaf = 1, .word = Register::ecx, .position = 23};
inline constexpr FeatureBit kCx16{.leaf = 1, .word = Register::ecx, .position = 13};
inline constexpr FeatureBit kMovbe{.leaf = 1, .word = Register::ecx, .position = 22};
inline constexpr FeatureBit kFma{.leaf = 1, .word = Register::ecx, .position = 12};
inline constexpr FeatureBit kF16c{.leaf = 1, .word = Register::ecx, .position = 29};
inline constexpr FeatureBit kOsxsave{.leaf = 1, .word = Register::ecx, .position = 27};
inline constexpr FeatureBit kGuest{.leaf = 1, .word = Register::ecx, .position = 31};
inline constexpr FeatureBit kBmi1{.leaf = 7, .word = Register::ebx, .position = 3};
inline constexpr FeatureBit kBmi2{.leaf = 7, .word = Register::ebx, .position = 8};
inline constexpr FeatureBit kAvx512dq{.leaf = 7, .word = Register::ebx, .position = 17};
inline constexpr FeatureBit kAvx512cd{.leaf = 7, .word = Register::ebx, .position = 28};
inline constexpr FeatureBit kAvx512bw{.leaf = 7, .word = Register::ebx, .position = 30};
inline constexpr FeatureBit kAvx512vl{.leaf = 7, .word = Register::ebx, .position = 31};
inline constexpr FeatureBit kLzcnt{.leaf = 0x80000001U, .word = Register::ecx, .position = 5};
inline constexpr FeatureBit kTopologyExtensions{.leaf = 0x80000001U, .word = Register::ecx, .position = 22};
inline constexpr FeatureBit kMonitorx{.leaf = 0x80000001U, .word = Register::ecx, .position = 29};

// The words XCR0 of an OS that saves the states of x87 and SSE, also those of
// AVX, also the opmask and the upper halves of ZMM0 to ZMM15, and each state of
// AVX-512.
inline constexpr std::uint64_t kSseStates = 0x03;
inline constexpr std::uint64_t kAvxStates = 0x07;
inline constexpr std::uint64_t kNoHighRegisterStates = 0x67;
inline constexpr std::uint64_t kAvx512States = 0xE7;

// The words of one cache of the leaf of the deterministic cache parameters.
// Each count is less one there.
struct CacheShape {
    std::uint32_t kind = 0;
    std::uint32_t level = 0;
    std::uint32_t threads = 1;
    std::uint32_t ways = 1;
    std::uint32_t partitions = 1;
    std::uint32_t line = 64;
    std::uint64_t sets = 1;
};

[[nodiscard]] constexpr LeafRow cache_row(std::uint32_t subleaf, CacheShape shape) noexcept {
    return LeafRow{.leaf = 4,
                   .subleaf = subleaf,
                   .words =
                       CpuidWords{.eax = shape.kind | (shape.level << 5) | ((shape.threads - 1) << 14),
                                  .ebx = ((shape.ways - 1) << 22) | ((shape.partitions - 1) << 12) | (shape.line - 1),
                                  .ecx = core::wrapping_narrow<std::uint32_t>(shape.sets - 1)}};
}

// The words of the leaf 0x40000000 of a hypervisor: its largest leaf, and its
// signature in EBX, ECX and EDX.
inline constexpr CpuidWords kKvmBase{.eax = 0x40000001U, .ebx = 0x4B4D564BU, .ecx = 0x564B4D56U, .edx = 0x4DU};
inline constexpr CpuidWords kHypervBase{.eax = 0x40000006U, .ebx = 0x7263694DU, .ecx = 0x666F736FU, .edx = 0x76482074U};
inline constexpr CpuidWords kVmwareBase{.eax = 0x40000010U, .ebx = 0x61774D56U, .ecx = 0x4D566572U, .edx = 0x65726177U};
inline constexpr CpuidWords kEachBit{.eax = ~0U, .ebx = ~0U, .ecx = ~0U, .edx = ~0U};

// The Zen 4c host of this project, a guest of KVM.
inline constexpr Processor kAmdGuest =
    Processor{PastEnd::zeros, kAvx512States | 0x200U}
        .with_row({.leaf = 0, .words = {.eax = 0x10}})
        .with_vendor("AuthenticAMD")
        .with_row({.leaf = 1, .words = {0x00AA0F02U, 0x8C800800U, 0xFFFA3203U, 0x178BFBFFU}})
        .with_row({.leaf = 7, .subleaf = 0, .words = {0x1U, 0xF1BF07ABU, 0x00415F5EU, 0xBC000010U}})
        .with_row({.leaf = 0x40000000U, .words = {0x40000010U, 0x4B4D564BU, 0x564B4D56U, 0x4DU}})
        .with_row({.leaf = 0x40000001U, .words = {.eax = 0x0100FEFBU}})
        .with_row({.leaf = 0x40000010U, .words = {.eax = 0x002247DFU, .ebx = 0x000F4240U}})
        .with_row({.leaf = 0x80000000U, .words = {0x80000022U, 0x68747541U, 0x444D4163U, 0x69746E65U}})
        .with_row({.leaf = 0x80000001U, .words = {0x00AA0F02U, 0U, 0x00C003F7U, 0x2FD3FBFFU}})
        .with_row({.leaf = 0x8000001DU, .subleaf = 0, .words = {0x00004121U, 0x01C0003FU, 0x3FU, 0U}})
        .with_row({.leaf = 0x8000001DU, .subleaf = 1, .words = {0x00004122U, 0x01C0003FU, 0x3FU, 0U}})
        .with_row({.leaf = 0x8000001DU, .subleaf = 2, .words = {0x00004143U, 0x01C0003FU, 0x7FFU, 2U}})
        .with_row({.leaf = 0x8000001DU, .subleaf = 3, .words = {0x0003C163U, 0x03C0003FU, 0x3FFFU, 1U}});

inline constexpr ExpectedFacts kAmdGuestFacts{
    .level1 = {.bytes = 32768, .threads = 2},
    .level2 = {.bytes = 1048576, .threads = 2},
    .level3 = {.bytes = 16777216, .threads = 16},
    .stream_start = 12582912,
    .clear_start = 33554432,
    .hypervisor = core::some(
        ExpectedHypervisor{.kind = os::HypervisorKind::kvm, .kvm_base = 0x40000000U, .counter_kilohertz = 2246623})};

// An Intel server core with AVX-512, a cache of level 3 of 105 MiB for 128
// thread numbers, and a counter of 188 / 2 times a crystal of 25 MHz.
inline constexpr Processor kIntelServer =
    Processor{PastEnd::largest_basic_leaf, kAvx512States}
        .with_row({.leaf = 0, .words = {.eax = 0x20}})
        .with_vendor("GenuineIntel")
        .with_row({.leaf = 1, .words = {0x000806F8U, 0x00400800U, 0x7FFA3203U, 0x178BFBFFU}})
        .with_row(cache_row(0, {.kind = 1, .level = 1, .threads = 2, .ways = 12, .sets = 64}))
        .with_row(cache_row(1, {.kind = 2, .level = 1, .threads = 2, .ways = 8, .sets = 64}))
        .with_row(cache_row(2, {.kind = 3, .level = 2, .threads = 2, .ways = 16, .sets = 2048}))
        .with_row(cache_row(3, {.kind = 3, .level = 3, .threads = 128, .ways = 15, .sets = 114688}))
        .with_row({.leaf = 7, .subleaf = 0, .words = {0x1U, 0xF1BF07ABU, 0x00415F7EU, 0xBC000010U}})
        .with_row({.leaf = 0x15, .words = {.eax = 2, .ebx = 188, .ecx = 25000000}})
        .with_row({.leaf = 0x80000000U, .words = {.eax = 0x80000008U}})
        .with_row({.leaf = 0x80000001U, .words = {.ecx = 0x121U, .edx = 0x2FD3FBFFU}});

inline constexpr ExpectedFacts kIntelServerFacts{.level1 = {.bytes = 49152, .threads = 2},
                                                 .level2 = {.bytes = 2097152, .threads = 2},
                                                 .level3 = {.bytes = 110100480, .threads = 128},
                                                 .stream_start = 55050240,
                                                 .clear_start = 220200960,
                                                 .counter_ticks = core::some(std::uint64_t{2350000})};

// The facts of a profile that changes one fact of its base.
[[nodiscard]] constexpr ExpectedFacts at_level(ExpectedFacts facts, X86Level level, X86Feature missing) noexcept {
    facts.level = level;
    facts.missing = missing;
    return facts;
}
[[nodiscard]] constexpr ExpectedFacts with_no_caches(ExpectedFacts facts) noexcept {
    facts.level1 = facts.level2 = facts.level3 = os::CacheFacts{};
    facts.stream_start = os::kNoStreamStart;
    facts.clear_start = os::kNoStreamStart;
    return facts;
}
// The facts with another cache of level 3, and with the starts of a copy and
// of a clear that it gives.
[[nodiscard]] constexpr ExpectedFacts with_level3(ExpectedFacts facts, os::CacheFacts level3,
                                                  os::StreamStarts starts) noexcept {
    facts.level3 = level3;
    facts.stream_start = starts.copy;
    facts.clear_start = starts.clear;
    return facts;
}
[[nodiscard]] constexpr ExpectedFacts with_counter(ExpectedFacts facts,
                                                   core::Option<std::uint64_t> const& ticks) noexcept {
    facts.counter_ticks = ticks;
    return facts;
}

// An Intel core with another vendor text: CPUID then gives no rate.
[[nodiscard]] constexpr ExpectedFacts of_vendor(std::size_t stream_start) noexcept {
    os::StreamStarts const starts{.copy = stream_start, .clear = kIntelServerFacts.clear_start};
    return with_counter(with_level3(kIntelServerFacts, kIntelServerFacts.level3, starts), core::none);
}

// An Intel core under a hypervisor: CPUID then gives no rate of the guest.
[[nodiscard]] constexpr ExpectedFacts under(ExpectedHypervisor hypervisor) noexcept {
    ExpectedFacts facts = with_counter(kIntelServerFacts, core::none);
    facts.hypervisor = core::some(hypervisor);
    return facts;
}

[[nodiscard]] constexpr Processor intel_with_level3(CacheShape shape) noexcept {
    shape.kind = 3;
    shape.level = 3;
    return kIntelServer.with_row(cache_row(3, shape));
}
[[nodiscard]] constexpr Processor intel_with_counter(CpuidWords words) noexcept {
    return kIntelServer.with_row({.leaf = 0x15, .words = words});
}
[[nodiscard]] constexpr Processor intel_guest(CpuidWords base) noexcept {
    return kIntelServer.with_feature(kGuest).with_row({.leaf = 0x40000000U, .words = base});
}

inline constexpr std::size_t kThreeQuarters = 82575360;
inline constexpr std::size_t kOneHalf = 55050240;

inline constexpr core::FixedArray<Profile, 61> kProfiles{
    // The two base processors, and a core with no hypervisor.
    Profile{"amd-guest", "the host of this project: Zen 4c under KVM", kAmdGuest, kAmdGuestFacts},
    Profile{"intel-server", "a server core with AVX-512 on bare metal", kIntelServer, kIntelServerFacts},
    Profile{
        "amd-bare", "the AMD core with no hypervisor and no leaf of one",
        kAmdGuest.without_feature(kGuest).without_leaf(0x40000000U).without_leaf(0x40000001U).without_leaf(0x40000010U),
        ExpectedFacts{.level1 = kAmdGuestFacts.level1,
                      .level2 = kAmdGuestFacts.level2,
                      .level3 = kAmdGuestFacts.level3,
                      .stream_start = kAmdGuestFacts.stream_start,
                      .clear_start = kAmdGuestFacts.clear_start}},
    Profile{"amd-monitorx", "an AMD core that offers MONITORX", kAmdGuest.with_feature(kMonitorx), kAmdGuestFacts},
    Profile{"level-1-core", "a core with no feature past x86-64 v1",
            kIntelServer.with_row({.leaf = 1, .words = {.eax = 0x000806F8U, .ebx = 0x00400800U}})
                .without_leaf(7)
                .with_row({.leaf = 0x80000001U, .words = {}}),
            at_level(kIntelServerFacts, X86Level::v1, X86Feature::cx16)},

    // The core has the registers, and the OS does not save each state.
    Profile{"amd-no-osxsave", "AVX in CPUID, and an OS that turned XSAVE off", kAmdGuest.without_feature(kOsxsave),
            at_level(kAmdGuestFacts, X86Level::v2, X86Feature::osxsave)},
    Profile{"amd-saves-sse", "AVX in CPUID, and an OS that saves only SSE", kAmdGuest.with_states(kSseStates),
            at_level(kAmdGuestFacts, X86Level::v2, X86Feature::ymm_state)},
    Profile{"amd-saves-avx", "AVX-512 in CPUID, and an OS that saves only AVX", kAmdGuest.with_states(kAvxStates),
            at_level(kAmdGuestFacts, X86Level::v3, X86Feature::opmask_state)},
    Profile{"amd-saves-no-high-registers", "an OS that does not save ZMM16 to ZMM31",
            kAmdGuest.with_states(kNoHighRegisterStates),
            at_level(kAmdGuestFacts, X86Level::v3, X86Feature::hi16_zmm_state)},
    Profile{"intel-no-osxsave", "AVX in CPUID, and an OS that turned XSAVE off", kIntelServer.without_feature(kOsxsave),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::osxsave)},
    Profile{"intel-saves-sse", "AVX in CPUID, and an OS that saves only SSE", kIntelServer.with_states(kSseStates),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::ymm_state)},
    Profile{"intel-saves-avx", "AVX-512 in CPUID, and an OS that saves only AVX", kIntelServer.with_states(kAvxStates),
            at_level(kIntelServerFacts, X86Level::v3, X86Feature::opmask_state)},
    Profile{"intel-saves-no-high-registers", "an OS that does not save ZMM16 to ZMM31",
            kIntelServer.with_states(kNoHighRegisterStates),
            at_level(kIntelServerFacts, X86Level::v3, X86Feature::hi16_zmm_state)},

    // AVX-512 with one part missing.
    Profile{"intel-no-avx512dq", "AVX-512 with no DQ", kIntelServer.without_feature(kAvx512dq),
            at_level(kIntelServerFacts, X86Level::v3, X86Feature::avx512dq)},
    Profile{"intel-no-avx512cd", "AVX-512 with no CD", kIntelServer.without_feature(kAvx512cd),
            at_level(kIntelServerFacts, X86Level::v3, X86Feature::avx512cd)},
    Profile{"intel-no-avx512bw", "AVX-512 with no BW, as a Xeon Phi", kIntelServer.without_feature(kAvx512bw),
            at_level(kIntelServerFacts, X86Level::v3, X86Feature::avx512bw)},
    Profile{"intel-no-avx512vl", "AVX-512 with no VL, as a Xeon Phi", kIntelServer.without_feature(kAvx512vl),
            at_level(kIntelServerFacts, X86Level::v3, X86Feature::avx512vl)},

    // One feature of a lower level missing, as a hypervisor that masks it.
    Profile{"intel-no-movbe", "a mask of MOVBE, a feature of v3", kIntelServer.without_feature(kMovbe),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::movbe)},
    Profile{"intel-no-fma", "a mask of FMA, a feature of v3", kIntelServer.without_feature(kFma),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::fma)},
    Profile{"intel-no-f16c", "a mask of F16C, a feature of v3", kIntelServer.without_feature(kF16c),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::f16c)},
    Profile{"intel-no-bmi1", "a mask of BMI1, a feature of v3", kIntelServer.without_feature(kBmi1),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::bmi1)},
    Profile{"intel-no-bmi2", "a mask of BMI2, a feature of v3", kIntelServer.without_feature(kBmi2),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::bmi2)},
    Profile{"intel-no-lzcnt", "a mask of LZCNT, a feature of v3", kIntelServer.without_feature(kLzcnt),
            at_level(kIntelServerFacts, X86Level::v2, X86Feature::lzcnt)},
    Profile{"intel-no-popcnt", "a mask of POPCNT, a feature of v2", kIntelServer.without_feature(kPopcnt),
            at_level(kIntelServerFacts, X86Level::v1, X86Feature::popcnt)},
    Profile{"intel-no-sse42", "a mask of SSE4.2, a feature of v2", kIntelServer.without_feature(kSse42),
            at_level(kIntelServerFacts, X86Level::v1, X86Feature::sse4_2)},
    Profile{"intel-no-cx16", "a mask of CMPXCHG16B, a feature of v2", kIntelServer.without_feature(kCx16),
            at_level(kIntelServerFacts, X86Level::v1, X86Feature::cx16)},

    // A missing leaf.  An Intel core answers a leaf past the end with the
    // words of another leaf, so a reader that checks no bound reads garbage.
    Profile{"intel-largest-leaf-2", "a BIOS that limits the leaves for an old OS",
            kIntelServer.with_eax(0, 2).with_row({.leaf = 2, .words = {.eax = 0x00FEFF01U, .ebx = 0xF0U}}),
            with_counter(with_no_caches(at_level(kIntelServerFacts, X86Level::v2, X86Feature::avx2)), core::none)},
    Profile{"intel-largest-leaf-1",
            "a core whose last basic leaf is 1, with a Xeon D signature whose bits read as a cache of level 3",
            kIntelServer.with_eax(0, 1).with_eax(1, 0x00050663U),
            with_counter(with_no_caches(at_level(kIntelServerFacts, X86Level::v2, X86Feature::avx2)), core::none)},
    Profile{"intel-largest-leaf-0", "a core with no basic leaf past the vendor", kIntelServer.with_eax(0, 0),
            with_counter(with_no_caches(at_level(kIntelServerFacts, X86Level::v1, X86Feature::cx16)), core::none)},
    Profile{"intel-no-extended-leaf", "a core with no extended leaf",
            kIntelServer.without_leaf(0x80000000U).without_leaf(0x80000001U),
            at_level(kIntelServerFacts, X86Level::v1, X86Feature::lahf_sahf)},
    Profile{"intel-one-extended-leaf",
            "a core whose last extended leaf is 0x80000000, and whose last basic leaf holds each bit",
            kIntelServer.with_eax(0x80000000U, 0x80000000U).with_row({.leaf = 0x20, .words = kEachBit}),
            at_level(kIntelServerFacts, X86Level::v1, X86Feature::lahf_sahf)},
    Profile{"amd-no-topology-extensions", "a hypervisor that masks the bit of the cache leaf of AMD",
            kAmdGuest.without_feature(kTopologyExtensions), with_no_caches(kAmdGuestFacts)},
    Profile{"amd-empty-cache-leaf", "a hypervisor that gives zeros in the cache leaf of AMD",
            kAmdGuest.without_leaf(0x8000001DU), with_no_caches(kAmdGuestFacts)},

    // The words of the Intel core under another vendor text.
    Profile{"vendor-hygon", "a Hygon core, which takes the start of AMD", kIntelServer.with_vendor("HygonGenuine"),
            of_vendor(kThreeQuarters)},
    Profile{"vendor-shanghai", "a Zhaoxin core, which takes the start of Intel",
            kIntelServer.with_vendor("  Shanghai  "), of_vendor(kOneHalf)},
    Profile{"vendor-centaur", "a Centaur core, which takes the start of Intel",
            kIntelServer.with_vendor("CentaurHauls"), of_vendor(kOneHalf)},
    Profile{"vendor-tcg", "the text of an emulator, a vendor that no rule names",
            kIntelServer.with_vendor("TCGTCGTCGTCG"), of_vendor(kThreeQuarters)},
    Profile{"vendor-empty", "a hypervisor that gives zeros for the vendor", kIntelServer.with_vendor(""),
            of_vendor(kThreeQuarters)},
    Profile{"vendor-cyrix", "an old vendor that no rule names", kIntelServer.with_vendor("CyrixInstead"),
            of_vendor(kThreeQuarters)},

    // The cache of level 3.
    Profile{"level3-of-one-thread", "a cache of level 3 that one thread has for itself",
            intel_with_level3({.threads = 1, .ways = 15, .sets = 114688}),
            with_level3(kIntelServerFacts, {.bytes = 110100480, .threads = 1},
                        {.copy = kThreeQuarters, .clear = kIntelServerFacts.clear_start})},
    Profile{"level3-of-64-bytes", "a hypervisor that gives one line for the cache", intel_with_level3({}),
            with_level3(kIntelServerFacts, {.bytes = 64, .threads = 1}, {})},
    Profile{"level3-of-one-byte", "a hypervisor that gives a cache with zero in each other field",
            intel_with_level3({.line = 1}), with_level3(kIntelServerFacts, {.bytes = 1, .threads = 1}, {})},
    Profile{"level3-of-4-kib", "a cache of level 3 that is less than each cache of level 1",
            intel_with_level3({.sets = 64}), with_level3(kIntelServerFacts, {.bytes = 4096, .threads = 1}, {})},
    Profile{"level3-of-2-to-64", "the largest count in each field, whose product does not fit 64 bits",
            intel_with_level3({.ways = 1024, .partitions = 1024, .line = 4096, .sets = std::uint64_t{1} << 32}),
            with_level3(kIntelServerFacts, {.bytes = 0, .threads = 1}, {})},
    Profile{"level3-of-2-to-63",
            "the largest product that fits 64 bits, a start that no copy gets to, and no start of a clear",
            intel_with_level3({.ways = 512, .partitions = 1024, .line = 4096, .sets = std::uint64_t{1} << 32}),
            with_level3(kIntelServerFacts, {.bytes = std::uint64_t{1} << 63, .threads = 1},
                        {.copy = 6917529027641081856U})},
    Profile{"no-level3", "a core whose list of caches ends after level 2",
            kIntelServer.with_row({.leaf = 4, .subleaf = 3, .words = {}}), with_level3(kIntelServerFacts, {}, {})},
    Profile{
        "caches-with-no-end", "a cache leaf that gives the same cache for each subleaf",
        kIntelServer.without_leaf(4).with_row(cache_row(kEachSubleaf, {.kind = 1, .level = 1, .ways = 8, .sets = 64})),
        ExpectedFacts{.level1 = {.bytes = 32768, .threads = 1}, .counter_ticks = kIntelServerFacts.counter_ticks}},
    Profile{"caches-of-each-bit", "a cache leaf that gives each bit set and no end",
            kIntelServer.without_leaf(4).with_row({.leaf = 4, .words = kEachBit}), with_no_caches(kIntelServerFacts)},

    // The rate of the counter.
    Profile{"counter-no-ratio", "a core whose leaf 0x15 gives no numerator",
            intel_with_counter({.eax = 2, .ecx = 25000000}), with_counter(kIntelServerFacts, core::none)},
    Profile{"counter-no-crystal", "a Skylake server, whose leaf 0x15 gives no crystal clock",
            intel_with_counter({.eax = 2, .ebx = 188}), with_counter(kIntelServerFacts, core::none)},
    Profile{"counter-no-denominator", "a leaf 0x15 that would divide by zero",
            intel_with_counter({.ebx = 188, .ecx = 25000000}), with_counter(kIntelServerFacts, core::none)},
    Profile{"counter-of-each-bit", "a leaf 0x15 with each bit set: 2^32 - 1 hertz", intel_with_counter(kEachBit),
            with_counter(kIntelServerFacts, core::some(std::uint64_t{4294967}))},
    Profile{"counter-too-fast", "a rate past 2^32 ticks in each nanosecond, which is refused",
            intel_with_counter({.eax = 1, .ebx = ~0U, .ecx = ~0U}), with_counter(kIntelServerFacts, core::none)},
    Profile{"counter-too-slow", "a rate of less than one tick in each second",
            intel_with_counter({.eax = ~0U, .ebx = 1, .ecx = 1}),
            with_counter(kIntelServerFacts, core::some(std::uint64_t{0}))},

    // Hypervisors.
    Profile{"guest-of-kvm", "KVM with no leaf of the rates", intel_guest(kKvmBase),
            under({.kind = os::HypervisorKind::kvm, .kvm_base = 0x40000000U})},
    Profile{"guest-of-hyperv", "Hyper-V", intel_guest(kHypervBase), under({.kind = os::HypervisorKind::hyperv})},
    Profile{"guest-of-vmware", "VMware, which gives the rates in leaf 0x40000010",
            intel_guest(kVmwareBase).with_row({.leaf = 0x40000010U, .words = {.eax = 2350000, .ebx = 66000}}),
            under({.kind = os::HypervisorKind::vmware, .counter_kilohertz = 2350000})},
    Profile{"guest-of-no-name", "a hypervisor bit with zeros in the leaf of the signature", intel_guest({}),
            under({.kind = os::HypervisorKind::other})},
    Profile{"guest-of-each-bit", "a hypervisor bit with each bit set in the leaves of the hypervisor",
            intel_guest(kEachBit)
                .with_row({.leaf = 0x40000001U, .words = kEachBit})
                .with_row({.leaf = 0x40000010U, .words = kEachBit}),
            under({.kind = os::HypervisorKind::other})},
    Profile{"guest-of-kvm-past-its-range", "KVM with a largest leaf that is no leaf of a hypervisor",
            intel_guest({.eax = ~0U, .ebx = kKvmBase.ebx, .ecx = kKvmBase.ecx, .edx = kKvmBase.edx}),
            under({.kind = os::HypervisorKind::kvm, .kvm_base = 0x40000000U})},
    Profile{"guest-of-kvm-after-hyperv", "KVM that gives the leaves of Hyper-V first",
            intel_guest(kHypervBase).with_row({.leaf = 0x40000100U, .words = kKvmBase}),
            under({.kind = os::HypervisorKind::hyperv, .kvm_base = 0x40000100U})},
};

}  // namespace crucible::test::profiles

#endif
