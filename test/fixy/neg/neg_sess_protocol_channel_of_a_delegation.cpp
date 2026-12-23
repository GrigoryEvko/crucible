// Negative-compile test.  This file must fail to compile.
//
// The protocol moves the endpoint of a different session.  The lines of a channel carry
// plain values, and an endpoint is none.  So the channel does not carry this protocol, and
// its caller mints the channel with two Resources.
//
// Expected diagnostic: no mint fits, because the channel does not carry the protocol.

#include <fixy/session/Delegate.h>
#include <fixy/session/ProtocolChannel.h>

#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {

namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

struct Asker;
struct Answerer;
struct Both {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Asker, Answerer>;
};
struct Asker {
    using permission_row = eff::Row<>;
    using permission_parent = Both;
};
struct Answerer {
    using permission_row = eff::Row<>;
    using permission_parent = Both;
};

using ForkCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
// The endpoint of a session that sends one number.
using Moved = s::Send<int, s::End>;
using Proto = s::Delegate<Moved, s::End>;

}  // namespace

int main() {
    ForkCtx const ctx{eff::testing::bg()};
    auto back = s::mint_forked_channel<Proto, Asker, Answerer>(
        ctx, perm::mint_permission_root<Both>(),
        [](auto head, auto const& /*view*/, auto const& /*own*/) noexcept { return head; },
        [](auto head, auto const& /*view*/, auto const& /*own*/) noexcept { return head; });
    ::foundation::linear::drop(std::move(back).expect("the fork starts a thread for each side"));
    return 0;
}
