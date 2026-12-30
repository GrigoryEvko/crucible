// Negative compile test.  This file must fail to compile.
//
// The near half waits until the far half cancels the scope of the caller.  The joiner runs
// the near half first, so with no free member the wait never ends.  The near half takes the
// scope as const and can only ask it, so the join admits that half.  The far half names the
// scope with no const and can cancel it, so the join refuses it.

#include <foundation/Platform.h>

#include "../stored_borrow_rig.h"

#include <utility>

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        caller.join(
            [&asked = std::as_const(scope)](rig::Worker&) noexcept {
                while (!asked.is_cancelled(rig::eff::testing::test().nondet))
                    CRUCIBLE_SPIN_PAUSE;
            },
            [&cancelled = scope](rig::Worker&) noexcept { cancelled.cancel(); });
    });
}
