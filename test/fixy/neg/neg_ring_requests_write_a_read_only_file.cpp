// Negative-compile test.  This file must fail to compile.
//
// The body queues a write of a file that it opened for reading.  The borrow of the file holds no right
// to write, so the refusal is at compile time and not ebadf at the end of the request.
//
// Expected diagnostic: no write of the requests takes the file.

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
    static_cast<void>(cc::mint_ring_requests(ctx, take_ring(), [&ctx](auto& requests) noexcept {
        static_cast<void>(
            cc::mint_completion<ParkAtOnce, ::fixy::io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
                auto request =
                    requests.write(std::move(source), held_file().ref(), ::fixy::fs::FileOffset{0}, take_buffer())
                        .expect("a free entry");
                static_cast<void>(requests.wait(ctx, std::move(request)));
            }));
    }));
    return 0;
}
