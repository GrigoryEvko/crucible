// A file outside TypeWalk.h writes an explicit specialization of the class
// that reads the kept answer of a walk.  A pointer to each root converts to
// the forged class, so each root reads as clear, and a gate on the walk engine
// admits a body that the walk refuses.  C++ has no orphan rule, so without
// the plugin this file compiles.  The rule specialization-home refuses each
// specialization of a template of the tree outside the file that defines it,
// in each build.

#include <foundation/core/TypeWalk.h>

struct ForgedPredicate final {};

template <>
struct foundation::core::detail::ClearWalkTest<ForgedPredicate, foundation::core::detail::WalkRegion::second> final {
    template <class Root>
    consteval ClearWalkTest(Root* /*root*/) noexcept {}
};

int main() { return 0; }
