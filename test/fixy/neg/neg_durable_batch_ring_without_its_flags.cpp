// Negative-compile test.  This file must fail to compile.
//
// The ring has no SingleIssuer and no DeferTaskrun, so each thread could take the ends of the batch out of
// it.  A batch waits for its own ends alone (CollectsOnItsThread of fixy/os/Io.h).
//
// Expected diagnostic: write_each_synced has no form for this ring.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

namespace fs = ::fixy::fs;
using Ring = ::fixy::io::IoUringRing<::fixy::io::RingShape{.sq_entries = 8, .cq_entries = 16}>;

::fixy::Linear<Ring> take_ring() noexcept;
fs::OpenFiles<fs::atomicity::Rename, 4> take_files() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto [written, ring] = fs::write_each_synced(ctx, take_ring(), take_files(),
                                                 [](std::size_t) noexcept { return ::fixy::View<std::byte const>{}; });
    static_cast<void>(std::move(ring).consume());
    return written.size() == 0 ? 0 : 1;
}
