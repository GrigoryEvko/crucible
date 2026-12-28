// Each affinity change outside fixy/os goes through the recording door.
//
// A pin proof of fixy/os/CpuPinned.h holds one pin event, and is_in_force()
// compares it with the event in force on the thread.  Only the door
// fixy::detail::sched_setaffinity_sys records an event.  A change of
// affinity that goes around the door leaves an older proof in force while
// the thread runs under another mask.
//
// The two changes below were raw calls of sched_setaffinity: the pin of
// warden::Hardening::apply and the restore of warden::AppliedPolicy::revert.
// Each case earns a proof, makes the change, and asks that the proof is no
// longer in force.
//
// Each proof pins the calling thread to CPU 0.  A cpuset without CPU 0
// refuses the pin, and the test then reports a skip.

#include <crucible/warden/Hardening.h>
#include <fixy/Ctx.h>
#include <fixy/os/CpuPinned.h>
#include <fixy/os/Sched.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <utility>

#include "door_keys.h"

namespace eff = foundation::effects;
namespace ml = foundation::algebra::lattices;

namespace {

inline constexpr ml::AffinityMask kCore0 = ml::AffinityMask::single(0);

// The policy pins the hot thread to CPU 0 and changes nothing else.
[[nodiscard]] constexpr crucible::warden::Policy pin_only_policy() noexcept {
    crucible::warden::Policy policy = crucible::warden::Policy::none();
    policy.hot_enabled = true;
    policy.hot_sched = crucible::warden::SchedClass::Other;
    policy.hot_core.explicit_cpu = fixy::some(fixy::CpuIndex{0});
    return policy;
}

int failures = 0;

void require(bool condition, char const* what) noexcept {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

// True when minted holds a pin proof that is in force on the calling
// thread.  The borrow match reads the proof in place.
template <class Pin>
[[nodiscard]] bool is_in_force(fixy::Result<Pin, foundation::os::Errno> const& minted) noexcept {
    return minted.match([](Pin const& pin) noexcept { return pin.is_in_force(); },
                        [](foundation::os::Errno const&) noexcept { return false; });
}

}  // namespace

int main() {
    const fixy::BgLoadCtx background{eff::testing::bg()};
    const fixy::InitLoadCtx startup{eff::testing::init()};

    auto first = fixy::sched::mint_affinity<kCore0>(
        background, crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>);
    if (first.is_err()) {
        std::fprintf(stderr, "[skipped] no pin to CPU 0 available in this cpuset (errno %d)\n",
                     foundation::os::error_number_of(first));
        return 0;
    }
    require(is_in_force(first), "an earned pin is in force on its thread");

    // The pin of the hardening policy.
    fixy::topology::Topology const host = fixy::topology::Topology::load(startup);
    auto applied = crucible::warden::mint_hardening(startup, fixy::erase_brand(fixy::to(host)), pin_only_policy());
    require(applied.affinity_applied()
                && applied.pinned_cpu().is_some_and([](fixy::CpuIndex cpu) noexcept { return cpu.raw() == 0; }),
            "the policy pins the thread to CPU 0");
    require(!is_in_force(first), "a pin proof stayed in force after Hardening::apply pinned the thread");

    // The restore of the hardening policy.
    auto second = fixy::sched::mint_affinity<kCore0>(
        background, crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>);
    require(is_in_force(second), "a second earned pin is in force");
    applied.revert();
    require(!applied.affinity_applied(), "revert gives the prior mask back");
    require(second.is_ok() && !is_in_force(second),
            "a pin proof stayed in force after AppliedPolicy::revert restored the mask");

    // A restore on another thread changes nothing and says so.
    fixy::Option<fixy::sched::PriorAffinity> prior =
        fixy::sched::apply_affinity_to_cpu(
            background, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
            crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>, fixy::CpuIndex{0})
            .ok();
    require(prior.is_some(), "the runtime pin to CPU 0 succeeds");
    if (prior.is_some()) {
        fixy::sched::PriorAffinity source = std::move(prior).expect("the test above found the pin");
        require(source.is_held(), "the runtime pin holds the prior mask");
        fixy::sched::PriorAffinity moved{std::move(source)};
        require(moved.is_held(), "a move gives the prior mask to its target");
        fixy::sched::HeldAffinity held = std::move(moved).hold();
        int restore_errno = 0;
        {
            std::jthread other{[&held, &restore_errno]() noexcept {
                restore_errno = foundation::os::error_number_of(held.restore());
            }};
        }
        require(restore_errno == EPERM, "a restore on another thread is refused with EPERM");
        require(held.restore().is_ok(), "the refused restore keeps the mask for the thread of the pin");
    }

    if (failures != 0) return EXIT_FAILURE;
    std::printf("test_pin_event_door: each affinity change ends the older pin proof\n");
    return EXIT_SUCCESS;
}
