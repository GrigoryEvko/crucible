// Negative-compile test.  This file must fail to compile.
//
// A session over a producer of a merge channel picks its branch through the pole table, and its send
// can tell that the consumer left.  The recorder has no event for either step.
//
// Expected diagnostic: the deleted mint of a recorder over a pole that owes a consume.

#include <fixy/Ctx.h>
#include <fixy/channels/SubstrateSessionBridge.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/session/EventLog.h>
#include <fixy/session/Recording.h>
#include <foundation/effects/Ctx.h>

#include <utility>

struct MergeBrand {};

int main() {
    namespace c = ::fixy::concurrent;
    namespace ch = ::fixy::channels;
    namespace s = ::fixy::session;
    using Channel = c::MergeOf<int, c::LaneCells{4}, c::LaneCount{1}>::channel<MergeBrand>;
    using Sender = decltype(ch::mint_substrate_session<Channel, ch::Direction::Producer>(
        std::declval<::fixy::TestRunnerCtx const&>(), std::declval<Channel::ProducerEnd>()));
    return sizeof(decltype(s::mint_recorded_session(std::declval<Sender>(), std::declval<s::SessionEventWriter>(),
                                                    s::RoleTagId{1}, s::RoleTagId{2})))
        == 0;
}
