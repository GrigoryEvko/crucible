// The memory planner (BackgroundThread::compute_memory_plan) on shapes of slots.
//
//   a chain of 2 and 10 slots     each slot meets the next one, as in a small region
//   a training step               the results of the first half live to the mirrored op of the second
//                                 one, with short lives between them
//   a crowd of one round          16,384 slots over 1,024 ops, so each slot meets a large part of them
//   stairs among short lives      one of five slots stands on a stair of 128 ops or lives over all
//                                 stairs, and each other slot lives for some ops.  The cells of the search
//                                 (src/PlanCells.h) serve the short lives, and its list serves the stairs
//   stairs alone                  a small round with no short life, where the cells of the search gain
//                                 the least
//
// The slots come from a counter-based generator, so each run plans the same sets.  A plan writes the
// offsets of its slots and reads none, so each sample plans one run again.

#include <crucible/BackgroundThread.h>
#include <crucible/MerkleDag.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Effect.h>

#include "bench_harness.h"

#include <cstddef>
#include <cstdint>

namespace {

using crucible::BackgroundThread;
using crucible::OpIndex;
using crucible::SlotId;
using crucible::TensorSlot;

constexpr auto kAlloc = ::foundation::effects::testing::test().alloc;

enum class Shape : std::uint8_t {
    chain,
    training,
    crowd,
    stairs,
};

struct Set {
    ::fixy::TextView name;
    Shape shape = Shape::chain;
    std::uint32_t slots = 0;
    std::uint32_t ops = 0;
    std::uint32_t samples = 0;
    // The stairs, and the slots among which one belongs to them.
    std::uint32_t stairs = 1;
    std::uint32_t slots_for_a_stair = 1;
};

constexpr ::fixy::FixedArray<Set, 6> kSets{
    Set{.name = "plan a chain of 2 slots", .shape = Shape::chain, .slots = 2, .ops = 3, .samples = 20000},
    Set{.name = "plan a chain of 10 slots", .shape = Shape::chain, .slots = 10, .ops = 11, .samples = 20000},
    Set{.name = "plan a training step of 1000 slots",
        .shape = Shape::training,
        .slots = 1000,
        .ops = 1000,
        .samples = 2000},
    Set{.name = "plan a crowd of 16384 slots", .shape = Shape::crowd, .slots = 16384, .ops = 1024, .samples = 20},
    Set{.name = "plan stairs among 8566 slots",
        .shape = Shape::stairs,
        .slots = 8566,
        .ops = 60000,
        .samples = 100,
        .stairs = 4,
        .slots_for_a_stair = 5},
    Set{.name = "plan 261 slots of stairs alone",
        .shape = Shape::stairs,
        .slots = 261,
        .ops = 5000,
        .samples = 5000,
        .stairs = 20},
};

// Gives the slot of a position its life and its bytes, from four random words.
void draw_slot(TensorSlot& slot, Set const& set, std::uint32_t position,
               ::fixy::Philox4x32::Counter const& words) noexcept {
    std::uint32_t const word = words.at(::fixy::index<0>());
    std::uint32_t birth = word % set.ops;
    std::uint32_t length = words.at(::fixy::index<1>()) % 6;
    std::uint32_t units = 1 + words.at(::fixy::index<2>()) % 3000;
    switch (set.shape) {
        case Shape::chain:
            birth = position;
            length = 1;
            break;
        case Shape::training:
            birth = position;
            if (position < set.ops / 2 && position % 2 == 0) length = set.ops - 1 - 2 * position;
            break;
        case Shape::crowd:
            length = words.at(::fixy::index<1>()) % set.ops;
            break;
        case Shape::stairs:
        default:
            if (words.at(::fixy::index<3>()) % set.slots_for_a_stair != 0) break;
            birth = set.ops / 2 + (set.stairs - 1 - position % set.stairs) * 128 + word % 4;
            length = position % 3 == 2 ? 1900 : 120;
            units = 1 + set.slots - position;
            break;
    }
    slot.birth_op = OpIndex{birth};
    slot.death_op = OpIndex{::fixy::min(birth + length, set.ops - 1)};
    slot.nbytes = std::uint64_t{units} * 256;
    slot.slot_id = SlotId{position};
}

// The time of a plan of the set, with the bytes of its pool in the output.
[[nodiscard]] bench::Report time_plan(Set const& set) {
    using Bytes = ::fixy::Quantity<::fixy::unit::Byte, std::size_t>;
    ::fixy::BumpArena<crucible::DagArena> arena =
        ::fixy::mint_bump_arena<crucible::DagArena>(Bytes{std::size_t{1} << 22});
    auto run = arena.array(kAlloc, set.slots, TensorSlot{});
    std::uint32_t position = 0;
    for (TensorSlot& slot : run.view()) {
        draw_slot(slot, set, position, ::fixy::Philox4x32::generate(position, std::uint64_t{0x504C414E}));
        ++position;
    }
    crucible::DagRef<crucible::MemoryPlan> const storage = arena.make<crucible::MemoryPlan>(kAlloc);
    BackgroundThread::PlanTarget const target{};
    bench::Run timed{set.name};
    for (::fixy::CpuIndex const cpu : bench::env_core())
        (void)timed.core(cpu);
    (void)timed.samples(set.samples).warmup(set.samples / 10).max_wall_ms(2000);
    bench::Report report = timed.measure([&target, storage, &run]() noexcept {
        auto const plan = BackgroundThread::compute_memory_plan(kAlloc, target, storage, run);
        bench::do_not_optimize(plan.is_ok());
    });
    bench::print("{}: a pool of {} bytes\n", set.name, storage->pool_bytes);
    return report;
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::JsonTail const json = bench::env_json();
    bench::print("=== memory plan ===\n\n");
    ::fixy::FixedList<bench::Report, kSets.size()> reports{};
    for (Set const& set : kSets)
        bench::add_report(reports, time_plan(set));
    bench::emit_reports(reports.view(), json);
    return 0;
}
