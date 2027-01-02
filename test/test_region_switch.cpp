// A switch of region in the middle of an iteration keeps the results of the ops
// before it, and it takes only the slots that the new region still reads.
//
// Each program of the test computes through the pool of the context: an op reads
// its inputs from their slots and writes its result into its own slot.  The same
// program on plain arrays gives the reference, bit for bit.

#include "context_rig.h"
#include "cpu_kernels.h"
#include "door_keys.h"
#include "entry_arrays.h"
#include "foundation/limited_child.h"
#include "foundation/near_memory.h"
#include "plan_rig.h"

#include <crucible/CrucibleContext.h>
#include <crucible/PoolAllocator.h>
#include <crucible/RegionCache.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Fixture.h>
#include <fixy/os/Sched.h>
#include <foundation/AlignedBytes.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using crucible::ActivationRefusal;
using crucible::CrucibleContext;
using crucible::InputPosition;
using crucible::MemoryPlan;
using crucible::OpIndex;
using crucible::RegionNode;
using crucible::SchemaHash;
using crucible::ShapeHash;
using crucible::SlotId;
using crucible::TensorSlot;
using crucible::TraceEntry;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

// The tests of the switch run a context with no Vigil, so they take the context of
// its producer claim from the test door.
[[nodiscard]] constexpr crucible::VigilFgCtx grant_foreground() noexcept {
    return ::foundation::effects::testing::foreground<crucible::Vigil>();
}

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, std::size_t>;

// The result of an op: one slot of 256 bytes, so no slot holds a byte that the
// alignment adds.
constexpr std::size_t kElements = 64;
using Values = ::fixy::FixedArray<float, kElements>;

// One op of a program: the code of its kernel, and the two ops whose results it
// reads.  A source reads no op.
struct ProgramOp {
    uint32_t kernel = 0;
    uint32_t left = 0;
    uint32_t right = 0;
    bool is_source = false;
    ::fixy::FixedArray<uint8_t, 3> pad{};
};
using Program = ::fixy::HeapArray<ProgramOp>;

// The kernel of each op.  It has one body for the replay and for the plain
// arrays, so the two give the same bits.
[[gnu::noinline]] Values run_kernel(ProgramOp const& op, Values const& left, Values const& right) noexcept {
    Values result{};
    std::size_t element = 0;
    for (auto [first, second] : left.view().walk().zip(right.view().walk())) {
        const float scale = 1.0F + 0.125F * static_cast<float>(op.kernel);
        const float value = op.is_source ? static_cast<float>(element) : *first * scale + *second * 0.375F;
        result.set(::fixy::Index<kElements>::check(element).expect("an element is below the count"),
                   value + 0.0625F * static_cast<float>(op.kernel + 1));
        ++element;
    }
    return result;
}

[[nodiscard]] ProgramOp op_at(::fixy::View<ProgramOp const> program, uint32_t position) noexcept {
    return *program.get(position).expect("the position is below the count of the ops");
}

// The results of all ops of the program on plain arrays.
[[nodiscard]] ::fixy::HeapArray<Values> run_plain(::fixy::View<ProgramOp const> program) noexcept {
    ::fixy::HeapArray<Values> results = ::fixy::mint_heap_array(
        kAlloc, ::fixy::HeapCount<Values>::expect_fits(program.size(), "a program of the test is short"), Values{});
    uint32_t position = 0;
    for (ProgramOp const& op : program) {
        const Values left = op.is_source ? Values{} : Values{*results.get(op.left).expect("an op reads an earlier op")};
        const Values right =
            op.is_source ? Values{} : Values{*results.get(op.right).expect("an op reads an earlier op")};
        results.set(position++, run_kernel(op, left, right));
    }
    return results;
}

// A program of count ops.  The ops before prefix are the same for each tail.
// Each op after it takes the kernel tail, and reads the op before it and the op
// in the middle of the prefix.  So a switch at prefix finds two live results.
[[nodiscard]] Program make_program(uint32_t count, uint32_t prefix, uint32_t tail) noexcept {
    return ::fixy::mint_heap_array_written<ProgramOp>(
        kAlloc, ::fixy::HeapCount<ProgramOp>::of_width(count), [count, prefix, tail](auto& ops) noexcept {
            for (uint32_t position = 0; position < count; ++position) {
                const bool is_tail = position >= prefix;
                const uint32_t before = position == 0 ? 0 : position - 1;
                const uint32_t second = is_tail ? prefix / 2 : (position < 2 ? before : position - 2);
                ops.put(ProgramOp{.kernel = is_tail ? tail : position % 5,
                                  .left = before,
                                  .right = ::fixy::min(second, before),
                                  .is_source = position == 0,
                                  .pad = {}});
            }
        });
}

// How a region of the test gets its plan.
struct PlanChoice {
    // True when the planner gives the offsets.  Else each slot has a place of
    // its own, so no slot takes the bytes of another one.
    bool is_packed = true;
    // The least bytes of the pool, or zero for the bytes of the plan.
    uint64_t pool_bytes = 0;
    // True when the op 1 writes its result over the result of the op 0, as an op
    // with an output that its caller gives.  The slot 1 then holds no result.
    bool writes_over_first = false;

    // The slot of the result of the op at position.
    [[nodiscard]] constexpr SlotId slot_of(uint32_t position) const noexcept {
        return SlotId{writes_over_first && position == 1 ? 0 : position};
    }
};

// The region of a program: one slot for each op, from the op to its last reader.
[[nodiscard]] crucible::DagRef<RegionNode> make_region(::fixy::BumpArena<crucible::DagArena>& arena,
                                                       ::fixy::View<ProgramOp const> program, PlanChoice choice) {
    ::fixy::HeapArray<TensorSlot> slots = ::fixy::mint_heap_array(
        kAlloc, ::fixy::HeapCount<TensorSlot>::expect_fits(program.size(), "a program of the test is short"),
        TensorSlot{});
    uint32_t position = 0;
    for (ProgramOp const& op : program) {
        TensorSlot slot{};
        slot.offset_bytes = choice.is_packed ? 0 : uint64_t{position} * sizeof(Values);
        slot.nbytes = sizeof(Values);
        slot.birth_op = OpIndex{position};
        slot.death_op = OpIndex{position};
        slot.slot_id = SlotId{position};
        slots.set(position, slot);
        if (!op.is_source) {
            const auto read_here = [position](TensorSlot& read) noexcept { read.death_op = OpIndex{position}; };
            slots.update(choice.slot_of(op.left).raw(), read_here);
            slots.update(choice.slot_of(op.right).raw(), read_here);
        }
        ++position;
    }
    return ::foundation::core::with_arena_frame(arena, [program, choice, &slots](auto& frame) noexcept {
        auto ops_run = frame.template build_array<TraceEntry>(kAlloc, ::fixy::ElementCount{program.size()},
                                                              [](::fixy::RunStart) noexcept { return TraceEntry{}; });
        uint32_t index = 0;
        for (ProgramOp const& op : program) {
            const auto entry = crucible::hold_op(ops_run, index);
            entry->schema_hash = SchemaHash{100 + op.kernel};
            entry->shape_hash = ShapeHash{200};
            crucible::test::set_output_slots(kAlloc, frame, entry,
                                             ::fixy::check::run_of(kTest, kAlloc, frame, choice.slot_of(index)));
            if (!op.is_source) {
                crucible::test::set_input_slots(
                    kAlloc, frame, entry,
                    ::fixy::check::run_of(kTest, kAlloc, frame, choice.slot_of(op.left), choice.slot_of(op.right)));
            }
            ++index;
        }
        const auto region = crucible::mint_dag_node<RegionNode>(kAlloc, frame);
        frame.store(region, &RegionNode::ops, ops_run);
        const auto planned =
            crucible::test::plan_in_frame(kAlloc, frame, slots.view()).expect("the slots of the test are small");
        if (!choice.is_packed) {
            // The plan with a place for each slot takes the slots as they are.
            auto own_slots = frame.template build_array<TensorSlot>(
                kAlloc, ::fixy::ElementCount{slots.size()}, [&slots](::fixy::RunStart at) noexcept {
                    return *slots.get(at.value().raw()).expect("a position is below the count of the slots");
                });
            const auto plan = frame.template make<MemoryPlan>(kAlloc);
            frame.store(plan, &MemoryPlan::slots, own_slots);
            plan->pool_bytes = ::fixy::max(uint64_t{slots.size() * sizeof(Values)}, choice.pool_bytes);
            frame.store(region, &RegionNode::plan, plan);
        } else {
            if (choice.pool_bytes != 0) planned->pool_bytes = choice.pool_bytes;
            frame.store(region, &RegionNode::plan, planned);
        }
        return region.weaken();
    });
}

[[nodiscard]] MemoryPlan const& plan_of(RegionNode const& region) noexcept {
    return *region.plan.expect("a region of the test has a plan");
}
void plan_of(RegionNode const&&) = delete("the reference names the plan of a region that ends with the expression");

// Replays the ops from first up to end of the active region, which is the
// region of program, and gives the result of the last one.
[[nodiscard]] Values replay_ops(CrucibleContext& context, ::fixy::View<ProgramOp const> program, uint32_t first,
                                uint32_t end) {
    const auto replay = [program, first, end](crucible::KernelScope& kernels) noexcept {
        const crucible::ComparedTensors compared = crucible::mint_compared_tensors(kernels);
        const crucible::cpu::KernelOps scope = crucible::cpu::join_kernel_ops(kernels.compiled(), compared);
        Values result{};
        for (uint32_t position = first; position < end; ++position) {
            const ProgramOp op = op_at(program, position);
            const crucible::MatchedOp matched = crucible::cpu::advance_op(
                kTest, scope, SchemaHash{100 + op.kernel}, ShapeHash{200},
                position + 1 == program.size() ? crucible::ReplayStatus::COMPLETE : crucible::ReplayStatus::MATCH);
            Values left{};
            Values right{};
            if (!op.is_source) {
                left.copy_from(crucible::cpu::read_input(scope, matched, InputPosition{0})
                                   .window<kElements>(0)
                                   .expect("a slot holds one result"));
                right.copy_from(crucible::cpu::read_input(scope, matched, InputPosition{1})
                                    .window<kElements>(0)
                                    .expect("a slot holds one result"));
            }
            result = run_kernel(op, left, right);
            crucible::cpu::write_output(kTest, scope, [&result](auto output) noexcept {
                ::fixy::copy(std::move(output), result.view()).expect("a slot holds one result");
            });
        }
        return result;
    };
    return context.with_kernels(replay).expect("the context replays a region and computes");
}

[[nodiscard]] bool has_equal_bits(Values const& first, Values const& second) noexcept {
    for (auto [left, right] : first.view().walk().zip(second.view().walk())) {
        if (::fixy::bit_cast<uint32_t>(*left) != ::fixy::bit_cast<uint32_t>(*right)) return false;
    }
    return true;
}

[[nodiscard]] bool gives_last_result(Values const& result, ::fixy::View<ProgramOp const> program) {
    const ::fixy::HeapArray<Values> plain = run_plain(program);
    return has_equal_bits(result, *plain.view().last().expect("a program has an op"));
}

// The state of the pool of the old region at the switch.
enum class PoolOfOldRegion : uint8_t {
    backed,
    planned,
};

// The plans of the two regions of a switch.
struct TwoPlans {
    PlanChoice old_region{};
    PlanChoice new_region{};
    PoolOfOldRegion pool = PoolOfOldRegion::backed;
};

// The regions of two programs, a context that replays the first one, and the
// entry of the cache that holds the second one.  body gets the context, the
// cache, the entry and the two regions.
template <class Body>
void with_two_regions(::fixy::View<ProgramOp const> old_program, ::fixy::View<ProgramOp const> new_program,
                      TwoPlans plans, Body body) {
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{size_t{1} << 16});
    const crucible::DagRef<RegionNode> old_region = make_region(arena, old_program, plans.old_region);
    const crucible::DagRef<RegionNode> new_region = make_region(arena, new_program, plans.new_region);
    crucible::test::LeaseRig rig{kAlloc, old_region};
    crucible::HeldRegions::Holder fresh{};
    crucible::test::lease_region(rig.held, fresh, new_region);
    crucible::RegionCache cache{};
    cache.insert(rig.held, fresh);
    const crucible::RegionCache::Slot entry =
        cache.find(new_region->content_hash).expect("the cache holds the new region");
    CrucibleContext context{kAlloc, rig.held, crucible::ReplayUse::compute};
    CRUCIBLE_TEST_ASSERT(kTest, context.activate(rig.source()).is_ok());
    if (plans.pool == PoolOfOldRegion::backed) static_cast<void>(crucible::test::back_pool(context));
    body(context, cache, entry, *old_region, *new_region);
}

// The bytes of the slots that a switch at place finds alive in the region.
[[nodiscard]] uint64_t count_live_bytes(RegionNode const& region, uint32_t place) noexcept {
    uint64_t bytes = 0;
    for (TensorSlot const& slot : plan_of(region).slots.view()) {
        if (slot.birth_op.raw() < place && slot.death_op.raw() >= place) bytes += slot.nbytes;
    }
    return bytes;
}

// True when the pool of the context holds a byte other than zero outside the
// slots that a switch at place finds alive.
[[nodiscard]] bool holds_dead_bytes(CrucibleContext const& context, RegionNode const& region, uint32_t place) noexcept {
    const auto count_written = [](::fixy::View<uint8_t const> bytes) noexcept {
        uint64_t written = 0;
        for (uint8_t const byte : bytes)
            written += byte != 0 ? 1 : 0;
        return written;
    };
    auto const backed = context.pool().mint_backed_view(grant_foreground()).expect("the switch backed the new pool");
    const ::fixy::View<uint8_t const> pool = context.pool().bytes(backed);
    uint64_t live = 0;
    for (TensorSlot const& slot : plan_of(region).slots.view()) {
        if (slot.birth_op.raw() < place && slot.death_op.raw() >= place)
            live += count_written(pool.window(slot.offset_bytes, slot.nbytes).expect("a slot is inside its pool"));
    }
    return count_written(pool) != live;
}

// The address of the first byte of the pool of the context.
[[nodiscard]] auto address_of_pool(CrucibleContext const& context) noexcept {
    auto const backed = context.pool().mint_backed_view(grant_foreground()).expect("the pool is backed");
    return ::foundation::core::address_of(context.pool().bytes(backed).get(0).expect("the pool has a byte"));
}

// Puts the calling thread beside the pool of the context, or gives false (foundation/near_memory.h).
[[nodiscard]] bool stand_near_pool(CrucibleContext const& context) noexcept {
    auto const backed = context.pool().mint_backed_view(grant_foreground()).expect("the pool is backed");
    return crucible::test::stand_near(context.pool().bytes(backed));
}

// The program of the new region gives the bits of plain arrays after a switch at
// the first op, at two early ops and late in the program.  Only the live slots
// come from the old pool: two results from the op 3 on, and one at the op 1.  In a
// pool of 512 KiB, the live results move inside the old block, so the pool keeps
// its address: to the same places, to the places of their own, and back to the packed
// ones.  In a pool of the bytes of the plan, they go into a new block.
void test_results_match_plain_arrays_after_a_switch() {
    constexpr uint32_t kOps = 40;
    constexpr uint64_t kLargePool = uint64_t{512} << 10;
    constexpr PlanChoice kPacked{.pool_bytes = kLargePool};
    constexpr PlanChoice kOwnPlaces{.is_packed = false, .pool_bytes = kLargePool};
    for (TwoPlans const& plans :
         ::fixy::FixedArray<TwoPlans, 4>{TwoPlans{}, TwoPlans{.old_region = kPacked, .new_region = kPacked},
                                         TwoPlans{.old_region = kPacked, .new_region = kOwnPlaces},
                                         TwoPlans{.old_region = kOwnPlaces, .new_region = kPacked}}) {
        const bool is_large = plans.new_region.pool_bytes == kLargePool;
        for (const uint32_t place : ::fixy::FixedArray<uint32_t, 4>{0u, 1u, 3u, 34u}) {
            const Program old_program = make_program(kOps, place, 7);
            const Program new_program = make_program(kOps, place, 8);
            with_two_regions(
                old_program.view(), new_program.view(), plans,
                [&, place, is_large](CrucibleContext& context, crucible::RegionCache const& cache,
                                     crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const& fresh) {
                    static_cast<void>(replay_ops(context, old_program.view(), 0, place));
                    const auto old_address = address_of_pool(context);
                    CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, place).is_ok());
                    const uint64_t live_results = place == 0 ? 0 : (place == 1 ? 1 : 2);
                    CRUCIBLE_TEST_ASSERT(kTest, count_live_bytes(fresh, place) == live_results * sizeof(Values));
                    CRUCIBLE_TEST_ASSERT(kTest, !holds_dead_bytes(context, fresh, place));
                    if (live_results != 0) {
                        const bool is_same_block = address_of_pool(context) == old_address;
                        CRUCIBLE_TEST_ASSERT(kTest, is_same_block == is_large);
                    }

                    const Values result = replay_ops(context, new_program.view(), place, kOps);
                    CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, new_program.view()));
                    // The next iteration of the new region runs from its first op.
                    const Values again = replay_ops(context, new_program.view(), 0, kOps);
                    CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(again, new_program.view()));
                });
        }
    }
    ::fixy::check::pass(kTest, "  test_results_match_plain_arrays_after_a_switch: PASSED\n");
}

// A chain of six ops, where each op reads the op before it.  With reads_first,
// the op 5 also reads the result of the op 0.  The first ops of the chain, one or
// two, are sources.
[[nodiscard]] Program make_chain(uint32_t tail, bool reads_first, uint32_t sources = 1) noexcept {
    return ::fixy::mint_heap_array_written<ProgramOp>(
        kAlloc, ::fixy::HeapCount<ProgramOp>::of_width(uint32_t{6}), [tail, reads_first, sources](auto& ops) noexcept {
            for (uint32_t position = 0; position < 6; ++position) {
                const uint32_t before = position == 0 ? 0 : position - 1;
                ops.put(ProgramOp{.kernel = position < 4 ? position : tail,
                                  .left = before,
                                  .right = position == 5 && reads_first ? 0 : before,
                                  .is_source = position < sources,
                                  .pad = {}});
            }
        });
}

// The old region reads the result of the op 0 for the last time at the op 1, and
// its plan gives the bytes to the result of the op 2.  A new region that reads
// the result of the op 0 at the op 5 cannot take over at the op 4.  The switch
// refuses, and the old region replays to its end with the right bits.
void test_switch_refuses_a_lost_slot() {
    const Program old_program = make_chain(7, false);
    const Program late_reader = make_chain(8, true);
    with_two_regions(old_program.view(), late_reader.view(), TwoPlans{},
                     [&](CrucibleContext& context, crucible::RegionCache const& cache,
                         crucible::RegionCache::Slot entry, RegionNode const& old_region, RegionNode const&) {
                         const ::fixy::View<TensorSlot const> slots = plan_of(old_region).slots.view();
                         CRUCIBLE_TEST_ASSERT(kTest, slots.get(0).expect("the op 0 has a slot")->offset_bytes
                                                         == slots.get(2).expect("the op 2 has a slot")->offset_bytes);
                         static_cast<void>(replay_ops(context, old_program.view(), 0, 4));
                         CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 4).err()
                                                         == ::fixy::some(ActivationRefusal::lost_slot));
                         CRUCIBLE_TEST_ASSERT(kTest, context.is_compiled() && context.storage_refusals() == 0);
                         const Values result = replay_ops(context, old_program.view(), 4, 6);
                         CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, old_program.view()));
                     });

    // At the op 2 no slot took the bytes of the op 0 yet.
    const Program early_old = make_chain(7, false);
    with_two_regions(early_old.view(), late_reader.view(), TwoPlans{},
                     [&](CrucibleContext& context, crucible::RegionCache const& cache,
                         crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const&) {
                         static_cast<void>(replay_ops(context, early_old.view(), 0, 2));
                         CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 2).is_ok());
                         const Values result = replay_ops(context, late_reader.view(), 2, 6);
                         CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, late_reader.view()));
                     });

    // A plan with a place for each slot keeps the bytes of the op 0, also after
    // the last read of the old region.
    constexpr PlanChoice kOwnPlaces{.is_packed = false};
    with_two_regions(old_program.view(), late_reader.view(),
                     TwoPlans{.old_region = kOwnPlaces, .new_region = kOwnPlaces},
                     [&](CrucibleContext& context, crucible::RegionCache const& cache,
                         crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const&) {
                         static_cast<void>(replay_ops(context, old_program.view(), 0, 4));
                         CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 4).is_ok());
                         const Values result = replay_ops(context, late_reader.view(), 4, 6);
                         CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, late_reader.view()));
                     });
    ::fixy::check::pass(kTest, "  test_switch_refuses_a_lost_slot: PASSED\n");
}

// The op 1 of the old region writes its result over the result of the op 0, and the
// two results have a slot each in the new region.  A new region that reads both
// cannot take over, because the old pool holds the second one alone.  A new region
// that reads only the second one takes it.
void test_switch_refuses_a_slot_that_an_op_wrote_over() {
    const Program old_program = make_chain(7, false, 2);
    constexpr PlanChoice kWritesOver{.writes_over_first = true};
    const Program late_reader = make_chain(8, true, 2);
    with_two_regions(old_program.view(), late_reader.view(), TwoPlans{.old_region = kWritesOver},
                     [&](CrucibleContext& context, crucible::RegionCache const& cache,
                         crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const& fresh) {
                         static_cast<void>(replay_ops(context, old_program.view(), 0, 2));
                         CRUCIBLE_TEST_ASSERT(kTest, count_live_bytes(fresh, 2) == 2 * sizeof(Values));
                         CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 2).err()
                                                         == ::fixy::some(ActivationRefusal::lost_slot));
                         const Values result = replay_ops(context, old_program.view(), 2, 6);
                         CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, old_program.view()));
                     });
    const Program next_reader = make_chain(8, false, 2);
    with_two_regions(old_program.view(), next_reader.view(), TwoPlans{.old_region = kWritesOver},
                     [&](CrucibleContext& context, crucible::RegionCache const& cache,
                         crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const&) {
                         static_cast<void>(replay_ops(context, old_program.view(), 0, 2));
                         CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 2).is_ok());
                         const Values result = replay_ops(context, next_reader.view(), 2, 6);
                         CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, next_reader.view()));
                     });
    ::fixy::check::pass(kTest, "  test_switch_refuses_a_slot_that_an_op_wrote_over: PASSED\n");
}

// Two ops, where the second one reads the first one or is a source of its own.
[[nodiscard]] Program make_pair(uint32_t tail, bool reads_first) noexcept {
    return ::fixy::mint_heap_array_written<ProgramOp>(
        kAlloc, ::fixy::HeapCount<ProgramOp>::of_width(uint32_t{2}), [tail, reads_first](auto& ops) noexcept {
            ops.put(ProgramOp{.kernel = 0, .left = 0, .right = 0, .is_source = true, .pad = {}});
            ops.put(ProgramOp{.kernel = tail, .left = 0, .right = 0, .is_source = !reads_first, .pad = {}});
        });
}

// Holds the calling thread on the CPU where it runs, for the rest of the thread.
void stay_on_this_cpu() noexcept {
    const ::fixy::CpuIndex cpu =
        ::fixy::sched::read_current_cpu(kTest).expect("the kernel names the CPU of the calling thread");
    ::fixy::sched::apply_affinity_to_cpu(::fixy::BgLoadCtx{::foundation::effects::testing::bg()},
                                         crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>,
                                         crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>, cpu)
        .expect("the kernel pins the thread to the CPU where it runs")
        .keep();
}

// A planned pool holds no content of a slot, so a switch of it loses none.  The
// switch that refuses a backed pool with lost_slot passes at the same op here, and
// it takes no block: the new pool is planned too.  The region then replays from the
// op of the switch, and its next iteration, with a backed pool, gives the bits of
// plain arrays.
void test_switch_of_a_planned_pool_loses_no_slot() {
    const Program old_program = make_chain(7, false);
    const Program new_program = make_chain(8, true);
    constexpr TwoPlans kPlanned{.pool = PoolOfOldRegion::planned};
    with_two_regions(
        old_program.view(), new_program.view(), kPlanned,
        [&](CrucibleContext& context, crucible::RegionCache const& cache, crucible::RegionCache::Slot entry,
            RegionNode const&, RegionNode const& fresh) {
            const auto advance_to = [&context](::fixy::View<ProgramOp const> program, uint32_t first, uint32_t end) {
                const auto advanced =
                    context.with_compiled([program, first, end](crucible::CompiledScope& scope) noexcept {
                        for (uint32_t position = first; position < end; ++position) {
                            static_cast<void>(crucible::cpu::advance_op(
                                kTest, scope, SchemaHash{100 + op_at(program, position).kernel}, ShapeHash{200},
                                position + 1 == program.size() ? crucible::ReplayStatus::COMPLETE
                                                               : crucible::ReplayStatus::MATCH));
                        }
                    });
                CRUCIBLE_TEST_ASSERT(kTest, advanced.is_some());
            };
            advance_to(old_program.view(), 0, 4);
            CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 4).is_ok());
            const crucible::ContentHash fresh_hash = fresh.content_hash;
            CRUCIBLE_TEST_ASSERT(kTest, context
                                            .with_active_region([fresh_hash](RegionNode const& region) noexcept {
                                                return region.content_hash == fresh_hash;
                                            })
                                            .value_or(false));
            CRUCIBLE_TEST_ASSERT(kTest, context.pool().is_planned() && !context.pool().is_backed());
            CRUCIBLE_TEST_ASSERT(kTest, context.pool().block_bytes() == 0 && context.storage_refusals() == 0);
            advance_to(new_program.view(), 4, 6);
            static_cast<void>(crucible::test::back_pool(context));
            CRUCIBLE_TEST_ASSERT(kTest,
                                 gives_last_result(replay_ops(context, new_program.view(), 0, 6), new_program.view()));
        });
    ::fixy::check::pass(kTest, "  test_switch_of_a_planned_pool_loses_no_slot: PASSED\n");
}

// The bytes of the storage that the pool of the plan takes for a block of its own.
[[nodiscard]] ::fixy::ByteCount count_storage_of(MemoryPlan const& plan) noexcept {
    crucible::PoolAllocator pool;
    pool.init(kAlloc, plan).expect("the host gives the table of the slots");
    static_cast<void>(pool.back(kAlloc, plan).expect("the host gives the block of the pool"));
    const crucible::PoolBlock block = pool.detach();
    return block.storage_bytes();
}

// A pool that stays in the block of the old one holds the whole storage of the old one.  The bound
// of its plan has these bytes, also for the smallest plan that still keeps the block: one byte past
// the size class below it, or one byte past the units of 2 MiB below it.  A plan with that byte less
// takes a block of its own.
void test_kept_block_is_inside_the_bound_of_its_plan() {
    struct Sizes {
        uint64_t old_bytes = 0;
        uint64_t below = 0;
    };
    constexpr Sizes kClass{.old_bytes = uint64_t{512} << 10, .below = uint64_t{448} << 10};
    constexpr Sizes kSpan{.old_bytes = uint64_t{6} << 20, .below = uint64_t{4} << 20};
    const Program old_program = make_pair(7, true);
    const Program new_program = make_pair(8, true);
    for (Sizes const& sizes : ::fixy::FixedArray<Sizes, 2>{kClass, kSpan}) {
        for (const uint64_t past_below : ::fixy::FixedArray<uint64_t, 2>{0u, 1u}) {
            const TwoPlans plans{.old_region = {.pool_bytes = sizes.old_bytes},
                                 .new_region = {.pool_bytes = sizes.below + past_below}};
            with_two_regions(
                old_program.view(), new_program.view(), plans,
                [&, past_below](CrucibleContext& context, crucible::RegionCache const& cache,
                                crucible::RegionCache::Slot entry, RegionNode const& old, RegionNode const& fresh) {
                    static_cast<void>(replay_ops(context, old_program.view(), 0, 1));
                    // A large pool stays only when it is near the thread.
                    if (!stand_near_pool(context)) {
                        ::fixy::report(::fixy::Sink::Out, "  [skipped] the host tells no node of the pool\n");
                        return;
                    }
                    const auto old_address = address_of_pool(context);
                    CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 1).is_ok());
                    const bool is_kept = address_of_pool(context) == old_address;
                    CRUCIBLE_TEST_ASSERT(kTest, is_kept == (past_below == 1));
                    const ::fixy::ByteCount storage = count_storage_of(plan_of(is_kept ? old : fresh));
                    const ::fixy::ByteCount most = crucible::PoolAllocator::most_block_bytes_of(
                        ::fixy::ByteCount{std::size_t{plan_of(fresh).pool_bytes}});
                    CRUCIBLE_TEST_ASSERT(kTest, storage.raw() <= most.raw()
                                                    && "the pool holds more storage than the bound of its plan");
                    const Values result = replay_ops(context, new_program.view(), 1, 2);
                    CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, new_program.view()));
                });
        }
    }
    ::fixy::check::pass(kTest, "  test_kept_block_is_inside_the_bound_of_its_plan: PASSED\n");
}

// True when the process has room for one block of a pool, and for no second one
// beside it.  The block ends at the return, so the next pool takes its room.
[[nodiscard]] bool has_room_for_one_pool(::fixy::BlockBytes<crucible::PoolAllocator::ALIGNMENT> pool_bytes) noexcept {
    const auto first = ::foundation::try_mint_aligned_bytes_zeroed(kAlloc, pool_bytes);
    return first.is_ok() && ::foundation::try_mint_aligned_bytes_zeroed(kAlloc, pool_bytes).is_err();
}

// The two pools never live at one time when the new pool fits in the storage of
// the old one.  The child has room for one pool and not for two.  A switch to a
// region that reads no earlier result passes there, and so does a switch that
// keeps one result: the result moves inside the storage.
//
// The allocator keeps the span of an ended pool on a stack of its NUMA node, and
// only a take on that node finds it (foundation/alloc/Spans.h).  A child that
// moves to another node after the end of a pool maps a second span, which its
// room does not hold.  So the child stays on one CPU, and it measures its room
// there before the first switch.
//
// AddressSanitizer keeps the last 256 MiB of freed blocks mapped, so a pool
// gives its room back there only when it is larger.
void test_one_pool_lives_at_a_switch() {
#if defined(__SANITIZE_ADDRESS__)
    constexpr uint64_t kPoolBytes = uint64_t{300} << 20;
    constexpr ::foundation::core::ByteCount kRoom{std::size_t{500} << 20};
#else
    constexpr uint64_t kPoolBytes = uint64_t{60} << 20;
    constexpr ::foundation::core::ByteCount kRoom{std::size_t{100} << 20};
#endif
    constexpr TwoPlans kLargePool{.old_region = {.pool_bytes = kPoolBytes}, .new_region = {.pool_bytes = kPoolBytes}};
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(kTest, kRoom, [] noexcept {
        stay_on_this_cpu();
        CRUCIBLE_TEST_ASSERT(
            kTest, has_room_for_one_pool(
                       ::fixy::BlockBytes<crucible::PoolAllocator::ALIGNMENT>::constant<std::size_t{kPoolBytes}>()));
        const Program old_program = make_pair(7, true);
        const Program lone_tail = make_pair(8, false);
        with_two_regions(old_program.view(), lone_tail.view(), kLargePool,
                         [&](CrucibleContext& context, crucible::RegionCache const& cache,
                             crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const& fresh) {
                             static_cast<void>(replay_ops(context, old_program.view(), 0, 1));
                             CRUCIBLE_TEST_ASSERT(kTest, count_live_bytes(fresh, 1) == 0);
                             CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 1).is_ok());
                             const Values result = replay_ops(context, lone_tail.view(), 1, 2);
                             CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, lone_tail.view()));
                         });
        const Program reading_tail = make_pair(8, true);
        with_two_regions(old_program.view(), reading_tail.view(), kLargePool,
                         [&](CrucibleContext& context, crucible::RegionCache const& cache,
                             crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const& fresh) {
                             static_cast<void>(replay_ops(context, old_program.view(), 0, 1));
                             CRUCIBLE_TEST_ASSERT(kTest, count_live_bytes(fresh, 1) == sizeof(Values));
                             // The result moves only in a pool near the thread.
                             if (!stand_near_pool(context)) {
                                 ::fixy::report(::fixy::Sink::Out, "  [skipped] the host tells no node of the pool\n");
                                 return;
                             }
                             CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 1).is_ok());
                             const Values result = replay_ops(context, reading_tail.view(), 1, 2);
                             CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, reading_tail.view()));
                         });
    });
    crucible::test::require_clean_exit(kTest, report);
    ::fixy::check::pass(kTest, "  test_one_pool_lives_at_a_switch: PASSED\n");
}

// The new pool does not fit in the storage of the old one, because it is larger.  The child has
// room for the new pool and not for the old one beside it, so the switch passes only when the
// storage of the old pool goes back before the new pool takes its own.  The rooms follow the
// reasons of the test above.  A fresh span can need 32 MiB more address space for its alignment.
// So the room holds the new pool with them, and it does not hold the two pools without them.  The
// counts are powers of two, so a pool has the same bytes in a span and in a block of the C library,
// which a build with ThreadSanitizer takes.
void test_storage_goes_back_before_a_larger_pool() {
#if defined(__SANITIZE_ADDRESS__)
    constexpr uint64_t kOldBytes = uint64_t{300} << 20;
    constexpr uint64_t kNewBytes = uint64_t{400} << 20;
    constexpr ::foundation::core::ByteCount kRoom{std::size_t{600} << 20};
#else
    constexpr uint64_t kOldBytes = uint64_t{64} << 20;
    constexpr uint64_t kNewBytes = uint64_t{128} << 20;
    constexpr ::foundation::core::ByteCount kRoom{std::size_t{170} << 20};
#endif
    constexpr TwoPlans kLargerPool{.old_region = {.pool_bytes = kOldBytes}, .new_region = {.pool_bytes = kNewBytes}};
    ::fixy::process::ChildReport const report = crucible::test::run_under_limit(kTest, kRoom, [] noexcept {
        stay_on_this_cpu();
        CRUCIBLE_TEST_ASSERT(
            kTest, has_room_for_one_pool(
                       ::fixy::BlockBytes<crucible::PoolAllocator::ALIGNMENT>::constant<std::size_t{kNewBytes}>()));
        const Program old_program = make_pair(7, true);
        const Program lone_tail = make_pair(8, false);
        with_two_regions(old_program.view(), lone_tail.view(), kLargerPool,
                         [&](CrucibleContext& context, crucible::RegionCache const& cache,
                             crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const&) {
                             static_cast<void>(replay_ops(context, old_program.view(), 0, 1));
                             CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 1).is_ok());
                             const Values result = replay_ops(context, lone_tail.view(), 1, 2);
                             CRUCIBLE_TEST_ASSERT(kTest, gives_last_result(result, lone_tail.view()));
                         });
        // A kept result needs the two pools here, because it cannot move inside the old one.
        const Program reading_tail = make_pair(8, true);
        with_two_regions(old_program.view(), reading_tail.view(), kLargerPool,
                         [&](CrucibleContext& context, crucible::RegionCache const& cache,
                             crucible::RegionCache::Slot entry, RegionNode const&, RegionNode const&) {
                             static_cast<void>(replay_ops(context, old_program.view(), 0, 1));
                             CRUCIBLE_TEST_ASSERT(kTest, context.switch_region(cache, entry, 1).err()
                                                             == ::fixy::some(ActivationRefusal::storage_refused));
                         });
    });
    crucible::test::require_clean_exit(kTest, report);
    ::fixy::check::pass(kTest, "  test_storage_goes_back_before_a_larger_pool: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_region_switch:\n");
    test_results_match_plain_arrays_after_a_switch();
    test_switch_refuses_a_lost_slot();
    test_switch_of_a_planned_pool_loses_no_slot();
    test_switch_refuses_a_slot_that_an_op_wrote_over();
    test_kept_block_is_inside_the_bound_of_its_plan();
    test_one_pool_lives_at_a_switch();
    test_storage_goes_back_before_a_larger_pool();
    ::fixy::check::pass(kTest, "test_region_switch: all tests passed\n");
    return 0;
}
