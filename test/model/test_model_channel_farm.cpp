// A farm of two channels in each execution: one producer sends the work through a broadcast
// channel, each worker holds its consumer and its producer of a merge channel, and one thread
// sends and collects.  The farm of the header of fixy/concurrent/BroadcastChannel.h closes the
// producer of the work before it waits for the end of the results, and it takes results while
// the ring of the work is full.  With no such step the farm can wait for ever, and the search
// must find both of those waits.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using Item = std::uint32_t;
using Work = cc::BroadcastOf<Item, cc::LaneCells{1}, cc::LaneCount{2}>;
using Results = cc::MergeOf<Item, cc::LaneCells{1}, cc::LaneCount{2}>;
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// Sends the double of each item, and closes both ends after the end of the work.
template <class In, class Out>
void run_worker(In in, Out out) noexcept {
    for (bool has_ended = false; !has_ended;) {
        Item result = 0;
        in.try_receive().match([&result](Item item) noexcept { result = 2 * item; },
                               [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                               [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
        while (result != 0 && !out.try_push(result))
            CRUCIBLE_SPIN_PAUSE;
    }
    static_cast<void>(std::move(in).close());
    static_cast<void>(std::move(out).close());
}

template <class Collector>
[[nodiscard]] Item sum_to_the_end(Collector& results) noexcept {
    Item sum = 0;
    for (bool has_ended = false; !has_ended;)
        results.try_receive(kNondet).match([&sum](Item result) noexcept { sum += result; },
                                           [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                                           [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    return sum;
}

enum class Form : std::uint8_t {
    right,
    waits_for_the_results_first,
    takes_no_result_between_its_sends,
};

// The thread that sends 1 to count and collects.
template <Form Farm, class Sender, class Collector>
void send_and_collect(model::Run run, Item workers, Item count, Sender to, Collector from) noexcept {
    Item sum = 0;
    for (Item item = 1; item <= count; ++item)
        while (!to.try_push(item)) {
            if constexpr (Farm != Form::takes_no_result_between_its_sends) sum += from.try_pop(kNondet).value_or(0);
            CRUCIBLE_SPIN_PAUSE;
        }
    if constexpr (Farm == Form::waits_for_the_results_first) {
        sum += sum_to_the_end(from);
        static_cast<void>(std::move(to).close());
    } else {
        static_cast<void>(std::move(to).close());
        sum += sum_to_the_end(from);
    }
    static_cast<void>(std::move(from).close());
    // Each worker doubles each item.
    run.require(sum == workers * count * (count + 1), "a result is lost");
}

// One or two workers, and Count items.
template <Form Farm, std::int64_t Workers, Item Count>
void run_farm(model::Run run) noexcept {
    auto const alloc = eff::testing::test().alloc;
    auto const at_end = [](auto const&, auto const& /*key*/) noexcept {};
    auto farm = [run, alloc, &at_end](auto&, auto sender, auto workers) noexcept {
        auto inner = [run, work = std::move(sender), ins = std::move(workers)](auto&, auto results,
                                                                               auto outs) mutable noexcept {
            auto collect = [run, to = std::move(work), from = std::move(results)]() mutable noexcept {
                send_and_collect<Farm>(run, Item{Workers}, Count, std::move(to), std::move(from));
            };
            auto first_in = ins.take_last().expect("a worker has a consumer");
            auto first_out = outs.take_last().expect("a worker has a producer");
            auto first = [in = std::move(first_in), out = std::move(first_out)]() mutable noexcept {
                run_worker(std::move(in), std::move(out));
            };
            if constexpr (Workers == 1) {
                model::run_owning_threads(run, std::move(collect), std::move(first));
            } else {
                auto second_in = ins.take_last().expect("a worker has a consumer");
                auto second_out = outs.take_last().expect("a worker has a producer");
                model::run_owning_threads(run, std::move(collect), std::move(first),
                                          [in = std::move(second_in), out = std::move(second_out)]() mutable noexcept {
                                              run_worker(std::move(in), std::move(out));
                                          });
            }
            std::move(ins).expect_empty("each consumer has a worker");
            std::move(outs).expect_empty("each producer has a worker");
        };
        model::with_channel<Results>(Results::lanes_of_mint{alloc, Results::producer_count::constant<Workers>()},
                                     std::move(inner), at_end);
    };
    model::with_channel<Work>(Work::consumers_of_mint{alloc, Work::consumer_count::constant<Workers>()}, farm, at_end);
}

// The sizes for a person.  The command is
//
//   test_model_channel_farm large
//
// Its result of 2026-12-28, in 220 s of one core: no failure.
//   one worker, four items       47616 executions and 121375 repeats
//   two workers, two items       1030222 executions and 2001974 repeats
void check_large_programs() noexcept {
    model::expect_success("one worker, four items", run_farm<Form::right, 1, 4>);
    model::expect_success("two workers, two items, at most one preemption", run_farm<Form::right, 2, 2>,
                          {.executions = 10000000, .preemptions = 1});
}

}  // namespace

int main() {
    if (model::is_large_run()) {
        check_large_programs();
        return 0;
    }
    model::expect_success("one worker, three items", run_farm<Form::right, 1, 3>);
    model::expect_success("two workers, one item", run_farm<Form::right, 2, 1>);
    model::expect_failure("a wait for the results before the close of the work", "a spin waits",
                          run_farm<Form::waits_for_the_results_first, 2, 1>);
    // The ring of the work, the lane of a worker and its hand hold one item each.  So three sends
    // need no result between them, and four sends do.
    model::expect_success("three sends and no result between them",
                          run_farm<Form::takes_no_result_between_its_sends, 1, 3>);
    model::expect_failure("four sends and no result between them", "a spin waits",
                          run_farm<Form::takes_no_result_between_its_sends, 1, 4>);
    return 0;
}
