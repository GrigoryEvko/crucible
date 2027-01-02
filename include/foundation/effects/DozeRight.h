#pragma once

// The right of a context to doze: to wait with no bound in short sleeps that each end by
// themselves (Doze of foundation/os/WaitEngine.h).
//
//   CtxMayDoze<Ctx>   the context owns Div and Alloc
//
// The wait has no bound, so it asks for Div.  Before each sleep the thread posts the open
// envelopes of its heap, so no block of another heap waits in its outbox
// (foundation/alloc/Outbox.h).  That flush is an allocation door, so the wait asks for Alloc
// too, as each wait of the base that parks does.  A thread that waits with Div alone could
// only spin, or keep the memory of other threads while it sleeps.  So a door that dozes
// refuses its context, and the caller gives a context with the two.

#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

namespace foundation::effects {

template <class Ctx>
concept CtxMayDoze = IsCtx<Ctx> && CtxOwnsAllOf<Ctx, Effect::Div, Effect::Alloc>;

}  // namespace foundation::effects
