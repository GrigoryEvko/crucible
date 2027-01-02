// The bodies of the trace build of crucible/BackgroundThread.h: the scratch
// buffers of the build, the columns of the held ops (PendingOps::try_gather),
// build_trace_ and build_trace_columns_.  The build stage of the pipeline calls
// try_gather and build_trace_ for each work item.
//
// The trace build is a unit of its own, so its compile runs beside the
// compile of the pipeline unit src/BackgroundThread.cpp.

#include <crucible/BackgroundThread.h>

#include <crucible/CKernel.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceGraph.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <foundation/alloc/Demand.h>

#include "EntryFacts.h"
#include "TraceBuildMap.h"

#include <cstddef>
#include <utility>

namespace crucible {

namespace {

// The counts of one op that cut the runs of its region: the scalar slots that
// its entry holds, its inputs and its outputs, at positions 0, 1 and 2.
using OpCounts = ::fixy::Record<::fixy::ElementCount, ::fixy::ElementCount, ::fixy::ElementCount>;

// The shapes of the runs of a region.  The scalars take the scalar slots.  The
// metadata, the sources and the slot ids take the inputs and then the outputs.
using ScalarPartShape = ::foundation::core::PartShape<0>;
using TensorPartShape = ::foundation::core::PartShape<1, 2>;

// The shape of each run that the fill cuts, in the order of the runs of the
// partition: the scalars, the metadata, the sources and the slot ids.
using RegionRunShapes = ::foundation::core::RunShapes<0, 1, 1, 1>;

// The plan of the partition of a work, as build_trace_columns_ mints it.  The
// brand of the scope of the rows changes no word of a row, so the tag of the
// scratch stands in for it, and build_trace_columns_ checks that its plan has
// the words of a row of this one.
using BuildPlan =
    ::foundation::core::PartitionPlan<TraceScratch::Arena, OpCounts::size(), ScalarPartShape, TensorPartShape>;

// An op whose nest is open, for the rule of the same storage of the fill.
struct NestMark {
    uint32_t op = 0;
    OpDepth depth{};
};

// The refusal of a build for a refused run of its scratch: the host gave no memory for
// the run, or the run passes the budget of the scratch.
[[nodiscard]] BackgroundThread::BuildRefusal refusal_of_scratch_(TraceScratch::Epoch const& scratch) noexcept {
    return scratch.commit_refusal().is_some() ? BackgroundThread::BuildRefusal::NoMemory
                                              : BackgroundThread::BuildRefusal::ScratchFull;
}

// The refusal of a build for a refusal of the plan of its partition.  A plan
// that does not fit in a View is a count of the scan that no run holds.
[[nodiscard]] BackgroundThread::BuildRefusal build_refusal_of_(::foundation::core::PartitionRefusal refusal,
                                                               TraceScratch::Epoch const& scratch) noexcept {
    switch (refusal) {
        case ::foundation::core::PartitionRefusal::RowsPastTheView:
            return BackgroundThread::BuildRefusal::RunCountMismatch;
        case ::foundation::core::PartitionRefusal::ScratchFull:
            return refusal_of_scratch_(scratch);
        default:
            ::fixy::unreachable();
    }
}

}  // namespace

// The bytes of one build epoch: the sum of each spend of a build of a work of
// the record path, at its largest.  The detect stage cuts a work of at most
// IterationDetector::MAX_PERIOD ops.  Each spend of a count of tensors comes
// after the build finds the run of the metadata of the work in the log
// (mint_published_run), so the tensors of a work are at most the records of the
// largest log, MetaLog::MAX_CAPACITY.  So a work that the record path gives
// meets no spend past the budget.  Complexity: compile time only.
consteval ::fixy::ByteCount TraceScratch::Arena::epoch_budget() noexcept {
    constexpr std::size_t ops = IterationDetector::MAX_PERIOD;
    constexpr std::size_t tensors = MetaLog::MAX_CAPACITY;
    // build_trace_columns_: the plan of the partition and the local edges.
    std::size_t const plan = ::fixy::epoch_run_bytes<std::size_t>(::fixy::strict_mul(ops, BuildPlan::row_words));
    std::size_t const local_edges = ::fixy::epoch_run_bytes<Edge>(tensors);
    // fill_region_runs_: the slots and the nest marks.
    std::size_t const slots = ::fixy::epoch_run_bytes<BackgroundThread::SlotInfo>(tensors);
    std::size_t const nest = ::fixy::epoch_run_bytes<NestMark>(ops);
    // The plans of the epoch, which hold the slot of the graph
    // (TraceGraphPlan), and for each of the two directions of
    // build_trace_graph of src/TraceGraph.cpp its edges, its offsets and its
    // cursors.
    std::size_t const graph = Arena::epoch_plan_budget().raw();
    std::size_t const direction = ::fixy::strict_add(
        ::fixy::strict_add(::fixy::epoch_run_bytes<Edge>(tensors),
                           ::fixy::epoch_run_bytes<uint32_t>(::fixy::strict_add(ops, std::size_t{1}))),
        ::fixy::epoch_run_bytes<uint32_t>(ops));
    std::size_t total = ::fixy::strict_add(plan, local_edges);
    total = ::fixy::strict_add(total, ::fixy::strict_add(slots, nest));
    total = ::fixy::strict_add(total, ::fixy::strict_add(graph, ::fixy::strict_mul(std::size_t{2}, direction)));
    return ::fixy::ByteCount{total};
}

::foundation::alloc::PartBound BackgroundThread::bound_build_scratch_() noexcept {
    static constexpr ::foundation::alloc::PartBound bound =
        ::foundation::alloc::bound_part<::fixy::EpochArena<TraceScratch::Arena>>();
    return bound;
}

TraceScratch::TraceScratch(::fixy::ArenaBlockSize first_step) noexcept
    : arena{::fixy::mint_epoch_arena<Arena>(first_step)} {}

::fixy::Result<TraceScratch::Backing, ::foundation::os::Errno>
TraceScratch::try_back(::fixy::ArenaBlockSize first_step) noexcept {
    return ::fixy::try_back_epoch_arena<Arena>(first_step);
}

TraceScratch::TraceScratch(Backing&& backing) noexcept : arena{::fixy::mint_epoch_arena(std::move(backing))} {}

// Each init reads the ops through a reference to const, and the end of a run
// drops the chunks whose rows stand in the result.  A run has the rows of one
// chunk, but the first row can lie inside a chunk, so the rows of a run lie in at
// most two chunks.  The scalars of the tails of a run can lie in more.  A drop
// keeps a chunk with free places after its last row, so the last chunk of each
// queue ends at the clear.
::fixy::Result<GatheredOps, ::fixy::AllocError> PendingOps::try_gather(::foundation::effects::Alloc alloc) noexcept {
    ::fixy::Result<GatheredOps, ::fixy::AllocError> gathered = try_fill_columns_(alloc);
    clear();
    return gathered;
}

::fixy::Result<GatheredOps, ::fixy::AllocError>
PendingOps::try_fill_columns_(::foundation::effects::Alloc alloc) noexcept {
    PendingOps const& held = *this;
    const uint64_t first = ops_.first();
    const uint64_t first_tail = tails_.first();
    CRUCIBLE_TRY(
        columns,
        ::fixy::try_mint_heap_columns_in_runs<CHUNK_ROWS>(
            alloc, ::fixy::ElementCount{ops_.size()},
            [&ops = ops_, first](size_t end) noexcept { ops.drop_before(first + end); },
            [&held, first](size_t index) noexcept -> TraceRing::Entry { return held.ops_.read<ENTRY>(first + index); },
            [&held, first](size_t index) noexcept -> MetaIndex {
                return held.ops_.read<RECORDS>(first + index).meta_start();
            },
            [&held, first](size_t index) noexcept -> ScopeHash { return held.ops_.read<SCOPE_HASH>(first + index); },
            [&held, first](size_t index) noexcept -> CallsiteHash {
                return held.ops_.read<CALLSITE_HASH>(first + index);
            },
            [&held, first](size_t index) noexcept -> OpDepth { return held.ops_.read<DEPTH>(first + index); },
            [&held, first, first_tail](size_t index) noexcept -> OpTail {
                const HeldTail tail = held.ops_.read<TAIL>(first + index);
                if (!tail.has_tail()) return OpTail{};
                return OpTail::at(count_tails_between(tail_ordinal_of(first_tail), tail.ordinal()));
            }));
    CRUCIBLE_TRY(
        tails,
        ::fixy::try_mint_heap_columns_in_runs<CHUNK_ROWS>(
            alloc, ::fixy::ElementCount{tails_.size()},
            [&ops = *this, first_tail](size_t end) noexcept { ops.drop_tails_before_(first_tail + end); },
            [&held, first_tail](size_t index) noexcept -> ScalarTail { return held.read_tail_(first_tail + index); }));
    return GatheredOps{.ops = std::move(columns), .tails = std::move(tails)};
}

::fixy::Result<::fixy::Unit, ::fixy::AllocError>
BackgroundThread::TraceBuildState::start_map(::foundation::effects::Alloc a) noexcept {
    map_refusal_ = ::fixy::none;
    if (scratch_map_.size() == 0) [[unlikely]] {
        CRUCIBLE_TRY(_, grow_map(a));
    }
    map_entries_ = 0;
    // Each fresh slot holds the generation zero, so no build has it.
    ++map_gen_;
    if (map_gen_ == 0) [[unlikely]] {
        // Generation wrapped, so stale slots would read as current.
        scratch_map_.fill(PtrSlot{});
        map_gen_ = 1;
    }
    return ::fixy::Unit{};
}

CRUCIBLE_COLD ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
BackgroundThread::TraceBuildState::grow_map(::foundation::effects::Alloc a) noexcept {
    for (::fixy::AllocError const refused : map_refusal_)
        return ::fixy::err(refused);
    const uint64_t slots = ::fixy::max(uint64_t{MIN_PTR_MAP_CAP}, uint64_t{scratch_map_.size()} * 2);
    CRUCIBLE_FATAL_INVARIANT(slots <= MAX_PTR_MAP_CAP);
    CRUCIBLE_TRY(larger, ::fixy::try_mint_masked_array<PtrSlot>(
                             a, ::fixy::MaskedCount::check(slots).expect("two times a power of two is a power of two"))
                             .map_err([&refusal = map_refusal_](::fixy::AllocError refused) noexcept {
                                 refusal = ::fixy::some(refused);
                                 return refused;
                             }));
    decltype(scratch_map_) grown{};
    grown.replace(std::move(larger));
    for (uint64_t position = 0; position < scratch_map_.size(); ++position) {
        const PtrSlot held = scratch_map_.read_masked(position);
        if (held.gen != map_gen_) continue;
        uint64_t probe = hash_ptr(held.key);
        while (grown.read_masked(probe).gen == map_gen_)
            ++probe;
        grown.write_masked(probe, held);
    }
    scratch_map_.replace(grown.take());
    return ::fixy::Unit{};
}

BackgroundThread::TraceBuild BackgroundThread::build_trace_(TraceBuildState& state, MetaLogConsumerView meta_log,
                                                            ::foundation::effects::Alloc a,
                                                            ::foundation::effects::Block block,
                                                            TraceScratch::Epoch& scratch, TraceGraphSlot graph_slot,
                                                            TraceOpView ops, ::fixy::View<const ScalarTail> tails,
                                                            FoldableNumericsHash numerics, CopyNotice copied) noexcept {
    // The six columns take the brand of one scope over the rows of the ops.
    // The owner of the view gave each column the count of the ops, so a row
    // of the scope reads each column with no check.  The slot of the graph
    // goes to the body as an argument, so the body captures no writer of it.
    return ::fixy::with_rows(
        ops,
        [&state, meta_log, a, block, &scratch, tails, numerics, copied](auto rows,
                                                                        TraceGraphSlot slot) noexcept -> TraceBuild {
            return build_trace_columns_(
                state, meta_log, a, block, scratch, std::move(slot), rows.column(::fixy::index<0>()),
                rows.column(::fixy::index<1>()), rows.column(::fixy::index<2>()), rows.column(::fixy::index<3>()),
                rows.column(::fixy::index<4>()), rows.column(::fixy::index<5>()), tails, numerics, copied);
        },
        std::move(graph_slot));
}

template <class TraceColumn, class MetaColumn, class ScopeColumn, class CallsiteColumn, class DepthColumn,
          class TailColumn>
BackgroundThread::TraceBuild BackgroundThread::build_trace_columns_(
    TraceBuildState& state, MetaLogConsumerView meta_log, ::foundation::effects::Alloc a,
    ::foundation::effects::Block block, TraceScratch::Epoch& scratch, TraceGraphSlot graph_slot, TraceColumn trace_data,
    MetaColumn meta_data, ScopeColumn scope_data, CallsiteColumn callsite_data, DepthColumn depth_data,
    TailColumn tail_data, ::fixy::View<const ScalarTail> tails, FoldableNumericsHash numerics,
    CopyNotice copied) noexcept {
    // An op index has 32 bits, so a trace of more than 0xFFFFFFFF ops ends
    // the process here.  The count is a fact of the trace, not of the scope.
    const uint32_t count = ::fixy::narrow<uint32_t>(trace_data.size()).expect("the ops of a trace fit an op index");
    // A source names each op of the trace, so the fill makes no word of an op
    // past the last one that a source names.
    if (count > StorageSource::MOST_OPS) [[unlikely]]
        return ::fixy::err(BuildRefusal::OpsPastTheSources);

    // Scan for totals and for metadata-log overflow.  A metadata index is a
    // count of records with 64 bits, and the arithmetic on it keeps 64 bits.
    // An overflow is rare, so the full scan costs nothing.
    //
    // The metadata of each op must start where the metadata of the last op
    // with metadata ends.  Then the metadata of the ops is one run in the
    // order of the ops, the end of the last op is the largest end, and the
    // fill cuts the copied run into the windows of the ops in their order.
    //
    // The scan is the counter of the plan of the region: the mint of the plan
    // calls it one time for each op, in the order of the ops, and keeps the
    // counts that cut the runs of the op (OpCounts above) in the same pass.
    uint64_t max_meta_end = 0;
    MetaIndex first_meta = MetaIndex::none();
    uint32_t total_inputs = 0;
    uint32_t total_outputs = 0;
    uint32_t total_scalars = 0;
    bool has_overflow = false;
    bool has_meta_out_of_order = false;
    bool has_entry_past_the_ladder = false;
    const auto scan_op = [trace_data, meta_data, &max_meta_end, &first_meta, &total_inputs, &total_outputs,
                          &total_scalars, &has_overflow, &has_meta_out_of_order,
                          &has_entry_past_the_ladder](auto index) noexcept {
        MetaIndex ms = meta_data.at(index);
        const TraceRing::Entry& re = trace_data.at(index);
        // An overflow is an op that has tensors and no metadata index.
        has_overflow |= !ms.is_valid() && (re.num_inputs + re.num_outputs) > 0;
        // The trust ladder refuses each of these two shapes for each entry of
        // the record path (entry_is_well_formed of crucible/ValidatedOp.h).
        // A raw entry of the ring, a test or a trace file skips the ladder, so
        // the scan refuses them too.  The fill then reads the data slots of
        // each op (scalar_kinds of TraceRing.h), and writes the position of
        // each input and each output in the port of a source and of an edge.
        has_entry_past_the_ladder |=
            re.data_slots().is_none() || re.num_inputs > kMaxOpInputs || re.num_outputs > kMaxOpOutputs;
        if (ms.is_valid()) {
            if (!first_meta.is_valid()) {
                first_meta = ms;
                max_meta_end = ms.raw();
            }
            has_meta_out_of_order |= ms.raw() != max_meta_end;
            max_meta_end = ms.raw() + re.num_inputs + re.num_outputs;
        }
        total_inputs += re.num_inputs;
        total_outputs += re.num_outputs;
        // The raw count.  The op takes the scalar slots that its entry holds,
        // at most kScalarSlots, so a raw entry with more scalars refuses the
        // build at the partition of the fill (RunCountMismatch).  The trust
        // ladder holds the count at most kScalarSlots for each entry of the
        // record path.
        total_scalars += re.num_scalar_args;
        return OpCounts{::fixy::ElementCount{::fixy::min(uint32_t{re.num_scalar_args}, kScalarSlots)},
                        ::fixy::ElementCount{re.num_inputs}, ::fixy::ElementCount{re.num_outputs}};
    };
    // The plan holds a few words for each op, so it fits a View for each count
    // of an op index, and the run of the plan can pass the budget of the
    // scratch.  Each refusal of the mint keeps its kind (build_refusal_of_).
    auto planned =
        ::foundation::core::mint_partition_plan<ScalarPartShape, TensorPartShape>(trace_data, scan_op, a, scratch);
    if (planned.is_err()) [[unlikely]] {
        return ::fixy::err(build_refusal_of_(planned.err().expect("the test above found the refusal"), scratch));
    }
    auto plan = std::move(planned).expect("the test above found the plan");
    // The budget of the scratch counts the words of a row of BuildPlan.
    static_assert(decltype(plan)::row_words == BuildPlan::row_words,
                  "the budget of the build epoch counts the words of a row of the plan of the partition");
    if (has_overflow) {
        return ::fixy::err(BuildRefusal::MetaLogOverflow);
    }
    if (has_meta_out_of_order) {
        return ::fixy::err(BuildRefusal::MetaOutOfOrder);
    }
    if (has_entry_past_the_ladder) {
        return ::fixy::err(BuildRefusal::EntryPastTheLadder);
    }

    // The data scalars of the tails of the ops.  The detect stage and the
    // loader of a trace name each tail of tails at most one time, and only a
    // tail that tails holds, so each index reads a tail.  O(count).
    uint32_t total_tail_scalars = 0;
    for (const auto index : trace_data.indices()) {
        for (const uint32_t tail : tail_data.at(index).index()) {
            total_tail_scalars += tails.get(tail).expect("the column names a tail of the ops")->size();
        }
    }

    // The ops keep their tensor metadata in a run of the region, beside
    // their other runs.  A published region lives as long as its memory.
    // Activation, the region cache and the store read its ops after the
    // publish stage releases this run of the metadata log.  The foreground
    // then writes new records over the run.  The build copies the run, and
    // no op points into the log.  Each read below reads the copy.
    //
    // The tail stays at or before the first record of a work until the
    // release of that work.  The mint checks that the log holds the run: the
    // producer published each record, and the consumer released none.  So
    // the run is at most CAPACITY records, and its count fits 32 bits.
    PublishedRun meta_records = PublishedRun::empty();
    if (first_meta.is_valid()) {
        CRUCIBLE_LET_ELSE(run, mint_published_run(meta_log, first_meta, MetaIndex{max_meta_end}),
                          ::fixy::err(BuildRefusal::MetaRunNotPublished));
        meta_records = run;
    }
    const uint32_t total_metas = meta_records.count();

    // The slots of this call: one slot at most for each input and each
    // output, because each new slot comes from one.  So each storage of the
    // trace gets a slot, and no storage keeps the slot id of no slot.
    const uint32_t slot_cap = total_inputs + total_outputs;

    // The arena of the region holds each part of the region in its first
    // block: the bytes of each run, and at most the alignment of its element
    // for the bump of its first element.  publish_region makes the
    // RegionNode and the MemoryPlan of the region in the same arena, so the
    // block holds the most bytes of each make too, with the entry of the slot
    // of the kernel (most_bytes_of_make of BumpArena.h).  The bytes that do
    // not depend on the counts are a constant above zero, so the block is
    // too.  BuiltRegion::most_arena_bytes counts the same bytes, so a run that
    // comes here goes there too.
    constexpr ::fixy::ArenaBlockSize kRegionFixedBytes{
        ::fixy::Quantity<::fixy::unit::Byte, size_t>{BuiltRegion::FIXED_BYTES}};
    // Each count is a uint32_t and each element holds less than 2^32 bytes, so
    // each run and the sum of the runs fit in 64 bits.
    auto const run_of = [](uint32_t elements, size_t element_bytes) noexcept {
        return ::fixy::bytes_of(::fixy::ElementCount{elements}, ::fixy::ByteCount{element_bytes})
            .expect("a run of a uint32_t count of elements fits in 64 bits");
    };
    auto const plus_run = [](::fixy::ByteCount bytes, ::fixy::ByteCount run) noexcept {
        return ::fixy::checked_add(bytes, run).expect("the runs of a region fit in 64 bits");
    };
    // The fill makes the ops and copies the records of the log first.  It tells the notice after
    // each part of the copy, and the program uses the segments of these parts again.  So only
    // these two runs get their memory at the take of the block, with huge pages.  The other runs
    // get theirs at their first write, when the log has its room back.
    const ::fixy::ByteCount first_bytes =
        plus_run(run_of(count, sizeof(TraceEntry)), run_of(total_metas, sizeof(TensorMeta)));
    ::fixy::ByteCount run_bytes = plus_run(first_bytes, run_of(total_scalars, sizeof(int64_t)));
    run_bytes = plus_run(run_bytes, run_of(total_inputs, sizeof(StorageSource)));
    run_bytes = plus_run(run_bytes, run_of(total_outputs, sizeof(StorageSource)));
    run_bytes = plus_run(run_bytes, run_of(total_inputs, sizeof(SlotId)));
    run_bytes = plus_run(run_bytes, run_of(total_outputs, sizeof(SlotId)));
    run_bytes = plus_run(run_bytes, run_of(slot_cap, sizeof(TensorSlot)));
    run_bytes = plus_run(run_bytes, run_of(total_tail_scalars, sizeof(ScalarTailSlot)));
    //
    // The arena takes its block here, before the build writes a run.  So each later make of
    // the region finds its bytes, and a heap with no memory refuses the work at one place.
    CRUCIBLE_LET_ELSE(empty_arena,
                      ::fixy::try_mint_box_built<::fixy::BumpArena<DagArena>>(
                          a, [arena_block = kRegionFixedBytes.plus(
                                  run_bytes)]() noexcept { return ::fixy::mint_bump_arena<DagArena>(arena_block); }),
                      ::fixy::err(BuildRefusal::NoMemory));
    auto [region_block, region_arena] =
        ::fixy::with_mut(std::move(empty_arena), [a, block, first_bytes](::fixy::BumpArena<DagArena>& arena) noexcept {
            return arena.try_take_block(a, block, first_bytes);
        });
    if (region_block.is_err()) return ::fixy::err(BuildRefusal::NoMemory);

    // The edges of the build are a run of the scratch arena, which ends with
    // its epoch.  Each input and each output adds at most one edge, and
    // num_edges bounds every read of the edges.
    CRUCIBLE_LET_ELSE(local_edges_run, scratch.array(a, total_inputs + total_outputs, Edge{}),
                      ::fixy::err(refusal_of_scratch_(scratch)));
    // A plain View of an arena run: the View carries no brand of its arena.
    const ::fixy::View<Edge> local_edges = local_edges_run.view();

    // A frame on the arena of the region makes each run of the region, and
    // seals the runs with the arena into the parcel of the region.  The Box
    // moves into the parcel, and a move of a Box moves no byte of the arena.
    const RegionTotals totals{.count = count,
                              .meta_records = meta_records,
                              .total_scalars = total_scalars,
                              .total_inputs = total_inputs,
                              .total_outputs = total_outputs,
                              .slot_cap = slot_cap,
                              .total_tail_scalars = total_tail_scalars,
                              .numerics = numerics};
    RegionFill fill{};
    BuiltRegion::Parcel parcel = ::foundation::core::mint_arena_parcel(
        std::move(region_arena), [&state, meta_log, a, &scratch, trace_data, scope_data, callsite_data, depth_data,
                                  tail_data, tails, totals, &plan, local_edges, &fill, copied](auto& frame) noexcept {
            return fill_region_runs_(frame, state, meta_log, a, scratch, trace_data, scope_data, callsite_data,
                                     depth_data, tail_data, tails, totals, plan, local_edges, fill, copied);
        });

    // A refused fill sealed the runs that it made, and the parcel ends here
    // with its arena.  Else the fill wrote each edge through the element door
    // of the scratch, so the prefix of the count of the edges holds each edge
    // of the build.
    return fill.refusal.match(
        [](BuildRefusal refused) noexcept { return TraceBuild{::fixy::err(refused)}; },
        [&a, &scratch, &graph_slot, count, max_meta_end, numerics, &fill, local_edges, &parcel] noexcept {
            CRUCIBLE_LET_ELSE(
                graph,
                build_trace_graph(
                    a, scratch, std::move(graph_slot),
                    TraceGraphShape{.num_ops = count, .num_slots = fill.num_slots, .max_meta_end = max_meta_end},
                    local_edges.prefix_up_to(fill.num_edges)),
                TraceBuild{::fixy::err(refusal_of_scratch_(scratch))});
            graph->content_hash = fill.content_hash;
            return TraceBuild{BuiltTrace{.graph = graph,
                                         .region = BuiltRegion::Parts{.parcel = std::move(parcel),
                                                                      .content_hash = graph->content_hash,
                                                                      .numerics = numerics,
                                                                      .slot_keys = fill.slot_keys}}};
        });
}

template <class Fresh, class TraceColumn, class ScopeColumn, class CallsiteColumn, class DepthColumn, class TailColumn,
          class Plan>
BuiltRegion::Seal<Fresh> BackgroundThread::fill_region_runs_(
    DagFrame<Fresh>& frame, TraceBuildState& state, MetaLogConsumerView meta_log, ::foundation::effects::Alloc a,
    TraceScratch::Epoch& scratch, TraceColumn trace_data, ScopeColumn scope_data, CallsiteColumn callsite_data,
    DepthColumn depth_data, TailColumn tail_data, ::fixy::View<const ScalarTail> tails, RegionTotals totals,
    Plan const& plan, ::fixy::View<Edge> local_edges, RegionFill& fill, CopyNotice copied) noexcept {
    const uint32_t count = totals.count;
    const uint32_t total_metas = totals.meta_records.count();
    const uint32_t total_scalars = totals.total_scalars;
    const uint32_t total_inputs = totals.total_inputs;
    const uint32_t total_outputs = totals.total_outputs;
    const uint32_t slot_cap = totals.slot_cap;
    const FoldableNumericsHash numerics = totals.numerics;

    // The ops of the region, one for each entry of the trace.  The run of the
    // ops takes the brand of the scope, so one index of an op gives the
    // holder of the op with no check.  Each run of the region is a run of the
    // frame, which the seal at the end takes.  The fill below writes the
    // fields of an op through its holder, and stores the arrays of the op
    // through the frame.
    auto op_frame_run = make_op_run(a, frame, count);
    const auto op_data = op_frame_run.parallel(trace_data).expect("the op run holds one op for each entry");

    // The run of the records of the ops takes no fill: the copy from the log
    // writes each record one time, through the lease of the run.  This is the last read of the
    // log.  The copy of a large work takes some tens of milliseconds, and the program records all
    // that time.  So the copy tells each part of the records that it is through with, and the
    // program uses their memory again.
    auto meta_frame_run = frame.template write_array<TensorMeta>(
        a, ::fixy::ElementCount{total_metas},
        [meta_log, records = totals.meta_records, copied](::fixy::ArenaWriteLease<TensorMeta>& lease) noexcept {
            meta_log->copy_run(records, lease,
                               [&copied](MetaIndex position) noexcept { copied.tell_copied(BuildStage{}, position); });
        });
    copied.tell(BuildStage{});

    // The other runs of the ops: the scalars, and the sources and the slot ids
    // of the inputs and then the outputs of each op.
    auto scalar_frame_run = frame.array(a, total_scalars, int64_t{0});
    auto source_frame_run = frame.array(a, total_inputs + total_outputs, StorageSource{});
    auto slot_frame_run = frame.array(a, total_inputs + total_outputs, SlotId{});
    // The tails of the ops, each op with a tail in its window of the run, in
    // the order of the ops.  The fill cuts the windows with one cursor.
    auto tail_frame_run = frame.array(a, totals.total_tail_scalars, ScalarTailSlot{});
    uint32_t tail_cursor = 0;

    // Each op takes its windows of each run in the order of the ops: its
    // scalars, and its metadata, its sources and its slots, of the inputs and
    // then of the outputs.  The plan of the scan holds the counts and the
    // starts of each op, and the partition of the four runs by the plan gives
    // the windows of an op by its index, with no check.  The scan proved the
    // order of the metadata.  An op takes the scalar slots that its entry
    // holds, at most kScalarSlots, so a raw entry with more scalars than its
    // slots, or a total of the scan that wrapped, gives a run that does not
    // hold the total of its shape.  The fill then seals the runs at once and
    // refuses the region, and so does a refused run of the scratch, past its
    // budget or with no page of the host, and a pointer map that gets no memory.
    const auto refuse_fill = [&fill, &frame, a, &op_frame_run, &meta_frame_run, &scalar_frame_run, &source_frame_run,
                              &slot_frame_run, &tail_frame_run](BuildRefusal refusal) noexcept {
        fill.refusal = ::fixy::Option<BuildRefusal>::some(refusal);
        return frame.seal(op_frame_run, meta_frame_run, scalar_frame_run, source_frame_run, slot_frame_run,
                          frame.array(a, size_t{0}, TensorSlot{}), tail_frame_run);
    };
    CRUCIBLE_LET_ELSE(partition,
                      ::foundation::core::mint_frame_partition<RegionRunShapes>(plan, scalar_frame_run, meta_frame_run,
                                                                                source_frame_run, slot_frame_run),
                      refuse_fill(BuildRefusal::RunCountMismatch));

    if (state.start_map(a).is_err()) [[unlikely]]
        return refuse_fill(BuildRefusal::NoMemory);

    // The slots of the build are a run of the scratch arena, which ends with
    // its epoch.  The run of the slots is exactly the slot_cap slots of this
    // call, so a slot id below slot_cap reads its slot with the one compare
    // of the run.  The edges of the build go into local_edges.
    CRUCIBLE_LET_ELSE(local_slots_run, scratch.array(a, slot_cap, SlotInfo{}),
                      refuse_fill(refusal_of_scratch_(scratch)));
    // A plain View of an arena run: the View carries no brand of its arena.
    const ::fixy::View<SlotInfo> local_slots = local_slots_run.view();
    uint32_t next_slot_raw = 0;
    // The number of the next external storage (ExternalStorage of
    // crucible/Types.h).
    uint32_t next_external_raw = 0;
    uint32_t num_edges = 0;

    // Hoisted into a local because the compiler cannot prove the writes
    // below into the runs of the region do not alias the state, and would
    // otherwise reload the member on every access.
    const uint8_t local_gen = state.map_gen_;

    // The ops whose nest is open, for the rule of the same storage below.
    // Each op pushes one mark, so the stack holds at most count marks.
    CRUCIBLE_LET_ELSE(nest_stack_run, scratch.array(a, count, NestMark{}), refuse_fill(refusal_of_scratch_(scratch)));
    // A plain View of an arena run: the View carries no brand of its arena.
    const ::fixy::View<NestMark> nest_stack = nest_stack_run.view();
    uint32_t nest_top = 0;

    // The fold object owns the seed, the per-op mix and the finalizer,
    // so this streaming producer cannot drift from the span producer in
    // MerkleDag.h.  Spelling the seed here instead is what used to make
    // a change to one of them silent.
    //
    // The content hash of a region is the key of the kernel cache, so it
    // separates two regions whose numerics differ.  The fold already reads
    // the dtype and the device of each tensor.  The rest of the numerics is
    // the policy of the run and the eager word of the front end, and their
    // hash folds in first (compute_numerics_hash).  The recipe of one op is
    // the policy, the dtype and the device together, and the compile of a
    // kernel derives it, so no op carries a recipe.  The numerics are the
    // numerics of the stream at the cut of the work (BgBuildWork::numerics).
    ContentHashFold content_fold{numerics};

    // The last op of the trace whose reads are not all in the trace, for the
    // barrier of the plan below: an opaque op (kOpaqueOpSchema of
    // crucible/Types.h), or an op with a tensor that has no record
    // (TailRole::LEFT_OUT of crucible/ScalarTail.h).
    OpIndex last_hidden_read = OpIndex::none();

    for (const auto index : trace_data.indices()) {
        const uint32_t i = ::fixy::narrow<uint32_t>(index.raw()).expect("a branded index fits in 32 bits");
        const TraceRing::Entry& re = trace_data.at(index);
        const auto op = op_data.element(index);
        TraceEntry& te = *op;
        if (re.schema_hash == kOpaqueOpSchema) last_hidden_read = OpIndex{i};

        write_entry_facts(te, re,
                          EntryPlace{.scope_hash = scope_data.at(index),
                                     .callsite_hash = callsite_data.at(index),
                                     .depth = depth_data.at(index)});
        te.kernel_id = classify_kernel(re.schema_hash);

        // The scalars of each op go into its entry, also for an op with no
        // tensors, so they fold into the content hash.  The part holds the
        // slots that the entry holds, so the prefix of its count holds the
        // scalars of the op.
        // The windows of this op in each run, from one read of its counts and
        // its starts in the plan, so the windows of one count have one size.
        auto op_parts = partition.parts(index);
        auto scalars = op_parts.at(::fixy::index<0>()).at(::fixy::index<0>());
        ::fixy::copy(scalars.view(), re.scalar_values.view().prefix_up_to(scalars.size()))
            .expect("the two runs hold the scalars of the op");
        const auto stored_scalars = TraceEntry::set_scalar_args(frame, op, scalars);
        // The tail of the op, in its window of the run of the tails.  The
        // scan counted each slot of each tail, so each window fits.
        const auto stored_tail = tail_data.at(index).index().match(
            [&](const uint32_t tail_index) noexcept {
                const ScalarTail& tail = *tails.get(tail_index).expect("the column names a tail of the ops");
                if (tail.has_left_out_tensor()) last_hidden_read = OpIndex{i};
                auto tail_run =
                    tail_frame_run
                        .window(::fixy::RunStart{::fixy::ElementCount{tail_cursor}}, ::fixy::ElementCount{tail.size()})
                        .expect("the scan counted each slot of each tail");
                uint32_t position = 0;
                for (ScalarTailSlot& slot : tail_run.view()) {
                    slot = tail.slot(TailIndex::check(position).expect("the window holds the slots of the tail"));
                    ++position;
                }
                tail_cursor += tail.size();
                return TraceEntry::set_scalar_tail(frame, op, tail_run);
            },
            [&frame, &op]() noexcept { return TraceEntry::keep_scalar_tail(frame, op); });

        // An op with no metadata has no tensors, because the scan refused an
        // op with tensors and no metadata index.  Its windows are empty, so it
        // takes empty runs and the counts of zero, and its loops below run
        // no step.
        auto& metas = op_parts.at(::fixy::index<1>());
        auto& sources = op_parts.at(::fixy::index<2>());
        auto& slots = op_parts.at(::fixy::index<3>());
        auto input_meta_run = metas.at(::fixy::index<0>());
        auto output_meta_run = metas.at(::fixy::index<1>());
        auto input_source_run = sources.at(::fixy::index<0>());
        auto output_source_run = sources.at(::fixy::index<1>());
        auto input_slot_run = slots.at(::fixy::index<0>());
        auto output_slot_run = slots.at(::fixy::index<1>());
        const auto stored_inputs = TraceEntry::set_inputs(frame, op, input_meta_run, input_source_run, input_slot_run);
        const auto stored_outputs =
            TraceEntry::set_outputs(frame, op, output_meta_run, output_source_run, output_slot_run);
        // An array that a person adds to an op stops the build here, until the loop fills
        // it or keeps it by name.
        TraceEntry::require_each_run(stored_scalars, stored_tail, stored_inputs, stored_outputs);
        const ::fixy::View<TensorMeta> input_metas = input_meta_run.view();
        const ::fixy::View<TensorMeta> output_metas = output_meta_run.view();
        const ::fixy::View<StorageSource> input_sources = input_source_run.view();
        const ::fixy::View<StorageSource> output_sources = output_source_run.view();
        const ::fixy::View<SlotId> input_slot_ids = input_slot_run.view();
        const ::fixy::View<SlotId> output_slot_ids = output_slot_run.view();

        // Prefetch the map slots the next op will probe.  Processing the
        // current op gives the lines time to arrive.  The last op has no
        // next op, and an op with no input or no output has no first one.
        trace_data.index(index.raw() + 1)
            .match(
                [&state, &partition](auto next) noexcept {
                    auto next_parts = partition.parts(next);
                    auto& next_metas = next_parts.at(::fixy::index<1>());
                    auto next_inputs = next_metas.at(::fixy::index<0>());
                    auto next_outputs = next_metas.at(::fixy::index<1>());
                    next_inputs.view().first().match(
                        [&state](auto next_input) noexcept {
                            // The element door lends the slot in place, so the
                            // prefetch takes its address and no load waits for it.
                            state.scratch_map_.with_masked(hash_ptr(storage_key(*next_input)),
                                                           [](PtrSlot& slot) noexcept {
                                                               ::fixy::prefetch<::fixy::PrefetchAccess::read, 1>(slot);
                                                           });
                        },
                        [] noexcept {});
                    next_outputs.view().first().match(
                        [&state](auto next_output) noexcept {
                            state.scratch_map_.with_masked(hash_ptr(storage_key(*next_output)),
                                                           [](PtrSlot& slot) noexcept {
                                                               ::fixy::prefetch<::fixy::PrefetchAccess::write, 1>(slot);
                                                           });
                        },
                        [] noexcept {});
                },
                [] noexcept {});

        // The first op of the nest of op i.  The record is in post-order, so
        // the ops that op i called come just before it, each deeper than op
        // i, and the op before them has the depth of op i or less.  The
        // stack keeps the ops whose nest is open, with depths that do not
        // decrease to its top.  O(1) amortized for each op.
        // The first nest_top marks are the open stack, so the last of them is
        // its top, and an empty stack has none.
        while (nest_stack.prefix_up_to(nest_top).last().is_some_and(
            [depth = te.depth](auto const& top) noexcept { return top->depth > depth; }))
            --nest_top;
        const auto open_top = nest_stack.prefix_up_to(nest_top).last();
        const uint32_t nest_start =
            open_top.match([](auto const& top) noexcept { return top->op + 1; }, [] noexcept { return uint32_t{0}; });
        *nest_stack.get(nest_top).expect("the stack holds at most one mark for each op") =
            NestMark{.op = i, .depth = te.depth};
        ++nest_top;

        for (uint16_t j = 0; j < te.num_inputs(); j++) {
            const TensorMeta& input_meta = *input_metas.get(j).expect("the window holds each input of the op");
            StorageSource& source = *input_sources.get(j).expect("the window holds each input of the op");
            SlotId& input_slot = *input_slot_ids.get(j).expect("the window holds each input of the op");
            source = StorageSource{};
            input_slot = SlotId{};
            if (input_meta.data_ptr.is_none()) continue;
            const PtrMapKey input_key = storage_key(input_meta);
            const uint64_t input_span = span_bytes_of_(input_meta);
            const PtrSlotPosition found = ptr_map_find(state.scratch_map_, local_gen, input_key);
            bool const is_known_storage = found.match(
                [&](uint64_t position) noexcept {
                    // A storage that an op of the region wrote, or an external
                    // storage that an op read before.  The op is a reader of the
                    // storage, so an output of the op on it is the same storage.
                    // The build reads a copy of the entry, and the element door
                    // of the map writes the reader in place.
                    const PtrSlot entry = state.scratch_map_.read_masked(position);
                    state.scratch_map_.with_masked(position, [i](PtrSlot& slot) noexcept { slot.reader = OpIndex{i}; });
                    source = entry.source;
                    input_slot = entry.slot_id;
                    for (const OpOutput written : entry.source.output()) {
                        // The edge scratch holds an edge for each input and each
                        // output, and the check of the element ends the process
                        // in each build when the count reaches its end.  The
                        // check does not depend on the contract evaluation
                        // semantic, which is a per-target build option.  The
                        // scan refused an op with more ports than an edge holds,
                        // so each port of j fits the link.
                        *local_edges.get(num_edges).expect(
                            "the edge scratch holds an edge for each input and each output") =
                            Edge{.src = written.op,
                                 .dst = OpIndex{i},
                                 .link = EdgeLink::of(written.port, j, EdgeKind::DATA_FLOW)};
                        ++num_edges;
                    }
                    // A slot id at or past slot_cap names no slot of this call.
                    for (auto slot_info : local_slots.get(entry.slot_id.raw())) {
                        if (slot_info->death_op < OpIndex{i}) slot_info->death_op = OpIndex{i};
                        slot_info->nbytes = ::fixy::max(slot_info->nbytes, input_span);
                    }
                    return true;
                },
                [] noexcept { return false; });
            if (!is_known_storage) {
                // The slot of the count is the next free slot.  The run holds
                // one slot for each input and each output of the trace, so each
                // new storage finds a free slot.
                for (auto const slot_info : local_slots.get(next_slot_raw)) {
                    // First sight of an external storage, such as a parameter
                    // or a data-loader output.  The birth holds the op of the
                    // first sight while the build runs, for the rule of a
                    // storage that a nest makes below, and the region gives an
                    // external slot the birth zero.
                    SlotId new_slot{next_slot_raw++};
                    source = StorageSource::of_external(ExternalStorage{next_external_raw++});
                    input_slot = new_slot;
                    slot_info->birth_op = OpIndex{i};
                    slot_info->death_op = OpIndex{i};
                    slot_info->is_external = true;
                    slot_info->nbytes = input_span;
                    slot_info->dtype = input_meta.dtype;
                    slot_info->device_type = input_meta.device_type;
                    slot_info->device_idx = input_meta.device_idx;
                    slot_info->layout = input_meta.layout;
                    const InsertResult inserted = state.insert_storage(a, input_key, source, new_slot);
                    state.scratch_map_.with_masked(inserted.slot,
                                                   [i](PtrSlot& slot) noexcept { slot.reader = OpIndex{i}; });
                }
            }
        }

        // An op with a tensor that has no record can give a result on the
        // storage of that tensor, as set_ gives a tensor on the storage of its
        // argument.  So its output at a key of the map is the same storage, and
        // its output at another key can be a storage that lived before the op.
        // Such a storage takes an external slot, and the plan gives it no bytes
        // of the pool.
        const bool hides_a_tensor = last_hidden_read == OpIndex{i};
        for (uint16_t j = 0; j < te.num_outputs(); j++) {
            const TensorMeta& output_meta = *output_metas.get(j).expect("the window holds each output of the op");
            StorageSource& earlier = *output_sources.get(j).expect("the window holds each output of the op");
            SlotId& output_slot = *output_slot_ids.get(j).expect("the window holds each output of the op");
            earlier = StorageSource{};
            output_slot = SlotId{};
            if (output_meta.data_ptr.is_none()) continue;
            const PtrMapKey output_key = storage_key(output_meta);
            const uint64_t output_span = span_bytes_of_(output_meta);
            // The scan refused an op with more ports than an edge holds, so
            // each position of an output fits a port.
            const StorageSource written = StorageSource::of_output(OpIndex{i}, j);
            const PtrSlotPosition found = ptr_map_find(state.scratch_map_, local_gen, output_key);

            // The source of an output is the source of its storage before the
            // op.  A new storage has none, and so has a new storage at the
            // address of a dead one, so no address moves the source.  A result
            // at a key that is not in the map, of an op with a hidden tensor,
            // has an external source.

            // A key with a known generation names one storage of the process,
            // so a key of the map with a known generation is the same storage.
            //
            // A key with no known generation is the address of the first byte
            // of the storage, in one period of the allocator for an unknown
            // generation.  The allocator can give that address to a new
            // storage after a free.  So such a key in the map names the same
            // storage only when the op shows that the storage lives across
            // it: the op reads the
            // storage, which keeps it alive during the op (an in-place op,
            // an out= op, a view or an alias of an input); the output is a
            // view, which never owns a new storage; or an op in the nest of
            // the op, or the op itself, wrote it, as addmm writes the result
            // that linear returns.  Each other output at a known key is a new
            // storage at the address of a dead one, and takes a slot of its
            // own.  The mutable flag of the op tells nothing more: an in-place
            // or out= op reads the tensor that it writes, and an op such as
            // batch norm writes its running statistics in place and returns
            // new tensors.  An input with no generation at the address of a
            // dead storage still reads the slot of the dead storage, because
            // a read shows no allocation.  An input with an unknown generation
            // does so only in the period of the dead storage, and in one
            // period the front end records no new storage with no generation
            // at the address of a dead one.
            const bool is_written_in_the_nest = found.is_some_and([&state, nest_start](uint64_t position) noexcept {
                const PtrSlot entry = state.scratch_map_.read_masked(position);
                return entry.source.output().is_some_and(
                    [nest_start](OpOutput const& last) noexcept { return last.op.raw() >= nest_start; });
            });
            const PtrSlotPosition same_storage = PtrSlotPosition{found}.filter([&](uint64_t const& position) noexcept {
                const PtrSlot entry = state.scratch_map_.read_masked(position);
                return entry.slot_id.is_valid()
                    && (output_key.generation.is_known() || entry.reader == OpIndex{i}
                        || (output_meta.flags & meta_flags::IS_VIEW) != 0 || is_written_in_the_nest || hides_a_tensor);
            });
            bool const is_same_storage = same_storage.match(
                [&](uint64_t position) noexcept {
                    // The build reads a copy of the entry, and the element door
                    // writes the source in place.
                    const PtrSlot entry = state.scratch_map_.read_masked(position);
                    earlier = entry.source;
                    output_slot = entry.slot_id;
                    // A slot id at or past slot_cap names no slot of this call.
                    for (auto slot_info : local_slots.get(entry.slot_id.raw())) {
                        if (slot_info->death_op < OpIndex{i}) slot_info->death_op = OpIndex{i};
                        slot_info->nbytes = ::fixy::max(slot_info->nbytes, output_span);
                        // An op of the nest met the storage first, as an input,
                        // and the op returns it with no read of its own.  A
                        // storage that lived before the op reaches its nest only
                        // through the inputs of the op, so the op made this
                        // storage, as addmm makes the result that its nested
                        // copy_ writes in place.  The storage is internal, and it
                        // is born at its first sight.
                        const bool is_made_in_the_nest = slot_info->is_external && entry.reader != OpIndex{i}
                                                      && slot_info->birth_op.raw() >= nest_start;
                        if (is_made_in_the_nest && !hides_a_tensor) slot_info->is_external = false;
                    }
                    for (const OpOutput last : entry.source.output()) {
                        if (last.op == OpIndex{i}) continue;
                        // The same bound as the data-flow edge above, with the
                        // same check of the element.
                        *local_edges.get(num_edges).expect(
                            "the edge scratch holds an edge for each input and each output") = Edge{
                            .src = last.op, .dst = OpIndex{i}, .link = EdgeLink::of(last.port, j, EdgeKind::ALIAS)};
                        ++num_edges;
                    }
                    state.scratch_map_.with_masked(position,
                                                   [written](PtrSlot& slot) noexcept { slot.source = written; });
                    return true;
                },
                [] noexcept { return false; });
            if (is_same_storage) continue;

            // A result that can be a storage from before the op is the first
            // sight of an external storage, so it takes the next number, as an
            // input does.
            if (hides_a_tensor) earlier = StorageSource::of_external(ExternalStorage{next_external_raw++});

            // The slot of the count is the next free slot, as for an input.
            for (auto const slot_info : local_slots.get(next_slot_raw)) {
                const SlotId new_slot{next_slot_raw++};
                slot_info->birth_op = OpIndex{i};
                slot_info->death_op = OpIndex{i};
                slot_info->is_external = hides_a_tensor;
                slot_info->nbytes = output_span;
                slot_info->dtype = output_meta.dtype;
                slot_info->device_type = output_meta.device_type;
                slot_info->device_idx = output_meta.device_idx;
                slot_info->layout = output_meta.layout;
                output_slot = new_slot;
            }
            // The key of a dead storage names a new one from here, so two slots have one key.
            if (found.is_some()) fill.slot_keys = SlotKeys{SlotKeys::Found::two_slots_with_one_key};
            found.match(
                [&state, written, new_output = output_slot](uint64_t position) noexcept {
                    state.scratch_map_.with_masked(position, [written, new_output](PtrSlot& slot) noexcept {
                        slot.source = written;
                        slot.slot_id = new_output;
                        slot.reader = OpIndex{};
                    });
                },
                [&] noexcept { static_cast<void>(state.insert_storage(a, output_key, written, output_slot)); });
        }

        // The entry holds each of its arrays now, with the source and the
        // slot of each tensor, so one fold covers the tensor and no-tensor
        // cases alike.  This is the same object the
        // canonical whole-region hash drives, so the streaming result is
        // bit-identical to that pass by construction and needs no second walk.
        content_fold.fold(te);
    }

    // With a lost storage, the slots and the edges of the loop are wrong.
    if (state.has_lost_a_storage()) [[unlikely]]
        return refuse_fill(BuildRefusal::NoMemory);

    // Each slot of the build becomes a TensorSlot of the region, in the
    // order of the slot ids.  compute_memory_plan sets the offset later.  An
    // external slot lives before the region, so its birth is op zero.
    const uint32_t num_slots = ::fixy::min(next_slot_raw, slot_cap);
    // The run holds slot_cap slots, so the prefix holds num_slots of them.
    const ::fixy::View<SlotInfo const> built_slots = local_slots.prefix_up_to(num_slots);
    auto tensor_slots_frame_run = frame.array(a, num_slots, TensorSlot{});
    ::fixy::ArenaRun<TensorSlot, DagArena> tensor_slots_run = tensor_slots_frame_run.weaken();
    const ::fixy::View<TensorSlot> tensor_slots = tensor_slots_run.view();
    //
    // The barrier of an op whose reads are not all in the trace: an opaque op,
    // or an op with a tensor that has no record.  It can read each tensor that
    // exists when it runs, so each slot born before such an op at index c lives
    // at least until c.  The largest c after the birth of a slot is the last
    // such op when that op comes after the birth, so one compare for each slot
    // covers each such op of the trace.  O(slots).
    uint32_t slot_idx = 0;
    for (const auto [info, slot] :
         built_slots.walk().try_zip(tensor_slots.walk()).expect("the run of the slots holds each slot of the build")) {
        const OpIndex birth = info->is_external ? OpIndex{0} : info->birth_op;
        const bool is_held_by_the_barrier =
            last_hidden_read.is_valid() && birth < last_hidden_read && info->death_op < last_hidden_read;
        *slot = TensorSlot{.offset_bytes = 0,
                           .nbytes = info->nbytes,
                           .birth_op = birth,
                           .death_op = is_held_by_the_barrier ? last_hidden_read : info->death_op,
                           .dtype = info->dtype,
                           .device_type = info->device_type,
                           .device_idx = info->device_idx,
                           .layout = info->layout,
                           .is_external = info->is_external,
                           .pad = {},
                           .slot_id = SlotId{slot_idx},
                           .pad2 = {}};
        ++slot_idx;
    }

    fill.num_edges = num_edges;
    fill.num_slots = num_slots;
    fill.content_hash = content_fold.finish();
    return frame.seal(op_frame_run, meta_frame_run, scalar_frame_run, source_frame_run, slot_frame_run,
                      tensor_slots_frame_run, tail_frame_run);
}

}  // namespace crucible
