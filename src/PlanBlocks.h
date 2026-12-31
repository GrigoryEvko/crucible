#pragma once

// A list of placed slots of any count, for the search of a memory plan (src/PlanCells.h).
//
// The slots stand in the order of their starts, in blocks of kBlockRows slots, and each
// block is a sorted run of packs (src/PlanRows.h).  The head of a block states its first
// start, its highest end and the range of its lives.  A search skips a block with no slot
// of the life, and a block that ends at the offset or below, with some compares of the head.
//
// A head also states the highest end of all blocks up to its own one.  That number rises from
// head to head, so a search finds the first block that ends behind its offset with a binary
// search.  Many slots that stand on each other then cost each other no walk over the heads.
//
// A slot goes into the last block that starts at its start or below, so it moves less than
// one block of slots.  A full block becomes two halves.  A slot behind each slot of the
// list opens a block of its own when the last block is full.  So each block but the last
// one holds at least half of its rows, and count_most_blocks gives the bound of the memory
// from that.

#include "PlanLives.h"
#include "PlanRows.h"

#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::plan_blocks {

using plan_lives::lives_overlap;
using plan_lives::OpLife;
using plan_rows::PlacedSlot;
using plan_rows::RowPack;

inline constexpr uint32_t kBlockRows = 64;
inline constexpr uint32_t kBlockPacks = kBlockRows / plan_lives::kLaneCount;

// The most blocks of a list of count slots.
[[nodiscard]] constexpr uint32_t count_most_blocks(uint32_t count) noexcept {
    return count == 0 ? 0 : count / (kBlockRows / 2) + 1;
}

// The head of a block: the ranges of its slots, the highest end of the blocks up to it, the
// number of the block in the run of the packs, and the count of its slots.
struct BlockHead {
    uint32_t first_start = 0;
    uint32_t highest_end = 0;
    uint32_t reach = 0;
    OpLife lives{.birth = ~uint32_t{0}, .death = 0};
    uint32_t block = 0;
    uint32_t count = 0;

    constexpr void cover(PlacedSlot const& slot) noexcept {
        highest_end = ::fixy::max(highest_end, slot.end);
        lives.birth = ::fixy::min(lives.birth, slot.life.birth);
        lives.death = ::fixy::max(lives.death, slot.life.death);
    }
};

// Where a search stands in a list: the position of a head, and the pack in its block.
struct BlockPoint {
    std::size_t head = 0;
    uint32_t pack = 0;
};

// A list over two writable runs of the caller.  The run of the packs holds kBlockPacks
// packs for each block, and the run of the heads holds one head for each block, in the order
// of the starts.  Each of the two has room for the blocks of count_most_blocks, and each
// pack that no block took is free.
template <class PackRun, class HeadRun>
class PlacedBlocks {
public:
    // The first block_count heads of the run are the blocks of the list, as block_count() of an
    // earlier object over the same two runs gave them, or zero for an empty list.
    PlacedBlocks(PackRun packs, HeadRun heads, std::size_t block_count) noexcept
        : packs_{std::move(packs)}, heads_{std::move(heads)}, block_count_{block_count} {}

    [[nodiscard]] std::size_t block_count() const noexcept { return block_count_; }

    // The lowest offset from low on at which the slots of the list leave span units free over
    // the life.  The search begins at the point, and it leaves there the place from which
    // a search of the same slot with a higher offset goes on.  Complexity: O(log blocks) for the
    // first block, O(the blocks behind it) for the heads, and O(kBlockPacks) for each block that the
    // search cannot skip.
    [[nodiscard]] uint32_t find_room(BlockPoint& point, uint32_t low, uint32_t span, OpLife life) const noexcept {
        if (point.head >= block_count_) return low;
        const ::fixy::View<BlockHead const> heads =
            heads_.view().window(point.head, block_count_ - point.head).expect(kRoom);
        // No block before the first one behind the offset holds a unit from the offset on.
        const std::size_t passed =
            ::fixy::find_lower_bound_by_key(heads, [](BlockHead const& head) noexcept { return head.reach; }, low + 1);
        if (passed != 0) point = BlockPoint{.head = point.head + passed, .pack = 0};
        for (BlockHead const& head : heads.window(passed, heads.size() - passed).expect(kRoom)) {
            if (head.first_start >= low + span) break;
            if (head.highest_end > low && lives_overlap(head.lives, life)) {
                const ::fixy::View<RowPack const> packs =
                    packs_.view().window(first_pack_of_(head.block), kBlockPacks).expect(kRoom);
                const plan_rows::SweepPoint swept =
                    plan_rows::sweep_packs(packs, {.low = low, .pack = point.pack}, span, life);
                low = swept.low;
                point.pack = swept.pack;
                // The free rows of a block end the block, and the next one can hold a slot behind them.
                if (swept.next_start != plan_rows::kFree) break;
            }
            point = BlockPoint{.head = point.head + 1, .pack = 0};
        }
        return low;
    }

    // Puts the slot behind each slot with its start or a lower one.  Complexity:
    // O(kBlockPacks) moves of a pack, and O(the blocks) moves of a head for a new block.
    void insert(PlacedSlot const& slot) noexcept {
        if (block_count_ == 0) open_block_(0, slot.start);
        // The last block that starts at the start or below, or the first block.
        const std::size_t after = ::fixy::find_lower_bound_by_key(
            heads_.view().window(0, block_count_).expect(kRoom),
            [](BlockHead const& head) noexcept { return head.first_start; }, slot.start + 1);
        const std::size_t found = after == 0 ? 0 : after - 1;
        const std::size_t position =
            heads_.get(found).expect(kRoom)->count == kBlockRows ? make_room_(found, slot) : found;

        {
            auto head = heads_.get_mut(position).expect(kRoom);
            plan_rows::insert_row(packs_, first_pack_of_(head->block), head->count, slot);
            ++head->count;
            head->first_start = ::fixy::min(head->first_start, slot.start);
            head->cover(slot);
        }
        // The reach rises from head to head, so the first head that reaches the end stops the walk.
        for (std::size_t raised = position; raised < block_count_; ++raised) {
            auto head = heads_.get_mut(raised).expect(kRoom);
            if (head->reach >= slot.end) break;
            head->reach = slot.end;
        }
    }

private:
    static constexpr ::fixy::Fmt<> kRoom{"count_most_blocks bounds the blocks of a list"};

    [[nodiscard]] static constexpr std::size_t first_pack_of_(uint32_t block) noexcept {
        return std::size_t{block} * kBlockPacks;
    }

    // Opens an empty block at the position of a head, and moves the heads from there on.
    void open_block_(std::size_t position, uint32_t first_start) noexcept {
        const uint32_t reach = position == 0 ? 0 : heads_.get(position - 1).expect(kRoom)->reach;
        ::fixy::copy_within(heads_, ::fixy::CopySource{::fixy::ElementCount{position}},
                            ::fixy::ElementCount{block_count_ - position},
                            ::fixy::CopyTarget{::fixy::ElementCount{position + 1}})
            .expect(kRoom);
        auto head = heads_.get_mut(position).expect(kRoom);
        *head = BlockHead{.first_start = first_start,
                          .reach = reach,
                          .block = ::fixy::narrow<uint32_t>(block_count_).expect("a list has less than 2^32 blocks")};
        ++block_count_;
    }

    // Gives the position of a block with room for the slot, beside the full block at the
    // position.
    [[nodiscard]] std::size_t make_room_(std::size_t position, PlacedSlot const& slot) noexcept {
        const uint32_t block = heads_.get(position).expect(kRoom)->block;
        const uint32_t last_start = packs_.get(first_pack_of_(block) + kBlockPacks - 1)
                                        .expect(kRoom)
                                        ->starts.at(::fixy::index<plan_lives::kLaneCount - 1>());
        if (position + 1 == block_count_ && slot.start >= last_start) {
            open_block_(block_count_, slot.start);
            return position + 1;
        }
        constexpr uint32_t kHalf = kBlockPacks / 2;
        const auto upper = packs_.get(first_pack_of_(block) + kHalf).expect(kRoom);
        const uint32_t upper_start = upper->starts.at(::fixy::index<0>());
        open_block_(position + 1, upper_start);
        const uint32_t opened = heads_.get(position + 1).expect(kRoom)->block;
        for (uint32_t pack = 0; pack < kHalf; ++pack) {
            auto source = packs_.get_mut(first_pack_of_(block) + kHalf + pack).expect(kRoom);
            const RowPack moved = *source;
            *source = RowPack{};
            auto target = packs_.get_mut(first_pack_of_(opened) + pack).expect(kRoom);
            *target = moved;
        }
        settle_(position);
        settle_(position + 1);
        return slot.start >= upper_start ? position + 1 : position;
    }

    // Counts the slots of a half block, and computes the ranges of its head again.  The head before
    // it has its reach.
    void settle_(std::size_t position) noexcept {
        const uint32_t reach_before = position == 0 ? 0 : heads_.get(position - 1).expect(kRoom)->reach;
        auto held = heads_.get_mut(position).expect(kRoom);
        BlockHead head{.first_start = held->first_start, .block = held->block, .count = kBlockRows / 2};
        for (RowPack const& pack : packs_.view().window(first_pack_of_(head.block), kBlockPacks / 2).expect(kRoom)) {
            for (const auto row : pack.starts.indices()) {
                head.cover(PlacedSlot{.start = pack.starts.at(row),
                                      .end = pack.ends.at(row),
                                      .life = OpLife{.birth = pack.births.at(row), .death = pack.deaths.at(row)}});
            }
        }
        head.reach = ::fixy::max(reach_before, head.highest_end);
        *held = head;
    }

    PackRun packs_;
    HeadRun heads_;
    std::size_t block_count_ = 0;
};

}  // namespace crucible::plan_blocks
