#pragma once

// The lives of the slots of a memory plan: the parts that the packing
// (src/BackgroundThreadMemoryPlan.cpp) and the judgments of a plan
// (src/PlanLoad.cpp) share.  The unit of the pipeline (src/BackgroundThread.cpp)
// reads it too, because its publish stage holds a packing (src/PlanPacking.h).
//
// The bodies that no template needs stand in src/PlanLoad.cpp, in the library
// of the store.  The library of the Vigil runtime links that library, so the
// packing reaches them, and the store needs no part of the runtime.

#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::plan_lives {

// The largest count of ops that a plan covers: the first power of two from the
// longest period that the detector finds.
inline constexpr uint32_t kMaxPlanOps =
    ::fixy::bit_ceil(IterationDetector::MAX_PERIOD).expect("the longest period is below 2^31 ops");

// The life of a slot in ops.  The slot lives at both ends.
struct OpLife {
    uint32_t birth = 0;
    uint32_t death = 0;
};

[[nodiscard]] constexpr OpLife life_of(TensorSlot const& slot) noexcept {
    return OpLife{.birth = slot.birth_op.raw(), .death = slot.death_op.raw()};
}

// True when the two lives have an op in common.  The two compares have no branch, so a
// loop over many lives compares some at one time.
[[nodiscard]] constexpr bool lives_overlap(OpLife first, OpLife second) noexcept {
    const bool is_born_before_end = first.birth <= second.death;
    const bool ends_after_birth = second.birth <= first.death;
    return is_born_before_end & ends_after_birth;
}

// The bytes that a slot takes in the pool, or no value when the rounding to the
// alignment does not fit in 64 bits.
[[nodiscard]] constexpr ::fixy::Option<uint64_t> find_span(TensorSlot const& slot) noexcept {
    return ::fixy::align_up(slot.nbytes, uint64_t{PoolAllocator::ALIGNMENT});
}

// The slot of an id that ids_of_pool_slots gave.
[[nodiscard]] inline TensorSlot const& slot_of(::fixy::View<TensorSlot const> slots, uint32_t id) noexcept {
    return *slots.get(id).expect("each id of the packing is a position of the slots");
}

// Units
//   The packing and the proof of a plan count in units of PoolAllocator::ALIGNMENT bytes.
//   A pool holds at most kMaxPoolUnits units, so an offset, a size and the sum of the two
//   fit 32 bits.
inline constexpr uint64_t kUnitBytes = PoolAllocator::ALIGNMENT;

// The units of the largest pool.  Two times this count fits 32 bits.
inline constexpr uint32_t kMaxPoolUnits =
    ::fixy::narrow<uint32_t>(PoolAllocator::kMaxPoolBytes / kUnitBytes).expect("the largest pool has 2^30 units");

// The units of a size or an offset of a pool.  Each one is a whole count of units.
[[nodiscard]] constexpr uint32_t units_of(uint64_t bytes) noexcept {
    return ::fixy::narrow<uint32_t>(bytes / kUnitBytes).expect("the packing holds no size and no offset past a pool");
}

// The units of a size or an offset as the key of a sort.  Each number past 2^32 units has one
// key, the highest one, because no pool holds it.
[[nodiscard]] constexpr uint32_t unit_key_of(uint64_t bytes) noexcept {
    return ::fixy::saturating_narrow<uint32_t>(bytes / kUnitBytes);
}

using SlotIds = ::fixy::HeapArray<uint32_t>;

// The ids of the slots that take bytes of the pool, from the lowest id, or the error of
// the heap.  An external slot has its own allocation, and a slot of zero bytes shares no
// byte at any offset, so these two take none.  Complexity: O(n).
[[nodiscard]] ::fixy::Result<SlotIds, ::fixy::AllocError>
ids_of_pool_slots(::foundation::effects::Alloc alloc, ::fixy::View<TensorSlot const> slots) noexcept;

// True when no id has an id before it that belongs behind it.  Complexity: O(n) compares at most, and
// the walk ends at the first pair in the wrong order.
template <class KeyOrder>
[[nodiscard]] bool are_ids_in_order(::fixy::View<uint32_t const> ids, KeyOrder const& order) noexcept {
    uint32_t before = 0;
    bool is_first = true;
    for (uint32_t const id : ids) {
        if (!is_first && order(id, before)) return false;
        before = id;
        is_first = false;
    }
    return true;
}

// Sorts the ids stably by the order of a key of the id (order_by_key of
// foundation/core/Sort.h).  Ids that are in order already take one walk.  Slots that stand on each
// other in the pool give such ids.  Complexity: O(n) for each digit of the key in which two
// ids differ, and O(n log n) compares for few ids, with a second array of the same count.  When
// the heap refuses that array, the ids keep their order.
template <class KeyOrder>
[[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError> sort_ids(::foundation::effects::Alloc alloc,
                                                                        SlotIds& ids, KeyOrder const& order) noexcept {
    if (are_ids_in_order(ids.view(), order)) return ::fixy::Unit{};
    CRUCIBLE_TRY(room, ::fixy::try_mint_heap_array(alloc, ::fixy::ElementCount{ids.size()}, uint32_t{0}));
    bool is_sorted = false;
    ids = ::fixy::with_mut(std::move(ids), [&room, &is_sorted, &order](auto run) noexcept {
        room = ::fixy::with_mut(std::move(room), [&run, &is_sorted, &order](auto scratch) noexcept {
            is_sorted = ::foundation::core::sort_stably(std::move(run), std::move(scratch), order).is_ok();
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_sorted);
    return ::fixy::Unit{};
}

// Sorts the ids by the offsets of their slots.  Complexity: the complexity of
// sort_ids.
[[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
sort_by_offset(::foundation::effects::Alloc alloc, SlotIds& ids, ::fixy::View<TensorSlot const> slots) noexcept;

}  // namespace crucible::plan_lives
