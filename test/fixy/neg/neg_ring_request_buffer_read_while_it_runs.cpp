// Negative-compile test.  This file must fail to compile.
//
// The body takes a View of its buffer, starts a read into the buffer, and then looks at the View.  The
// kernel writes the bytes in that time.  The request takes the owner of the buffer, and that ends the
// older View (the older View of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the borrow rule names the use of the View after the start of the request.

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
        return cc::mint_completion<ParkAtOnce, ::fixy::io::TransferEnd>([&](auto& /*cell*/, auto source) noexcept {
            ::fixy::HeapArray<std::byte> buffer = take_buffer();
            ::fixy::View<std::byte const> const bytes = buffer.view();
            auto request =
                requests.read(std::move(source), held_file().ref(), ::fixy::fs::FileOffset{0}, std::move(buffer))
                    .expect("a free entry");
            std::size_t const early = bytes.size() + static_cast<std::size_t>(*bytes.begin());
            static_cast<void>(requests.wait(ctx, std::move(request)));
            return early;
        });
    }));
    return 0;
}
