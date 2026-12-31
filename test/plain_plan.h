#pragma once

// The plain form of the packing of a memory plan, and the check of the planner beside it.
//
// The packing gives each slot the lowest offset at which no slot before it in the order
// takes one of its bytes over its life.  The planner finds that offset with cells of slots
// and with a top for each op (src/PlanCells.h, src/PlanTops.h).  The plain form walks all
// placed slots of the round, one after the other.  The offset has one value, so the two give
// each slot of each set the same one.

#include "plan_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The slots of one round of the packing.
inline constexpr uint32_t kPlanRoundSlots = uint32_t{1} << 14;

// A slot with its bytes in the pool, in the order of the packing.
struct PackedSlot {
    uint64_t span = 0;
    uint64_t start = 0;
    uint32_t birth = 0;
    uint32_t death = 0;
    uint32_t id = 0;
    uint32_t pad = 0;
};

// The larger size first, then the longer life, then the earlier birth, then the lower id.
[[nodiscard]] constexpr bool is_packed_before(PackedSlot const& first, PackedSlot const& second) noexcept {
    if (first.span != second.span) return first.span > second.span;
    const uint32_t first_life = first.death - first.birth;
    const uint32_t second_life = second.death - second.birth;
    if (first_life != second_life) return first_life > second_life;
    if (first.birth != second.birth) return first.birth < second.birth;
    return first.id < second.id;
}

// The bytes of the slot in whole units of the pool.
[[nodiscard]] constexpr uint64_t whole_units(TensorSlot const& slot) noexcept {
    constexpr uint64_t kUnit = PoolAllocator::ALIGNMENT;
    return (slot.nbytes + kUnit - 1) / kUnit * kUnit;
}

// True when the slot takes bytes of the pool.
[[nodiscard]] constexpr bool is_packed(TensorSlot const& slot) noexcept {
    return !slot.is_external && slot.nbytes != 0;
}

// The slots that take bytes of the pool in the order of the packing, each with no start.
[[nodiscard]] inline ::fixy::HeapArray<PackedSlot> order_slots(::foundation::effects::Alloc alloc,
                                                               ::fixy::View<TensorSlot const> slots) noexcept {
    std::size_t count = 0;
    for (TensorSlot const& slot : slots)
        count += is_packed(slot) ? 1U : 0U;
    auto ordered = ::fixy::mint_heap_array_written<PackedSlot>(
        alloc, ::fixy::HeapCount<PackedSlot>::expect_fits(count, "the sets of the test are small"),
        [slots](auto& lease) noexcept {
            for (TensorSlot const& slot : slots) {
                if (!is_packed(slot)) continue;
                lease.put(PackedSlot{.span = whole_units(slot),
                                     .start = 0,
                                     .birth = slot.birth_op.raw(),
                                     .death = slot.death_op.raw(),
                                     .id = slot.slot_id.raw()});
            }
        });
    auto room = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<PackedSlot>::of(ordered), PackedSlot{});
    return ::fixy::with_mut(std::move(ordered), [&room](auto run) noexcept {
        room = ::fixy::with_mut(std::move(room), [&run](auto scratch) noexcept {
            CRUCIBLE_FATAL_INVARIANT(
                ::foundation::core::sort_stably(std::move(run), std::move(scratch), is_packed_before).is_ok());
        });
    });
}

[[nodiscard]] constexpr bool live_together(PackedSlot const& first, PackedSlot const& second) noexcept {
    return first.birth <= second.death && second.birth <= first.death;
}

// The plain form: one run of the placed slots of the round in the order of their starts, and a
// walk over all of them for each slot.  A slot starts at the highest end of the slots of the
// rounds before that live with it.  Gives the offset of each slot by its id, and zero for a
// slot that takes no byte of the pool.  Complexity: O(n^2).
[[nodiscard]] inline ::fixy::HeapArray<uint64_t> pack_plainly(::foundation::effects::Alloc alloc,
                                                              ::fixy::View<TensorSlot const> slots) {
    ::fixy::HeapArray<PackedSlot> ordered = order_slots(alloc, slots);
    auto offsets = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint64_t>::expect_fits(slots.size(), "a small set"),
                                           uint64_t{0});
    auto placed =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<PackedSlot>::of_width(kPlanRoundSlots), PackedSlot{});
    for (std::size_t position = 0; position < ordered.size(); ++position) {
        PackedSlot slot = *ordered.get(position).expect("the position is below the count");
        const std::size_t count = position % kPlanRoundSlots;
        for (PackedSlot const& other : ordered.view().window(0, position - count).expect("the rounds before"))
            if (live_together(other, slot)) slot.start = ::fixy::max(slot.start, other.start + other.span);
        const ::fixy::View<PackedSlot const> earlier = placed.view().window(0, count).expect("a round fits the run");
        for (PackedSlot const& other : earlier) {
            if (!live_together(other, slot)) continue;
            if (other.start >= slot.start + slot.span) break;
            slot.start = ::fixy::max(slot.start, other.start + other.span);
        }
        const std::size_t place = ::fixy::find_lower_bound_by_key(
            earlier, [](PackedSlot const& other) noexcept { return other.start; }, slot.start + 1);
        placed = ::fixy::with_mut(std::move(placed), [place, count, slot](auto run) noexcept {
            ::fixy::copy_within(run, ::fixy::CopySource{::fixy::ElementCount{place}},
                                ::fixy::ElementCount{count - place},
                                ::fixy::CopyTarget{::fixy::ElementCount{place + 1}})
                .expect("a round fits the run");
            auto element = run.get_mut(place).expect("a round fits the run");
            *element = slot;
        });
        ordered.update(position, [&slot](PackedSlot& kept) noexcept { kept = slot; });
        offsets.update(slot.id, [&slot](uint64_t& offset) noexcept { offset = slot.start; });
    }
    return offsets;
}

// The end of the highest slot of the plan in the pool, in whole units.
[[nodiscard]] inline uint64_t highest_end_of(::fixy::View<TensorSlot const> slots) noexcept {
    uint64_t highest = 0;
    for (TensorSlot const& slot : slots)
        if (is_packed(slot)) highest = ::fixy::max(highest, slot.offset_bytes + whole_units(slot));
    return highest;
}

// Checks that the planner and the plain form give each slot one offset, that an external slot
// keeps the offset that it holds, and that the pool ends with the highest slot.  The planner
// packs the slots in one step and in a step for each slot, so each border between two slots,
// two rounds and two parts of the packing is once the end of a step (src/PlanPacking.h).
template <class Ctx>
void expect_the_plain_plan(Ctx const& test, ::foundation::effects::Alloc alloc, ::fixy::View<TensorSlot const> slots) {
    const ::fixy::HeapArray<uint64_t> expected = pack_plainly(alloc, slots);
    constexpr ::fixy::FixedArray<PackingSteps, 2> kSteps{PackingSteps::whole, PackingSteps::one_slot};
    for (const PackingSteps steps : kSteps) {
        ::fixy::BumpArena<DagArena> arena =
            ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
        auto planned = plan_in_arena(alloc, arena, slots, BackgroundThread::PlanTarget{}, steps);
        CRUCIBLE_TEST_ASSERT(test, planned.is_ok());
        const DagRef<MemoryPlan> plan = std::move(planned).expect("the test above found the plan");
        CRUCIBLE_TEST_ASSERT(test, plan->pool_bytes == highest_end_of(plan->slots.view()));
        std::size_t position = 0;
        for (TensorSlot const& slot : plan->slots.view()) {
            const uint64_t offset = slot.is_external
                                      ? slots.get(position).expect("the plan holds each slot")->offset_bytes
                                      : *expected.get(position).expect("one offset for each slot");
            CRUCIBLE_TEST_ASSERT(test, slot.offset_bytes == offset);
            ++position;
        }
    }
}

}  // namespace crucible::test
