// ReplayEngine + CrucibleContext hot-path benchmark.
//
// Four scenarios per region size (8 / 100 / 1000 ops):
//   1. advance()                                        — steady-state matching
//   2. advance() + the address of output 0              — typical per-op cost
//   3. advance() + the addresses of an output and input — full per-op cost
//   4. CrucibleContext advance path                     — overhead vs raw engine
//
// Then the activation of a region with a pool of 16 and of 700 MiB, and two such
// regions in turns.  No op of these rows asks for an address, so the time of a row
// is the time of the tables of the slots.
//
// Each "walk" is a full region traversal; the bench measures one walk
// per sample. Auto-batch runs it multiple times per timed region with
// engine.reset() at the top of each walk so state is repeatable.

#include <cstdint>

#include <crucible/CrucibleContext.h>
#include <crucible/ReplayEngine.h>

#include "../test/context_rig.h"
#include "bench_harness.h"

using namespace crucible;

namespace {

// The views of the replay chain are minted on the thread that holds a
// Vigil's producer claim.  These benches run the chain without a Vigil,
// so they take that context from the test door.
[[nodiscard]] constexpr VigilFgCtx grant_foreground() noexcept {
    return ::foundation::effects::testing::foreground<Vigil>();
}

// The bytes of each slot of a region.
using SlotBytes = ::fixy::Quantity<::fixy::unit::Byte, uint64_t>;

// Synthetic region: N ops, one output + one input each. Slot layout:
// op[i] writes to slot i, reads from slot (i-1) mod N.  The plan gives each
// slot slot_bytes of the pool, which is a multiple of the alignment of a pool.
struct BenchRegion {
    // The arena holds the ops, the slot ids of each output and input, the
    // zero metadata of each output and input, no producer for each input,
    // the slots, the plan and the region.  The replay reads only the slot
    // ids.
    ::fixy::BumpArena<DagArena> arena =
        ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 20});
    DagRef<RegionNode> region;
    uint32_t num_ops = 0;

    explicit BenchRegion(uint32_t n, SlotBytes slot_bytes = SlotBytes{256})
        : region{build_region_(arena, n, slot_bytes)}, num_ops{n} {}

    BenchRegion(const BenchRegion&) = delete;
    BenchRegion& operator=(const BenchRegion&) = delete;

private:
    // A region of n ops, which one frame on the arena builds with its ops,
    // their runs, the plan and its slots.
    [[nodiscard]] static DagRef<RegionNode> build_region_(::fixy::BumpArena<DagArena>& arena, uint32_t n,
                                                          SlotBytes slot_bytes) {
        return ::foundation::core::with_arena_frame(arena, [n, slot_bytes](auto& frame) noexcept {
            auto const alloc = ::foundation::effects::testing::test().alloc;
            auto out_slots_run = frame.array(alloc, n, SlotId{});
            auto in_slots_run = frame.array(alloc, n, SlotId{});
            auto out_metas_run = frame.array(alloc, n, TensorMeta{});
            auto in_metas_run = frame.array(alloc, n, TensorMeta{});
            auto in_sources_run = frame.array(alloc, n, StorageSource{});
            auto out_sources_run = frame.array(alloc, n, StorageSource{});
            auto ops_run = make_op_run(alloc, frame, n);

            for (uint32_t i = 0; i < n; i++) {
                const ::fixy::RunStart at_op{::fixy::ElementCount{i}};
                const ::fixy::ElementCount one{1};
                auto out_slot = out_slots_run.window(at_op, one).expect("i is below n");
                auto in_slot = in_slots_run.window(at_op, one).expect("i is below n");
                ::fixy::fill(out_slot.view(), SlotId{i});
                ::fixy::fill(in_slot.view(), SlotId{(i > 0) ? (i - 1) : (n - 1)});

                const auto op = hold_op(ops_run, i);
                op->schema_hash = SchemaHash{1000 + i};
                op->shape_hash = ShapeHash{2000 + i};
                TraceEntry::set_outputs(frame, op, out_metas_run.window(at_op, one).expect("i is below n"),
                                        out_sources_run.window(at_op, one).expect("i is below n"), out_slot);
                TraceEntry::set_inputs(frame, op, in_metas_run.window(at_op, one).expect("i is below n"),
                                       in_sources_run.window(at_op, one).expect("i is below n"), in_slot);
            }

            auto slots_run = frame.array(alloc, n, TensorSlot{});
            for (uint32_t i = 0; i < n; i++) {
                *slots_run.view().get(i).expect("i is below n") = TensorSlot{.offset_bytes = i * slot_bytes.raw(),
                                                                             .nbytes = slot_bytes.raw(),
                                                                             .birth_op = OpIndex{0},
                                                                             .death_op = OpIndex{n},
                                                                             .dtype = ScalarType::Float,
                                                                             .device_type = DeviceType::CPU,
                                                                             .device_idx = 0,
                                                                             .layout = Layout::Strided,
                                                                             .is_external = false,
                                                                             .pad = {},
                                                                             .slot_id = SlotId{i},
                                                                             .pad2 = {}};
            }
            const auto plan = frame.template make<MemoryPlan>(alloc);
            frame.store(plan, &MemoryPlan::slots, slots_run);
            plan->num_external = 0;
            plan->pool_bytes = n * slot_bytes.raw();
            plan->device_type = DeviceType::CPU;
            plan->device_idx = 0;

            const auto made = mint_dag_node<RegionNode>(alloc, frame);
            frame.store(made, &RegionNode::ops, ops_run);
            frame.store(made, &RegionNode::plan, plan);
            return made.weaken();
        });
    }
};

// Walks — each calls engine.reset() at top so repeated invocation
// through auto-batch is stateless.  Each helper mints its own
// ActiveView; engine is already initialized before being passed in.
// A walk that reads addresses takes the proof of the pool by value, as a kernel
// holds it: through a reference, each op would load the pool from memory again.
ReplayStatus walk_advance_only(ReplayEngine& engine, ::fixy::View<const TraceEntry> ops) {
    auto av = engine.mint_active_view(grant_foreground()).expect("a region binds the engine");
    engine.reset(av);
    ReplayStatus last = ReplayStatus::MATCH;
    for (const TraceEntry& op : ops) {
        last = engine.advance(op.schema_hash, op.shape_hash, av).status();
    }
    return last;
}

::fixy::Option<::fixy::RunAddress> walk_advance_output(ReplayEngine& engine, PoolAllocator::BackedView pool,
                                                       ::fixy::View<const TraceEntry> ops) {
    auto av = engine.mint_active_view(grant_foreground()).expect("a region binds the engine");
    engine.reset(av);
    ::fixy::Option<::fixy::RunAddress> last_ptr{::fixy::none};
    for (const TraceEntry& op : ops) {
        // Each op of the walk matches, so each step gives the proof of its op.
        const crucible::ReplayStep step = engine.advance(op.schema_hash, op.shape_hash, av);
        for (const crucible::MatchedOp& matched : engine.matched_op(step, av))
            last_ptr = engine.resolve_slot_address(matched, crucible::OutputPosition{0}, pool);
    }
    return last_ptr;
}

::fixy::Option<::fixy::RunAddress> walk_advance_both(ReplayEngine& engine, PoolAllocator::BackedView pool,
                                                     ::fixy::View<const TraceEntry> ops) {
    auto av = engine.mint_active_view(grant_foreground()).expect("a region binds the engine");
    engine.reset(av);
    ::fixy::Option<::fixy::RunAddress> last_ptr{::fixy::none};
    for (const TraceEntry& op : ops) {
        const crucible::ReplayStep step = engine.advance(op.schema_hash, op.shape_hash, av);
        for (const crucible::MatchedOp& matched : engine.matched_op(step, av)) {
            last_ptr = engine.resolve_slot_address(matched, crucible::OutputPosition{0}, pool);
            bench::do_not_optimize(engine.resolve_slot_address(matched, crucible::InputPosition{0}, pool));
        }
    }
    return last_ptr;
}

// CrucibleContext drives its internal ReplayEngine; no external reset.  One
// compiled scope holds the walk of the region.  No address leaves the scope,
// so the body keeps the last address from the optimizer and gives the last
// status back.
ReplayStatus walk_context(CrucibleContext& ctx, ::fixy::View<const TraceEntry> ops) {
    return ctx
        .with_compiled([ops](crucible::CompiledScope& scope) noexcept {
            ReplayStatus last = ReplayStatus::MATCH;
            ::fixy::Option<::fixy::RunAddress> last_ptr{::fixy::none};
            const PoolAllocator::BackedView backed = crucible::test::backed_pool_of(scope);
            for (const TraceEntry& op : ops) {
                const crucible::ReplayStep s = scope.advance(op.schema_hash, op.shape_hash);
                for (const crucible::MatchedOp& matched : scope.matched_op(s))
                    last_ptr = scope.resolve_slot_address(matched, crucible::OutputPosition{0}, backed);
                bench::do_not_optimize(s);
                last = s.status();
            }
            bench::do_not_optimize(last_ptr);
            return last;
        })
        .expect("the bench activates the context first");
}

// The count of the samples of a row of an activation.  One activation takes some
// tens of microseconds, so 10,000 samples give the p99 in less than a second.
constexpr size_t kActivationSamples = 10000;

template <class Body>
[[nodiscard]] bench::Report run_activation(bench::RunName const& name, Body&& body) {
    bench::Run row{name.view()};
    for (::fixy::CpuIndex const cpu : bench::env_core())
        static_cast<void>(row.core(cpu));
    return row.samples(kActivationSamples).measure(static_cast<Body&&>(body));
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();

    const bench::JsonTail json = bench::env_json();

    bench::print("=== replay_engine ===\n");
    bench::print("  sizeof(ReplayEngine)    : {} B\n", sizeof(ReplayEngine));
    bench::print("  sizeof(CrucibleContext) : {} B\n", sizeof(CrucibleContext));
    bench::print("  sizeof(TraceEntry)      : {} B\n\n", sizeof(TraceEntry));

    // Four rows for each of the three sizes, and two for each of the two pools.
    ::fixy::FixedList<bench::Report, 16> reports{};

    constexpr ::fixy::FixedArray<uint32_t, 3> kSizes{8u, 100u, 1000u};
    for (uint32_t const n : kSizes) {
        // Each size scope owns a BenchRegion, the context of the rows of
        // the engine alone, and the context of the fourth row — all shared
        // across the 4 Runs for this N. IIFE-lambdas capture by reference.
        BenchRegion br{n};
        const ::foundation::effects::Test test = ::foundation::effects::testing::test();
        // The two contexts share one table, and each guard takes its own
        // lease of the region.
        crucible::test::LeaseRig leases{test.alloc, br.region};
        CrucibleContext engine_owner{test.alloc, leases.held};
        engine_owner.activate(leases.source()).expect("the host gives the table of the bench region");
        ReplayEngine& engine = engine_owner.engine(test);

        CrucibleContext ctx{test.alloc, leases.held};
        ctx.activate(leases.source()).expect("the host gives the table of the bench region");
        static_cast<void>(crucible::test::back_pool(ctx));
        // The proof comes after each change of the leases, which the two contexts share.
        const PoolAllocator::BackedView backed = crucible::test::back_pool(engine_owner);

        // The ops of the region, which each walk reads.
        const ::fixy::View<const TraceEntry> region_ops = br.region->ops.view();

        const bench::RunName label1 = bench::format_name("advance only           [{} ops]", ::fixy::Padded<4>{n});
        const bench::RunName label2 = bench::format_name("advance + output_ptr   [{} ops]", ::fixy::Padded<4>{n});
        const bench::RunName label3 = bench::format_name("advance + out + in     [{} ops]", ::fixy::Padded<4>{n});
        const bench::RunName label4 = bench::format_name("CrucibleContext        [{} ops]", ::fixy::Padded<4>{n});

        bench::add_report(reports, bench::run(label1, [&] {
                              auto s = walk_advance_only(engine, region_ops);
                              bench::do_not_optimize(s);
                          }));
        bench::add_report(reports, bench::run(label2, [&] {
                              auto p = walk_advance_output(engine, backed, region_ops);
                              bench::do_not_optimize(p);
                          }));
        bench::add_report(reports, bench::run(label3, [&] {
                              auto p = walk_advance_both(engine, backed, region_ops);
                              bench::do_not_optimize(p);
                          }));
        bench::add_report(reports, bench::run(label4, [&] {
                              auto p = walk_context(ctx, region_ops);
                              bench::do_not_optimize(p);
                          }));
    }

    // The activation of a region of 100 ops, whose pool has the stated bytes.  Each
    // round of the second row activates two regions in turns, as two models do that
    // run one after the other.
    constexpr ::fixy::FixedArray<uint64_t, 2> kPoolMebibytes{16, 700};
    for (uint64_t const mebibytes : kPoolMebibytes) {
        constexpr uint32_t kOps = 100;
        // A slot takes its part of the pool, rounded down to the alignment.
        const SlotBytes slot_bytes{(mebibytes << 20) / kOps / 256 * 256};
        BenchRegion first{kOps, slot_bytes};
        BenchRegion second{kOps, slot_bytes};
        const ::foundation::effects::Test test = ::foundation::effects::testing::test();
        crucible::test::LeaseRig leases{test.alloc, first.region};
        crucible::HeldRegions::Holder other{};
        crucible::test::lease_region(leases.held, other, second.region);
        CrucibleContext ctx{test.alloc, leases.held};
        bench::add_report(
            reports,
            run_activation(bench::format_name("activate               [{} MiB]", ::fixy::Padded<4>{mebibytes}), [&] {
                ctx.activate(leases.source()).expect("the host gives the table of the bench region");
                bench::do_not_optimize(ctx.pool().num_slots());
            }));
        bench::add_report(
            reports,
            run_activation(bench::format_name("two models in turns    [{} MiB]", ::fixy::Padded<4>{mebibytes}), [&] {
                ctx.activate(leases.source()).expect("the host gives the table of the bench region");
                bench::do_not_optimize(ctx.pool().num_slots());
                ctx.activate(other).expect("the host gives the table of the bench region");
                bench::do_not_optimize(ctx.pool().num_slots());
            }));
    }

    bench::emit_reports_text(reports.view());

    // Per-op amortized cost at N=1000 ops: report p50 / 1000 ns per op.
    // advance-only at 1000 ops vs. 100 ops should reveal whether the
    // walk is purely linear (ratio ≈ 10) or has startup overhead.
    bench::print("\n=== compare — per-op scaling (advance-only) ===\n  ");
    bench::compare(*reports.get(4).expect("the advance row of 100 ops"),
                   *reports.get(8).expect("the advance row of 1000 ops"))
        .print_text();

    bench::emit_reports_json(reports.view(), json);
    return 0;
}
