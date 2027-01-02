#pragma once

// The top at each op of a plan: the units of the pool that are taken there, from the
// first unit up.  Only the packing (src/BackgroundThreadMemoryPlan.cpp) and the judgments
// of a plan (src/PlanLoad.cpp) call it.
//
// The packing and the proof read a top in two ways:
//   - In the packing, each unit below the top of an op is taken there, or it is closed for
//     the round.  A slot that stands at the top or below it raises the top to its end.  So
//     a search starts at the highest top of its life, and it skips the slots below it.
//   - In the proof, the top of an op is the highest end of the slots there.
//
// Levels
//   The tops stand in one flat row, one word for each op.  Each 64 ops are a block, and each
//   64 blocks are a group.  A block and a group each hold two words: the highest top of their
//   ops, and a whole top, which counts for each of their ops.  A life reads and writes the
//   words of the ops in its first and in its last block, the words of the blocks up to a
//   border of a group, and the words of the groups between.  So a short life touches some
//   rows of eight words, and a life over the 2^18 ops of the largest plan touches at most
//   kMostRows of them.  The level of the groups begins with the first raise over a whole group,
//   so a plan of short lives never writes it.
//
// Blocks with a hole
//   A slot raises the whole top of a block when it stands at that top or below it.  When it
//   stands above the whole top, and at the highest top or below it, some ops of the block take
//   the raise and some do not.  Then the slot raises the ops of the block one by one, and the
//   whole top becomes the lowest top of the ops.  A slot does that for kMostSplits blocks at
//   most.  A top that stays lower than the units that are taken changes no offset, but a search
//   from it reads more slots.

#include "PlanLives.h"

#include <fixy/Core.h>
#include <foundation/Simd.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::plan_lives {

// Eight words of a row in one vector.
using Lanes = ::foundation::simd::u32x8;
inline constexpr uint32_t kLaneCount = 8;

// Eight words of a row in memory.
using LaneRow = ::fixy::FixedArray<uint32_t, kLaneCount>;

[[nodiscard]] CRUCIBLE_INLINE Lanes load_lanes(LaneRow const& row) noexcept {
    return ::foundation::simd::load<Lanes>(row.view());
}

[[nodiscard]] CRUCIBLE_INLINE LaneRow row_of(Lanes lanes) noexcept { return ::fixy::bit_cast<LaneRow>(lanes.raw()); }

// The lanes of a mask as bits, the lowest lane first.  Each lane has kLaneBits equal bits, one
// for each of its bytes.
inline constexpr uint32_t kLaneBits = 4;
[[nodiscard]] CRUCIBLE_INLINE uint64_t collect_lane_bits(Lanes::mask_type lanes) noexcept {
    namespace simd = ::foundation::simd;
    return simd::collect_sign_bits(simd::bit_cast<simd::u8x32>(lanes));
}

// The count of the true lanes in the bits.
[[nodiscard]] constexpr uint32_t count_lanes(uint64_t bits) noexcept {
    return ::fixy::narrow<uint32_t>(::fixy::popcount(bits)).expect("a count of bits is not negative") / kLaneBits;
}

// The lowest true lane in the bits, which hold one at least.
[[nodiscard]] constexpr Lanes::lane_index find_first_lane(uint64_t bits) noexcept {
    const auto zeros = ::fixy::narrow<std::size_t>(::fixy::countr_zero(bits)).expect("a count of bits is not negative");
    return Lanes::lane_index::check(zeros / kLaneBits).expect("one lane is true");
}

// One bit for each true lane in the bits, at the place that find_first_lane reads.  So a loop over the
// true lanes clears the lowest bit after each one.
[[nodiscard]] constexpr uint64_t thin_lane_bits(uint64_t bits) noexcept { return bits & 0x1111111111111111U; }

// The highest lane.
[[nodiscard]] CRUCIBLE_INLINE uint32_t find_highest(Lanes lanes) noexcept {
    return ::foundation::simd::scan_max(lanes)[::fixy::index<kLaneCount - 1>()];
}

class OpTops {
public:
    // The most blocks that one raise splits into their ops.
    static constexpr uint32_t kMostSplits = 64;

    // The ops of a block, and the blocks of a group.
    static constexpr uint32_t kFanOut = 64;

    // The most rows that a door visits for one life: the ops of two blocks, the blocks of two groups, and
    // the groups of the largest plan.
    static constexpr uint32_t kMostRows = (4 * kFanOut + kMaxPlanOps / (kFanOut * kFanOut)) / kLaneCount;

private:
    static constexpr ::fixy::Fmt<> kInside{"each op of a life is an op of the plan"};

    // The tops of the ops of a block.
    struct alignas(64) OpBlock {
        ::fixy::FixedArray<LaneRow, kFanOut / kLaneCount> rows{};
    };

    // Eight blocks or eight groups, one in each lane: the highest top at their ops, and a top that
    // each of their ops has.
    struct alignas(64) NodeRow {
        LaneRow highest{};
        LaneRow whole{};
    };

    // The nodes of the rows of one level, as their places in it: the ops of a block, the blocks or
    // the groups.  The two ends are in the range.
    struct Range {
        uint32_t first = 0;
        uint32_t last = 0;

        // The rows that hold the range.
        [[nodiscard]] constexpr uint32_t first_row() const noexcept { return first / kLaneCount; }
        [[nodiscard]] constexpr uint32_t end_row() const noexcept { return last / kLaneCount + 1; }

        // The lanes of a row that are in the range.
        [[nodiscard]] CRUCIBLE_INLINE Lanes::mask_type lanes_in(uint32_t row) const noexcept {
            const Lanes places = ::foundation::simd::iota_v<Lanes>() + Lanes{row * kLaneCount};
            return (places >= Lanes{first}) & (places <= Lanes{last});
        }
    };

    // All ops of a block.
    static constexpr Range kWholeBlock{.first = 0, .last = kFanOut - 1};

    // The ops of a block, or the blocks of a group.
    [[nodiscard]] static constexpr Range children_of_(uint32_t node) noexcept {
        return Range{.first = node * kFanOut, .last = node * kFanOut + (kFanOut - 1)};
    }

    // The frame of with_writer takes each of the two arrays and gives it back.
    ::fixy::HeapArray<OpBlock, ::fixy::HandedOn> blocks_;
    // The rows of the blocks, and then the rows of the groups of a plan with more blocks than one
    // group holds.
    ::fixy::HeapArray<NodeRow, ::fixy::HandedOn> nodes_;
    uint32_t first_group_row_ = 0;
    // True from the first raise over a whole group on.  Before it, no row of the groups holds a top, so
    // the raises of short lives write none of them.
    bool has_groups_ = false;

    // The two arrays in a frame.
    template <class BlockRun, class NodeRun>
    class Writer {
        BlockRun blocks_;
        NodeRun nodes_;
        uint32_t first_group_row_ = 0;
        bool has_groups_ = false;

        using RowOfBlock = ::fixy::Index<kFanOut / kLaneCount>;
        [[nodiscard]] static constexpr RowOfBlock row_of_block_(uint32_t row) noexcept {
            return RowOfBlock::check(row).expect(kInside);
        }
        [[nodiscard]] static constexpr ::fixy::Index<kLaneCount> lane_of_(uint32_t node) noexcept {
            return ::fixy::Index<kLaneCount>::mask(node);
        }

        // True when a life can hold a whole group, so it needs the level of the groups.
        [[nodiscard]] static constexpr bool needs_groups_(OpLife life) noexcept {
            constexpr uint32_t kGroupOps = kFanOut * kFanOut;
            return life.death / kGroupOps - life.birth / kGroupOps > 1;
        }

        // Begins the level of the groups: gives each group the highest top of its blocks.  Complexity:
        // O(blocks / 8).
        CRUCIBLE_COLD void begin_groups_() noexcept {
            has_groups_ = true;
            for (uint32_t row = 0; row < first_group_row_; ++row) {
                const uint32_t highest = find_highest(load_lanes(nodes_.get(row).expect(kInside)->highest));
                raise_highest_of_group_(row / (kFanOut / kLaneCount), highest);
            }
        }

        // The whole top of a group.
        [[nodiscard]] uint32_t whole_of_group_(uint32_t group) const noexcept {
            if (!has_groups_) return 0;
            return nodes_.get(first_group_row_ + group / kLaneCount).expect(kInside)->whole.at(lane_of_(group));
        }

        // The highest top that a block or its group gives to each op of the block.
        [[nodiscard]] uint32_t whole_of_block_(uint32_t block) const noexcept {
            return ::fixy::max(nodes_.get(block / kLaneCount).expect(kInside)->whole.at(lane_of_(block)),
                               whole_of_group_(block / kFanOut));
        }

        // Raises the highest top of a node in a row to end.  It writes the whole row, because the
        // next reader loads the whole row, and a processor forwards no narrower store to such a load.
        CRUCIBLE_INLINE void raise_highest_(uint32_t row, uint32_t node, uint32_t end) noexcept {
            namespace simd = ::foundation::simd;
            auto nodes = nodes_.get_mut(row).expect(kInside);
            const auto is_node = simd::iota_v<Lanes>() == Lanes{node % kLaneCount};
            nodes->highest =
                row_of(simd::max(load_lanes(nodes->highest), simd::select(is_node, Lanes{end}, Lanes{0U})));
        }
        void raise_highest_of_block_(uint32_t block, uint32_t end) noexcept {
            raise_highest_(block / kLaneCount, block, end);
            raise_highest_of_group_(block / kFanOut, end);
        }
        void raise_highest_of_group_(uint32_t group, uint32_t end) noexcept {
            if (has_groups_) raise_highest_(first_group_row_ + group / kLaneCount, group, end);
        }

        // The highest top at some ops of a block.
        [[nodiscard]] CRUCIBLE_INLINE uint32_t highest_in_(uint32_t block, Range ops) const noexcept {
            namespace simd = ::foundation::simd;
            const auto held = blocks_.get(block).expect(kInside);
            Lanes highest{whole_of_block_(block)};
            for (uint32_t row = ops.first_row(); row < ops.end_row(); ++row)
                highest = simd::max(
                    highest, simd::select(ops.lanes_in(row), load_lanes(held->rows.at(row_of_block_(row))), Lanes{0U}));
            return find_highest(highest);
        }

        // Raises the tops of some ops of a block, as raise_from does.
        CRUCIBLE_INLINE void raise_in_(uint32_t block, Range ops, uint32_t start, uint32_t end) noexcept {
            namespace simd = ::foundation::simd;
            const Lanes whole{whole_of_block_(block)};
            Lanes::mask_type has_raised{};
            auto held = blocks_.get_mut(block).expect(kInside);
            for (uint32_t row = ops.first_row(); row < ops.end_row(); ++row) {
                const Lanes tops = load_lanes(held->rows.at(row_of_block_(row)));
                const auto is_raised = ops.lanes_in(row) & (Lanes{start} <= simd::max(tops, whole));
                held->rows.set(row_of_block_(row),
                               row_of(simd::max(tops, simd::select(is_raised, Lanes{end}, Lanes{0U}))));
                has_raised = has_raised | is_raised;
            }
            if (collect_lane_bits(has_raised) != 0) raise_highest_of_block_(block, end);
        }

        // Raises the tops of the ops of a block one by one, for a slot over the whole block, and
        // raises the whole top to the lowest top of the ops.
        void split_block_(uint32_t block, uint32_t start, uint32_t end) noexcept {
            namespace simd = ::foundation::simd;
            raise_in_(block, kWholeBlock, start, end);
            Lanes lowest{~uint32_t{0}};
            for (LaneRow const& row : blocks_.get(block).expect(kInside)->rows.view())
                lowest = simd::min(lowest, load_lanes(row));
            auto nodes = nodes_.get_mut(block / kLaneCount).expect(kInside);
            const auto lane = lane_of_(block);
            nodes->whole.set(lane, ::fixy::max(nodes->whole.at(lane), simd::reduce_min(lowest)));
        }

        // Raises each top of some ops of a block to end, and gives the highest one before.
        [[nodiscard]] CRUCIBLE_INLINE uint32_t cover_in_(uint32_t block, Range ops, uint32_t end) noexcept {
            namespace simd = ::foundation::simd;
            Lanes highest{whole_of_block_(block)};
            {
                auto held = blocks_.get_mut(block).expect(kInside);
                for (uint32_t row = ops.first_row(); row < ops.end_row(); ++row) {
                    const Lanes tops = load_lanes(held->rows.at(row_of_block_(row)));
                    const auto is_inside = ops.lanes_in(row);
                    highest = simd::max(highest, simd::select(is_inside, tops, Lanes{0U}));
                    held->rows.set(row_of_block_(row),
                                   row_of(simd::max(tops, simd::select(is_inside, Lanes{end}, Lanes{0U}))));
                }
            }
            raise_highest_of_block_(block, end);
            return find_highest(highest);
        }

        // The highest top of some nodes of a level, whose rows begin at the row base.  floor is a top
        // that each of the nodes has from the level above.
        [[nodiscard]] uint32_t highest_of_(uint32_t base, Range nodes, uint32_t floor) const noexcept {
            namespace simd = ::foundation::simd;
            Lanes highest{floor};
            for (uint32_t row = nodes.first_row(); row < nodes.end_row(); ++row)
                highest = simd::max(highest, simd::select(nodes.lanes_in(row),
                                                          load_lanes(nodes_.get(base + row).expect(kInside)->highest),
                                                          Lanes{0U}));
            return find_highest(highest);
        }

        // Raises some nodes of a level to end, and gives the highest top of them before.
        [[nodiscard]] uint32_t cover_nodes_(uint32_t base, Range nodes, uint32_t floor, uint32_t end) noexcept {
            namespace simd = ::foundation::simd;
            Lanes highest{floor};
            for (uint32_t row = nodes.first_row(); row < nodes.end_row(); ++row) {
                auto held = nodes_.get_mut(base + row).expect(kInside);
                const auto is_inside = nodes.lanes_in(row);
                const Lanes given = simd::select(is_inside, Lanes{end}, Lanes{0U});
                const Lanes before = load_lanes(held->highest);
                highest = simd::max(highest, simd::select(is_inside, before, Lanes{0U}));
                held->highest = row_of(simd::max(before, given));
                held->whole = row_of(simd::max(load_lanes(held->whole), given));
            }
            return find_highest(highest);
        }

        // Raises some nodes of a level for a slot over all their ops, and gives true when it raised
        // one.  A node with a hole goes to split, which gives true when it raised a part of the node.
        template <class Split>
        [[nodiscard]] CRUCIBLE_INLINE bool raise_nodes_(uint32_t base, Range nodes, uint32_t floor, uint32_t start,
                                                        uint32_t end, Split const& split) noexcept {
            namespace simd = ::foundation::simd;
            bool has_raised = false;
            for (uint32_t row = nodes.first_row(); row < nodes.end_row(); ++row) {
                uint64_t holes = 0;
                {
                    auto held = nodes_.get_mut(base + row).expect(kInside);
                    const Lanes highest = load_lanes(held->highest);
                    const Lanes whole = load_lanes(held->whole);
                    const auto is_inside = nodes.lanes_in(row);
                    const auto is_raised = is_inside & (Lanes{start} <= simd::max(whole, Lanes{floor}));
                    const Lanes given = simd::select(is_raised, Lanes{end}, Lanes{0U});
                    held->highest = row_of(simd::max(highest, given));
                    held->whole = row_of(simd::max(whole, given));
                    holes = collect_lane_bits(is_inside & (Lanes{start} <= highest)) & ~collect_lane_bits(is_raised);
                    has_raised |= collect_lane_bits(is_raised) != 0;
                }
                for (uint64_t lanes = thin_lane_bits(holes); lanes != 0; lanes &= lanes - 1)
                    has_raised |= split(row * kLaneCount
                                        + ::fixy::narrow<uint32_t>(find_first_lane(lanes).raw()).expect(kInside));
            }
            return has_raised;
        }

        // Raises some blocks for a slot over all their ops, and gives true when it raised one.  They are
        // blocks of one group, when the level of the groups exists.
        CRUCIBLE_INLINE bool raise_blocks_(Range blocks, uint32_t start, uint32_t end, uint32_t& splits_left) noexcept {
            const uint32_t group = blocks.first / kFanOut;
            const bool has_raised = raise_nodes_(0, blocks, whole_of_group_(group), start, end,
                                                 [this, start, end, &splits_left](uint32_t block) noexcept {
                                                     if (splits_left == 0) return false;
                                                     --splits_left;
                                                     split_block_(block, start, end);
                                                     return true;
                                                 });
            if (has_raised) raise_highest_of_group_(group, end);
            return has_raised;
        }

        // Raises the blocks of a group one by one, for a slot over the whole group, and raises the
        // whole top of the group to the lowest one of the blocks.  Gives true when it raised a block.
        bool split_group_(uint32_t group, uint32_t start, uint32_t end, uint32_t& splits_left) noexcept {
            namespace simd = ::foundation::simd;
            const Range blocks = children_of_(group);
            const bool has_raised = raise_blocks_(blocks, start, end, splits_left);
            Lanes lowest{~uint32_t{0}};
            for (uint32_t row = blocks.first_row(); row < blocks.end_row(); ++row)
                lowest = simd::min(lowest, load_lanes(nodes_.get(row).expect(kInside)->whole));
            auto nodes = nodes_.get_mut(first_group_row_ + group / kLaneCount).expect(kInside);
            const auto lane = lane_of_(group);
            nodes->whole.set(lane, ::fixy::max(nodes->whole.at(lane), simd::reduce_min(lowest)));
            return has_raised;
        }

        // Covers a life that is longer than its first block: calls on_ops with a block and the ops of it
        // for an end of the life that does not fill its block, on_blocks with blocks of one group, and
        // on_groups with the groups between.  With no level of the groups, on_blocks gets all blocks.
        template <class OnOps, class OnBlocks, class OnGroups>
        CRUCIBLE_INLINE void visit_long_(OpLife life, OnOps const& on_ops, OnBlocks const& on_blocks,
                                         OnGroups const& on_groups) const noexcept {
            uint32_t first = life.birth / kFanOut;
            uint32_t end = life.death / kFanOut + 1;
            if (life.birth % kFanOut != 0) {
                on_ops(first, Range{.first = life.birth % kFanOut, .last = kFanOut - 1});
                ++first;
            }
            if (life.death % kFanOut != kFanOut - 1) {
                on_ops(end - 1, Range{.first = 0, .last = life.death % kFanOut});
                --end;
            }
            if (first == end) return;
            const uint32_t first_group = first / kFanOut;
            const uint32_t last_group = (end - 1) / kFanOut;
            if (!has_groups_ || first_group == last_group) {
                on_blocks(Range{.first = first, .last = end - 1});
                return;
            }
            on_blocks(Range{.first = first, .last = children_of_(first_group).last});
            on_blocks(Range{.first = children_of_(last_group).first, .last = end - 1});
            if (last_group - first_group > 1) on_groups(Range{.first = first_group + 1, .last = last_group - 1});
        }

        // Most lives lie in one block, so each door asks for that first.
        [[nodiscard]] static constexpr bool is_in_one_block_(OpLife life) noexcept {
            return life.birth / kFanOut == life.death / kFanOut;
        }
        [[nodiscard]] static constexpr Range ops_in_block_(OpLife life) noexcept {
            return Range{.first = life.birth % kFanOut, .last = life.death % kFanOut};
        }

    public:
        Writer(BlockRun blocks, NodeRun nodes, uint32_t first_group_row, bool has_groups) noexcept
            : blocks_{std::move(blocks)},
              nodes_{std::move(nodes)},
              first_group_row_{first_group_row},
              has_groups_{has_groups} {}

        [[nodiscard]] bool has_groups() const noexcept { return has_groups_; }

        // The rows that each of the three doors below visits for the life, but for the blocks with a
        // hole.
        [[nodiscard]] uint32_t count_rows_over(OpLife life) const noexcept {
            const auto count_rows = [](Range range) noexcept { return range.end_row() - range.first_row(); };
            if (is_in_one_block_(life)) return count_rows(ops_in_block_(life));
            uint32_t rows = 0;
            visit_long_(
                life, [&rows, count_rows](uint32_t /*block*/, Range ops) noexcept { rows += count_rows(ops); },
                [&rows, count_rows](Range blocks) noexcept { rows += count_rows(blocks); },
                [&rows, count_rows](Range groups) noexcept { rows += count_rows(groups); });
            return rows;
        }

        // The highest top at an op of the life.  Complexity: O(log ops) rows of the levels.
        [[nodiscard]] CRUCIBLE_INLINE uint32_t highest_over(OpLife life) const noexcept {
            if (is_in_one_block_(life)) return highest_in_(life.birth / kFanOut, ops_in_block_(life));
            return highest_over_long_(life);
        }

        // Raises the top to end at each op of the life whose top is at least start, but for the ops
        // of some blocks with a hole (the head of this file).  Complexity: O(log ops) rows of the
        // levels, and kMostSplits blocks of ops at most.
        CRUCIBLE_INLINE void raise_from(OpLife life, uint32_t start, uint32_t end) noexcept {
            if (is_in_one_block_(life)) {
                raise_in_(life.birth / kFanOut, ops_in_block_(life), start, end);
            } else {
                raise_from_long_(life, start, end);
            }
        }

        // Raises the top to end at each op of the life where it is lower, and gives the highest
        // top of the life before.  Complexity: O(log ops) rows of the levels.
        CRUCIBLE_INLINE uint32_t cover(OpLife life, uint32_t end) noexcept {
            if (is_in_one_block_(life)) return cover_in_(life.birth / kFanOut, ops_in_block_(life), end);
            return cover_long_(life, end);
        }

    private:
        // The doors for a life of more than one block.  They stay out of line, so the loops of the
        // packing and of the proof keep the short form of a life in one block.
        [[nodiscard, gnu::noinline]] uint32_t highest_over_long_(OpLife life) const noexcept {
            uint32_t highest = 0;
            visit_long_(
                life,
                [this, &highest](uint32_t block, Range ops) noexcept {
                    highest = ::fixy::max(highest, highest_in_(block, ops));
                },
                [this, &highest](Range blocks) noexcept {
                    highest = ::fixy::max(highest, highest_of_(0, blocks, whole_of_group_(blocks.first / kFanOut)));
                },
                [this, &highest](Range groups) noexcept {
                    highest = ::fixy::max(highest, highest_of_(first_group_row_, groups, 0));
                });
            return highest;
        }

        [[gnu::noinline]] void raise_from_long_(OpLife life, uint32_t start, uint32_t end) noexcept {
            if (!has_groups_ && needs_groups_(life)) begin_groups_();
            uint32_t splits_left = kMostSplits;
            visit_long_(
                life, [this, start, end](uint32_t block, Range ops) noexcept { raise_in_(block, ops, start, end); },
                [this, start, end, &splits_left](Range blocks) noexcept {
                    static_cast<void>(raise_blocks_(blocks, start, end, splits_left));
                },
                [this, start, end, &splits_left](Range groups) noexcept {
                    static_cast<void>(raise_nodes_(first_group_row_, groups, 0, start, end,
                                                   [this, start, end, &splits_left](uint32_t group) noexcept {
                                                       return split_group_(group, start, end, splits_left);
                                                   }));
                });
        }

        [[nodiscard, gnu::noinline]] uint32_t cover_long_(OpLife life, uint32_t end) noexcept {
            if (!has_groups_ && needs_groups_(life)) begin_groups_();
            uint32_t highest = 0;
            visit_long_(
                life,
                [this, end, &highest](uint32_t block, Range ops) noexcept {
                    highest = ::fixy::max(highest, cover_in_(block, ops, end));
                },
                [this, end, &highest](Range blocks) noexcept {
                    const uint32_t group = blocks.first / kFanOut;
                    highest = ::fixy::max(highest, cover_nodes_(0, blocks, whole_of_group_(group), end));
                    raise_highest_of_group_(group, end);
                },
                [this, end, &highest](Range groups) noexcept {
                    highest = ::fixy::max(highest, cover_nodes_(first_group_row_, groups, 0, end));
                });
            return highest;
        }
    };

public:
    // The tops of num_ops ops, each at zero.  num_ops is from 1 to kMaxPlanOps.  When the heap
    // refuses them, the note holds the reason, and no caller reads the tops.  Complexity: O(ops).
    OpTops(::foundation::effects::Alloc alloc, uint32_t num_ops, ::fixy::TakeNote& note) noexcept;

    // Calls body with a writer of the tops, whose doors are highest_over(life),
    // raise_from(life, start, end) and cover(life, end).
    template <class Body>
    void with_writer(Body const& body) noexcept {
        blocks_ = ::fixy::with_mut(std::move(blocks_), [&nodes = nodes_, first_group_row = first_group_row_,
                                                        &has_groups = has_groups_, &body](auto block_run) noexcept {
            nodes = ::fixy::with_mut(
                std::move(nodes), [&block_run, first_group_row, &has_groups, &body](auto node_run) noexcept {
                    Writer writer{std::move(block_run), std::move(node_run), first_group_row, has_groups};
                    body(writer);
                    has_groups = writer.has_groups();
                });
        });
    }

    // Takes each top back.  Complexity: O(ops).
    void clear() noexcept;
};

// True when no two slots of the ids with overlapping lives share a unit of the pool.  The
// ids stand in the order of the offsets, and tops holds no top.  A caller can give the ids
// in windows, one after the other, with the tops of the windows before.
//
// Take two such slots.  The one that comes later meets the end of the earlier one in the
// highest top over its life, because the lives have an op in common.  So its offset is at
// least that end when the test holds.  An offset that is no multiple of a unit counts from
// the unit that holds it, because the pool allocator serves no such offset.  A slot that
// ends past the largest pool is no slot of a pool, and the test fails.  Complexity:
// O(n * log ops).
[[nodiscard]] bool are_lives_apart(::fixy::View<TensorSlot const> slots, ::fixy::View<uint32_t const> ids_by_offset,
                                   OpTops& tops) noexcept;

}  // namespace crucible::plan_lives
