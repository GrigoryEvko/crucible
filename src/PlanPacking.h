#pragma once

// The packing of a memory plan in steps.  src/BackgroundThreadMemoryPlan.cpp holds the
// bodies, and the publish stage of src/BackgroundThread.cpp runs the steps.
//
// The search of a large region takes some hundred milliseconds.  The publish stage also
// serves the jobs of the owner.  So the stage takes the search in steps of about a
// millisecond, and it serves a job between two steps.
//
// The steps change no plan.  A step ends between two slots, and each slot gets its
// offset from the slots before it in one fixed order.  So the count of the steps and
// their lengths change no offset.
//
// Parts of a packing, in this order:
//   begin    counts the slots of a round, picks its layout, and takes the memory for them.  It is
//            one step
//   search   gives each slot of the round its offset.  When the cells of the round make too many
//            sweeps, the round begins again with one list, which takes the placed slots over
//            (RoundCounts::has_many_sweeps of src/PlanCells.h)
//   raise    raises the tops to the ends of the round, before the next round begins
//   sort     puts the ids into the order of the offsets.  It is one step
//   proof    proves that no two lives share a byte

#include "PlanCells.h"
#include "PlanLives.h"
#include "PlanTops.h"

#include <crucible/BackgroundThread.h>
#include <fixy/Core.h>
#include <fixy/os/SpinBudget.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

// The pace of a packing: the slots that a part takes between two looks at the end of its
// step, and when the step is over.  The search looks after each search_look() slots, the
// raise and the proof after each walk_look() slots, and the packing after each part.
class PackingPace {
public:
    // The end of a step by the counter of the processor.
    struct Deadline {
        ::foundation::effects::cap::Nondet nondet;
        ::fixy::time::SpinDeadline until;
    };

    // One step for the whole packing, or a step for each slot.
    explicit constexpr PackingPace(PackingSteps steps) noexcept
        : search_look_{steps == PackingSteps::whole ? 64U : 1U},
          walk_look_{steps == PackingSteps::whole ? 256U : 1U},
          is_over_{steps == PackingSteps::one_slot} {}

    // A step up to a deadline.  A slot of the search takes from two hundred nanoseconds to
    // some ten microseconds, and one of the raise or of the proof about a hundred nanoseconds.
    // So the looks at the counter cost about a hundredth of the packing, and a step of the search
    // ends at most some ten slots after its deadline.
    explicit constexpr PackingPace(Deadline deadline) noexcept
        : search_look_{8}, walk_look_{256}, deadline_{::fixy::some(deadline)} {}

    [[nodiscard]] constexpr std::size_t search_look() const noexcept { return search_look_; }
    [[nodiscard]] constexpr std::size_t walk_look() const noexcept { return walk_look_; }

    [[nodiscard]] bool is_over() const noexcept {
        return deadline_.match(
            [](Deadline const& deadline) noexcept { return deadline.until.has_passed(deadline.nondet); },
            [this]() noexcept { return is_over_; });
    }

private:
    std::size_t search_look_;
    std::size_t walk_look_;
    // The answer of a pace with no deadline.
    bool is_over_ = false;
    ::fixy::Option<Deadline> deadline_{};
};

// The packing of one run of slots, whose arrays it owns.  Only RegionPacker makes one, and
// it gives the same run to each call.
class SlotPacking {
public:
    // The end of a packing: the figures of the plan, or its refusal.  The refusal NoMemory can come
    // from each part that takes memory, and the packing has no later part then.
    using End = ::fixy::Result<PlanFigures, BackgroundThread::PlanRefusal>;

    // Goes on with the part in hand until the pace is over, and gives the end of the
    // packing, or none while work is left.
    [[nodiscard]] ::fixy::Option<End> advance(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots,
                                              PackingPace const& pace) noexcept;

    // The layout of the round in hand, and the work of its searches.
    [[nodiscard]] plan_cells::RoundCounts const& round_counts() const noexcept { return rows_.counts(); }

private:
    friend struct RegionPacker;

    enum class Part : uint8_t {
        begin,
        search,
        raise,
        sort,
        proof,
    };

    explicit SlotPacking(PlanFigures const& figures, plan_lives::SlotIds&& ids, plan_lives::OpTops&& tops,
                         plan_cells::RoundRows&& rows) noexcept;

    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    begin_round_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot const> slots) noexcept;
    [[nodiscard]] ::fixy::Option<End> search_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots,
                                              PackingPace const& pace) noexcept;
    void raise_round_(::fixy::View<TensorSlot const> slots, PackingPace const& pace) noexcept;
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    sort_for_proof_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot const> slots) noexcept;
    [[nodiscard]] ::fixy::Option<End> prove_(::fixy::View<TensorSlot const> slots, PackingPace const& pace) noexcept;

    // The end of the round of round_begin_ in the order of the search.
    [[nodiscard]] std::size_t round_end_() const noexcept;

    PlanFigures figures_{};
    // The ids of the slots of the pool, in the order of the search, and then in the order
    // of the offsets for the proof.
    plan_lives::SlotIds ids_;
    // The tops of the search, and then the tops of the proof.
    plan_lives::OpTops tops_;
    // The placed slots of the round.
    plan_cells::RoundRows rows_;
    std::size_t round_begin_ = 0;
    // The next position of the part in hand in the ids.
    std::size_t next_ = 0;
    // The end of the ids whose slots have their offset although the round began again with one list.
    std::size_t known_end_ = 0;
    // The highest end of a placed slot in units.
    uint32_t pool_end_ = 0;
    Part part_ = Part::begin;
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
//
// A packing that gets no memory from the heap ends, and its memory goes back.  The step then
// gives the parts of the region, and a later start() packs them from the beginning.  So no
// region goes to the publish with no plan for that reason: each equal iteration would publish it
// again, and the program would stay on eager.
struct RegionPacker final {
    using Step = ::fixy::OneOf<PlanPacking, PlannedRegion, BuiltRegion::Parts>;

    // Checks the slots, sorts them for the search and makes the arrays.  A region with few
    // internal slots is planned at once (src/PlanFewSlots.h), and so is one whose slots the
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

    // The packing of a run of slots before its first step, or its end, as start() gives them for a region.
    using Begun = ::fixy::OneOf<SlotPacking, SlotPacking::End>;
    [[nodiscard]] static Begun begin_slots(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots) noexcept;

private:
    // The body of begin_slots, which leaves at the first refusal.
    [[nodiscard]] static ::fixy::Result<Begun, BackgroundThread::PlanRefusal>
    try_begin_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots) noexcept;

    // The step that ends a packing: the PlannedRegion, or the parts when the heap gave no memory.
    [[nodiscard]] static Step end_packing_(BuiltRegion::Parts parts, SlotPacking::End end) noexcept;
};

}  // namespace crucible
