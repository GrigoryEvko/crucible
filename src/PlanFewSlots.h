#pragma once

// The packing of a memory plan with few slots.
//
// A plan with few slots takes less time than the memory for the tables of a large one
// (src/PlanTops.h, src/PlanCells.h).  So its slots stand in the frame of the call, and each
// search walks the placed slots.  A slot gets the lowest offset that is free over its life,
// which is one value, so the walk and the tables give one plan.

#include "PlanLives.h"
#include "PlanRows.h"

#include <crucible/MerkleDag.h>
#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>

namespace crucible::plan_few {

using plan_lives::life_of;
using plan_lives::lives_overlap;
using plan_lives::OpLife;
using plan_lives::slot_of;
using plan_lives::units_of;
using plan_rows::PlacedSlot;

// The most slots that the walk takes.  The walk grows with the square of the count, and at about
// 55 slots it takes the time of the tables.  It is a measured number, and each other number
// gives the same offsets.
inline constexpr std::size_t kFewSlots = 40;

// A slot with its place in the order of the packing: the larger size first, then the longer
// life, then the earlier birth.
struct RankedSlot {
    // The size in units, and below it the length of the life.
    uint64_t rank = 0;
    uint32_t birth = 0;
    uint32_t id = 0;
};

// The bytes that a checked slot takes in the pool.
[[nodiscard]] constexpr uint64_t span_of(TensorSlot const& slot) noexcept {
    return plan_lives::find_span(slot).expect("a check before refused each span that does not fit");
}

using RankedSlots = ::fixy::FixedList<RankedSlot, kFewSlots>;
using PlacedSlots = ::fixy::FixedList<PlacedSlot, kFewSlots>;

// Puts the value behind the last element that does not belong after it.  Complexity: O(n).
template <class T, class Before>
void insert_in_order(::fixy::FixedList<T, kFewSlots>& list, T value, Before const& is_before) noexcept {
    std::size_t place = 0;
    for (T const& other : list)
        place += is_before(value, other) ? 0U : 1U;
    CRUCIBLE_FATAL_INVARIANT(
        list.insert(::fixy::Index<kFewSlots>::check(place).expect("the caller counted the slots"), value).is_ok());
}

// The slots that take bytes of the pool, in the order of the packing.  Two slots of one rank
// and one birth keep the order of their ids.
[[nodiscard]] inline RankedSlots rank_slots(::fixy::View<TensorSlot const> slots) noexcept {
    RankedSlots ranked{};
    for (TensorSlot const& slot : slots) {
        if (slot.is_external || slot.nbytes == 0) continue;
        const OpLife life = life_of(slot);
        const uint32_t units = plan_lives::unit_key_of(span_of(slot));
        insert_in_order(ranked,
                        RankedSlot{.rank = uint64_t{units} << 32 | (life.death - life.birth),
                                   .birth = life.birth,
                                   .id = slot.slot_id.raw()},
                        [](RankedSlot const& first, RankedSlot const& second) noexcept {
                            return first.rank != second.rank ? first.rank > second.rank : first.birth < second.birth;
                        });
    }
    return ranked;
}

// The lowest offset at which span units are free over the life.  The slots stand in the order
// of their starts, so the walk ends at the first one that starts behind the room.
[[nodiscard]] inline uint32_t find_room(PlacedSlots const& placed, uint32_t span, OpLife life) noexcept {
    uint32_t start = 0;
    for (PlacedSlot const& other : placed) {
        if (other.start >= start + span) break;
        if (lives_overlap(other.life, life)) start = ::fixy::max(start, other.end);
    }
    return start;
}

// Proves on the offsets that the slots hold that no two lives share a byte.
inline void prove_apart(::fixy::View<TensorSlot const> slots, RankedSlots const& ranked) noexcept {
    PlacedSlots before{};
    for (RankedSlot const& next : ranked) {
        TensorSlot const& slot = slot_of(slots, next.id);
        const uint32_t start = units_of(slot.offset_bytes);
        const uint32_t end = units_of(slot.offset_bytes + span_of(slot));
        const OpLife life = life_of(slot);
        bool is_apart = true;
        for (PlacedSlot const& other : before)
            is_apart &= !(lives_overlap(other.life, life) & (other.start < end) & (start < other.end));
        CRUCIBLE_FATAL_INVARIANT(is_apart);
        CRUCIBLE_FATAL_INVARIANT(before.append(PlacedSlot{.start = start, .end = end, .life = life}).is_ok());
    }
}

// Gives each slot of the pool its offset, and gives the highest end in units, or no value when
// a slot ends past the largest pool.  The caller checked the slots, and at most kFewSlots of
// them are internal.  Complexity: O(n) for the slots, and O(k^2) for the k internal ones.
[[nodiscard]] inline ::fixy::Option<uint32_t> pack_few_slots(::fixy::View<TensorSlot> slots) noexcept {
    const RankedSlots ranked = rank_slots(slots);
    PlacedSlots placed{};
    uint32_t pool_end = 0;
    for (RankedSlot const& next : ranked) {
        const uint32_t span = ::fixy::narrow<uint32_t>(next.rank >> 32).expect("the size is the high half of the rank");
        if (span > plan_lives::kMaxPoolUnits) [[unlikely]]
            return ::fixy::none;
        TensorSlot& slot = *slots.get(next.id).expect("each id is a position of the slots");
        const OpLife life = life_of(slot);
        const uint32_t start = find_room(placed, span, life);
        const uint32_t end = start + span;
        if (end > plan_lives::kMaxPoolUnits) [[unlikely]]
            return ::fixy::none;
        slot.offset_bytes = uint64_t{start} * plan_lives::kUnitBytes;
        pool_end = ::fixy::max(pool_end, end);
        insert_in_order(
            placed, PlacedSlot{.start = start, .end = end, .life = life},
            [](PlacedSlot const& first, PlacedSlot const& second) noexcept { return first.start < second.start; });
    }
    prove_apart(slots, ranked);
    return ::fixy::some(pool_end);
}

}  // namespace crucible::plan_few
