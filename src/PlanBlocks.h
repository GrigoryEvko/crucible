#pragma once

// The placed slots of one round of the packing of a memory plan, and the search
// for the lowest free offset beside them.  Only src/PlanPacking.h includes this
// header.
//
// The search has one answer: the lowest offset, from a lower bound on, at which no
// placed slot of an overlapping life holds one of the bytes.  So the two parts here
// change the time of a search and no offset.
//
// Units
//   Each size and each offset here is a count of units of PoolAllocator::ALIGNMENT
//   bytes.  A pool holds at most kMaxPoolUnits units, and the packing stops at the
//   first slot that ends past them.  So an offset, a size and the sum of the two fit
//   32 bits, and a placed slot takes 16 bytes.
//
// Blocks
//   The slots stand in the order of their starts, in blocks of kBlockSlots slots.
//   The head of a block states its first start, its highest end and the range of its
//   lives.  A search skips a block with no slot of the life, and a block that ends at
//   the offset or below, with some compares of the head.
//
//   A slot goes into the last block that starts at its start or below, so it moves
//   less than one block of slots.  A full block gives slots to a neighbor with room,
//   and two full neighbors become three blocks.  So each block keeps at least
//   kLeastSlots slots, but for the last block and the two blocks of the first split.
//   count_most_blocks gives the bound of the memory from that.
//
// Floors
//   The ops fall into at most kStretches stretches of one length.  At each op of a
//   stretch, the placed slots take each unit below the floor of the stretch.  A slot
//   raises the floor of each stretch that its life holds in full, when its start is
//   at the floor or below.  A search starts at the highest floor of the stretches of
//   its life.  So a search among many slots that live together skips the ones below.

#include "PlanLives.h"

#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::plan_blocks {

using plan_lives::lives_overlap;
using plan_lives::OpLife;

inline constexpr uint64_t kUnitBytes = PoolAllocator::ALIGNMENT;

// The units of the largest pool.  Two times this count fits 32 bits.
inline constexpr uint32_t kMaxPoolUnits =
    ::fixy::narrow<uint32_t>(PoolAllocator::kMaxPoolBytes / kUnitBytes).expect("the largest pool has 2^30 units");

// The units of a size or an offset of a pool.  Each one is a whole count of units.
[[nodiscard]] constexpr uint32_t units_of(uint64_t bytes) noexcept {
    return ::fixy::narrow<uint32_t>(bytes / kUnitBytes).expect("the packing holds no size and no offset past a pool");
}

inline constexpr uint32_t kBlockSlots = 64;

// The least count of slots of a block after two full neighbors became three, where one
// of the two can have one slot less than a full block.  A full block keeps as many when
// it gives slots to a neighbor.
inline constexpr uint32_t kLeastSlots = (2 * kBlockSlots - 1) / 3;

// The most blocks of a round of count slots: the blocks of at least kLeastSlots slots,
// the last block, and the two blocks of the first split.
[[nodiscard]] constexpr uint32_t count_most_blocks(uint32_t count) noexcept { return count / kLeastSlots + 3; }

// The columns of a block in the run of the rows, one after the other.
enum class Column : uint8_t {
    birth,
    death,
    start,
    end,
};

inline constexpr ::fixy::FixedArray<Column, 4> kColumns{Column::birth, Column::death, Column::start, Column::end};

// The numbers of the run of the rows for one block.
inline constexpr uint32_t kBlockNumbers = kBlockSlots * 4;

// A slot that the packing placed in the round.
struct PlacedSlot {
    uint32_t start = 0;
    uint32_t end = 0;
    OpLife life{};
};

// The head of a block: the ranges of its slots, the number of the block in the run of the
// rows, and the count of its slots.
struct BlockHead {
    uint32_t first_start = 0;
    uint32_t highest_end = 0;
    OpLife lives{.birth = ~uint32_t{0}, .death = 0};
    uint32_t block = 0;
    uint32_t count = 0;

    constexpr void cover(PlacedSlot const& slot) noexcept {
        highest_end = ::fixy::max(highest_end, slot.end);
        lives.birth = ::fixy::min(lives.birth, slot.life.birth);
        lives.death = ::fixy::max(lives.death, slot.life.death);
    }
};

// The floors of the stretches (the floors).
class StretchFloors {
public:
    static constexpr uint32_t kStretches = 128;

    // The floors of num_ops ops, each at zero.
    explicit constexpr StretchFloors(uint32_t num_ops) noexcept {
        while (num_ops >> shift_ >= kStretches)
            ++shift_;
    }

    // The highest floor over the life.  Complexity: O(kStretches).
    [[nodiscard]] uint32_t highest_over(OpLife life) const noexcept {
        uint32_t highest = 0;
        for (uint32_t stretch = life.birth >> shift_; stretch <= life.death >> shift_; ++stretch)
            highest = ::fixy::max(highest, floors_.at(place_of_(stretch)));
        return highest;
    }

    // Raises the floor of each stretch that the life of the slot holds in full.
    // Complexity: O(kStretches).
    void raise(PlacedSlot const& slot) noexcept {
        const uint32_t first = (slot.life.birth + (uint32_t{1} << shift_) - 1) >> shift_;
        const uint32_t end = (slot.life.death + 1) >> shift_;
        for (uint32_t stretch = first; stretch < end; ++stretch) {
            const uint32_t floor = floors_.at(place_of_(stretch));
            if (slot.start <= floor) floors_.set(place_of_(stretch), ::fixy::max(floor, slot.end));
        }
    }

    // Starts the floors of the next round.  No slot of that round goes below a top of the
    // rounds before, so each unit below the lowest top of a stretch counts as taken.
    // Complexity: O(ops).
    void start_at(plan_lives::OpTops const& tops) noexcept {
        for (uint32_t stretch = 0; stretch < kStretches; ++stretch)
            floors_.set(place_of_(stretch), units_of(tops.lowest_in(stretch, shift_)));
    }

private:
    using Stretch = ::fixy::Index<kStretches>;
    [[nodiscard]] static constexpr Stretch place_of_(uint32_t stretch) noexcept {
        return Stretch::check(stretch).expect("each op of the plan is in one of the stretches");
    }

    ::fixy::FixedArray<uint32_t, kStretches> floors_{};
    // An op is in the stretch of its number shifted right by shift_ bits.
    uint32_t shift_ = 0;
};

// The blocks of a round over two writable runs of the caller (the blocks).  The run of the
// rows holds the four columns of each block, and the run of the heads holds one head for
// each block, in the order of the starts.
template <class RowRun, class HeadRun>
class PlacedBlocks {
public:
    // The first block_count heads of the run are the blocks of the round, as block_count()
    // of an earlier object over the same two runs gave them, or zero for an empty round.
    PlacedBlocks(RowRun rows, HeadRun heads, std::size_t block_count) noexcept
        : rows_{std::move(rows)}, heads_{std::move(heads)}, block_count_{block_count} {}

    [[nodiscard]] std::size_t block_count() const noexcept { return block_count_; }

    // The lowest offset from low on at which span units are free over the whole life.
    // Complexity: O(the blocks) for the heads, and O(kBlockSlots) for each block that the
    // search cannot skip.
    [[nodiscard]] uint32_t find_room(uint32_t low, uint32_t span, OpLife life) const noexcept {
        for (BlockHead const& head : used_heads_()) {
            if (head.first_start >= low + span) break;
            if (head.highest_end <= low || !lives_overlap(head.lives, life)) continue;
            low = pass_block_(head, low, span, life);
        }
        return low;
    }

    // Puts the slot behind each slot with its start or a lower one.  Complexity:
    // O(kBlockSlots) moves of a slot, and O(the blocks) moves of a head for a new block.
    void insert(PlacedSlot const& slot) noexcept {
        if (block_count_ == 0) open_block_(0);
        // The last block that starts at the start or below, or the first block.
        const std::size_t after = ::fixy::find_lower_bound_by_key(
            used_heads_(), [](BlockHead const& head) noexcept { return head.first_start; }, slot.start + 1);
        Place place{.head = after == 0 ? 0 : after - 1, .row = 0};
        const BlockHead found = head_(place.head);
        const ::fixy::View<uint32_t const, kBlockSlots> column = column_(found.block, Column::start);
        const ::fixy::View<uint32_t const> starts =
            column.window(0, found.count).expect("a block holds at most kBlockSlots slots");
        place.row =
            ::fixy::find_lower_bound_by_key(starts, [](uint32_t start) noexcept { return start; }, slot.start + 1);
        if (found.count == kBlockSlots) place = make_room_(place);

        BlockHead head = head_(place.head);
        const Row row{.block = head.block, .row = place.row};
        move_rows_(row, {.block = head.block, .row = place.row + 1}, head.count - place.row);
        set_(rows_, position_of_(row, Column::birth), slot.life.birth);
        set_(rows_, position_of_(row, Column::death), slot.life.death);
        set_(rows_, position_of_(row, Column::start), slot.start);
        set_(rows_, position_of_(row, Column::end), slot.end);
        ++head.count;
        if (place.row == 0) head.first_start = slot.start;
        head.cover(slot);
        set_(heads_, place.head, head);
    }

private:
    // A row of the round: the position of the head of its block, and the row in the block.
    struct Place {
        std::size_t head = 0;
        std::size_t row = 0;
    };

    // A row of the run, by the number of its block.
    struct Row {
        std::size_t block = 0;
        std::size_t row = 0;
    };

    [[nodiscard]] static constexpr std::size_t position_of_(Row row, Column column) noexcept {
        return row.block * kBlockNumbers + std::size_t{::fixy::bit_cast<uint8_t>(column)} * kBlockSlots + row.row;
    }

    template <class Run, class Element>
    static void set_(Run& run, std::size_t position, Element const& element) noexcept {
        auto place = run.get_mut(position).expect("count_most_blocks bounds the blocks of the round");
        *place = element;
    }

    [[nodiscard]] ::fixy::View<BlockHead const> used_heads_() const noexcept {
        return heads_.view().window(0, block_count_).expect("count_most_blocks bounds the blocks of the round");
    }
    [[nodiscard]] BlockHead head_(std::size_t position) const noexcept {
        return *used_heads_().get(position).expect("the position is one of a block of the round");
    }

    // The numbers of a block in one column.
    [[nodiscard]] ::fixy::View<uint32_t const, kBlockSlots> column_(uint32_t block, Column column) const noexcept {
        return rows_.view()
            .template window<kBlockSlots>(position_of_({.block = block, .row = 0}, column))
            .expect("the run holds each block of the round");
    }

    // The offset after the slots of the block: low, raised past each slot of the life that
    // stands between low and the end of the span.  The starts rise, so the walk stops at
    // the first slot of the life behind enough room.
    //
    // One pass without a branch marks the rows of the life, so the compiler compares many
    // rows at one time.  A word of the marks then gives the rows of the life in order.
    [[nodiscard]] uint32_t pass_block_(BlockHead const& head, uint32_t low, uint32_t span, OpLife life) const noexcept {
        using RowIndex = ::fixy::Index<kBlockSlots>;
        const ::fixy::View<uint32_t const, kBlockSlots> births = column_(head.block, Column::birth);
        const ::fixy::View<uint32_t const, kBlockSlots> deaths = column_(head.block, Column::death);
        ::fixy::FixedArray<uint8_t, kBlockSlots> marks{};
        for (const RowIndex row : births.indices())
            marks.set(row, lives_overlap(OpLife{.birth = births.at(row), .death = deaths.at(row)}, life) ? 1 : 0);

        const ::fixy::View<uint32_t const, kBlockSlots> starts = column_(head.block, Column::start);
        const ::fixy::View<uint32_t const, kBlockSlots> ends = column_(head.block, Column::end);
        uint32_t first = 0;
        for (const uint64_t word : ::fixy::bit_cast<::fixy::FixedArray<uint64_t, kBlockSlots / 8>>(marks)) {
            for (uint64_t rest = word; rest != 0; rest &= rest - 1) {
                const uint32_t zeros =
                    ::fixy::narrow<uint32_t>(::fixy::countr_zero(rest)).expect("a word has at most 64 zero bits");
                const uint32_t position = first + zeros / 8;
                // The rows past the count hold slots that moved away.
                if (position >= head.count) return low;
                const RowIndex row = RowIndex::check(position).expect("a mark is one of a row of the block");
                if (starts.at(row) >= low + span) return low;
                low = ::fixy::max(low, ends.at(row));
            }
            first += 8;
        }
        return low;
    }

    // Copies count rows inside the run.
    void move_rows_(Row from, Row to, std::size_t count) noexcept {
        for (const Column column : kColumns) {
            ::fixy::copy_within(rows_, ::fixy::CopySource{::fixy::ElementCount{position_of_(from, column)}},
                                ::fixy::ElementCount{count},
                                ::fixy::CopyTarget{::fixy::ElementCount{position_of_(to, column)}})
                .expect("the rows are of blocks of the round");
        }
    }

    // Opens an empty block at the position of a head, and moves the heads from there on.
    void open_block_(std::size_t position) noexcept {
        ::fixy::copy_within(heads_, ::fixy::CopySource{::fixy::ElementCount{position}},
                            ::fixy::ElementCount{block_count_ - position},
                            ::fixy::CopyTarget{::fixy::ElementCount{position + 1}})
            .expect("count_most_blocks bounds the blocks of the round");
        const uint32_t block = ::fixy::narrow<uint32_t>(block_count_).expect("a round has less than 2^32 blocks");
        set_(heads_, position, BlockHead{.block = block});
        ++block_count_;
    }

    // Gives the block at the position its count, and computes the ranges of its head again.
    void settle_(std::size_t position, std::size_t count) noexcept {
        BlockHead head{.block = head_(position).block,
                       .count = ::fixy::narrow<uint32_t>(count).expect("a block holds at most kBlockSlots slots")};
        const ::fixy::View<uint32_t const, kBlockSlots> births = column_(head.block, Column::birth);
        const ::fixy::View<uint32_t const, kBlockSlots> deaths = column_(head.block, Column::death);
        const ::fixy::View<uint32_t const, kBlockSlots> starts = column_(head.block, Column::start);
        const ::fixy::View<uint32_t const, kBlockSlots> ends = column_(head.block, Column::end);
        for (const ::fixy::Index<kBlockSlots> row : starts.indices()) {
            if (row.raw() >= count) break;
            head.cover(PlacedSlot{.start = starts.at(row),
                                  .end = ends.at(row),
                                  .life = OpLife{.birth = births.at(row), .death = deaths.at(row)}});
        }
        head.first_start = starts.at(::fixy::index<0>());
        set_(heads_, position, head);
    }

    // Makes room for one slot at a place of a full block, and gives the new place of it.  A
    // neighbor takes slots only with room for two, because the new slot can go there too.
    [[nodiscard]] Place make_room_(Place place) noexcept {
        // No neighbor counts as a full one.
        const bool is_first = place.head == 0;
        const bool is_last = place.head + 1 == block_count_;
        const std::size_t before = is_first ? kBlockSlots : head_(place.head - 1).count;
        const std::size_t behind = is_last ? kBlockSlots : head_(place.head + 1).count;
        if (behind + 2 <= kBlockSlots && behind <= before) return give_behind_(place, behind);
        if (before + 2 <= kBlockSlots) return give_before_(place, before);
        if (place.row == kBlockSlots && is_last) {
            open_block_(block_count_);
            return Place{.head = block_count_ - 1, .row = 0};
        }
        return block_count_ == 1 ? split_first_(place) : split_two_(place);
    }

    // The slots that a full block gives to a neighbor of count slots: half of the room, and
    // at most so many that the block keeps kLeastSlots.
    [[nodiscard]] static constexpr std::size_t count_given_(std::size_t count) noexcept {
        return ::fixy::min((kBlockSlots - count) / 2, std::size_t{kBlockSlots - kLeastSlots - 1});
    }

    // The last slots of the block go to the front of the next one.
    [[nodiscard]] Place give_behind_(Place place, std::size_t behind) noexcept {
        const std::size_t given = count_given_(behind);
        const std::size_t kept = kBlockSlots - given;
        const uint32_t own = head_(place.head).block;
        const uint32_t next = head_(place.head + 1).block;
        move_rows_({.block = next, .row = 0}, {.block = next, .row = given}, behind);
        move_rows_({.block = own, .row = kept}, {.block = next, .row = 0}, given);
        settle_(place.head, kept);
        settle_(place.head + 1, behind + given);
        return place.row > kept ? Place{.head = place.head + 1, .row = place.row - kept} : place;
    }

    // The first slots of the block go to the end of the block before.
    [[nodiscard]] Place give_before_(Place place, std::size_t before) noexcept {
        const std::size_t given = count_given_(before);
        const std::size_t kept = kBlockSlots - given;
        const uint32_t own = head_(place.head).block;
        move_rows_({.block = own, .row = 0}, {.block = head_(place.head - 1).block, .row = before}, given);
        move_rows_({.block = own, .row = given}, {.block = own, .row = 0}, kept);
        settle_(place.head - 1, before + given);
        settle_(place.head, kept);
        return place.row < given ? Place{.head = place.head - 1, .row = before + place.row}
                                 : Place{.head = place.head, .row = place.row - given};
    }

    // The only block becomes two halves.
    [[nodiscard]] Place split_first_(Place place) noexcept {
        constexpr std::size_t kHalf = kBlockSlots / 2;
        open_block_(1);
        move_rows_({.block = head_(0).block, .row = kHalf}, {.block = head_(1).block, .row = 0}, kHalf);
        settle_(0, kHalf);
        settle_(1, kHalf);
        return place.row > kHalf ? Place{.head = 1, .row = place.row - kHalf} : place;
    }

    // The block and a neighbor become three blocks of a third each.
    [[nodiscard]] Place split_two_(Place place) noexcept {
        if (place.head + 1 == block_count_) {
            --place.head;
            place.row += head_(place.head).count;
        }
        const std::size_t first_count = head_(place.head).count;
        const std::size_t last_count = head_(place.head + 1).count;
        const std::size_t third = (first_count + last_count) / 3;
        open_block_(place.head + 1);
        const uint32_t first = head_(place.head).block;
        const uint32_t middle = head_(place.head + 1).block;
        const uint32_t last = head_(place.head + 2).block;
        const std::size_t from_first = first_count - third;
        const std::size_t from_last = last_count - third;
        move_rows_({.block = first, .row = third}, {.block = middle, .row = 0}, from_first);
        move_rows_({.block = last, .row = 0}, {.block = middle, .row = from_first}, from_last);
        move_rows_({.block = last, .row = from_last}, {.block = last, .row = 0}, third);
        settle_(place.head, third);
        settle_(place.head + 1, from_first + from_last);
        settle_(place.head + 2, third);
        for (uint32_t step = 0; step < 2 && place.row > head_(place.head).count; ++step) {
            place.row -= head_(place.head).count;
            ++place.head;
        }
        return place;
    }

    RowRun rows_;
    HeadRun heads_;
    std::size_t block_count_ = 0;
};

}  // namespace crucible::plan_blocks
