// Negative compile test.  This file must fail to compile.
//
// The foreground thread records, and it must never sleep in the kernel.  Its context owns no
// Effect::Div, so the poll of a session wait that can sleep refuses it.  The poll with no
// argument spins, and it compiles.
//
// Expected diagnostic: the refused twin of poll, with its reason.

#include <fixy/Ctx.h>
#include <fixy/session/Watch.h>

int main() {
    ::fixy::HotFgCtx const foreground = ::foundation::effects::testing::foreground();
    ::fixy::session::watch::wait_scope wait{::fixy::session::watch::endpoint_id{}};
    wait.poll();
    wait.poll(foreground);
}
