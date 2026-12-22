// Negative-compile test.  This file must fail to compile.
//
// A batch receive counts its items as taken after its body returned.  A body
// that pops through the consumer end of the same receive would take the same
// items a second time, and its publish would free cells that the outer body
// still reads.  The consumer end is linear, and a lent body borrows no linear
// value that it can write (HoldsNoLinearValue of foundation/Linear.h).
//
// Expected diagnostic: the body fails the linear gate of a frame body.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Region.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct WireTag final {};
struct WireBrand final {};
struct FrameBrand final {};

using Wire = cc::PermissionedChannel<cc::ChannelForm::wire, std::uint64_t, 8, WireTag, WireBrand>;

[[maybe_unused]] bool pop_in_the_body(Wire::consumer_handle<FrameBrand>& consumer) noexcept {
    bool has_popped = false;
    static_cast<void>(consumer.try_receive_batch(
        [&consumer, &has_popped](::foundation::core::View<std::uint64_t const> /*items*/) noexcept {
            has_popped = consumer.try_pop().is_some();
        }));
    return has_popped;
}

}  // namespace

int main() { return 0; }
