// A switch of region copies the live slots of the shared prefix into the new
// pool, for a plan of each count of slots that the pool takes.  A new slot
// smaller than its old slot takes only the bytes that it holds.  The programs of
// test_region_switch.cpp compute through the pool across a switch.

#include "context_rig.h"
#include <crucible/CrucibleContext.h>
#include <crucible/RegionCache.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <foundation/effects/Effect.h>

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The foreground context of the Vigil that the test stands for.
constexpr crucible::VigilFgCtx kVigilForeground = ::foundation::effects::testing::foreground<crucible::Vigil>();

}  // namespace

namespace {

using crucible::CrucibleContext;
using crucible::DeviceType;
using crucible::Layout;
using crucible::MemoryPlan;
using crucible::OpIndex;
using crucible::RegionNode;
using crucible::ScalarType;
using crucible::SchemaHash;
using crucible::ShapeHash;
using crucible::SlotId;
using crucible::TensorMeta;
using crucible::TensorSlot;
using crucible::TraceEntry;
using crucible::TraceNodeKind;

constexpr std::uint64_t kSlotBytes = 256;

// The byte that the output of the shared prefix holds.
constexpr std::uint8_t kPrefixByte = 0x5A;

// The body of with_output_views that writes kPrefixByte into each byte of each
// output, and gives their count.
constexpr auto kFillOutputs = [](auto& views) noexcept {
    std::size_t count = 0;
    std::move(views).drain([&count](auto view) noexcept {
        for (std::uint8_t& byte : view) {
            byte = kPrefixByte;
            ++count;
        }
    });
    return count;
};

// Replays the first op of the active region, and fills its output.  True when
// the output has the count of bytes.
[[nodiscard]] bool fill_prefix_output(CrucibleContext& context, std::size_t bytes) {
    static_cast<void>(crucible::test::back_pool(context));
    const auto is_filled = [bytes](crucible::KernelScope& kernels) noexcept {
        crucible::CompiledScope& scope = kernels.compiled();
        return scope.advance(SchemaHash{100}, ShapeHash{200}).status() == crucible::ReplayStatus::MATCH
            && scope
                   .with_output_views<std::uint8_t>(crucible::test::backed_pool_of(scope),
                                                    crucible::mint_compared_tensors(kernels), kFillOutputs)
                   .is_ok_and([bytes](std::size_t const& count) noexcept { return count == bytes; });
    };
    return context.with_kernels(is_filled).value_or(false);
}

// Every slot is internal and kSlotBytes wide, so slot i sits at offset
// i * kSlotBytes and no two slots overlap.  The plan and its slots are in the
// arena of the frame.
template <class Fresh>
crucible::DagFrameRef<MemoryPlan, Fresh> make_plan(::foundation::effects::Alloc alloc, crucible::DagFrame<Fresh>& frame,
                                                   crucible::DagFrameRun<TensorSlot, Fresh>& slots_run) {
    const auto count = static_cast<std::uint32_t>(slots_run.size());
    std::uint32_t index = 0;
    for (TensorSlot& slot : slots_run.view()) {
        slot = {.offset_bytes = index * kSlotBytes,
                .nbytes = kSlotBytes,
                .birth_op = OpIndex{0},
                .death_op = OpIndex{2},
                .dtype = ScalarType::Float,
                .device_type = DeviceType::CPU,
                .device_idx = 0,
                .layout = Layout::Strided,
                .is_external = false,
                .pad = {},
                .slot_id = SlotId{index},
                .pad2 = {}};
        ++index;
    }
    const auto plan = frame.template make<MemoryPlan>(alloc);
    frame.store(plan, &MemoryPlan::slots, slots_run);
    plan->num_external = 0;
    plan->pool_bytes = count * kSlotBytes;
    plan->device_type = DeviceType::CPU;
    plan->device_idx = 0;
    return plan;
}

auto g_test = ::foundation::effects::testing::test();
using Bytes = ::fixy::Quantity<::fixy::unit::Byte, std::size_t>;

// Two operations with the same hashes in each region, so the first one is
// the shared prefix of a switch at position 1.  The metadata of their outputs
// is zero, in the arena of the frame, and the switch reads none of it.
template <class Fresh>
void make_ops(crucible::DagFrame<Fresh>& frame, crucible::DagFrameRun<TraceEntry, Fresh>& ops_run,
              std::type_identity_t<crucible::DagFrameRun<SlotId const, Fresh>> outputs) {
    auto output_metas_run = frame.array(g_test.alloc, 2, TensorMeta{});
    for (std::uint32_t index = 0; index < 2; index++) {
        const auto op = crucible::hold_op(ops_run, index);
        op->schema_hash = SchemaHash{100 + index};
        op->shape_hash = ShapeHash{200 + index};
        TraceEntry::set_outputs(
            frame, op,
            output_metas_run.window(::fixy::RunStart{::fixy::ElementCount{index}}, ::fixy::ElementCount{1})
                .expect("a test region has one output for each op"),
            frame.array(g_test.alloc, 1, crucible::StorageSource{}),
            outputs.window(::fixy::RunStart{::fixy::ElementCount{index}}, ::fixy::ElementCount{1})
                .expect("a test region has one output for each op"));
    }
}

// A region of two ops and the plan, which one frame on the arena builds.  The
// frame makes the ops and gives the frame and the run of the ops to fill,
// which fills the ops and gives the plan of the region in the frame.  The
// other fields of the region keep their defaults, so the hashes stay zero.
template <class Fill>
crucible::DagRef<RegionNode> build_region(::foundation::effects::Alloc alloc,
                                          ::fixy::BumpArena<crucible::DagArena>& arena, Fill const& fill) {
    return ::foundation::core::with_arena_frame(arena, [alloc, &fill](auto& frame) noexcept {
        auto ops_run = frame.template build_array<TraceEntry>(alloc, ::fixy::ElementCount{2},
                                                              [](::fixy::RunStart) noexcept { return TraceEntry{}; });
        const auto plan = fill(frame, ops_run);
        const auto region = crucible::mint_dag_node<RegionNode>(alloc, frame);
        frame.store(region, &RegionNode::ops, ops_run);
        frame.store(region, &RegionNode::plan, plan);
        return region.weaken();
    });
}

// Activates a region of two slots and fills the output of its first op, then
// switches at position 1 to a region whose plan has new_count slots.  The first
// op of the new region writes slot new_slot.  True when the context replays the
// new region, and that slot holds the bytes of the old output.
bool switch_to_plan(std::uint32_t new_count, std::uint32_t new_slot) {
    auto test = ::foundation::effects::testing::test();
    // A run of slots larger than a block takes a block of its own.
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{4096});
    const crucible::DagRef<RegionNode> old_region =
        build_region(test.alloc, arena, [&test](auto& frame, auto& old_ops_run) noexcept {
            make_ops(frame, old_ops_run, ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0}, SlotId{1}));
            auto old_slots_run = frame.array(test.alloc, std::size_t{2}, TensorSlot{});
            return make_plan(test.alloc, frame, old_slots_run);
        });

    const crucible::DagRef<RegionNode> new_region =
        build_region(test.alloc, arena, [&test, new_slot, new_count](auto& frame, auto& new_ops_run) noexcept {
            make_ops(frame, new_ops_run, ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{new_slot}, SlotId{0}));
            auto new_slots_run = frame.array(test.alloc, std::size_t{new_count}, TensorSlot{});
            return make_plan(test.alloc, frame, new_slots_run);
        });

    // The switch takes the new region from an entry of the cache, whose lease
    // holds it.  The entry takes its lease before the context binds the table.
    crucible::test::LeaseRig rig{::foundation::effects::testing::test().alloc, old_region};
    crucible::HeldRegions::Holder fresh{};
    crucible::test::lease_region(rig.held, fresh, new_region);
    crucible::RegionCache cache{};
    cache.insert(rig.held, fresh);
    const crucible::RegionCache::Slot entry =
        cache.find(new_region->content_hash).expect("the cache holds the new region");
    CrucibleContext context{::foundation::effects::testing::test().alloc, rig.held, crucible::ReplayUse::compute};
    CRUCIBLE_TEST_ASSERT(kTest, context.activate(rig.source()).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, fill_prefix_output(context, kSlotBytes));
    if (context.switch_region(cache, entry, 1).is_err()) return false;
    // The switch of a backed pool backs the new one.
    CRUCIBLE_TEST_ASSERT(kTest, context.pool().is_backed());
    const auto backed = crucible::test::back_pool(context);
    const auto holds_prefix = [](std::uint8_t const& byte) noexcept { return byte == kPrefixByte; };
    return crucible::test::replays_region(context, new_region)
        && context.pool()
               .bytes(backed)
               .window(new_slot * kSlotBytes, kSlotBytes)
               .expect("the plan holds the slot")
               .walk()
               .all_of(holds_prefix);
}

// A plan of each count of slots migrates, with the slot of the shared prefix
// at its first place, inside it and at its end.
void test_each_count_of_slots_migrates() {
    for (const std::uint32_t count : ::fixy::FixedArray<std::uint32_t, 5>{1u, 64u, 1024u, 1025u, 5000u}) {
        CRUCIBLE_TEST_ASSERT(kTest, switch_to_plan(count, 0));
        CRUCIBLE_TEST_ASSERT(kTest, switch_to_plan(count, count / 2));
        CRUCIBLE_TEST_ASSERT(kTest, switch_to_plan(count, count - 1));
    }
    ::fixy::check::pass(kTest, "  test_each_count_of_slots_migrates: PASSED\n");
}

// The old slot of the shared prefix holds two times the bytes of its new slot,
// and the new slot ends the new pool.  The switch copies the bytes that the
// new slot holds.  A copy of the whole old slot writes past the end of the
// new pool, which AddressSanitizer reports in a Debug build.
void test_smaller_new_slot_takes_its_own_size() {
    auto test = ::foundation::effects::testing::test();
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{4096});
    // The two regions write slot 0 with each op.  The old region holds a slot
    // of two times the bytes of the slot of the new region.
    const crucible::DagRef<RegionNode> old_region =
        build_region(test.alloc, arena, [&test](auto& frame, auto& ops_run) noexcept {
            make_ops(frame, ops_run, ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0}, SlotId{0}));
            auto wide_slot_run = frame.array(test.alloc, std::size_t{1}, TensorSlot{});
            // A plain View of an arena run: the View carries no brand of its arena.
            ::fixy::View<TensorSlot, 1> const wide_slot =
                wide_slot_run.view().template window<1>(0).expect("the run holds one slot");
            const auto old_plan = make_plan(test.alloc, frame, wide_slot_run);
            wide_slot.at(::fixy::index<0>()).nbytes = 2 * kSlotBytes;
            old_plan->pool_bytes = 2 * kSlotBytes;
            return old_plan;
        });

    const crucible::DagRef<RegionNode> new_region =
        build_region(test.alloc, arena, [&test](auto& frame, auto& ops_run) noexcept {
            make_ops(frame, ops_run, ::fixy::check::run_of(kTest, test.alloc, frame, SlotId{0}, SlotId{0}));
            auto narrow_slot_run = frame.array(test.alloc, std::size_t{1}, TensorSlot{});
            return make_plan(test.alloc, frame, narrow_slot_run);
        });

    // The entry of the new region takes its lease before the context binds the
    // table.
    crucible::test::LeaseRig rig{::foundation::effects::testing::test().alloc, old_region};
    crucible::HeldRegions::Holder fresh{};
    crucible::test::lease_region(rig.held, fresh, new_region);
    crucible::RegionCache cache{};
    cache.insert(rig.held, fresh);
    const crucible::RegionCache::Slot entry =
        cache.find(new_region->content_hash).expect("the cache holds the new region");
    CrucibleContext context{::foundation::effects::testing::test().alloc, rig.held, crucible::ReplayUse::compute};
    CRUCIBLE_TEST_ASSERT(kTest, context.activate(rig.source()).is_ok());
    // The output of the first op holds each byte of the old slot.
    CRUCIBLE_TEST_ASSERT(kTest, fill_prefix_output(context, 2 * kSlotBytes));
    CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 1).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, context.pool().is_backed() && context.pool().block_bytes() == kSlotBytes);
    {
        const auto backed = crucible::test::back_pool(context);
        for (const std::uint8_t byte : context.pool().bytes(backed)) {
            CRUCIBLE_TEST_ASSERT(kTest, byte == kPrefixByte);
        }
    }
    // The scope after the switch holds the plan of the new region, so the
    // output of the op of the shared prefix has the size of its new slot.
    const auto has_new_window = [](crucible::KernelScope& kernels) noexcept {
        crucible::CompiledScope& scope = kernels.compiled();
        return scope
            .with_output_views<std::uint8_t>(crucible::test::backed_pool_of(scope),
                                             crucible::mint_compared_tensors(kernels), kFillOutputs)
            .is_ok_and([](std::size_t const& count) noexcept { return count == kSlotBytes; });
    };
    CRUCIBLE_TEST_ASSERT(kTest, context.with_kernels(has_new_window) == ::fixy::some(true));
    ::fixy::check::pass(kTest, "  test_smaller_new_slot_takes_its_own_size: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_crucible_context_migration:\n");
    test_each_count_of_slots_migrates();
    test_smaller_new_slot_takes_its_own_size();
    ::fixy::check::pass(kTest, "test_crucible_context_migration: all tests passed\n");
    return 0;
}
