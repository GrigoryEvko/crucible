// Negative compile test.  This file must fail to compile.
//
// The two ends of one channel run dual protocols, so the loops around their
// two handles at End face each other.  The first handle below, an end of one
// test channel, stands at End in a loop, and the second one, an end of a
// second test channel, stands at End in no loop.  Their types show that they
// are the ends of two channels, so the rewind of the pair refuses them.
//
// Expected diagnostic: no rewind of a channel accepts the two loop contexts.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>

#include <utility>

namespace neg_sess_rewind_channel_loops_differ_types {
struct LoopWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
struct PlainWire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int words = 0;
};
using Repeats = ::fixy::session::Loop<
    ::fixy::session::Select<::fixy::session::Send<int, ::fixy::session::Continue>, ::fixy::session::End>>;
}  // namespace neg_sess_rewind_channel_loops_differ_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_rewind_channel_loops_differ_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto [loop_head, loop_peer] =
        s::mint_test_channel<Repeats>(ctx, LoopWire{}, LoopWire{}).expect("the watch has a record for each end");
    auto in_loop = std::move(loop_head).select_local<1>(ctx);
    auto [in_no_loop, plain_peer] =
        s::mint_test_channel<s::End>(ctx, PlainWire{}, PlainWire{}).expect("the watch has a record for each end");
    auto rewound = s::HandleFactory::rewind_channel<s::End, void>(std::move(in_loop), std::move(in_no_loop));
    static_cast<void>(rewound);
    return 0;
}
