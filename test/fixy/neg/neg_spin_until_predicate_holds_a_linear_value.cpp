// Negative compile test.  This file must fail to compile.
//
// spin_until calls its predicate many times with no consume, so a token that
// the predicate holds by value would end with the predicate after the spin,
// where no rule reads it.  The linear twin of spin_until refuses the
// predicate with its reason at the call (LinearBody of
// foundation/core/DoorGates.h).

#include <fixy/os/SpinBudget.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
namespace eff = ::foundation::effects;

struct Spent {
    using permission_row = eff::Row<>;
};

using NondetCtx = eff::ExecCtx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Nondet>>;
}  // namespace

int main() {
    NondetCtx const ctx{eff::testing::test()};
    eff::cap::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(ctx);
    auto spent = ::foundation::permissions::mint_permission_root<Spent>();
    static_cast<void>(::fixy::time::spin_until(nondet, ::fixy::time::SpinDeadline::passed(),
                                               [held = std::move(spent)]() noexcept { return true; }));
    return 0;
}
