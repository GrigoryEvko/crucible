// The body of the memory plan of crucible/BackgroundThread.h:
// compute_memory_plan, the packing that gives each internal slot of a region
// its offset in one pool.  The publish stage of the pipeline calls it for
// each region that it publishes.  The judgments of a plan that
// crucible/PlanLoad.h declares stand in src/PlanLoad.cpp, and src/PlanLives.h
// holds the parts that the two units share.
//
// The memory plan is a unit of its own, so its compile runs beside the
// compile of the pipeline unit src/BackgroundThread.cpp.
//
// Packing
//   The lives of all slots are known, so the packing does not follow the order
//   of the ops.  It takes the slots in one fixed order: the larger size first,
//   then the longer life, then the earlier birth, then the lower slot id.  Each
//   slot gets the lowest offset at which no placed slot of an overlapping life
//   holds one of its bytes.  Two slots never compare equal in this order, so
//   the same slots give the same offsets on each run and on each host.
//
//   The longer life goes first because a long slot meets more slots.  A long
//   slot that comes late finds no hole that is free over its whole life.
//
// Search
//   The placed slots stand in blocks, and a floor for each stretch of ops skips the
//   slots below it (src/PlanBlocks.h).  The lowest free offset is one value, so
//   neither changes a plan.
//
// Rounds
//   A search among all placed slots takes a time that can grow with the square of
//   the count of slots.  So the packing works in rounds of kRoundSlots slots.
//   A slot searches among the slots of its own round.  It sees the rounds before
//   only as the highest top over its life (OpTops), so it can miss a hole
//   there.  A plan of at most kRoundSlots slots has one round and misses none.
//   Thus the time grows only with the count of slots above that count.

#include <crucible/BackgroundThread.h>

#include "PlanBlocks.h"
#include "PlanLives.h"

#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

namespace {

using plan_lives::are_lives_apart;
using plan_lives::count_leaves;
using plan_lives::find_span;
using plan_lives::ids_of_pool_slots;
using plan_lives::kMaxPlanOps;
using plan_lives::life_of;
using plan_lives::OpLife;
using plan_lives::OpTops;
using plan_lives::slot_of;
using plan_lives::SlotIds;
using plan_lives::sort_by_offset;
using plan_lives::sort_ids;
using plan_blocks::BlockHead;
using plan_blocks::PlacedBlocks;
using plan_blocks::PlacedSlot;
using plan_blocks::StretchFloors;
using plan_blocks::units_of;

// The count of slots of one round (the rounds).
constexpr std::size_t kRoundSlots = std::size_t{1} << 14;

// The bytes that a checked slot takes in the pool.
[[nodiscard]] constexpr uint64_t span_of(TensorSlot const& slot) noexcept {
    return find_span(slot).expect("a check before refused each span that does not fit");
}

// Gives each slot of the round its offset, and gives the highest end of a slot
// of the round in units, or no value when a slot ends past the largest pool.
// `placed` holds no slot, and it then holds each slot of the round.  `tops` holds
// the tops of the rounds before, and `floors` starts at them.  Complexity: O(n^2)
// for n slots of the round in the worst case, with one step for each block that a
// search skips.
template <class Blocks>
[[nodiscard]] ::fixy::Option<uint32_t> pack_round(::fixy::View<TensorSlot> slots, ::fixy::View<uint32_t const> round,
                                                  OpTops tops, StretchFloors& floors, Blocks& placed) noexcept {
    uint32_t highest_end = 0;
    for (uint32_t const id : round) {
        TensorSlot& slot = *slots.get(id).expect("each id of the packing is a position of the slots");
        const OpLife life = life_of(slot);
        if (span_of(slot) > PoolAllocator::kMaxPoolBytes) [[unlikely]]
            return ::fixy::none;
        const uint32_t span = units_of(span_of(slot));
        // The rounds before end at their tops, and this round takes each unit below the
        // floors of the life.
        const uint32_t low = ::fixy::max(units_of(tops.highest_over(life)), floors.highest_over(life));
        const uint32_t start = placed.find_room(low, span, life);
        const uint32_t end = start + span;
        if (end > plan_blocks::kMaxPoolUnits) [[unlikely]]
            return ::fixy::none;
        slot.offset_bytes = uint64_t{start} * plan_blocks::kUnitBytes;
        highest_end = ::fixy::max(highest_end, end);

        const PlacedSlot new_slot{.start = start, .end = end, .life = life};
        placed.insert(new_slot);
        floors.raise(new_slot);
    }
    return ::fixy::some(highest_end);
}

// Calls body with the empty blocks of a round of at most count slots, and gives its result.
// The two runs of the blocks end with the call.
template <class Body>
[[nodiscard]] ::fixy::Option<uint32_t> with_blocks(::foundation::effects::Alloc alloc, uint32_t count,
                                                   Body const& body) noexcept {
    const uint32_t blocks = plan_blocks::count_most_blocks(count);
    ::fixy::HeapArray<uint32_t> rows = ::fixy::mint_heap_array(
        alloc, ::fixy::HeapCount<uint32_t>::of_width(blocks * plan_blocks::kBlockNumbers), uint32_t{0});
    ::fixy::HeapArray<BlockHead> heads =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<BlockHead>::of_width(blocks), BlockHead{});
    ::fixy::Option<uint32_t> result{};
    rows = ::fixy::with_mut(std::move(rows), [&heads, &body, &result](auto row_run) noexcept {
        heads = ::fixy::with_mut(std::move(heads), [&row_run, &body, &result](auto head_run) noexcept {
            PlacedBlocks placed{std::move(row_run), std::move(head_run)};
            result = body(placed);
        });
    });
    return result;
}

}  // namespace

::fixy::Result<DagRef<MemoryPlan>, BackgroundThread::PlanRefusal>
BackgroundThread::compute_memory_plan(::foundation::effects::Alloc a, PlanTarget target,
                                      DagRef<MemoryPlan> plan_storage, PlanScratch::Epoch& scratch,
                                      ::fixy::ArenaRun<TensorSlot, DagArena> slot_run) noexcept {
    // The caller stores the slots in the plan with the frame of the plan, so
    // the packing reads them from the run.
    MemoryPlan& plan = *plan_storage;
    const ::fixy::View<TensorSlot> slots = slot_run.view();
    // A pool takes at most kMaxNumSlots slots (PoolAllocator::init), so the
    // plan refuses more before it writes a field or takes memory.
    if (slots.size() > PoolAllocator::kMaxNumSlots) [[unlikely]] {
        return ::fixy::err(PlanRefusal::SlotCountTooLarge);
    }
    plan.num_external = 0;
    plan.pool_bytes = 0;

    plan.rank = target.rank;
    plan.world_size = target.world_size;
    plan.device_capability = target.device_capability.value();
    plan.device_type = DeviceType::CPU;
    plan.device_idx = -1;
    plan.pad0 = decltype(plan.pad0){};

    // The caller gives the slots, so the lifetime of each internal slot is
    // checked here, where the slots enter the packing.  A birth after the
    // death is no life.  A death above MAX_DEATH_OP, also the none() value of
    // OpIndex, makes the count of the ops wrap.  An external slot keeps its own
    // allocation, and the packing does not read its lifetime.
    //
    // The span of an internal slot is rounded up to the alignment.  A span
    // whose rounding does not fit in 64 bits has no slot of the pool, so the
    // plan refuses the region, and no rounding gives a slot that overlaps
    // another.  A span that saturated is such a span.
    //
    // The ops name a slot by its position, and the replay registers each
    // external slot under its position.  So each slot, external or internal,
    // must have its position as its id.  The caller gives the slots, so a
    // slot with another id refuses the region.
    static constexpr uint32_t MAX_DEATH_OP = UINT32_MAX - 3;
    uint32_t num_ops = 0;
    uint32_t slot_position = 0;
    for (TensorSlot& slot : slots) {
        if (slot.slot_id != SlotId{slot_position}) [[unlikely]] {
            return ::fixy::err(PlanRefusal::SlotOutOfPlace);
        }
        ++slot_position;
        if (slot.is_external) {
            plan.num_external++;
        } else {
            CRUCIBLE_FATAL_INVARIANT(slot.birth_op.raw() <= slot.death_op.raw());
            CRUCIBLE_FATAL_INVARIANT(slot.death_op.raw() <= MAX_DEATH_OP);
            if (find_span(slot).is_none()) [[unlikely]] {
                return ::fixy::err(PlanRefusal::SpanTooLarge);
            }
            if (plan.device_type == DeviceType::CPU && slot.device_type != DeviceType::CPU) {
                plan.device_type = slot.device_type;
                plan.device_idx = slot.device_idx;
            }
            // A slot of zero bytes keeps this offset.
            slot.offset_bytes = 0;
            num_ops = ::fixy::max(num_ops, ::fixy::strict_add(slot.death_op.raw(), uint32_t{1}));
        }
    }
    if (num_ops > kMaxPlanOps) [[unlikely]] {
        return ::fixy::err(PlanRefusal::ScratchFull);
    }

    SlotIds ids = ids_of_pool_slots(a, slots);
    if (ids.size() == 0) return plan_storage;

    const uint32_t leaves = count_leaves(num_ops);
    CRUCIBLE_LET_ELSE(most_run, scratch.array<uint64_t>(a, 2 * std::size_t{leaves}, 0),
                      ::fixy::err(PlanRefusal::ScratchFull));
    CRUCIBLE_LET_ELSE(whole_run, scratch.array<uint64_t>(a, leaves, 0), ::fixy::err(PlanRefusal::ScratchFull));
    // Plain Views of two arena runs: the Views carry no brand of the arena.
    const OpTops tops{most_run.view(), whole_run.view()};

    // The order of the packing.  The ids start from the lowest one, and the
    // sort is stable, so two slots that agree in the three keys keep the order
    // of their ids.
    sort_ids(a, ids, [slots](uint32_t first_id, uint32_t second_id) noexcept {
        TensorSlot const& first = slot_of(slots, first_id);
        TensorSlot const& second = slot_of(slots, second_id);
        const uint64_t first_span = span_of(first);
        const uint64_t second_span = span_of(second);
        if (first_span != second_span) return first_span > second_span;
        const OpLife first_life = life_of(first);
        const OpLife second_life = life_of(second);
        const uint32_t first_length = first_life.death - first_life.birth;
        const uint32_t second_length = second_life.death - second_life.birth;
        if (first_length != second_length) return first_length > second_length;
        return first_life.birth < second_life.birth;
    });

    const uint32_t round_slots =
        ::fixy::narrow<uint32_t>(::fixy::min(ids.size(), kRoundSlots)).expect("a round has at most kRoundSlots slots");
    ::fixy::Option<uint32_t> packed_end = with_blocks(
        a, round_slots, [slots, tops, num_ops, order = ids.view()](auto& placed) noexcept -> ::fixy::Option<uint32_t> {
            uint32_t pool_end = 0;
            StretchFloors floors{num_ops};
            for (std::size_t begin = 0; begin < order.size(); begin += kRoundSlots) {
                const ::fixy::View<uint32_t const> round =
                    order.window(begin, ::fixy::min(kRoundSlots, order.size() - begin))
                        .expect("the round starts below the count of the ids and ends at most there");
                CRUCIBLE_TRY(highest_end, pack_round(slots, round, tops, floors, placed));
                pool_end = ::fixy::max(pool_end, highest_end);
                if (order.size() - begin <= kRoundSlots) break;
                for (uint32_t const id : round) {
                    TensorSlot const& slot = slot_of(slots, id);
                    tops.raise(life_of(slot), slot.offset_bytes + span_of(slot));
                }
                placed.clear();
                floors.start_at(tops);
            }
            return ::fixy::some(pool_end);
        });
    CRUCIBLE_LET_ELSE(pool_units, std::move(packed_end), ::fixy::err(PlanRefusal::PoolTooLarge));

    // Two slots that share a byte would give wrong results with no sign of it.
    // So the plan proves its lives on the offsets that it wrote.
    sort_by_offset(a, ids, slots);
    tops.clear();
    CRUCIBLE_FATAL_INVARIANT(are_lives_apart(slots, ids.view(), tops));

    plan.pool_bytes = uint64_t{pool_units} * plan_blocks::kUnitBytes;
    return plan_storage;
}

}  // namespace crucible
