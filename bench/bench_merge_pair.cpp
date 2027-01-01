// One producer and one consumer over a merge channel of one lane
// (fixy/concurrent/MergeChannel.h), each on a thread of its own.
//
// Rows of a trip
//   The main thread pushes a burst of items.  The worker receives each one with a single
//   pop, works on the last one, and stores the result into a line of its own.  The main thread
//   waits for that answer, and the next burst carries it.  One op is one trip.
//   The work is 1 to 32 steps of a generator, and the item gives their count, as in the trips of
//   bench_thread_scaling.  So its length changes from trip to trip.  A trip of a fixed length
//   meets the spin hints of the two sides at one place, and a change of some instructions then
//   moves the row by up to 5 %, up or down.
//     merge trip, 1 item       the time of a single message
//     merge trip, 16 items     a burst in which the consumer meets the producer some times
//     merge trip, 64 items     a longer burst
//     merge trip, 4096 items   a burst that fills the lane
//
// Rows of a stream
//   The worker pushes or pops with no end, and the main thread runs the other side.  One op is
//   one push or one pop, and a sample holds kStreamOps of them, so the report gives the rate of
//   the stream and not the time of one call.
//     merge stream, push       the main thread pushes
//     merge stream, pop        the main thread pops
//
// Rows of an empty pop
//   The main thread pops from a merge whose lanes hold no item, with no other thread.  One op is
//   one pop, and a sample holds kStreamOps of them.  It is the pop of a consumer that waits.
//     merge empty pop, 1 lane
//     merge empty pop, 4 lanes the pop looks into each lane
//
// Row of a full lane
//   The main thread pushes one batch and then pops each item alone, with no other thread.  One op
//   is one batch.  Each pop but the first one finds its item in the copy of the head, so the row
//   shows the shortest path of a pop.
//     merge full lane, 256 pops
//
// Rows of a free lane
//   The same with the sides changed: the main thread pushes each item alone, and one batch receive
//   then empties the lane.  Each push finds room, so the row shows the shortest path of a push.
//     merge free lane, 256 pushes
//     parked free lane, 256 pushes   the parked shape of fixy/concurrent/ParkedMergeChannel.h, with
//                                    256 single pops
//
// What the rows hold
//   The consumer of one lane rests in a stream before it reads the head of its lane again
//   (the rest of fixy/concurrent/MergeRing.h).  The rows of a stream show what the rest
//   gives.  A rest at a wrong time is in the time of a trip, so the rows of a trip show that a
//   message and a burst pay nothing for it.  The rows of an empty pop show what a consumer
//   that waits pays for the test of a rest.
//
// Command
//   python3 utils/bin/loop bench bench_merge_pair

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/ParkedMergeChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Effect.h>

#include "bench_harness.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;

// The context that starts the worker: Bg for the thread, Alloc for its frame.
using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Item = std::uint64_t;
using Merge = cc::MergeOf<Item, cc::LaneCells{4096}, cc::LaneCount{1}>;

// The least count of the items of one sample of a trip, so that a sample is long against the
// step of the clock.
constexpr std::size_t kTripItems = 64;
// The ops of one sample of a stream.
constexpr std::size_t kStreamOps = 4096;
// The items of one batch of the row of a full lane: one visit of a lane.
constexpr std::size_t kBatchItems = 256;

// The number of the first burst.
constexpr Item kFirstNumber = 1;

// The answer of the last trip, which the worker writes.  Each answer differs from its question,
// because the generator of the work does not come back to a number in so few steps.
struct alignas(64) AnswerLine {
    ::fixy::Atomic<Item> number{kFirstNumber};
};
// True when the row is over.  The main thread writes it.
struct alignas(64) EndLine {
    ::fixy::Atomic<bool> is_over{false};
};
// The state that the two threads of a row share.  The main thread owns it, and it outlives
// the worker of the row.
struct RowControl {
    AnswerLine answer{};
    EndLine end{};
};

[[nodiscard]] ::fixy::CpuIndex cpu_of(bench::Spread const& spread, bench::ThreadSlot slot) noexcept {
    return spread.of_slot(slot).expect("the spread has a slot for each of the two threads");
}

// Measures op on the main thread while the worker runs beside it, and then ends the row.  The
// call returns after the worker joined.
template <class Op, class Worker>
[[nodiscard]] bench::Report measure_beside(RowControl& control, bench::Spread const& spread, bench::Run const& run,
                                           Op const& op, Worker worker) noexcept {
    auto measure = [&control, &run, &op]() noexcept {
        bench::Report measured = run.measure([&op] { op(); });
        control.end.is_over.store_release(true);
        return measured;
    };
    ::fixy::thread::ThreadOptions const options{
        .name = "merge-pair",
        .affinity = ::foundation::algebra::lattices::mask_of_cpu(cpu_of(spread, bench::ThreadSlot{1}))
                        .expect("a CPU of a spread has a mask"),
    };
    auto values =
        ::fixy::thread::run_beside(Starter{eff::testing::bg()}, options, std::move(worker), std::move(measure))
            .expect("the thread door starts the worker of a row");
    return std::move(values.at(::foundation::core::index<1>()));
}

// Waits for the next item, or gives no value when the ring is empty and the row is over.
template <class Consumer>
[[nodiscard, gnu::always_inline]] inline ::fixy::Option<Item>
take_item(RowControl const& control, Consumer const& source, eff::cap::Nondet merge) noexcept {
    for (;;) {
        ::fixy::Option<Item> item = source->try_pop(merge);
        if (item.is_some()) [[likely]] {
            bench::do_not_optimize(item);
            return item;
        }
        if (control.end.is_over.load_acquire()) return ::fixy::none;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// Pushes the item when the lane has room, or gives false when it is full and the row is over.
template <class Producer>
[[nodiscard, gnu::always_inline]] inline bool give_item(RowControl const& control, Producer const& target,
                                                        Item item) noexcept {
    while (!target->try_push(item)) {
        if (control.end.is_over.load_acquire()) return false;
        CRUCIBLE_SPIN_PAUSE;
    }
    return true;
}

// The work of an answer: 1 to 32 steps of a linear congruential generator.  The high bits of the
// question give their count.
[[nodiscard]] Item work_on(Item question) noexcept {
    Item number = question;
    for (std::uint64_t left = (question >> 59) + 1; left != 0; --left)
        number = number * 6364136223846793005U + 1442695040888963407U;
    return number;
}

// The loop of the worker of a trip: it receives the items of each trip and answers the last one,
// until the row is over.
template <std::uint32_t Burst, class Consumer>
void answer_trips(RowControl& control, Consumer const& source, eff::cap::Nondet merge) noexcept {
    for (;;) {
        Item question = kFirstNumber;
        for (std::uint32_t taken = 0; taken < Burst; ++taken) {
            ::fixy::Option<Item> item = take_item(control, source, merge);
            if (item.is_none()) return;
            question = std::move(item).value_or(question);
        }
        control.answer.number.store_release(work_on(question));
    }
}

// The row of the trips of Burst items.
template <std::uint32_t Burst>
[[nodiscard]] bench::Report run_trips(bench::Spread const& spread, bench::Run run) {
    bench::Run const timed = std::move(run)
                                 .core(cpu_of(spread, bench::kMeasuringSlot))
                                 .batch(Burst < kTripItems ? kTripItems / Burst : 1)
                                 .samples(Burst <= kTripItems ? 100000 : 10000)
                                 .warmup(1000)
                                 .max_wall_ms(1000);
    RowControl control{};
    bench::Report report{};
    eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto body = [&control, &spread, &timed, &report, merge](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the main thread has the one producer");
        Item number = kFirstNumber;
        auto const make_trip = [&control, &number, target = ::fixy::to(producer)]() noexcept {
            Item const question = number;
            for (std::uint32_t given = 0; given < Burst; ++given)
                static_cast<void>(give_item(control, target, question));
            for (;;) {
                number = control.answer.number.load_acquire();
                if (number != question) return;
                CRUCIBLE_SPIN_PAUSE;
            }
        };
        report = measure_beside(control, spread, timed, make_trip,
                                [&control, owned = std::move(consumer), merge]() mutable noexcept {
                                    auto end = std::move(owned);
                                    answer_trips<Burst>(control, ::fixy::to(end), merge);
                                    static_cast<void>(std::move(end).close());
                                });
        static_cast<void>(std::move(producer).close());
        std::move(producers).expect_empty("the main thread took the one producer");
    };
    static_cast<void>(cc::mint_merge<Merge>(eff::testing::test().alloc, Merge::producer_count::constant<1>(), body));
    return report;
}

// The settings of a row of a stream.
[[nodiscard]] bench::Run time_stream(bench::Spread const& spread, bench::Run run) {
    return std::move(run)
        .core(cpu_of(spread, bench::kMeasuringSlot))
        .batch(kStreamOps)
        .samples(5000)
        .warmup(200)
        .max_wall_ms(1000);
}

// The stream whose pushes the main thread runs, against a worker that pops with no end.
[[nodiscard]] bench::Report run_push_stream(bench::Spread const& spread, bench::Run run) {
    bench::Run const timed = time_stream(spread, std::move(run));
    RowControl control{};
    bench::Report report{};
    eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto body = [&control, &spread, &timed, &report, merge](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the main thread has the one producer");
        Item next = 0;
        auto const push = [&control, &next, target = ::fixy::to(producer)]() noexcept {
            static_cast<void>(give_item(control, target, ++next));
        };
        report = measure_beside(control, spread, timed, push,
                                [&control, owned = std::move(consumer), merge]() mutable noexcept {
                                    auto end = std::move(owned);
                                    auto const source = ::fixy::to(end);
                                    while (take_item(control, source, merge).is_some()) {}
                                    static_cast<void>(std::move(end).close());
                                });
        static_cast<void>(std::move(producer).close());
        std::move(producers).expect_empty("the main thread took the one producer");
    };
    static_cast<void>(cc::mint_merge<Merge>(eff::testing::test().alloc, Merge::producer_count::constant<1>(), body));
    return report;
}

// The stream whose pops the main thread runs, against a worker that pushes with no end.
[[nodiscard]] bench::Report run_pop_stream(bench::Spread const& spread, bench::Run run) {
    bench::Run const timed = time_stream(spread, std::move(run));
    RowControl control{};
    bench::Report report{};
    eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto body = [&control, &spread, &timed, &report, merge](auto&, auto consumer, auto producers) noexcept {
        auto const pop = [&control, source = ::fixy::to(consumer), merge]() noexcept {
            static_cast<void>(take_item(control, source, merge));
        };
        report = measure_beside(
            control, spread, timed, pop,
            [&control, owned = producers.take_last().expect("the worker has the one producer")]() mutable noexcept {
                auto end = std::move(owned);
                auto const target = ::fixy::to(end);
                Item next = 0;
                while (give_item(control, target, next))
                    ++next;
                static_cast<void>(std::move(end).close());
            });
        static_cast<void>(std::move(consumer).close());
        std::move(producers).expect_empty("the worker took the one producer");
    };
    static_cast<void>(cc::mint_merge<Merge>(eff::testing::test().alloc, Merge::producer_count::constant<1>(), body));
    return report;
}

// The pops of a consumer that waits, from Lanes lanes with no item.
template <std::uint32_t Lanes>
[[nodiscard]] bench::Report run_empty_pops(bench::Spread const& spread, bench::Run run) {
    using Empty = cc::MergeOf<Item, cc::LaneCells{4096}, cc::LaneCount{Lanes}>;
    bench::Run const timed = time_stream(spread, std::move(run));
    bench::Report report{};
    eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto body = [&timed, &report, merge](auto&, auto consumer, auto producers) noexcept {
        report = timed.measure([source = ::fixy::to(consumer), merge]() noexcept {
            ::fixy::Option<Item> item = source->try_pop(merge);
            bench::do_not_optimize(item);
        });
        static_cast<void>(std::move(consumer).close());
        for (std::uint32_t lane = 0; lane < Lanes; ++lane)
            static_cast<void>(producers.take_last().expect("the list has a producer for each lane").close());
        std::move(producers).expect_empty("the main thread took each producer");
    };
    static_cast<void>(
        cc::mint_merge<Empty>(eff::testing::test().alloc, Empty::producer_count::template constant<Lanes>(), body));
    return report;
}

// The single pops of one thread from a lane that holds a batch.  The merge has more lanes, so its
// consumer does not rest.
[[nodiscard]] bench::Report run_full_pops(bench::Spread const& spread, bench::Run run) {
    using Wide = cc::MergeOf<Item, cc::LaneCells{4096}, cc::LaneCount{4}>;
    bench::Run const timed = time_stream(spread, std::move(run)).batch(kStreamOps / kBatchItems);
    bench::Report report{};
    eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto body = [&timed, &report, merge](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the list has a producer for each lane");
        ::fixy::FixedArray<Item, kBatchItems> const items{};
        report =
            timed.measure([&items, source = ::fixy::to(consumer), target = ::fixy::to(producer), merge]() noexcept {
                ::fixy::View<Item const> rest = items.view();
                std::size_t const pushed = target->try_push_batch(rest);
                bench::do_not_optimize(pushed);
                Item sum = 0;
                for (std::size_t left = kBatchItems; left != 0; --left)
                    sum += source->try_pop(merge).value_or(1);
                bench::do_not_optimize(sum);
            });
        static_cast<void>(std::move(producer).close());
        for (std::uint32_t lane = 1; lane < 4; ++lane)
            static_cast<void>(producers.take_last().expect("the list has a producer for each lane").close());
        static_cast<void>(std::move(consumer).close());
        std::move(producers).expect_empty("the main thread took each producer");
    };
    static_cast<void>(cc::mint_merge<Wide>(eff::testing::test().alloc, Wide::producer_count::constant<4>(), body));
    return report;
}

// The single pushes of one thread into a lane with room.  One batch receive then empties the lane.
[[nodiscard]] bench::Report run_free_pushes(bench::Spread const& spread, bench::Run run) {
    bench::Run const timed = time_stream(spread, std::move(run)).batch(kStreamOps / kBatchItems);
    bench::Report report{};
    eff::cap::Nondet const merge = eff::testing::test().nondet;
    auto body = [&timed, &report, merge](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the main thread has the one producer");
        report = timed.measure([source = ::fixy::to(consumer), target = ::fixy::to(producer), merge]() noexcept {
            std::size_t pushed = 0;
            for (Item item = 0; item < kBatchItems; ++item)
                pushed += std::size_t{target->try_push(item)};
            bench::do_not_optimize(pushed);
            Item sum = 0;
            static_cast<void>(source->try_receive_batch(
                merge, [&sum](::fixy::View<Item const> items) noexcept { sum += *items.begin(); }));
            bench::do_not_optimize(sum);
        });
        static_cast<void>(std::move(producer).close());
        static_cast<void>(std::move(consumer).close());
        std::move(producers).expect_empty("the main thread took the one producer");
    };
    static_cast<void>(cc::mint_merge<Merge>(eff::testing::test().alloc, Merge::producer_count::constant<1>(), body));
    return report;
}

// The same pushes into the parked shape, whose ends notify a count.  It has no batch receive, so the main
// thread pops each item alone.
[[nodiscard]] bench::Report run_parked_pushes(bench::Spread const& spread, bench::Run run) {
    using Parked = cc::ParkedMergeOf<Item, cc::LaneCells{4096}, cc::LaneCount{1}>;
    using EndCtx =
        eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
    bench::Run const timed = time_stream(spread, std::move(run)).batch(kStreamOps / kBatchItems);
    bench::Report report{};
    EndCtx const ctx{eff::testing::bg()};
    auto body = [&timed, &report, &ctx](auto&, auto consumer, auto producers) noexcept {
        auto producer = producers.take_last().expect("the main thread has the one producer");
        report = timed.measure([&ctx, source = ::fixy::to(consumer), target = ::fixy::to(producer)]() noexcept {
            std::size_t pushed = 0;
            for (Item item = 0; item < kBatchItems; ++item)
                pushed += std::size_t{target->try_push(ctx, item)};
            bench::do_not_optimize(pushed);
            Item sum = 0;
            for (std::size_t left = kBatchItems; left != 0; --left)
                sum += source->try_pop(ctx).value_or(1);
            bench::do_not_optimize(sum);
        });
        static_cast<void>(std::move(producer).close(ctx));
        static_cast<void>(std::move(consumer).close(ctx));
        std::move(producers).expect_empty("the main thread took the one producer");
    };
    static_cast<void>(cc::mint_merge<Parked>(eff::testing::test().alloc, Parked::producer_count::constant<1>(), body));
    return report;
}

// The reports of the rows.
using RowReports = ::fixy::FixedList<bench::Report, 11>;

void keep_row(RowReports& reports, bench::Report report) noexcept {
    report.print_text();
    bench::add_report(reports, std::move(report));
}

int run_bench() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the slots, so each row is noisy\n");
    }
    if (spread.count() < 2) {
        bench::print("  the bench needs two slots at least, and the run has {}\n", spread.count());
        return 1;
    }
    RowReports reports{};
    keep_row(reports, run_trips<1>(spread, bench::Run{"merge trip, 1 item"}));
    keep_row(reports, run_trips<16>(spread, bench::Run{"merge trip, 16 items"}));
    keep_row(reports, run_trips<64>(spread, bench::Run{"merge trip, 64 items"}));
    keep_row(reports, run_trips<4096>(spread, bench::Run{"merge trip, 4096 items"}));
    keep_row(reports, run_push_stream(spread, bench::Run{"merge stream, push"}));
    keep_row(reports, run_pop_stream(spread, bench::Run{"merge stream, pop"}));
    keep_row(reports, run_empty_pops<1>(spread, bench::Run{"merge empty pop, 1 lane"}));
    keep_row(reports, run_empty_pops<4>(spread, bench::Run{"merge empty pop, 4 lanes"}));
    keep_row(reports, run_full_pops(spread, bench::Run{"merge full lane, 256 pops"}));
    keep_row(reports, run_free_pushes(spread, bench::Run{"merge free lane, 256 pushes"}));
    keep_row(reports, run_parked_pushes(spread, bench::Run{"parked free lane, 256 pushes"}));
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}

}  // namespace

int main() { return run_bench(); }
