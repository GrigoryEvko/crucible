// Negative compile test.  This file must fail to compile.
//
// The rewind of a channel links its two new records, so each end that it
// gives is an end of a channel too.  A rewind of one such end alone would
// leave its peer with no channel.  Each end of a rewound channel carries the
// brand of an end of a channel in its loop context, so the gate of the
// rewind refuses the end, under each policy.
//
// Expected diagnostic: no rewind accepts the loop context of the end.
#include <fixy/Ctx.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <utility>

namespace neg_sess_rewind_end_of_a_rewound_channel_types {
struct LeftWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
struct RightWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
using Once = ::fixy::session::Send<int, ::fixy::session::End>;
}  // namespace neg_sess_rewind_end_of_a_rewound_channel_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_rewind_end_of_a_rewound_channel_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto [left_end, right_end] =
        s::mint_test_channel<s::End>(ctx, LeftWire{}, RightWire{}).expect("the watch has a record for each end");
    auto [left_again, right_again] =
        s::HandleFactory::rewind_channel<s::End, void>(std::move(left_end), std::move(right_end))
            .expect("the watch has a record for each end");
    auto rewound = s::HandleFactory::rewind<Once, void>(std::move(left_again));
    static_cast<void>(rewound);
    static_cast<void>(right_again);
    return 0;
}
