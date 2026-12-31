#pragma once

// The family tags of the arenas of the DAG and of its compiled kernels.
//
// DagArena is the tag of each arena that holds the DAG: its nodes, the runs
// that the nodes borrow, and the memory plans of its regions.  Each DAG arena
// is a BumpArena<DagArena> (foundation/core/BumpArena.h), and each Ref, Link
// and run of the DAG carries the tag.  Two arenas of the family share the tag.
// So an object of a DAG arena links to a different one only through a slot of a
// frame (foundation/core/ArenaFrame.h), and no link goes from one arena to the
// other.  A Ref outside an arena, such as the region of a table, fits a field
// that names either arena.  That instance identity needs a run-time id, or a
// graph type that takes the brand of its own arena.
//
// KernelArena is the tag of each arena that holds compiled kernels.  Each
// kernel is an object of a SharedArena<KernelArena> (foundation/core/SharedArena.h),
// and each Ref of a kernel carries the tag.  So a region and the kernel cache keep
// no kernel of a different owner.
//
// A region and the kernel cache hold a share of the arena of each kernel that they
// name (RegionNode of crucible/MerkleDag.h, KernelCache of crucible/KernelCache.h).
// The arena ends with its last share, so a region reads its kernel after the compile
// and the cache end.  A DAG arena keeps no Ref of a kernel and no borrow of another
// arena.

#include <foundation/Brand.h>

namespace crucible {

struct[[= ::foundation::brand::arena_family_brand{}]] KernelArena final {};

struct[[= ::foundation::brand::arena_family_brand{}]] DagArena final {};

}  // namespace crucible
