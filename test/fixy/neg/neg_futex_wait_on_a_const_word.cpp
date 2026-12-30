// Negative compile test.  This file must fail to compile.
//
// A futex wait ends at a wake that changes no value.  A holder of a const word sees only
// what a write shows, so the door gives it no such wait.  With one, two independent bodies
// that each hold the word as const could wait for each other.  The context admits the wait,
// so only the const word refuses it.

#include <fixy/Ctx.h>
#include <fixy/os/Futex.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    ::fixy::futex::FutexWord const word{0};
    [[maybe_unused]] auto ended = ::fixy::futex::wait(ctx, word, 1);
    return 0;
}
