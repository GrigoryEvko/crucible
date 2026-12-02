// A function that fills a named snapshot and returns it by value does not
// compile, because the return moves the snapshot.  A snapshot holds each of
// its tables in place, so a move copies each byte of the capacity.

#include <crucible/topology/Discovery.h>

#include <fixy/Ctx.h>

namespace {

[[maybe_unused]] crucible::topology::DefaultDiscoverySnapshot filled_snapshot(::fixy::ColdInitCtx const& ctx) {
    auto snapshot = crucible::topology::mint_discovery_snapshot(ctx);
    static_cast<void>(snapshot.add_node(crucible::topology::DiscoveryNodeFact{}));
    return snapshot;
}

}  // namespace
