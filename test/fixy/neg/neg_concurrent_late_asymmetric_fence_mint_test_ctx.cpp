// mint_late_asymmetric_fence refuses a context whose row does not admit the
// membarrier call, because it asks the kernel for the commands with that call.  A
// test context has a wide row, and it still owns no Block, which the family
// ThreadSync of the call lifts.
//
// The context is taken by reference, so nothing here has to build one.

#include <fixy/concurrent/AsymmetricFence.h>

namespace eff = foundation::effects;

namespace {

using TestCtx = eff::Ctx<eff::Test, eff::Row<eff::Effect::Test>>;

[[maybe_unused]] void attempt(TestCtx const& ctx) {
    [[maybe_unused]] auto refused = fixy::concurrent::mint_late_asymmetric_fence(ctx);
}

}  // namespace

int main() { return 0; }
