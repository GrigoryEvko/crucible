// mint_park_seed refuses a context that may not use the futex.  The
// foreground hot path owns no Block.
//
// The context is taken by reference, so nothing here has to build one.

#include <fixy/concurrent/ParkWord.h>

namespace eff = foundation::effects;

namespace {

using ForegroundCtx = eff::Ctx<eff::ctx_cap::Fg, eff::Row<>>;

[[maybe_unused]] void attempt(ForegroundCtx const& ctx, fixy::concurrent::AsymmetricFence fence) {
    [[maybe_unused]] auto refused = fixy::concurrent::mint_park_seed(ctx, fence);
}

}  // namespace

int main() { return 0; }
