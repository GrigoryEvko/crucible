// The compile-time checks of crucible/warden/ThreadFolder.h.

#include <crucible/warden/ThreadFolder.h>

#include <fixy/Ctx.h>

#include <type_traits>

namespace crucible::warden {

// Only a context of a test names a planted folder.
static_assert(CtxFitsPlantedThreads<::fixy::TestRunnerCtx>);
static_assert(!CtxFitsPlantedThreads<::fixy::InitLoadCtx> && !CtxFitsPlantedThreads<::fixy::ColdInitCtx>
              && !CtxFitsPlantedThreads<::fixy::BgLoadCtx> && !CtxFitsPlantedThreads<::fixy::HotFgCtx>
              && !CtxFitsPlantedThreads<int>);

// Each folder names who writes it, so there is no default one.  A bare path is no folder of
// threads: neg_preemption_counter_opens_bare_path proves that.
static_assert(!std::is_default_constructible_v<ThreadFolder>);

}  // namespace crucible::warden
