// Negative-compile test.  This file must fail to compile.
//
// The ring has no SingleIssuer and no DeferTaskrun, so each thread could enter it.  The requests of
// a ring need one thread that submits and collects (the thread of a ring of
// fixy/concurrent/RingRequests.h).
//
// Expected diagnostic: the deleted twin of the mint for the ring, with its reason.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Io.h>
#include <foundation/effects/Ctx.h>

using Ring = ::fixy::io::IoUringRing<::fixy::io::RingShape{.sq_entries = 8, .cq_entries = 16}>;

::fixy::Linear<Ring> take_ring() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    ::fixy::concurrent::mint_ring_requests(ctx, take_ring(), [](auto& /*requests*/) noexcept {});
    return 0;
}
