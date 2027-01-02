// The packing of a memory plan beside its plain form, slot by slot (test/plain_plan.h).
//
// The shapes of the sets are the ones where the parts of the search work in different ways
// (src/PlanCells.h):
//   - one size or many sizes, and few slots or many that live together
//   - lives at each limit of a cell: the cells of the first level take the length of the
//     longest life, so a limit is also a change of the form of the search
//   - plans at each limit of the choice of one cell for all slots
//   - many slots at one birth
//   - far slots alone, and far slots among slots of the cells
//   - slots that take no byte of the pool among the others
// The counts stand around one block of a list, two blocks, one cell and one round.

#include "foundation/philox_stream.h"
#include "plain_plan.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::OpIndex;
using crucible::SlotId;
using crucible::TensorSlot;
using crucible::test::kPlanRoundSlots;
using ::foundation::effects::Alloc;

using Slots = ::fixy::HeapArray<TensorSlot>;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The slots of a large set.  The packing of a large set costs many times more under a sanitizer.  Sets of 1500 slots
// still split the blocks of the list of the far slots.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr uint32_t kManySlots = 1500;
constexpr bool has_each_round_set = false;
#else
constexpr uint32_t kManySlots = 3000;
constexpr bool has_each_round_set = true;
#endif

// How the slots of a set live.  Slot n is born at op n, but for the last three shapes.
enum class Lives : uint8_t {
    // Each slot lives until the next op.
    chain,
    // Two of three slots of the first half live until the mirrored op, as the results of
    // a forward pass live until the backward pass.
    mirrored,
    // A third of the slots of the first half live until the mirrored op, and each other
    // slot lives for at most six ops.
    model,
    // Each life has at most `longest` ops after its birth, and one of eight has them all.
    bounded,
    // Each life has at least `longest` ops after its birth.
    far,
    // Births at random ops.  One of eight slots can live over the whole set.
    random,
    // Each slot is born at the first op, with at most `longest` ops after it.
    one_birth,
};

enum class Sizes : uint8_t {
    one,
    many,
    // Twelve powers of two.
    powers,
};

// The slots of a set that take no byte of the pool.
enum class Unpacked : uint8_t {
    none,
    // One of eight slots is external, and one of eight has no byte.
    some,
};

struct Shape {
    Lives lives = Lives::chain;
    Sizes sizes = Sizes::one;
    Unpacked unpacked = Unpacked::none;
    uint32_t longest = 0;
};

// The offset that an external slot holds before the plan.
constexpr uint64_t kExternalOffset = 77;

[[nodiscard]] uint64_t draw_bytes(::crucible::test::PhiloxStream& stream, Sizes sizes) noexcept {
    switch (sizes) {
        case Sizes::one:
            return 4096;
        case Sizes::powers:
            return uint64_t{256} << (stream.next_word() % 12);
        case Sizes::many:
        default:
            break;
    }
    const bool is_large = stream.next_word() % 4 == 0;
    return 1 + uint64_t{stream.next_word() % (is_large ? uint32_t{1} << 20 : uint32_t{1} << 14)};
}

[[nodiscard]] uint32_t draw_length(::crucible::test::PhiloxStream& stream, uint32_t longest) noexcept {
    return stream.next_word() % 8 == 0 ? longest : stream.next_word() % (longest + 1);
}

[[nodiscard]] TensorSlot draw_slot(::crucible::test::PhiloxStream& stream, Shape shape, uint32_t id,
                                   uint32_t count) noexcept {
    uint32_t birth = id;
    uint32_t death = id + 1;
    const uint32_t mirrored = count - id;
    switch (shape.lives) {
        case Lives::mirrored:
            if (id < count / 2 && id % 3 != 0) death = mirrored;
            break;
        case Lives::model:
            death = id < count / 2 && stream.next_word() % 3 == 0 ? mirrored : id + stream.next_word() % 6;
            break;
        case Lives::bounded:
            death = birth + draw_length(stream, shape.longest);
            break;
        case Lives::far:
            death = birth + shape.longest + stream.next_word() % count;
            break;
        case Lives::random:
            birth = stream.next_word() % count;
            death = birth + stream.next_word() % (stream.next_word() % 8 == 0 ? count : 16);
            break;
        case Lives::one_birth:
            birth = 0;
            death = draw_length(stream, shape.longest);
            break;
        case Lives::chain:
        default:
            break;
    }
    TensorSlot slot{};
    slot.nbytes = draw_bytes(stream, shape.sizes);
    slot.birth_op = OpIndex{birth};
    slot.death_op = OpIndex{death};
    slot.slot_id = SlotId{id};
    if (shape.unpacked == Unpacked::some) {
        const uint32_t kind = stream.next_word() % 8;
        slot.is_external = kind == 0;
        if (slot.is_external) slot.offset_bytes = kExternalOffset;
        if (kind == 1) slot.nbytes = 0;
    }
    return slot;
}

void expect_the_plain_plan(::crucible::test::PhiloxStream& stream, Shape shape, uint32_t count) {
    const auto draw_all = [&stream, shape, count](auto& lease) noexcept {
        for (uint32_t id = 0; id < count; ++id)
            lease.put(draw_slot(stream, shape, id, count));
    };
    const Slots slots =
        ::fixy::mint_heap_array_written<TensorSlot>(kAlloc, ::fixy::HeapCount<TensorSlot>::of_width(count), draw_all);
    ::crucible::test::expect_the_plain_plan(kTest, kAlloc, slots.view());
}

constexpr ::fixy::FixedArray<Shape, 9> kShapes{
    Shape{.lives = Lives::chain, .sizes = Sizes::one},
    Shape{.lives = Lives::chain, .sizes = Sizes::many},
    Shape{.lives = Lives::mirrored, .sizes = Sizes::one},
    Shape{.lives = Lives::mirrored, .sizes = Sizes::many},
    Shape{.lives = Lives::random, .sizes = Sizes::one},
    Shape{.lives = Lives::random, .sizes = Sizes::many},
    Shape{.lives = Lives::model, .sizes = Sizes::powers},
    Shape{.lives = Lives::random, .sizes = Sizes::powers},
    Shape{.lives = Lives::random, .sizes = Sizes::many, .unpacked = Unpacked::some},
};

// Counts around one block and two blocks, and counts with some splits.  The counts of 255 and
// 256 stand at the change of the sort of the ids (stable_sort_radix_count).
constexpr ::fixy::FixedArray<uint32_t, 14> kBlockCounts{1, 2, 63, 64, 65, 66, 127, 128, 129, 193, 255, 256, 500, 1500};

void test_shapes_around_a_block() {
    ::crucible::test::PhiloxStream stream{0x504C4231U};
    for (const Shape shape : kShapes) {
        for (const uint32_t count : kBlockCounts)
            expect_the_plain_plan(stream, shape, count);
    }
    ::fixy::check::pass(kTest, "  test_shapes_around_a_block: PASSED\n");
}

// Many random sets of some blocks, so the inserts meet each case of a full block.
void test_many_random_sets() {
    ::crucible::test::PhiloxStream stream{0x504C4232U};
    for (uint32_t round = 0; round < 72; ++round) {
        const Shape shape = kShapes.at(::fixy::Index<9>::check(round % 9).expect("a shape of the test"));
        expect_the_plain_plan(stream, shape, 1 + stream.next_word() % 700);
    }
    ::fixy::check::pass(kTest, "  test_many_random_sets: PASSED\n");
}

// The longest life at, below and above the ops of a cell of each form of the first level, and
// of a cell of the second level.
void test_lives_around_a_cell() {
    ::crucible::test::PhiloxStream stream{0x504C4234U};
    constexpr ::fixy::FixedArray<uint32_t, 5> kCellOps{16, 32, 64, 128, 2048};
    for (const uint32_t ops : kCellOps) {
        for (const uint32_t longest : ::fixy::FixedArray<uint32_t, 3>{ops - 2, ops - 1, ops}) {
            const Shape many{.lives = Lives::bounded, .sizes = Sizes::many, .longest = longest};
            const Shape one{.lives = Lives::bounded, .sizes = Sizes::one, .longest = longest};
            expect_the_plain_plan(stream, many, 300);
            expect_the_plain_plan(stream, one, 300);
            expect_the_plain_plan(stream, many, kManySlots);
        }
    }
    ::fixy::check::pass(kTest, "  test_lives_around_a_cell: PASSED\n");
}

// Many slots at one birth: one cell holds them all, or two cells share them, or the list of the
// far slots takes some of them.
void test_many_slots_at_one_birth() {
    ::crucible::test::PhiloxStream stream{0x504C4235U};
    for (const uint32_t longest : ::fixy::FixedArray<uint32_t, 3>{8, 1000, 3000}) {
        for (const Sizes sizes : ::fixy::FixedArray<Sizes, 2>{Sizes::one, Sizes::many})
            expect_the_plain_plan(stream, Shape{.lives = Lives::one_birth, .sizes = sizes, .longest = longest},
                                  kManySlots);
    }
    ::fixy::check::pass(kTest, "  test_many_slots_at_one_birth: PASSED\n");
}

// Plans around the count of ops up to which one cell holds a plan of long and short lives, and
// around the ops of a cell of the second level, where one cell holds a plan of long lives.
void test_plans_around_one_cell() {
    ::crucible::test::PhiloxStream stream{0x504C4237U};
    constexpr ::fixy::FixedArray<uint32_t, 6> kCounts{511, 512, 513, 639, 640, 641};
    for (const uint32_t count : kCounts) {
        expect_the_plain_plan(stream, Shape{.lives = Lives::model, .sizes = Sizes::many}, count);
        expect_the_plain_plan(stream, Shape{.lives = Lives::random, .sizes = Sizes::many}, count);
    }
    for (const uint32_t count : ::fixy::FixedArray<uint32_t, 3>{1700, 1850, 2100}) {
        expect_the_plain_plan(stream, Shape{.lives = Lives::far, .sizes = Sizes::many, .longest = 128}, count / 2);
        expect_the_plain_plan(stream, Shape{.lives = Lives::bounded, .sizes = Sizes::many, .longest = 300}, count);
    }
    ::fixy::check::pass(kTest, "  test_plans_around_one_cell: PASSED\n");
}

// Far slots alone, and far slots among slots of both levels of the cells, in one round.  Then the
// list of the far slots and the list of the other slots both split their blocks.
void test_far_slots() {
    ::crucible::test::PhiloxStream stream{0x504C4236U};
    for (const Sizes sizes : ::fixy::FixedArray<Sizes, 3>{Sizes::one, Sizes::many, Sizes::powers}) {
        expect_the_plain_plan(stream, Shape{.lives = Lives::far, .sizes = sizes, .longest = 2048}, 900);
        expect_the_plain_plan(stream, Shape{.lives = Lives::random, .sizes = sizes}, kManySlots);
        expect_the_plain_plan(stream, Shape{.lives = Lives::model, .sizes = sizes}, kManySlots);
        expect_the_plain_plan(stream, Shape{.lives = Lives::mirrored, .sizes = sizes}, kManySlots);
    }
    ::fixy::check::pass(kTest, "  test_far_slots: PASSED\n");
}

// Counts around one round.  A slot of the second round sees only the tops of the first one.  The set with one slot in the
// second round shows a round with no tops and a round of a wrong size, so a build with a sanitizer takes that set alone.
void test_shapes_around_a_round() {
    ::crucible::test::PhiloxStream stream{0x504C4233U};
    expect_the_plain_plan(stream, Shape{.lives = Lives::random, .sizes = Sizes::many}, kPlanRoundSlots + 1);
    if constexpr (has_each_round_set) {
        expect_the_plain_plan(stream, Shape{.lives = Lives::chain, .sizes = Sizes::one}, kPlanRoundSlots);
        expect_the_plain_plan(stream, Shape{.lives = Lives::model, .sizes = Sizes::powers}, kPlanRoundSlots + 1000);
        expect_the_plain_plan(stream, Shape{.lives = Lives::mirrored, .sizes = Sizes::one}, kPlanRoundSlots + 3000);
    }
    ::fixy::check::pass(kTest, "  test_shapes_around_a_round: PASSED\n");
}

}  // namespace

int main() {
    test_shapes_around_a_block();
    test_many_random_sets();
    test_lives_around_a_cell();
    test_many_slots_at_one_birth();
    test_plans_around_one_cell();
    test_far_slots();
    test_shapes_around_a_round();
    ::fixy::check::pass(kTest, "test_plan_blocks: all tests passed\n");
    return 0;
}
