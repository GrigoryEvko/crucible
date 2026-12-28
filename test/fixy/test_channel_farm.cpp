// A farm of two channels: mint_broadcast gives each item of the work to each worker, and the
// workers send their results back through mint_merge.
//
// The count of the workers comes from the run.  The body of the inner mint owns the ends of the
// outer channel, and each worker is one thread with a Record of its two ends, which gives back
// the proof of both.  The thread that sends also collects, in the order that the header of
// fixy/concurrent/BroadcastChannel.h states.  test_model_channel_farm searches that order.

#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

constexpr std::size_t kMostWorkers = 15;
constexpr Item kItems = 64;
using Work = c::BroadcastOf<Item, c::LaneCells{8}, c::LaneCount{kMostWorkers}>;
using Results = c::MergeOf<Item, c::LaneCells{8}, c::LaneCount{kMostWorkers}>;

// One Record for each worker: its consumer of the work and its producer of the results.
template <class In, class Out>
using RightsOf = ::fixy::FixedList<::fixy::Record<In, Out>, kMostWorkers>;
template <class In, class Out>
void move_pairs(::fixy::FixedList<In, kMostWorkers> ins, ::fixy::FixedList<Out, kMostWorkers> outs,
                RightsOf<In, Out>& rights) noexcept {
    while (ins.size() != 0) {
        ::fixy::Record<In, Out> right{ins.take_last().expect("a worker has a consumer"),
                                      outs.take_last().expect("a worker has a producer")};
        static_cast<void>(rights.append(std::move(right)).expect("the farm has at most 15 workers"));
    }
    std::move(ins).expect_empty("each consumer has a worker");
    std::move(outs).expect_empty("each producer has a worker");
}
template <class In, class Out>
[[nodiscard]] RightsOf<In, Out> pair_ends(::fixy::FixedList<In, kMostWorkers> ins,
                                          ::fixy::FixedList<Out, kMostWorkers> outs) noexcept {
    RightsOf<In, Out> rights{};
    move_pairs(std::move(ins), std::move(outs), rights);
    return rights;
}

// The body of a worker: it sends the square of each item, and gives back the proof of each end.
constexpr auto kSquares = [](::fixy::thread::BesideIndex, auto right, auto const&) noexcept {
    auto [in, out] = std::move(right);
    for (bool has_ended = false; !has_ended;) {
        Item square = 0;
        in.try_receive().match([&square](Item item) noexcept { square = item * item; },
                               [](c::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                               [&has_ended](c::StreamEnded) noexcept { has_ended = true; });
        while (square != 0 && !out.try_push(square))
            CRUCIBLE_SPIN_PAUSE;
    }
    return ::fixy::Record{std::move(in).close(), std::move(out).close()};
};

// Adds the next result to sum, or finds none.  True after the end of the results.
template <class Collector>
[[nodiscard]] bool collect_one(Collector& collector, Item& sum) noexcept {
    return collector.try_receive(kNondet).match(
        [&sum](Item result) noexcept {
            sum += result;
            return false;
        },
        [](c::RingEmpty) noexcept {
            CRUCIBLE_SPIN_PAUSE;
            return false;
        },
        [](c::StreamEnded) noexcept { return true; });
}

// Sends each item and collects while the ring of the work is full, closes the work, and then
// collects to the end of the results.
template <class Sender, class Collector>
[[nodiscard]] Item send_and_collect(Sender sender, Collector collector) noexcept {
    Item sum = 0;
    for (Item item = 1; item <= kItems; ++item)
        while (!sender.try_push(item))
            CRUCIBLE_TEST_ASSERT(kTest, !collect_one(collector, sum));
    static_cast<void>(std::move(sender).close());
    while (!collect_one(collector, sum)) {}
    static_cast<void>(std::move(collector).close());
    return sum;
}

[[nodiscard]] Item run_farm(std::uint32_t workers) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    auto const alloc = eff::testing::test().alloc;
    auto const readers = Work::consumer_count::check(workers).expect("the farm has 1 to 15 workers");
    auto const writers = Results::producer_count::check(workers).expect("the farm has 1 to 15 workers");
    return c::mint_broadcast<Work>(alloc, readers, [&ctx, alloc, writers](auto&, auto sender, auto ins) noexcept {
        auto inner = [&ctx, own_sender = std::move(sender), own_ins = std::move(ins)](auto&, auto collector,
                                                                                      auto outs) mutable noexcept {
            auto collect = [from = std::move(collector), to = std::move(own_sender)]() mutable noexcept {
                return send_and_collect(std::move(to), std::move(from));
            };
            return ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{},
                                                     pair_ends(std::move(own_ins), std::move(outs)), kSquares,
                                                     std::move(collect))
                .match([](Item sum) noexcept { return sum; },
                       [](auto /*refusal*/) noexcept -> Item { ::fixy::fatal("the door starts each worker"); });
        };
        return c::mint_merge<Results>(alloc, writers, std::move(inner));
    });
}

}  // namespace

int main() {
    // The squares of 1 to 64 have the sum 89440.
    for (std::uint32_t round = 0; round < 3; ++round)
        for (std::uint32_t const workers : ::fixy::FixedArray<std::uint32_t, 3>{1, 2, kMostWorkers})
            CRUCIBLE_TEST_ASSERT(kTest, run_farm(workers) == 89440 * Item{workers});
    ::fixy::check::pass(kTest, "test_channel_farm: PASSED\n");
    return 0;
}
