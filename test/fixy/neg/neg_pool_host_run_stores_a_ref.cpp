// Negative compile test.  This file must fail to compile.
//
// The body of a run of a PoolHost stores a Ref of its own local in a cell of its
// caller.  The calling thread runs the body, so no race rule asks the capture.  The
// frame of the body ends before the run returns, so rule 11 of
// foundation/Closure.h refuses it.  IndependentParts::run goes through this door.

#include <fixy/concurrent/PoolHost.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::PoolCtx const ctx{rig::eff::testing::bg()};
    auto const host = ::fixy::concurrent::mint_pool_host<2, 1>(ctx, ::fixy::thread::ThreadOptions{}, rig::plan_of_two())
                          .expect("each seat starts");
    rig::Cell cell{rig::Slot{rig::core::none}};
    static_cast<void>(host->run(ctx, [&cell](::fixy::concurrent::PoolWorker<2, 1>&) noexcept {
        rig::Number const local{};
        rig::Cell& target = cell;
        target.store_release(rig::core::some(rig::core::to(local)));
        return true;
    }));
    return rig::read_number(cell);
}
