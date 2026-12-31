// Negative-compile test.  This file must fail to compile.
//
// The body has the requests of two rings, and it waits at the first one for a request of the second
// one.  The first ring never gives that end, so the wait would have no end.  The right to a request
// names the scope of its ring (the end of the scope of fixy/concurrent/RingRequests.h).
//
// Expected diagnostic: no wait of the first ring takes the request.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/RingRequests.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Io.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <utility>

namespace atom = ::fixy::atom::io;
using Ring = ::fixy::io::RingOf<atom::engine<::fixy::io::engine::IoUring>, atom::sq_entries<8>,
                                atom::ring_flag<::fixy::io::ring_flag::SingleIssuer>,
                                atom::ring_flag<::fixy::io::ring_flag::DeferTaskrun>>;

::fixy::Linear<Ring> take_ring() noexcept;
::fixy::fs::FileOf<::fixy::fs::read_only> const& held_file() noexcept;
::fixy::HeapArray<std::byte> take_buffer() noexcept;

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    ::fixy::TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    static_cast<void>(cc::mint_ring_requests(ctx, take_ring(), [&ctx](auto& first) noexcept {
        static_cast<void>(cc::mint_ring_requests(ctx, take_ring(), [&ctx, &first](auto& second) noexcept {
            static_cast<void>(
                cc::mint_completion<ParkAtOnce, ::fixy::io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
                    auto request =
                        second.read(std::move(source), held_file().ref(), ::fixy::fs::FileOffset{0}, take_buffer())
                            .expect("a free entry");
                    static_cast<void>(first.wait(ctx, std::move(request)));
                }));
        }));
    }));
    return 0;
}
