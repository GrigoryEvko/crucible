// The mint of the purger of the host takes a context that admits the two calls of
// a purge and owns Alloc.  A foreground context of the record path issues no system call,
// so no purge runs on the hot path.

#include <fixy/os/ChunkPurger.h>

#include <foundation/effects/Ctx.h>

namespace eff = ::foundation::effects;

[[maybe_unused]] static void mint() {
    eff::Ctx<eff::ctx_cap::Fg, eff::Row<>> const ctx = eff::testing::foreground();
    static_cast<void>(::fixy::pages::mint_host_chunk_purger(ctx, ::fixy::pages::kHostChunkDecay));
}

int main() { return 0; }
