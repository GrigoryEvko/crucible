// The bodies of crucible/PlanLoad.h: the load of a memory plan, and the proof
// that no two slots with overlapping lives share a byte.  The shared bodies of
// src/PlanLives.h stand here too.
//
// This unit belongs to the library of the store, because the load of a region
// proves its plan.  The packing of src/BackgroundThreadMemoryPlan.cpp proves
// each plan that it makes with the same bodies.

#include <crucible/PlanLoad.h>

#include "PlanLives.h"
#include "PlanTops.h"

#include <fixy/Core.h>
#include <foundation/core/Sort.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

namespace plan_lives {

namespace {

// True when the slot takes bytes of the pool (ids_of_pool_slots).
[[nodiscard]] constexpr bool takes_pool_bytes(TensorSlot const& slot) noexcept {
    return !slot.is_external && slot.nbytes != 0;
}

// The units from start to end.
struct UnitRange {
    uint32_t start = 0;
    uint32_t end = 0;
};

// The units that hold a byte of the slot, or no value for a slot that ends past the
// largest pool.
[[nodiscard]] constexpr ::fixy::Option<UnitRange> find_units(TensorSlot const& slot) noexcept {
    CRUCIBLE_LET_ELSE(end_bytes, ::fixy::checked_add(slot.offset_bytes, slot.nbytes), ::fixy::Option<UnitRange>{});
    if (end_bytes > PoolAllocator::kMaxPoolBytes) return ::fixy::none;
    return ::fixy::some(UnitRange{.start = units_of(slot.offset_bytes), .end = units_of(end_bytes + (kUnitBytes - 1))});
}

}  // namespace

OpTops::OpTops(::foundation::effects::Alloc alloc, uint32_t num_ops, ::fixy::TakeNote& note) noexcept {
    const uint32_t blocks = ::fixy::div_ceil(num_ops, kFanOut);
    first_group_row_ = ::fixy::div_ceil(blocks, kLaneCount);
    const uint32_t group_rows = blocks > kFanOut ? ::fixy::div_ceil(blocks, kFanOut * kLaneCount) : 0;
    blocks_ = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<OpBlock>::of_width(blocks), OpBlock{}, note);
    nodes_ = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<NodeRow>::of_width(first_group_row_ + group_rows),
                                     NodeRow{}, note);
}

void OpTops::clear() noexcept {
    blocks_ = ::fixy::with_mut(std::move(blocks_), [](auto run) noexcept { ::fixy::fill(std::move(run), OpBlock{}); });
    nodes_ = ::fixy::with_mut(std::move(nodes_), [](auto run) noexcept { ::fixy::fill(std::move(run), NodeRow{}); });
    has_groups_ = false;
}

::fixy::Result<SlotIds, ::fixy::AllocError> ids_of_pool_slots(::foundation::effects::Alloc alloc,
                                                              ::fixy::View<TensorSlot const> slots) noexcept {
    std::size_t count = 0;
    for (TensorSlot const& slot : slots) {
        if (takes_pool_bytes(slot)) ++count;
    }
    return ::fixy::try_mint_heap_array_written<uint32_t>(alloc, ::fixy::ElementCount{count},
                                                         [slots](auto& ids) noexcept {
                                                             uint32_t id = 0;
                                                             for (TensorSlot const& slot : slots) {
                                                                 if (takes_pool_bytes(slot)) ids.put(id);
                                                                 ++id;
                                                             }
                                                         });
}

::fixy::Result<::fixy::Unit, ::fixy::AllocError> sort_by_offset(::foundation::effects::Alloc alloc, SlotIds& ids,
                                                                ::fixy::View<TensorSlot const> slots) noexcept {
    return sort_ids(alloc, ids, ::foundation::core::order_by_key([slots](uint32_t id) noexcept -> uint32_t {
                        return unit_key_of(slot_of(slots, id).offset_bytes);
                    }));
}

bool are_lives_apart(::fixy::View<TensorSlot const> slots, ::fixy::View<uint32_t const> ids_by_offset,
                     OpTops& tops) noexcept {
    bool is_apart = true;
    tops.with_writer([&is_apart, slots, ids_by_offset](auto& writer) noexcept {
        for (uint32_t const id : ids_by_offset) {
            TensorSlot const& slot = slot_of(slots, id);
            is_apart = find_units(slot).match(
                [&slot, &writer](UnitRange taken) noexcept {
                    return writer.cover(life_of(slot), taken.end) <= taken.start;
                },
                []() noexcept { return false; });
            if (!is_apart) return;
        }
    });
    return is_apart;
}

}  // namespace plan_lives

namespace {

using plan_lives::are_lives_apart;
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
    static constexpr ::fixy::Fmt<> kMemory{"the heap gives the memory of the proof of a plan"};
    SlotIds ids = ids_of_pool_slots(alloc, slots).expect(kMemory);
    if (ids.size() == 0) return ::fixy::Unit{};
    sort_by_offset(alloc, ids, slots).expect(kMemory);

    ::fixy::TakeNote note{};
    OpTops tops{alloc, num_ops, note};
    note.refusal().expect_none(kMemory);
    if (!are_lives_apart(slots, ids.view(), tops)) return ::fixy::err(PlanFault::SharedByte);
    return ::fixy::Unit{};
}

}  // namespace crucible
