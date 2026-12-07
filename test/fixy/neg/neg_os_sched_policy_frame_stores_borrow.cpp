// The body of a frame of a scheduling policy keeps the borrow of the proof
// in a variable that it captures by reference.  The proof ends with the
// frame, so the kept borrow would name an object that no longer exists.  The
// store twin of mint_scheduler_policy refuses the body with its reason
// (StoringBody of foundation/core/DoorGates.h).

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Sched.h>

namespace {

using OtherProof = fixy::sched::PolicyProof<fixy::SchedulerPolicy_v::Other, 0, 0, 0>;

[[maybe_unused]] void attempt(::fixy::BgDrainCtx const& ctx,
                              fixy::GrantKey<fixy::atom::syscall::SyscallId::sched_setscheduler> key) {
    ::fixy::Option<::fixy::Ref<OtherProof const>> kept{::fixy::none};
    [[maybe_unused]] auto refused = fixy::sched::mint_scheduler_policy<fixy::SchedulerPolicy_v::Other>(
        ctx, key, [&kept](auto proof) noexcept { kept = ::fixy::some(::fixy::erase_brand(::fixy::to(*proof))); });
}

}  // namespace

int main() { return 0; }
