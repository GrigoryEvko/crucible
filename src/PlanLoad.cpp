// The bodies of crucible/PlanLoad.h: the load of a memory plan, and the proof
// that no two slots with overlapping lives share a byte.  The scratch of
// crucible/PlanScratch.h and the shared bodies of src/PlanLives.h stand here
// too.
//
// This unit belongs to the library of the store, because the load of a region
// proves its plan.  The packing of src/BackgroundThreadMemoryPlan.cpp proves
// each plan that it makes with the same bodies.

#include <crucible/PlanLoad.h>

#include "PlanLives.h"

#include <crucible/PlanScratch.h>
#include <fixy/Core.h>
#include <fixy/EpochArena.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

namespace plan_lives {

namespace {

// True when the slot takes bytes of the pool (ids_of_pool_slots).
[[nodiscard]] constexpr bool takes_pool_bytes(TensorSlot const& slot) noexcept {
    return !slot.is_external && slot.nbytes != 0;
}

}  // namespace

uint32_t count_leaves(uint32_t num_ops) noexcept {
    return ::fixy::bit_ceil(num_ops).expect("a plan covers at most kMaxPlanOps ops");
}

SlotIds ids_of_pool_slots(::foundation::effects::Alloc alloc, ::fixy::View<TensorSlot const> slots) noexcept {
    std::size_t count = 0;
    for (TensorSlot const& slot : slots) {
        if (takes_pool_bytes(slot)) ++count;
    }
    return ::fixy::mint_heap_array_written<uint32_t>(
        alloc, ::fixy::HeapCount<uint32_t>::expect_fits(count, "a pool has at most kMaxNumSlots slots"),
        [slots](auto& ids) noexcept {
            uint32_t id = 0;
            for (TensorSlot const& slot : slots) {
                if (takes_pool_bytes(slot)) ids.put(id);
                ++id;
            }
        });
}

void sort_by_offset(::foundation::effects::Alloc alloc, SlotIds& ids, ::fixy::View<TensorSlot const> slots) noexcept {
    sort_ids(alloc, ids, [slots](uint32_t first, uint32_t second) noexcept {
        return slot_of(slots, first).offset_bytes < slot_of(slots, second).offset_bytes;
    });
}

bool are_lives_apart(::fixy::View<TensorSlot const> slots, ::fixy::View<uint32_t const> ids_by_offset,
                     OpTops tops) noexcept {
    for (uint32_t const id : ids_by_offset) {
        TensorSlot const& slot = slot_of(slots, id);
        if (tops.highest_over(life_of(slot)) > slot.offset_bytes) return false;
        const bool has_end = ::fixy::checked_add(slot.offset_bytes, slot.nbytes)
                                 .match(
                                     [&slot, tops](uint64_t end) noexcept {
                                         tops.raise(life_of(slot), end);
                                         return true;
                                     },
                                     []() noexcept { return false; });
        if (!has_end) return false;
    }
    return true;
}

}  // namespace plan_lives

namespace {

using plan_lives::are_lives_apart;
using plan_lives::count_leaves;
using plan_lives::find_span;
using plan_lives::ids_of_pool_slots;
using plan_lives::kMaxPlanOps;
using plan_lives::life_of;
using plan_lives::OpLife;
using plan_lives::OpTops;
using plan_lives::SlotIds;
using plan_lives::sort_by_offset;

// The count of ops from the first op to the last death of an internal slot, or
// the fault of a life that no region has.  Complexity: O(n).
[[nodiscard]] ::fixy::Result<uint32_t, PlanFault> count_ops(::fixy::View<TensorSlot const> slots) noexcept {
    uint32_t num_ops = 0;
    for (TensorSlot const& slot : slots) {
        if (slot.is_external) continue;
        const OpLife life = life_of(slot);
        if (life.birth > life.death) [[unlikely]]
            return ::fixy::err(PlanFault::LifeReversed);
        if (life.death >= kMaxPlanOps) [[unlikely]]
            return ::fixy::err(PlanFault::LifePastRegion);
        num_ops = ::fixy::max(num_ops, life.death + 1);
    }
    return num_ops;
}

// Adds the bytes to the word at the op.
void add_at(::fixy::HeapArray<uint64_t>& words, uint32_t op, uint64_t bytes) noexcept {
    words.update(op, [bytes](uint64_t& word) noexcept { word = ::fixy::strict_add(word, bytes); });
}

}  // namespace

// The bytes of one plan epoch: the two arrays of an OpTops of the longest plan.
// The packing and its proof use the same two arrays, one after the other.
// Complexity: compile time only.
consteval ::fixy::ByteCount PlanScratch::Arena::epoch_budget() noexcept {
    constexpr std::size_t leaves = kMaxPlanOps;
    std::size_t const most = ::fixy::epoch_run_bytes<uint64_t>(::fixy::strict_mul(std::size_t{2}, leaves));
    std::size_t const whole = ::fixy::epoch_run_bytes<uint64_t>(leaves);
    return ::fixy::ByteCount{::fixy::strict_add(most, whole)};
}

PlanScratch::PlanScratch(::fixy::ArenaBlockSize first_step) noexcept
    : arena{::fixy::mint_epoch_arena<Arena>(first_step)} {}

::fixy::Result<uint64_t, PlanFault> compute_plan_load(::foundation::effects::Alloc alloc,
                                                      ::fixy::View<TensorSlot const> slots) noexcept {
    CRUCIBLE_TRY(num_ops, count_ops(slots));
    // The sum of all spans fits in 64 bits, so no sum of a part of them wraps.
    uint64_t all_bytes = 0;
    ::fixy::HeapArray<uint64_t> born =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint64_t>::of_width(num_ops), uint64_t{0});
    ::fixy::HeapArray<uint64_t> died =
        ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint64_t>::of_width(num_ops), uint64_t{0});
    for (TensorSlot const& slot : slots) {
        if (slot.is_external) continue;
        CRUCIBLE_TRY(span, find_span(slot).ok_or(PlanFault::BytesPastRange));
        CRUCIBLE_TRY(sum, ::fixy::checked_add(all_bytes, span).ok_or(PlanFault::BytesPastRange));
        all_bytes = sum;
        add_at(born, slot.birth_op.raw(), span);
        add_at(died, slot.death_op.raw(), span);
    }
    uint64_t live = 0;
    uint64_t load = 0;
    for (auto [born_here, died_here] : born.view().walk().try_zip(died.view().walk()).expect("one word for each op")) {
        live = ::fixy::strict_add(live, *born_here);
        load = ::fixy::max(load, live);
        live = ::fixy::strict_sub(live, *died_here);
    }
    return load;
}

::fixy::Result<PlanFit, PlanFault> measure_plan(::foundation::effects::Alloc alloc, MemoryPlan const& plan) noexcept {
    CRUCIBLE_TRY(load_bytes, compute_plan_load(alloc, plan.slots.view()));
    if (plan.pool_bytes < load_bytes) [[unlikely]]
        return ::fixy::err(PlanFault::PoolBelowLoad);
    return PlanFit{.pool_bytes = plan.pool_bytes, .load_bytes = load_bytes};
}

::fixy::Result<::fixy::Unit, PlanFault> check_plan_lives(::foundation::effects::Alloc alloc,
                                                         ::fixy::View<TensorSlot const> slots) noexcept {
    CRUCIBLE_TRY(num_ops, count_ops(slots));
    SlotIds ids = ids_of_pool_slots(alloc, slots);
    if (ids.size() == 0) return ::fixy::Unit{};
    sort_by_offset(alloc, ids, slots);

    const uint32_t leaves = count_leaves(num_ops);
    PlanScratch scratch{::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 16}};
    const bool is_apart =
        scratch.arena.with_epoch([alloc, slots, leaves, by_offset = ids.view()](PlanScratch::Epoch& epoch) noexcept {
            auto most_run = epoch.array<uint64_t>(alloc, 2 * std::size_t{leaves}, 0)
                                .expect("the budget holds the arrays of kMaxPlanOps ops");
            auto whole_run =
                epoch.array<uint64_t>(alloc, leaves, 0).expect("the budget holds the arrays of kMaxPlanOps ops");
            // Plain Views of two arena runs: the Views carry no brand of the arena.
            return are_lives_apart(slots, by_offset, OpTops{most_run.view(), whole_run.view()});
        });
    if (!is_apart) return ::fixy::err(PlanFault::SharedByte);
    return ::fixy::Unit{};
}

}  // namespace crucible
