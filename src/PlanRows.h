#pragma once

// The rows of placed slots, eight in a pack, and the two operations on a sorted run of
// them: the sweep of a search and the insert of a slot.  src/PlanBlocks.h and
// src/PlanCells.h hold their slots in such runs.
//
// Run
//   The rows of a run stand in the order of their starts.  The rows behind its last slot
//   are free.  A free row starts at the highest number and is born there, so it stands
//   behind each slot, and it meets no life.
//
// Sweep
//   A search wants the lowest offset from a lower bound on, at which span units are free
//   over a life.  Take the slots of the life in the order of their starts.  The offset in
//   front of a row is the highest end of the slots of the life before it, or the bound.
//   The first row that starts span units or more behind that offset gives the answer,
//   because no later row starts lower.
//
//   The sweep finds the offsets in front of eight rows in one count of steps, with a
//   running maximum of the ends.  So its time grows with the packs that it reads, and not
//   with the slots of the life among them.

#include "PlanLives.h"
#include "PlanTops.h"

#include <fixy/Core.h>
#include <foundation/Simd.h>

#include <cstddef>
#include <cstdint>

namespace crucible::plan_rows {

using plan_lives::kLaneCount;
using plan_lives::Lanes;
using plan_lives::LaneRow;
using plan_lives::load_lanes;
using plan_lives::OpLife;
using plan_lives::row_of;

// The start and the birth of a free row.
inline constexpr uint32_t kFree = ~uint32_t{0};
inline constexpr LaneRow kFreeRow{kFree, kFree, kFree, kFree, kFree, kFree, kFree, kFree};

// Eight rows of a run, one after the other, in four columns.
struct alignas(64) RowPack {
    LaneRow births = kFreeRow;
    LaneRow deaths{};
    LaneRow starts = kFreeRow;
    LaneRow ends{};
};

// A slot that the packing placed in the round.
struct PlacedSlot {
    uint32_t start = 0;
    uint32_t end = 0;
    OpLife life{};
};

// The packs of count rows.
[[nodiscard]] constexpr uint32_t count_packs(uint32_t count) noexcept { return ::fixy::div_ceil(count, kLaneCount); }

// Where a sweep of one run stands: the offset that it reached, the pack to go on with, and the
// start of the first slot of the run behind the offset.  The start is kFree when no slot of
// the run stands there.
struct SweepPoint {
    uint32_t low = 0;
    uint32_t pack = 0;
    uint32_t next_start = kFree;
};

// Sweeps the packs from the point on, and gives the lowest offset from point.low on at
// which the slots of the run leave span units free over the life.  A caller can go on from
// the result with a higher offset: no slot of the life before its pack holds a unit from that
// offset on.  Many runs have one or two packs, so the sweep is a part of its caller, whose
// loop over the runs then keeps the vectors of the life and of the size.  Complexity:
// O(packs).
[[nodiscard]] CRUCIBLE_INLINE SweepPoint sweep_packs(::fixy::View<RowPack const> packs, SweepPoint point, uint32_t span,
                                                     OpLife life) noexcept {
    namespace simd = ::foundation::simd;
    const Lanes birth{life.birth};
    const Lanes death{life.death};
    const Lanes spans{span};
    const Lanes zero{0U};
    Lanes reached{point.low};
    for (RowPack const& pack : packs.window(point.pack, packs.size() - point.pack).expect("a sweep stays in its run")) {
        const Lanes starts = load_lanes(pack.starts);
        const auto is_met = (load_lanes(pack.births) <= death) & (birth <= load_lanes(pack.deaths));
        const Lanes highest_ends = simd::scan_max(simd::select(is_met, load_lanes(pack.ends), zero));
        const Lanes before = simd::max(reached, simd::move_lanes_up<1>(highest_ends, zero));
        const uint64_t gaps = plan_lives::collect_lane_bits(starts >= before + spans);
        if (gaps != 0) {
            const auto lane = plan_lives::find_first_lane(gaps);
            point.low = before[lane];
            point.next_start = pack.starts.at(lane);
            return point;
        }
        reached = simd::max(reached, Lanes{highest_ends[::fixy::index<kLaneCount - 1>()]});
        ++point.pack;
    }
    point.low = reached[::fixy::index<0>()];
    point.next_start = kFree;
    return point;
}

// Puts the slot into the run of count rows that begins at the pack first_pack, behind each row with
// its start or a lower one.  The run has room for one row more.  Complexity: O(log count)
// compares, and one move of each pack from the place of the slot on.
template <class PackRun>
void insert_row(PackRun& packs, std::size_t first_pack, uint32_t count, PlacedSlot const& slot) noexcept {
    namespace simd = ::foundation::simd;
    static constexpr ::fixy::Fmt<> kRoom{"a run has room for each of its slots"};
    // The packs that hold a row after the insert.
    const std::size_t used = count / kLaneCount + 1;
    std::size_t position = ::fixy::find_lower_bound_by_key(
        packs.view().window(first_pack, used).expect(kRoom),
        [](RowPack const& pack) noexcept { return pack.starts.at(::fixy::index<0>()); }, slot.start + 1);
    if (position != 0) --position;

    // The rows of the pack with a start of the slot or a lower one stay in their places.
    const auto is_kept = load_lanes(packs.get(first_pack + position).expect(kRoom)->starts) <= Lanes{slot.start};
    uint32_t kept = plan_lives::count_lanes(plan_lives::collect_lane_bits(is_kept));
    if (kept == kLaneCount) {
        ++position;
        kept = 0;
    }

    // Each vector holds the row that goes to the place kept, in each lane.  After a pack, it
    // holds the lanes of that pack, whose last row goes to the first place of the next one.
    Lanes births{slot.life.birth};
    Lanes deaths{slot.life.death};
    Lanes starts{slot.start};
    Lanes ends{slot.end};
    const Lanes places = simd::iota_v<Lanes>();
    const auto move_column = [&kept, places](LaneRow& column, Lanes& below) noexcept {
        const Lanes held = load_lanes(column);
        const Lanes moved = simd::select(places == Lanes{kept}, below, simd::move_lanes_up<1>(held, below));
        column = row_of(simd::select(places < Lanes{kept}, held, moved));
        below = Lanes{held[::fixy::index<kLaneCount - 1>()]};
    };
    for (; position < used; ++position) {
        auto pack = packs.get_mut(first_pack + position).expect(kRoom);
        move_column(pack->births, births);
        move_column(pack->deaths, deaths);
        move_column(pack->starts, starts);
        move_column(pack->ends, ends);
        kept = 0;
    }
}

}  // namespace crucible::plan_rows
