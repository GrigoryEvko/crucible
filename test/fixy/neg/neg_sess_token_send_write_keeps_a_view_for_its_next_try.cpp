// Negative compile test.  This file must fail to compile.
//
// The write of a send of a linear payload holds a View by value, and its call is not const.
// The write gives the token back while there is no room, and the step calls it again.  So a
// call can store a View of its own local in the write, and the next try reads it.  The send
// refuses the write at its store twin (StoringWrite of fixy/session/Transport.h).
//
// Expected diagnostic: the deleted send, with the reason of a body that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace neg_sess_token_send_write_keeps_a_view_for_its_next_try_types {
namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct TokenBrand final {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
};
using Token = perm::Permission<Region, TokenBrand>;
using Proto = s::Recv<Token, s::Send<Token, s::End>>;
}  // namespace neg_sess_token_send_write_keeps_a_view_for_its_next_try_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_token_send_write_keeps_a_view_for_its_next_try_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    // The read gives no token, so the fixture needs no root of the brand.
    auto holding =
        std::move(head).recv([](Wire&) noexcept -> ::fixy::Option<Token> { return ::fixy::Option<Token>{}; });
    auto at_end = std::move(holding).send(
        [kept = ::fixy::View<int const>{}](Wire&, Token&& token) mutable noexcept -> ::fixy::Option<Token> {
            kept = ::fixy::View<int const>{};
            ::foundation::linear::drop(std::move(token));
            return ::fixy::Option<Token>{};
        });
    static_cast<void>(std::move(at_end).close());
    return 0;
}
