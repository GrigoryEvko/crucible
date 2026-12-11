// Negative compile test.  This file must fail to compile.
//
// A context of calling_thread stays on its thread, but it names no thread.
// A pin gives the pinned handle the brand of the thread of its context, so a
// pin takes only a context of a brand that names one thread
// (SoleThreadBrand of foundation/effects/Ctx.h).
//
// Violation: the fixture pins a handle under a context of calling_thread.
//
// Expected diagnostic: no pin takes the context, and the constraint that
// fails is SoleThreadBrand.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>

#include <foundation/effects/Ctx.h>

#include <utility>

namespace neg_sess_pin_under_calling_thread_types {
namespace s = ::fixy::session;
namespace eff = ::foundation::effects;
struct Wire {
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;
    int last_sent = 0;
};
using Proto = s::Loop<s::Send<int, s::Continue>>;
// A bare context is the context of calling_thread.
using CallingCtx = ::fixy::BgLoadCtx;
static_assert(eff::CtxOfThread<CallingCtx, eff::calling_thread>);
using Tracked = decltype(s::mint_session<Proto>(std::declval<::fixy::BgLoadCtx const&>(), Wire{}));
using Back = decltype(s::HandleFactory::pin(std::declval<CallingCtx const&>(), std::declval<Tracked>(),
                                            [](auto pinned) noexcept { return pinned; }));
}  // namespace neg_sess_pin_under_calling_thread_types

int main() { return 0; }
