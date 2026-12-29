// Negative-compile test.  This file must fail to compile.
//
// The body of a batch receive is an rvalue that holds a View by value, and its call is
// not const.  A receive can call it for two runs of cells, so a call can store the View
// of a run in the body, and the next call reads it (RepeatGates of
// foundation/core/DoorGates.h).
//
// Expected diagnostic: the handle refuses the body by the store gate.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Region.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct WireTag final {};
struct WireBrand final {};
struct FrameBrand final {};

using Wire = cc::PermissionedChannel<cc::ChannelForm::wire, std::uint64_t, 8, WireTag, WireBrand>;
using Run = ::foundation::core::View<std::uint64_t const>;

[[maybe_unused]] void keep_a_run(Wire::consumer_handle<FrameBrand>& consumer) noexcept {
    static_cast<void>(consumer.try_receive_batch([kept = Run{}](Run items) mutable noexcept { kept = items; }));
}

}  // namespace

int main() { return 0; }
