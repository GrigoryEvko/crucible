// Negative-compile test.  This file must fail to compile.
//
// The batch push of a producer handle keeps the items that the channel did not
// take in the View of its caller (the batches of fixy/concurrent/
// PermissionedChannel.h).  A temporary View ends with the call, so the caller
// could not read the rest, and a push of the whole batch again would send items
// two times.  The door takes the View by a reference that a temporary does not
// bind to.
//
// Expected diagnostic: a temporary View does not bind to the reference.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Array.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct WireTag final {};
struct WireBrand final {};
struct FrameBrand final {};

using Wire = cc::PermissionedChannel<cc::ChannelForm::wire, std::uint64_t, 8, WireTag, WireBrand>;

[[maybe_unused]] std::size_t push_all(Wire::producer_handle<FrameBrand>& producer,
                                      ::foundation::core::FixedArray<std::uint64_t, 4> const& batch) noexcept {
    return producer.try_push_batch(batch.view());
}

}  // namespace

int main() { return 0; }
