// The results of the grains of a pool: the error of the lowest failed grain, and the values
// of the grains in order (fixy/concurrent/GrainResults.h).
//
// The grain and the error of a loop are the same on 1, 2, 7 and 64 workers, in each of many
// calls, also when many grains fail at the same time.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/GrainResults.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Sharded.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "thread_token_rig.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kMostWorkers = 64;
using Worker = cc::PoolWorker<kMostWorkers, 0>;
constexpr std::size_t kGrains = 4096;
constexpr core::GrainPlan<1> kPlan{::fixy::ElementCount{kGrains}};

// A pool of a test, and the turns of the test on it.  Each worker searches for work until the
// last turn ends, so the cost of a turn is the time of the turn on each worker.
struct Turns {
    std::size_t workers = 0;
    std::uint32_t count = 0;
};
constexpr ::fixy::FixedArray<Turns, 4> kTurns{Turns{1, 200}, Turns{2, 200}, Turns{7, 100}, Turns{64, 10}};

enum class Trouble : std::uint8_t {
    a_seventh = 7,
    a_prime = 11,
};

// An error crosses to the thread of the caller, so it belongs to no thread and names no
// object by a number.  The fixtures of the errors give each of these types to a loop.
static_assert(cc::GrainErrorValue<Trouble>);
static_assert(!cc::GrainErrorValue<thread_token_rig::SlotOfThread>);
static_assert(!cc::GrainErrorValue<thread_token_rig::BoundSlot>);
static_assert(!cc::GrainErrorValue<thread_token_rig::RowOfTable>);

// The error of a grain, which comes only from its number: from first on, each grain that 7
// divides fails, and each other one that 11 divides fails with another error.
struct FailsFrom {
    std::size_t first = 0;

    [[nodiscard]] ::fixy::Result<core::Unit, Trouble> operator()(std::size_t grain) const noexcept {
        if (grain >= first && grain % 7 == 0) return ::fixy::err(Trouble::a_seventh);
        if (grain >= first && grain % 11 == 0) return ::fixy::err(Trouble::a_prime);
        return core::Unit{};
    }
};

// The lowest failure of the grains, which one thread finds.
[[nodiscard]] cc::GrainFailure<Trouble> lowest_of(FailsFrom fails) noexcept {
    std::size_t grain = 0;
    while (fails(grain).is_ok())
        ++grain;
    return fails(grain).match(
        [](core::Unit) noexcept -> cc::GrainFailure<Trouble> { ::fixy::fatal("the grain failed one line before"); },
        [grain](Trouble error) noexcept { return cc::GrainFailure<Trouble>{core::GrainId{grain}, error}; });
}

using Stop = cc::GrainStop<Trouble>;

// True when each of three doors gives the lowest failure of the grains.
[[nodiscard]] bool gives_the_lowest_failure(Worker& caller, FailsFrom fails) noexcept {
    Stop const expected{lowest_of(fails)};
    cc::TaskScope const scope{};
    bool const loop_gives_it =
        caller
            .for_each_grain(scope, kPlan, [fails](Worker&, core::GrainId grain) noexcept { return fails(grain.raw()); })
            .match([](core::Unit) noexcept { return false; },
                   [&expected](Stop stop) noexcept { return stop == expected; });
    bool const map_gives_it =
        caller
            .map_grains(eff::testing::test().alloc, scope, kPlan,
                        [fails](Worker&, core::GrainId grain) noexcept {
                            return fails(grain.raw()).map([grain](core::Unit) noexcept { return grain.raw(); });
                        })
            .match([](::fixy::HeapArray<std::size_t>) noexcept { return false; },
                   [&expected](Stop stop) noexcept { return stop == expected; });
    bool const reduce_gives_it =
        caller
            .reduce_grains<kGrains>(
                scope, kPlan,
                [fails](core::GrainId grain) noexcept {
                    return fails(grain.raw()).map([grain](core::Unit) noexcept { return grain.raw(); });
                },
                [](std::size_t near, std::size_t far) noexcept { return near + far; })
            .match([](::fixy::Option<std::size_t>) noexcept { return false; },
                   [&expected](Stop stop) noexcept { return stop == expected; });
    return loop_gives_it && map_gives_it && reduce_gives_it;
}

template <class Body>
[[nodiscard]] bool run_pool(std::size_t workers, Body const& body) noexcept {
    return cc::run_worker_pool<kMostWorkers>(
               PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
               cc::WorkerPlan<kMostWorkers>::flat(
                   cc::WorkerCount{::fixy::narrow<std::uint32_t>(workers).expect("a count of at most 64")}),
               body)
        .expect("the test starts the workers of the pool");
}

constexpr ::fixy::FixedArray<std::size_t, 4> kWorkerCounts{1, 2, 7, 64};
constexpr ::fixy::FixedArray<std::size_t, 5> kFirstFailures{0, 1, 700, 2049, kGrains - 8};

void test_the_lowest_failure_wins() {
    for (Turns const turns : kTurns) {
        bool const has_the_same = run_pool(turns.workers, [turns](Worker& caller) noexcept {
            for (std::uint32_t turn = 0; turn < turns.count; ++turn)
                for (std::size_t const first : kFirstFailures)
                    if (!gives_the_lowest_failure(caller, FailsFrom{first})) return false;
            return true;
        });
        CRUCIBLE_TEST_ASSERT(kTest, has_the_same);
    }
    ::fixy::check::pass(kTest, "  each door gives the lowest failed grain on 1, 2, 7 and 64 workers\n");
}

// Each grain below the lowest failed one runs, and the grains above it stop soon.
void test_an_error_stops_only_higher_grains() {
    constexpr std::size_t kFailed = 1000;
    for (std::size_t const workers : kWorkerCounts) {
        ::foundation::ShardedTally const lower{};
        ::foundation::ShardedTally const higher{};
        bool const has_failed = run_pool(workers, [&lower, &higher](Worker& caller) noexcept {
            cc::TaskScope const scope{};
            auto const body = [&lower, &higher](Worker&,
                                                core::GrainId grain) noexcept -> ::fixy::Result<core::Unit, Trouble> {
                if (grain.raw() < kFailed) lower.add(1);
                if (grain.raw() > kFailed) higher.add(1);
                if (grain.raw() == kFailed) return ::fixy::err(Trouble::a_prime);
                return core::Unit{};
            };
            return caller.for_each_grain(scope, kPlan, body).is_err();
        });
        CRUCIBLE_TEST_ASSERT(kTest, has_failed && lower.read(eff::testing::test().nondet) == kFailed);
        // One worker runs the grains in order, so none of them runs after the error.
        CRUCIBLE_TEST_ASSERT(kTest, workers != 1 || higher.read(eff::testing::test().nondet) == 0);
    }
    ::fixy::check::pass(kTest, "  each grain below the failed one runs\n");
}

// The values come in the order of the grains, also when a value owns a block of the heap.
void test_the_values_stand_in_grain_order() {
    for (std::size_t const workers : kWorkerCounts) {
        bool const has_each = run_pool(workers, [](Worker& caller) noexcept {
            cc::TaskScope const scope{};
            auto const boxes =
                caller
                    .map_grains(eff::testing::test().alloc, scope, kPlan,
                                [](Worker&, core::GrainId grain) noexcept {
                                    return ::fixy::mint_box<std::size_t>(eff::testing::test().alloc, grain.raw() * 3);
                                })
                    .expect("a loop with no cancel ends");
            std::size_t grain = 0;
            for (::fixy::Box<std::size_t> const& box : boxes)
                if (*box != 3 * grain++) return false;
            return grain == kGrains;
        });
        CRUCIBLE_TEST_ASSERT(kTest, has_each);
    }
    ::fixy::check::pass(kTest, "  the values of {} grains stand in grain order\n", kGrains);
}

// Cancelled wins over the error of a grain, because the cancel stops low grains too.
void test_a_cancel_wins_over_an_error() {
    bool const is_cancelled = run_pool(7, [](Worker& caller) noexcept {
        cc::TaskScope scope{};
        auto const body = [&scope](Worker&, core::GrainId grain) noexcept -> ::fixy::Result<core::Unit, Trouble> {
            if (grain.raw() == 5) scope.cancel();
            if (grain.raw() == 5) return ::fixy::err(Trouble::a_prime);
            return core::Unit{};
        };
        return caller
            .for_each_waiting_grain(kTest, "a grain cancels the scope beside its error, as a second thread could",
                                    scope, kPlan, body)
            .match([](core::Unit) noexcept { return false; },
                   [](Stop stop) noexcept { return stop == Stop{cc::Cancelled::by_scope}; });
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_cancelled);
    ::fixy::check::pass(kTest, "  a cancel wins over the error of a grain\n");
}

// The error of a loop inside a grain goes up as the error of the grain.  Row 3 and each
// higher row have a failed cell, so the outer loop gives row 3 with the error of its lowest
// failed cell.
void test_the_error_of_an_inner_loop_goes_up() {
    constexpr core::GrainPlan<1> kRows{::fixy::ElementCount{32}};
    constexpr core::GrainPlan<1> kCells{::fixy::ElementCount{64}};
    auto const run_row = [](Worker& worker, core::GrainId row) noexcept -> ::fixy::Result<core::Unit, Trouble> {
        cc::TaskScope const scope{};
        auto const cell = [row](Worker&, core::GrainId column) noexcept -> ::fixy::Result<core::Unit, Trouble> {
            if (row.raw() < 3) return core::Unit{};
            if (column.raw() == 40) return ::fixy::err(Trouble::a_prime);
            if (column.raw() > 40) return ::fixy::err(Trouble::a_seventh);
            return core::Unit{};
        };
        return worker.for_each_grain(scope, kCells, cell).map_err([](Stop stop) noexcept {
            return stop.match(
                [](cc::Cancelled) noexcept -> Trouble { ::fixy::fatal("no thread cancels the scope of a row"); },
                [](cc::GrainFailure<Trouble> lowest) noexcept { return lowest.error(); });
        });
    };
    for (Turns const turns : kTurns) {
        bool const is_row_three = run_pool(turns.workers, [&run_row, turns](Worker& caller) noexcept {
            cc::TaskScope const scope{};
            Stop const expected{cc::GrainFailure<Trouble>{core::GrainId{3}, Trouble::a_prime}};
            for (std::uint32_t turn = 0; turn < turns.count; ++turn) {
                bool const has_the_same = caller.for_each_grain(scope, kRows, run_row)
                                              .match([](core::Unit) noexcept { return false; },
                                                     [&expected](Stop stop) noexcept { return stop == expected; });
                if (!has_the_same) return false;
            }
            return true;
        });
        CRUCIBLE_TEST_ASSERT(kTest, is_row_three);
    }
    ::fixy::check::pass(kTest, "  the error of an inner loop goes up as the error of its grain\n");
}

// A loop at the most grains of a body that can fail.  Each grain fails, so the first one
// ends the loop, and a cancelled scope runs no grain.
void test_the_most_grains() {
    constexpr core::GrainPlan<1> kMost{::fixy::ElementCount{cc::kMostFailingGrains}};
    auto const fail = [](Worker&, core::GrainId) noexcept -> ::fixy::Result<core::Unit, Trouble> {
        return ::fixy::err(Trouble::a_prime);
    };
    for (std::size_t const workers : kWorkerCounts) {
        bool const ends_well = run_pool(workers, [&fail](Worker& caller) noexcept {
            cc::TaskScope scope{};
            Stop const first{cc::GrainFailure<Trouble>{core::GrainId{0}, Trouble::a_prime}};
            bool const gives_the_first = caller.for_each_grain(scope, kMost, fail)
                                             .match([](core::Unit) noexcept { return false; },
                                                    [&first](Stop stop) noexcept { return stop == first; });
            scope.cancel();
            bool const is_cancelled =
                caller.for_each_grain(scope, kMost, fail)
                    .match([](core::Unit) noexcept { return false; },
                           [](Stop stop) noexcept { return stop == Stop{cc::Cancelled::by_scope}; });
            return gives_the_first && is_cancelled;
        });
        CRUCIBLE_TEST_ASSERT(kTest, ends_well);
    }
    ::fixy::check::pass(kTest, "  a loop of {} grains ends at its first error and at a cancel\n",
                        cc::kMostFailingGrains);
}

// A plan of no grain gives no value and no error.
void test_no_grain() {
    bool const is_empty = run_pool(2, [](Worker& caller) noexcept {
        cc::TaskScope const scope{};
        constexpr core::GrainPlan<1> kNone{::fixy::ElementCount{0}};
        auto const fail = [](Worker&, core::GrainId) noexcept -> ::fixy::Result<std::size_t, Trouble> {
            return ::fixy::err(Trouble::a_prime);
        };
        return caller.map_grains(eff::testing::test().alloc, scope, kNone, fail)
            .match([](::fixy::HeapArray<std::size_t> values) noexcept { return values.size() == 0; },
                   [](Stop) noexcept { return false; });
    });
    CRUCIBLE_TEST_ASSERT(kTest, is_empty);
}

}  // namespace

int main() {
    test_the_lowest_failure_wins();
    test_an_error_stops_only_higher_grains();
    test_the_values_stand_in_grain_order();
    test_a_cancel_wins_over_an_error();
    test_the_error_of_an_inner_loop_goes_up();
    test_the_most_grains();
    test_no_grain();
    ::fixy::check::pass(kTest, "test_grain_results: all tests passed\n");
    return 0;
}
