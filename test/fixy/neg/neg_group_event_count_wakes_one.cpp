// Negative-compile test.  This file must fail to compile.
//
// The consumers of a broadcast wait for the same event.  This producer wakes one of them.  Two such wakes
// can go to one consumer, and a different one then sleeps for ever, so the event count of a group has no
// such wake (the group of fixy/concurrent/EventCount.h).
//
// Expected diagnostic: the deleted notify_one, whose reason names notify_all.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::concurrent::GroupEventCount events{};
    events.notify_one(ctx);
    return 0;
}
