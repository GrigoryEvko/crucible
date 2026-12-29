#pragma once

// The lives of the slots of a memory plan: the parts that the packing
// (src/BackgroundThreadMemoryPlan.cpp) and the judgments of a plan
// (src/PlanLoad.cpp) share.  Only these two units include this header.
//
// The bodies that no template needs stand in src/PlanLoad.cpp, in the library
// of the store.  The library of the Vigil runtime links that library, so the
// packing reaches them, and the store needs no part of the runtime.

#include <crucible/IterationDetector.h>
#include <crucible/MerkleDag.h>
#include <crucible/PoolAllocator.h>
#include <crucible/TraceGraph.h>
#include <fixy/Core.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Sort.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::plan_lives {

// The largest count of ops that a plan covers: the leaves of an OpTops of the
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

// The highest top of the placed slots at each op.  A top is the end of a slot in
// the pool.
//
// The ops are the leaves of a tree in two arrays.  Node 1 is the root, the
// children of a node are twice its number and one more, and the leaves are the
// last half of `most`.  `most` holds the highest top in the ops of a node.
// `whole` holds the highest top that a raise gave to all ops of an inner node.
// A raise writes only the nodes that split its life and the nodes above its two
// ends.  Complexity: O(log ops) for each call.
//
// The tops own the two arrays: `most` has twice the count of `whole`, which is a
// power of two and at least the count of the ops.  So a packing in steps keeps its
// tops from one step to the next.
class OpTops {
    ::fixy::HeapArray<uint64_t> most_;
    ::fixy::HeapArray<uint64_t> whole_;

    [[nodiscard]] uint32_t first_leaf_() const noexcept {
        return ::fixy::narrow<uint32_t>(whole_.size()).expect("the leaves are at most kMaxPlanOps");
    }

    [[nodiscard]] static uint64_t top_of_(::fixy::HeapArray<uint64_t> const& tops, uint32_t node) noexcept {
        return detail::csr_element_(tops.view(), node);
    }

    static void raise_(::fixy::HeapArray<uint64_t>& tops, uint32_t node, uint64_t top) noexcept {
        if (top_of_(tops, node) < top) tops.set(node, top);
    }

    void raise_node_(uint32_t node, uint64_t top) noexcept {
        raise_(most_, node, top);
        if (node < first_leaf_()) raise_(whole_, node, top);
    }

    // The lowest top at an op of the node, from the raises of the node and of the nodes
    // below it.  The depth of the calls is the height of the node, at most 18.
    [[nodiscard]] uint64_t lowest_below_(uint32_t node) const noexcept {
        if (node >= first_leaf_()) return top_of_(most_, node);
        const uint64_t lowest = ::fixy::min(lowest_below_(2 * node), lowest_below_(2 * node + 1));
        return ::fixy::max(lowest, top_of_(whole_, node));
    }

public:
    // The tops of num_ops ops, each at zero.  num_ops is from 1 to kMaxPlanOps.
    // Complexity: O(ops).
    OpTops(::foundation::effects::Alloc alloc, uint32_t num_ops) noexcept;

    // The highest top at an op of the life.
    [[nodiscard]] uint64_t highest_over(OpLife life) const noexcept {
        uint64_t highest = 0;
        uint32_t low = first_leaf_() + life.birth;
        uint32_t end = first_leaf_() + life.death + 1;
        for (uint32_t node = low / 2; node != 0; node /= 2)
            highest = ::fixy::max(highest, top_of_(whole_, node));
        for (uint32_t node = (end - 1) / 2; node != 0; node /= 2)
            highest = ::fixy::max(highest, top_of_(whole_, node));
        for (; low < end; low /= 2, end /= 2) {
            if (low % 2 == 1) highest = ::fixy::max(highest, top_of_(most_, low++));
            if (end % 2 == 1) highest = ::fixy::max(highest, top_of_(most_, --end));
        }
        return highest;
    }

    // The lowest top at an op of the stretch, where the ops fall into stretches of
    // 2^shift ops, or zero for a stretch past the leaves.  A stretch is the ops of one
    // node.  Complexity: O(2^shift + log ops).
    [[nodiscard]] uint64_t lowest_in(uint32_t stretch, uint32_t shift) const noexcept {
        const uint32_t first = first_leaf_() >> shift;
        if (stretch >= first) return 0;
        uint64_t lowest = lowest_below_(first + stretch);
        for (uint32_t node = (first + stretch) / 2; node != 0; node /= 2)
            lowest = ::fixy::max(lowest, top_of_(whole_, node));
        return lowest;
    }

    // Gives each op of the life a top of at least `top`.
    void raise(OpLife life, uint64_t top) noexcept {
        uint32_t low = first_leaf_() + life.birth;
        uint32_t end = first_leaf_() + life.death + 1;
        for (uint32_t node = low / 2; node != 0; node /= 2)
            raise_(most_, node, top);
        for (uint32_t node = (end - 1) / 2; node != 0; node /= 2)
            raise_(most_, node, top);
        for (; low < end; low /= 2, end /= 2) {
            if (low % 2 == 1) raise_node_(low++, top);
            if (end % 2 == 1) raise_node_(--end, top);
        }
    }

    // Takes each top back.  Complexity: O(ops).
    void clear() noexcept;
};

using SlotIds = ::fixy::HeapArray<uint32_t>;

// The ids of the slots that take bytes of the pool, from the lowest id.  An
// external slot has its own allocation, and a slot of zero bytes shares no byte
// at any offset, so these two take none.  Complexity: O(n).
[[nodiscard]] SlotIds ids_of_pool_slots(::foundation::effects::Alloc alloc,
                                        ::fixy::View<TensorSlot const> slots) noexcept;

// Sorts the ids stably by is_before.  Complexity: O(n log n) compares, with a
// second array of the same count.
template <class IsBefore>
void sort_ids(::foundation::effects::Alloc alloc, SlotIds& ids, IsBefore is_before) noexcept {
    SlotIds room = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<uint32_t>::of(ids), uint32_t{0});
    bool is_sorted = false;
    ids = ::fixy::with_mut(std::move(ids), [&room, &is_sorted, is_before](auto run) noexcept {
        room = ::fixy::with_mut(std::move(room), [&run, &is_sorted, is_before](auto scratch) noexcept {
            is_sorted = ::foundation::core::sort_stably(std::move(run), std::move(scratch), is_before).is_ok();
        });
    });
    CRUCIBLE_FATAL_INVARIANT(is_sorted);
}

// Sorts the ids by the offsets of their slots.  Complexity: the complexity of
// sort_ids.
void sort_by_offset(::foundation::effects::Alloc alloc, SlotIds& ids, ::fixy::View<TensorSlot const> slots) noexcept;

// True when no two slots of the ids with overlapping lives share a byte.  The
// ids stand in the order of the offsets, and tops holds no top.  A caller can
// give the ids in windows, one after the other, with the tops of the windows
// before.
//
// Take two such slots.  The one that comes later meets the end of the earlier
// one in the highest top over its life, because the lives have an op in common.
// So its offset is at least that end when the test holds.  A slot whose end does
// not fit in 64 bits is no slot of a pool, and the test fails.  Complexity:
// O(n log ops).
[[nodiscard]] bool are_lives_apart(::fixy::View<TensorSlot const> slots, ::fixy::View<uint32_t const> ids_by_offset,
                                   OpTops& tops) noexcept;

}  // namespace crucible::plan_lives
