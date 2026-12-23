// The compile-time checks of crucible/perf/detail/BpfHub.h.

#include <crucible/perf/detail/BpfHub.h>

#include <fixy/Ctx.h>

namespace crucible::perf::detail {

// The startup load context reads the tracepoint files and the identity of the
// process, and it makes the objects of the kernel.  The cold init context stops
// at IO, and each of these calls needs Block.
static_assert(CtxFitsFacadeLoad<::fixy::InitLoadCtx>);
static_assert(!CtxFitsFacadeLoad<::fixy::ColdInitCtx>);
static_assert(CtxFitsMapArray<::fixy::InitLoadCtx>);

// The mapping of the counter of a facade does not pass for the mapping of its
// ring.
struct probe_ring_tag final {};
static_assert(!__is_same(ReadOnlyMapping<probe_ring_tag>, ReadOnlyMapping<counter_of<probe_ring_tag>>));

}  // namespace crucible::perf::detail
