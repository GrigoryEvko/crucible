// Negative compile test.  This file must fail to compile.
//
// wait_for calls its condition many times with no consume, so a token that
// the condition holds by value would end with the condition after the wait,
// where no rule reads it.  The linear twin of wait_for refuses the condition
// with its reason at the call (LinearBody of foundation/core/DoorGates.h).

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Spent {
    using permission_row = ::foundation::effects::Row<>;
};
}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::concurrent::EventCount events{};
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    using ParkAtOnce = ::fixy::concurrent::SpinFor<::fixy::concurrent::SpinTime{}>;
    ::fixy::concurrent::wait_for<ParkAtOnce>(ctx, events, [held = std::move(spent)]() noexcept { return true; });
    return 0;
}
