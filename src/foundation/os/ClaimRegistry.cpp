// The door file of the claim registry (foundation/os/ClaimRegistry.h): the
// arm of the fork epoch and the mark of a claim, the wait of a thread that
// meets a claim of its own process, and the wake of its waiters.  These parts
// do not depend on the count of a registry, so each library holds one copy,
// and the header holds only the scan, the claim and the stores.

#include <foundation/os/ClaimRegistry.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>
#include <foundation/os/WakeWord.h>

#include <cstdint>

namespace foundation::os::detail {

std::uint32_t claim_mark_after_arm() noexcept {
    arm_fork_epoch().match([](::foundation::core::Unit) noexcept {},
                           [](Errno error) noexcept {
                               ::foundation::core::fatal(
                                   "foundation: the C library refused the fork handlers of a claim registry, with {}, "
                                   "so a fork in the middle of a claim could leave a child that waits for the claim "
                                   "for ever",
                                   ::foundation::core::enum_name_text(error));
                           });
    constexpr std::uint64_t kMarkBits = (std::uint64_t{1} << 30U) - 1U;
    return ::foundation::core::wrapping_narrow<std::uint32_t>(current_fork_epoch().raw() & kMarkBits) + 1U;
}

void wait_for_claim_publish(::foundation::core::Atomic<std::uint32_t>& state, std::uint32_t mark) noexcept {
    auto has_left_claim = [&state, mark]() noexcept { return !is_claim_of(state.load_acquire(), mark); };
    SpinArm const arm = spin_choice_of_process().plain;
    BackOffTurns backoff = BackOffTurns::first();
    for (std::uint32_t read = 0; read < kClaimSpinReads; ++read) {
        for (std::int64_t turn = 0; turn < backoff.count().raw(); ++turn) {
            spin_turn(arm);
        }
        if (has_left_claim()) return;
        backoff = backoff.doubled();
    }
    auto park_on_word = [&state, mark]() noexcept {
        static_cast<void>(state.cas_acq_rel(claiming_word(mark), claiming_waited_word(mark)));
        wait_word_while(state, claiming_waited_word(mark));
        return ParkOutcome::woke;
    };
    WaitOutcome const outcome = WaitEngine::spin_then_park(WaitBudget::zero(), has_left_claim, park_on_word);
    CRUCIBLE_FATAL_INVARIANT(outcome == WaitOutcome::held);
}

void wake_claim_waiters(::foundation::core::Atomic<std::uint32_t> const& state) noexcept { wake_word_waiters(state); }

}  // namespace foundation::os::detail
