// Negative compile test.  This file must fail to compile.
//
// The body of a run of a PoolHost is a CallRef of a lambda that could store a Ref of its
// own local in a cell of the caller.  The type of the CallRef hides that capture,
// so rule 12 of foundation/Closure.h refuses the CallRef itself.  The rule reads only
// the types, so this lambda stores nothing.

#include <fixy/concurrent/PoolHost.h>
#include <foundation/core/CallRef.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    using HostWorker = ::fixy::concurrent::PoolWorker<2, 1>;
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    auto const host = ::fixy::concurrent::mint_pool_host<2, 1>(ctx, ::fixy::thread::ThreadOptions{}, rig::plan_of_two())
                          .expect("each seat starts");
    rig::Cell cell{rig::Slot{rig::core::none}};
    auto stores = [&cell](HostWorker&) noexcept {
        static_cast<void>(cell);
        return true;
    };
    rig::core::CallRef<bool(HostWorker&) noexcept> const erased{stores};
    static_cast<void>(host->run(ctx, erased));
    return rig::read_number(cell);
}
