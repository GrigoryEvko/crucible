// Phase breakdown benchmark for build_trace pipeline.
//
// Two layers of output:
//   • Top-level Report (BPF-sensed, p50/p99/p99.9): full build_trace
//     pipeline on a recorded .crtrace file. Standard bench harness
//     output with cache / fault / freq-drift sensory data.
//   • Phase-by-phase table: RDTSC-bracketed measurement of each phase
//     run N times. Custom output format — the whole point is per-phase
//     attribution that the standard harness cannot express.
//
// Usage:
//   ./build-bench/bench/bench_phases bench/vit_b.crtrace [iters]
//
// Phases measured:
//   P0  Pre-scan       count inputs/outputs/scalars, check MetaLog
//   P1  Alloc+init     arena allocs, PtrMap gen bump, memset scratch
//   P1b Meta copy      the run of the MetaLog into a new arena
//   P2a Copy fields    schema/shape/scope/callsite + meta ptrs + aux ptrs
//   P2b Content hash   fmix64 chain over all tensor dims for streaming hash
//   P2c PtrMap lookup  DFG edge building (input ptr_map_lookup)
//   P2d PtrMap insert  output slot tracking (ptr_map_insert + aliases)
//   P3  Slot copy      scratch SlotInfo → arena TensorSlot
//   P4  build_trace_graph  CSR property graph construction
//   P5  memory_plan    sort of the slots + packing + proof of the lives
//
// The Phase 2 sub-parts (P2a–P2d) are measured by running the main loop
// 4 times, each time executing only one sub-part. Cache state differs
// slightly from the fused loop, but the relative ratios are accurate.

#include "bench_harness.h"
#include "bench_trace.h"

#include <crucible/BackgroundThread.h>
#include <foundation/effects/Effect.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceLoader.h>
#include <crucible/TraceRing.h>
#include <fixy/Ctx.h>
#include <fixy/os/Args.h>
#include <foundation/Lifetime.h>
#include <foundation/reflect/Mix.h>

namespace crucible {

// The door of this bench to the scratch of the build stage, which the state of
// the trace build names as a friend.  The bench times each phase of a build
// against that scratch, in a frame of with_trace_build_state, on a
// BackgroundThread that runs no pipeline.
struct BuildScratchOfBench {
    using State = BackgroundThread::TraceBuildState;

    [[nodiscard]] static BackgroundThread::ScratchMap& map(State& state) noexcept { return state.scratch_map_; }
    // Empties each slot of the map, as the build does when its generation
    // wraps.
    static void clear_map(State& state) noexcept { state.scratch_map_.fill(BackgroundThread::PtrSlot{}); }
    [[nodiscard]] static uint8_t& map_generation(State& state) noexcept { return state.map_gen_; }
    // The start of the map that a build makes before its first op.
    static void start_map(State& state, ::foundation::effects::Alloc alloc) noexcept { state.start_map(alloc); }
};

}  // namespace crucible

using namespace crucible;

namespace {

// Benches run outside the normal bg thread, so the bench takes one
// background context from the test door and threads its .alloc token
// through every capability-tagged call.
const auto BG_CTX = ::foundation::effects::testing::bg();
constexpr auto A = BG_CTX.alloc;

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

// The block size of a scratch arena of a trace: 256 bytes for each op, and
// at least 1 MiB.  The floor is a constant, and the bytes of the ops above
// the floor are the part of run time.
[[nodiscard]] ::fixy::ArenaBlockSize compute_trace_block(const LoadedTrace& trace) noexcept {
    constexpr size_t kFloorBytes = size_t{1} << 20;
    constexpr ::fixy::ArenaBlockSize kFloor{Bytes{kFloorBytes}};
    const size_t op_bytes = trace.ops.size() * 256;
    return kFloor.plus(Bytes{op_bytes - ::fixy::min(op_bytes, kFloorBytes)});
}

// The View of column I of the ops of a loaded trace: the entries, the
// metadata starts, the scope hashes, the callsite hashes or the depths.
template <std::size_t I>
[[nodiscard]] auto op_column(const LoadedTrace& trace CRUCIBLE_LIFETIMEBOUND) noexcept {
    return trace.ops.view().column(::fixy::index<I>());
}
template <std::size_t I>
void op_column(const LoadedTrace&&) = delete("the View borrows the trace, and a temporary ends with the expression");

// The count of the ops of a loaded trace, which the load bounds by MAX_OPS.
[[nodiscard]] uint32_t op_count(const LoadedTrace& trace) noexcept {
    return ::fixy::narrow<uint32_t>(trace.ops.size()).expect("a loaded trace holds at most MAX_OPS ops");
}

struct PhaseTiming {
    ::fixy::TextView name{};
    double total_ns = 0.0;  // sum across all iterations
    uint64_t count = 0;  // number of iterations
};

// The time of a whole table, in nanoseconds, and the count of the iterations
// of each phase.
using TotalNs = ::fixy::Quantity<::fixy::unit::Nanosecond, double>;
using IterationCount = ::fixy::Quantity<::fixy::unit::Element, uint64_t>;

// The columns of a row of the phase table: the name, the time of one
// iteration, the time of all iterations in milliseconds, and the percent of
// the total.
using PhaseName = ::fixy::Padded<22, ::fixy::Align::Left>;
using PhaseNs = ::fixy::Fixed<1, 8>;
using PhaseMs = ::fixy::Fixed<2, 8>;
using PhasePercent = ::fixy::Fixed<1, 5>;
using PhaseHeading = ::fixy::Padded<8>;

void print_phase_table(::fixy::View<const PhaseTiming> phases, TotalNs total, IterationCount iterations) {
    using ::fixy::TextView;
    const double total_ns = total.raw();
    const auto iters = static_cast<double>(iterations.raw());
    bench::print("\n  {}  {}  {}  {}\n", PhaseName{TextView{"Phase"}}, PhaseHeading{TextView{"ns/op"}},
                 PhaseHeading{TextView{"total ms"}}, ::fixy::Padded<5>{TextView{"  %"}});
    bench::print("  {}  {}  {}  {}\n", PhaseName{TextView{"──────────────────────"}},
                 PhaseHeading{TextView{"────────"}}, PhaseHeading{TextView{"────────"}},
                 ::fixy::Padded<5>{TextView{"─────"}});

    for (const PhaseTiming& phase : phases) {
        const double ns_per = phase.total_ns / iters;
        const double pct = 100.0 * phase.total_ns / total_ns;
        bench::print("  {}  {}  {}  {}%\n", PhaseName{phase.name}, PhaseNs{ns_per}, PhaseMs{phase.total_ns / 1e6},
                     PhasePercent{pct});
    }

    double sum_ns = 0;
    for (const PhaseTiming& phase : phases)
        sum_ns += phase.total_ns;
    const double ns_per = total_ns / iters;
    const double sum_per = sum_ns / iters;

    bench::print("  {}  {}  {}  {}\n", PhaseName{TextView{"──────────────────────"}},
                 PhaseHeading{TextView{"────────"}}, PhaseHeading{TextView{"────────"}},
                 ::fixy::Padded<5>{TextView{"─────"}});
    bench::print("  {}  {}  {}  {}%\n", PhaseName{TextView{"SUM(phases)"}}, PhaseNs{sum_per}, PhaseMs{sum_ns / 1e6},
                 PhasePercent{100.0 * sum_ns / total_ns});
    bench::print("  {}  {}  {}  100.0%\n", PhaseName{TextView{"TOTAL (measured)"}}, PhaseNs{ns_per},
                 PhaseMs{total_ns / 1e6});
}

// The counts of the scan of the P2a phase before its copy.
struct OpCounts {
    uint32_t metas = 0;
    uint32_t scalars = 0;
    uint32_t inputs = 0;
    uint32_t outputs = 0;
};

// The ops that the copy of the P2a phase fills, and the count of the copied
// ops.  The runs are runs of the arena of the region.
struct CopiedOps {
    ::fixy::ArenaRun<TraceEntry, DagArena> ops{};
    uint32_t copied = 0;
};

// The body of copy_ops_ below, in the frame on the arena of the region.
template <class Fresh, class TraceColumn, class MetaColumn, class ScopeColumn, class CallsiteColumn, class DepthColumn>
CopiedOps copy_ops_in_frame_(DagFrame<Fresh>& frame, crucible::test::OpenLog const& meta_log, MetaIndex first_meta,
                             OpCounts counts, uint64_t& started, TraceColumn trace_data, MetaColumn meta_data,
                             ScopeColumn scope_data, CallsiteColumn callsite_data, DepthColumn depth_data) noexcept {
    const uint32_t count = static_cast<uint32_t>(trace_data.size());
    auto ops_run = make_op_run(A, frame, count);
    auto meta_frame_run = frame.array(A, counts.metas, TensorMeta{});
    meta_log.copy_run(first_meta, meta_frame_run.view());
    auto scalar_frame_run = frame.array(A, counts.scalars, int64_t{0});
    auto source_frame_run = frame.array(A, counts.inputs + counts.outputs, StorageSource{});
    auto slot_frame_run = frame.array(A, counts.inputs + counts.outputs, SlotId{});
    size_t scalar_cursor = 0;
    // The first tensor of the op in the run of the sources and in the run of
    // the slots.
    size_t tensor_cursor = 0;

    started = bench::rdtsc_start();

    const auto op_data = ops_run.parallel(trace_data).expect("the op buffer holds one op for each entry");
    uint32_t copied_ops = 0;
    for (const auto index : trace_data.indices()) {
        const TraceRing::Entry& re = trace_data.at(index);
        const MetaIndex ms = meta_data.at(index);
        const auto op = op_data.element(index);
        TraceEntry& te = *op;
        ++copied_ops;

        te.schema_hash = re.schema_hash;
        te.shape_hash = re.shape_hash;
        te.scope_hash = scope_data.at(index);
        te.callsite_hash = callsite_data.at(index);
        te.depth = depth_data.at(index);
        te.scalar_kinds = re.scalar_kinds();
        te.grad_enabled = re.op_flags.is_grad_enabled();

        const OpFlags flags = re.op_flags;
        te.inference_mode = flags.is_inference_mode();
        te.is_mutable = flags.is_mutable();
        te.training_phase = flags.phase();
        te.torch_function = flags.is_torch_function();
        te.kernel_id = CKernelId::OPAQUE;
        const uint32_t n_scalars = ::fixy::min(uint32_t{re.num_scalar_args}, kScalarSlots);
        auto scalars =
            scalar_frame_run
                .window(::fixy::RunStart{::fixy::ElementCount{scalar_cursor}}, ::fixy::ElementCount{n_scalars})
                .expect("the scan counted the scalars");
        scalar_cursor += n_scalars;
        ::fixy::copy(scalars.view(),
                     re.scalar_values.view().window(0, n_scalars).expect("an entry stores five scalars"))
            .expect("the two runs hold the scalars of the op");
        TraceEntry::set_scalar_args(frame, op, scalars);

        // An op with no metadata index has no tensors.
        if (!ms.is_valid()) continue;
        const uint16_t n_in = re.num_inputs;
        const uint16_t n_out = re.num_outputs;
        const uint64_t meta_offset = ms.raw() - first_meta.raw();
        TraceEntry::set_inputs(
            frame, op,
            meta_frame_run.window(::fixy::RunStart{::fixy::ElementCount{meta_offset}}, ::fixy::ElementCount{n_in})
                .expect("the copied run holds each op"),
            source_frame_run.window(::fixy::RunStart{::fixy::ElementCount{tensor_cursor}}, ::fixy::ElementCount{n_in})
                .expect("the scan counted the inputs"),
            slot_frame_run.window(::fixy::RunStart{::fixy::ElementCount{tensor_cursor}}, ::fixy::ElementCount{n_in})
                .expect("the scan counted the inputs"));
        tensor_cursor += n_in;
        TraceEntry::set_outputs(
            frame, op,
            meta_frame_run
                .window(::fixy::RunStart{::fixy::ElementCount{::fixy::strict_add(meta_offset, uint64_t{n_in})}},
                        ::fixy::ElementCount{n_out})
                .expect("the copied run holds each op"),
            source_frame_run.window(::fixy::RunStart{::fixy::ElementCount{tensor_cursor}}, ::fixy::ElementCount{n_out})
                .expect("the scan counted the outputs"),
            slot_frame_run.window(::fixy::RunStart{::fixy::ElementCount{tensor_cursor}}, ::fixy::ElementCount{n_out})
                .expect("the scan counted the outputs"));
        tensor_cursor += n_out;
    }
    return CopiedOps{.ops = ops_run.weaken(), .copied = copied_ops};
}

// Copies the fields of each op of one branded scope over the entries into new
// runs of the arena of the region, as build_trace_columns_ of
// src/BackgroundThreadTraceBuild.cpp does: the columns come as parameters, and
// the runs that the copy fills come from one frame on the arena here.  So the
// body of the scope captures no run that it fills (StoresNoBorrowOutside of
// foundation/core/CaptureStore.h), and the frame stores the arrays of each
// op.  started takes the time after the runs and the copy of the metadata, so
// the phase times the copy of the fields alone.
template <class TraceColumn, class MetaColumn, class ScopeColumn, class CallsiteColumn, class DepthColumn>
CopiedOps copy_ops_(::fixy::BumpArena<DagArena>& region_arena, crucible::test::OpenLog const& meta_log,
                    MetaIndex first_meta, OpCounts counts, uint64_t& started, TraceColumn trace_data,
                    MetaColumn meta_data, ScopeColumn scope_data, CallsiteColumn callsite_data,
                    DepthColumn depth_data) noexcept {
    return ::foundation::core::with_arena_frame(region_arena, [&meta_log, first_meta, counts, &started, trace_data,
                                                               meta_data, scope_data, callsite_data,
                                                               depth_data](auto& frame) noexcept {
        return copy_ops_in_frame_(frame, meta_log, first_meta, counts, started, trace_data, meta_data, scope_data,
                                  callsite_data, depth_data);
    });
}

// build_trace gives an op with no metadata no arrays and zero tensor counts.
// The copy of its loop in the P2a phase does the same.
void check_ops_without_metas(::fixy::View<const TraceEntry> ops, ::fixy::View<const MetaIndex> meta_data) {
    for (const auto [op, meta_start] : ops.walk().try_zip(meta_data.walk()).expect("each op has a metadata start")) {
        if (meta_start->is_valid()) continue;
        const TraceEntry& op_record = *op;
        CRUCIBLE_BENCH_CHECK(op_record.input_metas().size() == 0 && op_record.output_metas().size() == 0);
        CRUCIBLE_BENCH_CHECK(op_record.scalar_args().size() == 0 && op_record.input_sources().size() == 0);
        CRUCIBLE_BENCH_CHECK(op_record.input_slot_ids().size() == 0 && op_record.output_slot_ids().size() == 0);
        CRUCIBLE_BENCH_CHECK(op_record.num_inputs() == 0 && op_record.num_outputs() == 0);
    }
}

// Builds the trace graph of the recorded trace into the slot of the graph of
// the epoch, with the state of the trace build of a BackgroundThread that runs
// no pipeline (with_trace_build_state).  The build reads the arrays of the
// trace and does not write them.  Each body of an epoch captures the state,
// the view of the metadata log and the trace by a const reference, and not
// the BackgroundThread, so it reaches no arena of the BackgroundThread.
BackgroundThread::TraceBuild build_recorded(BackgroundThread::TraceBuildState& state, MetaLogConsumerView meta_log,
                                            const LoadedTrace& trace CRUCIBLE_LIFETIMEBOUND,
                                            FoldableNumericsHash numerics, TraceScratch::Epoch& scratch,
                                            TraceGraphSlot graph_slot) {
    return BackgroundThread::build_trace_from(state, meta_log, A, scratch, std::move(graph_slot), trace.ops.view(),
                                              trace.tails.view(), numerics);
}
BackgroundThread::TraceBuild build_recorded(BackgroundThread::TraceBuildState&, MetaLogConsumerView, LoadedTrace&&,
                                            FoldableNumericsHash, TraceScratch::Epoch&,
                                            TraceGraphSlot) = delete("a temporary trace ends first");

// ── Top-level Report via bench::run ──────────────────────────────────
//
// The full build_trace pipeline on a real recorded trace. The body
// refills the MetaLog every call, then opens an epoch of the scratch arena,
// runs the build, and ends the epoch. The build does not write the arrays
// of the trace, so each sample measures the same work.
bench::Report run_fullpipeline(BackgroundThread::TraceBuildState& state, crucible::test::OpenLog& meta_log,
                               const LoadedTrace& trace, FoldableNumericsHash numerics) {
    TraceScratch scratch{compute_trace_block(trace)};
    const MetaLogConsumerView log = meta_log.view();

    bench::Run r{bench::format_name("build_trace (full pipeline, {} ops)", trace.ops.size())};
    for (::fixy::CpuIndex const core : bench::env_core())
        (void)r.core(core);
    return r.samples(500).warmup(10).batch(1).measure([&] {
        bench::refill_meta_log(meta_log, trace);
        scratch.arena.with_epoch<TraceGraphPlan>(
            [&state, &log, &trace, numerics](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                auto built = build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot));
                bench::do_not_optimize(built);
            });
    });
}

// ── Phase tables via manual rdtsc bracketing ─────────────────────────
//
// This section does NOT use bench::run — the phase-level timings are
// the whole point, and the standard harness measures entire bodies.
// Each phase's rdtsc_start/end pair reads the TSC with LFENCE bracketing
// (Intel "How to Benchmark..." 2010 §3.2.1, via bench::rdtsc_start/end).

void bench_phases_toplevel(BackgroundThread::TraceBuildState& state, BackgroundThread::PlanTarget target,
                           crucible::test::OpenLog& meta_log, const LoadedTrace& trace, FoldableNumericsHash numerics,
                           uint32_t iters) {
    bench::print("\n=== Top-level phase breakdown ({} ops, {} iters) ===\n", trace.ops.size(), iters);

    const ::fixy::ArenaBlockSize arena_block = compute_trace_block(trace);
    const double nspc = bench::Timer::ns_per_cycle();
    TraceScratch scratch{arena_block};
    // The packing of each plan takes its tree of the tops from this scratch.
    PlanScratch plan_scratch{arena_block};
    const MetaLogConsumerView log = meta_log.view();

    // Warmup: 5 full pipeline runs to hit the cache.
    for (uint32_t w = 0; w < 5; w++) {
        bench::refill_meta_log(meta_log, trace);
        scratch.arena.with_epoch<TraceGraphPlan>(
            [&state, &log, &trace, numerics](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                auto built = build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot));
                bench::do_not_optimize(built);
            });
    }

    // Measurement: run build_trace N times, accumulate.
    // The mint runs the iterations in the order of the samples, one sample
    // for each iteration.
    double total_ns = 0;
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        A, ::fixy::HeapCount<double>::expect_fits(iters, "the count of the test fits a layout"),
        [&scratch, &meta_log, &trace, &state, &log, &total_ns, numerics, nspc](std::size_t) noexcept {
            bench::refill_meta_log(meta_log, trace);
            const double ns = scratch.arena.with_epoch<TraceGraphPlan>(
                [&state, &log, &trace, numerics, nspc](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                    const uint64_t t0 = bench::rdtsc_start();
                    auto built = build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot));
                    const uint64_t t1 = bench::rdtsc_end();

                    bench::do_not_optimize(built);
                    return static_cast<double>(t1 - t0) * nspc;
                });
            total_ns += ns;
            return ns;
        });

    if (iters == 0) ::fixy::fatal("bench_phases: the top-level breakdown takes at least one iteration");
    const ::fixy::HeapArray<double> sorted = bench::sorted_samples(std::move(samples));
    bench::print("  full pipeline: min={}  med={}  max={} ns/op\n",
                 ::fixy::Fixed<1>{*sorted.get(0).expect("the first sample of a run of at least one")},
                 ::fixy::Fixed<1>{*sorted.get(sorted.size() / 2).expect("the middle sample of the run")},
                 ::fixy::Fixed<1>{*sorted.get(sorted.size() - 1).expect("the last sample of the run")});

    // Isolated build_trace_graph + compute_memory_plan.
    double ns_csr = 0;
    double ns_memplan = 0;
    {
        // One full build to get realistic edge data.  The graph of the
        // reference build dies with its epoch, so the epoch copies the
        // counts and the edges, and the region leaves it.
        TraceScratch ref_scratch{arena_block};
        bench::refill_meta_log(meta_log, trace);
        uint32_t num_ops = 0;
        uint32_t num_slots = 0;
        ::fixy::HeapArray<Edge> saved_edges{};
        BuiltRegion ref_region{};
        ref_scratch.arena.with_epoch<TraceGraphPlan>(
            [&state, &log, &trace, numerics, &num_ops, &num_slots, &saved_edges,
             &ref_region](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                auto [ref, region] = build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot))
                                         .expect("the recorded trace builds");
                num_ops = ref->num_ops;
                num_slots = ref->num_slots;
                // The forward edges are in the order of their sources.
                saved_edges = ::fixy::mint_heap_array_copy<Edge>(A, ref->fwd_edges.view());
                ref_region = BuiltRegion{std::move(region)};
            });

        const ::fixy::View<const TensorSlot> saved_slots = ref_region.slots();

        // build_trace_graph, in one scratch for each iteration.  The mint of a
        // scratch reserves its budget, and the end of an epoch keeps the pages
        // that it touched, so each iteration after the first reads warm pages
        // and makes no call of the kernel.  The time holds the bumps of the
        // graph in the epoch and the counting sort.
        TraceScratch csr_scratch{Bytes{size_t{1} << 18}};
        for (uint32_t iter = 0; iter < iters; iter++) {
            ns_csr += csr_scratch.arena.with_epoch<TraceGraphPlan>([&](TraceScratch::Epoch& epoch,
                                                                       TraceGraphSlot graph_slot) noexcept {
                const uint64_t t0 = bench::rdtsc_start();
                const TraceGraphRef graph2 = build_trace_graph(A, epoch, std::move(graph_slot),
                                                               TraceGraphShape{.num_ops = num_ops}, saved_edges.view())
                                                 .expect("the budget of the scratch holds the graph");
                const uint64_t t1 = bench::rdtsc_end();

                bench::do_not_optimize(graph2);
                return static_cast<double>(t1 - t0) * nspc;
            });
        }

        // compute_memory_plan.  The planner writes the offsets into the
        // slots, so each run plans a copy of them in an arena of its own.
        for (uint32_t iter = 0; iter < iters; iter++) {
            ::fixy::BumpArena<DagArena> slot_arena = ::fixy::mint_bump_arena<DagArena>(arena_block);
            auto slots_run = slot_arena.array<TensorSlot>(A, num_slots, TensorSlot{});
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<TensorSlot> slots = slots_run.view();
            ::fixy::copy(slots, saved_slots).expect("the copy holds one entry for each slot");

            // The plan is in the arena of the slots.
            const DagRef<MemoryPlan> plan_storage = slot_arena.make<MemoryPlan>(A);
            ns_memplan += plan_scratch.arena.with_epoch(
                [target, plan_storage, &slots_run, nspc](PlanScratch::Epoch& epoch) noexcept {
                    const uint64_t t0 = bench::rdtsc_start();
                    const DagRef<MemoryPlan> plan =
                        BackgroundThread::compute_memory_plan(A, target, plan_storage, epoch, slots_run)
                            .expect("the slots of the bench fit in 64 bits");
                    const uint64_t t1 = bench::rdtsc_end();

                    bench::do_not_optimize(plan);
                    return static_cast<double>(t1 - t0) * nspc;
                });
        }

        const double ns_other = total_ns - ns_csr - ns_memplan;

        const ::fixy::FixedArray<PhaseTiming, 3> phases{
            PhaseTiming{"Main loop (P0-P3)", ns_other, iters},
            PhaseTiming{"build_csr (P4)", ns_csr, iters},
            PhaseTiming{"memory_plan (P5)", ns_memplan, iters},
        };
        print_phase_table(phases.view(), TotalNs{total_ns}, IterationCount{iters});
    }
}

void bench_phase2_subparts(BackgroundThread::TraceBuildState& state, crucible::test::OpenLog& meta_log,
                           const LoadedTrace& trace, FoldableNumericsHash numerics, uint32_t iters) {
    bench::print("\n=== Phase 2 sub-part breakdown ({} ops, {} iters) ===\n", trace.ops.size(), iters);

    const uint32_t count = op_count(trace);
    const double nspc = bench::Timer::ns_per_cycle();
    // The phases that copy the loop of build_trace take their buffers from
    // the heap, as build_trace does.  build_trace takes its graph from
    // build_scratch.
    TraceScratch build_scratch{compute_trace_block(trace)};
    const MetaLogConsumerView log = meta_log.view();

    uint32_t trace_total_inputs = 0, trace_total_outputs = 0;
    for (const TraceRing::Entry& entry : op_column<0>(trace)) {
        trace_total_inputs += entry.num_inputs;
        trace_total_outputs += entry.num_outputs;
    }
    (void)trace_total_inputs;
    (void)trace_total_outputs;

    // One build to prime scratch buffers and reference ops.
    bench::refill_meta_log(meta_log, trace);
    build_scratch.arena.with_epoch<TraceGraphPlan>(
        [&state, &log, &trace, numerics](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
            auto ref = build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot));
            bench::do_not_optimize(ref);
        });

    // ── P0: Pre-scan ──────────────────────────────────────────────
    double ns_p0 = 0;
    for (uint32_t iter = 0; iter < iters; iter++) {
        const uint64_t t0 = bench::rdtsc_start();

        uint64_t max_meta_end = 0;
        MetaIndex first_meta = MetaIndex::none();
        uint32_t total_inputs = 0, total_outputs = 0, total_scalars = 0;
        // The reads of the scan of build_trace_from: one branded index of an
        // op reads each array.
        const uint32_t scanned = ::fixy::mint_branded_scope(op_column<0>(trace), [&](auto trace_data) noexcept {
            const auto meta_data =
                trace_data.parallel(op_column<1>(trace)).expect("the arrays of a trace are parallel");
            uint32_t ops = 0;
            for (const auto index : trace_data.indices()) {
                const MetaIndex ms = meta_data.at(index);
                const TraceRing::Entry& re = trace_data.at(index);
                if (ms.is_valid()) {
                    if (!first_meta.is_valid()) first_meta = ms;
                    const uint64_t end = ms.raw() + re.num_inputs + re.num_outputs;
                    if (end > max_meta_end) max_meta_end = end;
                }
                total_inputs += re.num_inputs;
                total_outputs += re.num_outputs;
                total_scalars += ::fixy::min(uint32_t{re.num_scalar_args}, kScalarSlots);
                ++ops;
            }
            return ops;
        });

        const uint64_t t1 = bench::rdtsc_end();

        bench::do_not_optimize(scanned);

        bench::do_not_optimize(max_meta_end);
        bench::do_not_optimize(total_inputs);
        bench::do_not_optimize(total_outputs);
        bench::do_not_optimize(total_scalars);
        ns_p0 += static_cast<double>(t1 - t0) * nspc;
    }

    // ── P1: Alloc + PtrMap gen + memset ───────────────────────────
    double ns_p1 = 0;
    for (uint32_t iter = 0; iter < iters; iter++) {
        uint32_t total_inputs = 0, total_outputs = 0, total_scalars = 0;
        for (const TraceRing::Entry& entry : op_column<0>(trace)) {
            total_inputs += entry.num_inputs;
            total_outputs += entry.num_outputs;
            total_scalars += ::fixy::min(uint32_t{entry.num_scalar_args}, kScalarSlots);
        }

        const uint64_t t0 = bench::rdtsc_start();

        // The runs of the ops come from an arena of the region, and the slots
        // of the build from an epoch of the build arena, as build_trace takes
        // them.  The block holds the sum of the alignments, a constant, plus
        // the bytes of the runs.
        constexpr ::fixy::ArenaBlockSize kRunAlignments{
            Bytes{alignof(TraceEntry) + alignof(int64_t) + alignof(StorageSource) + alignof(SlotId)}};
        using Size = ::fixy::Strict<size_t>;
        const size_t run_bytes =
            (Size{size_t{count}} * Size{sizeof(TraceEntry)} + Size{size_t{total_scalars}} * Size{sizeof(int64_t)}
             + (Size{size_t{total_inputs}} + Size{size_t{total_outputs}})
                   * Size{sizeof(StorageSource) + sizeof(SlotId)})
                .raw();
        ::fixy::Box<::fixy::BumpArena<DagArena>> region_arena =
            ::fixy::mint_box<::fixy::BumpArena<DagArena>>(A, kRunAlignments.plus(Bytes{run_bytes}));
        // The runs come from the arena in the frame of its Box.  The frame
        // opens at the first read of the arena, with the one test that a read
        // through the Box makes.  It closes after the end of the window, with
        // the sinks of the four views, so the window holds the work of P1
        // only.
        uint64_t t1 = 0;
        region_arena = ::fixy::with_mut(std::move(region_arena), [&](::fixy::BumpArena<DagArena>& arena) noexcept {
            const auto op_arena_run = arena.build_array<TraceEntry>(
                A, ::fixy::ElementCount{count}, [](::fixy::RunStart) noexcept { return TraceEntry{}; });
            const auto scalar_arena_run = arena.array(A, total_scalars, int64_t{0});
            const auto source_arena_run = arena.array(A, total_inputs + total_outputs, StorageSource{});
            const auto slot_arena_run = arena.array(A, total_inputs + total_outputs, SlotId{});
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<TraceEntry const> op_run = op_arena_run.view();
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<int64_t const> scalar_run = scalar_arena_run.view();
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<StorageSource const> source_run = source_arena_run.view();
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<SlotId const> slot_run = slot_arena_run.view();
            BuildScratchOfBench::start_map(state, A);
            const uint32_t slot_cap = total_inputs + total_outputs;
            build_scratch.arena.with_epoch([slot_cap](TraceScratch::Epoch& epoch) noexcept {
                const auto slot_infos = epoch.array(A, slot_cap, BackgroundThread::SlotInfo{})
                                            .expect("the budget of the scratch holds the slots");
                bench::do_not_optimize(slot_infos);
            });

            t1 = bench::rdtsc_end();

            bench::do_not_optimize(op_run);
            bench::do_not_optimize(scalar_run);
            bench::do_not_optimize(source_run);
            bench::do_not_optimize(slot_run);
        });
        ns_p1 += static_cast<double>(t1 - t0) * nspc;
    }

    // ── P1b: Copy the run of the metadata log into the arena ──────
    // The copy goes into a new arena in each iteration.  A running pipeline
    // also gives each region a memory of its own.  The time holds the first
    // touch of each page of the copy.
    double ns_p1b = 0;
    {
        bench::refill_meta_log(meta_log, trace);
        uint64_t max_meta_end = 0;
        MetaIndex first_meta = MetaIndex::none();
        for (const auto [entry, meta_start] : op_column<0>(trace)
                                                  .walk()
                                                  .try_zip(op_column<1>(trace).walk())
                                                  .expect("the arrays of a trace are parallel")) {
            const MetaIndex ms = *meta_start;
            if (ms.is_valid()) {
                if (!first_meta.is_valid()) first_meta = ms;
                const uint64_t end = ms.raw() + entry->num_inputs + entry->num_outputs;
                if (end > max_meta_end) max_meta_end = end;
            }
        }
        const uint32_t total_metas =
            first_meta.is_valid() ? static_cast<uint32_t>(max_meta_end - first_meta.raw()) : uint32_t{0};
        const crucible::test::OpenLog& meta_log_read = meta_log;

        for (uint32_t iter = 0; iter < iters; iter++) {
            // The buffer is new in each iteration, so its frame is in the
            // timed region.  The frame gives the buffer back with no
            // assignment.
            const uint64_t t0 = bench::rdtsc_start();
            ::fixy::HeapArray<TensorMeta> meta_buffer = ::fixy::with_mut(
                ::fixy::mint_heap_array(
                    A, ::fixy::HeapCount<TensorMeta>::expect_fits(total_metas, "the count of the test fits a layout"),
                    TensorMeta{}),
                [&meta_log = meta_log_read, first_meta](auto run) noexcept {
                    meta_log.copy_run(first_meta, std::move(run));
                });
            const uint64_t t1 = bench::rdtsc_end();

            bench::do_not_optimize(meta_buffer);
            ns_p1b += static_cast<double>(t1 - t0) * nspc;
        }
    }

    // ── P2a: Copy fields (no hash, no PtrMap) ─────────────────────
    double ns_p2a = 0;
    for (uint32_t iter = 0; iter < iters; iter++) {
        bench::refill_meta_log(meta_log, trace);

        uint64_t max_meta_end = 0;
        MetaIndex first_meta = MetaIndex::none();
        uint32_t total_inputs = 0, total_outputs = 0, total_scalars = 0;
        for (const auto [entry, meta_start] : op_column<0>(trace)
                                                  .walk()
                                                  .try_zip(op_column<1>(trace).walk())
                                                  .expect("the arrays of a trace are parallel")) {
            const MetaIndex ms = *meta_start;
            const TraceRing::Entry& re = *entry;
            if (ms.is_valid()) {
                if (!first_meta.is_valid()) first_meta = ms;
                const uint64_t end = ms.raw() + re.num_inputs + re.num_outputs;
                if (end > max_meta_end) max_meta_end = end;
            }
            total_inputs += re.num_inputs;
            total_outputs += re.num_outputs;
            total_scalars += ::fixy::min(uint32_t{re.num_scalar_args}, kScalarSlots);
        }

        // The runs of the ops come from an arena of the region, as
        // build_trace takes them.  The block holds the sum of the alignments,
        // a constant, plus the bytes of the runs.
        const uint32_t total_metas =
            first_meta.is_valid() ? static_cast<uint32_t>(max_meta_end - first_meta.raw()) : uint32_t{0};
        constexpr ::fixy::ArenaBlockSize kRunAlignments{Bytes{
            alignof(TraceEntry) + alignof(TensorMeta) + alignof(int64_t) + alignof(StorageSource) + alignof(SlotId)}};
        using Size = ::fixy::Strict<size_t>;
        const size_t run_bytes =
            (Size{size_t{count}} * Size{sizeof(TraceEntry)} + Size{size_t{total_metas}} * Size{sizeof(TensorMeta)}
             + Size{size_t{total_scalars}} * Size{sizeof(int64_t)}
             + (Size{size_t{total_inputs}} + Size{size_t{total_outputs}})
                   * Size{sizeof(StorageSource) + sizeof(SlotId)})
                .raw();
        ::fixy::Box<::fixy::BumpArena<DagArena>> region_arena =
            ::fixy::mint_box<::fixy::BumpArena<DagArena>>(A, kRunAlignments.plus(Bytes{run_bytes}));
        crucible::test::OpenLog const& log_read = meta_log;
        const OpCounts counts{
            .metas = total_metas, .scalars = total_scalars, .inputs = total_inputs, .outputs = total_outputs};
        const ::fixy::View<const MetaIndex> meta_starts = op_column<1>(trace);
        const ::fixy::View<const ScopeHash> scope_hashes = op_column<2>(trace);
        const ::fixy::View<const CallsiteHash> callsite_hashes = op_column<3>(trace);
        const ::fixy::View<const OpDepth> depths = op_column<4>(trace);
        uint64_t t0 = 0;
        uint64_t t1 = 0;

        // The reads of the loop of build_trace_from: one branded index of an
        // op reads each of the five arrays and the op buffer.  copy_ops_ makes
        // the runs and starts the clock.  The copy and the check of the ops
        // run in the frame of the Box of the arena, which holds the runs.
        region_arena = ::fixy::with_mut(std::move(region_arena), [&](::fixy::BumpArena<DagArena>& arena) noexcept {
            const CopiedOps copied = ::fixy::mint_branded_scope(
                op_column<0>(trace), [&arena, &log_read, first_meta, counts, &t0, meta_starts, scope_hashes,
                                      callsite_hashes, depths](auto trace_data) noexcept {
                    return copy_ops_(arena, log_read, first_meta, counts, t0, trace_data,
                                     trace_data.parallel(meta_starts).expect("the arrays of a trace are parallel"),
                                     trace_data.parallel(scope_hashes).expect("the arrays of a trace are parallel"),
                                     trace_data.parallel(callsite_hashes).expect("the arrays of a trace are parallel"),
                                     trace_data.parallel(depths).expect("the arrays of a trace are parallel"));
                });
            const ::fixy::View<TraceEntry const> ops = copied.ops.view();

            t1 = bench::rdtsc_end();
            bench::do_not_optimize(ops);
            bench::do_not_optimize(copied.copied);
            check_ops_without_metas(ops, op_column<1>(trace));
        });
        ns_p2a += static_cast<double>(t1 - t0) * nspc;
    }

    // ── P2b: Content hash only ────────────────────────────────────
    double ns_p2b = 0;
    {
        // The region of the build owns the ops, so the ops outlive the epoch.
        // The graph dies at the end of the epoch, so only the region leaves it.
        BuiltRegion ref{};
        bench::refill_meta_log(meta_log, trace);
        build_scratch.arena.with_epoch<TraceGraphPlan>(
            [&state, &log, &trace, numerics, &ref](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                ref = BuiltRegion{build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot))
                                      .expect("the recorded trace builds")
                                      .region};
            });
        const ::fixy::View<TraceEntry const> ref_ops = ref.ops();

        for (uint32_t iter = 0; iter < iters; iter++) {
            const uint64_t t0 = bench::rdtsc_start();

            uint64_t content_h = 0x9E3779B97F4A7C15ULL;
            for (const TraceEntry& te : ref_ops) {
                content_h = ::foundation::reflect::combine_ids(content_h, te.schema_hash.raw());
                for (const TensorMeta& m : te.input_metas()) {
                    const uint64_t dim_h = detail::dim_hash_scalar(m);
                    const uint64_t meta_packed = static_cast<uint64_t>(std::to_underlying(m.dtype))
                                               | (static_cast<uint64_t>(std::to_underlying(m.device_type)) << 8)
                                               | (static_cast<uint64_t>(static_cast<uint8_t>(m.device_idx)) << 16);
                    content_h = ::foundation::reflect::combine_ids(content_h, dim_h ^ meta_packed);
                }
                // The pipeline stores at most five scalars of an op.
                uint16_t folded = 0;
                for (const int64_t value : te.scalar_args()) {
                    if (folded == 5) break;
                    content_h ^= static_cast<uint64_t>(value);
                    content_h *= 0x100000001b3ULL;
                    ++folded;
                }
            }

            const uint64_t t1 = bench::rdtsc_end();
            bench::do_not_optimize(content_h);
            ns_p2b += static_cast<double>(t1 - t0) * nspc;
        }
    }

    // ── P2c: PtrMap lookup ────────────────────────────────────────
    double ns_p2c = 0;
    {
        // The region of the build owns the ops, so the ops outlive the epoch.
        // The graph dies at the end of the epoch, so only the region leaves it.
        BuiltRegion ref{};
        bench::refill_meta_log(meta_log, trace);
        build_scratch.arena.with_epoch<TraceGraphPlan>(
            [&state, &log, &trace, numerics, &ref](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                ref = BuiltRegion{build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot))
                                      .expect("the recorded trace builds")
                                      .region};
            });
        const ::fixy::View<TraceEntry const> ref_ops = ref.ops();

        for (uint32_t iter = 0; iter < iters; iter++) {
            BuildScratchOfBench::map_generation(state)++;
            if (BuildScratchOfBench::map_generation(state) == 0) {
                BuildScratchOfBench::clear_map(state);
                BuildScratchOfBench::map_generation(state) = 1;
            }
            const uint8_t local_gen = BuildScratchOfBench::map_generation(state);

            uint32_t i = 0;
            for (const TraceEntry& te : ref_ops) {
                uint8_t port = 0;
                for (const TensorMeta& m : te.output_metas()) {
                    if (m.data_ptr.is_some())
                        (void)BackgroundThread::ptr_map_insert(BuildScratchOfBench::map(state), local_gen,
                                                               crucible::storage_key(m),
                                                               StorageSource::of_output(OpIndex{i}, port), SlotId{0});
                    ++port;
                }
                ++i;
            }

            const uint64_t t0 = bench::rdtsc_start();

            uint32_t dummy_edges = 0;
            for (const TraceEntry& te : ref_ops) {
                for (const TensorMeta& m : te.input_metas()) {
                    auto lookup = BackgroundThread::ptr_map_lookup(BuildScratchOfBench::map(state), local_gen,
                                                                   crucible::storage_key(m));
                    if (lookup.source.output().is_some()) dummy_edges++;
                }
            }

            const uint64_t t1 = bench::rdtsc_end();
            bench::do_not_optimize(dummy_edges);
            ns_p2c += static_cast<double>(t1 - t0) * nspc;
        }
    }

    // ── P2d: PtrMap insert ────────────────────────────────────────
    double ns_p2d = 0;
    {
        // The region of the build owns the ops, so the ops outlive the epoch.
        // The graph dies at the end of the epoch, so only the region leaves it.
        BuiltRegion ref{};
        bench::refill_meta_log(meta_log, trace);
        build_scratch.arena.with_epoch<TraceGraphPlan>(
            [&state, &log, &trace, numerics, &ref](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                ref = BuiltRegion{build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot))
                                      .expect("the recorded trace builds")
                                      .region};
            });
        const ::fixy::View<TraceEntry const> ref_ops = ref.ops();

        for (uint32_t iter = 0; iter < iters; iter++) {
            BuildScratchOfBench::map_generation(state)++;
            if (BuildScratchOfBench::map_generation(state) == 0) {
                BuildScratchOfBench::clear_map(state);
                BuildScratchOfBench::map_generation(state) = 1;
            }
            const uint8_t local_gen = BuildScratchOfBench::map_generation(state);

            const uint64_t t0 = bench::rdtsc_start();

            uint32_t aliases = 0;
            uint32_t i = 0;
            for (const TraceEntry& te : ref_ops) {
                uint8_t port = 0;
                for (const TensorMeta& m : te.output_metas()) {
                    const uint8_t this_port = port++;
                    if (m.data_ptr.is_none()) continue;
                    auto result = BackgroundThread::ptr_map_insert(
                        BuildScratchOfBench::map(state), local_gen, crucible::storage_key(m),
                        StorageSource::of_output(OpIndex{i}, this_port), SlotId{0});
                    if (result.was_alias) aliases++;
                }
                ++i;
            }

            const uint64_t t1 = bench::rdtsc_end();
            bench::do_not_optimize(aliases);
            ns_p2d += static_cast<double>(t1 - t0) * nspc;
        }
    }

    // ── P3: Slot copy ─────────────────────────────────────────────
    double ns_p3 = 0;
    {
        // The slots of a build, made from the slots of its region.  The epoch
        // of the build arena ends the scratch slots of the build itself.
        ::fixy::HeapArray<BackgroundThread::SlotInfo> saved_slots{};
        bench::refill_meta_log(meta_log, trace);
        build_scratch.arena.with_epoch<TraceGraphPlan>([&state, &log, &trace, numerics,
                                                        &saved_slots](TraceScratch::Epoch& epoch,
                                                                      TraceGraphSlot graph_slot) noexcept {
            const BuiltRegion region{build_recorded(state, log, trace, numerics, epoch, std::move(graph_slot))
                                         .expect("the recorded trace builds")
                                         .region};
            const ::fixy::View<TensorSlot const> region_slots = region.slots();
            saved_slots = ::fixy::mint_heap_array_with<BackgroundThread::SlotInfo>(
                A,
                ::fixy::HeapCount<BackgroundThread::SlotInfo>::expect_fits(region_slots.size(),
                                                                           "the count of the test fits a layout"),
                [region_slots](size_t position) noexcept {
                    TensorSlot const& slot = *region_slots.get(position).expect("the slot of each position is built");
                    return BackgroundThread::SlotInfo{.nbytes = slot.nbytes,
                                                      .birth_op = slot.birth_op,
                                                      .death_op = slot.death_op,
                                                      .dtype = slot.dtype,
                                                      .device_type = slot.device_type,
                                                      .device_idx = slot.device_idx,
                                                      .layout = slot.layout,
                                                      .is_external = slot.is_external,
                                                      .pad = {}};
                });
        });
        const ::fixy::View<BackgroundThread::SlotInfo const> built_slots = saved_slots.view();
        const size_t num_slots = built_slots.size();

        for (uint32_t iter = 0; iter < iters; iter++) {
            const uint64_t t0 = bench::rdtsc_start();

            // The run of the slots comes from an arena of the region, as
            // build_trace takes it.  The block holds the alignment of a slot,
            // a constant, plus the bytes of the slots.
            constexpr ::fixy::ArenaBlockSize kSlotAlignment{Bytes{alignof(TensorSlot)}};
            ::fixy::Box<::fixy::BumpArena<DagArena>> slot_arena = ::fixy::mint_box<::fixy::BumpArena<DagArena>>(
                A, kSlotAlignment.plus(Bytes{num_slots * sizeof(TensorSlot)}));
            // The run comes from the arena in the frame of its Box, and the
            // frame keeps the view until its sink.
            uint64_t t1 = 0;
            slot_arena = ::fixy::with_mut(std::move(slot_arena), [&](::fixy::BumpArena<DagArena>& arena) noexcept {
                auto slots_run = arena.array(A, num_slots, TensorSlot{});
                // A plain View of an arena run: the View carries no brand of its arena.
                const ::fixy::View<TensorSlot> slots = slots_run.view();
                uint32_t position = 0;
                for (const auto [info, slot] :
                     built_slots.walk().try_zip(slots.walk()).expect("the run of the slots holds each slot")) {
                    *slot = TensorSlot{.offset_bytes = 0,
                                       .nbytes = info->nbytes,
                                       .birth_op = info->birth_op,
                                       .death_op = info->death_op,
                                       .dtype = info->dtype,
                                       .device_type = info->device_type,
                                       .device_idx = info->device_idx,
                                       .layout = info->layout,
                                       .is_external = info->is_external,
                                       .pad = {},
                                       .slot_id = SlotId{position},
                                       .pad2 = {}};
                    ++position;
                }

                t1 = bench::rdtsc_end();
                bench::do_not_optimize(slots);
            });
            ns_p3 += static_cast<double>(t1 - t0) * nspc;
        }
    }

    const ::fixy::FixedArray<PhaseTiming, 8> phases{
        PhaseTiming{"P0  pre-scan", ns_p0, iters},       PhaseTiming{"P1  alloc+memset", ns_p1, iters},
        PhaseTiming{"P1b metadata copy", ns_p1b, iters}, PhaseTiming{"P2a copy fields", ns_p2a, iters},
        PhaseTiming{"P2b content hash", ns_p2b, iters},  PhaseTiming{"P2c PtrMap lookup", ns_p2c, iters},
        PhaseTiming{"P2d PtrMap insert", ns_p2d, iters}, PhaseTiming{"P3  slot copy", ns_p3, iters},
    };

    double sum = 0;
    for (const PhaseTiming& p : phases)
        sum += p.total_ns;
    print_phase_table(phases.view(), TotalNs{sum}, IterationCount{iters});
}

// The default trace comes from the configure step (bench/CMakeLists.txt): the
// recorded MiniGPT trace of the tree, 1091 ops.  A trace of more ops, such as
// the 36499 ops of an SD1.5 U-Net, gives the phases a cleaner split.
// An empty text means that the configure step baked in no trace.
#ifdef CRUCIBLE_BENCH_DEFAULT_TRACE
constexpr ::fixy::TextView kDefaultTrace{CRUCIBLE_BENCH_DEFAULT_TRACE};
#else
constexpr ::fixy::TextView kDefaultTrace{};
#endif

// Default iteration count per phase. Tuned against SD1.5 on i7-14700HX
// to land inside a ~10 s total wall budget:
//   bench::run Report  (500 samples × 3.3 ms)                 ≈ 1.7 s
//   Top-level measure  (1200 iters × 2.0 ms)                  ≈ 2.4 s
//   build_csr + plan   (1200 × 460 µs)                        ≈ 0.5 s
//   Phase 2 sub-parts  (8 × 1200 × [measured + ~1.5 ms setup]) ≈ 5 s
// Total ≈ 10 s. Smaller traces (resnet18, vit_b) finish in a fraction.
// Override explicitly: `./bench_phases <trace> <iters>`.
constexpr uint32_t kDefaultIters = 1200;

// The text of an argument of main, or fallback when main has no such
// argument.
[[nodiscard]] ::fixy::TextView text_or(::fixy::Option<::fixy::CText> const& argument,
                                       ::fixy::TextView fallback) noexcept {
    return argument.match([](::fixy::CText const& text) noexcept { return text.view(); },
                          [fallback]() noexcept { return fallback; });
}

// The trace at path, loaded beneath the root of its directory: the one root
// that the set of the bench plans for the file that the operator names.  A
// path whose directory does not fit a root counts as a file that does not
// open.
[[nodiscard]] ::fixy::Result<LoadedTrace, TraceLoadError> load_named_trace(::fixy::AbsolutePath const& path) {
    const ::fixy::InitLoadCtx startup{::foundation::effects::testing::init()};
    ::fixy::fs::RootPlan plan{};
    const bool is_planned = ::fixy::fs::split_final_path(path)
                                .and_then([&plan](::fixy::fs::FinalPath split) noexcept {
                                    return plan.add<::fixy::fs::read_root_rights>(split.parent);
                                })
                                .is_ok();
    if (!is_planned) return ::fixy::err(TraceLoadError::OpenFailed);
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_root_set(startup, plan);
    return load_trace(startup, roots.ref(), path);
}

// The bench with the arguments of main: the path of the trace file, and the
// count of the iterations of each phase.
int run_bench(::fixy::os::Args const& arguments) {
    const ::fixy::TextView program = text_or(arguments.get(0), ::fixy::TextView{"bench_phases"});
    const ::fixy::TextView trace_path = text_or(arguments.get(1), kDefaultTrace);
    if (trace_path.size() == 0) {
        ::fixy::report(::fixy::Sink::Err,
                       "usage: {} <file.crtrace> [iters]\n"
                       "error: no default trace baked in at configure time\n",
                       program);
        return 1;
    }

    bench::print_system_info();
    bench::elevate_priority();
    const bench::JsonTail json = bench::env_json();

    bench::print("TSC ratio: {} ns/cycle\n", ::fixy::Fixed<4>{bench::Timer::ns_per_cycle()});

    // A path that fails the path check, such as a relative path, counts as a
    // file that does not open.
    auto sanitized_path =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(trace_path));
    auto loaded = sanitized_path.is_ok()
                    ? load_named_trace(std::move(sanitized_path).expect("the path passed the check"))
                    : ::fixy::Result<LoadedTrace, TraceLoadError>{::fixy::err(TraceLoadError::OpenFailed)};
    if (loaded.is_err()) {
        ::fixy::report(::fixy::Sink::Err, "error: could not load {}\n", trace_path);
        ::fixy::report(::fixy::Sink::Err, "usage: {} [file.crtrace] [iters]\n", program);
        return 1;
    }
    const LoadedTrace trace = std::move(loaded).expect("the load holds a trace after the check of its error");
    bench::print("Loaded {}: {} ops, {} metas\n", trace_path, trace.ops.size(), trace.num_metas);

    // An iteration count that is no decimal number gives zero iterations, as
    // atoi gives.
    const uint32_t iters = arguments.get(2).match(
        [](::fixy::CText text) noexcept {
            return ::fixy::parse<uint32_t>(text.view())
                .match([](uint32_t value) noexcept { return value; },
                       [](::fixy::ParseError) noexcept { return uint32_t{0}; });
        },
        []() noexcept { return kDefaultIters; });

    // The bench builds each trace from its own log, so no stage of the
    // BackgroundThread reads the log.  The thread holds the sides of a rig of
    // its own, which no stage reads either.
    crucible::test::OpenLog meta_log{};
    crucible::test::TraceRig sides{};

    // A frame holds the state of the build for a whole section.
    crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, sides.ring_side(), sides.log_side(), {},
        [&meta_log, &trace, iters, json](BackgroundThread const& /*bg*/, auto stopped) noexcept {
            FoldableNumericsHash const numerics = stopped.numerics();
            BackgroundThread::PlanTarget const target = stopped.plan_target();
            bench::print("\n=== full pipeline (bench::run with BPF sensing) ===\n");
            ::fixy::FixedArray<bench::Report, 1> const reports{stopped.with_trace_build_state(
                [&meta_log, &trace, numerics](BackgroundThread::TraceBuildState& state) noexcept {
                    return run_fullpipeline(state, meta_log, trace, numerics);
                })};
            bench::emit_reports_text(reports.view());

            stopped.with_trace_build_state(
                [target, &meta_log, &trace, numerics, iters](BackgroundThread::TraceBuildState& state) noexcept {
                    bench_phases_toplevel(state, target, meta_log, trace, numerics, iters);
                    bench_phase2_subparts(state, meta_log, trace, numerics, iters);
                });

            bench::print("\nDone.\n");
            // The JSON tail comes last, because the reader reads each line
            // after its marker.
            bench::emit_reports_json(reports.view(), json);
        });
    return 0;
}

}  // namespace

int main() { return run_bench(::fixy::os::args()); }
