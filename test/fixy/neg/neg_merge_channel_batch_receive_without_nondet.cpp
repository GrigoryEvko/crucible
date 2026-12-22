// Negative-compile test.  This file must fail to compile.
//
// A batch receive of a merge channel is a merge, as its pop is: the schedule
// decides which lane holds an item when the walk of the consumer reaches it.
// So the batch receive of the consumer handle takes the bare tag of Nondet, and
// a call with the body alone does not compile.
//
// Expected diagnostic: try_receive_batch has no candidate with the body alone.

#include <fixy/concurrent/PermissionedChannel.h>

#include <foundation/core/Region.h>

#include <cstdint>

namespace {

namespace cc = ::fixy::concurrent;

struct MergeTag final {};
struct MergeBrand final {};
struct FrameBrand final {};

using Merge = cc::PermissionedChannel<cc::ChannelForm::merge, std::uint64_t, 8, MergeTag, MergeBrand, cc::LaneCount{2}>;

[[maybe_unused]] bool receive_batch(Merge::consumer_handle<FrameBrand>& consumer) noexcept {
    return consumer.try_receive_batch([](::foundation::core::View<std::uint64_t const> /*items*/) noexcept {}).is_ok();
}

}  // namespace

int main() { return 0; }
