// The compile-time checks of fixy/os/LocalMemoryPolicy.h: the contexts that can give a thread the policy.

#include <fixy/os/LocalMemoryPolicy.h>

#include <fixy/Ctx.h>

namespace fixy::thread::local_memory_policy_checks {

// The join registers the hook of a fork, so it takes a context of the start.  A context of a running thread and one of the
// hot path do not fit.
static_assert(CtxChangesMemoryPolicy<InitLoadCtx>);
static_assert(!CtxChangesMemoryPolicy<BgLoadCtx> && !CtxChangesMemoryPolicy<HotFgCtx>);

// The answer of a thread that never joined is the zero word, which a new thread has.
static_assert(static_cast<unsigned>(MemoryPolicyAnswer::not_joined) == 0U);

}  // namespace fixy::thread::local_memory_policy_checks
