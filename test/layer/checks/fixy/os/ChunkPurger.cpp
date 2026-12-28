// The compile-time checks of fixy/os/ChunkPurger.h.

#include <fixy/os/ChunkPurger.h>

#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Lift.h>

#include <type_traits>

namespace fixy::pages::detail::chunk_purger_self_test {

namespace eff = ::foundation::effects;
namespace sc = ::fixy::atom::syscall;

static_assert(CtxPurgesChunks<::fixy::BgLoadCtx> && CtxPurgesChunks<::fixy::TestRunnerCtx>);
static_assert(!CtxPurgesChunks<::fixy::HotFgCtx> && !CtxPurgesChunks<int>);

// A call can park the thread, so a context with IO alone does not purge.
static_assert(!CtxPurgesChunks<eff::Ctx<eff::Init, eff::Row<eff::Effect::Init, eff::Effect::IO>>>);

// A row names effects and no call, and the two calls of a step lift to one row.  So no context admits
// one of them alone, and no fixture can show the refusal of such a context.  If the rows become
// different, this check fails, and the purger needs that fixture.
static_assert(std::is_same_v<eff::lift_row_t<sc::per<sc::SyscallId::process_madvise>>,
                             eff::lift_row_t<sc::per<sc::SyscallId::madvise>>>);

}  // namespace fixy::pages::detail::chunk_purger_self_test
