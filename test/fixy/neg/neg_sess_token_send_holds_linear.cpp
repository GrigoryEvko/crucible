// Negative compile test.  This file must fail to compile.
//
// A send of a bare Permission calls its write again while the write has no
// room, and a call is no consume.  A write that holds a linear end by move
// would end it with no consume, so the send of a token refuses the write at
// its linear twin (LinearBody of foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted send of a token, with the reason of a body
// that holds a linear value.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace neg_sess_token_send_holds_linear_types {
namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct TokenBrand final {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};
using Token = perm::Permission<Region, TokenBrand>;
using Proto = s::Recv<Token, s::Send<Token, s::End>>;

struct[[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]] End {
    int handle = 0;
    constexpr explicit End(int value) noexcept : handle{value} {}
    constexpr End(End&&) noexcept = default;
    constexpr End& operator=(End&& other) noexcept {
        handle = other.handle;
        return *this;
    }
    End(End const&) = delete("a linear end of the fixture does not copy");
    End& operator=(End const&) = delete("a linear end of the fixture does not copy");
};
}  // namespace neg_sess_token_send_holds_linear_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_token_send_holds_linear_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    // The read gives no token, so the fixture needs no root of the brand.
    auto holding =
        std::move(head).recv([](Wire&) noexcept -> ::fixy::Option<Token> { return ::fixy::Option<Token>{}; });
    End end{7};
    auto at_end =
        std::move(holding).send([held = std::move(end)](Wire& wire, Token&& token) noexcept -> ::fixy::Option<Token> {
            wire.last_sent = held.handle;
            ::foundation::linear::drop(std::move(token));
            return ::fixy::Option<Token>{};
        });
    (void)std::move(at_end).close();
    return 0;
}
