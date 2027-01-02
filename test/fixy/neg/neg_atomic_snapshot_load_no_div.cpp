// Negative compile test.  This file must fail to compile.
//
// AtomicSnapshot::load waits with no bound while a write is in flight, and a
// long wait sleeps, so it asks for a context that owns Div and Alloc.  The
// foreground context of the hot path owns no atom, so it fails the gate.
// try_load is the read with no wait.
//
// Expected diagnostic: CtxMayDoze is not satisfied for the foreground context.

#include <fixy/Ctx.h>
#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

class SnapshotOwner;
struct PublishRole {};

int main() {
    const ::fixy::HotFgCtx fg = ::foundation::effects::testing::foreground();
    const ::fixy::concurrent::AtomicSnapshot<std::uint64_t, ::foundation::SoleWriterProof<SnapshotOwner, PublishRole>>
        snapshot{};
    return static_cast<int>(snapshot.load(fg));
}
