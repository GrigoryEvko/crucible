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

// Plans the pool and backs it, and gives the proof of the block.
[[nodiscard]] static PoolAllocator::BackedView plan_and_back(PoolAllocator& pool CRUCIBLE_LIFETIMEBOUND,
                                                             MemoryPlan const& plan) {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    pool.init(alloc, plan).expect("the host gives the table of the slots");
    return pool.back(alloc, plan).expect("the host gives the block of the pool");
}
static PoolAllocator::BackedView plan_and_back(PoolAllocator&&, MemoryPlan const&) =
    delete("a temporary pool releases its block at the end of the statement");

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
    // The view is checked once, here.  Every later call that takes it
    // treats it as proof and re-checks nothing.
    auto const pv = plan_and_back(pool, plan);

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned());
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_base(pv).is_some());
    CRUCIBLE_TEST_ASSERT(kTest,
                         is_aligned<PoolAllocator::ALIGNMENT>(pool.pool_base(pv).expect("the pool holds bytes")));
    CRUCIBLE_TEST_ASSERT(kTest, pool.block_bytes() == 3072);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_slots() == 3);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_external() == 1);

    // Each byte of the pool reads zero before the first write of a slot, in
    // each build, so a read of an unwritten slot gives the same bytes on each
    // run.
    std::uint64_t pool_sum = 0;
    for (std::uint8_t const byte : pool.bytes(pv)) {
        pool_sum += byte;
    }
    CRUCIBLE_TEST_ASSERT(kTest, pool_sum == 0);

    auto* base = host_ptr<char>(pool.pool_base(pv));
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
    auto const pv = plan_and_back(pool, plan);

    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{1}, pv).is_none());

    // This buffer stands in for a parameter tensor the pool does not own.
    alignas(256) char fake_param[512]{};
    pool.register_external(SlotId{1}, host_data(fake_param), pool.mint_planned_view(kVigilForeground));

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
    auto const pv = plan_and_back(pool, plan);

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
    auto const pv = plan_and_back(pool, plan);

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned());
    CRUCIBLE_TEST_ASSERT(kTest, pool.pool_base(pv).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, pool.block_bytes() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_slots() == 2);

    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{0}, pv).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{1}, pv).is_none());

    alignas(256) char buf_a[1024]{};
    alignas(256) char buf_b[2048]{};
    pool.register_external(SlotId{0}, host_data(buf_a), pool.mint_planned_view(kVigilForeground));
    pool.register_external(SlotId{1}, host_data(buf_b), pool.mint_planned_view(kVigilForeground));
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
    static_cast<void>(plan_and_back(pool, plan_a));
    CRUCIBLE_TEST_ASSERT(kTest, pool.block_bytes() == 512);

    // The new pool can stand at the address of the old one, because an
    // allocator can give the same address back after the release.
    pool.destroy();
    CRUCIBLE_TEST_ASSERT(kTest, !pool.is_planned());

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
    auto const alloc = ::foundation::effects::testing::test().alloc;
    pool.init(alloc, plan_b).expect("the host gives the table of the slots");
    auto const pv_b = pool.back(alloc, plan_b).expect("the host gives the block of the pool");

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned());
    CRUCIBLE_TEST_ASSERT(kTest, pool.block_bytes() == 3072);
    CRUCIBLE_TEST_ASSERT(kTest, pool.num_slots() == 2);

    auto* base = host_ptr<char>(pool.pool_base(pv_b));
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
    auto const pv = plan_and_back(pool, plan);

    CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned());
    CRUCIBLE_TEST_ASSERT(kTest, pool.block_bytes() == plan.pool_bytes);
    // The bound of the plan holds the block of the pool and a column for each fact of a slot.
    auto const most = PoolAllocator::most_memory_of(::fixy::ElementCount{size_t{pool.num_slots()}},
                                                    ::fixy::ByteCount{size_t{plan.pool_bytes}});
    CRUCIBLE_TEST_ASSERT(kTest, most.heap.raw() >= pool.block_bytes() + pool.num_slots() * sizeof(::fixy::RunAddress)
                                    && most.own_pages.raw() == 0);

    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{3}, pv).is_none());

    alignas(256) char fake_param[512]{};
    pool.register_external(SlotId{3}, host_data(fake_param), pool.mint_planned_view(kVigilForeground));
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
    auto const pv = plan_and_back(pool, plan);

    const crucible::TensorData pooled = pool.slot_data(SlotId{0}, pv).expect("slot 0 is pooled");
    CRUCIBLE_TEST_ASSERT(kTest, pooled.device() == crucible::kHostDevice);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::some(pooled.address()) == pool.slot_ptr(SlotId{0}, pv));
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_data(SlotId{1}, pv).is_none());

    auto fake_param_run = arena.array(::foundation::effects::testing::test().alloc, 256, static_cast<unsigned char>(0));
    // A plain View of an arena run: the View carries no brand of its arena.
    ::fixy::View<unsigned char> const fake_param = fake_param_run.view();
    const ::fixy::RunAddress param = ::fixy::mint_run_address(fake_param, 0).expect("the buffer holds 256 bytes");
    pool.register_external(SlotId{1}, crucible::TensorData{param, accelerator},
                           pool.mint_planned_view(kVigilForeground));
    CRUCIBLE_TEST_ASSERT(kTest,
                         pool.slot_data(SlotId{1}, pv) == ::fixy::some(crucible::TensorData{param, accelerator}));
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{1}, pv) == ::fixy::some(param));

    ::fixy::check::pass(kTest, "  test_device_of_slots: PASSED\n");
}

// The slot-bounds checks in PoolAllocator::back are CRUCIBLE_FATAL_INVARIANT
// rather than contract clauses, so that they hold whatever the contract
// evaluation semantic is set to for the translation unit doing the including.
// The pointer they guard later becomes a memcpy destination.
//
// The guard ends the process by design, so the back runs in a child through
// expect_dies of the Check family.  Running this with NDEBUG defined is the
// point of it: the same body under a bare assert returns normally and hands
// out the pointer.
static void expect_abort_on_back(::fixy::TestRunnerCtx const& test, const TensorSlot& slot, uint64_t pool_bytes,
                                 ::fixy::TextView refusal) {
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    auto const slots_run = arena.array(::foundation::effects::testing::test().alloc, 1, slot);
    const crucible::DagRef<MemoryPlan const> plan_ref = make_manual_plan(arena, slots_run.view(), pool_bytes, 0);
    MemoryPlan const& plan = *plan_ref;
    ::fixy::check::expect_dies(
        test,
        [&plan] noexcept {
            PoolAllocator pool;
            static_cast<void>(plan_and_back(pool, plan));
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
    expect_abort_on_back(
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
    expect_abort_on_back(
        test, misaligned, 4096,
        ::fixy::TextView{"PoolAllocator: slot 0 does not fit the pool: offset=1 nbytes=16 pool_bytes=4096"});

    // A pool of no byte takes no memory, and the guard stands for it too.
    TensorSlot in_no_pool = misaligned;
    in_no_pool.offset_bytes = 0;
    expect_abort_on_back(
        test, in_no_pool, 0,
        ::fixy::TextView{"PoolAllocator: slot 0 does not fit the pool: offset=0 nbytes=16 pool_bytes=0"});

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
    auto const pv = plan_and_back(pool, plan);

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
                                                   == host_ptr<char>(pool.pool_base(pv)) + 256;
                                    }));
    CRUCIBLE_TEST_ASSERT(kTest,
                         host_ptr<char>(pool.slot_ptr(SlotId{2}, pv)) == host_ptr<char>(pool.pool_base(pv)) + 512);

    ::foundation::AlignedBytes owner = ::foundation::mint_aligned_bytes_zeroed(
        ::foundation::effects::testing::test().alloc, ::fixy::BlockBytes<64>::constant<64>());

    // A registration by address alone gives the slot no bytes.
    pool.register_external(
        SlotId{1},
        crucible::TensorData{::fixy::mint_run_address(owner.view(), 0).expect("the block holds 64 bytes"),
                             crucible::kHostDevice},
        pool.mint_planned_view(kVigilForeground));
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
    auto const pv = plan_and_back(g_lent_pool, plan);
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
        "foundation: fatal: an init, a back, a detach or the end of a PoolAllocator while a body door lends it"};
    ::fixy::check::expect_dies(
        kTest, [] noexcept { static_cast<void>(change_the_lent_pool([] noexcept { g_lent_pool.destroy(); })); },
        refusal);
    ::fixy::check::expect_dies(
        kTest,
        [] noexcept {
            static_cast<void>(change_the_lent_pool([] noexcept {
                crucible::PoolBlock const block = g_lent_pool.detach();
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
                auto const pv = g_lent_pool.mint_backed_view(kVigilForeground).expect("the pool is backed");
                static_cast<void>(g_lent_pool.with_addresses(
                    pv, [](crucible::AddressColumn column) noexcept { return column.size(); }));
                g_lent_pool.destroy();
            }));
        },
        refusal);
    CRUCIBLE_TEST_ASSERT(kTest, change_the_lent_pool([] noexcept {}) == 1);
    g_lent_pool.destroy();
    CRUCIBLE_TEST_ASSERT(kTest, !g_lent_pool.is_planned());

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
    return !pool.is_planned() && !pool.is_backed() && pool.block_bytes() == 0 && pool.num_slots() == 0
        && pool.num_external() == 0;
}

// An init and a back of the small plan pass on the pool, which shows that a
// refused init left it ready for a new init.
static void require_small_init(PoolAllocator& pool, MemoryPlan const& small) {
    auto const pv = plan_and_back(pool, small);
    CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned() && pool.block_bytes() == 256 && pool.num_slots() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{0}, pv) == pool.pool_base(pv));
}

// A plan whose pool the host cannot give passes the init, which asks for no
// byte of it, and refuses the back with out_of_memory.  The process goes on, and
// the pool stays planned: each registered slot keeps its address, no block
// stands, and a second back asks the host again.  After its end the pool takes a
// small plan.  The pool runs in a child under an address-space limit
// (foundation/limited_child.h), so the request touches no memory of the host, and
// the child exits with the code 0.
static void test_pool_past_the_room_refuses_the_back(::fixy::TestRunnerCtx const& test) {
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(test, [] noexcept {
        auto const alloc = ::foundation::effects::testing::test().alloc;
        ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
        ::fixy::BumpArena<DagArena> small_arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
        auto const slots_run = small_arena.array(alloc, 1, kFirstSlot);
        TensorSlot external{kFirstSlot};
        external.is_external = true;
        external.slot_id = SlotId{1};
        auto const two_slots =
            arena.build_array<TensorSlot>(alloc, ::fixy::ElementCount{2}, [&external](::fixy::RunStart at) noexcept {
                return at.value().raw() == 0 ? kFirstSlot : external;
            });
        const crucible::DagRef<MemoryPlan const> roomless =
            make_manual_plan(arena, two_slots.view(), kRoomlessPoolBytes, 1);
        const crucible::DagRef<MemoryPlan const> small = make_manual_plan(small_arena, slots_run.view(), 256, 0);

        PoolAllocator pool;
        CRUCIBLE_TEST_ASSERT(kTest, pool.init(alloc, *roomless).is_ok());
        ::foundation::AlignedBytes owner =
            ::foundation::mint_aligned_bytes_zeroed(alloc, ::fixy::BlockBytes<64>::constant<64>());
        pool.register_external(
            SlotId{1},
            crucible::TensorData{::fixy::mint_run_address(owner.view(), 0).expect("the block holds 64 bytes"),
                                 crucible::TensorDevice{DeviceType::CUDA, 0}},
            pool.mint_planned_view(kVigilForeground));
        for (int attempt = 0; attempt < 2; ++attempt) {
            CRUCIBLE_TEST_ASSERT(kTest,
                                 pool.back(alloc, *roomless).err() == ::fixy::some(::fixy::AllocError::out_of_memory));
            CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned() && !pool.is_backed() && pool.block_bytes() == 0);
            CRUCIBLE_TEST_ASSERT(kTest, pool.num_slots() == 2 && pool.num_external() == 1);
            CRUCIBLE_TEST_ASSERT(kTest, pool.slot_device(SlotId{1}, pool.mint_planned_view(kVigilForeground))
                                            == crucible::TensorDevice{DeviceType::CUDA, 0});
        }
        pool.destroy();
        CRUCIBLE_TEST_ASSERT(kTest, is_empty_pool(pool));
        require_small_init(pool, *small);
    });
    crucible::test::require_clean_exit(test, report);
    ::fixy::check::pass(test, "  test_pool_past_the_room_refuses_the_back: PASSED\n");
}

// The room of the child of the next test, and the count of the slots of its
// plan: the column of the bytes of the slots, of 16 bytes for each slot, is past
// the room.
constexpr std::size_t kColumnRoomBytes = std::size_t{4} << 20;
constexpr std::size_t kRoomlessSlots = PoolAllocator::kMaxNumSlots;

// The columns of the slots that the host cannot give refuse the init.  The pool
// stays empty, and an init of a small plan then passes.  The test builds the plans before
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
    auto const pv = plan_and_back(pool, *plan);
    bool const is_block_of_the_base = written.stack_gives != gives;
    CRUCIBLE_TEST_ASSERT(kTest, !is_block_of_the_base
                                    || ::foundation::alloc::process_span_counts().stack_takes > written.stack_takes);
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

// The plan of the tests of the two states: a pooled slot of 6 MiB, and an
// external slot.
static constexpr std::size_t kTwoStateBytes = std::size_t{6} << 20;
[[nodiscard]] static crucible::DagRef<MemoryPlan const> make_two_state_plan(::fixy::BumpArena<DagArena>& arena) {
    TensorSlot whole{kFirstSlot};
    whole.nbytes = kTwoStateBytes;
    TensorSlot external{kFirstSlot};
    external.is_external = true;
    external.slot_id = SlotId{1};
    auto const slots = arena.build_array<TensorSlot>(
        ::foundation::effects::testing::test().alloc, ::fixy::ElementCount{2},
        [&whole, &external](::fixy::RunStart at) noexcept { return at.value().raw() == 0 ? whole : external; });
    return make_manual_plan(arena, slots.view(), kTwoStateBytes, 1);
}

// An init takes no block: the allocator gives no span for the 6 MiB of the plan.
// The device of each slot and the registration of an external slot need none.  A
// back takes one block, and the registered slot keeps its address and its device.  A
// second back takes nothing and gives the same addresses.  After an end the pool is
// planned again with no block, also when the same plan comes back.
static void test_planned_pool_takes_no_block() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<MemoryPlan const> plan = make_two_state_plan(arena);
    ::foundation::AlignedBytes owner =
        ::foundation::mint_aligned_bytes_zeroed(alloc, ::fixy::BlockBytes<64>::constant<64>());
    const crucible::TensorData given{::fixy::mint_run_address(owner.view(), 0).expect("the block holds 64 bytes"),
                                     crucible::TensorDevice{DeviceType::CUDA, 0}};
    auto const count_takes = [] noexcept {
        ::foundation::alloc::SpanCounts const counts = ::foundation::alloc::process_span_counts();
        return counts.stack_takes + counts.fresh_maps;
    };

    PoolAllocator pool;
    for (int round = 0; round < 2; ++round) {
        std::uint64_t const takes = count_takes();
        pool.init(alloc, *plan).expect("the host gives the table of the slots");
        CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned() && !pool.is_backed() && pool.block_bytes() == 0);
        CRUCIBLE_TEST_ASSERT(kTest, pool.mint_backed_view(kVigilForeground).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, count_takes() == takes);
        auto const planned = pool.mint_planned_view(kVigilForeground);
        CRUCIBLE_TEST_ASSERT(kTest, pool.slot_device(SlotId{0}, planned) == crucible::kHostDevice);
        pool.register_external(SlotId{1}, given, planned);

        auto const pv = pool.back(alloc, *plan).expect("the host gives the block of the pool");
        CRUCIBLE_TEST_ASSERT(kTest, pool.is_backed() && pool.block_bytes() == kTwoStateBytes);
        CRUCIBLE_TEST_ASSERT(kTest, pool.slot_data(SlotId{1}, pv) == ::fixy::some(given));
        CRUCIBLE_TEST_ASSERT(kTest, pool.slot_ptr(SlotId{0}, pv) == pool.pool_base(pv));
        *host_ptr<std::uint8_t>(pool.slot_ptr(SlotId{0}, pv)) = 0x5A;
        std::uint64_t const backed_takes = count_takes();
        // A second back gives the proof of the same block, and it writes no byte.
        auto const again = pool.back(alloc, *plan).expect("the block of a backed pool stands");
        CRUCIBLE_TEST_ASSERT(kTest, *host_ptr<std::uint8_t>(pool.slot_ptr(SlotId{0}, again)) == 0x5A);
        CRUCIBLE_TEST_ASSERT(kTest, count_takes() == backed_takes);

        pool.destroy();
        CRUCIBLE_TEST_ASSERT(kTest, is_empty_pool(pool));
    }
    ::fixy::check::pass(kTest, "  test_planned_pool_takes_no_block: PASSED\n");
}

// The next plan of a pool starts on the block of the plan before it: the allocator gives no span,
// each byte stays as the block holds it, and no registration of the old plan stays.  A block of
// another count than the plan ends the process.
static void test_plan_starts_on_a_block() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<MemoryPlan const> plan = make_two_state_plan(arena);
    ::foundation::AlignedBytes owner =
        ::foundation::mint_aligned_bytes_zeroed(alloc, ::fixy::BlockBytes<64>::constant<64>());
    const crucible::TensorData given{::fixy::mint_run_address(owner.view(), 0).expect("the block holds 64 bytes"),
                                     crucible::TensorDevice{DeviceType::CUDA, 0}};
    std::size_t const regions = crucible::warden::HotRegionRegistry::instance.size();

    PoolAllocator pool;
    pool.init(alloc, *plan).expect("the host gives the table of the slots");
    pool.register_external(SlotId{1}, given, pool.mint_planned_view(kVigilForeground));
    *host_ptr<std::uint8_t>(
        pool.slot_ptr(SlotId{0}, pool.back(alloc, *plan).expect("the host gives the block of the pool"))) = 0x5A;
    ::foundation::alloc::SpanCounts const before = ::foundation::alloc::process_span_counts();
    crucible::PoolBlock block = pool.detach();
    CRUCIBLE_TEST_ASSERT(kTest, is_empty_pool(pool));
    auto const first = ::foundation::core::address_of(block.view().get(0).expect("the block holds a byte"));

    auto const pv = pool.start_plan(alloc, *plan, std::move(block)).expect("the host gives the table of the slots");
    ::foundation::alloc::SpanCounts const after = ::foundation::alloc::process_span_counts();
    CRUCIBLE_TEST_ASSERT(kTest, after.stack_takes == before.stack_takes && after.fresh_maps == before.fresh_maps);
    CRUCIBLE_TEST_ASSERT(kTest, pool.is_backed() && pool.block_bytes() == kTwoStateBytes);
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_data(SlotId{1}, pv).is_none());
    CRUCIBLE_TEST_ASSERT(kTest, pool.slot_view<std::uint8_t>(SlotId{0}, pv)
                                    .is_some_and([first](::fixy::View<std::uint8_t const> const& bytes) noexcept {
                                        return bytes.size() == kTwoStateBytes
                                            && ::foundation::core::address_of(bytes.get(0).expect("a byte")) == first
                                            && *bytes.get(0).expect("a byte") == 0x5A;
                                    }));
    CRUCIBLE_TEST_ASSERT(kTest, crucible::warden::HotRegionRegistry::instance.size() == regions + 1);

    ::fixy::check::expect_dies(
        kTest,
        [plan] noexcept {
            PoolAllocator other;
            static_cast<void>(
                other.start_plan(::foundation::effects::testing::test().alloc, *plan, crucible::PoolBlock{}));
        },
        ::fixy::TextView{"block.view().size() == plan.pool_bytes"});
    // A block with the count of the plan and with 2 MiB more storage than its bound.
    ::fixy::check::expect_dies(
        kTest,
        [plan] noexcept {
            auto const alloc_in_child = ::foundation::effects::testing::test().alloc;
            crucible::PoolBlock larger{::foundation::mint_aligned_bytes_zeroed(
                alloc_in_child, ::fixy::BlockBytes<crucible::warden::kHugePageBytes>::constant<kTwoStateBytes + 1>())};
            PoolAllocator other;
            static_cast<void>(other.start_plan(alloc_in_child, *plan,
                                               std::move(larger).recounted(::fixy::ByteCount{kTwoStateBytes})));
        },
        ::fixy::TextView{"block.storage_bytes().raw() <= most_block_bytes_of"});
    ::fixy::check::pass(kTest, "  test_plan_starts_on_a_block: PASSED\n");
}

// The registry of the hot regions holds the bytes of a block from the back to the
// end of the pool.  A planned pool has no region.
static void test_hot_region_of_a_block() {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<MemoryPlan const> plan = make_two_state_plan(arena);
    std::size_t const regions = crucible::warden::HotRegionRegistry::instance.size();
    PoolAllocator pool;
    pool.init(alloc, *plan).expect("the host gives the table of the slots");
    CRUCIBLE_TEST_ASSERT(kTest, crucible::warden::HotRegionRegistry::instance.size() == regions);
    static_cast<void>(pool.back(alloc, *plan).expect("the host gives the block of the pool"));
    CRUCIBLE_TEST_ASSERT(kTest, crucible::warden::HotRegionRegistry::instance.size() == regions + 1);
    pool.destroy();
    CRUCIBLE_TEST_ASSERT(kTest, crucible::warden::HotRegionRegistry::instance.size() == regions);
    ::fixy::check::pass(kTest, "  test_hot_region_of_a_block: PASSED\n");
}

// A child of a fork has a copy of a planned pool, and it can back it: the child
// writes and reads its own block.  The pool of the parent stays planned.
static void test_pool_backed_in_a_child_of_a_fork(::fixy::TestRunnerCtx const& test) {
    auto const alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
    const crucible::DagRef<MemoryPlan const> plan = make_two_state_plan(arena);
    PoolAllocator pool;
    pool.init(alloc, *plan).expect("the host gives the table of the slots");
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(test, [&pool, plan] noexcept {
        auto const pv = pool.back(::foundation::effects::testing::test().alloc, *plan)
                            .expect("the host gives the block of the child");
        std::uint8_t const& first = *host_ptr<std::uint8_t>(pool.slot_ptr(SlotId{0}, pv));
        std::uint8_t& last = host_ptr<std::uint8_t>(pool.slot_ptr(SlotId{0}, pv))[kTwoStateBytes - 1];
        CRUCIBLE_TEST_ASSERT(kTest, first == 0 && last == 0);
        last = 0x5A;
        CRUCIBLE_TEST_ASSERT(kTest, last == 0x5A);
    });
    crucible::test::require_clean_exit(test, report);
    CRUCIBLE_TEST_ASSERT(kTest, pool.is_planned() && !pool.is_backed());
    ::fixy::check::pass(test, "  test_pool_backed_in_a_child_of_a_fork: PASSED\n");
}

// A pool with no init gives no proof that it is planned: the mint of the
// view ends the process.  Such a pool has no slot, so a registration with the
// view of another pool ends the process at its one test of the slot id.
static void test_pool_with_no_init_ends_the_process(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            PoolAllocator pool;
            auto const planned = pool.mint_planned_view(kVigilForeground);
            static_cast<void>(pool.slot_device(SlotId{0}, planned));
        },
        ::fixy::TextView{"an init gives the pool the slots of a plan"});
    PoolAllocator const empty;
    CRUCIBLE_TEST_ASSERT(kTest, empty.mint_backed_view(kVigilForeground).is_none());
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            auto const alloc = ::foundation::effects::testing::test().alloc;
            ::fixy::BumpArena<DagArena> arena = ::fixy::mint_bump_arena<DagArena>(Bytes{4096});
            auto const slots_run = arena.array(alloc, 1, kFirstSlot);
            const crucible::DagRef<MemoryPlan const> small = make_manual_plan(arena, slots_run.view(), 256, 0);
            PoolAllocator live;
            require_small_init(live, *small);
            auto const backed = live.mint_backed_view(kVigilForeground).expect("the pool is backed");
            crucible::TensorData const data{
                live.slot_ptr(SlotId{0}, backed).expect("the pool holds the slot of the small plan"),
                crucible::kHostDevice};
            PoolAllocator pool;
            pool.register_external(SlotId{0}, data, live.mint_planned_view(kVigilForeground));
        },
        ::fixy::TextView{"a row write at the position 0 of columns of 0 rows"});
    ::fixy::check::pass(test, "  test_pool_with_no_init_ends_the_process: PASSED\n");
}

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_pool_allocator:\n");
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    // Each test of a refused pool runs its init in a child process, so main
    // runs them first.
    test_pool_past_the_room_refuses_the_back(test);
    test_pool_backed_in_a_child_of_a_fork(test);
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
    test_planned_pool_takes_no_block();
    test_plan_starts_on_a_block();
    test_hot_region_of_a_block();
    test_lent_pool_refuses_a_change();
    test_pool_on_a_written_block_reads_zero();
    test_slot_bounds_guard_is_armed(test);
    ::fixy::check::pass(test, "test_pool_allocator: all tests passed\n");
    return 0;
}
