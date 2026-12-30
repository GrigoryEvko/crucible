// Negative compile test.  This file must fail to compile.
//
// Two bodies borrow the base of a class family by a reference that is not const.  Each part
// of the base is const, so no write reaches the base itself.  But a member class holds a
// plain int, and each body writes it through the door of the family.  Two threads can write
// the base only when they can write each member class.

#include <fixy/Ctx.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

#include "../class_family_rig.h"

namespace family = class_family_rig;

int main() {
    auto const count_two_writes = [](family::Shape<family::Cached>& shape) noexcept {
        ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
        auto const count = [&shape]() noexcept { ++::foundation::core::expect_member<family::Cached>(shape)->reads; };
        static_cast<void>(::fixy::thread::run_joined(ctx, ::fixy::thread::ThreadOptions{}, auto{count}, auto{count}));
    };
    static_cast<void>(count_two_writes);
    return 0;
}
