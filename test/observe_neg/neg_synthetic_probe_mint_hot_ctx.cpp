// A probe runner is built at initialization.  The foreground context
// claims no effect, so the mint refuses it.

#include <crucible/observe/SyntheticProbe.h>
#include <fixy/Ctx.h>

namespace observe = crucible::observe;

int main() {
    const ::fixy::HotFgCtx hot = ::foundation::effects::testing::foreground();
    auto runner = observe::mint_synthetic_probes<1>(hot);
    return static_cast<int>(runner.max_peers);
}
