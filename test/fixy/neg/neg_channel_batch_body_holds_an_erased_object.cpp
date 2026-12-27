// Negative-compile test.  This file must fail to compile.
//
// The body of a batch receive holds a CallRef, which erases its callable.  So no gate
// sees that the call pops from the channel of the receive (the erased object of
// foundation/core/Frame.h and the pop inside a visit of fixy/concurrent/SpscRing.h).
//
// Expected diagnostic: the handle refuses the body by the gate of the erased objects.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/CallRef.h>
#include <foundation/core/Region.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct WireTag final {};
struct WireBrand final {};
struct FrameBrand final {};

using Wire = cc::PermissionedChannel<cc::ChannelForm::wire, std::uint64_t, 8, WireTag, WireBrand>;
using Pop = ::foundation::core::CallRef<void() noexcept>;

[[maybe_unused]] void pop_in_the_body(Wire::consumer_handle<FrameBrand>& consumer, Pop const& pop) noexcept {
    static_cast<void>(consumer.try_receive_batch(
        [&pop](::foundation::core::View<std::uint64_t const> /*items*/) noexcept { pop(); }));
}

}  // namespace

int main() { return 0; }
