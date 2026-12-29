// Negative-compile test.  This file must fail to compile.
//
// PreemptionCounter::open takes a ThreadFolder, which a product makes only for its own
// process.  A bare path says nothing of who writes the counts beneath it, so the call with
// a path finds no matching function.

#include <crucible/warden/PreemptionCounter.h>
#include <fixy/Ctx.h>

int main() {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(startup, ::fixy::fs::RootPlan{});
    auto const counter =
        ::crucible::warden::PreemptionCounter::open(startup, roots.ref(), ::fixy::absolute_path("/srv/threads"));
    static_cast<void>(counter);
    return 0;
}
