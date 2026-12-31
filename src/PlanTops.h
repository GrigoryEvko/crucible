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
// The tops stand in one flat row, one word for each op.  For each 64 ops, a range holds
// the highest top, and one top that counts for all its ops.  A life reads and writes the
// words of its first and of its last block, and only the ranges between them.  So a short
// life touches some vectors, and a life of 2^18 ops touches 4,096 ranges.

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

class OpTops {
    static constexpr uint32_t kBlockOps = 64;
    static constexpr ::fixy::Fmt<> kInside{"each op of a life is an op of the plan"};

    // The tops of 64 ops.
    struct alignas(64) OpBlock {
        ::fixy::FixedArray<LaneRow, kBlockOps / kLaneCount> rows{};
    };

    // The range of a block: the highest top at its ops, and a top that each of its ops has.
    struct BlockRange {
        uint32_t highest = 0;
        uint32_t whole = 0;
    };

    // The frame of with_writer takes each of the two arrays and gives it back.
    ::fixy::HeapArray<OpBlock, ::fixy::HandedOn> blocks_;
    ::fixy::HeapArray<BlockRange, ::fixy::HandedOn> ranges_;

    // The two arrays in a frame.
    template <class BlockRun, class RangeRun>
    class Writer {
        BlockRun blocks_;
        RangeRun ranges_;

        // The highest top at the ops first to last of a block, as places in the block.
        [[nodiscard]] uint32_t highest_in_(uint32_t block, uint32_t first, uint32_t last) const noexcept {
            namespace simd = ::foundation::simd;
            const auto ops = blocks_.get(block).expect(kInside);
            Lanes highest{ranges_.get(block).expect(kInside)->whole};
            const uint32_t first_row = first / kLaneCount;
            Lanes places = simd::iota_v<Lanes>() + Lanes{first_row * kLaneCount};
            for (LaneRow const& row :
                 ops->rows.view().window(first_row, last / kLaneCount - first_row + 1).expect(kInside)) {
                const auto is_inside = (places >= Lanes{first}) & (places <= Lanes{last});
                highest = simd::max(highest, simd::select(is_inside, load_lanes(row), Lanes{0U}));
                places = places + Lanes{kLaneCount};
            }
            return simd::scan_max(highest)[::fixy::index<kLaneCount - 1>()];
        }

        // Raises the tops of the ops first to last of a block, as raise_from does.
        void raise_in_(uint32_t block, uint32_t first, uint32_t last, uint32_t start, uint32_t end) noexcept {
            namespace simd = ::foundation::simd;
            auto ops = blocks_.get_mut(block).expect(kInside);
            auto range = ranges_.get_mut(block).expect(kInside);
            const Lanes whole{range->whole};
            Lanes places = simd::iota_v<Lanes>() + Lanes{first / kLaneCount * kLaneCount};
            Lanes::mask_type has_raised{};
            for (uint32_t row = first / kLaneCount; row <= last / kLaneCount; ++row) {
                const auto position = ::fixy::Index<kBlockOps / kLaneCount>::check(row).expect(kInside);
                const Lanes tops = load_lanes(ops->rows.at(position));
                const auto is_raised =
                    (places >= Lanes{first}) & (places <= Lanes{last}) & (Lanes{start} <= simd::max(tops, whole));
                const Lanes given = simd::select(is_raised, Lanes{end}, Lanes{0U});
                ops->rows.set(position, row_of(simd::max(tops, given)));
                has_raised = has_raised | is_raised;
                places = places + Lanes{kLaneCount};
            }
            if (collect_lane_bits(has_raised) != 0) range->highest = ::fixy::max(range->highest, end);
        }

        // Raises each top of the ops first to last of a block to end, and gives the highest one
        // before.
        [[nodiscard]] uint32_t cover_in_(uint32_t block, uint32_t first, uint32_t last, uint32_t end) noexcept {
            namespace simd = ::foundation::simd;
            auto ops = blocks_.get_mut(block).expect(kInside);
            auto range = ranges_.get_mut(block).expect(kInside);
            Lanes highest{range->whole};
            Lanes places = simd::iota_v<Lanes>() + Lanes{first / kLaneCount * kLaneCount};
            for (uint32_t row = first / kLaneCount; row <= last / kLaneCount; ++row) {
                const auto position = ::fixy::Index<kBlockOps / kLaneCount>::check(row).expect(kInside);
                const Lanes tops = load_lanes(ops->rows.at(position));
                const auto is_inside = (places >= Lanes{first}) & (places <= Lanes{last});
                highest = simd::max(highest, simd::select(is_inside, tops, Lanes{0U}));
                ops->rows.set(position, row_of(simd::max(tops, simd::select(is_inside, Lanes{end}, Lanes{0U}))));
                places = places + Lanes{kLaneCount};
            }
            range->highest = ::fixy::max(range->highest, end);
            return simd::scan_max(highest)[::fixy::index<kLaneCount - 1>()];
        }

    public:
        Writer(BlockRun blocks, RangeRun ranges) noexcept : blocks_{std::move(blocks)}, ranges_{std::move(ranges)} {}

        // The highest top at an op of the life.  Complexity: O(ops of the life / 64).
        [[nodiscard]] uint32_t highest_over(OpLife life) const noexcept {
            const uint32_t first = life.birth / kBlockOps;
            const uint32_t last = life.death / kBlockOps;
            if (first == last) return highest_in_(first, life.birth % kBlockOps, life.death % kBlockOps);
            uint32_t highest = ::fixy::max(highest_in_(first, life.birth % kBlockOps, kBlockOps - 1),
                                           highest_in_(last, 0, life.death % kBlockOps));
            for (BlockRange const& range : ranges_.view().window(first + 1, last - first - 1).expect(kInside))
                highest = ::fixy::max(highest, range.highest);
            return highest;
        }

        // Raises the top to end at each op of the life whose top is at least start.  Between
        // the first and the last block of the life, it raises a block when the top that all
        // its ops have is at least start.  Thus a top can stay lower than the units that are
        // taken, and a search from it takes some steps more.  Complexity: O(ops of the
        // life / 64).
        void raise_from(OpLife life, uint32_t start, uint32_t end) noexcept {
            const uint32_t first = life.birth / kBlockOps;
            const uint32_t last = life.death / kBlockOps;
            if (first == last) {
                raise_in_(first, life.birth % kBlockOps, life.death % kBlockOps, start, end);
                return;
            }
            raise_in_(first, life.birth % kBlockOps, kBlockOps - 1, start, end);
            raise_in_(last, 0, life.death % kBlockOps, start, end);
            ranges_ = ::fixy::reborrow(std::move(ranges_), [first, last, start, end](auto run) noexcept {
                auto between = ::fixy::take_window(std::move(run), first + 1, last - first - 1).expect(kInside);
                for (BlockRange& range : between) {
                    const uint32_t given = start <= range.whole ? end : 0;
                    range.whole = ::fixy::max(range.whole, given);
                    range.highest = ::fixy::max(range.highest, given);
                }
            });
        }

        // Raises the top to end at each op of the life where it is lower, and gives the highest
        // top of the life before.  Complexity: O(ops of the life / 64).
        uint32_t cover(OpLife life, uint32_t end) noexcept {
            const uint32_t first = life.birth / kBlockOps;
            const uint32_t last = life.death / kBlockOps;
            if (first == last) return cover_in_(first, life.birth % kBlockOps, life.death % kBlockOps, end);
            uint32_t highest = ::fixy::max(cover_in_(first, life.birth % kBlockOps, kBlockOps - 1, end),
                                           cover_in_(last, 0, life.death % kBlockOps, end));
            ranges_ = ::fixy::reborrow(std::move(ranges_), [first, last, end, &highest](auto run) noexcept {
                auto between = ::fixy::take_window(std::move(run), first + 1, last - first - 1).expect(kInside);
                for (BlockRange& range : between) {
                    highest = ::fixy::max(highest, range.highest);
                    range.whole = ::fixy::max(range.whole, end);
                    range.highest = ::fixy::max(range.highest, end);
                }
            });
            return highest;
        }
    };

public:
    // The tops of num_ops ops, each at zero.  num_ops is from 1 to kMaxPlanOps.
    // Complexity: O(ops).
    OpTops(::foundation::effects::Alloc alloc, uint32_t num_ops) noexcept;

    // Calls body with a writer of the tops, whose doors are highest_over(life),
    // raise_from(life, start, end) and cover(life, end).
    template <class Body>
    void with_writer(Body const& body) noexcept {
        blocks_ = ::fixy::with_mut(std::move(blocks_), [&ranges = ranges_, &body](auto block_run) noexcept {
            ranges = ::fixy::with_mut(std::move(ranges), [&block_run, &body](auto range_run) noexcept {
                Writer writer{std::move(block_run), std::move(range_run)};
                body(writer);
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
// O(n * ops / 64).
[[nodiscard]] bool are_lives_apart(::fixy::View<TensorSlot const> slots, ::fixy::View<uint32_t const> ids_by_offset,
                                   OpTops& tops) noexcept;

}  // namespace crucible::plan_lives
