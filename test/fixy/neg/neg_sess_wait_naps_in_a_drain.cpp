// Negative compile test.  This file must fail to compile.
//
// A nap on the word of a side sleeps in the kernel until the peer notifies the word or the
// time passes.  A context of a drain owns Bg and Alloc and no Effect::Div, so it cannot nap,
// although a peer would wake it.
//
// Expected diagnostic: the refused twin of poll_on, with its reason.

#include <fixy/Ctx.h>
#include <fixy/session/Watch.h>
#include <foundation/os/WakeWord.h>

int main() {
    ::fixy::BgDrainCtx const drain{::foundation::effects::testing::bg()};
    ::foundation::os::NapWord const word{};
    ::fixy::session::watch::wait_scope wait{::fixy::session::watch::endpoint_id{}};
    wait.poll_on(drain, word);
}
