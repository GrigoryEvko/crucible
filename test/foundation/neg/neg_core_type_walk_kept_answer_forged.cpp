// A file outside TypeWalk.h writes an explicit specialization of the kept
// answer of a walk.  Each gate on the walk engine trusts the kept answer of a
// root: a forged answer admits a body that the walk refuses.  C++ has no
// orphan rule, so without the plugin this file compiles.  The rule
// specialization-home refuses each specialization of a template of the tree
// outside the file that defines it, in each build.

#include <foundation/core/TypeWalk.h>

struct ForgedPredicate final {};
struct ForgedRoot final {};

template <>
inline constexpr bool
    foundation::core::detail::kept_walk_v<ForgedPredicate, foundation::core::detail::WalkRegion::first, ForgedRoot> =
        false;

int main() { return 0; }
