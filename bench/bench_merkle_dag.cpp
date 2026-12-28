// MerkleDag + BackgroundThread::build_trace hot-path benchmarks.
//
// Covers:
//   - compute_content_hash() at 3 region sizes (8, 481, 1110 ops)
//   - make_region() construction
//   - compute_merkle_hash() on a built RegionNode
//   - build_trace_graph() adjacency construction
//   - compute_memory_plan() packing
//   - build_trace_from() full pipeline (arena + PtrMap + slot tracking + CSR)
//   - optional: build_trace from loaded .crtrace file(s) (pass as argv)
//
// Simulates ResNet-18 (481 ops) and GPT-style (1110 ops) iteration sizes.

#include <cstdint>
#include <utility>

#include <crucible/BackgroundThread.h>
#include <foundation/effects/Effect.h>
#include <crucible/MerkleDag.h>
#include <crucible/MetaLog.h>
#include <crucible/TraceLoader.h>
#include <crucible/TraceRing.h>
#include <fixy/Ctx.h>
#include <fixy/os/Args.h>

#include "bench_harness.h"
#include "bench_trace.h"

using namespace crucible;

namespace {

// The trace at path, loaded beneath the root of its directory: the one root
// that the set of the bench plans for the file that the operator names.  A
// path whose directory does not fit a root counts as a file that does not
// open.
[[nodiscard]] ::fixy::Result<LoadedTrace, TraceLoadError> load_named_trace(::fixy::AbsolutePath const& path) {
    const ::fixy::TestRunnerCtx test{::foundation::effects::testing::test()};
    ::fixy::fs::RootPlan plan{};
    const bool is_planned = ::fixy::fs::split_final_path(path)
                                .and_then([&plan](::fixy::fs::FinalPath split) noexcept {
                                    return plan.add<::fixy::fs::read_root_rights>(split.parent);
                                })
                                .is_ok();
    if (!is_planned) return ::fixy::err(TraceLoadError::OpenFailed);
    const ::foundation::os::RootSet roots = ::fixy::fs::mint_test_root_set(test, plan);
    return load_trace(test, roots.ref(), path);
}

// Deterministic xorshift PRNG, seeded per-bench for reproducibility.
uint64_t bench_rng_state = 0xDEADBEEFCAFEBABEULL;

uint64_t bench_rand() noexcept {
    bench_rng_state ^= bench_rng_state << 13;
    bench_rng_state ^= bench_rng_state >> 7;
    bench_rng_state ^= bench_rng_state << 17;
    return bench_rng_state;
}

[[noreturn]] CRUCIBLE_COLD void abort_full_ring(uint32_t appended, uint32_t total) noexcept {
    ::fixy::fatal("bench_merkle_dag: the TraceRing is full after {} of {} ops", appended, total);
}

// The content hash loads the full lane width of sizes and strides, and it
// masks the lanes past ndim.  The arena gives raw storage, so a meta that the
// setup does not construct holds the bytes that the arena held before.
void check_meta_tail(const TensorMeta& meta) {
    for (uint8_t d = meta.ndim; d < kMaxTensorNDim; d++)
        CRUCIBLE_BENCH_CHECK(raw_tensor_dim(meta.sizes[d]) == 0 && raw_tensor_dim(meta.strides[d]) == 0);
}

// The shape of rank ndim with random sizes and strides, drawn in the order of
// the lanes: the size of a lane, then its stride.
TensorShape random_shape(uint8_t ndim) {
    ::fixy::FixedArray<TensorDim, kMaxTensorNDim> sizes = zero_tensor_dims();
    ::fixy::FixedArray<TensorDim, kMaxTensorNDim> strides = zero_tensor_dims();
    for (uint8_t d = 0; d < ndim; d++) {
        const TensorDimArray::LaneIndex lane = TensorDimArray::LaneIndex::check(d).expect("the rank is at most 8");
        sizes.set(lane, tensor_dim(static_cast<int64_t>(32 + (bench_rand() % 256))));
        strides.set(lane, tensor_dim(static_cast<int64_t>(1 + (bench_rand() % 64))));
    }
    return mint_tensor_shape(TensorSizes{sizes.view().window(0, ndim).expect("the rank is at most 8")},
                             TensorStrides{strides.view().window(0, ndim).expect("the rank is at most 8")})
        .expect("two counts of one rank make a shape");
}

// One metadata of rank ndim with random sizes, strides and data pointer.
TensorMeta make_synthetic_meta(uint8_t ndim) {
    TensorMeta m{};
    m.dtype = ScalarType::Float;
    m.device_type = DeviceType::CUDA;
    m.device_idx = 0;
    m.set_shape(random_shape(ndim));
    m.data_ptr = mint_synthetic_data_ptr(SyntheticAddress{0x7f0000000000ULL + bench_rand() % 0x100000});
    check_meta_tail(m);
    return m;
}

// The sizes of the tensors of a plan: one size, or 64 sizes of 256 bytes to
// 16 KiB.
enum class PlanSizes : std::uint8_t {
    One,
    Mixed
};

// One internal slot for each op, in the order of the ops.
[[nodiscard]] ::fixy::HeapArray<TensorSlot> make_plan_slots(uint32_t num_ops, PlanSizes sizes) noexcept {
    bench_rng_state = 0x9999AAAABBBBCCCCULL;
    return ::fixy::mint_heap_array_with<TensorSlot>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<TensorSlot>::of_width(num_ops),
        [sizes](std::size_t position) noexcept {
            const uint32_t birth = ::fixy::narrow<uint32_t>(position).expect("a plan has at most 20,000 ops");
            TensorSlot slot{};
            slot.slot_id = SlotId{birth};
            slot.birth_op = OpIndex{birth};
            slot.death_op = OpIndex{birth + ::fixy::wrapping_narrow<uint32_t>(1 + bench_rand() % 80)};
            slot.nbytes = sizes == PlanSizes::One ? 4096 : 256 * (1 + bench_rand() % 64);
            slot.dtype = ScalarType::Float;
            slot.device_type = DeviceType::CUDA;
            slot.device_idx = 0;
            return slot;
        });
}

// The ops of the build_trace row.
constexpr uint32_t kTraceOps = 481;

// One op of the fill of the ring: its entry, the start of its metadata in the
// log, and its scope and callsite hashes.
struct FillOp {
    TraceRing::Entry entry{};
    MetaIndex meta_start{};
    ScopeHash scope_hash{};
    CallsiteHash callsite_hash{};
    // The entry is aligned to a cache line, so the op is two lines.  The bytes
    // after the hashes are named, so the list of ops holds no padding byte
    // (PaddedListFits of foundation/core/Scalar.h).
    ::fixy::FixedArray<unsigned char,
                       sizeof(TraceRing::Entry) - sizeof(MetaIndex) - sizeof(ScopeHash) - sizeof(CallsiteHash)>
        pad_after_callsite_hash{};
};

using FillOps = ::fixy::FixedArray<FillOp, kTraceOps>;

// Makes kTraceOps random ops, each with its metadata in the log, and writes
// them into ops for the ring.  The random stream gives the hashes and the
// counts of an op, then its metadata, then its scope and callsite hashes.
void fill_log(crucible::test::OpenLog& meta_log, FillOps& ops) noexcept {
    for (::fixy::Index<kTraceOps> const op : ::fixy::IndexRange<kTraceOps>{}) {
        uint32_t const i = static_cast<uint32_t>(op.raw());
        TraceRing::Entry e{};
        e.schema_hash = SchemaHash{bench_rand()};
        e.shape_hash = ShapeHash{bench_rand()};
        e.num_inputs = static_cast<uint16_t>(1 + (bench_rand() % 3));
        e.num_outputs = static_cast<uint16_t>(1 + (bench_rand() % 2));
        e.num_scalar_args = static_cast<uint8_t>(bench_rand() % 3);
        e.op_flags = e.op_flags.with_grad_enabled();

        const uint16_t total_metas = static_cast<uint16_t>(e.num_inputs + e.num_outputs);
        ::fixy::FixedArray<TensorMeta, 8> metas{};
        for (uint16_t j = 0; j < total_metas && j < 8; j++) {
            metas.update(
                ::fixy::Index<8>::check(j).expect("the position fits the array"), [i, j](TensorMeta& meta) noexcept {
                    meta.dtype = ScalarType::Float;
                    meta.device_type = DeviceType::CUDA;
                    meta.device_idx = 0;
                    meta.set_shape(random_shape(4));
                    meta.data_ptr = mint_synthetic_data_ptr(SyntheticAddress{0x7f0000000000ULL + (i * 8 + j) * 0x1000});
                });
        }
        MetaIndex const meta_start = meta_log.try_append(mint_checked_meta_run(
            ::fixy::View<const TensorMeta>{metas.view()}.window(0, total_metas).expect("the run fits the array")));
        ScopeHash const scope_hash{bench_rand()};
        CallsiteHash const callsite_hash{bench_rand()};
        ops.set(op,
                FillOp{.entry = e, .meta_start = meta_start, .scope_hash = scope_hash, .callsite_hash = callsite_hash});
    }
}

// Appends each op of ops to the ring, in order.
void fill_ring(crucible::test::OpenRing& ring, FillOps const& ops) noexcept {
    for (::fixy::Index<kTraceOps> const op : ::fixy::IndexRange<kTraceOps>{}) {
        FillOp const& next = ops.at(op);
        if (!ring.try_append(next.entry, next.meta_start, next.scope_hash, next.callsite_hash)) [[unlikely]]
            abort_full_ring(static_cast<uint32_t>(op.raw()), kTraceOps);
    }
}

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

// Fills the op at position of the run with random hashes, and with n_in
// inputs, n_out outputs and n_scalar scalars in the arena of the frame.
template <class Fresh>
void fill_synthetic_entry(::foundation::effects::Alloc a, DagFrame<Fresh>& frame,
                          DagFrameRun<TraceEntry, Fresh>& ops_run, std::size_t position, uint16_t n_in, uint16_t n_out,
                          uint16_t n_scalar, uint8_t ndim) {
    const auto op = hold_op(ops_run, position);
    TraceEntry& te = *op;
    te.schema_hash = SchemaHash{bench_rand()};
    te.shape_hash = ShapeHash{bench_rand()};
    te.scope_hash = ScopeHash{bench_rand()};
    te.callsite_hash = CallsiteHash{bench_rand()};
    te.grad_enabled = true;
    te.kernel_id = CKernelId::OPAQUE;

    auto input_metas_run = frame.array(a, n_in, TensorMeta{});
    for (TensorMeta& m : input_metas_run.view())
        m = make_synthetic_meta(ndim);
    TraceEntry::set_inputs(frame, op, input_metas_run, frame.array(a, n_in, StorageSource{}),
                           frame.array(a, n_in, SlotId{}));
    auto output_metas_run = frame.array(a, n_out, TensorMeta{});
    for (TensorMeta& m : output_metas_run.view())
        m = make_synthetic_meta(ndim);
    TraceEntry::set_outputs(frame, op, output_metas_run, frame.array(a, n_out, StorageSource{}),
                            frame.array(a, n_out, SlotId{}));
    auto scalars_run = frame.array(a, n_scalar, int64_t{0});
    for (int64_t& value : scalars_run.view())
        value = static_cast<int64_t>(bench_rand());
    TraceEntry::set_scalar_args(frame, op, scalars_run);
}

// The bench with the arguments of main: the paths of the trace files after
// the name of the program.
int run_bench(::fixy::os::Args const& arguments) {
    bench::print_system_info();
    bench::elevate_priority();

    const bench::JsonTail json = bench::env_json();

    bench::print("=== merkle_dag ===\n\n");

    // The 14 fixed rows, then one row for each trace file of argv.
    constexpr std::size_t kMaxTraceFiles = 56;
    if (arguments.size() > kMaxTraceFiles + 1) {
        ::fixy::fatal("bench_merkle_dag takes at most {} trace files", kMaxTraceFiles);
    }
    ::fixy::FixedList<bench::Report, 14 + kMaxTraceFiles> reports{};

    // ── compute_content_hash at three region sizes ───────────────────
    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();
        ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
        constexpr uint32_t N = 8;
        bench_rng_state = 0xDEADBEEFCAFEBABEULL;
        // One frame on the arena builds the ops and their arrays.
        const ::fixy::ArenaRun<TraceEntry const, DagArena> ops_run =
            ::foundation::core::with_arena_frame(arena, [&test](auto& frame) noexcept {
                auto made = make_op_run(test.alloc, frame, N);
                for (uint32_t i = 0; i < N; i++)
                    fill_synthetic_entry(test.alloc, frame, made, i, 2, 1, 2, 4);
                const auto& built = made;
                return built.weaken();
            });
        const ::fixy::View<TraceEntry const> ops = ops_run.view();
        return bench::run("content_hash (8 ops, 2in/1out, 4d)", [&] {
            auto h = compute_content_hash(ops);
            bench::do_not_optimize(h);
        });
    }());

    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();
        ::fixy::BumpArena<DagArena> ops_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 20});
        constexpr uint32_t N = 481;
        bench_rng_state = 0x12345678ABCDEF01ULL;
        // One frame on the arena builds the ops and their arrays.
        const ::fixy::ArenaRun<TraceEntry const, DagArena> ops_run =
            ::foundation::core::with_arena_frame(ops_arena, [&test](auto& frame) noexcept {
                auto made = make_op_run(test.alloc, frame, N);
                for (uint32_t i = 0; i < N; i++) {
                    const uint16_t n_in = static_cast<uint16_t>(1 + (bench_rand() % 3));
                    const uint16_t n_out = static_cast<uint16_t>(1 + (bench_rand() % 2));
                    fill_synthetic_entry(test.alloc, frame, made, i, n_in, n_out, 1, 4);
                }
                const auto& built = made;
                return built.weaken();
            });
        const ::fixy::View<TraceEntry const> ops = ops_run.view();
        return bench::run("content_hash (481 ops, ResNet-like)", [&] {
            auto h = compute_content_hash(ops);
            bench::do_not_optimize(h);
        });
    }());

    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();
        ::fixy::BumpArena<DagArena> ops_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 20});
        constexpr uint32_t N = 1110;
        bench_rng_state = 0xABCDEF0123456789ULL;
        // One frame on the arena builds the ops and their arrays.
        const ::fixy::ArenaRun<TraceEntry const, DagArena> ops_run =
            ::foundation::core::with_arena_frame(ops_arena, [&test](auto& frame) noexcept {
                auto made = make_op_run(test.alloc, frame, N);
                for (uint32_t i = 0; i < N; i++) {
                    const uint16_t n_in = static_cast<uint16_t>(1 + (bench_rand() % 4));
                    const uint16_t n_out = static_cast<uint16_t>(1 + (bench_rand() % 2));
                    fill_synthetic_entry(test.alloc, frame, made, i, n_in, n_out, 2, 4);
                }
                const auto& built = made;
                return built.weaken();
            });
        const ::fixy::View<TraceEntry const> ops = ops_run.view();
        return bench::run("content_hash (1110 ops, GPT-like)", [&] {
            auto h = compute_content_hash(ops);
            bench::do_not_optimize(h);
        });
    }());

    // ── make_region (481 ops) ────────────────────────────────────────
    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();
        ::fixy::BumpArena<DagArena> ops_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 20});
        constexpr uint32_t N = 481;
        // One frame on the arena of the ops builds each region of the row, so
        // each region takes the ops of its own arena.
        return ::foundation::core::with_arena_frame(ops_arena, [&test](auto& frame) noexcept {
            auto ops_run = make_op_run(test.alloc, frame, N);
            bench_rng_state = 0x12345678ABCDEF01ULL;
            for (uint32_t i = 0; i < N; i++)
                fill_synthetic_entry(test.alloc, frame, ops_run, i, 2, 1, 1, 4);
            return bench::run("make_region (481 ops)", [&] {
                const DagRef<RegionNode> r = make_region(test.alloc, frame, ops_run).weaken();
                bench::do_not_optimize(r);
            });
        });
    }());

    // ── compute_merkle_hash ──────────────────────────────────────────
    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();
        ::fixy::BumpArena<DagArena> dag_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 20});
        constexpr uint32_t N = 481;
        const DagRef<RegionNode> region =
            ::foundation::core::with_arena_frame(dag_arena, [&test](auto& frame) noexcept {
                auto ops_run = make_op_run(test.alloc, frame, N);
                bench_rng_state = 0xAAAABBBBCCCCDDDDULL;
                for (uint32_t i = 0; i < N; i++)
                    fill_synthetic_entry(test.alloc, frame, ops_run, i, 2, 1, 1, 4);
                return make_region(test.alloc, frame, ops_run).weaken();
            });
        return bench::run("compute_merkle_hash (RegionNode)", [&] {
            auto h = compute_merkle_hash(*region);
            bench::do_not_optimize(h);
        });
    }());

    // ── build_csr (481 ops, 900 edges) ────────────────────────────────
    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();
        constexpr uint32_t NUM_OPS = 481;
        constexpr uint32_t NUM_EDGES = 900;
        // The arena of the edges ends with this scope, so the report leaves
        // the scope through a variable.
        ::fixy::Option<bench::Report> report{};
        ::fixy::with_bump_arena(test.alloc, Bytes{size_t{1} << 20}, [&](auto& arena) noexcept {
            auto edges_run = arena.array(test.alloc, NUM_EDGES, Edge{});
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<Edge> edges = edges_run.view();
            bench_rng_state = 0x5555666677778888ULL;
            for (Edge& edge : edges) {
                const uint32_t src = static_cast<uint32_t>(bench_rand() % NUM_OPS);
                const uint32_t dst = ::fixy::min(src + 1 + static_cast<uint32_t>(bench_rand() % 5), NUM_OPS - 1);
                edge = Edge{.src = OpIndex{src},
                            .dst = OpIndex{dst},
                            .src_port = 0,
                            .dst_port = 0,
                            .kind = EdgeKind::DATA_FLOW,
                            .pad = 0};
            }
            // One scratch serves each sample.  Its mint reserves the budget and
            // its unmap gives it back, so a scratch in the sample would time
            // two calls of the kernel and the first touch of each page.
            TraceScratch csr_scratch{Bytes{size_t{1} << 16}};
            report = ::fixy::Option<bench::Report>::some(bench::run("build_csr (481 ops, 900 edges)", [&] {
                csr_scratch.arena.with_epoch<TraceGraphPlan>(
                    [&](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                        const TraceGraphRef graph = build_trace_graph(test.alloc, epoch, std::move(graph_slot),
                                                                      TraceGraphShape{.num_ops = NUM_OPS}, edges)
                                                        .expect("the budget of the scratch holds the graph");
                        bench::do_not_optimize(graph);
                    });
            }));
        });
        return std::move(report).expect("the scope of the edges ran the bench");
    }());

    // ── compute_memory_plan (300 slots) ──────────────────────────────
    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();
        constexpr uint32_t NUM_SLOTS = 300;
        ::fixy::HeapArray<TensorSlot> slots =
            ::fixy::mint_heap_array(test.alloc, ::fixy::HeapCount<TensorSlot>::constant<NUM_SLOTS>(), TensorSlot{});
        bench_rng_state = 0x9999AAAABBBBCCCCULL;
        slots = ::fixy::with_mut(std::move(slots), [](auto run) noexcept {
            uint32_t slot_index = 0;
            for (TensorSlot& slot : run) {
                slot.slot_id = SlotId{slot_index};
                slot.birth_op = OpIndex{static_cast<uint32_t>(bench_rand() % 400)};
                slot.death_op = OpIndex{slot.birth_op.raw() + static_cast<uint32_t>(1 + bench_rand() % 80)};
                slot.nbytes = 256 * (1 + bench_rand() % 64);
                slot.dtype = ScalarType::Float;
                slot.device_type = DeviceType::CUDA;
                slot.device_idx = 0;
                slot.is_external = (slot_index < 20);  // first 20 are params
                // The planner writes the offset of each internal slot only, so
                // each external slot keeps the zero of its member initializer.
                CRUCIBLE_BENCH_CHECK(slot.offset_bytes == 0);
                ++slot_index;
            }
        });
        // The planner writes the offsets into the slots, so each run plans a
        // copy of them in an arena of its own.  The tree of the tops is in
        // plan_scratch.
        PlanScratch plan_scratch{Bytes{size_t{1} << 20}};
        return bench::run("compute_memory_plan (300 slots)", [&] {
            ::fixy::BumpArena<DagArena> slot_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 20});
            auto copy_run = slot_arena.array<TensorSlot>(test.alloc, NUM_SLOTS, TensorSlot{});
            // A plain View of an arena run: the View carries no brand of its arena.
            const ::fixy::View<TensorSlot> copy = copy_run.view();
            ::fixy::copy(copy, slots.view()).expect("the copy holds one entry for each slot");
            // The plan is in the arena of the slots, so it ends with them.
            const DagRef<MemoryPlan> plan_storage = slot_arena.make<MemoryPlan>(test.alloc);
            BackgroundThread::PlanTarget const target{};
            plan_scratch.arena.with_epoch(
                [target, alloc = test.alloc, plan_storage, &copy_run](PlanScratch::Epoch& epoch) noexcept {
                    const DagRef<MemoryPlan> plan =
                        BackgroundThread::compute_memory_plan(alloc, target, plan_storage, epoch, copy_run)
                            .expect("the slots of the bench fit in 64 bits");
                    bench::do_not_optimize(plan);
                });
        });
    }());

    // ── compute_memory_plan of 200 to 20,000 ops ─────────────────────
    // Each op makes one tensor, which lives for 1 to 80 ops.  The tensors have
    // one size, as the states of the layers of a model, or 64 sizes.
    const auto add_plan = [&reports](std::uint32_t num_ops, PlanSizes sizes, ::fixy::TextView name) {
        bench::add_report(reports, [num_ops, sizes, name] {
            auto test = ::foundation::effects::testing::test();
            ::fixy::HeapArray<TensorSlot> const slots = make_plan_slots(num_ops, sizes);
            PlanScratch plan_scratch{Bytes{size_t{1} << 24}};
            return bench::run(name, [&] {
                ::fixy::BumpArena<DagArena> slot_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 22});
                auto copy_run = slot_arena.array<TensorSlot>(test.alloc, num_ops, TensorSlot{});
                const ::fixy::View<TensorSlot> copy = copy_run.view();
                ::fixy::copy(copy, slots.view()).expect("the copy holds one entry for each slot");
                const DagRef<MemoryPlan> plan_storage = slot_arena.make<MemoryPlan>(test.alloc);
                plan_scratch.arena.with_epoch(
                    [alloc = test.alloc, plan_storage, &copy_run](PlanScratch::Epoch& epoch) noexcept {
                        const DagRef<MemoryPlan> plan =
                            BackgroundThread::compute_memory_plan(alloc, BackgroundThread::PlanTarget{}, plan_storage,
                                                                  epoch, copy_run)
                                .expect("the slots of the bench fit in 64 bits");
                        bench::do_not_optimize(plan);
                    });
            });
        }());
    };
    add_plan(200, PlanSizes::One, "compute_memory_plan [200 ops, one size]");
    add_plan(200, PlanSizes::Mixed, "compute_memory_plan [200 ops, mixed sizes]");
    add_plan(2000, PlanSizes::One, "compute_memory_plan [2,000 ops, one size]");
    add_plan(2000, PlanSizes::Mixed, "compute_memory_plan [2,000 ops, mixed sizes]");
    add_plan(20000, PlanSizes::One, "compute_memory_plan [20,000 ops, one size]");
    add_plan(20000, PlanSizes::Mixed, "compute_memory_plan [20,000 ops, mixed sizes]");

    // ── build_trace full pipeline (481 synthetic ops) ────────────────
    bench::add_report(reports, [] {
        auto test = ::foundation::effects::testing::test();

        // A TraceRing is 6 MiB and the stack is 8 MiB, so the ring lives
        // on the heap, as it does in Vigil.  The fill and the drain of the
        // ring run in the frames of its Box.
        // Each door of the ring and of the log of the bench opens the side of
        // the door for one call (test/trace_rig.h).
        ::fixy::Box<crucible::test::OpenRing> ring_box = ::fixy::mint_box<crucible::test::OpenRing>(test.alloc);
        crucible::test::OpenLog meta_log{};

        bench_rng_state = 0x1111222233334444ULL;

        // The ops go into the log first, and then into the ring in the frame
        // of its Box, so the frame captures no log.
        FillOps ops{};
        fill_log(meta_log, ops);
        ring_box = ::fixy::with_mut(std::move(ring_box),
                                    [&ops](crucible::test::OpenRing& ring) noexcept { fill_ring(ring, ops); });

        // The bench drains the ring and builds the trace itself, so no stage
        // of the BackgroundThread reads the ring or the log.  The thread
        // holds the sides of a rig of its own, which no stage reads either.
        crucible::test::TraceRig sides{};

        // The five drain buffers are heap arrays: five arrays of 4096 elements
        // on the stack pass the stack-usage budget of 512 kB.
        auto batch =
            ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<TraceRing::Entry, 4096>, test.alloc, TraceRing::Entry{});
        auto meta_batch = ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<MetaIndex, 4096>, test.alloc, MetaIndex{});
        auto scope_batch = ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<ScopeHash, 4096>, test.alloc, ScopeHash{});
        auto callsite_batch =
            ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<CallsiteHash, 4096>, test.alloc, CallsiteHash{});
        auto depth_batch = ::fixy::mint_keyed(::fixy::fixed_heap_array_owner<OpDepth, 4096>, test.alloc, OpDepth{});
        // The first n entries of the five batches are the drained trace.  No
        // later code writes the batches.
        // The drain runs in the frame of the Box of the ring, in the frames of
        // the five batches.
        const uint32_t n = batch.with_mut([&](auto batch_run) noexcept {
            return meta_batch.with_mut([&](auto meta_run) noexcept {
                return scope_batch.with_mut([&](auto scope_run) noexcept {
                    return callsite_batch.with_mut([&](auto callsite_run) noexcept {
                        return depth_batch.with_mut([&](auto depth_run) noexcept {
                            auto [drained, held_ring] =
                                ::fixy::with_mut(std::move(ring_box), [&](crucible::test::OpenRing& ring) noexcept {
                                    return ring.drain(std::move(batch_run), std::move(meta_run), std::move(scope_run),
                                                      std::move(callsite_run), std::move(depth_run));
                                });
                            ring_box = std::move(held_ring);
                            return drained;
                        });
                    });
                });
            });
        });

        auto repopulate_meta_log = [&] {
            meta_log.reset();
            bench_rng_state = 0x1111222233334444ULL;
            for (uint32_t i = 0; i < n; i++) {
                const TraceRing::Entry entry =
                    batch.read(::fixy::Index<4096>::check(i).expect("the drain fills at most the batch"));
                const uint16_t total_metas = static_cast<uint16_t>(entry.num_inputs + entry.num_outputs);
                ::fixy::FixedArray<TensorMeta, 8> metas{};
                for (uint16_t j = 0; j < total_metas && j < 8; j++) {
                    metas.update(::fixy::Index<8>::check(j).expect("the position fits the array"),
                                 [i, j](TensorMeta& meta) noexcept {
                                     const ::fixy::FixedArray<TensorDim, kMaxTensorNDim> zero_lanes =
                                         zero_tensor_dims();
                                     const ::fixy::View<TensorDim const> lanes =
                                         zero_lanes.view().window(0, 4).expect("the rank 4 is at most 8");
                                     meta.set_shape(mint_tensor_shape(TensorSizes{lanes}, TensorStrides{lanes})
                                                        .expect("a shape of rank 4"));
                                     meta.dtype = ScalarType::Float;
                                     meta.device_type = DeviceType::CUDA;
                                     meta.data_ptr = mint_synthetic_data_ptr(
                                         SyntheticAddress{0x7f0000000000ULL + (i * 8 + j) * 0x1000});
                                 });
                }
                // The build reads the metas at the indices in meta_batch, so this call does not
                // use the returned index.
                (void)meta_log.try_append(mint_checked_meta_run(::fixy::View<const TensorMeta>{metas.view()}
                                                                    .window(0, total_metas)
                                                                    .expect("the run fits the array")));
            }
        };

        TraceScratch scratch{Bytes{size_t{1} << 20}};
        // One frame holds the state of the build for each iteration.  The
        // bodies capture the view of the metadata log, and not the
        // BackgroundThread.
        const MetaLogConsumerView log = meta_log.view();

        // The first n rows of the five batches as columns of one count, which
        // the build reads.  The copy runs one time, before the measure.
        // Each init reads its batch through a reference to const: an init of
        // the mint only reads.
        const auto slot_at = [](std::size_t position) noexcept {
            return ::fixy::Index<4096>::check(position).expect("the drain fills at most the batch");
        };
        const TraceOpColumns drained = ::fixy::mint_heap_columns(
            test.alloc, ::fixy::ElementCount{n},
            [&entries = std::as_const(batch), slot_at](std::size_t position) noexcept -> TraceRing::Entry {
                return entries.read(slot_at(position));
            },
            [&starts = std::as_const(meta_batch), slot_at](std::size_t position) noexcept -> MetaIndex {
                return starts.read(slot_at(position));
            },
            [&scopes = std::as_const(scope_batch), slot_at](std::size_t position) noexcept -> ScopeHash {
                return scopes.read(slot_at(position));
            },
            [&callsites = std::as_const(callsite_batch), slot_at](std::size_t position) noexcept -> CallsiteHash {
                return callsites.read(slot_at(position));
            },
            [&depths = std::as_const(depth_batch), slot_at](std::size_t position) noexcept -> OpDepth {
                return depths.read(slot_at(position));
            },
            [](std::size_t /*position*/) noexcept { return OpTail{}; });
        const auto build_drained = [&drained, &log](BackgroundThread::TraceBuildState& state, auto alloc,
                                                    TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot,
                                                    FoldableNumericsHash numerics) noexcept {
            auto built = BackgroundThread::build_trace_from(state, log, alloc, epoch, std::move(graph_slot),
                                                            drained.view(), {}, numerics);
            bench::do_not_optimize(built);
        };

        bench::Report report{};
        crucible::with_background_thread(
            test.alloc, sides.ring_side(), sides.log_side(), {},
            [&](BackgroundThread const& /*bg*/, auto stopped) noexcept {
                FoldableNumericsHash const numerics = stopped.numerics();
                const auto measure = [&repopulate_meta_log, &scratch, &build_drained, &test,
                                      numerics](BackgroundThread::TraceBuildState& state) noexcept {
                    return bench::run("build_trace (481 ops, full pipeline)", [&] {
                        repopulate_meta_log();
                        scratch.arena.with_epoch<TraceGraphPlan>(
                            [&state, &build_drained, alloc = test.alloc, numerics](TraceScratch::Epoch& epoch,
                                                                                   TraceGraphSlot graph_slot) noexcept {
                                build_drained(state, alloc, epoch, std::move(graph_slot), numerics);
                            });
                    });
                };
                report = stopped.with_trace_build_state(measure);
            });
        return report;
    }());

    // ── Optional: build_trace from real .crtrace argv paths ──────────
    for (std::size_t position = 1; position < arguments.size(); ++position) {
        const ::fixy::CText path = arguments.get(position).expect("a position below the count holds an argument");
        bench::add_report(reports, [path_view = path.view()] {
            auto test = ::foundation::effects::testing::test();
            // A path that fails the path check, such as a relative path, counts
            // as a file that does not open.
            auto sanitized_path =
                ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(path_view));
            auto loaded_trace =
                sanitized_path.is_ok()
                    ? load_named_trace(std::move(sanitized_path).expect("the path passed the check"))
                    : ::fixy::Result<LoadedTrace, TraceLoadError>{::fixy::err(TraceLoadError::OpenFailed)};
            // A trace that does not load gives a row with no sample, so the
            // table shows the skip and no timed loop runs an empty body.
            if (loaded_trace.is_err()) {
                ::fixy::report(::fixy::Sink::Err, "[skip] could not load {}\n", path_view);
                bench::Report skipped{};
                skipped.name = bench::name_of("build_trace (skipped — load fail)");
                return skipped;
            }
            const LoadedTrace trace =
                std::move(loaded_trace).expect("the load holds a trace after the check of its error");
            ::fixy::report(::fixy::Sink::Err, "[trace] {}: {} ops, {} metas\n", path_view, trace.ops.size(),
                           trace.num_metas);

            crucible::test::OpenLog meta_log{};

            // The thread holds the sides of a rig of its own, which no stage
            // reads: the bench builds each trace from its own log.
            crucible::test::TraceRig sides{};
            // The block takes 256 bytes for each op, and at least 1 MiB.  The
            // floor is a constant, and the bytes of the ops above the floor
            // are the part of run time.
            constexpr size_t kFloorBytes = size_t{1} << 20;
            constexpr ::fixy::ArenaBlockSize kFloor{Bytes{kFloorBytes}};
            const size_t op_bytes = trace.ops.size() * 256;
            TraceScratch scratch{kFloor.plus(Bytes{op_bytes - ::fixy::min(op_bytes, kFloorBytes)})};
            // The bodies capture the view of the metadata log, and not the
            // BackgroundThread.
            const MetaLogConsumerView log = meta_log.view();
            bench::Report report{};
            crucible::with_background_thread(
                test.alloc, sides.ring_side(), sides.log_side(), {},
                [&](BackgroundThread const& /*bg*/, auto stopped) noexcept {
                    FoldableNumericsHash const numerics = stopped.numerics();
                    const auto measure = [&meta_log, &log, &scratch, &trace, &test, path_view,
                                          numerics](BackgroundThread::TraceBuildState& state) noexcept {
                        const auto name =
                            bench::format_name("build_trace ({} ops, from {})", trace.ops.size(), path_view);
                        return bench::run(name, [&] {
                            const LoadedTrace& loaded = trace;
                            bench::refill_meta_log(meta_log, loaded);
                            scratch.arena.with_epoch<TraceGraphPlan>(
                                [&state, &log, alloc = test.alloc, &loaded,
                                 numerics](TraceScratch::Epoch& epoch, TraceGraphSlot graph_slot) noexcept {
                                    auto built = BackgroundThread::build_trace_from(
                                        state, log, alloc, epoch, std::move(graph_slot), loaded.ops.view(),
                                        loaded.tails.view(), numerics);
                                    bench::do_not_optimize(built);
                                });
                        });
                    };
                    report = stopped.with_trace_build_state(measure);
                });
            return report;
        }());
    }

    bench::emit_reports_text(reports.view());

    // Scaling check: content_hash goes 8 → 481 → 1110 ops.
    // Expected roughly linear since every op does the same work.
    const bench::Report& hash_8 = *reports.get(0).expect("the content_hash row of 8 ops");
    const bench::Report& hash_481 = *reports.get(1).expect("the content_hash row of 481 ops");
    bench::print("\n=== compare — content_hash scaling ===\n");
    bench::print("  481 / 8   (expect ~60×):\n  ");
    bench::compare(hash_8, hash_481).print_text();
    bench::print("  1110 / 481 (expect ~2.3×):\n  ");
    bench::compare(hash_481, *reports.get(2).expect("the content_hash row of 1110 ops")).print_text();

    bench::emit_reports_json(reports.view(), json);
    return 0;
}

}  // namespace

int main() { return run_bench(::fixy::os::args()); }
