// Negative compile test.  This file must fail to compile.
//
// The kind of a node names its class, and only the constructors of TraceNode write it
// (crucible/MerkleDag.h).  A region with the kind of a branch would come out of as_branch
// as a BranchNode, and each read of it would read the fields of another class.

#include <crucible/MerkleDag.h>

#include <cstddef>

int main() {
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, std::size_t>{4096});
    ::foundation::core::with_arena_frame(arena, [](auto& frame) noexcept -> void {
        const auto region =
            crucible::mint_dag_node<crucible::RegionNode>(::foundation::effects::testing::test().alloc, frame);
        region->kind = crucible::TraceNodeKind::BRANCH;
    });
    return 0;
}
