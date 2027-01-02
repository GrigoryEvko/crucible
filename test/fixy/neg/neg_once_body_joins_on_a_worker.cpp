// Negative compile test.  This file must fail to compile.
//
// The body of a gate that runs one time joins two halves on a worker of a pool.  The joiner
// can help with a job of another caller that calls the same gate, and that call waits for
// its own thread.  A worker states parks_its_caller{}, and Once::call refuses the body.

#include <fixy/handle/Once.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;
using WaitCtx =
    rig::eff::Ctx<rig::eff::Bg, rig::eff::Row<rig::eff::Effect::Bg, rig::eff::Effect::Alloc, rig::eff::Effect::Div>>;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::handle::Once gate{};
        gate.call(WaitCtx{rig::eff::testing::bg()},
                  [&caller]() noexcept { caller.join([](rig::Worker&) noexcept {}, [](rig::Worker&) noexcept {}); });
    });
}
