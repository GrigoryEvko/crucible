// Negative-compile test.  This file must fail to compile.
//
// A wait for a request sleeps in the kernel.  The context owns no Block, so it fits no wait of a ring
// (CtxFitsRingWait of fixy/concurrent/RingRequests.h).
//
// Expected diagnostic: no wait of the requests takes the context.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Io.h>
#include <foundation/effects/Ctx.h>

namespace atom = ::fixy::atom::io;
using Ring = ::fixy::io::RingOf<atom::engine<::fixy::io::engine::IoUring>, atom::sq_entries<8>,
                                atom::ring_flag<::fixy::io::ring_flag::SingleIssuer>,
                                atom::ring_flag<::fixy::io::ring_flag::DeferTaskrun>>;

::fixy::Linear<Ring> take_ring() noexcept;

int main() {
    namespace eff = ::foundation::effects;
    ::fixy::TestRunnerCtx const ctx{eff::testing::test()};
    static_cast<void>(::fixy::concurrent::mint_ring_requests(ctx, take_ring(), [](auto& requests) noexcept {
        eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO>> const io_only{eff::testing::test()};
        requests.wait_for_each(io_only);
    }));
    return 0;
}
