// Negative-compile test.  This file must fail to compile.
//
// A batch receive lends the cells of the ring to its body, and it frees them
// for the producer after the body returned.  A body that stores the View in an
// object of its caller would let the caller read a cell that the producer
// writes at the same time.  So the body stores no borrow outside the call
// (CellRunBody of foundation/core/RingCells.h).
//
// Expected diagnostic: the body fails the store gate of a frame body.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct WireTag final {};
struct WireBrand final {};
struct FrameBrand final {};

using Wire = cc::PermissionedChannel<cc::ChannelForm::wire, std::uint64_t, 8, WireTag, WireBrand>;
using Items = ::foundation::core::View<std::uint64_t const>;

[[maybe_unused]] std::size_t read_after_the_body(Wire::consumer_handle<FrameBrand>& consumer) noexcept {
    ::foundation::core::Option<Items> kept = ::foundation::core::none;
    static_cast<void>(consumer.try_receive_batch(
        [&kept](Items items) noexcept { kept = ::foundation::core::Option<Items>::some(items); }));
    return kept.is_some() ? 1 : 0;
}

}  // namespace

int main() { return 0; }
