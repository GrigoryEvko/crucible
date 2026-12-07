// The body of a frame of a priority holds a token by value.  The mint calls
// the body one time, and a call is no consume, so the token would end with
// the body where no rule reads it.  The linear twin of mint_priority refuses
// the body with its reason (LinearBody of foundation/core/DoorGates.h).

#include <fixy/Ctx.h>
#include <fixy/os/Sched.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};

[[maybe_unused]] void attempt(::fixy::BgDrainCtx const& ctx,
                              fixy::GrantKey<fixy::atom::syscall::SyscallId::setpriority> key) {
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    [[maybe_unused]] auto refused =
        fixy::sched::mint_priority<0>(ctx, key, [held = std::move(spent)](auto) noexcept {});
}

}  // namespace

int main() { return 0; }
