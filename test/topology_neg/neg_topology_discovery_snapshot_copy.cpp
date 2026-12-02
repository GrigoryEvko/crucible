// A copy of a discovery snapshot does not compile.  A snapshot holds each of
// its tables in place, so a copy copies each byte of the capacity.

#include <crucible/topology/Discovery.h>

#include <fixy/Ctx.h>

namespace {

[[maybe_unused]] bool copies(::fixy::ColdInitCtx const& ctx) {
    auto const snapshot = crucible::topology::mint_discovery_snapshot(ctx);
    auto const copy = snapshot;
    return copy.node_count() == 0;
}

}  // namespace
