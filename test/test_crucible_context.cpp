#include <crucible/CrucibleContext.h>
#include <crucible/BackgroundThread.h>
#include <crucible/ForegroundCtx.h>
#include <foundation/effects/Effect.h>
#include "context_rig.h"
#include "entry_arrays.h"
#include "foundation/limited_child.h"
#include "plan_rig.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include "tensor_data.h"
#include "test_harness.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

// The test of one refusal of an address door, for is_some_and of the error.
[[nodiscard]] constexpr auto is_refusal(crucible::AddressRefusal expected) noexcept {
    return [expected](crucible::AddressRefusal const& refusal) noexcept { return refusal == expected; };
}

}  // namespace

using crucible::DagArena;
using crucible::CrucibleContext;
using crucible::ActivationRefusal;
using crucible::ContextMode;
using crucible::ReplayStatus;
using crucible::RegionNode;
using crucible::TraceNodeKind;
using crucible::TraceEntry;
using crucible::TensorSlot;
using crucible::MemoryPlan;
using crucible::SlotId;
using crucible::OpIndex;
using crucible::ScalarType;
using crucible::DeviceType;
using crucible::Layout;
using crucible::SchemaHash;
using crucible::ShapeHash;

// The views of the replay chain are minted on the thread that holds a
// Vigil's producer claim.  These tests run the context without a Vigil,
// so they take that context from the test door.
static constexpr crucible::VigilFgCtx kVigilForeground = ::foundation::effects::testing::foreground<crucible::Vigil>();

// A region of count ops and a plan, which one frame on the arena builds.  The
// frame makes the ops and gives the frame and the run of the ops to fill,
// which fills the ops and gives the plan of the region in the frame.  The
// other fields of the region keep their defaults, so the hashes stay zero.
template <class Fill>
static crucible::DagRef<RegionNode> build_region(::foundation::effects::Alloc alloc, ::fixy::BumpArena<DagArena>& arena,
                                                 size_t count, Fill const& fill) {
    return ::foundation::core::with_arena_frame(arena, [alloc, count, &fill](auto& frame) noexcept {
        auto ops_run = frame.template build_array<TraceEntry>(alloc, ::fixy::ElementCount{count},
                                                              [](::fixy::RunStart) noexcept { return TraceEntry{}; });
        const auto plan = fill(frame, ops_run);
        const auto region = crucible::mint_dag_node<RegionNode>(alloc, frame);
        frame.store(region, &RegionNode::ops, ops_run);
        frame.store(region, &RegionNode::plan, plan);
        return region.weaken();
    });
}

// A region of count ops with each field at its default and no plan.
static crucible::DagRef<RegionNode> build_region_with_no_plan(::foundation::effects::Alloc alloc,
                                                              ::fixy::BumpArena<DagArena>& arena, size_t count) {
    return ::foundation::core::with_arena_frame(arena, [alloc, count](auto& frame) noexcept {
        auto ops_run = frame.template build_array<TraceEntry>(alloc, ::fixy::ElementCount{count},
                                                              [](::fixy::RunStart) noexcept { return TraceEntry{}; });
        const auto region = crucible::mint_dag_node<RegionNode>(alloc, frame);
        frame.store(region, &RegionNode::ops, ops_run);
        return region.weaken();
    });
}

static auto g_test = ::foundation::effects::testing::test();

// The inputs of the op at position of the run: slot_ids, with the zero
// metadata and no producer for each input, in the arena of the frame.  The
// context reads only the slot ids.
template <class Fresh>
static void set_input_slots(crucible::DagFrame<Fresh>& frame, crucible::DagFrameRun<TraceEntry, Fresh>& ops_run,
                            std::size_t position,
                            std::type_identity_t<crucible::DagFrameRun<SlotId const, Fresh>> slot_ids) {
    crucible::test::set_input_slots(g_test.alloc, frame, crucible::hold_op(ops_run, position), slot_ids);
}

// The outputs of the op at position of the run: slot_ids, with the zero
// metadata for each output, in the arena of the frame.
template <class Fresh>
static void set_output_slots(crucible::DagFrame<Fresh>& frame, crucible::DagFrameRun<TraceEntry, Fresh>& ops_run,
                             std::size_t position,
                             std::type_identity_t<crucible::DagFrameRun<SlotId const, Fresh>> slot_ids) {
    crucible::test::set_output_slots(g_test.alloc, frame, crucible::hold_op(ops_run, position), slot_ids);
}

// Every slot is internal and 256 bytes wide, so slot i sits at offset
// i * 256 and no two slots overlap.  The plan and its slots are in the arena
// of the frame.
template <class Fresh>
static crucible::DagFrameRef<MemoryPlan, Fresh> make_simple_plan(::foundation::effects::Alloc alloc,
                                                                 crucible::DagFrame<Fresh>& frame,
                                                                 crucible::DagFrameRun<TensorSlot, Fresh>& slots_run) {
    ::fixy::ArenaRun<TensorSlot, DagArena> slots = slots_run.weaken();
    const uint32_t n = static_cast<uint32_t>(slots.size());
    uint32_t i = 0;
    for (TensorSlot& slot : slots.view()) {
        slot = {.offset_bytes = i * 256,
                .nbytes = 256,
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
        ++i;
    }
    const auto plan = frame.template make<MemoryPlan>(alloc);
    frame.store(plan, &MemoryPlan::slots, slots_run);
    plan->num_external = 0;
    plan->pool_bytes = n * 256;
    plan->device_type = DeviceType::CPU;
    plan->device_idx = 0;
    return plan;
}

static void test_initial_state() {
    crucible::test::LeaseRig rig{::foundation::effects::testing::test().alloc};
    CrucibleContext ctx{::foundation::effects::testing::test().alloc, rig.held};

    CRUCIBLE_TEST_ASSERT(kTest, ctx.mode() == ContextMode::RECORD);
    CRUCIBLE_TEST_ASSERT(kTest, ctx.is_recording());
    CRUCIBLE_TEST_ASSERT(kTest, !ctx.is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.compiled_iterations() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::holds_no_region(ctx));
    // A context that records has no replay to stop, so a divergence that no
    // guard saw stops nothing and counts nothing.
    CRUCIBLE_TEST_ASSERT(kTest, !ctx.deactivate_on_divergence());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 0 && ctx.is_recording());

    ::fixy::check::pass(kTest, "  test_initial_state: PASSED\n");
}

static void test_activate() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region =
        build_region(test.alloc, arena, 2, [&test](auto& frame, auto& ops_run) noexcept {
            auto out = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 2> const ops =
                ops_run.view().template window<2>(0).expect("the run holds two ops");
            ops.at(::foundation::core::index<0>()).schema_hash = SchemaHash{100};
            ops.at(::foundation::core::index<0>()).shape_hash = ShapeHash{200};
            set_output_slots(frame, ops_run, 0, out);
            ops.at(::foundation::core::index<1>()).schema_hash = SchemaHash{101};
            ops.at(::foundation::core::index<1>()).shape_hash = ShapeHash{201};
            set_output_slots(frame, ops_run, 1, out);

            auto slots_run = frame.array(test.alloc, std::size_t{1}, TensorSlot{});
            return make_simple_plan(test.alloc, frame, slots_run);
        });

    crucible::test::LeaseRig rig{test.alloc, region};
    CrucibleContext ctx{test.alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());

    CRUCIBLE_TEST_ASSERT(kTest, ctx.mode() == ContextMode::COMPILED);
    CRUCIBLE_TEST_ASSERT(kTest, ctx.is_compiled());
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, region));
    // The activation takes the table of the slots alone.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.pool().is_planned() && !ctx.pool().is_backed() && ctx.pool().block_bytes() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, ctx.engine().is_initialized());

    ::fixy::check::pass(kTest, "  test_activate: PASSED\n");
}

// A region with no memory plan cannot be activated, because the
// replay has no pool to hand out pointers from.
static void test_activate_no_plan() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region = build_region_with_no_plan(test.alloc, arena, 1);

    crucible::test::LeaseRig rig{test.alloc, region};
    CrucibleContext ctx{test.alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).err() == ::fixy::some(ActivationRefusal::no_plan));
    CRUCIBLE_TEST_ASSERT(kTest, ctx.is_recording());
    // A refused activation takes no lease, and a region with no plan asks for
    // no storage.
    CRUCIBLE_TEST_ASSERT(kTest, !ctx.active_lease().is_held());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.storage_refusals() == 0);

    ::fixy::check::pass(kTest, "  test_activate_no_plan: PASSED\n");
}

static void test_full_replay() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region =
        build_region(test.alloc, arena, 2, [&test](auto& frame, auto& ops_run) noexcept {
            auto out0 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            auto out1 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{1});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 2> const ops =
                ops_run.view().template window<2>(0).expect("the run holds two ops");
            ops.at(::foundation::core::index<0>()).schema_hash = SchemaHash{100};
            ops.at(::foundation::core::index<0>()).shape_hash = ShapeHash{200};
            set_output_slots(frame, ops_run, 0, out0);

            ops.at(::foundation::core::index<1>()).schema_hash = SchemaHash{101};
            ops.at(::foundation::core::index<1>()).shape_hash = ShapeHash{201};
            set_output_slots(frame, ops_run, 1, out1);

            auto slots_run = frame.array(test.alloc, std::size_t{2}, TensorSlot{});
            return make_simple_plan(test.alloc, frame, slots_run);
        });

    crucible::test::LeaseRig rig{test.alloc, region};
    CrucibleContext ctx{test.alloc, rig.held};
    // A context that records gives no address, and the call ends nothing.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.read_slot_address(crucible::OutputPosition{0})
                                    .err()
                                    .is_some_and(is_refusal(crucible::AddressRefusal::NotReplaying)));
    CRUCIBLE_TEST_ASSERT(kTest, ctx.back_pool().err().is_some_and(is_refusal(crucible::AddressRefusal::NotReplaying)));
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    // No op of the region matched yet, so the context has no op to answer for,
    // and the refused read takes no block.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.read_slot_address(crucible::InputPosition{0})
                                    .err()
                                    .is_some_and(is_refusal(crucible::AddressRefusal::NoMatchedOp)));
    CRUCIBLE_TEST_ASSERT(kTest, !ctx.pool().is_backed());
    static_cast<void>(crucible::test::back_pool(ctx));

    // The gate of the scope refuses a body that reaches the context, so the
    // body reads the context through the scope.
    const auto replayed = ctx.with_compiled([](crucible::CompiledScope& scope) noexcept {
        CrucibleContext const& context = scope.context();
        const auto backed = crucible::test::backed_pool_of(scope);
        constexpr crucible::OutputPosition first_output{0};
        const crucible::ReplayStep step = scope.advance(SchemaHash{100}, ShapeHash{200});
        CRUCIBLE_TEST_ASSERT(kTest, step.status() == ReplayStatus::MATCH);
        // The proof of the match gives the address of the slot with no refusal.
        const crucible::MatchedOp op0 = scope.matched_op(step).expect("a MATCH step gives the proof of its op");
        CRUCIBLE_TEST_ASSERT(kTest, scope.resolve_slot_address(op0, first_output, backed)
                                        == context.pool().slot_ptr(SlotId{0}, backed));
        // Op 0 has one output and no input.  A position past them gives its
        // refusal, and the replay goes on.
        CRUCIBLE_TEST_ASSERT(kTest, scope.resolve_slot_address(crucible::OutputPosition{1}, backed)
                                        .err()
                                        .is_some_and(is_refusal(crucible::AddressRefusal::NoPosition)));
        CRUCIBLE_TEST_ASSERT(kTest, scope.resolve_slot_address(crucible::InputPosition{0}, backed)
                                        .err()
                                        .is_some_and(is_refusal(crucible::AddressRefusal::NoPosition)));
        const ::fixy::Option<::fixy::RunAddress> p0 =
            scope.resolve_slot_address(first_output, backed).expect("op 0 has an output");
        CRUCIBLE_TEST_ASSERT(kTest, p0 == context.pool().slot_ptr(SlotId{0}, backed));

        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{101}, ShapeHash{201}).status() == ReplayStatus::COMPLETE);
        CRUCIBLE_TEST_ASSERT(kTest, context.compiled_iterations() == 1);

        // The rewind is lazy, so after COMPLETE the position still sits on
        // the final op and its output pointer is still readable.
        const ::fixy::Option<::fixy::RunAddress> p1 =
            scope.resolve_slot_address(first_output, backed).expect("op 1 has an output");
        CRUCIBLE_TEST_ASSERT(kTest, p1 == context.pool().slot_ptr(SlotId{1}, backed));

        CRUCIBLE_TEST_ASSERT(kTest, context.is_compiled());
        // The rewind after COMPLETE puts the cursor at the first op, so the
        // next advance reads the first op of the region.
        CRUCIBLE_TEST_ASSERT(kTest, context.engine().ops_matched() == 0);

        // The next advance matches the first op of the region again.
        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{100}, ShapeHash{200}).status() == ReplayStatus::MATCH);
        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{101}, ShapeHash{201}).status() == ReplayStatus::COMPLETE);
    });
    CRUCIBLE_TEST_ASSERT(kTest, replayed.is_some());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.compiled_iterations() == 2);

    ::fixy::check::pass(kTest, "  test_full_replay: PASSED\n");
}

static void test_divergence() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region =
        build_region(test.alloc, arena, 3, [&test](auto& frame, auto& ops_run) noexcept {
            auto out = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry> const ops = ops_run.view();
            for (uint32_t i = 0; i < 3; i++) {
                TraceEntry& op = *ops.get(i).expect("i is below the count of ops");
                op.schema_hash = SchemaHash{100 + i};
                op.shape_hash = ShapeHash{200 + i};
                set_output_slots(frame, ops_run, i, out);
            }

            auto slots_run = frame.array(test.alloc, std::size_t{1}, TensorSlot{});
            return make_simple_plan(test.alloc, frame, slots_run);
        });

    crucible::test::LeaseRig rig{test.alloc, region};
    CrucibleContext ctx{test.alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());

    const auto replayed = ctx.with_compiled([](crucible::CompiledScope& scope) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{100}, ShapeHash{200}).status() == ReplayStatus::MATCH);
        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{999}, ShapeHash{201}).status() == ReplayStatus::DIVERGED);
    });
    CRUCIBLE_TEST_ASSERT(kTest, replayed.is_some());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 1);
    // A divergence does not switch modes.  Falling back is the caller's
    // decision.  The stop of a divergence that no guard saw stops the replay
    // and counts one more divergence.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.is_compiled());

    CRUCIBLE_TEST_ASSERT(kTest, ctx.deactivate_on_divergence());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, ctx.is_recording());
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::holds_no_region(ctx));
    // The guard ended its lease.
    CRUCIBLE_TEST_ASSERT(kTest, !ctx.active_lease().is_held());

    ::fixy::check::pass(kTest, "  test_divergence: PASSED\n");
}

static void test_reactivate() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region_a =
        build_region(test.alloc, arena, 1, [&test](auto& frame, auto& ops_a_run) noexcept {
            auto out = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 1> const ops_a =
                ops_a_run.view().template window<1>(0).expect("the run holds one op");
            ops_a.at(::foundation::core::index<0>()).schema_hash = SchemaHash{10};
            ops_a.at(::foundation::core::index<0>()).shape_hash = ShapeHash{20};
            set_output_slots(frame, ops_a_run, 0, out);

            auto slots_a_run = frame.array(test.alloc, std::size_t{1}, TensorSlot{});
            return make_simple_plan(test.alloc, frame, slots_a_run);
        });

    // The second region shares no hash with the first, so a stale guard
    // would diverge rather than silently match.
    const crucible::DagRef<RegionNode> region_b =
        build_region(test.alloc, arena, 2, [&test](auto& frame, auto& ops_b_run) noexcept {
            auto out_b0 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            auto out_b1 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{1});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 2> const ops_b =
                ops_b_run.view().template window<2>(0).expect("the run holds two ops");
            ops_b.at(::foundation::core::index<0>()).schema_hash = SchemaHash{30};
            ops_b.at(::foundation::core::index<0>()).shape_hash = ShapeHash{40};
            set_output_slots(frame, ops_b_run, 0, out_b0);
            ops_b.at(::foundation::core::index<1>()).schema_hash = SchemaHash{31};
            ops_b.at(::foundation::core::index<1>()).shape_hash = ShapeHash{41};
            set_output_slots(frame, ops_b_run, 1, out_b1);

            auto slots_b_run = frame.array(test.alloc, std::size_t{2}, TensorSlot{});
            return make_simple_plan(test.alloc, frame, slots_b_run);
        });

    crucible::test::LeaseRig rig{test.alloc, region_a};
    crucible::HeldRegions::Holder second{};
    crucible::test::lease_region(rig.held, second, region_b);
    CrucibleContext ctx{test.alloc, rig.held};

    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    const auto first_status = ctx.with_compiled(
        [](crucible::CompiledScope& scope) noexcept { return scope.advance(SchemaHash{10}, ShapeHash{20}).status(); });
    CRUCIBLE_TEST_ASSERT(kTest, first_status == ::fixy::some(ReplayStatus::COMPLETE));
    CRUCIBLE_TEST_ASSERT(kTest, ctx.compiled_iterations() == 1);

    // Activating the second region deactivates the first implicitly.  Each
    // activation takes a mutable name of the context, which no body reaches,
    // so the replays sit in scopes that end before the next activation.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(second).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, region_b));
    // The guard holds the lease of the second region.  The counts of the
    // leases of a guard are the tests of crucible/HeldRegions.h.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.active_lease().is_held());
    const auto is_replayed = ctx.with_compiled([](crucible::CompiledScope& scope) noexcept {
        return scope.advance(SchemaHash{30}, ShapeHash{40}).status() == ReplayStatus::MATCH
            && scope.advance(SchemaHash{31}, ShapeHash{41}).status() == ReplayStatus::COMPLETE;
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_replayed == ::fixy::some(true));
    CRUCIBLE_TEST_ASSERT(kTest, ctx.compiled_iterations() == 2);

    ::fixy::check::pass(kTest, "  test_reactivate: PASSED\n");
}

static void test_external_slots() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region =
        build_region(test.alloc, arena, 1, [&test](auto& frame, auto& ops_run) noexcept {
            auto out = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            auto in = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{1});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 1> const ops = ops_run.view().template window<1>(0).expect("the run holds one op");
            ops.at(::foundation::core::index<0>()).schema_hash = SchemaHash{50};
            ops.at(::foundation::core::index<0>()).shape_hash = ShapeHash{60};
            set_output_slots(frame, ops_run, 0, out);
            set_input_slots(frame, ops_run, 0, in);

            auto slots_run = frame.array(test.alloc, std::size_t{2}, TensorSlot{});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TensorSlot, 2> const slots =
                slots_run.view().template window<2>(0).expect("the run holds two slots");
            slots.at(::foundation::core::index<0>()) = {.offset_bytes = 0,
                                                        .nbytes = 256,
                                                        .birth_op = OpIndex{0},
                                                        .death_op = OpIndex{1},
                                                        .dtype = ScalarType::Float,
                                                        .device_type = DeviceType::CPU,
                                                        .device_idx = 0,
                                                        .layout = Layout::Strided,
                                                        .is_external = false,
                                                        .pad = {},
                                                        .slot_id = SlotId{0},
                                                        .pad2 = {}};
            slots.at(::foundation::core::index<1>()) = {.offset_bytes = 0,
                                                        .nbytes = 128,
                                                        .birth_op = OpIndex{0},
                                                        .death_op = OpIndex{1},
                                                        .dtype = ScalarType::Float,
                                                        .device_type = DeviceType::CPU,
                                                        .device_idx = 0,
                                                        .layout = Layout::Strided,
                                                        .is_external = true,
                                                        .pad = {},
                                                        .slot_id = SlotId{1},
                                                        .pad2 = {}};

            const auto plan = frame.template make<MemoryPlan>(test.alloc);
            frame.store(plan, &MemoryPlan::slots, slots_run);
            plan->num_external = 1;
            plan->pool_bytes = 256;
            plan->device_type = DeviceType::CPU;
            plan->device_idx = 0;
            return plan;
        });

    crucible::test::LeaseRig rig{::foundation::effects::testing::test().alloc, region};
    CrucibleContext ctx{::foundation::effects::testing::test().alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());

    alignas(256) char fake_param[128]{};
    const crucible::TensorData param_data = crucible::test::host_data(fake_param);
    const auto status = ctx.with_compiled([param_data](crucible::CompiledScope& scope) noexcept {
        scope.register_external(SlotId{1}, param_data).expect("the plan marks slot 1 external");
        return scope.advance(SchemaHash{50}, ShapeHash{60}).status();
    });
    CRUCIBLE_TEST_ASSERT(kTest, status == ::fixy::some(ReplayStatus::COMPLETE));
    // The registration is checked through the pool, which is where an
    // external pointer has to land for any op to resolve it.
    // It stands before the block, and it stays when the pool gets its block.
    CRUCIBLE_TEST_ASSERT(kTest, !ctx.pool().is_backed());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.read_external_data(SlotId{1}) == ::fixy::some(param_data));
    const auto backed = crucible::test::back_pool(ctx);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::host_ptr(ctx.pool().slot_ptr(SlotId{1}, backed)) == fake_param);

    ::fixy::check::pass(kTest, "  test_external_slots: PASSED\n");
}

// The count of a block of external bytes: 64 bytes at the alignment of an
// external block.
static ::fixy::BlockBytes<crucible::kExternalBlockAlignment> make_external_bytes() {
    return ::fixy::BlockBytes<crucible::kExternalBlockAlignment>::constant<64>();
}

// A position of the list of the blocks of a scope, which holds a block or no
// block.
using HeldBlock = ::fixy::Option<::crucible::ExternalBlock>;

// A region of two ops and two slots.  Op 0 reads slot 1 and writes slot 0,
// and op 1 writes slot 0.  With both_ops, op 1 reads slot 1 too.  The plan
// marks slot 1 external, or puts it in the pool.
enum class SlotOneReads : uint8_t {
    first_op,
    both_ops,
};
static crucible::DagRef<RegionNode> make_region_reading_slot_one(::fixy::BumpArena<DagArena>& arena, bool is_external,
                                                                 SchemaHash last_schema,
                                                                 SlotOneReads reads = SlotOneReads::first_op) {
    return build_region(g_test.alloc, arena, 2, [is_external, last_schema, reads](auto& frame, auto& ops_run) noexcept {
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<TraceEntry, 2> const ops = ops_run.view().template window<2>(0).expect("the run holds two ops");
        TraceEntry& first = ops.at(::foundation::core::index<0>());
        first.schema_hash = SchemaHash{50};
        first.shape_hash = ShapeHash{60};
        set_input_slots(frame, ops_run, 0, ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{1}));
        set_output_slots(frame, ops_run, 0, ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{0}));
        TraceEntry& last = ops.at(::foundation::core::index<1>());
        last.schema_hash = last_schema;
        last.shape_hash = ShapeHash{61};
        if (reads == SlotOneReads::both_ops)
            set_input_slots(frame, ops_run, 1, ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{1}));
        set_output_slots(frame, ops_run, 1, ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{0}));

        auto slots_run = frame.array(g_test.alloc, std::size_t{2}, TensorSlot{});
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<TensorSlot, 2> const slots =
            slots_run.view().template window<2>(0).expect("the run holds two slots");
        const auto plan = make_simple_plan(g_test.alloc, frame, slots_run);
        slots.at(::foundation::core::index<1>()).is_external = is_external;
        plan->num_external = is_external ? 1 : 0;
        return plan;
    });
}

// The address form of the register door reads the plan of the active region.
// A slot that one region marks external is a pooled slot of another region,
// and the door refuses it there, so the slot keeps the window of the pool.
static void test_register_external_refusals() {
    using crucible::ExternalRefusal;
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<RegionNode> external_region = make_region_reading_slot_one(arena, true, SchemaHash{51});
    const crucible::DagRef<RegionNode> pooled_region = make_region_reading_slot_one(arena, false, SchemaHash{51});
    ::crucible::ExternalBlock owner = ::foundation::mint_aligned_bytes_zeroed(g_test.alloc, make_external_bytes());
    const ::fixy::RunAddress given = ::fixy::mint_run_address(owner.view(), 0).expect("the block holds 64 bytes");
    const crucible::TensorData data{given, crucible::kHostDevice};

    crucible::test::LeaseRig rig{g_test.alloc, external_region};
    crucible::HeldRegions::Holder pooled{};
    crucible::test::lease_region(rig.held, pooled, pooled_region);
    CrucibleContext ctx{g_test.alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    const auto refused_on_external = ctx.with_compiled([data](crucible::CompiledScope& scope) noexcept {
        const auto refusal_of = [&scope, data](SlotId sid) noexcept {
            return scope.register_external(sid, data).err();
        };
        CRUCIBLE_TEST_ASSERT(kTest, refusal_of(SlotId{1}).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, refusal_of(SlotId{0}) == ::fixy::some(ExternalRefusal::PooledSlot));
        CRUCIBLE_TEST_ASSERT(kTest, refusal_of(SlotId{2}) == ::fixy::some(ExternalRefusal::OutsidePlan));
        CRUCIBLE_TEST_ASSERT(kTest, refusal_of(SlotId{}) == ::fixy::some(ExternalRefusal::OutsidePlan));
    });
    CRUCIBLE_TEST_ASSERT(kTest, refused_on_external.is_some());
    {
        const auto backed = crucible::test::back_pool(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, ctx.pool().slot_ptr(SlotId{1}, backed) == ::fixy::some(given));
    }

    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(pooled).is_ok());
    {
        const auto backed = crucible::test::back_pool(ctx);
        const ::fixy::Option<::fixy::RunAddress> planned = ctx.pool().slot_ptr(SlotId{1}, backed);
        CRUCIBLE_TEST_ASSERT(kTest, planned.is_some() && !(planned == ::fixy::some(given)));
        const auto refusal = ctx.with_compiled(
            [data](crucible::CompiledScope& scope) noexcept { return scope.register_external(SlotId{1}, data).err(); });
        CRUCIBLE_TEST_ASSERT(kTest, refusal == ::fixy::some(::fixy::some(ExternalRefusal::PooledSlot)));
        CRUCIBLE_TEST_ASSERT(kTest, ctx.pool().slot_ptr(SlotId{1}, backed) == planned);
    }

    ::fixy::check::pass(kTest, "  test_register_external_refusals: PASSED\n");
}

// The guard of a context takes its lease in the table of the context.  A
// source of a different table names no lease of that table, so the activation
// ends the process before the guard can name a region.
static void test_a_source_of_a_different_table_ends_the_process() {
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
            const crucible::DagRef<RegionNode> region = make_region_reading_slot_one(arena, false, SchemaHash{51});
            crucible::test::LeaseRig other{g_test.alloc, region};
            crucible::test::LeaseRig rig{g_test.alloc};
            CrucibleContext ctx{g_test.alloc, rig.held};
            static_cast<void>(ctx.activate(other.source()).is_ok());
        },
        ::fixy::TextView{"the source of an activation holds a lease of the table of the context"});
    ::fixy::check::pass(kTest, "  test_a_source_of_a_different_table_ends_the_process: PASSED\n");
}

// The list of the external reads belongs to the active region.  Each change
// of the active region drops it, so a bind of the next region reads no slot
// of the region before it.
static void test_external_reads_follow_the_region() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{8192});
    const crucible::DagRef<RegionNode> external_region = make_region_reading_slot_one(arena, true, SchemaHash{51});
    const crucible::DagRef<RegionNode> pooled_region = make_region_reading_slot_one(arena, false, SchemaHash{51});
    const crucible::DagRef<RegionNode> pooled_alternate = make_region_reading_slot_one(arena, false, SchemaHash{52});

    // Two live ops of one input, each with its own data.
    ::crucible::ExternalBlock owner = ::foundation::mint_aligned_bytes_zeroed(g_test.alloc, make_external_bytes());
    const ::fixy::RunAddress first_data = ::fixy::mint_run_address(owner.view(), 0).expect("the block holds 64 bytes");
    const ::fixy::RunAddress second_data =
        ::fixy::mint_run_address(owner.view(), 32).expect("the block holds 64 bytes");
    ::fixy::FixedArray<crucible::TensorMeta, 1> first_metas{};
    ::fixy::FixedArray<crucible::TensorMeta, 1> second_metas{};
    first_metas.update(::fixy::index<0>(), [first_data](crucible::TensorMeta& record) noexcept {
        record.data_ptr = crucible::external_data_ptr(::foundation::core::foreign_pointer(first_data));
    });
    second_metas.update(::fixy::index<0>(), [second_data](crucible::TensorMeta& record) noexcept {
        record.data_ptr = crucible::external_data_ptr(::foundation::core::foreign_pointer(second_data));
    });
    const crucible::SealedRecords<1> first_records{crucible::test::record_list_of(first_metas, 1)};
    const crucible::SealedRecords<1> second_records{crucible::test::record_list_of(second_metas, 1)};
    // Each live op has the schema hash of the regions, which the trust
    // ladder admits.
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = SchemaHash{51};
    entry.num_inputs = 1;
    auto const sealed_entry = crucible::test::seal_entry(entry);
    const crucible::ValidatedOp first_op = crucible::test::certify_synthetic_op(sealed_entry, first_records);
    const crucible::ValidatedOp second_op = crucible::test::certify_synthetic_op(sealed_entry, second_records);

    // A live op with the record of one output and no input.  Its inputs are
    // the empty prefix of its records.
    crucible::TraceRing::Entry output_entry{};
    output_entry.schema_hash = SchemaHash{51};
    output_entry.num_outputs = 1;
    auto const sealed_output_entry = crucible::test::seal_entry(output_entry);
    const crucible::ValidatedOp output_op = crucible::test::certify_synthetic_op(sealed_output_entry, first_records);
    CRUCIBLE_TEST_ASSERT(kTest, first_op.input_records().size() == 1u);
    CRUCIBLE_TEST_ASSERT(kTest, output_op.metas().size() == 1u);
    CRUCIBLE_TEST_ASSERT(kTest, output_op.input_records().size() == 0u);

    // Each region takes its lease before the context binds the table, and the
    // alternate region an entry of the cache, which the switch takes.
    crucible::test::LeaseRig rig{g_test.alloc, external_region};
    crucible::HeldRegions::Holder pooled{};
    crucible::test::lease_region(rig.held, pooled, pooled_region);
    crucible::HeldRegions::Holder alternate_source{};
    crucible::test::lease_region(rig.held, alternate_source, pooled_alternate);
    crucible::RegionCache cache{};
    cache.insert(rig.held, alternate_source);
    const crucible::RegionCache::Slot alternate =
        cache.find(pooled_alternate->content_hash).expect("the cache holds the alternate region");
    CrucibleContext ctx{g_test.alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    static_cast<void>(crucible::test::back_pool(ctx));
    const auto first_reads = ctx.with_compiled(
        [&first_op, &second_op, &output_op, first_data, second_data](crucible::CompiledScope& scope) noexcept {
            CrucibleContext const& context = scope.context();
            const auto backed = crucible::test::backed_pool_of(scope);
            const auto held = [&context, &backed] noexcept { return context.pool().slot_ptr(SlotId{1}, backed); };
            // The activation lists no read.
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, first_op));
            CRUCIBLE_TEST_ASSERT(kTest, held().is_none());
            // The list holds the read of input 0 of op 0.  A live op with no
            // input has no record for it, and its output record binds nothing.
            scope.list_external_reads(OpIndex{0});
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, output_op));
            CRUCIBLE_TEST_ASSERT(kTest, held().is_none());
            scope.rewind_external_reads();
            // The list holds the one read of op 0, and a rewind gives it again.
            scope.list_external_reads(OpIndex{0});
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, first_op));
            CRUCIBLE_TEST_ASSERT(kTest, held() == ::fixy::some(first_data));
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{1}, second_op));
            CRUCIBLE_TEST_ASSERT(kTest, held() == ::fixy::some(first_data));
            scope.rewind_external_reads();
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, second_op));
            CRUCIBLE_TEST_ASSERT(kTest, held() == ::fixy::some(second_data));
            // A list that resumes at op 1 gives no read of op 0.
            scope.list_external_reads(OpIndex{1});
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, first_op));
            CRUCIBLE_TEST_ASSERT(kTest, held() == ::fixy::some(second_data));
            scope.rewind_external_reads();
        });
    CRUCIBLE_TEST_ASSERT(kTest, first_reads.is_some());

    // The switch to another region after op 0 drops the list, and so does an
    // activation.  Slot 1 of the two regions is a pooled slot, and it keeps
    // its window.
    const auto check_pooled_region = [&ctx, &first_op] noexcept {
        static_cast<void>(crucible::test::back_pool(ctx));
        const auto checked = ctx.with_compiled([&first_op](crucible::CompiledScope& scope) noexcept {
            CrucibleContext const& context = scope.context();
            const auto backed = crucible::test::backed_pool_of(scope);
            const ::fixy::Option<::fixy::RunAddress> planned = context.pool().slot_ptr(SlotId{1}, backed);
            scope.rewind_external_reads();
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, first_op));
            scope.list_external_reads(OpIndex{0});
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, first_op));
            CRUCIBLE_TEST_ASSERT(kTest, planned.is_some() && context.pool().slot_ptr(SlotId{1}, backed) == planned);
        });
        CRUCIBLE_TEST_ASSERT(kTest, checked.is_some());
    };
    const auto list_reads = [&ctx] noexcept {
        const auto listed =
            ctx.with_compiled([](crucible::CompiledScope& scope) noexcept { scope.list_external_reads(OpIndex{0}); });
        CRUCIBLE_TEST_ASSERT(kTest, listed.is_some());
    };
    // The switch takes the region of an entry of the cache, whose lease holds
    // it.  The guard takes a second lease of it.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.switch_region(cache, alternate, 1).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, pooled_alternate));
    check_pooled_region();

    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    list_reads();
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(pooled).is_ok());
    check_pooled_region();

    // A deactivation ends the pool of the region, and it drops the list with
    // it, so the next activation starts with no read of the old plan.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    list_reads();
    ctx.deactivate();
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(pooled).is_ok());
    check_pooled_region();

    // The activation of the external region again starts with an empty list,
    // and a new list gives its read.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    static_cast<void>(crucible::test::back_pool(ctx));
    const auto last_reads =
        ctx.with_compiled([&first_op, &second_op, second_data](crucible::CompiledScope& scope) noexcept {
            CrucibleContext const& context = scope.context();
            const auto backed = crucible::test::backed_pool_of(scope);
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, first_op));
            CRUCIBLE_TEST_ASSERT(kTest, context.pool().slot_ptr(SlotId{1}, backed).is_none());
            scope.list_external_reads(OpIndex{0});
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, second_op));
            CRUCIBLE_TEST_ASSERT(kTest, context.pool().slot_ptr(SlotId{1}, backed) == ::fixy::some(second_data));
        });
    CRUCIBLE_TEST_ASSERT(kTest, last_reads.is_some());

    ::fixy::check::pass(kTest, "  test_external_reads_follow_the_region: PASSED\n");
}

// A context that computes binds each external read at its op too, also in the next iteration.
// A later read of an external slot in another storage is another program.  The iteration ends
// there, so another try of the same op ends the process.
static void test_a_computing_context_binds_the_external_reads() {
    ::crucible::ExternalBlock owner = ::foundation::mint_aligned_bytes_zeroed(g_test.alloc, make_external_bytes());
    const auto data_at = [&owner](std::size_t offset) noexcept {
        return ::fixy::mint_run_address(owner.view(), offset).expect("the block holds 64 bytes");
    };
    const ::fixy::RunAddress first_data = data_at(0);
    const ::fixy::RunAddress second_data = data_at(16);
    // The records of an op that reads the data and writes the result.
    const auto records_of = [result = data_at(32)](::fixy::RunAddress data) noexcept {
        ::fixy::FixedArray<crucible::TensorMeta, 2> metas{};
        metas.update(::fixy::index<0>(), [data](crucible::TensorMeta& record) noexcept {
            record.data_ptr = crucible::external_data_ptr(::foundation::core::foreign_pointer(data));
        });
        metas.update(::fixy::index<1>(), [result](crucible::TensorMeta& record) noexcept {
            record.data_ptr = crucible::external_data_ptr(::foundation::core::foreign_pointer(result));
        });
        return metas;
    };
    const crucible::SealedRecords<2> first_records{crucible::test::record_list_of(records_of(first_data), 2)};
    const crucible::SealedRecords<2> second_records{crucible::test::record_list_of(records_of(second_data), 2)};
    crucible::TraceRing::Entry entry{};
    entry.schema_hash = SchemaHash{51};
    entry.num_inputs = 1;
    entry.num_outputs = 1;
    auto const sealed_entry = crucible::test::seal_entry(entry);
    const crucible::ValidatedOp first_op = crucible::test::certify_synthetic_op(sealed_entry, first_records);
    const crucible::ValidatedOp second_op = crucible::test::certify_synthetic_op(sealed_entry, second_records);

    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    crucible::test::LeaseRig rig{g_test.alloc,
                                 make_region_reading_slot_one(arena, true, SchemaHash{51}, SlotOneReads::both_ops)};
    CrucibleContext ctx{g_test.alloc, rig.held, crucible::ReplayUse::compute};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    static_cast<void>(crucible::test::back_pool(ctx));
    const auto replayed =
        ctx.with_compiled([&first_op, &second_op, first_data, second_data](crucible::CompiledScope& scope) noexcept {
            CrucibleContext const& context = scope.context();
            const auto backed = crucible::test::backed_pool_of(scope);
            const auto held = [&context, &backed] noexcept { return context.pool().slot_ptr(SlotId{1}, backed); };
            scope.list_external_reads(OpIndex{0});
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, first_op));
            CRUCIBLE_TEST_ASSERT(kTest, held() == ::fixy::some(first_data));
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{1}, first_op));
            scope.rewind_external_reads();
            CRUCIBLE_TEST_ASSERT(kTest, scope.bind_external_reads(OpIndex{0}, second_op));
            CRUCIBLE_TEST_ASSERT(kTest, held() == ::fixy::some(second_data));
            CRUCIBLE_TEST_ASSERT(kTest, !scope.bind_external_reads(OpIndex{1}, first_op));
        });
    CRUCIBLE_TEST_ASSERT(kTest, replayed.is_some());
    ::fixy::check::expect_dies(
        kTest,
        [&ctx, &second_op] noexcept {
            static_cast<void>(ctx.with_compiled([&second_op](crucible::CompiledScope& scope) noexcept {
                return scope.bind_external_reads(OpIndex{1}, second_op);
            }));
        },
        ::fixy::TextView{"the entries of an op are in the list"});
    ::fixy::check::pass(kTest, "  test_a_computing_context_binds_the_external_reads: PASSED\n");
}

// A context that computes looks at each op.  A region with no list of its tensors has no end
// for the entries of an op, so the first op ends the process and does not pass with no compare.
// A context that follows passes the op, because it has no read to bind.
static void test_a_computing_region_with_no_list_ends_the_process() {
    const auto pass_first_op = [](crucible::ReplayUse use) noexcept {
        ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
        const crucible::DagRef<RegionNode> region = make_region_reading_slot_one(arena, true, SchemaHash{51});
        crucible::test::LeaseRig rig{g_test.alloc, region};
        CrucibleContext ctx{g_test.alloc, rig.held, use};
        CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
        crucible::TraceRing::Entry entry{};
        entry.schema_hash = SchemaHash{51};
        entry.num_inputs = 1;
        const crucible::SealedRecords<1> records{
            crucible::test::record_list_of(::fixy::FixedArray<crucible::TensorMeta, 1>{}, 1)};
        auto const sealed_entry = crucible::test::seal_entry(entry);
        const crucible::ValidatedOp live = crucible::test::certify_synthetic_op(sealed_entry, records);
        return ctx.with_compiled(
            [&live](crucible::CompiledScope& scope) noexcept { return scope.bind_external_reads(OpIndex{0}, live); });
    };
    CRUCIBLE_TEST_ASSERT(kTest, pass_first_op(crucible::ReplayUse::follow) == ::fixy::some(true));
    ::fixy::check::expect_dies(
        kTest, [&pass_first_op] noexcept { static_cast<void>(pass_first_op(crucible::ReplayUse::compute)); },
        ::fixy::TextView{"each op of the region has an end"});
    ::fixy::check::pass(kTest, "  test_a_computing_region_with_no_list_ends_the_process: PASSED\n");
}

// The plan here comes from the real planner rather than the
// fixed-stride helper above, so the offsets are whatever the planner
// chooses and the assertions never name one.
static void test_integration_sweep_line() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    // Slot 2 is external: it stands for a parameter whose storage the
    // pool does not own and must not place.
    constexpr uint32_t NSLOTS = 3;
    auto slots_run = arena.array(test.alloc, NSLOTS, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot, NSLOTS> const slots =
        slots_run.view().window<NSLOTS>(0).expect("the run holds three slots");
    slots.at(::foundation::core::index<0>()) = {.offset_bytes = 0,
                                                .nbytes = 512,
                                                .birth_op = OpIndex{0},
                                                .death_op = OpIndex{2},
                                                .dtype = ScalarType::Float,
                                                .device_type = DeviceType::CPU,
                                                .device_idx = 0,
                                                .layout = Layout::Strided,
                                                .is_external = false,
                                                .pad = {},
                                                .slot_id = SlotId{0},
                                                .pad2 = {}};
    slots.at(::foundation::core::index<1>()) = {.offset_bytes = 0,
                                                .nbytes = 256,
                                                .birth_op = OpIndex{1},
                                                .death_op = OpIndex{2},
                                                .dtype = ScalarType::Float,
                                                .device_type = DeviceType::CPU,
                                                .device_idx = 0,
                                                .layout = Layout::Strided,
                                                .is_external = false,
                                                .pad = {},
                                                .slot_id = SlotId{1},
                                                .pad2 = {}};
    slots.at(::foundation::core::index<2>()) = {.offset_bytes = 0,
                                                .nbytes = 128,
                                                .birth_op = OpIndex{0},
                                                .death_op = OpIndex{2},
                                                .dtype = ScalarType::Float,
                                                .device_type = DeviceType::CPU,
                                                .device_idx = 0,
                                                .layout = Layout::Strided,
                                                .is_external = true,
                                                .pad = {},
                                                .slot_id = SlotId{2},
                                                .pad2 = {}};

    // The planner packs a copy of the slots in the frame of the region.
    const ::fixy::View<TensorSlot const> planned_slots = slots_run.view();
    const crucible::DagRef<RegionNode> region =
        build_region(test.alloc, arena, 2, [&test, planned_slots](auto& frame, auto& ops_run) noexcept {
            auto op0_out = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            auto op0_in = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{2});
            auto op1_out = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{1});
            auto op1_in = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 2> const ops =
                ops_run.view().template window<2>(0).expect("the run holds two ops");
            ops.at(::foundation::core::index<0>()).schema_hash = SchemaHash{0xAA};
            ops.at(::foundation::core::index<0>()).shape_hash = ShapeHash{0xBB};
            set_output_slots(frame, ops_run, 0, op0_out);
            set_input_slots(frame, ops_run, 0, op0_in);

            ops.at(::foundation::core::index<1>()).schema_hash = SchemaHash{0xCC};
            ops.at(::foundation::core::index<1>()).shape_hash = ShapeHash{0xDD};
            set_output_slots(frame, ops_run, 1, op1_out);
            set_input_slots(frame, ops_run, 1, op1_in);
            return crucible::test::plan_in_frame(test.alloc, frame, planned_slots)
                .expect("the slots of the test fit in 64 bits");
        });

    crucible::test::LeaseRig rig{::foundation::effects::testing::test().alloc, region};
    CrucibleContext ctx{::foundation::effects::testing::test().alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());

    alignas(256) char fake_param[128]{};
    std::memset(fake_param, 0xEE, 128);
    static_cast<void>(crucible::test::back_pool(ctx));

    const auto replayed = ctx.with_compiled([&fake_param](crucible::CompiledScope& scope) noexcept {
        CrucibleContext const& context = scope.context();
        const auto backed = crucible::test::backed_pool_of(scope);
        constexpr crucible::OutputPosition first_output{0};
        scope.register_external(SlotId{2}, crucible::test::host_data(fake_param))
            .expect("the plan marks slot 2 external");

        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{0xAA}, ShapeHash{0xBB}).status() == ReplayStatus::MATCH);
        CRUCIBLE_TEST_ASSERT(kTest, scope.resolve_slot_address(first_output, backed).expect("op 0 has an output")
                                        == context.pool().slot_ptr(SlotId{0}, backed));
        // The external slot resolves to registered storage, not into the pool.
        CRUCIBLE_TEST_ASSERT(
            kTest, crucible::test::host_ptr(
                       scope.resolve_slot_address(crucible::InputPosition{0}, backed).expect("op 0 has an input"))
                       == fake_param);

        std::memset(
            crucible::test::host_ptr(scope.resolve_slot_address(first_output, backed).expect("op 0 has an output")),
            0x11, 512);

        CRUCIBLE_TEST_ASSERT(kTest,
                             scope.advance(SchemaHash{0xCC}, ShapeHash{0xDD}).status() == ReplayStatus::COMPLETE);
        CRUCIBLE_TEST_ASSERT(kTest, context.compiled_iterations() == 1);

        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{0xAA}, ShapeHash{0xBB}).status() == ReplayStatus::MATCH);
        // Nothing is claimed about the bytes across iterations, only that the
        // address is stable: a real op would run eagerly and overwrite them.
        auto* p = crucible::test::host_ptr<uint8_t>(
            scope.resolve_slot_address(first_output, backed).expect("op 0 has an output"));
        CRUCIBLE_TEST_ASSERT(kTest, p == crucible::test::host_ptr(context.pool().slot_ptr(SlotId{0}, backed)));

        CRUCIBLE_TEST_ASSERT(kTest,
                             scope.advance(SchemaHash{0xCC}, ShapeHash{0xDD}).status() == ReplayStatus::COMPLETE);
        CRUCIBLE_TEST_ASSERT(kTest, context.compiled_iterations() == 2);

        CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{0xAA}, ShapeHash{0xBB}).status() == ReplayStatus::MATCH);
        CRUCIBLE_TEST_ASSERT(kTest,
                             scope.advance(SchemaHash{0xFF}, ShapeHash{0xFF}).status() == ReplayStatus::DIVERGED);
    });
    CRUCIBLE_TEST_ASSERT(kTest, replayed.is_some());
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 1);

    ctx.deactivate();
    CRUCIBLE_TEST_ASSERT(kTest, ctx.is_recording());

    ::fixy::check::pass(kTest, "  test_integration_sweep_line: PASSED\n");
}

// The divergence count belongs to the context, not to an activation, so
// it survives deactivate and re-activate.
static void test_divergence_counter() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region =
        build_region(test.alloc, arena, 2, [&test](auto& frame, auto& ops_run) noexcept {
            auto out = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 2> const ops =
                ops_run.view().template window<2>(0).expect("the run holds two ops");
            ops.at(::foundation::core::index<0>()).schema_hash = SchemaHash{10};
            ops.at(::foundation::core::index<0>()).shape_hash = ShapeHash{20};
            set_output_slots(frame, ops_run, 0, out);
            ops.at(::foundation::core::index<1>()).schema_hash = SchemaHash{11};
            ops.at(::foundation::core::index<1>()).shape_hash = ShapeHash{21};
            set_output_slots(frame, ops_run, 1, out);

            auto slots_run = frame.array(test.alloc, std::size_t{1}, TensorSlot{});
            return make_simple_plan(test.alloc, frame, slots_run);
        });

    crucible::test::LeaseRig rig{::foundation::effects::testing::test().alloc, region};
    CrucibleContext ctx{::foundation::effects::testing::test().alloc, rig.held};

    // The statuses of two advances in one compiled scope.
    const auto advance_two = [&ctx](SchemaHash first, SchemaHash second) noexcept {
        return ctx
            .with_compiled([first, second](crucible::CompiledScope& scope) noexcept {
                const ReplayStatus first_status = scope.advance(first, ShapeHash{20}).status();
                const ReplayStatus second_status = scope.advance(second, ShapeHash{21}).status();
                return first_status == ReplayStatus::MATCH ? second_status : first_status;
            })
            .expect("each call activates the context first");
    };

    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, advance_two(SchemaHash{10}, SchemaHash{99}) == ReplayStatus::DIVERGED);
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 1);
    ctx.deactivate();

    // Each activation takes a mutable name of the context, which no body
    // reaches, so every replay sits in a scope that ends before the next
    // activation.
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    const auto diverged = ctx.with_compiled(
        [](crucible::CompiledScope& scope) noexcept { return scope.advance(SchemaHash{99}, ShapeHash{20}).status(); });
    CRUCIBLE_TEST_ASSERT(kTest, diverged == ::fixy::some(ReplayStatus::DIVERGED));
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 2);
    ctx.deactivate();

    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, advance_two(SchemaHash{10}, SchemaHash{11}) == ReplayStatus::COMPLETE);
    CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 2);  // unchanged
    CRUCIBLE_TEST_ASSERT(kTest, ctx.compiled_iterations() == 1);

    ::fixy::check::pass(kTest, "  test_divergence_counter: PASSED\n");
}

// The external slot of a scope of the tests, and the first byte of it in its
// block.
static crucible::ExternalWindow make_window(SlotId slot, ::fixy::ByteCount offset,
                                            crucible::BlockPosition block = crucible::BlockPosition{0}) noexcept {
    return crucible::ExternalWindow{.offset = offset, .slot = slot, .block = block};
}

// Runs body in a scope that registers one window of the block, and gives the
// answer of the scope.  The block goes into the scope, so its name is empty in
// body, and it comes back to its name.
template <class Body>
[[nodiscard]] static auto in_block_scope(crucible::CompiledScope& scope, crucible::ExternalWindow const& window,
                                         ::crucible::ExternalBlock& block, Body&& body) noexcept {
    auto [answer, externals] = scope.with_external_blocks(
        crucible::ExternalBlocks{.blocks = ::fixy::mint_heap_array_with<HeldBlock>(
                                     g_test.alloc, ::fixy::HeapCount<HeldBlock>::constant<1>(),
                                     [&block](std::size_t) noexcept { return ::fixy::some(std::move(block)); }),
                                 .windows = ::fixy::mint_heap_array(
                                     g_test.alloc, ::fixy::HeapCount<crucible::ExternalWindow>::constant<1>(), window)},
        static_cast<Body&&>(body));
    CRUCIBLE_TEST_ASSERT(kTest, externals.blocks.size() == 1 && externals.windows.size() == 1);
    block = externals.blocks.exchange(0, HeldBlock{::fixy::none}).expect("the scope gives back its block");
    return std::move(answer);
}

static void check_slot_views_in(CrucibleContext const& ctx, crucible::KernelScope& kernels,
                                ::crucible::ExternalBlock& input) noexcept;

// The doors of the views of an op.  with_external_blocks checks a window
// against the slot of the plan, and refuses a pooled slot, a window smaller
// than the slot and a window off the alignment of the element.  input_view
// lends the bytes of an input as a read-only View, and with_output_views
// lends one ViewMut for each output.  An input that is also an output of the
// op, an input of an external slot with no View, and an input of the wrong
// size or alignment for the type of the read give no View.  Each refusal of
// the outputs gives its kind, and its body does not run.
static void test_slot_views() {
    using crucible::InputPosition;
    using crucible::OutputRefusal;
    using crucible::ViewRefusal;
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});

    const crucible::DagRef<RegionNode> region =
        build_region(test.alloc, arena, 7, [&test](auto& frame, auto& ops_run) noexcept {
            auto in0 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{2});
            auto out0 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0}, SlotId{1});
            auto in1 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0}, SlotId{4}, SlotId{1});
            auto out1 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{1});
            auto out2 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{3});
            auto out3 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{2});
            auto out4 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0}, SlotId{0});
            auto out5 = ::fixy::check::run_of(kTest, test.alloc, frame, SlotId::none());
            auto out6_run = frame.array(test.alloc, std::size_t{9}, SlotId{0});

            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TraceEntry, 7> const ops =
                ops_run.view().template window<7>(0).expect("the run holds seven ops");
            uint32_t position = 0;
            for (TraceEntry& op : ops) {
                op.schema_hash = SchemaHash{700 + position};
                op.shape_hash = ShapeHash{800 + position};
                ++position;
            }
            set_input_slots(frame, ops_run, 0, in0);
            set_output_slots(frame, ops_run, 0, out0);
            set_input_slots(frame, ops_run, 1, in1);
            set_output_slots(frame, ops_run, 1, out1);
            set_output_slots(frame, ops_run, 2, out2);
            set_output_slots(frame, ops_run, 3, out3);
            set_output_slots(frame, ops_run, 4, out4);
            set_output_slots(frame, ops_run, 5, out5);
            set_output_slots(frame, ops_run, 6, out6_run);

            // Slots 0, 1 and 3 are pooled, at 0, 256 and 768.  Slot 3 holds 6
            // bytes, no whole count of floats.  Slots 2 and 4 are external, and
            // slot 2 holds 36 bytes, nine floats.
            auto slots_run = frame.array(test.alloc, std::size_t{5}, TensorSlot{});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TensorSlot, 5> const slots =
                slots_run.view().template window<5>(0).expect("the run holds five slots");
            const auto plan = make_simple_plan(test.alloc, frame, slots_run);
            slots.at(::foundation::core::index<2>()).is_external = true;
            slots.at(::foundation::core::index<2>()).nbytes = 36;
            slots.at(::foundation::core::index<3>()).nbytes = 6;
            slots.at(::foundation::core::index<4>()).is_external = true;
            plan->num_external = 2;
            return plan;
        });

    crucible::test::LeaseRig rig{::foundation::effects::testing::test().alloc, region};
    CrucibleContext ctx{::foundation::effects::testing::test().alloc, rig.held, crucible::ReplayUse::compute};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());

    // Each byte of the external input holds 0x3f, so each float of it has
    // the bits 0x3f3f3f3f.  Slot 4 gets an address alone.
    ::crucible::ExternalBlock input =
        ::foundation::mint_aligned_bytes(g_test.alloc, make_external_bytes()).fill(std::uint8_t{0x3f});
    ::crucible::ExternalBlock address_only =
        ::foundation::mint_aligned_bytes_zeroed(g_test.alloc, make_external_bytes());
    const crucible::TensorData address_data{
        ::fixy::mint_run_address(address_only.view(), 0).expect("the block holds 64 bytes"), crucible::kHostDevice};

    // The context stays compiled for each check of the views, so one compiled
    // scope holds them.  The pool gets its block one time, before the scope.
    static_cast<void>(crucible::test::back_pool(ctx));
    const auto checked = ctx.with_kernels([&input, address_data](crucible::KernelScope& kernels) noexcept {
        kernels.compiled().register_external(SlotId{4}, address_data).expect("the plan marks slot 4 external");
        check_slot_views_in(kernels.compiled().context(), kernels, input);
    });
    CRUCIBLE_TEST_ASSERT(kTest, checked.is_some());

    ::fixy::check::pass(kTest, "  test_slot_views: PASSED\n");
}

// The checks of test_slot_views in one compiled scope of its context.
static void check_slot_views_in(CrucibleContext const& ctx, crucible::KernelScope& kernels,
                                ::crucible::ExternalBlock& input) noexcept {
    using crucible::InputPosition;
    using crucible::OutputRefusal;
    using crucible::ViewRefusal;
    crucible::CompiledScope& scope = kernels.compiled();
    const crucible::ComparedTensors compared = crucible::mint_compared_tensors(kernels);
    const auto backed = crucible::test::backed_pool_of(scope);
    // Before the first advance, no op matched, so the doors of the matched op
    // give NoMatchedOp and run no body.
    CRUCIBLE_TEST_ASSERT(kTest, scope.input_view<std::uint8_t>(InputPosition{0}, backed, compared)
                                    .err()
                                    .is_some_and(is_refusal(crucible::AddressRefusal::NoMatchedOp)));
    CRUCIBLE_TEST_ASSERT(kTest, scope.with_output_views<float>(backed, compared, [](auto&) noexcept {}).err()
                                    == ::fixy::some(OutputRefusal::NoMatchedOp));
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{700}, ShapeHash{800}).status() == ReplayStatus::MATCH);

    // The door checks a window against the slot of the plan.  A pooled slot, a
    // block with fewer bytes from the offset than the slot, an offset past the
    // block, and a first byte off the alignment of a float are refused, and the
    // slot keeps no bytes.
    const auto window_refusal_of = [&scope, &input](SlotId sid, std::size_t offset) noexcept {
        return in_block_scope(scope, make_window(sid, ::fixy::ByteCount{offset}), input,
                              [](crucible::CompiledScope const&) noexcept {})
            .err()
            .expect("the door refuses the window");
    };
    CRUCIBLE_TEST_ASSERT(kTest, window_refusal_of(SlotId{0}, 0) == ViewRefusal::PooledSlot);
    CRUCIBLE_TEST_ASSERT(kTest, window_refusal_of(SlotId{2}, 32) == ViewRefusal::TooSmall);
    CRUCIBLE_TEST_ASSERT(kTest, window_refusal_of(SlotId{2}, 65) == ViewRefusal::TooSmall);
    CRUCIBLE_TEST_ASSERT(kTest, window_refusal_of(SlotId{2}, ~std::size_t{0}) == ViewRefusal::TooSmall);
    CRUCIBLE_TEST_ASSERT(kTest, window_refusal_of(SlotId{2}, 2) == ViewRefusal::Misaligned);
    CRUCIBLE_TEST_ASSERT(
        kTest,
        scope.input_view<std::uint8_t>(InputPosition{0}, backed, compared).expect("op 0 has an input").is_none());
    CRUCIBLE_TEST_ASSERT(kTest, input.size() == 64);

    // The window of nine floats at an offset of 4 bytes is off the alignment
    // of a double, and nine floats hold no whole count of doubles.  So a read
    // of doubles gives no View for each, and a read of floats gives one.  The
    // block holds more bytes than the slot, and the pool keeps the bytes of the
    // slot alone, so a read gives the nine floats of the plan.
    const auto is_input_value = [](::fixy::View<float const> const& values) noexcept {
        return values.size() == 9 && values.walk().all_of([](float const& value) noexcept {
            return ::fixy::bit_cast<std::uint32_t>(value) == 0x3f3f3f3fu;
        });
    };
    const auto reads_floats_alone = [&is_input_value, &compared](crucible::CompiledScope const& scoped) noexcept {
        return scoped.input_view<double>(InputPosition{0}, crucible::test::backed_pool_of(scoped), compared)
                   .expect("op 0 has an input")
                   .is_none()
            && scoped.input_view<float>(InputPosition{0}, crucible::test::backed_pool_of(scoped), compared)
                   .expect("op 0 has an input")
                   .is_some_and(is_input_value);
    };
    const auto is_true = [](bool const& answer) noexcept { return answer; };
    for (const std::size_t offset : ::fixy::FixedArray<std::size_t, 3>{0, 4, 28}) {
        CRUCIBLE_TEST_ASSERT(
            kTest, in_block_scope(scope, make_window(SlotId{2}, ::fixy::ByteCount{offset}), input, reads_floats_alone)
                       .is_ok_and(is_true));
    }
    CRUCIBLE_TEST_ASSERT(
        kTest, scope.input_view<float>(InputPosition{0}, backed, compared).expect("op 0 has an input").is_none());

    // The two outputs of op 0 get one ViewMut each, in their order.
    const auto written = scope.with_output_views<float>(backed, compared, [](auto& views) noexcept {
        float value = 1.5f;
        std::size_t count = 0;
        std::move(views).drain([&value, &count](auto view) noexcept {
            for (float& element : view) {
                element = value;
                ++count;
            }
            value += 1.0f;
        });
        return count;
    });
    CRUCIBLE_TEST_ASSERT(kTest, written.is_ok_and([](std::size_t const& count) noexcept { return count == 128; }));

    // Op 1 reads slot 0 and writes slot 1 in place.  Its input of slot 1 is
    // also its output, so it reads that slot through its ViewMut alone.  The
    // input of slot 4 has an address and no bytes.
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{701}, ShapeHash{801}).status() == ReplayStatus::MATCH);
    CRUCIBLE_TEST_ASSERT(
        kTest, scope.input_view<float>(InputPosition{0}, backed, compared)
                   .expect("op 1 has three inputs")
                   .is_some_and([](::fixy::View<float const> const& values) noexcept {
                       return values.size() == 64 && values.walk().all_of([](float const& value) noexcept {
                           return ::fixy::bit_cast<std::uint32_t>(value) == ::fixy::bit_cast<std::uint32_t>(1.5f);
                       });
                   }));
    CRUCIBLE_TEST_ASSERT(
        kTest, scope.input_view<float>(InputPosition{1}, backed, compared).expect("op 1 has three inputs").is_none());
    CRUCIBLE_TEST_ASSERT(
        kTest, scope.input_view<float>(InputPosition{2}, backed, compared).expect("op 1 has three inputs").is_none());
    // A position past the inputs of the op gives its refusal, and the scope
    // goes on.
    const auto is_no_position = is_refusal(crucible::AddressRefusal::NoPosition);
    CRUCIBLE_TEST_ASSERT(kTest,
                         scope.input_view<float>(InputPosition{3}, backed, compared).err().is_some_and(is_no_position));
    CRUCIBLE_TEST_ASSERT(kTest, scope.resolve_slot_address(InputPosition{3}, backed).err().is_some_and(is_no_position));
    CRUCIBLE_TEST_ASSERT(
        kTest, scope.resolve_slot_address(crucible::OutputPosition{1}, backed).err().is_some_and(is_no_position));
    const auto in_place = scope.with_output_views<float>(backed, compared, [](auto& views) noexcept {
        std::size_t matched = 0;
        std::move(views).drain([&matched](auto view) noexcept {
            for (float& element : view) {
                matched += ::fixy::bit_cast<std::uint32_t>(element) == ::fixy::bit_cast<std::uint32_t>(2.5f) ? 1u : 0u;
                element = 3.5f;
            }
        });
        return matched;
    });
    CRUCIBLE_TEST_ASSERT(kTest, in_place.is_ok_and([](std::size_t const& matched) noexcept { return matched == 64; }));

    // The body reads the inputs of the op, whose Views stay valid while the
    // block of the pool is in the frame, and the pool holds its block again
    // after the call.
    const uint64_t block_bytes = ctx.pool().block_bytes();
    const ::fixy::View<float const> input_floats = scope.input_view<float>(InputPosition{0}, backed, compared)
                                                       .expect("op 1 has three inputs")
                                                       .expect("op 1 reads slot 0 as floats");
    const auto read = scope.with_output_views<float>(backed, compared, [input_floats](auto& views) noexcept {
        return views.size() > 0 && input_floats.size() == 64
            && ::fixy::bit_cast<std::uint32_t>(*input_floats.get(0).expect("the input holds 64 floats"))
                   == ::fixy::bit_cast<std::uint32_t>(1.5f);
    });
    CRUCIBLE_TEST_ASSERT(kTest, read.is_ok_and([](bool const& is_read) noexcept { return is_read; }));
    CRUCIBLE_TEST_ASSERT(kTest, block_bytes > 0 && ctx.pool().block_bytes() == block_bytes);

    int runs = 0;
    const auto refusal_of = [&scope, &runs, &backed, &compared]() noexcept {
        return scope.with_output_views<float>(backed, compared, [&runs](auto&) noexcept { ++runs; })
            .err()
            .expect("the door refuses the outputs");
    };
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{702}, ShapeHash{802}).status() == ReplayStatus::MATCH);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of() == OutputRefusal::PartialElement);
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{703}, ShapeHash{803}).status() == ReplayStatus::MATCH);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of() == OutputRefusal::ExternalOutput);
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{704}, ShapeHash{804}).status() == ReplayStatus::MATCH);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of() == OutputRefusal::Overlap);
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{705}, ShapeHash{805}).status() == ReplayStatus::MATCH);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of() == OutputRefusal::NoSlot);
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{706}, ShapeHash{806}).status() == ReplayStatus::COMPLETE);
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of() == OutputRefusal::TooManyOutputs);
    CRUCIBLE_TEST_ASSERT(kTest, runs == 0);
}

// A region of one op with one output.  It writes slot 0 of the pool and reads
// the external slots 1 and 2, of 64 bytes each.
static crucible::DagRef<RegionNode> make_region_of_two_externals(::fixy::BumpArena<DagArena>& arena) {
    return build_region(g_test.alloc, arena, 1, [](auto& frame, auto& ops_run) noexcept {
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<TraceEntry, 1> const ops = ops_run.view().template window<1>(0).expect("the run holds one op");
        TraceEntry& op = ops.at(::foundation::core::index<0>());
        op.schema_hash = SchemaHash{50};
        op.shape_hash = ShapeHash{60};
        set_input_slots(frame, ops_run, 0, ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{1}, SlotId{2}));
        set_output_slots(frame, ops_run, 0, ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{0}));

        auto slots_run = frame.array(g_test.alloc, std::size_t{3}, TensorSlot{});
        const auto plan = make_simple_plan(g_test.alloc, frame, slots_run);
        for (TensorSlot& slot : slots_run.view()) {
            if (slot.slot_id == SlotId{0}) continue;
            slot.is_external = true;
            slot.nbytes = 64;
        }
        plan->num_external = 2;
        return plan;
    });
}

// True when the scope gives the input at the position as sixteen floats.
[[nodiscard]] static bool reads_input(crucible::CompiledScope const& scope, crucible::InputPosition position,
                                      crucible::ComparedTensors const& compared) noexcept {
    return scope.input_view<float>(position, crucible::test::backed_pool_of(scope), compared)
        .is_ok_and([](::fixy::Option<::fixy::View<float const>> const& view) noexcept {
            return view.is_some_and(
                [](::fixy::View<float const> const& values) noexcept { return values.size() == 16; });
        });
}

static void check_external_blocks_in(CrucibleContext const& ctx, crucible::KernelScope& kernels) noexcept;

// A block of 64 bytes, which is one external slot of the region.
[[nodiscard]] static ::crucible::ExternalBlock make_external_block() noexcept {
    return ::foundation::mint_aligned_bytes_zeroed(g_test.alloc, make_external_bytes());
}

// A scope of external slots holds the bytes of each slot for the time of its
// body alone.  After the scope the slot has no bytes and no address, so its block
// can end.
static void test_external_blocks_live_for_their_scope() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<RegionNode> region = make_region_of_two_externals(arena);
    crucible::test::LeaseRig rig{g_test.alloc, region};
    CrucibleContext ctx{g_test.alloc, rig.held, crucible::ReplayUse::compute};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
    static_cast<void>(crucible::test::back_pool(ctx));
    const auto checked = ctx.with_kernels([](crucible::KernelScope& kernels) noexcept {
        check_external_blocks_in(kernels.compiled().context(), kernels);
    });
    CRUCIBLE_TEST_ASSERT(kTest, checked.is_some());

    ctx.deactivate();
    CRUCIBLE_TEST_ASSERT(kTest, ctx.is_recording());
    ::fixy::check::pass(kTest, "  test_external_blocks_live_for_their_scope: PASSED\n");
}

// The checks of test_external_blocks_live_for_their_scope in one compiled scope
// of its context.
static void check_external_blocks_in(CrucibleContext const& ctx, crucible::KernelScope& kernels) noexcept {
    using crucible::BlockPosition;
    using crucible::ExternalBlocks;
    using crucible::ExternalWindow;
    using crucible::InputPosition;
    using crucible::ViewRefusal;
    constexpr ::fixy::ByteCount no_bytes{std::size_t{0}};
    crucible::CompiledScope& scope = kernels.compiled();
    const crucible::ComparedTensors compared = crucible::mint_compared_tensors(kernels);
    const auto backed = crucible::test::backed_pool_of(scope);
    CRUCIBLE_TEST_ASSERT(kTest, scope.advance(SchemaHash{50}, ShapeHash{60}).status() == ReplayStatus::COMPLETE);
    const auto is_true = [](bool const& answer) noexcept { return answer; };
    const auto has_no_external = [&ctx, &scope, &backed, &compared]() noexcept {
        return !reads_input(scope, InputPosition{0}, compared) && !reads_input(scope, InputPosition{1}, compared)
            && ctx.pool().slot_ptr(SlotId{1}, backed).is_none() && ctx.pool().slot_ptr(SlotId{2}, backed).is_none();
    };

    const ExternalWindow slot_one = make_window(SlotId{1}, no_bytes);
    const ExternalWindow slot_two = make_window(SlotId{2}, no_bytes);

    // The block ends after the scope, and no read finds its bytes.
    const auto reads_slot_one = [&compared](crucible::CompiledScope const& scoped) noexcept {
        return reads_input(scoped, InputPosition{0}, compared);
    };
    {
        ::crucible::ExternalBlock block = make_external_block();
        CRUCIBLE_TEST_ASSERT(kTest, in_block_scope(scope, slot_one, block, reads_slot_one).is_ok_and(is_true));
    }
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external());

    // The scope owns the block, so the name of the block is empty in the body, and
    // an end of that name ends no byte of the scope.
    ::crucible::ExternalBlock first = make_external_block();
    ::crucible::ExternalBlock second = make_external_block();
    const auto ends_the_name = [&first, &compared](crucible::CompiledScope const& scoped) noexcept {
        const bool is_empty = first.size() == 0;
        first.reset();
        return is_empty && reads_input(scoped, InputPosition{0}, compared);
    };
    CRUCIBLE_TEST_ASSERT(kTest, in_block_scope(scope, slot_one, first, ends_the_name).is_ok_and(is_true));
    CRUCIBLE_TEST_ASSERT(kTest, first.size() == 64 && has_no_external());

    // A refusal in the middle of a list drops the entries before it, the body
    // does not run, and the blocks and the windows come back.
    int runs = 0;
    const auto refusal_of = [&scope, &runs](::fixy::View<const ExternalWindow> windows) noexcept {
        auto [answer, externals] = scope.with_external_blocks(
            ExternalBlocks{.blocks = ::fixy::mint_heap_array_with<HeldBlock>(
                               g_test.alloc, ::fixy::HeapCount<HeldBlock>::constant<2>(),
                               [](std::size_t) noexcept { return ::fixy::some(make_external_block()); }),
                           .windows = ::fixy::mint_heap_array_copy<ExternalWindow>(g_test.alloc, windows)},
            [&runs](crucible::CompiledScope const&) noexcept { ++runs; });
        CRUCIBLE_TEST_ASSERT(kTest, externals.windows.size() == windows.size());
        CRUCIBLE_TEST_ASSERT(kTest, externals.blocks.size() == 2);
        for (HeldBlock const& block : externals.blocks) {
            CRUCIBLE_TEST_ASSERT(kTest, block.is_some_and([](::crucible::ExternalBlock const& held) noexcept {
                return held.size() == 64;
            }));
        }
        return std::move(answer).err().expect("the door refuses a window");
    };
    const ::fixy::FixedArray<ExternalWindow, 3> pooled_in_the_middle{slot_one, make_window(SlotId{0}, no_bytes),
                                                                     slot_two};
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(pooled_in_the_middle.view()) == ViewRefusal::PooledSlot);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external());
    const ::fixy::FixedArray<ExternalWindow, 2> past_the_blocks{make_window(SlotId{1}, no_bytes, BlockPosition{1}),
                                                                make_window(SlotId{2}, no_bytes, BlockPosition{2})};
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(past_the_blocks.view()) == ViewRefusal::NoBlock);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external());

    // A position of the list that holds no block gives NoBlock too, and the
    // body does not run.
    {
        auto [answer, externals] = scope.with_external_blocks(
            ExternalBlocks{.blocks = ::fixy::mint_heap_array_with<HeldBlock>(
                               g_test.alloc, ::fixy::HeapCount<HeldBlock>::constant<1>(),
                               [](std::size_t) noexcept { return HeldBlock{::fixy::none}; }),
                           .windows = ::fixy::mint_heap_array(
                               g_test.alloc, ::fixy::HeapCount<ExternalWindow>::constant<1>(), slot_one)},
            [&runs](crucible::CompiledScope const&) noexcept { ++runs; });
        CRUCIBLE_TEST_ASSERT(kTest, std::move(answer).err() == ::fixy::some(ViewRefusal::NoBlock));
        CRUCIBLE_TEST_ASSERT(kTest, externals.blocks.size() == 1 && has_no_external() && runs == 0);
    }

    // A slot has one registration at a time: an entry that names the slot of an
    // earlier entry is refused, and so is the slot of an outer scope.
    const ::fixy::FixedArray<ExternalWindow, 2> one_slot_two_times{slot_one,
                                                                   make_window(SlotId{1}, no_bytes, BlockPosition{1})};
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(one_slot_two_times.view()) == ViewRefusal::AlreadyRegistered);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external() && runs == 0);

    // A slot id comes from the caller, so an id outside the plan of three slots
    // gives OutsidePlan, as each other bad value of a window gives its refusal:
    // the count of the plan, a far id and the id with no slot.
    const ::fixy::FixedArray<ExternalWindow, 2> at_the_count{slot_one, make_window(SlotId{3}, no_bytes)};
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(at_the_count.view()) == ViewRefusal::OutsidePlan);
    const ::fixy::FixedArray<ExternalWindow, 2> far_past{slot_one, make_window(SlotId{100000}, no_bytes)};
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(far_past.view()) == ViewRefusal::OutsidePlan);
    const ::fixy::FixedArray<ExternalWindow, 1> no_slot{make_window(SlotId{}, no_bytes)};
    CRUCIBLE_TEST_ASSERT(kTest, refusal_of(no_slot.view()) == ViewRefusal::OutsidePlan);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external() && runs == 0);

    // Two slots can share one block.
    const ::fixy::FixedArray<ExternalWindow, 2> one_block{slot_one, slot_two};
    const auto make_block = [](std::size_t) noexcept { return ::fixy::some(make_external_block()); };
    ExternalBlocks one_block_of_two{
        .blocks = ::fixy::mint_heap_array_with<HeldBlock>(g_test.alloc, ::fixy::HeapCount<HeldBlock>::constant<1>(),
                                                          make_block),
        .windows = ::fixy::mint_heap_array_copy<ExternalWindow>(g_test.alloc, one_block.view())};
    const auto reads_both = [&compared](crucible::CompiledScope const& scoped) noexcept {
        return reads_input(scoped, InputPosition{0}, compared) && reads_input(scoped, InputPosition{1}, compared);
    };
    auto [read_both, shared] = scope.with_external_blocks(std::move(one_block_of_two), reads_both);
    CRUCIBLE_TEST_ASSERT(kTest, read_both.is_ok_and(is_true) && shared.blocks.size() == 1 && has_no_external());

    // A scope in a body registers the other slot, and its end drops that slot
    // alone.
    const auto nests_a_scope = [&second, &slot_one, &slot_two, &reads_both, &is_true,
                                &compared](crucible::CompiledScope& scoped) noexcept {
        const auto no_body = [](crucible::CompiledScope const&) noexcept {};
        const bool is_refused =
            in_block_scope(scoped, slot_one, second, no_body).err() == ::fixy::some(ViewRefusal::AlreadyRegistered);
        const bool is_nested = in_block_scope(scoped, slot_two, second, reads_both).is_ok_and(is_true);
        return is_refused && is_nested && reads_input(scoped, InputPosition{0}, compared)
            && !reads_input(scoped, InputPosition{1}, compared);
    };
    CRUCIBLE_TEST_ASSERT(kTest, in_block_scope(scope, slot_one, first, nests_a_scope).is_ok_and(is_true));
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external());

    // A body that meets a divergence ends early and gives it back.  The bytes are
    // gone, and the caller can deactivate.
    const auto diverges = [](crucible::CompiledScope& scoped) noexcept -> ::fixy::Option<ReplayStatus> {
        const ReplayStatus status = scoped.advance(SchemaHash{999}, ShapeHash{60}).status();
        if (status == ReplayStatus::DIVERGED) return ::fixy::some(status);
        return ::fixy::none;
    };
    CRUCIBLE_TEST_ASSERT(
        kTest, in_block_scope(scope, slot_one, first, diverges)
                   .is_ok_and([](::fixy::Option<ReplayStatus> const& status) noexcept { return status.is_some(); }));
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external());

    // An address that the body registers for the slot gives the slot no bytes,
    // and the end of the scope drops it.
    const ::fixy::RunAddress address = ::fixy::mint_run_address(second.view(), 0).expect("the block holds 64 bytes");
    const auto registers_an_address = [&backed, &compared, address](crucible::CompiledScope& scoped) noexcept {
        const crucible::TensorData data{address, crucible::kHostDevice};
        return scoped.register_external(SlotId{1}, data).is_ok() && !reads_input(scoped, InputPosition{0}, compared)
            && scoped.context().pool().slot_ptr(SlotId{1}, backed) == ::fixy::some(address);
    };
    CRUCIBLE_TEST_ASSERT(kTest, in_block_scope(scope, slot_one, first, registers_an_address).is_ok_and(is_true));
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external());

    // The bytes of an owner outside the program stay for the scope, with the
    // licence of the caller.
    using crucible::foreign_block_stays;
    using crucible::ForeignView;
    const ::fixy::FixedArray<ForeignView, 2> foreign{ForeignView{SlotId{1}, first.view()},
                                                     ForeignView{SlotId{2}, second.view()}};
    auto [read_foreign, views] = scope.with_foreign_views<foreign_block_stays>(
        ::fixy::mint_heap_array_copy<ForeignView>(g_test.alloc, foreign.view()),
        [&backed, &compared, address](crucible::CompiledScope const& scoped) noexcept {
            return reads_input(scoped, InputPosition{0}, compared) && reads_input(scoped, InputPosition{1}, compared)
                && scoped.context().pool().slot_ptr(SlotId{2}, backed) == ::fixy::some(address);
        });
    CRUCIBLE_TEST_ASSERT(kTest, read_foreign.is_ok_and(is_true) && views.size() == 2 && has_no_external());
    const ::fixy::FixedArray<ForeignView, 2> pooled_last{ForeignView{SlotId{1}, first.view()},
                                                         ForeignView{SlotId{0}, second.view()}};
    auto [refused, refused_views] = scope.with_foreign_views<foreign_block_stays>(
        ::fixy::mint_heap_array_copy<ForeignView>(g_test.alloc, pooled_last.view()),
        [&runs](crucible::CompiledScope const&) noexcept { ++runs; });
    CRUCIBLE_TEST_ASSERT(kTest, refused.err() == ::fixy::some(ViewRefusal::PooledSlot) && refused_views.size() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external() && runs == 0);
    // A foreign view of a slot id outside the plan gives OutsidePlan.
    const ::fixy::FixedArray<ForeignView, 2> outside_last{ForeignView{SlotId{1}, first.view()},
                                                          ForeignView{SlotId{3}, second.view()}};
    auto [outside, outside_views] = scope.with_foreign_views<foreign_block_stays>(
        ::fixy::mint_heap_array_copy<ForeignView>(g_test.alloc, outside_last.view()),
        [&runs](crucible::CompiledScope const&) noexcept { ++runs; });
    CRUCIBLE_TEST_ASSERT(kTest, outside.err() == ::fixy::some(ViewRefusal::OutsidePlan) && outside_views.size() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, has_no_external() && runs == 0);
}

// A pool that the address space of a limited child does not hold, below
// PoolAllocator::kMaxPoolBytes, so the pool admits its plan.
constexpr uint64_t kRoomlessPoolBytes = uint64_t{64} << 30;

// A region of two ops that write slot 0, with a plan of one pooled slot of 256
// bytes and a pool of pool_bytes.  Each such region has the same first op, so
// two of them share a prefix of one op.
static crucible::DagRef<RegionNode> make_region_of_pool(::fixy::BumpArena<DagArena>& arena, uint64_t pool_bytes) {
    return build_region(g_test.alloc, arena, 2, [pool_bytes](auto& frame, auto& ops_run) noexcept {
        auto out = ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{0});
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<TraceEntry, 2> const ops = ops_run.view().template window<2>(0).expect("the run holds two ops");
        ops.at(::foundation::core::index<0>()).schema_hash = SchemaHash{100};
        ops.at(::foundation::core::index<0>()).shape_hash = ShapeHash{200};
        set_output_slots(frame, ops_run, 0, out);
        ops.at(::foundation::core::index<1>()).schema_hash = SchemaHash{101};
        ops.at(::foundation::core::index<1>()).shape_hash = ShapeHash{201};
        set_output_slots(frame, ops_run, 1, out);

        auto slots_run = frame.array(g_test.alloc, std::size_t{1}, TensorSlot{});
        const auto plan = make_simple_plan(g_test.alloc, frame, slots_run);
        plan->pool_bytes = pool_bytes;
        return plan;
    });
}

// True when the context is in the state that deactivate gives: it records,
// its guard holds no lease, it names no region, and its pool and its engine
// are as before an activation.
[[nodiscard]] static bool is_as_after_deactivate(CrucibleContext const& ctx) {
    return ctx.is_recording() && ctx.mode() == ContextMode::RECORD && !ctx.active_lease().is_held()
        && crucible::test::holds_no_region(ctx) && !ctx.pool().is_planned() && ctx.pool().block_bytes() == 0
        && !ctx.engine().is_initialized();
}

// A region of two ops that write slot 0, whose plan has so many slots that a child
// with kTableRoomBytes of room cannot hold their table.  Each slot is external but
// the slot 0, so the pool takes 256 bytes.
constexpr std::size_t kTableRoomBytes = std::size_t{4} << 20;
static crucible::DagRef<RegionNode> make_region_of_many_slots(::fixy::BumpArena<DagArena>& arena) {
    return build_region(g_test.alloc, arena, 2, [](auto& frame, auto& ops_run) noexcept {
        auto out = ::fixy::check::run_of(kTest, g_test.alloc, frame, SlotId{0});
        // A plain View of an arena run: the View carries no brand of its arena.
        ::fixy::View<TraceEntry, 2> const ops = ops_run.view().template window<2>(0).expect("the run holds two ops");
        ops.at(::foundation::core::index<0>()).schema_hash = SchemaHash{100};
        ops.at(::foundation::core::index<0>()).shape_hash = ShapeHash{200};
        set_output_slots(frame, ops_run, 0, out);
        ops.at(::foundation::core::index<1>()).schema_hash = SchemaHash{101};
        ops.at(::foundation::core::index<1>()).shape_hash = ShapeHash{201};
        set_output_slots(frame, ops_run, 1, out);

        constexpr std::uint32_t kCount = crucible::PoolAllocator::kMaxNumSlots;
        auto slots_run = frame.array(g_test.alloc, std::size_t{kCount}, TensorSlot{});
        const auto plan = make_simple_plan(g_test.alloc, frame, slots_run);
        for (TensorSlot& slot : slots_run.view()) {
            slot.is_external = slot.slot_id != SlotId{0};
        }
        plan->num_external = kCount - 1;
        plan->pool_bytes = 256;
        return plan;
    });
}

// An activation of a region whose table of slots the host cannot give refuses with
// storage_refused, and the process goes on.  The context records after it, as
// after deactivate, from a context that recorded and from a context that
// replayed another region.  The count of the refusals goes up by one each
// time, and the context activates a region with a small pool after each
// refusal.  The activations run in a child under an address-space limit
// (foundation/limited_child.h), so the request touches no memory of the host.
static void test_activation_past_the_room_records(::fixy::TestRunnerCtx const& test) {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<RegionNode> roomless = make_region_of_many_slots(arena);
    const crucible::DagRef<RegionNode> small = make_region_of_pool(arena, 256);
    ::fixy::process::ChildReport const report =
        crucible::test::run_under_limit(test, ::fixy::ByteCount{kTableRoomBytes}, [roomless, small] noexcept {
            crucible::test::LeaseRig rig{g_test.alloc, roomless};
            crucible::HeldRegions::Holder small_source{};
            crucible::test::lease_region(rig.held, small_source, small);
            CrucibleContext ctx{g_test.alloc, rig.held};

            // The context records, and it stays as it was.
            CRUCIBLE_TEST_ASSERT(kTest,
                                 ctx.activate(rig.source()).err() == ::fixy::some(ActivationRefusal::storage_refused));
            CRUCIBLE_TEST_ASSERT(kTest, is_as_after_deactivate(ctx) && ctx.storage_refusals() == 1);
            CRUCIBLE_TEST_ASSERT(kTest, ctx.with_compiled([](crucible::CompiledScope&) noexcept {}).is_none());

            // The context replays the small region.  The refusal ends that replay
            // and the lease of the small region.
            CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(small_source).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, small) && ctx.storage_refusals() == 1);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 ctx.activate(rig.source()).err() == ::fixy::some(ActivationRefusal::storage_refused));
            CRUCIBLE_TEST_ASSERT(kTest, is_as_after_deactivate(ctx) && ctx.storage_refusals() == 2);
            CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 0 && ctx.compiled_iterations() == 0);

            CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(small_source).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, small) && ctx.pool().is_planned());
        });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_activation_past_the_room_records: PASSED\n");
}

// A region whose pool the host cannot give replays, because no op of the replay
// needs the block.  back_pool gives NoStorage and so does a read of an address, the
// pool stays planned, and the replay completes its iteration after them.  A second
// region with a small pool then backs it.
static void test_replay_goes_on_with_no_room_for_the_block(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(test, [] noexcept {
        ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
        const crucible::DagRef<RegionNode> roomless = make_region_of_pool(arena, kRoomlessPoolBytes);
        const crucible::DagRef<RegionNode> small = make_region_of_pool(arena, 256);
        crucible::test::LeaseRig rig{g_test.alloc, roomless};
        crucible::HeldRegions::Holder small_source{};
        crucible::test::lease_region(rig.held, small_source, small);
        CrucibleContext ctx{g_test.alloc, rig.held};
        CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
        const auto status_of = [&ctx](SchemaHash schema, ShapeHash shape) noexcept {
            return ctx
                .with_compiled([schema, shape](crucible::CompiledScope& scope) noexcept {
                    CRUCIBLE_TEST_ASSERT(kTest, scope.backed_view().is_none());
                    return scope.advance(schema, shape).status();
                })
                .expect("the context replays a region");
        };
        const auto is_no_storage = is_refusal(crucible::AddressRefusal::NoStorage);
        CRUCIBLE_TEST_ASSERT(kTest, status_of(SchemaHash{100}, ShapeHash{200}) == ReplayStatus::MATCH);
        CRUCIBLE_TEST_ASSERT(kTest, ctx.back_pool().err().is_some_and(is_no_storage));
        CRUCIBLE_TEST_ASSERT(kTest,
                             ctx.read_slot_address(crucible::OutputPosition{0}).err().is_some_and(is_no_storage));
        CRUCIBLE_TEST_ASSERT(kTest, ctx.is_compiled() && ctx.pool().is_planned() && !ctx.pool().is_backed());
        CRUCIBLE_TEST_ASSERT(kTest, status_of(SchemaHash{101}, ShapeHash{201}) == ReplayStatus::COMPLETE);
        CRUCIBLE_TEST_ASSERT(kTest, ctx.compiled_iterations() == 1 && ctx.diverged_count() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, ctx.storage_refusals() == 0);

        CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(small_source).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, ctx.back_pool().is_ok() && ctx.pool().block_bytes() == 256);
    });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_replay_goes_on_with_no_room_for_the_block: PASSED\n");
}

// A region that comes back starts with a planned pool, also when its last pool was
// backed and written, and its new block reads zero.  Two regions in turns take no
// block at all while nobody asks for an address.
static void test_region_that_comes_back_is_planned() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<RegionNode> first = make_region_of_pool(arena, 4096);
    const crucible::DagRef<RegionNode> second = make_region_of_pool(arena, 256);
    crucible::test::LeaseRig rig{g_test.alloc, first};
    crucible::HeldRegions::Holder other{};
    crucible::test::lease_region(rig.held, other, second);
    CrucibleContext ctx{g_test.alloc, rig.held};
    for (int turn = 0; turn < 3; ++turn) {
        CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest,
                             ctx.pool().is_planned() && !ctx.pool().is_backed() && ctx.pool().block_bytes() == 0);
        {
            const auto backed = crucible::test::back_pool(ctx);
            std::uint64_t sum = 0;
            for (std::uint8_t const byte : ctx.pool().bytes(backed))
                sum += byte;
            CRUCIBLE_TEST_ASSERT(kTest, sum == 0 && ctx.pool().block_bytes() == 4096);
            *crucible::test::host_ptr<std::uint8_t>(ctx.pool().slot_ptr(SlotId{0}, backed)) = 0x5A;
        }
        CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(other).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, !ctx.pool().is_backed() && ctx.pool().block_bytes() == 0);
    }
    ::fixy::check::pass(kTest, "  test_region_that_comes_back_is_planned: PASSED\n");
}

// A switch from a backed pool to a region whose pool the host cannot give refuses
// with storage_refused, at the position 0 and after a shared prefix of one op.  The
// context records after it, as after deactivate: it does not go back to the
// old region.  A planned pool asks for no block, so the same switch passes.  The context then activates the small region again.  The
// switches run in a child under an address-space limit.
static void test_switch_past_the_room_records(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(test, [] noexcept {
        ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
        const crucible::DagRef<RegionNode> small = make_region_of_pool(arena, 256);
        const crucible::DagRef<RegionNode> roomless = make_region_of_pool(arena, kRoomlessPoolBytes);
        crucible::test::LeaseRig rig{g_test.alloc, small};
        crucible::HeldRegions::Holder roomless_source{};
        crucible::test::lease_region(rig.held, roomless_source, roomless);
        crucible::RegionCache cache{};
        cache.insert(rig.held, roomless_source);
        const crucible::RegionCache::Slot alternate =
            cache.find(roomless->content_hash).expect("the cache holds the region with the roomless pool");
        CrucibleContext ctx{g_test.alloc, rig.held};

        constexpr ::fixy::FixedArray<uint32_t, 2> kPositions{0u, 1u};
        uint64_t refusals = 0;
        for (const uint32_t div_pos : kPositions) {
            CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, small));
            CRUCIBLE_TEST_ASSERT(kTest, ctx.switch_region(cache, alternate, div_pos).is_ok());
            CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, roomless) && !ctx.pool().is_backed());
            CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
            static_cast<void>(crucible::test::back_pool(ctx));
            CRUCIBLE_TEST_ASSERT(kTest, ctx.switch_region(cache, alternate, div_pos).err()
                                            == ::fixy::some(ActivationRefusal::storage_refused));
            ++refusals;
            CRUCIBLE_TEST_ASSERT(kTest, is_as_after_deactivate(ctx) && ctx.storage_refusals() == refusals);
            CRUCIBLE_TEST_ASSERT(kTest, ctx.with_compiled([](crucible::CompiledScope&) noexcept {}).is_none());
        }
        // A refused switch is no divergence of an op, and the entry of the
        // cache keeps its lease.
        CRUCIBLE_TEST_ASSERT(kTest, ctx.diverged_count() == 0 && cache.size() == 1);
        CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).is_ok());
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::replays_region(ctx, small));
    });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_switch_past_the_room_records: PASSED\n");
}

using PlanRefusal = crucible::BackgroundThread::PlanRefusal;

// A region of two ops whose plan the planner makes from a copy of slots, as
// the publish stage makes it: the region holds the plan only when the planner
// gives one.  The refusal of the planner goes to refusal.  Complexity: O(n)
// for n slots, plus the packing of the planner.
static crucible::DagRef<RegionNode> make_region_of_planned_slots(::fixy::BumpArena<DagArena>& arena,
                                                                 ::fixy::View<TensorSlot const> slots,
                                                                 ::fixy::Option<PlanRefusal>& refusal) {
    return ::foundation::core::with_arena_frame(arena, [slots, &refusal](auto& frame) noexcept {
        auto ops_run = frame.template build_array<TraceEntry>(g_test.alloc, ::fixy::ElementCount{2},
                                                              [](::fixy::RunStart) noexcept { return TraceEntry{}; });
        const auto region = crucible::mint_dag_node<RegionNode>(g_test.alloc, frame);
        frame.store(region, &RegionNode::ops, ops_run);
        auto planned = crucible::test::plan_in_frame(g_test.alloc, frame, slots);
        if (planned.is_err()) {
            refusal = std::move(planned).err();
        } else {
            frame.store(region, &RegionNode::plan, std::move(planned).expect("the test above found the plan"));
        }
        return region.weaken();
    });
}

// The child of a test of a refused plan: it plans the slots as the publish
// stage does, then activates the region.  The region of a refused plan has no
// plan, so the activation gives no_plan, and the context records as after
// deactivate.  A planner that gives the plan leaves the region with a plan
// that PoolAllocator::init refuses by a precondition, and the child ends.
static void activate_planned_slots(::fixy::View<TensorSlot const> slots, PlanRefusal expected) {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    ::fixy::Option<PlanRefusal> refusal{};
    const crucible::DagRef<RegionNode> region = make_region_of_planned_slots(arena, slots, refusal);
    crucible::test::LeaseRig rig{g_test.alloc, region};
    CrucibleContext ctx{g_test.alloc, rig.held};
    CRUCIBLE_TEST_ASSERT(kTest, ctx.activate(rig.source()).err() == ::fixy::some(ActivationRefusal::no_plan));
    CRUCIBLE_TEST_ASSERT(kTest, is_as_after_deactivate(ctx) && ctx.storage_refusals() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, refusal == ::fixy::some(expected) && region->plan.option().is_none());
}

// A region of more slots than a pool takes (PoolAllocator::kMaxNumSlots) gets
// no plan from the planner, so it stays eager, and its activation gives
// no_plan.  Each slot is external, so the planner reads no lifetime.  The
// activation runs in a child, because a plan of that many slots ends the
// process in PoolAllocator::init.
static void test_slots_past_the_pool_stay_eager(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(test, [] noexcept {
        constexpr uint32_t kCount = crucible::PoolAllocator::kMaxNumSlots + 1;
        ::fixy::HeapArray<TensorSlot> const slots = ::fixy::mint_heap_array_with<TensorSlot>(
            g_test.alloc, ::fixy::HeapCount<TensorSlot>::constant<kCount>(), [](size_t position) noexcept {
                TensorSlot slot{};
                slot.is_external = true;
                slot.slot_id = SlotId{::fixy::narrow<uint32_t>(position).expect("a position is below kCount")};
                return slot;
            });
        activate_planned_slots(slots.view(), PlanRefusal::SlotCountTooLarge);
    });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_slots_past_the_pool_stay_eager: PASSED\n");
}

// A region whose plan needs a pool larger than a pool takes
// (PoolAllocator::kMaxPoolBytes) gets no plan from the planner, so it stays
// eager, and its activation gives no_plan.  The two slots of 160 GiB live at
// the same time, so the pool takes 320 GiB.  The activation runs in a child,
// because a plan of that pool ends the process in PoolAllocator::init.
static void test_pool_past_the_ceiling_stays_eager(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(test, [] noexcept {
        ::fixy::HeapArray<TensorSlot> const slots = ::fixy::mint_heap_array_with<TensorSlot>(
            g_test.alloc, ::fixy::HeapCount<TensorSlot>::constant<2>(), [](size_t position) noexcept {
                TensorSlot slot{};
                slot.nbytes = uint64_t{160} << 30;
                slot.birth_op = OpIndex{0};
                slot.death_op = OpIndex{1};
                slot.slot_id = SlotId{::fixy::narrow<uint32_t>(position).expect("a position is below two")};
                return slot;
            });
        activate_planned_slots(slots.view(), PlanRefusal::PoolTooLarge);
    });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_pool_past_the_ceiling_stays_eager: PASSED\n");
}

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_crucible_context:\n");
    // Each test of a refused pool runs its activations in a child process, so
    // main runs them first.
    test_activation_past_the_room_records(kTest);
    test_replay_goes_on_with_no_room_for_the_block(kTest);
    test_switch_past_the_room_records(kTest);
    test_slots_past_the_pool_stay_eager(kTest);
    test_pool_past_the_ceiling_stays_eager(kTest);
    test_initial_state();
    test_activate();
    test_activate_no_plan();
    test_full_replay();
    test_divergence();
    test_reactivate();
    test_region_that_comes_back_is_planned();
    test_external_slots();
    test_register_external_refusals();
    test_a_source_of_a_different_table_ends_the_process();
    test_external_reads_follow_the_region();
    test_a_computing_context_binds_the_external_reads();
    test_a_computing_region_with_no_list_ends_the_process();
    test_integration_sweep_line();
    test_divergence_counter();
    test_slot_views();
    test_external_blocks_live_for_their_scope();
    ::fixy::check::pass(kTest, "test_crucible_context: all tests passed\n");
    return 0;
}
