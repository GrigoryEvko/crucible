// Negative compile test.  This file must fail to compile.
//
// The default spin is one setting of the program, made at its start.  A worker owns no
// Effect::Init, so it cannot change the waits of each other thread.
//
// Expected diagnostic: no matching function, with the capability that the context lacks.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>

using ::fixy::concurrent::operator""_us;

int main() {
    ::fixy::BgLoadCtx const worker{::foundation::effects::testing::bg()};
    return ::fixy::concurrent::fix_default_spin(worker, 500_us) ? 0 : 1;
}
