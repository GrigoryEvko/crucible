// Negative-compile test.  This file must fail to compile.
//
// The body of a batch receive holds an ErasedAddress, which hides the type of its
// object.  So no gate sees that a thunk can pop from the channel of the receive through
// it (the erased object of foundation/core/Frame.h and the pop inside a visit of
// fixy/concurrent/SpscRing.h).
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
using Hidden = ::foundation::core::ErasedAddress;

[[maybe_unused]] void pop_in_the_body(Wire::consumer_handle<FrameBrand>& consumer, Hidden const& hidden) noexcept {
    static_cast<void>(consumer.try_receive_batch(
        [&hidden](::foundation::core::View<std::uint64_t const> /*items*/) noexcept { static_cast<void>(hidden); }));
}

}  // namespace

int main() { return 0; }
