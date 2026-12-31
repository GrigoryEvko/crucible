// The door file of the claim registry (foundation/os/ClaimRegistry.h): the
// arm of the fork epoch and the mark of a claim, and the wait of a thread that
// meets a claim of its own process.  These parts do not depend on the count of
// a registry, so each library holds one copy, and the header holds only the
// scan, the claim and the stores.

#include <foundation/os/ClaimRegistry.h>

#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/SleeperWait.h>
#include <foundation/os/SleeperWord.h>
#include <foundation/os/WaitBudget.h>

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

void wait_for_claim_publish(SleeperWord<ClaimState>& state) noexcept {
    wait_until_ended(state, process_wait_facts.read_stated_budget(kShortSpin), []() noexcept {
        return KeepsOutbox{"the claim of a slot is three stores, and this door runs below the allocator"};
    });
}

}  // namespace foundation::os::detail
