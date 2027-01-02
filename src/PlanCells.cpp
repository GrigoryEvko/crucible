// The bodies of src/PlanCells.h that no template needs: the count of the slots of a round and
// the memory for them.

#include "PlanCells.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::plan_cells {

using plan_lives::life_of;
using plan_lives::slot_of;

namespace {

// The numbers of the choice are measured, and each other number gives the same offsets.

// The most slots whose cells the look at a round reads.
constexpr std::size_t kLookedSlots = 32;

// A round of at most this count of slots begins with cells and no look, because the look would cost a
// noticeable part of it.
constexpr std::size_t kTinyRound = 64;

// The most slots of a small round, whose cells hold few packs also when they hold much of the round.
constexpr std::size_t kSmallRound = 512;

// The most slots of a round in one cell.  Up to them, an insert into the one run costs less than one into
// a list.
constexpr std::size_t kMostOfOneCell = 256;

// True when a round begins with one list: when most of its slots are far slots, when a small round has
// a far slot, because each other slot then goes into a cell and into a list, or when the cells of a
// slot hold a large part of the round in the mean.  Each cell states its first pack, and
// cell_packs counts the packs of all cells.  The ids stand in the order of the search, so the looked
// slots are of each size.  Complexity: O(kLookedSlots).
//
// The part is a quarter of the round, and a half of a small round.  When each slot is in the first
// level, a search reads three runs at most, so it takes few turns, and the part is three quarters.
[[nodiscard]] bool should_list(RoundCounts const& counts, ::fixy::View<Cell const> cells, uint32_t cell_packs,
                               ::fixy::View<TensorSlot const> slots, ::fixy::View<uint32_t const> ids,
                               uint32_t near_slots) noexcept {
    if (ids.size() <= kTinyRound) return false;
    const bool is_small = ids.size() <= kSmallRound;
    const bool has_far_slots = near_slots != ids.size();
    if (near_slots < ids.size() / 2 || (is_small && has_far_slots)) return true;
    const bool has_one_level = !has_far_slots && !counts.has_slots.at(::fixy::index<kLevels - 1>());
    if (has_one_level && counts.places.has_one_first_cell()) return ids.size() > kMostOfOneCell;
    const uint64_t quarters = has_one_level ? 3 : is_small ? 2 : 1;
    const auto count_packs_before = [cells, cell_packs](uint32_t place) noexcept {
        return place == cells.size() ? cell_packs : cells.get(place).expect(kOpInCell)->first_pack;
    };
    uint64_t packs_met = 0;
    uint64_t looked = 0;
    for (std::size_t position = 0; position < ids.size(); position += ::fixy::div_ceil(ids.size(), kLookedSlots)) {
        const OpLife life = life_of(slot_of(slots, *ids.get(position).expect("the look stays in the round")));
        ++looked;
        if (counts.places.level_of(life).is_none()) continue;
        for (const Level level : CellPlaces::levels()) {
            const PlaceRange met = counts.places.places_met(level, life);
            packs_met += count_packs_before(met.first + met.count) - count_packs_before(met.first);
        }
    }
    return packs_met * 4 > looked * quarters * cell_packs;
}

}  // namespace

RoundRows::RoundRows(::foundation::effects::Alloc alloc, PlanShape const& shape, ::fixy::TakeNote& note) noexcept
    : counts_{.places = CellPlaces{shape}},
      cells_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<Cell>::of_width(counts_.places.count()), Cell{}, note)} {}

::fixy::Result<::fixy::Unit, ::fixy::AllocError> RoundRows::begin_round(::foundation::effects::Alloc alloc,
                                                                        ::fixy::View<TensorSlot const> slots,
                                                                        ::fixy::View<uint32_t const> ids) noexcept {
    end_round();
    uint32_t cell_packs = 0;
    uint32_t near_slots = 0;
    cells_ = ::fixy::with_mut(
        std::move(cells_), [&counts = counts_, slots, ids, &cell_packs, &near_slots](auto cells) noexcept {
            for (Cell& cell : cells)
                cell = Cell{};
            for (uint32_t const id : ids) {
                const OpLife life = life_of(slot_of(slots, id));
                for (const Level level : counts.places.level_of(life)) {
                    auto cell = cells.get_mut(counts.places.place_of(level, life.birth)).expect(kOpInCell);
                    ++cell->count;
                    ++near_slots;
                    counts.has_slots.set(level, true);
                }
            }
            for (Cell& cell : cells) {
                cell.first_pack = cell_packs;
                cell_packs += plan_rows::count_packs(cell.count);
                cell.count = 0;
            }
        });
    const uint32_t slot_count = ::fixy::narrow<uint32_t>(ids.size()).expect("a round has less than 2^32 slots");
    if (should_list(counts_, cells_.view(), cell_packs, slots, ids, near_slots)) return begin_list(alloc, slot_count);
    counts_.slots = slot_count;
    counts_.far_left = ::fixy::strict_sub(slot_count, near_slots);
    return take_memory_(alloc, cell_packs, counts_.far_left == 0 ? 0 : plan_blocks::count_most_blocks(near_slots));
}

::fixy::Result<::fixy::Unit, ::fixy::AllocError> RoundRows::begin_list(::foundation::effects::Alloc alloc,
                                                                       uint32_t slot_count) noexcept {
    end_round();
    counts_.is_one_list = true;
    counts_.slots = slot_count;
    counts_.far_left = slot_count;
    return take_memory_(alloc, 0, 0);
}

::fixy::Result<::fixy::Unit, ::fixy::AllocError>
RoundRows::take_memory_(::foundation::effects::Alloc alloc, uint32_t cell_packs, uint32_t near_capacity) noexcept {
    // Each slot of the round can go to the list of the far slots.
    far_capacity_ = plan_blocks::count_most_blocks(counts_.slots);
    const uint32_t piece_count = plan_blocks::count_pieces(far_capacity_) + plan_blocks::count_pieces(near_capacity);
    CRUCIBLE_TRY(packs, ::fixy::try_mint_heap_array(alloc, ::fixy::ElementCount{cell_packs}, RowPack{}));
    CRUCIBLE_TRY(pieces,
                 ::fixy::try_mint_heap_array_with<BlockPiece>(alloc, ::fixy::ElementCount{piece_count},
                                                              [](auto /*position*/) noexcept { return BlockPiece{}; }));
    CRUCIBLE_TRY(heads,
                 ::fixy::try_mint_heap_array(alloc, ::fixy::ElementCount{far_capacity_ + near_capacity}, BlockHead{}));
    packs_ = std::move(packs);
    pieces_ = std::move(pieces);
    heads_ = std::move(heads);
    return ::fixy::Unit{};
}

void RoundRows::end_round() noexcept {
    packs_ = ::fixy::HeapArray<RowPack>{};
    pieces_ = ::fixy::HeapArray<BlockPiece>{};
    heads_ = ::fixy::HeapArray<BlockHead>{};
    counts_.has_slots = ::fixy::FixedArray<bool, kLevels>{};
    counts_.is_one_list = false;
    counts_.far_left = 0;
    counts_.slots = 0;
    counts_.placed = 0;
    counts_.sweeps = 0;
    far_capacity_ = 0;
    far_blocks_ = 0;
    near_blocks_ = 0;
}

}  // namespace crucible::plan_cells
