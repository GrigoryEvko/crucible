// Negative compile test.  This file must fail to compile.
//
// The rewind of a channel takes the two ends of one channel.  The second
// handle below is the end of a session that is no channel, so the pair is
// no channel, and the rewind would link a record of a channel to a record
// with no peer.  That end carries no brand of an end of a channel, so the
// gate of the rewind of a channel refuses it, under each policy.
//
// Expected diagnostic: no rewind of a channel accepts the loop context of
// the second end.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <utility>

namespace neg_sess_rewind_channel_end_of_no_channel_types {
struct LeftWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
struct RightWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
}  // namespace neg_sess_rewind_channel_end_of_no_channel_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_rewind_channel_end_of_no_channel_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto [left_end, right_end] =
        s::mint_test_channel<s::End>(ctx, LeftWire{}, RightWire{}).expect("the watch has a record for each end");
    auto alone = s::mint_session<s::End>(ctx, RightWire{});
    auto rewound = s::HandleFactory::rewind_channel<s::End, void>(std::move(left_end), std::move(alone));
    static_cast<void>(rewound);
    static_cast<void>(right_end);
    return 0;
}
