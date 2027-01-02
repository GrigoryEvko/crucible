// mint_late_asymmetric_fence refuses a context whose row does not admit the
// membarrier call, because it asks the kernel for the commands with that call.  The
// foreground hot path has the empty row.
//
// The context is taken by reference, so nothing here has to build one.

#include <fixy/concurrent/AsymmetricFence.h>

namespace eff = foundation::effects;

namespace {

using ForegroundCtx = eff::Ctx<eff::ctx_cap::Fg, eff::Row<>>;

[[maybe_unused]] void attempt(ForegroundCtx const& ctx) {
    [[maybe_unused]] auto refused = fixy::concurrent::mint_late_asymmetric_fence(ctx);
}

}  // namespace

int main() { return 0; }
