// Negative-compile test.  This file must fail to compile.
//
// The body keeps the right to a request for later and forgets it there.  The buffer would end with the
// Option while the kernel still writes it (the end of the scope of fixy/concurrent/RingRequests.h).
//
// Expected diagnostic: the Option is a linear sum that ends with its payload.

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
    static_cast<void>(cc::mint_ring_requests(ctx, take_ring(), [](auto& requests) noexcept {
        static_cast<void>(
            cc::mint_completion<ParkAtOnce, ::fixy::io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
                auto forgotten = ::fixy::some(
                    requests.read(std::move(source), held_file().ref(), ::fixy::fs::FileOffset{0}, take_buffer())
                        .expect("a free entry"));
            }));
    }));
    return 0;
}
