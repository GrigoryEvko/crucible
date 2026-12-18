// Negative compile test.  This file must fail to compile.
//
// A wait policy that parks flushes the outbox of the heap of the thread
// first, and that flush takes the allocation capability.  A background
// context that owns Block and Nondet and no Alloc can block and read the
// counter, but it cannot flush, so wait_for refuses the policy SpinThenPark
// and names the gate.
//
// Expected diagnostic: no candidate of wait_for, with a note on the gate of
// the wait policy.

#include <fixy/concurrent/EventCount.h>
#include <foundation/effects/Ctx.h>

namespace {

namespace eff = ::foundation::effects;

using NoAllocCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

}  // namespace

int main() {
    NoAllocCtx const ctx{eff::testing::bg()};
    ::fixy::concurrent::EventCount events{};
    ::fixy::concurrent::wait_for<::fixy::concurrent::SpinThenPark<1000>>(ctx, events, []() noexcept { return true; });
    return 0;
}
