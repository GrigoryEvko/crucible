// Negative compile test.  This file must fail to compile.
//
// A waiter tests its condition between its entry and its sleep.  The sleep of
// a temporary entry leaves no place for that test, so a notify that came
// before the entry is lost, and the wait sleeps with no wake.  The sleep door
// of a temporary entry is deleted with its reason.
//
// Expected diagnostic: the use of the deleted commit_wait of a temporary
// entry, with its reason.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::concurrent::EventCount events{};
    static_cast<void>(events.prepare_wait().commit_wait(ctx, ::foundation::core::none));
    return 0;
}
