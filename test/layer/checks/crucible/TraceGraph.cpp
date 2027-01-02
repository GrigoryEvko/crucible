// The compile-time checks of crucible/TraceGraph.h.

#include <crucible/TraceGraph.h>

#include <crucible/IterationDetector.h>
#include <crucible/MetaLog.h>
#include <crucible/ValidatedOp.h>

namespace crucible {

static_assert(sizeof(Edge) == 12, "Edge must be 12 bytes");
CRUCIBLE_ASSERT_TRIVIALLY_RELOCATABLE(Edge);

// A link holds each port that a source names, at both ends, and each part reads back.
static_assert(EdgeLink::MOST_PORTS == StorageSource::MOST_PORTS);
inline constexpr EdgeLink kLastLink = EdgeLink::of(EdgeLink::MOST_PORTS - 1, 7, EdgeKind::SCALAR_FLOW);
static_assert(kLastLink.src_port() == EdgeLink::MOST_PORTS - 1 && kLastLink.dst_port() == 7
              && kLastLink.kind() == EdgeKind::SCALAR_FLOW);
static_assert(EdgeLink::of(7, EdgeLink::MOST_PORTS - 1, EdgeKind::ALIAS).dst_port() == EdgeLink::MOST_PORTS - 1);
static_assert(EdgeLink{} == EdgeLink::of(0, 0, EdgeKind::DATA_FLOW)
              && !(EdgeLink::of(1, 0, EdgeKind::DATA_FLOW) == EdgeLink::of(0, 1, EdgeKind::DATA_FLOW)));

// A source names each op of an iteration and each record of the largest log, so the build of a
// work of the record path meets no refusal of the two.
static_assert(IterationDetector::MAX_PERIOD < StorageSource::MOST_OPS);
static_assert(StorageSource::MOST_EXTERNALS == MetaLog::MAX_CAPACITY);
static_assert(kMaxOpInputs == StorageSource::MOST_PORTS && kMaxOpOutputs == StorageSource::MOST_PORTS);

// A graph holds only runs of its epoch.  An epoch keeps no run of a DAG arena,
// because the body of the epoch can end that arena first.
static_assert(::foundation::core::ArenaKeeps<TraceGraph, TraceGraph::brand_type>);
static_assert(!::foundation::core::ArenaKeeps<::fixy::ArenaRun<TraceEntry const, DagArena>, TraceGraph::brand_type>);
static_assert(!::foundation::core::ArenaKeeps<TraceGraph, DagArena>);

}  // namespace crucible
