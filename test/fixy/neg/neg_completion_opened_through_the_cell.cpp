// Negative-compile test.  This file must fail to compile.
//
// The body opens a first request through the cell and keeps the source for a second one.  The filler of
// the first one could then end the wait for the second one, and the buffer would come back while the
// second request writes it (the rights of a request of fixy/concurrent/Completion.h).
//
// Expected diagnostic: the door of the cell also takes the key of the source, which the body has not.

#include <fixy/Core.h>
#include <fixy/concurrent/Completion.h>
#include <fixy/concurrent/EventCount.h>

#include <cstdint>
#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using ParkAtOnce = cc::SpinFor<cc::SpinTime{}>;
    static_cast<void>(cc::mint_completion<ParkAtOnce, std::uint32_t>([](auto& cell, auto source) noexcept {
        static_cast<void>(cell.open_request(source));
        static_cast<void>(std::move(source).start_none());
    }));
    return 0;
}
