// Negative compile test.  This file must fail to compile.
//
// Two bodies borrow the base of a class family by a reference to const.  A member class of
// the family holds a mutable int, and each body adds one to it through the door of the
// family, so the two writes race.  The base is Shareable only when each member class is.

#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include "../class_family_rig.h"

namespace family = class_family_rig;

int main() {
    auto const count_two_reads = [](family::Shape<family::Cached> const& shape) noexcept {
        ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
        auto const count = [&shape]() noexcept { ++::foundation::core::expect_member<family::Cached>(shape)->reads; };
        static_cast<void>(::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, auto{count}, auto{count}));
    };
    static_cast<void>(count_two_reads);
    return 0;
}
