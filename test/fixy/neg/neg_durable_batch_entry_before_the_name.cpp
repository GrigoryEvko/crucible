// Negative-compile test.  This file must fail to compile.
//
// The sync of a directory puts the names on the disk that it holds at that time.  The files here have no
// name yet, so a success of this sync would prove no entry (the steps of fixy/os/DurableBatch.h).
//
// Expected diagnostic: sync_each_entry has no form for a list of files in the state Synced.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/effects/Ctx.h>

#include <utility>

namespace fs = ::fixy::fs;
namespace io = ::fixy::io;
using Ring = io::RingOf<::fixy::atom::io::engine<io::engine::IoUring>, ::fixy::atom::io::sq_entries<8>,
                        ::fixy::atom::io::ring_flag<io::ring_flag::SingleIssuer>,
                        ::fixy::atom::io::ring_flag<io::ring_flag::DeferTaskrun>>;

::fixy::Linear<Ring> take_ring() noexcept;
fs::SyncedFiles<fs::atomicity::Rename, 4> take_files() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto [ends, ring] = fs::sync_each_entry(ctx, take_ring(), take_files());
    static_cast<void>(std::move(ring).consume());
    return ends.size() == 0 ? 0 : 1;
}
