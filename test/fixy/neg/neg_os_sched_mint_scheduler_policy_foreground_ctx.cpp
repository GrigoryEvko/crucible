// The scheduling gate refuses a context that owns neither Bg nor Init.
// The foreground hot path owns neither Bg nor Init.  The mint's requires-clause is the whole gate, and the
// failure is that clause, at the call.
//
// The context is taken by reference, so nothing here has to build one.

#include <fixy/os/Sched.h>

namespace eff = foundation::effects;

namespace {

using ForegroundCtx = eff::ExecCtx<eff::ctx_cap::Fg, eff::Row<>>;

[[maybe_unused]] void attempt(ForegroundCtx const& ctx,
                              fixy::GrantKey<fixy::atom::syscall::SyscallId::sched_setscheduler> key) {
    [[maybe_unused]] auto refused =
        fixy::sched::mint_scheduler_policy<fixy::SchedulerPolicy_v::Other>(ctx, key, [](auto) noexcept {});
}

}  // namespace

int main() { return 0; }
