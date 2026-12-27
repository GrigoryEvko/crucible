// Negative compile test.  This file must fail to compile.
//
// The body of run_worker_pool captures a CallRef of a lambda that stores a Ref of
// its own local in a cell of the caller.  The type of the CallRef hides the capture
// of that lambda, so the door refuses a body that holds a CallRef (rule 12 of
// foundation/Closure.h).

#include <foundation/core/CallRef.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::Cell cell{rig::Slot{rig::core::none}};
    auto stores = [&cell](rig::Worker&) noexcept {
        rig::Number const local{};
        rig::Cell& target = cell;
        target.store_release(rig::core::some(rig::core::to(local)));
        return true;
    };
    rig::core::CallRef<bool(rig::Worker&) noexcept> const erased{stores};
    static_cast<void>(::fixy::concurrent::run_worker_pool<2>(
        rig::PoolCtx{rig::eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, rig::plan_of_two(),
        [&erased](rig::Worker& caller) noexcept { return erased(caller); }));
    return rig::read_number(cell);
}
