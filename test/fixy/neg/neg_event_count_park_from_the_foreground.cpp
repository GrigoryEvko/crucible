// Negative compile test.  This file must fail to compile.
//
// A wait sleeps on a futex after the time of its policy, and a futex wait
// blocks the thread.  The foreground context owns no Block, so wait_for refuses
// the context and names the gate.
//
// Expected diagnostic: no candidate of wait_for, with a note on the gate of
// the wait policy.

#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

int main() {
    ::fixy::concurrent::EventCount events{};
    using ::fixy::concurrent::operator""_us;
    using ShortSpin = ::fixy::concurrent::SpinFor<1_us>;
    ::fixy::concurrent::wait_for<ShortSpin>(::foundation::effects::testing::foreground(), events,
                                            []() noexcept { return true; });
    return 0;
}
