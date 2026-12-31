// The packing of a memory plan and the judgments of a plan (crucible/PlanLoad.h).
//
// The two slot sets of models are the internal slots of recorded training
// steps: a net of two linear layers, and a convolution net.  The convolution net
// needs the longer life in the order of the packing: with ties of the size
// broken by the birth, its pool stands 2.2 % above its load.

#include "foundation/philox_stream.h"
#include "plan_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/PlanLoad.h>
#include <crucible/PoolAllocator.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>

namespace {

using crucible::MemoryPlan;
using crucible::OpIndex;
using crucible::PlanFault;
using crucible::PlanFit;
using crucible::PoolAllocator;
using crucible::SlotId;
using crucible::TensorSlot;
using ::foundation::effects::Alloc;

// One internal slot: the op of its birth, the op of its death, and its bytes.
struct SlotRow {
    uint32_t birth = 0;
    uint32_t death = 0;
    uint64_t nbytes = 0;
};

using Slots = ::fixy::HeapArray<TensorSlot>;

constexpr ::fixy::FixedArray<SlotRow, 26> kLinearNet{
    SlotRow{5, 11, 16384},    SlotRow{10, 144, 16384},  SlotRow{17, 23, 16384}, SlotRow{22, 119, 16384},
    SlotRow{29, 35, 16384},   SlotRow{34, 94, 16384},   SlotRow{41, 69, 1280},  SlotRow{47, 63, 1280},
    SlotRow{48, 58, 1280},    SlotRow{52, 55, 4},       SlotRow{60, 69, 4},     SlotRow{64, 87, 1280},
    SlotRow{73, 94, 16384},   SlotRow{80, 168, 5120},   SlotRow{86, 169, 40},   SlotRow{94, 112, 16384},
    SlotRow{98, 119, 16384},  SlotRow{105, 166, 65536}, SlotRow{111, 167, 512}, SlotRow{119, 137, 16384},
    SlotRow{123, 144, 16384}, SlotRow{130, 164, 65536}, SlotRow{136, 165, 512}, SlotRow{144, 155, 16384},
    SlotRow{148, 162, 65536}, SlotRow{154, 163, 512},
};

// The slots of the convolution net with at least 32,768 bytes, and the small
// slots with a long life.  The rest are small slots that live for some ops.
constexpr ::fixy::FixedArray<SlotRow, 118> kConvolutionNet{
    SlotRow{1, 664, 1048576},   SlotRow{9, 654, 1048576},   SlotRow{18, 30, 1048576},   SlotRow{20, 654, 128},
    SlotRow{29, 647, 1048576},  SlotRow{32, 635, 1048576},  SlotRow{41, 63, 1048576},   SlotRow{43, 635, 128},
    SlotRow{57, 63, 1048576},   SlotRow{63, 65, 1048576},   SlotRow{64, 612, 1048576},  SlotRow{67, 594, 524288},
    SlotRow{76, 88, 524288},    SlotRow{78, 594, 256},      SlotRow{87, 587, 524288},   SlotRow{90, 575, 524288},
    SlotRow{99, 118, 524288},   SlotRow{101, 575, 256},     SlotRow{111, 118, 524288},  SlotRow{118, 120, 524288},
    SlotRow{119, 554, 524288},  SlotRow{122, 541, 524288},  SlotRow{131, 143, 524288},  SlotRow{133, 541, 256},
    SlotRow{142, 534, 524288},  SlotRow{145, 522, 524288},  SlotRow{154, 176, 524288},  SlotRow{156, 522, 256},
    SlotRow{170, 176, 524288},  SlotRow{176, 178, 524288},  SlotRow{177, 499, 524288},  SlotRow{180, 481, 262144},
    SlotRow{189, 201, 262144},  SlotRow{191, 481, 512},     SlotRow{200, 474, 262144},  SlotRow{203, 462, 262144},
    SlotRow{212, 231, 262144},  SlotRow{214, 462, 512},     SlotRow{224, 231, 262144},  SlotRow{231, 233, 262144},
    SlotRow{232, 441, 262144},  SlotRow{235, 428, 262144},  SlotRow{244, 256, 262144},  SlotRow{246, 428, 512},
    SlotRow{255, 421, 262144},  SlotRow{258, 409, 262144},  SlotRow{267, 289, 262144},  SlotRow{269, 409, 512},
    SlotRow{283, 289, 262144},  SlotRow{289, 291, 262144},  SlotRow{290, 386, 262144},  SlotRow{292, 364, 4096},
    SlotRow{355, 385, 4096},    SlotRow{362, 713, 5120},    SlotRow{384, 386, 262144},  SlotRow{386, 409, 262144},
    SlotRow{391, 441, 262144},  SlotRow{395, 712, 65536},   SlotRow{403, 404, 262144},  SlotRow{405, 710, 512},
    SlotRow{407, 419, 262144},  SlotRow{413, 421, 262144},  SlotRow{416, 709, 589824},  SlotRow{421, 428, 262144},
    SlotRow{422, 423, 262144},  SlotRow{424, 707, 512},     SlotRow{426, 438, 262144},  SlotRow{432, 439, 262144},
    SlotRow{435, 706, 589824},  SlotRow{441, 462, 262144},  SlotRow{443, 449, 524288},  SlotRow{445, 499, 524288},
    SlotRow{451, 705, 32768},   SlotRow{456, 457, 262144},  SlotRow{458, 703, 512},     SlotRow{460, 472, 262144},
    SlotRow{466, 474, 262144},  SlotRow{469, 702, 589824},  SlotRow{474, 481, 262144},  SlotRow{475, 476, 262144},
    SlotRow{479, 496, 262144},  SlotRow{485, 491, 524288},  SlotRow{487, 497, 524288},  SlotRow{493, 699, 294912},
    SlotRow{499, 522, 524288},  SlotRow{504, 554, 524288},  SlotRow{516, 517, 524288},  SlotRow{520, 532, 524288},
    SlotRow{526, 534, 524288},  SlotRow{529, 695, 147456},  SlotRow{534, 541, 524288},  SlotRow{535, 536, 524288},
    SlotRow{539, 551, 524288},  SlotRow{545, 552, 524288},  SlotRow{548, 692, 147456},  SlotRow{554, 575, 524288},
    SlotRow{556, 562, 1048576}, SlotRow{558, 612, 1048576}, SlotRow{569, 570, 524288},  SlotRow{573, 585, 524288},
    SlotRow{579, 587, 524288},  SlotRow{582, 688, 147456},  SlotRow{587, 594, 524288},  SlotRow{588, 589, 524288},
    SlotRow{592, 609, 524288},  SlotRow{598, 604, 1048576}, SlotRow{600, 610, 1048576}, SlotRow{606, 685, 73728},
    SlotRow{612, 635, 1048576}, SlotRow{617, 673, 1048576}, SlotRow{629, 630, 1048576}, SlotRow{633, 645, 1048576},
    SlotRow{639, 647, 1048576}, SlotRow{642, 681, 36864},   SlotRow{647, 654, 1048576}, SlotRow{648, 649, 1048576},
    SlotRow{652, 664, 1048576}, SlotRow{658, 665, 1048576},
};

[[nodiscard]] TensorSlot make_slot(uint32_t id, SlotRow const& row) noexcept {
    TensorSlot slot{};
    slot.nbytes = row.nbytes;
    slot.birth_op = OpIndex{row.birth};
    slot.death_op = OpIndex{row.death};
    slot.slot_id = SlotId{id};
    return slot;
}

[[nodiscard]] Slots make_slots(Alloc alloc, ::fixy::View<SlotRow const> rows) noexcept {
    return ::fixy::mint_heap_array_written<TensorSlot>(
        alloc, ::fixy::HeapCount<TensorSlot>::expect_fits(rows.size(), "the sets of the test are small"),
        [rows](auto& slots) noexcept {
            uint32_t id = 0;
            for (SlotRow const& row : rows)
                slots.put(make_slot(id++, row));
        });
}

// Plans the slots in an arena of the call, and gives the plan to the body.
template <class Body>
void with_plan(::fixy::TestRunnerCtx const& test, ::fixy::View<TensorSlot const> slots, Body body) {
    auto source = ::foundation::effects::testing::test();
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{size_t{1} << 16});
    auto planned = crucible::test::plan_in_arena(source.alloc, arena, slots);
    CRUCIBLE_TEST_ASSERT(test, planned.is_ok());
    const crucible::DagRef<MemoryPlan> plan = std::move(planned).expect("the test above found the plan");
    // Each plan of the test passes the two judgments of the header.
    CRUCIBLE_TEST_ASSERT(test, crucible::check_plan_lives(source.alloc, plan->slots.view()).is_ok());
    body(*plan, crucible::measure_plan(source.alloc, *plan).expect("the pool of a plan is at least its load"));
}

// The load by its definition: for each op, the sum over all slots.  Complexity:
// O(slots * ops).
[[nodiscard]] uint64_t sum_load_naively(::fixy::View<TensorSlot const> slots, uint32_t num_ops) noexcept {
    uint64_t load = 0;
    for (uint32_t op = 0; op < num_ops; ++op) {
        uint64_t live = 0;
        for (TensorSlot const& slot : slots) {
            if (slot.is_external || op < slot.birth_op.raw() || op > slot.death_op.raw()) continue;
            live += (slot.nbytes + PoolAllocator::ALIGNMENT - 1) / PoolAllocator::ALIGNMENT * PoolAllocator::ALIGNMENT;
        }
        load = ::fixy::max(load, live);
    }
    return load;
}

// True when `first` comes before `second` in the order of the packing.
[[nodiscard]] bool is_packed_before(TensorSlot const& first, TensorSlot const& second) noexcept {
    const uint64_t first_units = (first.nbytes + PoolAllocator::ALIGNMENT - 1) / PoolAllocator::ALIGNMENT;
    const uint64_t second_units = (second.nbytes + PoolAllocator::ALIGNMENT - 1) / PoolAllocator::ALIGNMENT;
    if (first_units != second_units) return first_units > second_units;
    const uint32_t first_life = first.death_op.raw() - first.birth_op.raw();
    const uint32_t second_life = second.death_op.raw() - second.birth_op.raw();
    if (first_life != second_life) return first_life > second_life;
    if (first.birth_op.raw() != second.birth_op.raw()) return first.birth_op.raw() < second.birth_op.raw();
    return first.slot_id.raw() < second.slot_id.raw();
}

// True when each slot has the lowest offset that the slots before it in the
// order leave free over its life.  An offset that is no end of an earlier slot
// has a lower free one, so the test asks each end and zero.  Complexity:
// O(n^3).
[[nodiscard]] bool has_lowest_offsets(::fixy::View<TensorSlot const> slots) noexcept {
    const auto end_of = [](TensorSlot const& slot) noexcept {
        return slot.offset_bytes
             + (slot.nbytes + PoolAllocator::ALIGNMENT - 1) / PoolAllocator::ALIGNMENT * PoolAllocator::ALIGNMENT;
    };
    for (TensorSlot const& slot : slots) {
        const uint64_t span = end_of(slot) - slot.offset_bytes;
        const auto meets = [&slot](TensorSlot const& other) noexcept {
            return is_packed_before(other, slot) && other.birth_op.raw() <= slot.death_op.raw()
                && slot.birth_op.raw() <= other.death_op.raw();
        };
        const auto is_free_at = [slots, span, meets, end_of](uint64_t offset) noexcept {
            for (TensorSlot const& other : slots) {
                if (meets(other) && offset < end_of(other) && other.offset_bytes < offset + span) return false;
            }
            return true;
        };
        if (!is_free_at(slot.offset_bytes)) return false;
        if (slot.offset_bytes != 0 && is_free_at(0)) return false;
        for (TensorSlot const& other : slots) {
            if (meets(other) && end_of(other) < slot.offset_bytes && is_free_at(end_of(other))) return false;
        }
    }
    return true;
}

// The pool of each model stands at its load.
void test_model_plans_reach_their_load(::fixy::TestRunnerCtx const& test) {
    auto source = ::foundation::effects::testing::test();
    const Slots linear = make_slots(source.alloc, kLinearNet.view());
    with_plan(test, linear.view(), [&test](MemoryPlan const& plan, PlanFit fit) noexcept {
        CRUCIBLE_TEST_ASSERT(test, plan.pool_bytes == 219904);
        CRUCIBLE_TEST_ASSERT(test, fit.pool_bytes == plan.pool_bytes);
        CRUCIBLE_TEST_ASSERT(test, fit.is_least_pool());
        CRUCIBLE_TEST_ASSERT(test, fit.gap_bytes() == 0);
        CRUCIBLE_TEST_ASSERT(test, has_lowest_offsets(plan.slots.view()));
    });
    const Slots convolution = make_slots(source.alloc, kConvolutionNet.view());
    with_plan(test, convolution.view(), [&test](MemoryPlan const& plan, PlanFit fit) noexcept {
        ::fixy::report(::fixy::Sink::Out, "  convolution net: pool {}, load {}, gap {}\n", fit.pool_bytes,
                       fit.load_bytes, fit.gap_bytes());
        CRUCIBLE_TEST_ASSERT(test, fit.load_bytes == sum_load_naively(plan.slots.view(), 715));
        CRUCIBLE_TEST_ASSERT(test, has_lowest_offsets(plan.slots.view()));
        // The gap is below one part in a thousand.
        CRUCIBLE_TEST_ASSERT(test, fit.gap_bytes() < fit.load_bytes / 1000);
    });
    ::fixy::check::pass(test, "  test_model_plans_reach_their_load: PASSED\n");
}

// Each random set gets the packing by its definition, the same offsets a second
// time, and the load by its definition.
void test_random_sets_get_the_packing(::fixy::TestRunnerCtx const& test) {
    auto source = ::foundation::effects::testing::test();
    ::crucible::test::PhiloxStream stream{0x504C414EU};
    constexpr uint32_t kOps = 40;
    for (uint32_t round = 0; round < 200; ++round) {
        const uint32_t count = 1 + stream.next_word() % 48;
        const Slots slots = ::fixy::mint_heap_array_written<TensorSlot>(
            source.alloc, ::fixy::HeapCount<TensorSlot>::of_width(count), [&stream, count](auto& lease) noexcept {
                for (uint32_t id = 0; id < count; ++id) {
                    const uint32_t birth = stream.next_word() % kOps;
                    const uint32_t death = birth + stream.next_word() % (kOps - birth);
                    // Few sizes, so the order meets ties, and a size of zero.
                    const uint64_t nbytes = uint64_t{stream.next_word() % 9} * 100;
                    TensorSlot slot = make_slot(id, SlotRow{.birth = birth, .death = death, .nbytes = nbytes});
                    slot.is_external = stream.next_word() % 8 == 0;
                    lease.put(slot);
                }
            });
        with_plan(test, slots.view(), [&test, &slots](MemoryPlan const& plan, PlanFit fit) noexcept {
            const ::fixy::View<TensorSlot const> planned = plan.slots.view();
            CRUCIBLE_TEST_ASSERT(test, fit.load_bytes == sum_load_naively(planned, kOps));
            with_plan(test, slots.view(), [&test, planned, &plan](MemoryPlan const& again, PlanFit) noexcept {
                CRUCIBLE_TEST_ASSERT(test, again.pool_bytes == plan.pool_bytes);
                for (auto [first, second] :
                     planned.walk().try_zip(again.slots.view().walk()).expect("the two plans hold one set"))
                    CRUCIBLE_TEST_ASSERT(test, first->offset_bytes == second->offset_bytes);
            });
        });
    }
    ::fixy::check::pass(test, "  test_random_sets_get_the_packing: PASSED\n");
}

// A set of internal slots of at least one byte, where the packing has one
// definition for each slot.
void test_random_sets_get_the_lowest_offsets(::fixy::TestRunnerCtx const& test) {
    auto source = ::foundation::effects::testing::test();
    ::crucible::test::PhiloxStream stream{0x504C4F57U};
    constexpr uint32_t kOps = 24;
    for (uint32_t round = 0; round < 100; ++round) {
        const uint32_t count = 1 + stream.next_word() % 32;
        const Slots slots = ::fixy::mint_heap_array_written<TensorSlot>(
            source.alloc, ::fixy::HeapCount<TensorSlot>::of_width(count), [&stream, count](auto& lease) noexcept {
                for (uint32_t id = 0; id < count; ++id) {
                    const uint32_t birth = stream.next_word() % kOps;
                    const uint32_t death = birth + stream.next_word() % (kOps - birth);
                    const uint64_t nbytes = 1 + uint64_t{stream.next_word() % 2000};
                    lease.put(make_slot(id, SlotRow{.birth = birth, .death = death, .nbytes = nbytes}));
                }
            });
        with_plan(test, slots.view(), [&test](MemoryPlan const& plan, PlanFit) noexcept {
            CRUCIBLE_TEST_ASSERT(test, has_lowest_offsets(plan.slots.view()));
        });
    }
    ::fixy::check::pass(test, "  test_random_sets_get_the_lowest_offsets: PASSED\n");
}

// A set of more slots than one round.  A third of the slots of the first half
// live until the mirrored op of the second half, as the results of a forward
// pass live until the backward pass.  with_plan proves the lives of both rounds.
void test_plan_of_two_rounds(::fixy::TestRunnerCtx const& test) {
    auto source = ::foundation::effects::testing::test();
    ::crucible::test::PhiloxStream stream{0x504C5452U};
    constexpr uint32_t kSlots = 20000;
    const Slots slots = ::fixy::mint_heap_array_written<TensorSlot>(
        source.alloc, ::fixy::HeapCount<TensorSlot>::of_width(kSlots), [&stream](auto& lease) noexcept {
            for (uint32_t id = 0; id < kSlots; ++id) {
                const uint32_t mirrored = kSlots - 1 - id;
                const bool is_kept = id < mirrored && stream.next_word() % 3 == 0;
                const uint32_t death = is_kept ? mirrored : ::fixy::min(id + stream.next_word() % 6, kSlots - 1);
                const uint64_t nbytes = uint64_t{256} << (stream.next_word() % 12);
                lease.put(make_slot(id, SlotRow{.birth = id, .death = death, .nbytes = nbytes}));
            }
        });
    with_plan(test, slots.view(), [&test](MemoryPlan const&, PlanFit fit) noexcept {
        ::fixy::report(::fixy::Sink::Out, "  two rounds: pool {}, load {}, gap {}\n", fit.pool_bytes, fit.load_bytes,
                       fit.gap_bytes());
        CRUCIBLE_TEST_ASSERT(test, fit.gap_bytes() < fit.load_bytes / 100);
    });
    ::fixy::check::pass(test, "  test_plan_of_two_rounds: PASSED\n");
}

// The fault of two internal slots at the given offsets, or no value when no two
// slots share a byte.
[[nodiscard]] ::fixy::Option<PlanFault> fault_of_pair(SlotRow const& first, uint64_t first_offset,
                                                      SlotRow const& second, uint64_t second_offset) noexcept {
    auto source = ::foundation::effects::testing::test();
    TensorSlot first_slot = make_slot(0, first);
    first_slot.offset_bytes = first_offset;
    TensorSlot second_slot = make_slot(1, second);
    second_slot.offset_bytes = second_offset;
    const ::fixy::FixedArray<TensorSlot, 2> pair{first_slot, second_slot};
    return crucible::check_plan_lives(source.alloc, pair.view()).err();
}

[[nodiscard]] bool is_fault(::fixy::Option<PlanFault> found, PlanFault expected) noexcept {
    return found.match([expected](PlanFault fault) noexcept { return fault == expected; },
                       []() noexcept { return false; });
}

// The proof sees one shared byte, in each order of the two slots, and one shared
// op.  Two slots that only touch, in bytes or in ops, share nothing.
void test_one_shared_byte_is_a_fault(::fixy::TestRunnerCtx const& test) {
    constexpr SlotRow kEarly{.birth = 0, .death = 4, .nbytes = 256};
    constexpr SlotRow kEarlyOneMore{.birth = 0, .death = 4, .nbytes = 257};
    constexpr SlotRow kLate{.birth = 4, .death = 9, .nbytes = 256};
    constexpr SlotRow kAfter{.birth = 5, .death = 9, .nbytes = 256};
    CRUCIBLE_TEST_ASSERT(test, fault_of_pair(kEarly, 0, kLate, 256).is_none());
    CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(kEarlyOneMore, 0, kLate, 256), PlanFault::SharedByte));
    CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(kLate, 256, kEarlyOneMore, 0), PlanFault::SharedByte));
    CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(kLate, 0, kEarlyOneMore, 255), PlanFault::SharedByte));
    CRUCIBLE_TEST_ASSERT(test, fault_of_pair(kEarlyOneMore, 0, kAfter, 0).is_none());
    CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(kEarly, 0, kEarly, 0), PlanFault::SharedByte));
    ::fixy::check::pass(test, "  test_one_shared_byte_is_a_fault: PASSED\n");
}

// The proof keeps one top for 64 ops that a life covers, and a top for each op at the two ends
// of the life.  So one shared op is a fault at each place of a long life, and the ops just
// outside of it share nothing.
void test_shared_bytes_of_a_long_life(::fixy::TestRunnerCtx const& test) {
    constexpr SlotRow kLong{.birth = 3, .death = 900, .nbytes = 256};
    for (const uint32_t op : ::fixy::FixedArray<uint32_t, 8>{3, 63, 64, 127, 128, 500, 895, 900}) {
        const SlotRow one_op{.birth = op, .death = op, .nbytes = 256};
        CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(kLong, 0, one_op, 0), PlanFault::SharedByte));
        CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(one_op, 0, kLong, 0), PlanFault::SharedByte));
        CRUCIBLE_TEST_ASSERT(test, fault_of_pair(kLong, 0, one_op, 256).is_none());
        CRUCIBLE_TEST_ASSERT(test, fault_of_pair(kLong, 256, one_op, 0).is_none());
    }
    for (const uint32_t op : ::fixy::FixedArray<uint32_t, 2>{2, 901}) {
        const SlotRow one_op{.birth = op, .death = op, .nbytes = 256};
        CRUCIBLE_TEST_ASSERT(test, fault_of_pair(kLong, 0, one_op, 0).is_none());
    }
    ::fixy::check::pass(test, "  test_shared_bytes_of_a_long_life: PASSED\n");
}

// A slot that ends with the largest pool is a slot of a pool, and one that ends past it is
// a fault, also when its end does not fit in 64 bits.
void test_slots_at_the_end_of_the_largest_pool(::fixy::TestRunnerCtx const& test) {
    constexpr uint64_t kMost = crucible::PoolAllocator::kMaxPoolBytes;
    constexpr SlotRow kFirst{.birth = 0, .death = 4, .nbytes = 256};
    constexpr SlotRow kLast{.birth = 4, .death = 9, .nbytes = 256};
    constexpr SlotRow kOneMore{.birth = 4, .death = 9, .nbytes = 257};
    CRUCIBLE_TEST_ASSERT(test, fault_of_pair(kFirst, 0, kLast, kMost - 256).is_none());
    CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(kFirst, 0, kOneMore, kMost - 256), PlanFault::SharedByte));
    CRUCIBLE_TEST_ASSERT(test, is_fault(fault_of_pair(kFirst, 0, kLast, kMost), PlanFault::SharedByte));
    CRUCIBLE_TEST_ASSERT(
        test, is_fault(fault_of_pair(kFirst, 0, kLast, ::fixy::max_of<uint64_t> - 255), PlanFault::SharedByte));
    ::fixy::check::pass(test, "  test_slots_at_the_end_of_the_largest_pool: PASSED\n");
}

// The judgments give each fault of slots that no packing made.
void test_faults_of_a_plan(::fixy::TestRunnerCtx const& test) {
    auto source = ::foundation::effects::testing::test();
    const auto load_of = [&source](SlotRow const& first, SlotRow const& second) noexcept {
        const ::fixy::FixedArray<TensorSlot, 2> pair{make_slot(0, first), make_slot(1, second)};
        return crucible::compute_plan_load(source.alloc, pair.view());
    };
    constexpr SlotRow kPlain{.birth = 0, .death = 4, .nbytes = 256};
    CRUCIBLE_TEST_ASSERT(
        test, is_fault(load_of(kPlain, SlotRow{.birth = 3, .death = 2, .nbytes = 1}).err(), PlanFault::LifeReversed));
    CRUCIBLE_TEST_ASSERT(test, is_fault(load_of(kPlain, SlotRow{.birth = 3, .death = UINT32_MAX, .nbytes = 1}).err(),
                                        PlanFault::LifePastRegion));
    CRUCIBLE_TEST_ASSERT(test, is_fault(load_of(kPlain, SlotRow{.birth = 3, .death = 4, .nbytes = UINT64_MAX}).err(),
                                        PlanFault::BytesPastRange));
    CRUCIBLE_TEST_ASSERT(test, is_fault(load_of(SlotRow{.birth = 0, .death = 1, .nbytes = uint64_t{1} << 63},
                                                SlotRow{.birth = 1, .death = 1, .nbytes = uint64_t{1} << 63})
                                            .err(),
                                        PlanFault::BytesPastRange));
    CRUCIBLE_TEST_ASSERT(test, load_of(kPlain, kPlain).expect("two plain slots have a load") == 512);

    // A pool of 256 bytes for two slots that live at one op.
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(::fixy::Quantity<::fixy::unit::Byte, size_t>{4096});
    const ::fixy::FixedArray<TensorSlot, 2> pair{make_slot(0, kPlain), make_slot(1, kPlain)};
    const crucible::DagRef<MemoryPlan const> plan =
        crucible::test::manual_plan(source.alloc, arena, pair.view(), 256, 0);
    CRUCIBLE_TEST_ASSERT(test, is_fault(crucible::measure_plan(source.alloc, *plan).err(), PlanFault::PoolBelowLoad));
    ::fixy::check::pass(test, "  test_faults_of_a_plan: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_model_plans_reach_their_load(test);
    test_random_sets_get_the_packing(test);
    test_random_sets_get_the_lowest_offsets(test);
    test_plan_of_two_rounds(test);
    test_one_shared_byte_is_a_fault(test);
    test_shared_bytes_of_a_long_life(test);
    test_slots_at_the_end_of_the_largest_pool(test);
    test_faults_of_a_plan(test);
    ::fixy::check::pass(test, "test_plan_packing: all tests passed\n");
    return 0;
}
