// The tops of a memory plan (src/PlanTops.h) beside one word for each op.
//
// The plain form keeps the exact top of each op, and each door walks over all ops of the life.
// The tops hold the same number for each op, but for a raise that would split more than
// OpTops::kMostSplits blocks.  A plan of at most that count of blocks never does.  In a larger plan,
// a top of the search can stay lower than the plain one, and it is never higher.
//
// Two tests bound the work of a search with no clock:
//   - The rows that a life visits are at most OpTops::kMostRows, also over the largest plan
//   - Many slots stand on each other beside a hole that no slot fills.  Then each of them begins its
//     search at the end of the slot before, so it reads none of the slots below

#include "../src/PlanTops.h"
#include "foundation/philox_stream.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::plan_lives::kMaxPlanOps;
using crucible::plan_lives::OpLife;
using crucible::plan_lives::OpTops;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

constexpr uint32_t kBlockOps = OpTops::kFanOut;
constexpr uint32_t kGroupOps = OpTops::kFanOut * OpTops::kFanOut;

// One word for each op.  Complexity: O(ops of the life) for each door.
class PlainTops {
public:
    explicit PlainTops(uint32_t num_ops) noexcept
        : tops_{::fixy::mint_heap_array(kAlloc, ::fixy::HeapCount<uint32_t>::of_width(num_ops), uint32_t{0})} {}

    [[nodiscard]] uint32_t highest_over(OpLife life) const noexcept {
        uint32_t highest = 0;
        for (uint32_t const top : tops_.view().window(life.birth, count_ops(life)).expect(kInside))
            highest = ::fixy::max(highest, top);
        return highest;
    }

    void raise_from(OpLife life, uint32_t start, uint32_t end) noexcept {
        for (uint32_t op = life.birth; op <= life.death; ++op)
            tops_.update(op, [start, end](uint32_t& top) noexcept {
                if (top >= start) top = ::fixy::max(top, end);
            });
    }

private:
    static constexpr ::fixy::Fmt<> kInside{"a life of the test is in its plan"};
    [[nodiscard]] static constexpr std::size_t count_ops(OpLife life) noexcept {
        return std::size_t{life.death} - life.birth + 1;
    }

    ::fixy::HeapArray<uint32_t> tops_;
};

// An op at a border of a block or of a group, one before it or one behind it, or any op.
[[nodiscard]] uint32_t draw_op(::crucible::test::PhiloxStream& stream, uint32_t num_ops) noexcept {
    const uint32_t kind = stream.next_word() % 4;
    if (kind >= 2) return stream.next_word() % num_ops;
    const uint32_t width = kind == 0 ? kBlockOps : kGroupOps;
    const uint32_t border = width * (stream.next_word() % (num_ops / width + 1));
    return ::fixy::min(num_ops - 1, border + stream.next_word() % 3 - ::fixy::min(border, uint32_t{1}));
}

// A life between two such ops, or a short one.
[[nodiscard]] OpLife draw_life(::crucible::test::PhiloxStream& stream, uint32_t num_ops) noexcept {
    const uint32_t first = draw_op(stream, num_ops);
    const uint32_t second = stream.next_word() % 3 == 0 ? ::fixy::min(num_ops - 1, first + stream.next_word() % 20)
                                                        : draw_op(stream, num_ops);
    return OpLife{.birth = ::fixy::min(first, second), .death = ::fixy::max(first, second)};
}

// Plans around one block, one group and two groups, a plan with some groups, and the largest one.
constexpr ::fixy::FixedArray<uint32_t, 13> kPlanOps{1,
                                                    kBlockOps - 1,
                                                    kBlockOps,
                                                    kBlockOps + 1,
                                                    300,
                                                    kGroupOps - 1,
                                                    kGroupOps,
                                                    kGroupOps + 1,
                                                    2 * kGroupOps,
                                                    3 * kGroupOps,
                                                    3 * kGroupOps + 5,
                                                    40000,
                                                    kMaxPlanOps};

[[nodiscard]] OpTops take_tops(uint32_t num_ops) {
    ::fixy::TakeNote note{};
    OpTops tops{kAlloc, num_ops, note};
    CRUCIBLE_TEST_ASSERT(kTest, note.refusal().is_none());
    return tops;
}

// Slots at the highest top of their lives, and slots over a gap above it, as the search places them.
void test_raises_beside_the_plain_tops() {
    ::crucible::test::PhiloxStream stream{0x544F5031U};
    for (const uint32_t num_ops : kPlanOps) {
        const bool is_exact = num_ops <= OpTops::kMostSplits * kBlockOps;
        OpTops tops = take_tops(num_ops);
        PlainTops plain{num_ops};
        const uint32_t raises = num_ops > 100000 ? 300 : 1500;
        tops.with_writer([&stream, &plain, num_ops, is_exact, raises](auto& writer) noexcept {
            for (uint32_t raise = 0; raise < raises; ++raise) {
                const OpLife life = draw_life(stream, num_ops);
                const uint32_t top = writer.highest_over(life);
                const uint32_t start = top + (stream.next_word() % 4 == 0 ? 1 + stream.next_word() % 3 : 0);
                const uint32_t end = start + 1 + stream.next_word() % 5;
                CRUCIBLE_TEST_ASSERT(kTest,
                                     is_exact ? top == plain.highest_over(life) : top <= plain.highest_over(life));
                writer.raise_from(life, start, end);
                plain.raise_from(life, start, end);
                // At least one op had the top, so the slot raised it.
                if (start == top) CRUCIBLE_TEST_ASSERT(kTest, writer.highest_over(life) == end);
                const OpLife other = draw_life(stream, num_ops);
                const uint32_t other_top = writer.highest_over(other);
                CRUCIBLE_TEST_ASSERT(kTest, is_exact ? other_top == plain.highest_over(other)
                                                     : other_top <= plain.highest_over(other));
            }
        });
    }
    ::fixy::check::pass(kTest, "  test_raises_beside_the_plain_tops: PASSED\n");
}

// The door of the proof gives the exact highest top in each plan.
void test_covers_beside_the_plain_tops() {
    ::crucible::test::PhiloxStream stream{0x544F5032U};
    for (const uint32_t num_ops : kPlanOps) {
        OpTops tops = take_tops(num_ops);
        PlainTops plain{num_ops};
        const uint32_t covers = num_ops > 100000 ? 300 : 1500;
        tops.with_writer([&stream, &plain, num_ops, covers](auto& writer) noexcept {
            for (uint32_t cover = 0; cover < covers; ++cover) {
                const OpLife life = draw_life(stream, num_ops);
                const uint32_t end = 1 + stream.next_word() % (cover + 10);
                CRUCIBLE_TEST_ASSERT(kTest, writer.cover(life, end) == plain.highest_over(life));
                plain.raise_from(life, 0, end);
                const OpLife other = draw_life(stream, num_ops);
                CRUCIBLE_TEST_ASSERT(kTest, writer.highest_over(other) == plain.highest_over(other));
            }
        });
        // The tops of the next use begin at zero again.
        tops.clear();
        tops.with_writer([num_ops](auto& writer) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, writer.highest_over(OpLife{.birth = 0, .death = num_ops - 1}) == 0);
        });
    }
    ::fixy::check::pass(kTest, "  test_covers_beside_the_plain_tops: PASSED\n");
}

// Two units stand at some ops in the middle of a plan, and then each slot lives at all ops.  No slot
// can fill the hole below the second one, so the top of most ops stays at zero.
void test_a_stack_over_a_hole() {
    for (const uint32_t num_ops :
         ::fixy::FixedArray<uint32_t, 5>{3 * kBlockOps, 300, kGroupOps, 5 * kGroupOps, kMaxPlanOps}) {
        OpTops tops = take_tops(num_ops);
        tops.with_writer([num_ops](auto& writer) noexcept {
            const uint32_t middle = num_ops / 2 / kBlockOps * kBlockOps;
            writer.raise_from(OpLife{.birth = middle + 6, .death = middle + 50}, 0, 2);
            const OpLife whole{.birth = 0, .death = num_ops - 1};
            for (uint32_t below = 0; below < 500; ++below) {
                CRUCIBLE_TEST_ASSERT(kTest, writer.highest_over(whole) == 2 + below);
                writer.raise_from(whole, 2 + below, 3 + below);
            }
            CRUCIBLE_TEST_ASSERT(kTest, writer.highest_over(OpLife{.birth = 0, .death = 3}) == 0);
        });
    }
    ::fixy::check::pass(kTest, "  test_a_stack_over_a_hole: PASSED\n");
}

// The rows that a life visits.
void test_rows_of_a_life() {
    ::crucible::test::PhiloxStream stream{0x544F5033U};
    static_assert(OpTops::kMostRows <= 40);
    OpTops tops = take_tops(kMaxPlanOps);
    tops.with_writer([&stream](auto& writer) noexcept {
        const OpLife whole{.birth = 1, .death = kMaxPlanOps - 2};
        writer.raise_from(whole, 0, 1);
        CRUCIBLE_TEST_ASSERT(kTest, writer.count_rows_over(whole) == OpTops::kMostRows);
        for (uint32_t life = 0; life < 20000; ++life)
            CRUCIBLE_TEST_ASSERT(kTest, writer.count_rows_over(draw_life(stream, kMaxPlanOps)) <= OpTops::kMostRows);
        CRUCIBLE_TEST_ASSERT(kTest, writer.count_rows_over(OpLife{.birth = 70, .death = 71}) == 1);
    });
    ::fixy::check::pass(kTest, "  test_rows_of_a_life: PASSED\n");
}

}  // namespace

int main() {
    test_raises_beside_the_plain_tops();
    test_covers_beside_the_plain_tops();
    test_a_stack_over_a_hole();
    test_rows_of_a_life();
    ::fixy::check::pass(kTest, "test_plan_tops: all tests passed\n");
    return 0;
}
