// A probe runner is built at initialization.  A background context owns no
// Init, so it cannot mint one, even a context that may block.

#include <crucible/observe/SyntheticProbe.h>
#include <fixy/Ctx.h>

namespace observe = crucible::observe;

int main() {
    ::fixy::BgLoadCtx load{::foundation::effects::testing::bg()};
    auto runner = observe::mint_synthetic_probes<1>(load);
    return static_cast<int>(runner.max_peers);
}
