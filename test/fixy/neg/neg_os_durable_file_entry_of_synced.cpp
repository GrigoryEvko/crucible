// sync_entry takes only a durable file in the state Named.  A Synced file has no name yet, so the sync of
// its directory would prove no entry of it.  So the sync of the entry of a Synced file finds no door.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <foundation/effects/Ctx.h>

namespace fs = ::fixy::fs;
using Synced = fs::DurableFile<fs::durable_state::Synced, fs::atomicity::Rename>;

Synced take_file() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    return fs::sync_entry(ctx, take_file()).is_ok() ? 0 : 1;
}
