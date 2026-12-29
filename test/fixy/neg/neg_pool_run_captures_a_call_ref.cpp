// Negative compile test.  This file must fail to compile.
//
// The body of run_worker_pool captures a CallRef of a lambda that could store a Ref of
// its own local in a cell of the caller.  The type of the CallRef hides the capture
// of that lambda, so the door refuses a body that holds a CallRef (rule 12 of
// foundation/Closure.h).  The rule reads only the types, so this lambda stores nothing.

#include <foundation/core/CallRef.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    rig::Cell cell{rig::Slot{rig::core::none}};
    auto stores = [&cell](rig::Worker&) noexcept {
        static_cast<void>(cell);
        return true;
    };
    rig::core::CallRef<bool(rig::Worker&) noexcept> const erased{stores};
    static_cast<void>(::fixy::concurrent::run_worker_pool<2>(
        rig::PoolCtx{rig::eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, rig::plan_of_two(),
        [&erased](rig::Worker& caller) noexcept { return erased(caller); }));
    return rig::read_number(cell);
}
