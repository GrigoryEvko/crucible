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
// Rounds
//   A search among all placed slots takes a time that grows with the square of
//   the count of slots.  So the packing works in rounds of kRoundSlots slots.
//   A slot searches among the slots of its own round.  It sees the rounds before
//   only as the highest top over its life (OpTops), so it can miss a hole
//   there.  A plan of at most kRoundSlots slots has one round and misses none.
//   Thus the time grows only with the count of slots above that count.

#include <crucible/BackgroundThread.h>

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

// The count of slots of one round (the rounds).
constexpr std::size_t kRoundSlots = std::size_t{1} << 14;

[[nodiscard]] constexpr bool lives_overlap(OpLife first, OpLife second) noexcept {
    return first.birth <= second.death && second.birth <= first.death;
}

// The bytes that a checked slot takes in the pool.
[[nodiscard]] constexpr uint64_t span_of(TensorSlot const& slot) noexcept {
    return find_span(slot).expect("a check before refused each span that does not fit");
}

// A slot that the packing placed in the round.
struct PlacedSlot {
    uint64_t start = 0;
    uint64_t end = 0;
    OpLife life{};
};

[[nodiscard]] constexpr uint64_t start_of(PlacedSlot const& placed) noexcept { return placed.start; }

// The lowest offset from `low` on at which `span` bytes are free over the whole
// life.  The placed slots stand in the order of their starts, so the first room
// that is large enough is the lowest one.  Complexity: O(placed.size()).
[[nodiscard]] uint64_t find_room(::fixy::View<PlacedSlot const> placed, uint64_t low, uint64_t span,
                                 OpLife life) noexcept {
    for (PlacedSlot const& other : placed) {
        if (!lives_overlap(other.life, life)) continue;
        if (other.start >= ::fixy::saturating_add(low, span)) break;
        low = ::fixy::max(low, other.end);
    }
    return low;
}

// Gives each slot of the round its offset, and gives the highest end of a slot
// of the round, or no value when an end does not fit in 64 bits.  `placed` has
// room for each slot of the round, and it then holds them in the order of their
// starts.  `tops` holds the tops of the rounds before.  Complexity: O(n^2) for n
// slots of the round.
template <class PlacedRun>
[[nodiscard]] ::fixy::Option<uint64_t> pack_round(::fixy::View<TensorSlot> slots, ::fixy::View<uint32_t const> round,
                                                  OpTops tops, PlacedRun& placed) noexcept {
    uint64_t highest_end = 0;
    // No slot of the round has a larger span than its first one.
    uint64_t largest_span = 0;
    std::size_t count = 0;
    for (uint32_t const id : round) {
        TensorSlot& slot = *slots.get(id).expect("each id of the packing is a position of the slots");
        const OpLife life = life_of(slot);
        const uint64_t span = span_of(slot);
        if (count == 0) largest_span = span;
        const ::fixy::View<PlacedSlot const> earlier =
            placed.view().window(0, count).expect("the run has room for each slot of the round");

        // The rounds before end at `low`.  A slot of this round that starts more
        // than largest_span below `low` ends below it, so the search starts
        // after these slots.
        const uint64_t low = tops.highest_over(life);
        const std::size_t skipped =
            low > largest_span ? ::fixy::find_lower_bound_by_key(earlier, start_of, low - largest_span) : 0;
        const uint64_t start =
            find_room(earlier.window(skipped, count - skipped).expect("the search gives a position up to the count"),
                      low, span, life);
        CRUCIBLE_LET_ELSE(end, ::fixy::checked_add(start, span), ::fixy::none);
        slot.offset_bytes = start;
        highest_end = ::fixy::max(highest_end, end);

        // The slot goes after each slot with the same start or a lower one, and
        // the slots after it move one place up.
        const std::size_t place = ::fixy::find_lower_bound_by_key(earlier, start_of, start + 1);
        ::fixy::copy_within(placed, ::fixy::CopySource{::fixy::ElementCount{place}},
                            ::fixy::ElementCount{count - place}, ::fixy::CopyTarget{::fixy::ElementCount{place + 1}})
            .expect("the run has room for one slot more than the count");
        auto element = placed.get_mut(place).expect("the place is at most the count of the placed slots");
        *element = PlacedSlot{.start = start, .end = end, .life = life};
        ++count;
    }
    return ::fixy::some(highest_end);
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

    const auto round_count = ::fixy::HeapCount<PlacedSlot>::expect_fits(::fixy::min(ids.size(), kRoundSlots),
                                                                        "a round has at most kRoundSlots slots");
    ::fixy::HeapArray<PlacedSlot> placed = ::fixy::mint_heap_array(a, round_count, PlacedSlot{});
    uint64_t pool_end = 0;
    for (std::size_t begin = 0; begin < ids.size(); begin += kRoundSlots) {
        const ::fixy::View<uint32_t const> round =
            ids.view()
                .window(begin, ::fixy::min(kRoundSlots, ids.size() - begin))
                .expect("the round starts below the count of the ids and ends at most there");
        ::fixy::Option<uint64_t> round_end{};
        placed = ::fixy::with_mut(std::move(placed), [&round_end, slots, round, tops](auto run) noexcept {
            round_end = pack_round(slots, round, tops, run);
        });
        CRUCIBLE_LET_ELSE(highest_end, std::move(round_end), ::fixy::err(PlanRefusal::PoolEndOverflow));
        pool_end = ::fixy::max(pool_end, highest_end);

        // Each round before the last one is full, so `placed` holds only slots of
        // this round.
        const bool has_next_round = ids.size() - begin > kRoundSlots;
        if (!has_next_round) break;
        for (PlacedSlot const& slot : placed.view())
            tops.raise(slot.life, slot.end);
    }

    // Two slots that share a byte would give wrong results with no sign of it.
    // So the plan proves its lives on the offsets that it wrote.
    sort_by_offset(a, ids, slots);
    tops.clear();
    CRUCIBLE_FATAL_INVARIANT(are_lives_apart(slots, ids.view(), tops));

    // A pool holds at most kMaxPoolBytes bytes (PoolAllocator::init).
    if (pool_end > PoolAllocator::kMaxPoolBytes) [[unlikely]] {
        return ::fixy::err(PlanRefusal::PoolTooLarge);
    }
    plan.pool_bytes = pool_end;
    return plan_storage;
}

}  // namespace crucible
