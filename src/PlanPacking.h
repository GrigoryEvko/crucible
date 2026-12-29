#pragma once

// The packing of a memory plan in steps.  src/BackgroundThreadMemoryPlan.cpp holds the
// bodies, and the publish stage of src/BackgroundThread.cpp runs the steps.
//
// The search of a large region takes some hundred milliseconds.  The publish stage also
// serves the jobs of the owner and makes the pages of the metadata log.  So the stage
// takes the search in steps of about a millisecond, and it does its other work between
// two steps.
//
// The steps change no plan.  A step ends between two slots, and each slot gets its
// offset from the slots before it in one fixed order.  So the count of the steps and
// their lengths change no offset.
//
// Parts of a packing, in this order:
//   search   gives each slot of a round its offset
//   raise    puts the ends of the round into the tops, before the next round
//   sort     puts the ids into the order of the offsets.  It is one step
//   proof    proves that no two lives share a byte

#include "PlanBlocks.h"
#include "PlanLives.h"

#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

// The packing of one run of slots, whose arrays it owns.  Only RegionPacker makes one, and
// it gives the same run to each call.
class SlotPacking {
public:
    // The end of a packing: the figures of the plan, or its refusal.
    using End = ::fixy::Result<PlanFigures, BackgroundThread::PlanRefusal>;

    // Goes on with the part in hand until the pace is over, and gives the end of the
    // packing, or none while work is left.  The body is in the one unit that calls it.
    template <class Pace>
    [[nodiscard]] ::fixy::Option<End> advance(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots,
                                              Pace const& pace) noexcept;

private:
    friend struct RegionPacker;

    enum class Part : uint8_t {
        search,
        raise,
        sort,
        proof,
    };

    explicit SlotPacking(PlanFigures const& figures, uint32_t num_ops, plan_lives::SlotIds&& ids,
                         plan_lives::OpTops&& tops, ::fixy::HeapArray<uint32_t>&& rows,
                         ::fixy::HeapArray<plan_blocks::BlockHead>&& heads) noexcept;

    template <class Pace>
    [[nodiscard]] ::fixy::Option<End> search_(::fixy::View<TensorSlot> slots, Pace const& pace) noexcept;
    template <class Pace>
    void raise_round_(::fixy::View<TensorSlot const> slots, Pace const& pace) noexcept;
    void sort_for_proof_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot const> slots) noexcept;
    template <class Pace>
    [[nodiscard]] ::fixy::Option<End> prove_(::fixy::View<TensorSlot const> slots, Pace const& pace) noexcept;

    // The end of the round of round_begin_ in the order of the search.
    [[nodiscard]] std::size_t round_end_() const noexcept;

    PlanFigures figures_{};
    // The ids of the slots of the pool, in the order of the search, and then in the order
    // of the offsets for the proof.
    plan_lives::SlotIds ids_;
    // The tops of the rounds before, and then the tops of the proof.
    plan_lives::OpTops tops_;
    // The two runs of the blocks of a round, and the count of its blocks.
    ::fixy::HeapArray<uint32_t> rows_;
    ::fixy::HeapArray<plan_blocks::BlockHead> heads_;
    std::size_t block_count_ = 0;
    plan_blocks::StretchFloors floors_;
    std::size_t round_begin_ = 0;
    // The next position of the part in hand in the ids.
    std::size_t next_ = 0;
    // The highest end of a placed slot in units.
    uint32_t pool_end_ = 0;
    Part part_ = Part::search;
};

// The packing of the slots of a built region that is not finished.  It owns the parts of
// the region, so each step packs the same slots.  It gives no part and no offset: only a
// step of RegionPacker takes it, and gives it back or gives the PlannedRegion.
class PlanPacking {
private:
    friend struct RegionPacker;

    explicit PlanPacking(BuiltRegion::Parts&& parts, SlotPacking&& packing) noexcept;

    BuiltRegion::Parts parts_;
    SlotPacking packing_;
};

// The doors of a packing.  Each step gives the packing that is not finished, or the
// PlannedRegion.  So no code publishes the offsets of a packing that is not finished.
struct RegionPacker final {
    using Step = ::fixy::OneOf<PlanPacking, PlannedRegion>;

    // Checks the slots, sorts them for the search and makes the arrays.  A region with no
    // slot that takes bytes of the pool is planned at once, and so is one whose slots the
    // planner refuses.  Complexity: O(n log n) for n slots.
    [[nodiscard]] static Step start(::foundation::effects::Alloc a, BuiltRegion::Parts built) noexcept;

    // Goes on until the deadline passed.  A step can end later by the time of some slots,
    // or by the time of the sort.
    [[nodiscard]] static Step step(PlanPacking packing, ::foundation::effects::Alloc a,
                                   ::foundation::effects::cap::Nondet nondet,
                                   ::fixy::time::SpinDeadline const& until) noexcept;

    // Runs the whole packing of a region, in one step or in steps of one slot.
    [[nodiscard]] static PlannedRegion run(::foundation::effects::Alloc a, BuiltRegion::Parts built,
                                           PackingSteps steps) noexcept;

    // Runs the whole packing of a run of slots, as run() does.
    [[nodiscard]] static SlotPacking::End run_slots(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots,
                                                    PackingSteps steps) noexcept;

private:
    using Begun = ::fixy::OneOf<SlotPacking, SlotPacking::End>;

    [[nodiscard]] static Begun begin_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots) noexcept;
    template <class Pace>
    [[nodiscard]] static Step advance_(PlanPacking packing, ::foundation::effects::Alloc a, Pace const& pace) noexcept;
};

}  // namespace crucible
