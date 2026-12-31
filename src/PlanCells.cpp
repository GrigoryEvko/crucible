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

RoundRows::RoundRows(::foundation::effects::Alloc alloc, PlanShape const& shape) noexcept
    : counts_{.places = CellPlaces{shape}},
      cells_{::fixy::mint_heap_array(alloc, ::fixy::HeapCount<Cell>::of_width(counts_.places.count()), Cell{})} {}

void RoundRows::begin_round(::foundation::effects::Alloc alloc, ::fixy::View<TensorSlot const> slots,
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
    counts_.far_left = ::fixy::strict_sub(slot_count, near_slots);
    cell_packs_ = cell_packs;
    far_capacity_ = plan_blocks::count_most_blocks(counts_.far_left);
    const std::size_t near_capacity = counts_.far_left == 0 ? 0 : plan_blocks::count_most_blocks(near_slots);
    const std::size_t blocks = far_capacity_ + near_capacity;
    static constexpr ::fixy::Fmt<> kFits{"a round has less than 2^32 slots"};
    packs_ = ::fixy::mint_heap_array(
        alloc, ::fixy::HeapCount<RowPack>::expect_fits(cell_packs_ + blocks * plan_blocks::kBlockPacks, kFits),
        RowPack{});
    heads_ = ::fixy::mint_heap_array(alloc, ::fixy::HeapCount<BlockHead>::expect_fits(blocks, kFits), BlockHead{});
}

void RoundRows::end_round() noexcept {
    packs_ = ::fixy::HeapArray<RowPack>{};
    heads_ = ::fixy::HeapArray<BlockHead>{};
    counts_.has_slots = ::fixy::FixedArray<bool, kLevels>{};
    counts_.far_left = 0;
    cell_packs_ = 0;
    far_capacity_ = 0;
    far_blocks_ = 0;
    near_blocks_ = 0;
}

}  // namespace crucible::plan_cells
