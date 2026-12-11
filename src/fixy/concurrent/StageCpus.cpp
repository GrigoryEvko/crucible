// The table of claimed CPUs of fixy/concurrent/StageCpus.h, and the claim of
// the candidates of one run.  No function of this file has a contract, so
// the object of libfixy does not call std::terminate.

#include <fixy/concurrent/StageCpus.h>

#include <foundation/Platform.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace detail {

// Table of the process of fixy/concurrent/StageCpus.h.
CRUCIBLE_PROCESS_WIDE inline constinit ProcessStageCpuClaims process_stage_cpu_claims_{};

}  // namespace detail

namespace {

using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using ::foundation::core::Index;

// The bit of a CPU in its word.
[[nodiscard]] std::uint64_t bit_of(CpuIndex cpu) noexcept { return std::uint64_t{1} << (cpu.raw() % 64); }

// The position of the word of a CPU.
[[nodiscard]] Index<StageCpuClaims::word_count> word_position_of(CpuIndex cpu) noexcept {
    return Index<StageCpuClaims::word_count>::check(cpu.raw() / 64)
        .expect("a CPU id at most AffinityMask::kMaxCore has a word in the table of claimed CPUs");
}

}  // namespace

// The bound of a CPU id is a fatal invariant, not a contract precondition.  A
// precondition in a source file makes the object of libfixy call
// std::terminate, and the rule artifact-symbols refuses that symbol in libfixy.
// Each word of the table is an Atomic, so the runs of two threads claim and
// give back CPUs through the element door at the same time.
bool StageCpuClaims::try_claim_(CpuIndex cpu) noexcept {
    CRUCIBLE_FATAL_INVARIANT(cpu.raw() <= AffinityMask::kMaxCore);
    std::uint64_t const bit = bit_of(cpu);
    return words_.with_element(word_position_of(cpu), [bit](::foundation::core::Atomic<std::uint64_t>& word) noexcept {
        return (word.fetch_or_acq_rel(bit) & bit) == 0;
    });
}

// Only the end of a claim gives a CPU back, and a claim holds only the CPUs
// that try_claim_ gave it.  So the bit is set, and the test builds hold that as
// an oracle.
void StageCpuClaims::give_back_(CpuIndex cpu) noexcept {
    CRUCIBLE_FATAL_INVARIANT(cpu.raw() <= AffinityMask::kMaxCore);
    std::uint64_t const bit = bit_of(cpu);
    std::uint64_t const before =
        words_.with_element(word_position_of(cpu), [bit](::foundation::core::Atomic<std::uint64_t>& word) noexcept {
            return word.fetch_and_acq_rel(~bit);
        });
    if constexpr (::foundation::has_test_oracles) {
        CRUCIBLE_FATAL_INVARIANT((before & bit) != 0);
    } else {
        static_cast<void>(before);
    }
}

bool StageCpuClaims::is_claimed(CpuIndex cpu) const noexcept {
    if (cpu.raw() > AffinityMask::kMaxCore) return false;
    return (words_.at(word_position_of(cpu)).load_acquire() & bit_of(cpu)) != 0;
}

::foundation::core::Ref<ProcessStageCpuClaims, ProcessStageCpuClaims::brand_type> process_stage_cpu_claims() noexcept {
    return ::foundation::core::to(detail::process_stage_cpu_claims_);
}

namespace detail {

void StageCpuOrder::claim_into(StageCpuClaims& claims, ::foundation::core::View<StageCpu> cpus) const noexcept {
    for (StageCpu& cpu : cpus) {
        cpu = StageCpu{};
    }
    std::size_t filled = 0;
    for (Position const position : order_) {
        if (filled == cpus.size()) break;
        // A position of the mask is at most kMaxCore, so its CPU id fits.
        CpuIndex const cpu{::foundation::core::wrapping_narrow<std::uint32_t>(position.raw())};
        if (!claims.try_claim_(cpu)) continue;
        for (auto const& slot : cpus.get(filled)) {
            *slot = StageCpu::some(cpu);
        }
        ++filled;
    }
}

void StageCpuGiveBack::give_back_each(StageCpuClaims& claims, ::foundation::core::View<StageCpu const> cpus) noexcept {
    for (StageCpu const& cpu : cpus) {
        give_back_one(claims, cpu);
    }
}

void StageCpuGiveBack::give_back_one(StageCpuClaims& claims, StageCpu cpu) noexcept {
    for (CpuIndex const held : cpu) {
        claims.give_back_(held);
    }
}

}  // namespace detail

}  // namespace fixy::concurrent
