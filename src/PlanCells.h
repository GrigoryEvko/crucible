#pragma once

// The placed slots of one round of the packing of a memory plan, and the search for the
// lowest free offset among them.  Only src/PlanPacking.h and src/PlanCells.cpp include this
// header.
//
// The search has one answer: the lowest offset, from a lower bound on, at which no placed
// slot of an overlapping life holds one of the units.  So the parts here change the time
// of a search and no offset.
//
// Cells
//   A slot whose life is short can only meet the slots that are born near it.  So the ops
//   fall into cells, and a cell holds the slots that are born at its ops, in a sorted run
//   of packs (src/PlanRows.h).  There are two levels, and a slot goes to the first one whose
//   cells are longer than its life.  Thus a search over a life reads only the cells from
//   one cell before its birth to its death.
//
//   Smaller cells hold fewer slots that the life does not meet, but they spread the slots
//   that it meets over more runs.  One sweep passes eight slots that stand on each other in
//   one step, and a slot of a different run costs a new sweep.  So the length of the cells
//   follows the shape of the plan (PlanShape).
//
// Far slots
//   A slot that no level takes is a far slot.  The far slots stand in one list
//   (src/PlanBlocks.h).  A far slot meets slots of many cells, so its search reads a second
//   list, which holds each slot of the cells.  A slot goes into that list only while far
//   slots of the round are left to place.
//
// Rounds with one list
//   Cells help when a search reads a small part of the round.  When the slots of a round meet
//   many packs in their cells, the search takes many turns between the runs, and an insert moves
//   many packs of its cell.  Then each slot of the round is a far slot, so one list holds the
//   round, and a search passes it one time.  begin_round counts the packs that the cells of some
//   slots hold, and takes the layout from their mean (should_list of src/PlanCells.cpp).
//
// Slots with many turns
//   A mean does not show some slots that take many turns among many that take none.  Slots that stand
//   on each other in the shape of stairs, each one in another cell, make a turn for each slot below.
//   So a slot whose search made more than kMostSweeps sweeps goes into the list of the far slots, and
//   not into its cell.  The stairs then stand in one run, and a search passes them one time.  The
//   other slots keep their cells, because a list serves short lives badly: it holds the slots of all
//   ops between their offsets.
//
//   Slots in the cells can still cost many turns to each long slot above them.  So a round in
//   cells counts its sweeps.  When they passed the cost of one list, the round begins again with
//   one list, and the list takes the placed slots over with their offsets
//   (RoundCounts::has_many_sweeps).  All layouts give one offset, so no choice changes a plan.
//
// Search over more than one run
//   Each run gives the lowest offset from a bound on that is free in this run.  The search
//   takes the runs in turn, each from the offset of the run before.  When no run raised the
//   offset since the last raise, the offset is free in each run, and it is the lowest such
//   one.  A run goes on where it stood, so the search reads each pack one time, and one time
//   more for each turn of its run.
//
//   The turns have a fixed order, although a raise can touch some of the runs only.  So the
//   processor reads the packs of the next run while the last sweep computes its offset.  A
//   search that picks the next run by the offset makes fewer sweeps and takes more time.
//
// Worst case
//   When one list holds a round, a search can read each pack of the round.  So the time of a
//   round grows at most with the square of its count of slots, which has the bound kRoundSlots
//   (src/BackgroundThreadMemoryPlan.cpp).
//
// Memory
//   The round counts its slots before it places them.  So each cell has the packs of its
//   slots and no more.  A list takes the memory of its blocks piece by piece, when they open, so a
//   list with no slot holds the heads of its blocks alone.  A round that begins again gives the
//   memory of its cells back first, so it never holds the two layouts at one time.

#include "PlanBlocks.h"
#include "PlanLives.h"
#include "PlanRows.h"

#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::plan_cells {

using plan_blocks::BlockHead;
using plan_blocks::BlockPiece;
using plan_blocks::BlockPoint;
using plan_blocks::PlacedBlocks;
using plan_lives::OpLife;
using plan_rows::PlacedSlot;
using plan_rows::RowPack;
using plan_rows::SweepPoint;

inline constexpr uint32_t kLevels = 2;
using Level = ::fixy::Index<kLevels>;

// The ops of a cell, as powers of two: the smallest and the largest cells of the first level
// of a plan with more than one cell, and the cells of the second level.
inline constexpr uint32_t kLeastShift = 4;
inline constexpr uint32_t kFirstShift = 7;
inline constexpr uint32_t kSecondShift = 11;

// The most cells that one search reads.  At a level with cells of 2^s ops, it reads the cells from
// 2^s - 1 ops before the birth to the death.  These are two more than the cells of its
// length at most.  The longest life of a cell is shorter than a cell of the second level.
// The cells of the first level are smaller than 2^kFirstShift ops only when each life of the
// plan is shorter than they are, and then a search reads three of them at most.
inline constexpr uint32_t kMostRuns = (uint32_t{1} << (kSecondShift - kFirstShift)) + 2 + 3;

inline constexpr ::fixy::Fmt<> kOpInCell{"each op of a life is an op of the plan"};

// The slots that are born at the ops of a cell: their first pack in the run of the packs,
// their count, and their highest end.
struct Cell {
    uint32_t first_pack = 0;
    uint32_t count = 0;
    uint32_t highest_end = 0;
};

// What the choice of the cells reads of the lives of a plan.
class PlanShape {
public:
    // Counts a life.
    constexpr void add(OpLife life) noexcept {
        const uint32_t length = life.death - life.birth;
        num_ops_ = ::fixy::max(num_ops_, ::fixy::strict_add(life.death, uint32_t{1}));
        longest_life_ = ::fixy::max(longest_life_, length);
        ++lives_;
        long_lives_ += length >> kFirstShift != 0 ? 1 : 0;
    }

    // The ops that the plan covers.
    [[nodiscard]] constexpr uint32_t num_ops() const noexcept { return num_ops_; }

    // The ops of a cell of the first level, as a power of two.
    //
    // The cells take the length of the longest life, so a search reads three of them at
    // most.  When that life is longer than each cell of the first level, a plan that fits one
    // cell of the second level can take one cell for all its slots.  The search then reads
    // one run, and each insert moves more packs.  That takes less time when most lives are
    // long, or when the plan has at most kFewOps ops.
    [[nodiscard]] constexpr uint32_t pick_first_shift() const noexcept {
        const uint32_t width =
            ::fixy::narrow<uint32_t>(::fixy::bit_width(longest_life_)).expect("a width is not negative");
        if (width <= kFirstShift) return ::fixy::max(width, kLeastShift);
        const bool fits_one_cell = num_ops_ <= uint32_t{1} << kSecondShift;
        const bool are_most_long = long_lives_ > lives_ / 2;
        return fits_one_cell && (are_most_long || num_ops_ <= kFewOps) ? kSecondShift : kFirstShift;
    }

private:
    // The ops up to which one run of all slots costs less than some runs, although most lives
    // are short.  It is a measured number, and each other number gives the same offsets.
    // The slots of a recorded trace with 1,091 ops take less time in small cells.
    static constexpr uint32_t kFewOps = 640;

    uint32_t num_ops_ = 0;
    // The ops from the birth to the death of the longest life.
    uint32_t longest_life_ = 0;
    uint32_t lives_ = 0;
    // The lives that are longer than the largest cells of the first level.
    uint32_t long_lives_ = 0;
};

// Some cells of one level, one after the other: the place of the first one, and their count.
struct PlaceRange {
    uint32_t first = 0;
    uint32_t count = 0;
};

// The places of the cells in one run, first the ones of the first level.
class CellPlaces {
public:
    explicit constexpr CellPlaces(PlanShape const& shape) noexcept : shifts_{shape.pick_first_shift(), kSecondShift} {
        for (const Level level : shifts_.indices()) {
            first_.set(level, count_);
            count_ += ((shape.num_ops() - 1) >> shifts_.at(level)) + 1;
        }
    }

    [[nodiscard]] static constexpr auto levels() noexcept { return ::fixy::FixedArray<uint32_t, kLevels>::indices(); }

    [[nodiscard]] constexpr uint32_t count() const noexcept { return count_; }

    // True when one cell of the first level holds all ops of the plan.
    [[nodiscard]] constexpr bool has_one_first_cell() const noexcept { return first_.at(::fixy::index<1>()) == 1; }

    // The first level whose cells are longer than the life, or no value for a far slot.
    [[nodiscard]] constexpr ::fixy::Option<Level> level_of(OpLife life) const noexcept {
        for (const Level level : levels())
            if ((life.death - life.birth) >> shifts_.at(level) == 0) return ::fixy::some(level);
        return ::fixy::none;
    }

    // The place of the cell of an op.
    [[nodiscard]] constexpr uint32_t place_of(Level level, uint32_t op) const noexcept {
        return first_.at(level) + (op >> shifts_.at(level));
    }

    // The places of the cells of a level whose slots can meet the life: from the first op at which
    // a slot of the level can be born that lives at the birth, to the death.
    [[nodiscard]] constexpr PlaceRange places_met(Level level, OpLife life) const noexcept {
        const uint32_t first_birth = life.birth - ::fixy::min(life.birth, (uint32_t{1} << shifts_.at(level)) - 1);
        const uint32_t first = place_of(level, first_birth);
        return PlaceRange{.first = first, .count = place_of(level, life.death) - first + 1};
    }

private:
    ::fixy::FixedArray<uint32_t, kLevels> shifts_;
    ::fixy::FixedArray<uint32_t, kLevels> first_{};
    uint32_t count_ = 0;
};

// What a round holds beside its rows: the places of its cells, the levels with a slot, whether
// one list holds each slot, the count of the far slots that have no place yet, and the work of the
// searches in the cells.
struct RoundCounts {
    CellPlaces places;
    ::fixy::FixedArray<bool, kLevels> has_slots{};
    bool is_one_list = false;
    uint32_t far_left = 0;
    // The slots of the round, the ones that a search through the cells placed, and the sweeps of these
    // searches.
    uint32_t slots = 0;
    uint32_t placed = 0;
    uint64_t sweeps = 0;

    // True when the searches through the cells made far more sweeps than searches in one list cost.
    // The bound is kSearchSweeps sweeps for each slot, about four times that cost, and one sweep more
    // for each kSweepSlots slots before it.  A round can pass the cost itself for a while, until the
    // slots with many turns stand in the list, and it is then faster in cells.
    // The first part counts each slot of the round, also the ones with no place yet.  The large slots
    // come first, and they can take many turns before many small slots that take none.
    // The numbers are measured, and each other pair gives the same offsets.
    [[nodiscard]] constexpr bool has_many_sweeps() const noexcept {
        constexpr uint64_t kSearchSweeps = 48;
        constexpr uint64_t kSweepSlots = 64;
        return sweeps > slots * kSearchSweeps + placed * (placed / (2 * kSweepSlots));
    }

    // The level of the cell that holds a slot of the life, or no value for a far slot.
    [[nodiscard]] constexpr ::fixy::Option<Level> level_of(OpLife life) const noexcept {
        if (is_one_list) return ::fixy::none;
        return places.level_of(life);
    }
};

// The slots of the round in a frame: the doors of the packing.
template <class PackRun, class PieceRun, class HeadRun, class CellRun>
class RoundSearch {
public:
    using Blocks = PlacedBlocks<PieceRun, HeadRun>;

    RoundSearch(PackRun cell_packs, CellRun cells, Blocks far, Blocks near, RoundCounts const& counts) noexcept
        : cell_packs_{std::move(cell_packs)},
          cells_{std::move(cells)},
          far_{std::move(far)},
          near_{std::move(near)},
          counts_{counts} {}

    [[nodiscard]] std::size_t far_blocks() const noexcept { return far_.block_count(); }
    [[nodiscard]] std::size_t near_blocks() const noexcept { return near_.block_count(); }
    [[nodiscard]] RoundCounts const& counts() const noexcept { return counts_; }

    // Takes a slot over that has its offset.  Only a round with one list takes one.  After an
    // error of the heap, the list does not hold the slot.
    [[nodiscard, gnu::noinline]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    adopt(::foundation::effects::Alloc alloc, PlacedSlot const& slot) noexcept {
        CRUCIBLE_PRE(counts_.is_one_list);
        CRUCIBLE_TRY(_, far_.insert(alloc, slot));
        --counts_.far_left;
        return ::fixy::Unit{};
    }

    // Puts a slot of the round at the lowest offset from low on at which span units are free
    // over its life, and gives that offset.  A list can take memory for the slot.  After an
    // error of the heap, a list does not hold the slot, so no later search is right, and the
    // packing ends.
    [[nodiscard]] ::fixy::Result<uint32_t, ::fixy::AllocError> place(::foundation::effects::Alloc alloc, uint32_t low,
                                                                     uint32_t span, OpLife life) noexcept {
        return counts_.level_of(life).match(
            [this, alloc, low, span, life](Level level) noexcept { return place_near_(alloc, level, low, span, life); },
            [this, alloc, low, span, life]() noexcept { return place_far_(alloc, low, span, life); });
    }

private:
    // The most sweeps of the search for a slot that goes into its cell.  It is a measured number, and
    // each other number gives the same offsets.
    static constexpr uint64_t kMostSweeps = 12;

    // A run that a search reads: the packs of a cell, its highest end, and the pack where the
    // search stands.
    struct CellRunPoint {
        uint32_t first_pack = 0;
        uint32_t packs = 0;
        uint32_t highest_end = 0;
        uint32_t pack = 0;
    };

    [[nodiscard]] ::fixy::Result<uint32_t, ::fixy::AllocError>
    place_near_(::foundation::effects::Alloc alloc, Level level, uint32_t low, uint32_t span, OpLife life) noexcept {
        const uint64_t sweeps_before = counts_.sweeps;
        const uint32_t start = find_near_room_(low, span, life);
        const PlacedSlot slot{.start = start, .end = start + span, .life = life};
        if (counts_.sweeps - sweeps_before > kMostSweeps) [[unlikely]] {
            CRUCIBLE_TRY(_, far_.insert(alloc, slot));
            ++counts_.placed;
            return start;
        }
        auto cell = cells_.get_mut(counts_.places.place_of(level, life.birth)).expect(kOpInCell);
        plan_rows::insert_row(cell_packs_, cell->first_pack, cell->count, slot);
        ++cell->count;
        cell->highest_end = ::fixy::max(cell->highest_end, slot.end);
        ++counts_.placed;
        if (counts_.far_left != 0) {
            CRUCIBLE_TRY(_, near_.insert(alloc, slot));
        }
        return start;
    }

    [[nodiscard]] ::fixy::Result<uint32_t, ::fixy::AllocError>
    place_far_(::foundation::effects::Alloc alloc, uint32_t low, uint32_t span, OpLife life) noexcept {
        const uint32_t start = find_far_room_(low, span, life);
        CRUCIBLE_TRY(_, far_.insert(alloc, PlacedSlot{.start = start, .end = start + span, .life = life}));
        --counts_.far_left;
        return start;
    }

    // Gathers the cells whose slots can meet the life above low into the runs.
    void gather_runs_(uint32_t low, OpLife life) noexcept {
        runs_.clear();
        for (const Level level : CellPlaces::levels()) {
            if (!counts_.has_slots.at(level)) continue;
            const PlaceRange met = counts_.places.places_met(level, life);
            for (Cell const& cell : cells_.view().window(met.first, met.count).expect(kOpInCell)) {
                if (cell.highest_end <= low) continue;
                const auto added = runs_.append(CellRunPoint{.first_pack = cell.first_pack,
                                                             .packs = plan_rows::count_packs(cell.count),
                                                             .highest_end = cell.highest_end});
                CRUCIBLE_FATAL_INVARIANT(added.is_ok());
            }
        }
    }

    [[nodiscard]] uint32_t find_near_room_(uint32_t low, uint32_t span, OpLife life) noexcept {
        gather_runs_(low, life);
        const std::size_t cell_runs = runs_.size();
        // The far slots are the last run.
        const std::size_t runs = cell_runs + (far_.block_count() == 0 ? 0 : 1);
        BlockPoint far_point{};
        std::size_t position = 0;
        uint32_t sweeps = 0;
        for (std::size_t agreed = 0; agreed < runs; position = position + 1 == runs ? 0 : position + 1) {
            const uint32_t before = low;
            if (position == cell_runs) {
                low = far_.find_room(far_point, low, span, life);
                ++sweeps;
            } else {
                const auto index = ::fixy::Index<kMostRuns>::check(position).expect("the list holds each run");
                CellRunPoint run = *runs_.get(position).expect("the list holds each run");
                if (run.highest_end > low) {
                    const SweepPoint swept =
                        plan_rows::sweep_packs(cell_packs_.view().window(run.first_pack, run.packs).expect(kOpInCell),
                                               {.low = low, .pack = run.pack}, span, life);
                    low = swept.low;
                    run.pack = swept.pack;
                    runs_.set(index, run);
                    ++sweeps;
                }
            }
            agreed = low == before ? agreed + 1 : 1;
        }
        counts_.sweeps += sweeps;
        return low;
    }

    [[nodiscard]] uint32_t find_far_room_(uint32_t low, uint32_t span, OpLife life) const noexcept {
        BlockPoint far_point{};
        BlockPoint near_point{};
        for (;;) {
            const uint32_t reached = far_.find_room(far_point, low, span, life);
            low = near_.find_room(near_point, reached, span, life);
            if (low == reached) return low;
        }
    }

    PackRun cell_packs_;
    CellRun cells_;
    Blocks far_;
    Blocks near_;
    RoundCounts counts_;
    // The runs of the search in hand.
    ::fixy::FixedList<CellRunPoint, kMostRuns> runs_{};
};

// The placed slots of the round in hand, whose memory it owns.  A packing in steps keeps it
// from one step to the next.
class RoundRows {
public:
    // The rows of a plan of the shape, with no round.  When the heap refuses the cells, the note holds
    // the reason, and no caller begins a round.
    RoundRows(::foundation::effects::Alloc alloc, PlanShape const& shape, ::fixy::TakeNote& note) noexcept;

    // Begins the round of the slots of the ids: counts the slots of each cell, picks the layout of
    // the round, and takes the memory for it.  After an error of the heap, the rows hold no round that
    // a search can read.  Complexity: O(slots of the round + the cells).
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    begin_round(::foundation::effects::Alloc alloc, ::fixy::View<TensorSlot const> slots,
                ::fixy::View<uint32_t const> ids) noexcept;

    // Begins a round of slot_count slots with one list, or begins the round in hand again.  An error of
    // the heap is the one of begin_round.  Complexity: O(slot_count).
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError> begin_list(::foundation::effects::Alloc alloc,
                                                                              uint32_t slot_count) noexcept;

    // Gives the memory of the round back.
    void end_round() noexcept;

    [[nodiscard]] RoundCounts const& counts() const noexcept { return counts_; }

    // Calls body with the RoundSearch of the round.
    template <class Body>
    void with_search(Body const& body) noexcept {
        packs_ = ::fixy::with_mut(std::move(packs_), [this, &body](auto packs) noexcept {
            pieces_ = ::fixy::with_mut(std::move(pieces_), [this, &body, &packs](auto pieces) noexcept {
                heads_ = ::fixy::with_mut(std::move(heads_), [this, &body, &packs, &pieces](auto heads) noexcept {
                    cells_ = ::fixy::with_mut(
                        std::move(cells_), [this, &body, &packs, &pieces, &heads](auto cells) noexcept {
                            search_in_(body, std::move(packs), std::move(pieces), std::move(heads), std::move(cells));
                        });
                });
            });
        });
    }

private:
    // Calls body with the RoundSearch over the four arrays in their frames, and keeps the counts.
    template <class Body, class PackRun, class PieceRun, class HeadRun, class CellRun>
    void search_in_(Body const& body, PackRun packs, PieceRun pieces, HeadRun heads, CellRun cells) noexcept {
        static constexpr ::fixy::Fmt<> kParts{"begin_round took the memory of each part"};
        auto [far_pieces, near_pieces] =
            ::fixy::split_at(std::move(pieces), plan_blocks::count_pieces(far_capacity_)).expect(kParts);
        auto [far_heads, near_heads] = ::fixy::split_at(std::move(heads), far_capacity_).expect(kParts);
        PlacedBlocks far{std::move(far_pieces), std::move(far_heads), far_blocks_};
        PlacedBlocks near{std::move(near_pieces), std::move(near_heads), near_blocks_};
        RoundSearch search{std::move(packs), std::move(cells), std::move(far), std::move(near), counts_};
        body(search);
        far_blocks_ = search.far_blocks();
        near_blocks_ = search.near_blocks();
        counts_ = search.counts();
    }

    // Takes cell_packs packs for the cells, a list for the far slots, and a list of near_capacity blocks
    // for the slots of the cells.  A list takes the memory of its blocks when they open.
    [[nodiscard]] ::fixy::Result<::fixy::Unit, ::fixy::AllocError>
    take_memory_(::foundation::effects::Alloc alloc, uint32_t cell_packs, uint32_t near_capacity) noexcept;

    RoundCounts counts_;
    // The frame of with_search takes each of the four arrays and gives it back.
    ::fixy::HeapArray<Cell, ::fixy::HandedOn> cells_;
    // The packs of the cells.
    ::fixy::HeapArray<RowPack, ::fixy::HandedOn> packs_{};
    // The pieces of the list of the far slots, and then the ones of the list of the slots of the cells.
    ::fixy::HeapArray<BlockPiece, ::fixy::HandedOn> pieces_{};
    // The heads of the two lists, in the same order.
    ::fixy::HeapArray<BlockHead, ::fixy::HandedOn> heads_{};
    uint32_t far_capacity_ = 0;
    std::size_t far_blocks_ = 0;
    std::size_t near_blocks_ = 0;
};

}  // namespace crucible::plan_cells
