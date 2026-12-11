// Negative compile test.  This file must fail to compile.
//
// A class states that it is data with the member session_payload_is_data,
// and it holds a token by value.  The statement admits only a pointer that
// the walk cannot read, so the walk still finds the token, and a send of
// the class needs the token in the set of the sender.  The session starts
// from the empty set, so the mint refuses the protocol.
//
// Expected diagnostic: the mint has no match, and the failed clause is
// the permission flow of the carrier protocol.
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

namespace neg_sess_payload_stated_data_token_types {
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct RegionBrand {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    [[no_unique_address]] ::fixy::session::MoveOnlyResource one_holder{};
};
struct StatedBox {
    // The statement claims that the class is data, and the token below it
    // still counts.
    using session_payload_is_data = void;
    int sequence = 0;
    ::foundation::permissions::Permission<Region, RegionBrand> token;
};
using Carrier = ::fixy::session::Send<StatedBox, ::fixy::session::End>;
}  // namespace neg_sess_payload_stated_data_token_types

int main() {
    using namespace neg_sess_payload_stated_data_token_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto handle = ::fixy::session::mint_session<Carrier>(ctx, Wire{});
    (void)handle;
    return 0;
}
