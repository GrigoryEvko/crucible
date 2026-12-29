// Negative-compile test.  This file must fail to compile.
//
// A step of a session offers the same value until the lane takes it, and a push takes its Box.  So a
// merge channel of Boxes is not in the pole table.
//
// Expected diagnostic: no end of the channel for the bridge.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

struct MergeBrand {};

int main() {
    namespace c = ::fixy::concurrent;
    namespace ch = ::fixy::channels;
    using Channel = c::MergeOf<::fixy::Box<int>, c::LaneCells{4}, c::LaneCount{1}>::channel<MergeBrand>;
    return sizeof(decltype(ch::mint_substrate_session<Channel, ch::Direction::Producer>(
               std::declval<::fixy::TestRunnerCtx const&>(), std::declval<Channel::ProducerEnd>())))
        == 0;
}
