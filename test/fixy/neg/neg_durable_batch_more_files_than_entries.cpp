// Negative-compile test.  This file must fail to compile.
//
// The list can hold sixteen files and the ring has eight entries.  A batch gives each request to the kernel
// in one submission, so each file needs an entry (RingHoldsBatch of fixy/os/DurableBatch.h).
//
// Expected diagnostic: write_each_synced has no form for this list with this ring.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/DurableBatch.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

namespace fs = ::fixy::fs;
namespace io = ::fixy::io;
using Ring = io::RingOf<::fixy::atom::io::engine<io::engine::IoUring>, ::fixy::atom::io::sq_entries<8>,
                        ::fixy::atom::io::ring_flag<io::ring_flag::SingleIssuer>,
                        ::fixy::atom::io::ring_flag<io::ring_flag::DeferTaskrun>>;

::fixy::Linear<Ring> take_ring() noexcept;
fs::OpenFiles<fs::atomicity::Rename, 16> take_files() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto [written, ring] = fs::write_each_synced(ctx, take_ring(), take_files(),
                                                 [](std::size_t) noexcept { return ::fixy::View<std::byte const>{}; });
    static_cast<void>(std::move(ring).consume());
    return written.size() == 0 ? 0 : 1;
}
