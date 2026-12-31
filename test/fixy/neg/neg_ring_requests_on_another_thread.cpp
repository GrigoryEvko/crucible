// Negative-compile test.  This file must fail to compile.
//
// The body gives the requests of its ring to a second thread, which waits there.  The kernel takes the
// calls of the thread that set the ring up, and the queues have one writer (the thread of a ring of
// fixy/concurrent/RingRequests.h).
//
// Expected diagnostic: the thread door refuses the reference to the requests.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Io.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>

namespace atom = ::fixy::atom::io;
using Ring = ::fixy::io::RingOf<atom::engine<::fixy::io::engine::IoUring>, atom::sq_entries<8>,
                                atom::ring_flag<::fixy::io::ring_flag::SingleIssuer>,
                                atom::ring_flag<::fixy::io::ring_flag::DeferTaskrun>>;

::fixy::Linear<Ring> take_ring() noexcept;

int main() {
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    static_cast<void>(::fixy::concurrent::mint_ring_requests(ctx, take_ring(), [](auto& requests) noexcept {
        ::fixy::BgLoadCtx const worker{::foundation::effects::testing::bg()};
        static_cast<void>(::fixy::thread::run_beside(
            worker, ::fixy::thread::ThreadOptions{},
            [&requests](auto const& own_ctx) noexcept { requests.wait_for_each(own_ctx); }, []() noexcept {}));
    }));
    return 0;
}
