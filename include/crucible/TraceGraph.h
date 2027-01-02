#pragma once

#include <cstdint>

#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/EpochArena.h>
#include <fixy/Refined.h>
#include <foundation/contracts/Decide.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Oracle.h>
#include <foundation/effects/Effect.h>

namespace crucible {

enum class EdgeKind : uint8_t {
    DATA_FLOW,  // a tensor the source produced and the destination consumes
    ALIAS,  // two ops naming one storage address, as a view or an in-place write
    CONTROL_FLOW,  // an ordering with no value passed along it
    SCALAR_FLOW,  // a scalar read out of a tensor and consumed as a scalar
};

// The ports and the kind of an edge in one word of 32 bits: the output of the
// source in bits 0 to 11, the input of the destination in bits 12 to 23, and
// the kind in bits 24 to 31.  A port has as many values as the port of a
// StorageSource (crucible/Types.h), because the build writes one from the other.
class EdgeLink {
    struct SrcPort final {};
    struct DstPort final {};
    struct Kind final {};

    using Word = ::fixy::PackedWord<uint32_t, ::fixy::BitField<SrcPort, 12>, ::fixy::BitField<DstPort, 12>,
                                    ::fixy::BitField<Kind, 8>>;

public:
    static constexpr uint32_t MOST_PORTS = uint32_t{1} << 12;

    // Port zero at both ends, with data flow.
    constexpr EdgeLink() noexcept = default;

    // The process ends when a port does not fit its field.  The scan of the
    // build refuses an op with more ports first (BuildRefusal).
    [[nodiscard]] static constexpr EdgeLink of(uint16_t src_port, uint16_t dst_port, EdgeKind kind) noexcept {
        return EdgeLink{Word{}
                            .with<SrcPort>(src_port)
                            .expect("the build refuses an op with more outputs than an edge names")
                            .with<DstPort>(dst_port)
                            .expect("the build refuses an op with more inputs than an edge names")
                            .with<Kind>(static_cast<uint8_t>(kind))
                            .expect("a kind fits eight bits")};
    }

    [[nodiscard]] constexpr uint16_t src_port() const noexcept { return word_.get<SrcPort>(); }
    [[nodiscard]] constexpr uint16_t dst_port() const noexcept { return word_.get<DstPort>(); }
    [[nodiscard]] constexpr EdgeKind kind() const noexcept {
        return ::fixy::enum_from<EdgeKind>(word_.get<Kind>()).expect("the one door of a link takes a named kind");
    }

    [[nodiscard]] friend constexpr bool operator==(EdgeLink, EdgeLink) noexcept = default;

private:
    constexpr explicit EdgeLink(Word word) noexcept : word_{word} {}

    Word word_{};
};

// An edge is port-level: its link selects an output of src and an input of dst.
struct Edge {
    OpIndex src;
    OpIndex dst;
    EdgeLink link{};
};

// The owner of the epoch arena of the build of a trace.  The background
// thread holds one for its build epoch, and each test or bench that builds a
// trace holds its own.  Two objects of the class share the brand of the
// arena, which no type tells apart.
class TraceScratch {
public:
    struct[[= ::foundation::brand::arena_member_brand{}]] Arena final {
        // The bytes of one build epoch: each spend of the build of a work of
        // the record path, at its largest.  The body sums the spends of the
        // build, so it stands in src/BackgroundThreadTraceBuild.cpp, after
        // the types that it sums.  Only the constructor of TraceScratch, in
        // the same file, reads it.
        [[nodiscard]] static consteval ::fixy::ByteCount epoch_budget() noexcept;

        // The bytes of the plans of one build epoch (EpochPlan of
        // foundation/alloc/EpochArena.h): one page.  The plan of a build
        // takes one graph (TraceGraphPlan below), and a test takes at most a
        // few.  The budget holds these bytes, and each unit that opens an
        // epoch of a plan reads this body.
        [[nodiscard]] static consteval ::fixy::ByteCount epoch_plan_budget() noexcept {
            return ::fixy::ByteCount{4096};
        }
    };
    using Epoch = ::foundation::alloc::Epoch<::fixy::EpochOf<Arena>>;
    using Backing = ::fixy::EpochBacking<Arena>;

    // The scratch of the budget of the tag, with first_step bytes committed
    // (mint_epoch_arena of foundation/alloc/EpochArena.h).
    explicit TraceScratch(::fixy::ArenaBlockSize first_step) noexcept;

    // The memory of such a scratch, or the refusal of the host, and the scratch of that
    // memory.  An owner that goes on after a refusal takes the memory first.
    [[nodiscard]] static ::fixy::Result<Backing, ::foundation::os::Errno>
    try_back(::fixy::ArenaBlockSize first_step) noexcept;
    explicit TraceScratch(Backing&& backing) noexcept;

    ::fixy::EpochArena<Arena> arena;
};

// A graph lives in an epoch of a TraceScratch, and its edges are runs of that
// epoch.  The class states the brand of the epoch, so it is a carrier of the
// brand: the rule brand-escape refuses a graph in a static object and in a
// member of a class that does not state the brand, and an epoch refuses a
// graph as the result of its body.
//
// The graph holds no run of the region of the build.  The build makes the arena
// of the region in the body of the epoch, and the region can end before the
// epoch does.  The region holds its ops and its slots (BuiltRegion of
// crucible/BackgroundThread.h), and op() takes the ops from its caller.
//
// The four counts are const.  build_trace_graph makes the graph in the slot of
// the plan of the epoch (TraceGraphPlan below) when the build knows each
// count, so no count changes after the build, and an assignment of a graph
// does not compile.
struct TraceGraph {
    using brand_type = ::fixy::EpochOf<TraceScratch::Arena>;

    uint32_t const num_ops = 0;

    // Sorted by source, so a walk answers which ops consume a given output.
    ::fixy::ArenaRun<Edge, brand_type> fwd_edges{};
    ::fixy::ArenaRun<uint32_t, brand_type> fwd_offsets{};  // num_ops + 1 entries

    // Sorted by destination, so a walk answers which op produced a given input.
    ::fixy::ArenaRun<Edge, brand_type> rev_edges{};
    ::fixy::ArenaRun<uint32_t, brand_type> rev_offsets{};  // num_ops + 1 entries

    uint32_t const num_edges = 0;

    uint32_t const num_slots = 0;  // count of distinct storages, not of tensors

    ContentHash content_hash{};

    // The end of the run of the metadata log that this trace read, as a count
    // of records (MetaLog::head).  The ops of the region hold a copy of that
    // run in its arena.  The owner of the log can release the run after the
    // build.
    uint64_t const max_meta_end = 0;

    // The edges whose source is op i.  The arrays are in the arena, and not
    // in this struct.  The four bodies are in src/TraceGraph.cpp, because no
    // hot path reads the edges.
    [[nodiscard]] ::fixy::View<const Edge> fwd_of(OpIndex i) const noexcept;
    [[nodiscard]] uint32_t out_degree(OpIndex i) const noexcept;

    // The edges whose destination is op i.
    [[nodiscard]] ::fixy::View<const Edge> rev_of(OpIndex i) const noexcept;
    [[nodiscard]] uint32_t in_degree(OpIndex i) const noexcept;

    // Op i of the ops of the region of the build, in trace order.  The caller
    // gives the ops, because the graph holds no run of the region.  An index at
    // or past the count of ops ends the process, and so does a run whose count
    // is not num_ops.
    [[nodiscard, gnu::pure]] const TraceEntry& op(::fixy::View<const TraceEntry> ops, OpIndex i) const noexcept {
        CRUCIBLE_PRE(ops.size() == num_ops);
        return *ops.get(checked_index_(i)).expect("the region of the build holds one entry for each op");
    }

    // The precondition refuses a graph with no ops, where the fold
    // legitimately produces a zero hash. A caller that tolerates that
    // sentinel branches on the op count first and reads the field directly.
    [[nodiscard]] ValidContentHash computed_content_hash() const noexcept {
        CRUCIBLE_PRE(::foundation::decide::is_non_zero(content_hash));
        return ::fixy::mint_refined<::fixy::non_zero>(content_hash);
    }

private:
    // The one index check every accessor above runs.  The zero-count guard
    // is not redundant with the range check: with no ops the subtraction
    // wraps to the largest uint32_t and the range check then admits every
    // index.
    [[nodiscard, gnu::pure]] uint32_t checked_index_(OpIndex i) const noexcept {
        const uint32_t n_ops = num_ops;
        CRUCIBLE_PRE(n_ops > 0u);
        CRUCIBLE_PRE(::foundation::decide::in_range<std::uint32_t>(i.raw(), 0u, n_ops - 1u));
        return i.raw();
    }

    // The offset at index of a CSR offset array.  The build gives each array
    // num_ops + 1 entries, so each index below that has an offset.
    [[nodiscard]] static uint32_t offset_(::fixy::View<const uint32_t> offsets, uint32_t index) noexcept;

    // The edges between the offsets of op index and of the op after it.
    [[nodiscard]] static ::fixy::View<const Edge>
    edges_of_(::fixy::View<const Edge> edges, ::fixy::View<const uint32_t> offsets, uint32_t index) noexcept;
};

// A Ref of a graph, with the brand of the epoch that holds it.
using TraceGraphRef = ::fixy::Ref<TraceGraph, TraceGraph::brand_type>;

// The plan of an epoch that builds one graph, and the slot of the graph that
// the body of the epoch takes (EpochPlan of foundation/alloc/EpochArena.h).
// The slot takes the first bytes of the epoch, so the graph never meets the
// end of the budget of the scratch.
using TraceGraphPlan = ::fixy::EpochPlan<TraceGraph>;
using TraceGraphSlot = ::fixy::EpochSlot<TraceGraph, TraceGraph::brand_type>;

// The counts of a trace graph that its build knows before the graph exists.
// build_trace_graph counts the edges itself.
struct TraceGraphShape {
    uint32_t num_ops = 0;
    uint32_t num_slots = 0;  // count of distinct storages, not of tensors
    uint64_t max_meta_end = 0;
};

namespace detail {

// The element at index of an array of the CSR build.  The counting sort
// computes each index below the count of the array.
template <class T>
[[nodiscard]] T& csr_element_(::fixy::View<T> elements, uint32_t index) noexcept {
    return *elements.get(index).expect("a CSR index is below the count of its array");
}

}  // namespace detail

// The graph of a build, or the refusal of a run of the graph: past the budget of its
// scratch, or by a host that refuses the commit of the run.
using TraceGraphBuild = ::fixy::Result<TraceGraphRef, ::fixy::EpochFull>;

// Makes the graph in its slot with the counts of the shape and the count of
// the edges, and builds both adjacency arrays in the epoch with a counting
// sort, linear in ops plus edges.  The source and the destination of each edge
// are below num_ops.  A refused array gives its EpochFull, and no caller gets the
// graph, which stays in the epoch until it ends: with no runs, or with its four
// runs when the host or the budget refuses a cursor of the sort.  The build stage
// keeps the Ref of the graph for the length of the epoch.  The body is in
// src/TraceGraph.cpp, so a unit that includes this header compiles no part of the
// build.
[[nodiscard]] TraceGraphBuild build_trace_graph(::foundation::effects::Alloc a,
                                                TraceScratch::Epoch& epoch CRUCIBLE_LIFETIMEBOUND, TraceGraphSlot slot,
                                                TraceGraphShape shape, ::fixy::View<const Edge> edges);

// The graph is in the epoch, and an epoch lives only in the frame of
// with_epoch.  This twin refuses a temporary epoch.
void build_trace_graph(::foundation::effects::Alloc, TraceScratch::Epoch&&, TraceGraphSlot, TraceGraphShape,
                       ::fixy::View<const Edge>) =
    delete("a temporary epoch releases the graph at the end of the statement. Use the epoch that with_epoch gives");

}  // namespace crucible
