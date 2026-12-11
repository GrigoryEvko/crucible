// mint_park_seed refuses a context that may not use the futex.  A test
// context has a wide row, and it still owns no Block.
//
// The context is taken by reference, so nothing here has to build one.

#include <fixy/concurrent/ParkWord.h>

namespace eff = foundation::effects;

namespace {

using TestCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>>;

[[maybe_unused]] void attempt(TestCtx const& ctx, fixy::concurrent::AsymmetricFence fence) {
    [[maybe_unused]] auto refused = fixy::concurrent::mint_park_seed(ctx, fence);
}

}  // namespace

int main() { return 0; }
