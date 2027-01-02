// The bodies of the memory plan: the packing that gives each internal slot of a
// region its offset in one pool (src/PlanPacking.h), its doors
// compute_memory_plan and PlannedRegion::pack of crucible/BackgroundThread.h, and
// publish_region, which makes the node and the plan of a packed region.
// The judgments of a plan that crucible/PlanLoad.h declares stand in
// src/PlanLoad.cpp, and src/PlanLives.h holds the parts that the two units share.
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
// Search
//   The placed slots stand in cells by the op of their birth (src/PlanCells.h), and a top
//   for each op skips the slots below it (src/PlanTops.h).  A plan with few slots walks the
//   placed ones and takes no memory (src/PlanFewSlots.h).  The lowest free offset is one
//   value, so none of the three changes a plan.
//
// Rounds
//   A search among all placed slots takes a time that can grow with the square of
//   the count of slots.  So the packing works in rounds of kRoundSlots slots.
//   A slot searches among the slots of its own round.  It sees the rounds before
//   only as the highest top over its life, so it can miss a hole
//   there.  A plan of at most kRoundSlots slots has one round and misses none.
//   Thus the time grows only with the count of slots above that count.

#include <crucible/BackgroundThread.h>

#include "PlanFewSlots.h"
#include "PlanPacking.h"

#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>
#include <foundation/core/Sort.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible {

namespace {

using plan_lives::are_lives_apart;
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
using plan_lives::unit_key_of;
using plan_lives::units_of;
using plan_cells::PlanShape;
using plan_cells::RoundRows;

using PlanRefusal = BackgroundThread::PlanRefusal;

// The count of slots of one round (the rounds).
constexpr std::size_t kRoundSlots = std::size_t{1} << 14;

// The bytes that a checked slot takes in the pool.
[[nodiscard]] constexpr uint64_t span_of(TensorSlot const& slot) noexcept {
    return find_span(slot).expect("a check before refused each span that does not fit");
}

// What the check of the slots gives: the figures of the plan with no pool, the shape of the
// lives of the internal slots, and the order of their births.
struct SlotFacts {
    PlanFigures figures{};
    PlanShape shape{};
    // The birth of the last internal slot.
    uint32_t last_birth = 0;
    // True when no internal slot is born before an internal slot of a lower id.
    bool is_born_in_order = true;
};

// Checks each slot, gives each internal slot the offset zero, and writes the facts of the
// slots.  The facts stay in the place of the caller: a copy of them in one piece would wait for
// the stores of their fields, and a small plan would feel that.  Complexity: O(n).
[[nodiscard]] ::fixy::Result<::fixy::Unit, PlanRefusal> check_slots(::fixy::View<TensorSlot> slots,
                                                                    SlotFacts& facts) noexcept {
    // A pool takes at most kMaxNumSlots slots (PoolAllocator::init), so the
    // plan refuses more before it writes a slot or takes memory.
    if (slots.size() > PoolAllocator::kMaxNumSlots) [[unlikely]] {
        return ::fixy::err(PlanRefusal::SlotCountTooLarge);
    }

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
    uint32_t slot_position = 0;
    for (TensorSlot& slot : slots) {
        if (slot.slot_id != SlotId{slot_position}) [[unlikely]] {
            return ::fixy::err(PlanRefusal::SlotOutOfPlace);
        }
        ++slot_position;
        if (slot.is_external) {
            facts.figures.num_external++;
        } else {
            CRUCIBLE_FATAL_INVARIANT(slot.birth_op.raw() <= slot.death_op.raw());
            CRUCIBLE_FATAL_INVARIANT(slot.death_op.raw() <= MAX_DEATH_OP);
            if (find_span(slot).is_none()) [[unlikely]] {
                return ::fixy::err(PlanRefusal::SpanTooLarge);
            }
            if (facts.figures.device_type == DeviceType::CPU && slot.device_type != DeviceType::CPU) {
                facts.figures.device_type = slot.device_type;
                facts.figures.device_idx = slot.device_idx;
            }
            // A slot of zero bytes keeps this offset.
            slot.offset_bytes = 0;
            facts.shape.add(life_of(slot));
            facts.is_born_in_order &= facts.last_birth <= slot.birth_op.raw();
            facts.last_birth = slot.birth_op.raw();
        }
    }
    if (facts.shape.num_ops() > kMaxPlanOps) [[unlikely]] {
        return ::fixy::err(PlanRefusal::OpCountTooLarge);
    }
    return ::fixy::Unit{};
}

// Puts the ids into the order of the packing.  One key holds the size and, below it, the
// length of the life.  The ids start from the lowest one, and the sort is stable, so two
// slots of one key keep the order of their ids.  The slots of a trace are born in the order
// of their ids, so that is the order of their births too.  Other slots take a sort by the
// birth first.
[[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError> sort_for_search(::foundation::effects::Alloc a,
                                                                               SlotIds& ids,
                                                                               ::fixy::View<TensorSlot const> slots,
                                                                               SlotFacts const& facts) noexcept {
    const auto by_birth = ::foundation::core::order_by_key(
        [slots](uint32_t id) noexcept -> uint32_t { return life_of(slot_of(slots, id)).birth; });
    const auto by_size_and_length =
        ::foundation::core::order_by_key_descending([slots](uint32_t id) noexcept -> uint64_t {
            TensorSlot const& slot = slot_of(slots, id);
            const OpLife life = life_of(slot);
            return uint64_t{unit_key_of(span_of(slot))} << 32 | (life.death - life.birth);
        });
    if (!facts.is_born_in_order) {
        CRUCIBLE_TRY(_, sort_ids(a, ids, by_birth));
    }
    return sort_ids(a, ids, by_size_and_length);
}

// The refusal of a plan for a refused block of the packing.
constexpr auto refuse_memory = [](::fixy::AllocError /*refused*/) noexcept { return PlanRefusal::NoMemory; };

// Gives the slot its offset, and gives its end in units, or the refusal of a slot that ends past
// the largest pool or gets no memory.  The search starts at the highest top over the life, and the slot
// raises each top that it stands on.  Complexity: the complexity of RoundSearch::place.
template <class Tops, class Search>
[[nodiscard]] ::fixy::Result<uint32_t, PlanRefusal> place_slot(::foundation::effects::Alloc a, TensorSlot& slot,
                                                               Tops& tops, Search& search) noexcept {
    const OpLife life = life_of(slot);
    if (span_of(slot) > PoolAllocator::kMaxPoolBytes) [[unlikely]]
        return ::fixy::err(PlanRefusal::PoolTooLarge);
    const uint32_t span = units_of(span_of(slot));
    CRUCIBLE_TRY(start, search.place(a, tops.highest_over(life), span, life).map_err(refuse_memory));
    const uint32_t end = start + span;
    if (end > plan_lives::kMaxPoolUnits) [[unlikely]]
        return ::fixy::err(PlanRefusal::PoolTooLarge);
    slot.offset_bytes = uint64_t{start} * plan_lives::kUnitBytes;
    tops.raise_from(life, start, end);
    return end;
}

// The slot as the rows of a round hold it, from the offset that the slot has.
[[nodiscard]] plan_rows::PlacedSlot placed_slot_of(TensorSlot const& slot) noexcept {
    return plan_rows::PlacedSlot{.start = units_of(slot.offset_bytes),
                                 .end = units_of(slot.offset_bytes + span_of(slot)),
                                 .life = life_of(slot)};
}

}  // namespace

SlotPacking::SlotPacking(PlanFigures const& figures, SlotIds&& ids, OpTops&& tops, RoundRows&& rows) noexcept
    : figures_{figures}, ids_{std::move(ids)}, tops_{std::move(tops)}, rows_{std::move(rows)} {}

namespace {

// Packs a region with few internal slots in one piece, and takes no memory for it.
[[nodiscard]] SlotPacking::End pack_few(::fixy::View<TensorSlot> slots, SlotFacts const& facts) noexcept {
    return plan_few::pack_few_slots(slots).match(
        [figures = facts.figures](uint32_t pool_end) mutable noexcept -> SlotPacking::End {
            figures.pool_bytes = uint64_t{pool_end} * plan_lives::kUnitBytes;
            return figures;
        },
        []() noexcept -> SlotPacking::End { return ::fixy::err(PlanRefusal::PoolTooLarge); });
}

}  // namespace

::fixy::Result<RegionPacker::Begun, PlanRefusal> RegionPacker::try_begin_(::foundation::effects::Alloc a,
                                                                          ::fixy::View<TensorSlot> slots) noexcept {
    SlotFacts facts{};
    CRUCIBLE_TRY(_, check_slots(slots, facts));
    if (slots.size() - facts.figures.num_external <= plan_few::kFewSlots) return Begun{pack_few(slots, facts)};
    CRUCIBLE_TRY(ids, ids_of_pool_slots(a, slots).map_err(refuse_memory));
    if (ids.size() == 0) return Begun{SlotPacking::End{facts.figures}};
    CRUCIBLE_TRY(_, sort_for_search(a, ids, slots, facts).map_err(refuse_memory));
    ::fixy::TakeNote note{};
    OpTops tops{a, facts.shape.num_ops(), note};
    RoundRows rows{a, facts.shape, note};
    if (note.refusal().is_some()) return ::fixy::err(PlanRefusal::NoMemory);
    return Begun{SlotPacking{facts.figures, std::move(ids), std::move(tops), std::move(rows)}};
}

RegionPacker::Begun RegionPacker::begin_slots(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots) noexcept {
    return try_begin_(a, slots).match(
        [](Begun begun) noexcept { return begun; },
        [](PlanRefusal refusal) noexcept -> Begun { return SlotPacking::End{::fixy::err(refusal)}; });
}

std::size_t SlotPacking::round_end_() const noexcept { return ::fixy::min(round_begin_ + kRoundSlots, ids_.size()); }

::fixy::Result<::fixy::Unit, ::fixy::AllocError>
SlotPacking::begin_round_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot const> slots) noexcept {
    const std::size_t count = round_end_() - round_begin_;
    part_ = Part::search;
    if (known_end_ > round_begin_)
        return rows_.begin_list(a, ::fixy::narrow<uint32_t>(count).expect("a round has kRoundSlots slots at most"));
    return rows_.begin_round(a, slots, ids_.view().window(round_begin_, count).expect("a round is in the ids"));
}

::fixy::Option<SlotPacking::End> SlotPacking::advance(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots,
                                                      PackingPace const& pace) noexcept {
    // The end of a packing whose part got no memory, or none after a part that did its work.
    static constexpr auto end_refused = [](::fixy::Result<::fixy::Unit, ::fixy::AllocError> part) noexcept {
        return std::move(part).err().map(
            [](::fixy::AllocError refused) noexcept { return End{::fixy::err(refuse_memory(refused))}; });
    };
    switch (part_) {
        case Part::begin:
            return end_refused(begin_round_(a, slots));
        case Part::search:
            return search_(a, slots, pace);
        case Part::raise:
            raise_round_(slots, pace);
            return ::fixy::none;
        case Part::sort:
            return end_refused(sort_for_proof_(a, slots));
        case Part::proof:
            return prove_(slots, pace);
        default:
            ::fixy::fatal("a packing holds a part that no step sets");
    }
}

::fixy::Option<SlotPacking::End> SlotPacking::search_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots,
                                                      PackingPace const& pace) noexcept {
    const std::size_t round_end = round_end_();
    const ::fixy::View<uint32_t const> order = ids_.view();
    ::fixy::Option<PlanRefusal> refused{};
    bool has_many_sweeps = false;
    tops_.with_writer([a, &rows = rows_, &next = next_, &pool_end = pool_end_, &refused, &has_many_sweeps, slots, order,
                       round_end, known_end = known_end_, &pace](auto& tops) noexcept {
        rows.with_search([&](auto& search) noexcept {
            for (std::size_t placed_here = 1; next < round_end; ++placed_here) {
                const uint32_t id = *order.get(next).expect("the round ends in the ids");
                TensorSlot& slot = *slots.get(id).expect("each id is a position of the slots");
                if (next < known_end) {
                    refused = search.adopt(a, placed_slot_of(slot)).map_err(refuse_memory).err();
                } else {
                    refused = place_slot(a, slot, tops, search)
                                  .match(
                                      [&pool_end](uint32_t end) noexcept -> ::fixy::Option<PlanRefusal> {
                                          pool_end = ::fixy::max(pool_end, end);
                                          return ::fixy::none;
                                      },
                                      [](PlanRefusal refusal) noexcept { return ::fixy::some(refusal); });
                }
                if (refused.is_some()) break;
                ++next;
                if (placed_here % pace.search_look() != 0) continue;
                has_many_sweeps = search.counts().has_many_sweeps();
                if (has_many_sweeps || pace.is_over()) break;
            }
        });
    });
    for (PlanRefusal const refusal : refused)
        return ::fixy::some(End{::fixy::err(refusal)});
    if (has_many_sweeps && next_ != round_end) {
        known_end_ = next_;
        next_ = round_begin_;
        part_ = Part::begin;
        return ::fixy::none;
    }
    if (next_ == round_end) {
        const bool is_last = round_end == ids_.size();
        part_ = is_last ? Part::sort : Part::raise;
        next_ = round_begin_;
    }
    return ::fixy::none;
}

// A top of the search is at most the highest end of the slots at its op.  So the raise makes
// each top that end, over this round and the rounds before.
void SlotPacking::raise_round_(::fixy::View<TensorSlot const> slots, PackingPace const& pace) noexcept {
    const std::size_t round_end = round_end_();
    const ::fixy::View<uint32_t const> order = ids_.view();
    while (next_ < round_end) {
        const ::fixy::View<uint32_t const> window =
            order.window(next_, ::fixy::min(pace.walk_look(), round_end - next_))
                .expect("the window ends at the end of the round at most");
        tops_.with_writer([slots, window](auto& writer) noexcept {
            for (uint32_t const id : window) {
                TensorSlot const& slot = slot_of(slots, id);
                writer.cover(life_of(slot), units_of(slot.offset_bytes + span_of(slot)));
            }
        });
        next_ += window.size();
        if (pace.is_over()) break;
    }
    if (next_ == round_end) {
        round_begin_ = round_end;
        part_ = Part::begin;
    }
}

::fixy::Result<::fixy::Unit, ::fixy::AllocError>
SlotPacking::sort_for_proof_(::foundation::effects::Alloc a, ::fixy::View<TensorSlot const> slots) noexcept {
    rows_.end_round();
    CRUCIBLE_TRY(_, sort_by_offset(a, ids_, slots));
    tops_.clear();
    next_ = 0;
    part_ = Part::proof;
    return ::fixy::Unit{};
}

// Two slots that share a byte would give wrong results with no sign of it.  So
// the plan proves its lives on the offsets that it wrote.  The tops hold the
// slots of the earlier windows, so the windows prove what one walk proves.
::fixy::Option<SlotPacking::End> SlotPacking::prove_(::fixy::View<TensorSlot const> slots,
                                                     PackingPace const& pace) noexcept {
    const ::fixy::View<uint32_t const> order = ids_.view();
    while (next_ < order.size()) {
        const ::fixy::View<uint32_t const> window =
            order.window(next_, ::fixy::min(pace.walk_look(), order.size() - next_))
                .expect("the window ends at the count of the ids at most");
        CRUCIBLE_FATAL_INVARIANT(are_lives_apart(slots, window, tops_));
        next_ += window.size();
        if (pace.is_over()) break;
    }
    if (next_ != order.size()) return ::fixy::none;
    figures_.pool_bytes = uint64_t{pool_end_} * plan_lives::kUnitBytes;
    return ::fixy::some(End{figures_});
}

PlanPacking::PlanPacking(BuiltRegion::Parts&& parts, SlotPacking&& packing) noexcept
    : parts_{std::move(parts)}, packing_{std::move(packing)} {}

RegionPacker::Step RegionPacker::end_packing_(BuiltRegion::Parts parts, SlotPacking::End end) noexcept {
    return std::move(end).match(
        [&parts](PlanFigures figures) noexcept { return Step{PlannedRegion{std::move(parts), ::fixy::some(figures)}}; },
        [&parts](PlanRefusal refusal) noexcept {
            if (refusal == PlanRefusal::NoMemory) return Step{std::move(parts)};
            return Step{PlannedRegion{std::move(parts), ::fixy::none}};
        });
}

// The parts of a build hold their parcel by value, so the frame takes it with no
// test.
RegionPacker::Step RegionPacker::start(::foundation::effects::Alloc a, BuiltRegion::Parts built) noexcept {
    auto [begun, parcel] = ::foundation::core::with_arena_frame(
        std::move(built.parcel),
        [a](auto& /*frame*/, auto& /*ops*/, auto& /*metas*/, auto& /*scalars*/, auto& /*producers*/, auto& /*slot_ids*/,
            auto& slots, auto& /*tails*/) noexcept -> ::fixy::Option<Begun> {
            if (slots.size() == 0) return ::fixy::none;
            return ::fixy::some(begin_slots(a, slots.view()));
        });
    BuiltRegion::Parts parts{.parcel = std::move(parcel),
                             .content_hash = built.content_hash,
                             .numerics = built.numerics,
                             .slot_keys = built.slot_keys};
    CRUCIBLE_LET_ELSE(first, std::move(begun), Step{PlannedRegion{std::move(parts), ::fixy::Option<PlanFigures>{}}});
    return std::move(first).match(
        [&parts](SlotPacking packing) noexcept { return Step{PlanPacking{std::move(parts), std::move(packing)}}; },
        [&parts](SlotPacking::End end) noexcept { return end_packing_(std::move(parts), std::move(end)); });
}

RegionPacker::Step RegionPacker::step(PlanPacking packing, ::foundation::effects::Alloc a,
                                      ::foundation::effects::cap::Nondet nondet,
                                      ::fixy::time::SpinDeadline const& until) noexcept {
    const PackingPace pace{PackingPace::Deadline{.nondet = nondet, .until = until}};
    auto [end, parcel] = ::foundation::core::with_arena_frame(
        std::move(packing.parts_.parcel),
        [a, &pace, &slot_packing = packing.packing_](auto& /*frame*/, auto& /*ops*/, auto& /*metas*/, auto& /*scalars*/,
                                                     auto& /*producers*/, auto& /*slot_ids*/, auto& slots,
                                                     auto& /*tails*/) noexcept -> ::fixy::Option<SlotPacking::End> {
            for (;;) {
                ::fixy::Option<SlotPacking::End> packed = slot_packing.advance(a, slots.view(), pace);
                if (packed.is_some() || pace.is_over()) return packed;
            }
        });
    BuiltRegion::Parts parts{.parcel = std::move(parcel),
                             .content_hash = packing.parts_.content_hash,
                             .numerics = packing.parts_.numerics,
                             .slot_keys = packing.parts_.slot_keys};
    if (end.is_none()) return PlanPacking{std::move(parts), std::move(packing.packing_)};
    return end_packing_(std::move(parts), std::move(end).expect("the test above found the end"));
}

PlannedRegion RegionPacker::run(::foundation::effects::Alloc a, BuiltRegion::Parts built, PackingSteps steps) noexcept {
    auto [figures, parcel] = ::foundation::core::with_arena_frame(
        std::move(built.parcel),
        [a, steps](auto& /*frame*/, auto& /*ops*/, auto& /*metas*/, auto& /*scalars*/, auto& /*producers*/,
                   auto& /*slot_ids*/, auto& slots, auto& /*tails*/) noexcept -> ::fixy::Option<PlanFigures> {
            if (slots.size() == 0) return ::fixy::none;
            return run_slots(a, slots.view(), steps).ok();
        });
    return PlannedRegion{BuiltRegion::Parts{.parcel = std::move(parcel),
                                            .content_hash = built.content_hash,
                                            .numerics = built.numerics,
                                            .slot_keys = built.slot_keys},
                         figures};
}

SlotPacking::End RegionPacker::run_slots(::foundation::effects::Alloc a, ::fixy::View<TensorSlot> slots,
                                         PackingSteps steps) noexcept {
    return begin_slots(a, slots).match(
        [a, slots, pace = PackingPace{steps}](SlotPacking packing) noexcept -> SlotPacking::End {
            for (;;) {
                ::fixy::Option<SlotPacking::End> packed = packing.advance(a, slots, pace);
                if (packed.is_some()) return std::move(packed).expect("the test above found the end");
            }
        },
        [](SlotPacking::End refused_or_empty) noexcept -> SlotPacking::End { return refused_or_empty; });
}

PlannedRegion PlannedRegion::pack(::foundation::effects::Alloc a, BuiltRegion::Parts built,
                                  PackingSteps steps) noexcept {
    return RegionPacker::run(a, std::move(built), steps);
}

void BackgroundThread::write_plan_fields_(MemoryPlan& plan, PlanTarget const& target,
                                          PlanFigures const& figures) noexcept {
    plan.pool_bytes = figures.pool_bytes;
    plan.num_external = figures.num_external;
    plan.device_type = figures.device_type;
    plan.device_idx = figures.device_idx;
    plan.pad0 = decltype(plan.pad0){};
    plan.device_capability = target.device_capability.value();
    plan.rank = target.rank;
    plan.world_size = target.world_size;
}

// The node and the plan go into the arena of the parts of the region.  The
// memory goes to a slot of the region store before the region becomes
// visible, so each region that a holder can name has an owner.  When a full
// store has no room after its sweep, the publish counts the region in
// regions_dropped_full_ and gives it back, and the publish stage keeps its
// memory while the build stage can read it (DroppedRegion of
// src/BackgroundThread.cpp).
//
// The parcel moves out of the parts into a frame for the build of the node
// and the plan, and back in before the parts move to the store.  The Box of
// the parcel holds the arena on the heap, so neither move moves a node.  The
// frame gives each run of the parcel as a run of the frame, so the node and
// the plan link only runs of their own arena.  The build of insert_with_key
// gets the key of the free slot: the push of the region into the uncompiled
// queue takes that key, and the record holds it.  The region becomes visible
// after the insert.  Only the publish stage reads the queue, so no reader of
// the queue finds the key before its region is in the store.
//
// Complexity: O(1) for the insert, and the sweep (sweep_regions_).
::fixy::Option<PlannedRegion> BackgroundThread::publish_region(MakeRegionCtx const& ctx, PublishStage const& stage,
                                                               PlannedRegion planned, StreamPoint reset_point,
                                                               IterationDetector::ForwardOwner forward) {
    if (!has_room_after_sweep_(stage)) [[unlikely]] {
        ++regions_dropped_full_;
        return ::fixy::some(std::move(planned));
    }

    // The parts of a build hold their parcel by value, so the frame takes it
    // with no test.  A region with no figures has no plan, so it stays on
    // eager.
    auto [built, region_figures] = std::move(planned).open();
    ContentHash const content_hash = built.content_hash;
    FoldableNumericsHash const numerics = built.numerics;
    auto made = ::foundation::core::with_arena_frame(
        std::move(built.parcel),
        [alloc = ctx.cap().alloc, target = plan_target_(), content_hash, numerics,
         figures = region_figures](auto& frame, auto& ops, auto& /*metas*/, auto& /*scalars*/, auto& /*producers*/,
                                   auto& /*slot_ids*/, auto& slots, auto& /*tails*/) noexcept {
            const auto node = mint_dag_node<RegionNode>(alloc, frame);
            init_region_node(frame, node, ops, content_hash, numerics);
            for (PlanFigures const& planned_figures : figures) {
                // The plan, its slots and the region are of the frame, so the
                // stores link the plan of the region in its own arena.
                const auto plan = frame.template make<MemoryPlan>(alloc);
                BackgroundThread::write_plan_fields_(*plan, target, planned_figures);
                frame.store(plan, &MemoryPlan::slots, slots);
                frame.store(node, &RegionNode::plan, plan);
            }
            recompute_merkle(*node);
            return node.weaken();
        });
    const DagRef<RegionNode> region = made.at(::fixy::index<0>());
    BuiltRegion parts{BuiltRegion::Parts{.parcel = std::move(made.at(::fixy::index<1>())),
                                         .content_hash = content_hash,
                                         .numerics = numerics,
                                         .slot_keys = built.slot_keys}};

    // The sweep reads the new region, and the region that its push took out of
    // the queue.  The build captures the queue and no part of this object, so
    // it reaches no map of the store (the gate of insert_with_key).
    ::fixy::Option<RegionKey> pushed_out{};
    auto build_memory = [&queue = uncompiled_regions_, &stage, &pushed_out, &parts, region](RegionKey own) noexcept {
        QueuePush<RegionKey> pushed = queue.push(stage, region, own);
        pushed_out = pushed.pushed_out;
        return RegionMemory{.parts = std::move(parts),
                            .queued = std::move(pushed.queued),
                            .stored = StoredRegion{.key = own, .region = region}};
    };
    // The test of a full store above runs before the build of the node, so
    // the insert finds a free slot.
    region_store_
        .with(stage, [build = std::move(build_memory)](
                         RegionStore& store) mutable noexcept { return store.insert_with_key(std::move(build)); })
        .match(
            [this, &ctx, &stage, &pushed_out, reset_point, forward](RegionKey key) noexcept {
                // The arm writes this owner, so the match reads a copy of
                // the key: the owner holds sums of the type of the key.
                ::fixy::Option<RegionKey>{pushed_out}.match(
                    [this, &stage](RegionKey out) noexcept { list_for_sweep_(stage, out); }, [] noexcept {});
                append_swept_key_(key);
                last_published_ = ::fixy::some(key);
                give_to_owner_(ctx, stage, key, reset_point, forward);
            },
            [](auto /*no_free_slot*/) noexcept {
                ::fixy::fatal("the publish stage is the one writer of the region store, and it found a free slot");
            });
    return ::fixy::none;
}

void BackgroundThread::publish_again_(MakeRegionCtx const& ctx, PublishStage const& stage, StreamPoint reset_point,
                                      IterationDetector::ForwardOwner forward) noexcept {
    // The sweep keeps the base region in the store, so its key names one.
    RegionKey const key = ::fixy::Option<RegionKey>{base_region_}.expect(
        "the build stage names the last region that it sent, and the publish stage published or kept it");
    last_published_ = ::fixy::some(key);
    list_for_sweep_(stage, key);
    give_to_owner_(ctx, stage, key, reset_point, forward);
}

// The callback gets a proof of its own, which dies with the call, and the
// record in the slot of the store, whose address it can keep while the store
// holds the region.
void BackgroundThread::give_to_owner_(MakeRegionCtx const& ctx, PublishStage const& stage, RegionKey key,
                                      StreamPoint reset_point, IterationDetector::ForwardOwner forward) noexcept {
    region_store_.with(stage,
                       [ready = region_ready_, &ctx, key, reset_point, forward](RegionStore const& store) noexcept {
                           const auto memory = store.get(key).expect("the store holds the region of each publication");
                           StoredRegion const& stored = memory->stored;
                           (*ready)(ctx, PublishStage{},
                                    PublishedRegion{.key = key,
                                                    .region = stored.region,
                                                    .stored = ::fixy::erase_brand(::fixy::to(stored)),
                                                    .reset_point = reset_point,
                                                    .forward = forward});
                       });
    sweep_regions_(stage, (*region_marks_)(PublishStage{}));
}

// The caller stores the slots in the plan with the frame of the plan, so the
// packing reads them from the run.
::fixy::Result<DagRef<MemoryPlan>, BackgroundThread::PlanRefusal>
BackgroundThread::compute_memory_plan(::foundation::effects::Alloc a, PlanTarget target,
                                      DagRef<MemoryPlan> plan_storage, ::fixy::ArenaRun<TensorSlot, DagArena> slot_run,
                                      PackingSteps steps) noexcept {
    CRUCIBLE_TRY(figures, RegionPacker::run_slots(a, slot_run.view(), steps));
    write_plan_fields_(*plan_storage, target, figures);
    return plan_storage;
}

}  // namespace crucible
