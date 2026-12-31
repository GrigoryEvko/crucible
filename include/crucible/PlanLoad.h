#pragma once

// The load of a memory plan, and how close the pool of the plan is to it.
//
//   compute_plan_load(alloc, slots)   the load of the slots
//   measure_plan(alloc, plan)         the pool, the load and the gap of a plan
//   check_plan_lives(alloc, slots)    the proof that no two slots with
//                                     overlapping lives share a byte
//
// The load is the largest sum of the bytes of the internal slots that live at
// one op.  Each of these slots needs bytes of its own at that op, so no pool
// is smaller than the load.  A plan whose pool equals its load thus has the
// least pool for the recorded order of its ops.  A different order of the ops
// has a load of its own.
//
// A slot counts with its bytes rounded up to PoolAllocator::ALIGNMENT, because
// each offset of a pool is a multiple of it.  An external slot keeps its own
// allocation, so it does not count.
//
// Each function reads only the slots and the pool size, so it judges each
// plan: one that the publish stage makes, and one that a store loaded.  No plan
// keeps its load in a field, so no field can disagree with the slots.
//
// The bodies stand in src/PlanLoad.cpp, in the library of the store.

#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace crucible {

// Why the slots of a plan have no load, or why a plan is wrong.
enum class PlanFault : uint8_t {
    LifeReversed,  // an internal slot dies before its birth
    LifePastRegion,  // an internal slot dies past the last op that a region can hold
    BytesPastRange,  // the bytes of the internal slots do not fit in 64 bits
    PoolBelowLoad,  // the pool is smaller than the load, so two slots share a byte
    SharedByte  // two internal slots with overlapping lives share a byte
};

// The pool of a plan beside its load.  Only measure_plan makes one, so the pool
// is at least the load.
struct PlanFit {
    uint64_t pool_bytes = 0;
    uint64_t load_bytes = 0;

    // The bytes of the pool that the load does not need.
    [[nodiscard]] constexpr uint64_t gap_bytes() const noexcept { return ::fixy::strict_sub(pool_bytes, load_bytes); }

    // True when no plan of the same order of ops has a smaller pool.
    [[nodiscard]] constexpr bool is_least_pool() const noexcept { return pool_bytes == load_bytes; }
};

// The load of the internal slots, in bytes.  Slots with no internal slot have
// the load zero.  Complexity: O(slots + ops), with two arrays of one word for
// each op.
[[nodiscard]] ::fixy::Result<uint64_t, PlanFault> compute_plan_load(::foundation::effects::Alloc alloc,
                                                                    ::fixy::View<TensorSlot const> slots) noexcept;

// The pool of the plan beside the load of its slots.  Complexity: the
// complexity of compute_plan_load.
[[nodiscard]] ::fixy::Result<PlanFit, PlanFault> measure_plan(::foundation::effects::Alloc alloc,
                                                              MemoryPlan const& plan) noexcept;

// Proves that no two internal slots with overlapping lives share a byte, or
// gives the fault.  The proof counts in units of PoolAllocator::ALIGNMENT bytes.  So a slot
// at an offset that is no multiple of it counts from the multiple below, and a slot
// that ends past the largest pool is a fault too.  The pool allocator serves
// neither of the two.  Complexity: O(slots * ops / 64), and one vector step for a short
// life.
[[nodiscard]] ::fixy::Result<::fixy::Unit, PlanFault> check_plan_lives(::foundation::effects::Alloc alloc,
                                                                       ::fixy::View<TensorSlot const> slots) noexcept;

}  // namespace crucible
