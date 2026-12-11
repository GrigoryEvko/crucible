// Negative compile test.  This file must fail to compile.
//
// A send of a bare Permission lends the Resource to its write for one call.
// This write keeps a View of the words of the Resource in an Option that it
// captures by reference, so the View outlives the step.  The send of a token
// refuses the write at its store twin (StoringBody of
// foundation/core/DoorGates.h).
//
// Expected diagnostic: the deleted send of a token, with the reason of a body
// that stores a borrow.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/Linear.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace neg_sess_token_send_keeps_a_view_of_the_resource_types {
namespace s = ::fixy::session;
namespace perm = ::foundation::permissions;
struct Region {
    using permission_row = ::foundation::effects::Row<>;
};
struct TokenBrand final {};
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    ::fixy::FixedArray<int, 4> words{};
};
using Token = perm::Permission<Region, TokenBrand>;
using Proto = s::Recv<Token, s::Send<Token, s::End>>;
}  // namespace neg_sess_token_send_keeps_a_view_of_the_resource_types

int main() {
    namespace s = ::fixy::session;
    using namespace neg_sess_token_send_keeps_a_view_of_the_resource_types;
    const ::fixy::TestRunnerCtx ctx{::foundation::effects::testing::test()};
    auto head = s::mint_session<Proto>(ctx, Wire{});
    // The read gives no token, so the fixture needs no root of the brand.
    auto holding =
        std::move(head).recv([](Wire&) noexcept -> ::fixy::Option<Token> { return ::fixy::Option<Token>{}; });
    ::fixy::Option<::fixy::View<int const, 4>> kept{};
    auto at_end = std::move(holding).send([&kept](Wire& wire, Token&& token) noexcept -> ::fixy::Option<Token> {
        Wire const& lent = wire;
        kept = ::fixy::some(lent.words.view());
        ::foundation::linear::drop(std::move(token));
        return ::fixy::Option<Token>{};
    });
    (void)std::move(at_end).close();
    return kept.is_some() ? 1 : 0;
}
