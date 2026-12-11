// mint_expedited_barrier refuses a context whose row does not admit the
// membarrier call.  The foreground hot path has the empty row.
//
// The context is taken by reference, so nothing here has to build one.

#include <fixy/os/Membarrier.h>

namespace eff = foundation::effects;

namespace {

using ForegroundCtx = eff::Ctx<eff::ctx_cap::Fg, eff::Row<>>;

[[maybe_unused]] void attempt(ForegroundCtx const& ctx) {
    [[maybe_unused]] auto refused = fixy::membarrier::mint_expedited_barrier(ctx);
}

}  // namespace

int main() { return 0; }
