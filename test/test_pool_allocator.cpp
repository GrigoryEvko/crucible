#include <crucible/PoolAllocator.h>
#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/Spans.h>
#include <foundation/effects/Effect.h>
#include "foundation/limited_child.h"
#include "plan_rig.h"
#include "tensor_data.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

}  // namespace

using crucible::DagArena;

using crucible::PoolAllocator;
using crucible::MemoryPlan;
using crucible::TensorSlot;
using crucible::SlotId;
using crucible::OpIndex;
using crucible::ScalarType;
using crucible::DeviceType;
using crucible::Layout;
using crucible::test::host_data;
using crucible::test::host_ptr;

// The offsets here are written by hand rather than produced by the
// planner, so these tests exercise the allocator on its own.
// The pool is minted live on the thread that holds a Vigil's producer
// claim.  These tests run the pool without a Vigil, so they take that
// context from the test door.
static constexpr crucible::VigilFgCtx kVigilForeground = ::foundation::effects::testing::foreground<crucible::Vigil>();

// A plan of a copy of the slots in the arena (test/plan_rig.h).
static crucible::DagRef<MemoryPlan const> make_manual_plan(::fixy::BumpArena<DagArena>& arena,
                                                           ::fixy::View<TensorSlot const> slots, uint64_t pool_bytes,
                                                           uint32_t num_ext) {
    return crucible::test::manual_plan(::foundation::effects::testing::test().alloc, arena, slots, pool_bytes, num_ext);
}

static void test_basic_init() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto slots_run = arena.array(::foundation::effects::testing::test().alloc, 3, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots = slots_run.view();
    *slots.get(0).expect("the run holds three slots") = {.offset_bytes = 0,
                                                         .nbytes = 1024,
                                                         .birth_op = OpIndex{0},
                                                         .death_op = OpIndex{5},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{0},
                                                         .pad2 = {}};
    *slots.get(1).expect("the run holds three slots") = {.offset_bytes = 1024,
                                                         .nbytes = 2048,
                                                         .birth_op = OpIndex{1},
                                                         .death_op = OpIndex{4},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{1},
                                                         .pad2 = {}};
    *slots.get(2).expect("the run holds three slots") = {.offset_bytes = 0,
                                                         .nbytes = 512,
                                                         .birth_op = OpIndex{0},
                                                         .death_op = OpIndex{7},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = true,
                                                         .pad = {},
                                                         .slot_id = SlotId{2},
                                                         .pad2 = {}};

    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), 3072, 1);
    MemoryPlan const& plan = *plan_ref;

    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    // The view is checked once, here.  Every later call that takes it
    // treats it as proof and re-checks nothing.
    auto pv = pool.mint_initialized_view(kVigilForeground);

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_initialized());
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_base().is_some());
    CRUCIBLE_TEST_ASSERT(kTest, is_aligned<PoolAllocator::ALIGNMENT>(pool.pool_base().expect("the pool holds bytes")));
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_bytes() == 3072);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_slots() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_external() == 1);

    // Each byte of the pool reads zero before the first write of a slot, in
    // each build, so a read of an unwritten slot gives the same bytes on each
    // run.
    std::uint64_t pool_sum = 0;
    for (std::uint8_t const byte : pool.bytes()) {
        pool_sum += byte;
    }
    CRUCIBLE_TEST_ASSERT(kTest, pool_sum == 0);

    auto* base = host_ptr<char>(pool.pool_base());
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{0}, pv)) == base + 0);
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{1}, pv)) == base + 1024);

    // The base is aligned and both offsets are multiples of the
    // alignment, so every internal slot inherits the alignment.
    CRUCIBLE_TEST_ASSERT(kTest, is_aligned<256>(pool.slot_ptr(SlotId{0}, pv).expect("slot 0 is pooled")));
    CRUCIBLE_TEST_ASSERT(kTest, is_aligned<256>(pool.slot_ptr(SlotId{1}, pv).expect("slot 1 is pooled")));

    // An external slot has no place in the pool, so it holds no address
    // until someone registers storage for it.
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{2}, pv).is_none());

    ::fixy::check::pass(kTest, "  test_basic_init: PASSED\n");
}

static void test_external_registration() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto slots_run = arena.array(::foundation::effects::testing::test().alloc, 2, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots = slots_run.view();
    *slots.get(0).expect("the run holds two slots") = {.offset_bytes = 0,
                                                       .nbytes = 1024,
                                                       .birth_op = OpIndex{0},
                                                       .death_op = OpIndex{3},
                                                       .dtype = ScalarType::Float,
                                                       .device_type = DeviceType::CPU,
                                                       .device_idx = 0,
                                                       .layout = Layout::Strided,
                                                       .is_external = false,
                                                       .pad = {},
                                                       .slot_id = SlotId{0},
                                                       .pad2 = {}};
    *slots.get(1).expect("the run holds two slots") = {.offset_bytes = 0,
                                                       .nbytes = 512,
                                                       .birth_op = OpIndex{0},
                                                       .death_op = OpIndex{3},
                                                       .dtype = ScalarType::Float,
                                                       .device_type = DeviceType::CPU,
                                                       .device_idx = 0,
                                                       .layout = Layout::Strided,
                                                       .is_external = true,
                                                       .pad = {},
                                                       .slot_id = SlotId{1},
                                                       .pad2 = {}};

    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), 1024, 1);
    MemoryPlan const& plan = *plan_ref;

    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    auto pv = pool.mint_initialized_view(kVigilForeground);

    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{1}, pv).is_none());

    // This buffer stands in for a parameter tensor the pool does not own.
    alignas(256) char fake_param[512]{};
    pool.register_external(SlotId{1}, host_data(fake_param), pv);

    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{1}, pv)) == fake_param);

    ::fixy::check::pass(kTest, "  test_external_registration: PASSED\n");
}

// The three offsets are laid out end to end with no overlap, which is
// the precondition the isolation check below rests on.
static void test_write_read_isolation() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto slots_run = arena.array(::foundation::effects::testing::test().alloc, 3, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots = slots_run.view();
    *slots.get(0).expect("the run holds three slots") = {.offset_bytes = 0,
                                                         .nbytes = 256,
                                                         .birth_op = OpIndex{0},
                                                         .death_op = OpIndex{3},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{0},
                                                         .pad2 = {}};
    *slots.get(1).expect("the run holds three slots") = {.offset_bytes = 256,
                                                         .nbytes = 512,
                                                         .birth_op = OpIndex{1},
                                                         .death_op = OpIndex{4},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{1},
                                                         .pad2 = {}};
    *slots.get(2).expect("the run holds three slots") = {.offset_bytes = 768,
                                                         .nbytes = 256,
                                                         .birth_op = OpIndex{2},
                                                         .death_op = OpIndex{5},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{2},
                                                         .pad2 = {}};

    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), 1024, 0);
    MemoryPlan const& plan = *plan_ref;

    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    auto pv = pool.mint_initialized_view(kVigilForeground);

    std::memset(host_ptr(pool.slot_ptr(SlotId{0}, pv)), 0xAA, 256);
    std::memset(host_ptr(pool.slot_ptr(SlotId{1}, pv)), 0xBB, 512);
    std::memset(host_ptr(pool.slot_ptr(SlotId{2}, pv)), 0xCC, 256);

    auto* p0 = host_ptr<uint8_t>(pool.slot_ptr(SlotId{0}, pv));
    auto* p1 = host_ptr<uint8_t>(pool.slot_ptr(SlotId{1}, pv));
    auto* p2 = host_ptr<uint8_t>(pool.slot_ptr(SlotId{2}, pv));

    for (uint32_t i = 0; i < 256; i++)
        CRUCIBLE_TEST_ASSERT(kTest, p0[i] == 0xAA);
    for (uint32_t i = 0; i < 512; i++)
        CRUCIBLE_TEST_ASSERT(kTest, p1[i] == 0xBB);
    for (uint32_t i = 0; i < 256; i++)
        CRUCIBLE_TEST_ASSERT(kTest, p2[i] == 0xCC);

    ::fixy::check::pass(kTest, "  test_write_read_isolation: PASSED\n");
}

// A plan whose slots are all external asks for no pool at all, so the
// allocator must report itself initialized while holding no memory.
static void test_all_external() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto slots_run = arena.array(::foundation::effects::testing::test().alloc, 2, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots = slots_run.view();
    *slots.get(0).expect("the run holds two slots") = {.offset_bytes = 0,
                                                       .nbytes = 1024,
                                                       .birth_op = OpIndex{0},
                                                       .death_op = OpIndex{3},
                                                       .dtype = ScalarType::Float,
                                                       .device_type = DeviceType::CPU,
                                                       .device_idx = 0,
                                                       .layout = Layout::Strided,
                                                       .is_external = true,
                                                       .pad = {},
                                                       .slot_id = SlotId{0},
                                                       .pad2 = {}};
    *slots.get(1).expect("the run holds two slots") = {.offset_bytes = 0,
                                                       .nbytes = 2048,
                                                       .birth_op = OpIndex{0},
                                                       .death_op = OpIndex{5},
                                                       .dtype = ScalarType::Float,
                                                       .device_type = DeviceType::CPU,
                                                       .device_idx = 0,
                                                       .layout = Layout::Strided,
                                                       .is_external = true,
                                                       .pad = {},
                                                       .slot_id = SlotId{1},
                                                       .pad2 = {}};

    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), 0, 2);
    MemoryPlan const& plan = *plan_ref;

    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    auto pv = pool.mint_initialized_view(kVigilForeground);

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_initialized());
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_base().is_none());
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_bytes() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_slots() == 2);

    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{0}, pv).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{1}, pv).is_none());

    alignas(256) char buf_a[1024]{};
    alignas(256) char buf_b[2048]{};
    pool.register_external(SlotId{0}, host_data(buf_a), pv);
    pool.register_external(SlotId{1}, host_data(buf_b), pv);
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{0}, pv)) == buf_a);
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{1}, pv)) == buf_b);

    ::fixy::check::pass(kTest, "  test_all_external: PASSED\n");
}

static void test_reinit() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto slots_a_run = arena.array(::foundation::effects::testing::test().alloc, 1, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots_a = slots_a_run.view();
    *slots_a.get(0).expect("the run holds one slot") = {.offset_bytes = 0,
                                                        .nbytes = 512,
                                                        .birth_op = OpIndex{0},
                                                        .death_op = OpIndex{3},
                                                        .dtype = ScalarType::Float,
                                                        .device_type = DeviceType::CPU,
                                                        .device_idx = 0,
                                                        .layout = Layout::Strided,
                                                        .is_external = false,
                                                        .pad = {},
                                                        .slot_id = SlotId{0},
                                                        .pad2 = {}};

    const crucible::DagRef<MemoryPlan const> plan_a_ref = make_manual_plan(arena, slots_a_run.view(), 512, 0);
    MemoryPlan const& plan_a = *plan_a_ref;

    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan_a).expect("the host gives the pool");
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_bytes() == 512);
    const ::fixy::Option<::fixy::RunAddress> old_base = pool.pool_base();

    pool.destroy();
    CRUCIBLE_TEST_ASSERT(kTest, !pool.is_initialized());

    auto slots_b_run = arena.array(::foundation::effects::testing::test().alloc, 2, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots_b = slots_b_run.view();
    *slots_b.get(0).expect("the run holds two slots") = {.offset_bytes = 0,
                                                         .nbytes = 1024,
                                                         .birth_op = OpIndex{0},
                                                         .death_op = OpIndex{5},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{0},
                                                         .pad2 = {}};
    *slots_b.get(1).expect("the run holds two slots") = {.offset_bytes = 1024,
                                                         .nbytes = 2048,
                                                         .birth_op = OpIndex{1},
                                                         .death_op = OpIndex{4},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{1},
                                                         .pad2 = {}};

    const crucible::DagRef<MemoryPlan const> plan_b_ref = make_manual_plan(arena, slots_b_run.view(), 3072, 0);
    MemoryPlan const& plan_b = *plan_b_ref;
    pool.init(::foundation::effects::testing::test().alloc, plan_b).expect("the host gives the pool");
    auto pv_b = pool.mint_initialized_view(kVigilForeground);

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_initialized());
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_bytes() == 3072);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_slots() == 2);
    // The old base is deliberately not compared against the new one: an
    // allocator is free to hand the same address back after the release.
    (void)old_base;

    auto* base = host_ptr<char>(pool.pool_base());
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{0}, pv_b)) == base);
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{1}, pv_b)) == base + 1024);

    ::fixy::check::pass(kTest, "  test_reinit: PASSED\n");
}

// The plan here comes from the real planner, so the offsets are whatever
// it chooses and the assertions never name one.  The lifetimes are
// picked so that slot 2 outlives slot 1's death and can legitimately be
// placed in the space slot 1 vacated.
static void test_integration_with_sweep_line() {
    auto test = ::foundation::effects::testing::test();

    constexpr uint32_t N = 4;
    ::fixy::BumpArena<DagArena> slot_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{size_t{1} << 16});
    auto slots_run = slot_arena.array(test.alloc, N, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots = slots_run.view();
    *slots.get(0).expect("the run holds four slots") = {.offset_bytes = 0,
                                                        .nbytes = 1024,
                                                        .birth_op = OpIndex{0},
                                                        .death_op = OpIndex{5},
                                                        .dtype = ScalarType::Float,
                                                        .device_type = DeviceType::CPU,
                                                        .device_idx = 0,
                                                        .layout = Layout::Strided,
                                                        .is_external = false,
                                                        .pad = {},
                                                        .slot_id = SlotId{0},
                                                        .pad2 = {}};
    *slots.get(1).expect("the run holds four slots") = {.offset_bytes = 0,
                                                        .nbytes = 2048,
                                                        .birth_op = OpIndex{1},
                                                        .death_op = OpIndex{3},
                                                        .dtype = ScalarType::Float,
                                                        .device_type = DeviceType::CPU,
                                                        .device_idx = 0,
                                                        .layout = Layout::Strided,
                                                        .is_external = false,
                                                        .pad = {},
                                                        .slot_id = SlotId{1},
                                                        .pad2 = {}};
    *slots.get(2).expect("the run holds four slots") = {.offset_bytes = 0,
                                                        .nbytes = 1024,
                                                        .birth_op = OpIndex{4},
                                                        .death_op = OpIndex{7},
                                                        .dtype = ScalarType::Float,
                                                        .device_type = DeviceType::CPU,
                                                        .device_idx = 0,
                                                        .layout = Layout::Strided,
                                                        .is_external = false,
                                                        .pad = {},
                                                        .slot_id = SlotId{2},
                                                        .pad2 = {}};
    *slots.get(3).expect("the run holds four slots") = {.offset_bytes = 0,
                                                        .nbytes = 512,
                                                        .birth_op = OpIndex{0},
                                                        .death_op = OpIndex{7},
                                                        .dtype = ScalarType::Float,
                                                        .device_type = DeviceType::CPU,
                                                        .device_idx = 0,
                                                        .layout = Layout::Strided,
                                                        .is_external = true,
                                                        .pad = {},
                                                        .slot_id = SlotId{3},
                                                        .pad2 = {}};

    // The plan and the planned copy of the slots are in the arena of the
    // slots.
    const crucible::DagRef<crucible::MemoryPlan> plan_storage =
        crucible::test::plan_in_arena(test.alloc, slot_arena, slots_run.view())
            .expect("the slots of the test fit in 64 bits");
    const crucible::MemoryPlan& plan = *plan_storage;
    CRUCIBLE_TEST_ASSERT(kTest, plan.pool_bytes > 0);

    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    auto pv = pool.mint_initialized_view(kVigilForeground);

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_initialized());
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_bytes() == plan.pool_bytes);

    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{3}, pv).is_none());

    alignas(256) char fake_param[512]{};
    pool.register_external(SlotId{3}, host_data(fake_param), pv);
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr(pool.slot_ptr(SlotId{3}, pv)) == fake_param);

    // Slot 0 is alive alongside slot 1 and then alongside slot 2, while
    // slots 1 and 2 are never alive at the same time.  So only the pairs
    // that overlap are required to stay isolated.

    // Both slots are alive here.
    auto* p0 = host_ptr<uint8_t>(pool.slot_ptr(SlotId{0}, pv));
    auto* p1 = host_ptr<uint8_t>(pool.slot_ptr(SlotId{1}, pv));
    std::memset(p0, 0x11, 1024);
    std::memset(p1, 0x22, 2048);
    for (uint32_t i = 0; i < 1024; i++)
        CRUCIBLE_TEST_ASSERT(kTest, p0[i] == 0x11);
    for (uint32_t i = 0; i < 2048; i++)
        CRUCIBLE_TEST_ASSERT(kTest, p1[i] == 0x22);

    // Slot 1 is dead by now, so writing slot 2 is allowed to overwrite
    // its bytes and nothing below reads them again.
    auto* p2 = host_ptr<uint8_t>(pool.slot_ptr(SlotId{2}, pv));
    std::memset(p2, 0x33, 1024);
    // Slot 0 is still alive, so its bytes must survive that write.
    for (uint32_t i = 0; i < 1024; i++)
        CRUCIBLE_TEST_ASSERT(kTest, p0[i] == 0x11);
    for (uint32_t i = 0; i < 1024; i++)
        CRUCIBLE_TEST_ASSERT(kTest, p2[i] == 0x33);

    ::fixy::check::pass(kTest, "  test_integration_with_sweep_line: PASSED\n");
}

// The pool is memory of the host, so each pooled slot is on the host
// device, also when the plan records a different device for the slot.  A
// registered slot keeps the device that its owner states.
static void test_device_of_slots() {
    const crucible::TensorDevice accelerator{DeviceType::CUDA, 0};
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto slots_run = arena.array(::foundation::effects::testing::test().alloc, 2, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots = slots_run.view();
    *slots.get(0).expect("the run holds two slots") = {.offset_bytes = 0,
                                                       .nbytes = 256,
                                                       .birth_op = OpIndex{0},
                                                       .death_op = OpIndex{3},
                                                       .dtype = ScalarType::Float,
                                                       .device_type = DeviceType::CUDA,
                                                       .device_idx = 0,
                                                       .layout = Layout::Strided,
                                                       .is_external = false,
                                                       .pad = {},
                                                       .slot_id = SlotId{0},
                                                       .pad2 = {}};
    *slots.get(1).expect("the run holds two slots") = {.offset_bytes = 0,
                                                       .nbytes = 256,
                                                       .birth_op = OpIndex{0},
                                                       .death_op = OpIndex{3},
                                                       .dtype = ScalarType::Float,
                                                       .device_type = DeviceType::CUDA,
                                                       .device_idx = 0,
                                                       .layout = Layout::Strided,
                                                       .is_external = true,
                                                       .pad = {},
                                                       .slot_id = SlotId{1},
                                                       .pad2 = {}};

    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), 256, 1);
    MemoryPlan const& plan = *plan_ref;
    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    auto pv = pool.mint_initialized_view(kVigilForeground);

    const crucible::TensorData pooled = pool.slot_data(SlotId{0}, pv).expect("slot 0 is pooled");
    CRUCIBLE_TEST_ASSERT(kTest, pooled.device() == crucible::kHostDevice);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::some(pooled.address()) == pool.slot_ptr(SlotId{0}, pv));
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_data(SlotId{1}, pv).is_none());

    auto fake_param_run = arena.array(::foundation::effects::testing::test().alloc, 256, static_cast<unsigned char>(0));
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<unsigned char> const fake_param = fake_param_run.view();
    const ::fixy::RunAddress param = ::fixy::mint_run_address(fake_param, 0).expect("the buffer holds 256 bytes");
    pool.register_external(SlotId{1}, crucible::TensorData{param, accelerator}, pv);
    CRUCIBLE_TEST_ASSERT(kTest,
                         pool.slot_data(SlotId{1}, pv) == ::fixy::some(crucible::TensorData{param, accelerator}));
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{1}, pv) == ::fixy::some(param));

    ::fixy::check::pass(kTest, "  test_device_of_slots: PASSED\n");
}

// The slot-bounds checks in PoolAllocator::init are CRUCIBLE_FATAL_INVARIANT
// rather than contract clauses, so that they hold whatever the contract
// evaluation semantic is set to for the translation unit doing the including.
// The pointer they guard later becomes a memcpy destination.
//
// The guard ends the process by design, so the init runs in a child through
// expect_dies of the Check family.  Running this with NDEBUG defined is the
// point of it: the same body under a bare assert returns normally and hands
// out the pointer.
static void expect_abort_on_init(::fixy::TestRunnerCtx const& test, const TensorSlot& slot, uint64_t pool_bytes,
                                 ::fixy::TextView refusal) {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto const slots_run = arena.array(::foundation::effects::testing::test().alloc, 1, slot);
    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), pool_bytes, 0);
    MemoryPlan const& plan = *plan_ref;
    ::fixy::check::expect_dies(
        test,
        [&plan] noexcept {
            PoolAllocator pool;
            pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
        },
        refusal);
}

static void test_slot_bounds_guard_is_armed(::fixy::TestRunnerCtx const& test) {
    TensorSlot past_end = {.offset_bytes = 512,
                           .nbytes = 1024,  // 512 + 1024 runs 512 bytes past a 1024-byte pool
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
    expect_abort_on_init(
        test, past_end, 1024,
        ::fixy::TextView{"PoolAllocator: slot 0 does not fit the pool: offset=512 nbytes=1024 pool_bytes=1024"});

    TensorSlot misaligned = {.offset_bytes = 1,  // not a multiple of PoolAllocator::ALIGNMENT
                             .nbytes = 16,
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
    expect_abort_on_init(
        test, misaligned, 4096,
        ::fixy::TextView{"PoolAllocator: slot 0 does not fit the pool: offset=1 nbytes=16 pool_bytes=4096"});

    ::fixy::check::pass(test, "  test_slot_bounds_guard_is_armed: PASSED\n");
}

// The column of bytes.  A pooled slot reads its window of the pool.  An external
// slot with no registration, an external slot with an address alone, a slot of no
// byte and the id with no slot read no View.  The address of a pooled slot is the
// first byte of its View.  Only a scope of a context registers the View of an
// external slot (test_crucible_context).
static void test_slot_views() {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto slots_run = arena.array(::foundation::effects::testing::test().alloc, 3, TensorSlot{});
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<TensorSlot> const slots = slots_run.view();
    *slots.get(0).expect("the run holds three slots") = {.offset_bytes = 256,
                                                         .nbytes = 64,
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
    *slots.get(1).expect("the run holds three slots") = {.offset_bytes = 0,
                                                         .nbytes = 32,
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
    *slots.get(2).expect("the run holds three slots") = {.offset_bytes = 512,
                                                         .nbytes = 0,
                                                         .birth_op = OpIndex{0},
                                                         .death_op = OpIndex{1},
                                                         .dtype = ScalarType::Float,
                                                         .device_type = DeviceType::CPU,
                                                         .device_idx = 0,
                                                         .layout = Layout::Strided,
                                                         .is_external = false,
                                                         .pad = {},
                                                         .slot_id = SlotId{2},
                                                         .pad2 = {}};
    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), 1024, 1);
    MemoryPlan const& plan = *plan_ref;

    PoolAllocator pool;
    pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    auto pv = pool.mint_initialized_view(kVigilForeground);

    const auto is_count = [](::fixy::View<float const> const& values) noexcept { return values.size() == 16; };
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<float>(SlotId{0}, pv).is_some_and(is_count));
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<float>(SlotId{1}, pv).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<float>(SlotId{2}, pv).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<float>(SlotId::none(), pv).is_none());

    // The address of pooled slot 0 is the first byte of its View, the byte
    // of the pool at its offset.  Pooled slot 2 holds no byte, so its address
    // is the byte of the pool at its offset, and its View is empty.
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<std::uint8_t>(SlotId{0}, pv)
                                    .is_some_and([&pool, &pv](::fixy::View<std::uint8_t const> bytes) noexcept {
                                        return bytes.size() == 64
                                            && host_ptr<char>(pool.slot_ptr(SlotId{0}, pv))
                                                   == host_ptr<char>(pool.pool_base()) + 256;
                                    }));
    CRUCIBLE_TEST_ASSERT(kTest, host_ptr<char>(pool.slot_ptr(SlotId{2}, pv)) == host_ptr<char>(pool.pool_base()) + 512);

    ::foundation::AlignedBytes owner = ::foundation::mint_aligned_bytes_zeroed(
        ::foundation::effects::testing::test().alloc, ::fixy::BlockBytes<64>::constant<64>());

    // A registration by address alone gives the slot no bytes.
    pool.register_external(
        SlotId{1},
        crucible::TensorData{::fixy::mint_run_address(owner.view(), 0).expect("the block holds 64 bytes"),
                             crucible::kHostDevice},
        pv);
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{1}, pv) == ::fixy::mint_run_address(owner.view(), 0));
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<float>(SlotId{1}, pv).is_none());

    ::fixy::check::pass(kTest, "  test_slot_views: PASSED\n");
}

// A pool of static storage.  A body reaches it by a second name, which no type
// gate of the body door sees.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[static-owner-second](loan-key-static, static-borrow): a static owner is the second name of a change in the body of its lend")
static constinit PoolAllocator g_lent_pool{};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// Lends the address column of the static pool to a body that calls change, and
// gives the count of the slots that the column holds after the change.
template <class Change>
static std::size_t change_the_lent_pool(Change const& change) noexcept {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto const slots_run = arena.array(::foundation::effects::testing::test().alloc, 1,
                                       TensorSlot{.offset_bytes = 0,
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
                                                  .pad2 = {}});
    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), 256, 0);
    MemoryPlan const& plan = *plan_ref;
    g_lent_pool.init(::foundation::effects::testing::test().alloc, plan).expect("the host gives the pool");
    auto const pv = g_lent_pool.mint_initialized_view(kVigilForeground);
    return g_lent_pool.with_addresses(pv, [&change](crucible::AddressColumn column) noexcept {
        change();
        return column.size();
    });
}

// A change of the pool through a second name in a body that holds its column
// ends the process, also after a nested lend.  The same change after the body is
// the control.
static void test_lent_pool_refuses_a_change() {
    constexpr ::fixy::TextView refusal{
        "foundation: fatal: an init, a detach or the end of a PoolAllocator while a body door lends it"};
    ::fixy::check::expect_dies(
        kTest, [] noexcept { static_cast<void>(change_the_lent_pool([] noexcept { g_lent_pool.destroy(); })); },
        refusal);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(change_the_lent_pool([] noexcept {
                auto const pv = g_lent_pool.mint_initialized_view(kVigilForeground);
                crucible::PoolBlock const block = g_lent_pool.detach(pv);
                static_cast<void>(block.view().size());
            }));
        },
        refusal);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(change_the_lent_pool([] noexcept {
                g_lent_pool.init(::foundation::effects::testing::test().alloc, MemoryPlan{})
                    .expect("the init of a lent pool ends the process before it asks for storage");
            }));
        },
        refusal);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(change_the_lent_pool([] noexcept {
                auto const pv = g_lent_pool.mint_initialized_view(kVigilForeground);
                static_cast<void>(g_lent_pool.with_addresses(
                    pv, [](crucible::AddressColumn column) noexcept { return column.size(); }));
                g_lent_pool.destroy();
            }));
        },
        refusal);
    CRUCIBLE_TEST_ASSERT(kTest, change_the_lent_pool([] noexcept {}) == 1);
    g_lent_pool.destroy();
    CRUCIBLE_TEST_ASSERT(kTest, !g_lent_pool.is_initialized());

    ::fixy::check::pass(kTest, "  test_lent_pool_refuses_a_change: PASSED\n");
}

// A pool that the address space of a limited child does not hold, below
// kMaxPoolBytes, so the precondition of init admits its plan.
constexpr uint64_t kRoomlessPoolBytes = uint64_t{64} << 30;

// The pooled slot of 256 bytes at the offset 0 of each plan of the refusal
// tests.
constexpr TensorSlot kFirstSlot{.offset_bytes = 0,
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

// True when the pool is in the state before an init: no bytes, no slot and no
// external slot.
[[nodiscard]] static bool is_empty_pool(PoolAllocator const& pool) {
    return !pool.is_initialized() && pool.pool_bytes() == 0 && pool.num_slots() == 0 && pool.num_external() == 0
        && pool.pool_base().is_none();
}

// An init of the small plan passes on the pool, which shows that a refused
// init left it ready for a new init.
static void require_small_init(PoolAllocator& pool, MemoryPlan const& small) {
    CRUCIBLE_TEST_ASSERT(kTest, pool.init(::foundation::effects::testing::test().alloc, small).is_ok());
    CRUCIBLE_TEST_ASSERT(kTest, pool.is_initialized() && pool.pool_bytes() == 256 && pool.num_slots() == 1);
    auto const pv = pool.mint_initialized_view(kVigilForeground);
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{0}, pv) == pool.pool_base());
}

// A plan whose pool the host cannot give refuses the init with
// out_of_memory, and the process goes on.  The pool stays empty, and an init
// of a small plan then passes.  The init runs in a child under an
// address-space limit (foundation/limited_child.h), so the request touches no
// memory of the host, and the child exits with the code 0.
static void test_pool_past_the_room_refuses_the_init(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(test, [] noexcept {
        auto const alloc = ::foundation::effects::testing::test().alloc;
        ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
        auto const slots_run = arena.array(alloc, 1, kFirstSlot);
        const crucible::DagRef<MemoryPlan const> roomless =
            make_manual_plan(arena, slots_run.view(), kRoomlessPoolBytes, 0);
        const crucible::DagRef<MemoryPlan const> small = make_manual_plan(arena, slots_run.view(), 256, 0);

        PoolAllocator pool;
        CRUCIBLE_TEST_ASSERT(kTest,
                             pool.init(alloc, *roomless).err() == ::fixy::some(::fixy::AllocError::out_of_memory));
        CRUCIBLE_TEST_ASSERT(kTest, is_empty_pool(pool));
        require_small_init(pool, *small);
    });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_pool_past_the_room_refuses_the_init: PASSED\n");
}

// The room of the child of the next test, and the count of the slots of its
// plan: the host gives the 256 bytes of the pool, and the column of the bytes
// of the slots, of 16 bytes for each slot, is past the room.
constexpr std::size_t kColumnRoomBytes = std::size_t{4} << 20;
constexpr std::size_t kRoomlessSlots = PoolAllocator::kMaxNumSlots;

// The columns of the slots that the host cannot give refuse the init too,
// after the bytes of the pool came.  The bytes go back, the pool stays empty,
// and an init of a small plan then passes.  The test builds the plans before
// the child starts, so the child asks only for the storage of the pool.
static void test_columns_past_the_room_refuse_the_init(::fixy::TestRunnerCtx const& test) {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    TensorSlot external{kFirstSlot};
    external.is_external = true;
    auto const many_slots = arena.array(alloc, kRoomlessSlots, external);
    const crucible::DagRef<MemoryPlan const> roomless = make_manual_plan(arena, many_slots.view(), 256, 0);
    auto const one_slot = arena.array(alloc, 1, kFirstSlot);
    const crucible::DagRef<MemoryPlan const> small = make_manual_plan(arena, one_slot.view(), 256, 0);

    ::fixy::process::ChildReport const report =
        crucible::test::run_under_limit(test, ::fixy::ByteCount{kColumnRoomBytes}, [roomless, small] noexcept {
            PoolAllocator pool;
            CRUCIBLE_TEST_ASSERT(kTest, pool.init(::foundation::effects::testing::test().alloc, *roomless).err()
                                            == ::fixy::some(::fixy::AllocError::out_of_memory));
            CRUCIBLE_TEST_ASSERT(kTest, is_empty_pool(pool));
            require_small_init(pool, *small);
        });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_columns_past_the_room_refuse_the_init: PASSED\n");
}

// A pool promises zero in each of its bytes, also when the allocator gives it a block
// that an owner wrote.  An owner writes each byte of a block of more than 2 MiB and
// ends, and the pool of the same bytes comes after it.  The allocator of the base keeps
// such a block, and it gives it to the next request of its size on the same node.  A build
// whose blocks come from another allocator moves no count of the spans, and there the test
// reads the bytes alone.
static void read_a_pool_on_a_written_block() {
    constexpr std::size_t kPoolBytes = std::size_t{6} << 20;
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    TensorSlot whole{kFirstSlot};
    whole.nbytes = kPoolBytes;
    auto const slots_run = arena.array(alloc, 1, whole);
    const crucible::DagRef<MemoryPlan const> plan = make_manual_plan(arena, slots_run.view(), kPoolBytes, 0);
    std::uint64_t const gives = ::foundation::alloc::process_span_counts().stack_gives;
    static_cast<void>(::foundation::mint_aligned_bytes(alloc, ::fixy::BlockBytes<64>::constant<kPoolBytes>())
                          .fill(std::uint8_t{0xA5}));
    ::foundation::alloc::SpanCounts const written = ::foundation::alloc::process_span_counts();

    PoolAllocator pool;
    pool.init(alloc, *plan).expect("the host gives the pool");
    bool const is_block_of_the_base = written.stack_gives != gives;
    CRUCIBLE_TEST_ASSERT(kTest, !is_block_of_the_base
                                    || ::foundation::alloc::process_span_counts().stack_takes > written.stack_takes);
    auto const pv = pool.mint_initialized_view(kVigilForeground);
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<std::uint64_t>(SlotId{0}, pv)
                                    .is_some_and([](::fixy::View<std::uint64_t const> const& words) noexcept {
                                        std::uint64_t seen = 0;
                                        for (std::uint64_t const word : words)
                                            seen |= word;
                                        return seen == 0 && words.size() == kPoolBytes / sizeof(std::uint64_t);
                                    }));
}

// Runs the case above on a thread that stays on the CPU where this thread runs at the call, so
// the kernel moves it to no other node between the two blocks.
static void test_pool_on_a_written_block_reads_zero() {
    ::foundation::algebra::lattices::AffinityMask const one_cpu =
        ::foundation::algebra::lattices::mask_of_cpu(
            ::fixy::sched::read_current_cpu(kTest).expect("the kernel gives the CPU of this thread"))
            .expect("the CPU of this thread has a mask");
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{.affinity = one_cpu}, []() noexcept {
        read_a_pool_on_a_written_block();
    }).expect("the host starts the thread of the test");
    ::fixy::check::pass(kTest, "  test_pool_on_a_written_block_reads_zero: PASSED\n");
}

// A pool with no init gives no proof that it is initialized: the mint of the
// view ends the process.  Such a pool has no slot, so a registration with the
// view of another pool ends the process at its one test of the slot id.
static void test_pool_with_no_init_ends_the_process(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            PoolAllocator pool;
            auto const pv = pool.mint_initialized_view(kVigilForeground);
            static_cast<void>(pool.slot_ptr(SlotId{0}, pv).is_some());
        },
        ::fixy::TextView{"an init gives the pool the slots of a plan"});
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            auto const alloc = ::foundation::effects::testing::test().alloc;
            ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
            auto const slots_run = arena.array(alloc, 1, kFirstSlot);
            const crucible::DagRef<MemoryPlan const> small = make_manual_plan(arena, slots_run.view(), 256, 0);
            PoolAllocator live;
            require_small_init(live, *small);
            auto const pv_of_live = live.mint_initialized_view(kVigilForeground);
            crucible::TensorData const data{
                live.slot_ptr(SlotId{0}, pv_of_live).expect("the pool holds the slot of the small plan"),
                crucible::kHostDevice};
            PoolAllocator pool;
            pool.register_external(SlotId{0}, data, pv_of_live);
        },
        ::fixy::TextView{"a row write at the position 0 of columns of 0 rows"});
    ::fixy::check::pass(test, "  test_pool_with_no_init_ends_the_process: PASSED\n");
}

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_pool_allocator:\n");
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    // Each test of a refused pool runs its init in a child process, so main
    // runs them first.
    test_pool_past_the_room_refuses_the_init(test);
    test_columns_past_the_room_refuse_the_init(test);
    test_pool_with_no_init_ends_the_process(test);
    test_basic_init();
    test_external_registration();
    test_write_read_isolation();
    test_all_external();
    test_reinit();
    test_integration_with_sweep_line();
    test_device_of_slots();
    test_slot_views();
    test_lent_pool_refuses_a_change();
    test_pool_on_a_written_block_reads_zero();
    test_slot_bounds_guard_is_armed(test);
    ::fixy::check::pass(test, "test_pool_allocator: all tests passed\n");
    return 0;
}
