// The table of claimed CPUs of fixy/concurrent/StageCpus.h, and the claim of
// the candidates of one run.  No function of this file has a contract, so
// the object of libfixy does not call std::terminate.

#include <fixy/concurrent/StageCpus.h>

#include <foundation/Platform.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace detail {

// Table of the process of fixy/concurrent/StageCpus.h.
CRUCIBLE_PROCESS_WIDE inline constinit ProcessCpuClaims process_cpu_claims_{};

}  // namespace detail

namespace {

using ::foundation::algebra::lattices::AffinityMask;
using ::foundation::algebra::lattices::CpuIndex;
using ::foundation::core::Index;

// The bit of a CPU in its word.
[[nodiscard]] std::uint64_t bit_of(CpuIndex cpu) noexcept { return std::uint64_t{1} << (cpu.raw() % 64); }

// The position of the word of a CPU.
[[nodiscard]] Index<CpuClaims::word_count> word_position_of(CpuIndex cpu) noexcept {
    return Index<CpuClaims::word_count>::check(cpu.raw() / 64)
        .expect("a CPU id at most AffinityMask::kMaxCore has a word in the table of claimed CPUs");
}

}  // namespace

// The bound of a CPU id is a fatal invariant, not a contract precondition.  A
// precondition in a source file makes the object of libfixy call
// std::terminate, and the rule artifact-symbols refuses that symbol in libfixy.
// Each word of the table is an Atomic, so the runs of two threads claim and
// give back CPUs through the element door at the same time.
bool CpuClaims::try_claim_(CpuIndex cpu) noexcept {
    CRUCIBLE_FATAL_INVARIANT(cpu.raw() <= AffinityMask::kMaxCore);
    std::uint64_t const bit = bit_of(cpu);
    return words_.with_element(word_position_of(cpu), [bit](::foundation::core::Atomic<std::uint64_t>& word) noexcept {
        return (word.fetch_or_acq_rel(bit) & bit) == 0;
    });
}

// Only the end of a claim gives a CPU back, and a claim holds only the CPUs
// that try_claim_ gave it.  So the bit is set, and the test builds hold that as
// an oracle.
void CpuClaims::give_back_(CpuIndex cpu) noexcept {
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

bool CpuClaims::is_claimed(CpuIndex cpu) const noexcept {
    if (cpu.raw() > AffinityMask::kMaxCore) return false;
    return (words_.at(word_position_of(cpu)).load_acquire() & bit_of(cpu)) != 0;
}

// The mask with the CPU added.  A CPU past kMaxCore adds nothing.
[[nodiscard]] static AffinityMask with_cpu(AffinityMask const& mask, CpuIndex cpu) noexcept {
    return ::foundation::algebra::lattices::AffinityLattice::join(
        mask, ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{}));
}

// Complexity: one load of each word, and one join for each claimed CPU.
AffinityMask CpuClaims::claimed() const noexcept {
    AffinityMask mask{};
    for (std::size_t word = 0; word < word_count; ++word) {
        std::uint64_t bits =
            words_.at(Index<word_count>::check(word).expect("the walk stays in the table")).load_acquire();
        while (bits != 0) {
            std::uint32_t const low =
                ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(bits));
            mask = with_cpu(mask, CpuIndex{::foundation::core::wrapping_narrow<std::uint32_t>(word * 64) + low});
            bits &= bits - 1;
        }
    }
    return mask;
}

CpuSetClaim CpuClaims::claim_each(::foundation::core::View<CpuIndex const> candidates, std::size_t count) noexcept {
    AffinityMask taken{};
    std::size_t held = 0;
    for (CpuIndex const cpu : candidates) {
        if (held == count) break;
        if (cpu.raw() > AffinityMask::kMaxCore || !try_claim_(cpu)) continue;
        taken = with_cpu(taken, cpu);
        ++held;
    }
    return CpuSetClaim{*this, taken};
}

::foundation::core::Ref<ProcessCpuClaims, ProcessCpuClaims::brand_type> process_cpu_claims() noexcept {
    return ::foundation::core::to(detail::process_cpu_claims_);
}

namespace detail {

void StageCpuOrder::claim_into(CpuClaims& claims, ::foundation::core::View<StageCpu> cpus) const noexcept {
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

void StageCpuGiveBack::give_back_each(CpuClaims& claims, ::foundation::core::View<StageCpu const> cpus) noexcept {
    for (StageCpu const& cpu : cpus) {
        give_back_one(claims, cpu);
    }
}

void StageCpuGiveBack::give_back_one(CpuClaims& claims, StageCpu cpu) noexcept {
    for (CpuIndex const held : cpu) {
        claims.give_back_(held);
    }
}

}  // namespace detail

}  // namespace fixy::concurrent
