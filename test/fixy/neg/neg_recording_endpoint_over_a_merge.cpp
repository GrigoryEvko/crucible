// Negative-compile test.  This file must fail to compile.
//
// The recorder takes no session over an end of a merge channel.  So its mint takes no endpoint over
// such an end, and the gate of the mint says so before the body of the mint compiles.
//
// Expected diagnostic: no mint_recording_endpoint, because the endpoint is no RecordableEndpoint.

#include <fixy/Ctx.h>
#include <fixy/channels/Endpoint.h>
#include <fixy/channels/EndpointMint.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/session/EventLog.h>
#include <foundation/effects/Ctx.h>

#include <utility>

struct MergeBrand {};

int main() {
    namespace c = ::fixy::concurrent;
    namespace ch = ::fixy::channels;
    namespace s = ::fixy::session;
    using Channel = c::MergeOf<int, c::LaneCells{4}, c::LaneCount{1}>::channel<MergeBrand>;
    using Endpoint = ch::Endpoint<Channel, ch::Direction::Producer, ::fixy::TestRunnerCtx, Channel::ProducerEnd>;
    return sizeof(decltype(ch::mint_recording_endpoint(std::declval<Endpoint>(), std::declval<s::SessionEventWriter>(),
                                                       s::RoleTagId{1}, s::RoleTagId{2})))
        == 0;
}
