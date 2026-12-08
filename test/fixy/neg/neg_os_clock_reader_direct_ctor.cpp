// The reader's one door is the mint, whose requires-clause is the gate
// that keeps a clock read off the replay-bound foreground path.  A reader
// built anywhere else is one built without that evidence, so the
// constructor is private and the mint is its only friend.  A key of
// clock_gettime from a context that admits the read does not open it.
//
// MonotonicClock is an alias for the reader over the monotonic source,
// so the private constructor it names is the same door.

#include <fixy/Ctx.h>
#include <fixy/os/Time.h>

int main() {
    const fixy::TestRunnerCtx ctx{foundation::effects::testing::test()};
    fixy::time::MonotonicClock forged{fixy::mint_grant_key<fixy::atom::syscall::SyscallId::clock_gettime>(ctx)};
    (void)forged;
    return 0;
}
