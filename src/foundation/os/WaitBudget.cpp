// The door file of foundation/os/WaitBudget.h: the reads of the facts of the
// process, and the writes that only WaitFactsDoor reaches (facts of the
// process of the header).  The file includes no system header.

#include <foundation/os/WaitBudget.h>

#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>

#include <cstdint>

namespace foundation::os {

namespace {

// The low 32 bits of a word of a fact.
constexpr std::uint64_t kLowWordMask = 0xFFFFFFFFU;

// The fact of a word of a fact: the word minus one, or none for zero.
template <class Fact>
[[nodiscard]] ::foundation::core::Option<Fact> fact_of_word(std::uint32_t word) noexcept {
    if (word == 0) return ::foundation::core::Option<Fact>{};
    return ::foundation::core::Option<Fact>::some(Fact{word - 1});
}

// Writes a fact into its word as the fact plus one, when the word holds no
// fact.  True when the write took.  A fact of 2^32 - 1 or more counts as
// 2^32 - 2.
[[nodiscard]] bool write_first_fact(::foundation::core::Atomic<std::uint32_t>& word, std::uint64_t fact) noexcept {
    std::uint64_t const kept = fact < kLowWordMask - 1 ? fact : kLowWordMask - 1;
    return word.cas_acq_rel(0, static_cast<std::uint32_t>((kept + 1) & kLowWordMask)).is_ok();
}

}  // namespace

WaitFacts ProcessWaitFacts::read_facts() const noexcept {
    std::uint64_t const wake = wake_.load_acquire();
    ::foundation::core::Option<WaitNanoseconds> wake_fact{};
    if ((wake >> 32) != 0) {
        wake_fact = ::foundation::core::Option<WaitNanoseconds>::some(WaitNanoseconds{wake & kLowWordMask});
    }
    return WaitFacts{wake_fact, fact_of_word<WaitNanoseconds>(pause_.load_acquire()),
                     fact_of_word<StealShare>(steal_.load_acquire())};
}

WaitBudget ProcessWaitFacts::read_budget() const noexcept { return wait_budget_of(read_facts(), read_rate()); }

WaitBudget ProcessWaitFacts::read_stated_budget(SpinTime time) const noexcept {
    return stated_budget_of(time, read_facts(), read_rate());
}

WaitBudget ProcessWaitFacts::read_budget_or_(SpinTime preset) const noexcept {
    std::uint32_t const word = default_spin_.load_acquire();
    std::uint32_t const nanoseconds = word == 0 ? preset.nanoseconds : word - 1;
    return detail::budget_of_nanoseconds(WaitNanoseconds{std::uint64_t{nanoseconds}}, read_facts(), read_rate());
}

WaitBudget ProcessWaitFacts::read_default_budget() const noexcept { return read_budget_or_(kDefaultSpin); }

WaitBudget ProcessWaitFacts::read_doze_budget() const noexcept {
    return read_budget_or_(doze_spin_of(read_allowance().value_or(CpuAllowance::each_cpu)));
}

::foundation::core::Option<CpuAllowance> ProcessWaitFacts::read_allowance() const noexcept {
    using Allowance = ::foundation::core::Option<CpuAllowance>;
    std::uint32_t const word = allowance_.load_acquire();
    if (word == 0) return Allowance{};
    return Allowance::some(word - 1 == static_cast<std::uint32_t>(CpuAllowance::limited) ? CpuAllowance::limited
                                                                                         : CpuAllowance::each_cpu);
}

bool ProcessWaitFacts::fix_allowance_(CpuAllowance allowance) noexcept {
    return write_first_fact(allowance_, static_cast<std::uint64_t>(allowance));
}

bool ProcessWaitFacts::fix_default_spin_(SpinTime time) noexcept {
    return write_first_fact(default_spin_, time.nanoseconds);
}

bool ProcessWaitFacts::fix_pause_(WaitNanoseconds pause) noexcept { return write_first_fact(pause_, pause.raw()); }

bool ProcessWaitFacts::fix_steal_(StealShare steal) noexcept { return write_first_fact(steal_, steal.raw()); }

bool ProcessWaitFacts::fix_wake_(WakeSource source, WaitNanoseconds wake) noexcept {
    std::uint64_t const rank = static_cast<std::uint64_t>(source);
    std::uint64_t const nanoseconds = wake.raw() < kLowWordMask ? wake.raw() : kLowWordMask;
    std::uint64_t const desired = (rank << 32) | nanoseconds;
    std::uint64_t seen = wake_.load_acquire();
    for (;;) {
        if ((seen >> 32) >= rank) return false;
        bool const is_written = wake_.cas_acq_rel(seen, desired)
                                    .match([](::foundation::core::Unit) noexcept { return true; },
                                           [&seen](::foundation::core::CasRefusal<std::uint64_t> refusal) noexcept {
                                               seen = refusal.observed;
                                               return false;
                                           });
        if (is_written) return true;
    }
}

bool ProcessWaitFacts::claim_wake_probe_() noexcept {
    if ((wake_.load_acquire() >> 32) != 0) return false;
    return !is_wake_probe_claimed_.exchange_acq_rel(true);
}

}  // namespace foundation::os
