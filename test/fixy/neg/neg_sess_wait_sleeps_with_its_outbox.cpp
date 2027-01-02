// Negative compile test.  This file must fail to compile.
//
// A thread that sleeps in a wait keeps the blocks of other heaps in its outbox, unless it
// posts them first.  The post is an allocation door, so it asks for Effect::Alloc.  A context
// with Effect::Div alone gives no right to the post, so the poll that sleeps refuses it
// (CtxMayDoze of foundation/effects/DozeRight.h).
//
// The poll with a context that owns the two is the correct twin, and it compiles.
//
// Expected diagnostic: the refused twin of poll, with its reason.

#include <fixy/session/Watch.h>

#include <foundation/effects/Ctx.h>

int main() {
    namespace eff = ::foundation::effects;
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Div>> const posts{eff::testing::bg()};
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Div>> const keeps{eff::testing::bg()};
    ::fixy::session::watch::wait_scope wait{::fixy::session::watch::endpoint_id{}};
    wait.poll(posts);
    wait.poll(keeps);
}
