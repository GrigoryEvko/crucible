// Negative compile test.  This file must fail to compile.
//
// The sleep of a waiter is a door of its entry, which holds its count.  So the
// count has no sleep door, and a wait cannot read the epoch of one count
// against the entry of another count, such as two counts of one row.
//
// Expected diagnostic: the event count has no member commit_wait.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Choice.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::fixy::concurrent::EventCount first{};
    ::fixy::concurrent::EventCount second{};
    ::fixy::concurrent::EventWait const entry = first.prepare_wait();
    static_cast<void>(second.commit_wait(ctx, entry, ::foundation::core::none));
    return 0;
}
