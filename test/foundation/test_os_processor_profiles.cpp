// The readers of the processor facts on processors that this host is not
// (processor_profiles.h): the x86-64 level and its first missing feature, the
// caches of level 1, 2 and 3 with their threads, the start of the stores past
// the caches, the rate of the counter, and the facts of the hypervisor.
//
// Each decode reads the leaves of a profile through the same code that reads
// the leaves of the core.  A missing leaf, a list with no end, a rate that
// divides by zero and a vendor that no rule names must each give the facts of
// the table.  A profile that gives another fact ends the test with its name.
//
// The last case is the calling core: each reader gives the facts that its
// decode finds in the leaves of the core.

#include "processor_profiles.h"

#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/os/CounterRate.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/Hypervisor.h>
#include <foundation/os/StreamStart.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/X86Level.h>

#include <cstdint>

#if defined(__x86_64__)

namespace {

namespace core = ::foundation::core;
namespace os = ::foundation::os;
namespace profiles = ::crucible::test::profiles;

// Ends the test when a number of a profile is not the expected one.
void check_number(core::TextView profile, core::TextView fact, std::uint64_t found, std::uint64_t expected) noexcept {
    if (found != expected) {
        core::fatal("the profile {} gives {} for {}, and the table holds {}", profile, found, fact, expected);
    }
}

void check_cache(core::TextView profile, profiles::Processor const& processor, os::CoreCache cache,
                 os::CacheFacts expected) noexcept {
    os::CacheFacts const found = os::decode_cache_facts(processor, cache);
    check_number(profile, core::enum_name_text(cache), found.bytes, expected.bytes);
    check_number(profile, "the threads of a cache", found.threads, expected.threads);
}

// The ticks of one millisecond at the rate of the leaves, or none at the rate
// of zero.
[[nodiscard]] core::Option<std::uint64_t> counter_ticks_of(profiles::Processor const& processor) noexcept {
    constexpr os::WaitNanoseconds kOneMillisecond{std::uint64_t{1000000}};
    os::TickRate const rate = os::decode_counter_rate(processor);
    if (rate == os::TickRate{}) return core::none;
    return core::some(os::ticks_of(rate, kOneMillisecond).raw());
}

// The multiplier of a rate is rounded, so the ticks can be one less than the
// exact count.
void check_counter(core::TextView profile, profiles::Processor const& processor,
                   core::Option<std::uint64_t> const& expected) noexcept {
    core::Option<std::uint64_t> const found = counter_ticks_of(processor);
    check_number(profile, "the presence of a rate", found.is_some() ? 1 : 0, expected.is_some() ? 1 : 0);
    for (std::uint64_t const ticks : expected) {
        std::uint64_t const read = core::Option<std::uint64_t>{found}.value_or(0);
        if (read != ticks && read + 1 != ticks) check_number(profile, "the ticks of a millisecond", read, ticks);
    }
}

void check_hypervisor(core::TextView profile, profiles::Processor const& processor,
                      core::Option<profiles::ExpectedHypervisor> const& expected) noexcept {
    core::Option<os::HypervisorFacts> const found =
        os::decode_hypervisor_facts([&processor](std::uint32_t leaf) noexcept { return processor.words(leaf, 0); });
    check_number(profile, "the presence of a hypervisor", found.is_some() ? 1 : 0, expected.is_some() ? 1 : 0);
    for (os::HypervisorFacts const& facts : found) {
        profiles::ExpectedHypervisor const wanted =
            core::Option<profiles::ExpectedHypervisor>{expected}.value_or(profiles::ExpectedHypervisor{});
        check_number(profile, "the kind of the hypervisor", static_cast<std::uint8_t>(facts.kind),
                     static_cast<std::uint8_t>(wanted.kind));
        std::uint32_t base = 0;
        for (os::KvmFacts const& kvm : facts.kvm) {
            base = kvm.base.raw();
        }
        check_number(profile, "the base of KVM", base, wanted.kvm_base);
        std::uint32_t rate = 0;
        for (os::CycleRate const kilohertz : facts.tsc_rate) {
            rate = kilohertz.raw();
        }
        check_number(profile, "the rate of the hypervisor", rate, wanted.counter_kilohertz);
    }
}

void check_profile(profiles::Profile const& profile) noexcept {
    core::TextView const name = profile.name;
    profiles::ExpectedFacts const& facts = profile.facts;
    CRUCIBLE_FATAL_INVARIANT(name.size() != 0 && profile.stands_for.size() != 0);
    os::X86FeatureWords const words = os::decode_x86_feature_words(profile.processor);
    check_number(name, "the x86-64 level", static_cast<std::uint8_t>(os::x86_level_of(words)),
                 static_cast<std::uint8_t>(facts.level));
    os::X86Feature const missing = os::first_missing_feature(words, os::X86Level::v4);
    if (missing != facts.missing) {
        core::fatal("the profile {} misses {} first, and the table holds {}", name, core::enum_name_text(missing),
                    core::enum_name_text(facts.missing));
    }
    check_cache(name, profile.processor, os::CoreCache::Level1Data, facts.level1);
    check_cache(name, profile.processor, os::CoreCache::Level2, facts.level2);
    check_cache(name, profile.processor, os::CoreCache::Level3, facts.level3);
    os::StreamStarts const starts = os::decode_stream_starts(profile.processor);
    check_number(name, "the start of a copy past the caches", starts.copy, facts.stream_start);
    check_number(name, "the start of a clear past the caches", starts.clear, facts.clear_start);
    check_counter(name, profile.processor, facts.counter_ticks);
    check_hypervisor(name, profile.processor, facts.hypervisor);
}

// A core with no OSXSAVE faults at XGETBV, so the decode must not read the
// states of a core without that bit.
struct CoreWithNoStates {
    [[nodiscard]] os::CpuidWords words(std::uint32_t leaf, std::uint32_t subleaf) const noexcept {
        return profiles::kIntelServer.without_feature(profiles::kOsxsave).words(leaf, subleaf);
    }
    [[nodiscard]] std::uint64_t saved_states() const noexcept {
        core::fatal("the decode reads XCR0 of a core with no OSXSAVE");
    }
};

void check_the_states_wait_for_osxsave() noexcept {
    CRUCIBLE_FATAL_INVARIANT(os::decode_x86_feature_words(CoreWithNoStates{}).xcr0 == 0);
}

void check_the_calling_core() noexcept {
    os::CoreLeaves const core_leaves{};
    CRUCIBLE_FATAL_INVARIANT(os::x86_level_of(os::read_x86_feature_words())
                             == os::x86_level_of(os::decode_x86_feature_words(core_leaves)));
    os::CacheFacts const level3 = os::read_cache_facts(os::CoreCache::Level3);
    CRUCIBLE_FATAL_INVARIANT(level3 == os::decode_cache_facts(core_leaves, os::CoreCache::Level3));
    CRUCIBLE_FATAL_INVARIANT(level3.bytes == os::read_cache_bytes(os::CoreCache::Level3));
    os::CpuVendor const vendor = os::vendor_of(os::read_cpuid(0, 0));
    os::StreamStarts const starts = os::read_stream_starts();
    CRUCIBLE_FATAL_INVARIANT(starts.copy == os::stream_start_of(vendor, level3));
    CRUCIBLE_FATAL_INVARIANT(starts.clear == os::clear_start_of(level3));
}

}  // namespace

#endif

int main() {
#if defined(__x86_64__)
    for (profiles::Profile const& profile : profiles::kProfiles) {
        check_profile(profile);
    }
    check_the_states_wait_for_osxsave();
    check_the_calling_core();
#endif
    return 0;
}
