// One producer whose items go to each of 1 to 15 consumers: the broadcast ring of
// fixy/concurrent/BroadcastRing.h, and beside it one wire channel of fixy/concurrent/
// PermissionedChannel.h for each consumer.  Two rows measure the ends of the broadcast channel.
//
// Ops
//   push    the main thread gives one item to each consumer: one push into the broadcast
//           ring, or one push into each wire
//   batch   the same with 16 items
//   Each consumer is a thread of its own, which reads its items in their cells.  An op that
//   finds no room waits with the spin hint.
//
// Phases of a row
//   1. The window: the main thread runs its op for kWindowNs and counts the items.
//   2. The latency: the consumers go on, and the main thread runs its op under Run::measure,
//      one op in each sample.  The report holds the wait for the slowest consumer.
//
// Rows of the channel
//   The two ends of a broadcast channel of fixy/concurrent/BroadcastChannel.h stand on the main
//   thread, with no other thread.  One op moves 256 items.  The measured end moves each item alone,
//   and the other end moves them as one batch.  Each push finds room and each receive finds an item,
//   so the rows show the shortest path of each end.
//     channel, 256 pushes
//     channel, 256 receives
//
// Slot k of the spread holds thread k, and slot 0 is the main thread.  On a host with eight
// cores in an L3 group, the first seven consumers share the group of the main thread, and the
// others do not.  The bench states 16 cores:
//     python3 utils/bin/loop bench bench_broadcast_ring

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/BroadcastChannel.h>
#include <fixy/concurrent/BroadcastRing.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/core/Record.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

using Starter = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
using Item = std::uint64_t;
using Items = ::fixy::View<Item const>;

constexpr std::size_t kCapacity = 1024;
constexpr std::size_t kBatch = 16;
constexpr std::uint64_t kWindowNs = 200000000;
constexpr std::uint64_t kOpsPerClock = 256;
constexpr ::fixy::FixedArray<Item, kBatch> kItems{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

// The state that the threads of one row share.  The main thread owns it, and it outlives each
// consumer of the row.
struct alignas(64) RowControl {
    ::fixy::Atomic<std::uint32_t> ready{0};
    alignas(64)::fixy::Atomic<bool> should_stop{false};
};

// The row of one form: the slots of its threads, its state, and the items of one op.
struct Row {
    bench::Spread const& spread;
    RowControl& control;
    ::fixy::TextView form;
    std::size_t consumers;
    std::size_t items_of_an_op;
};

// The result of one row: the items that each consumer got in one second, in hundredths of a
// million, and the latency of one op.
struct RowResult {
    std::uint64_t centi_mops = 0;
    bench::Report latency{};
};

// The body of each visit: it adds the items to sum.
[[nodiscard]] auto add_to(Item& sum) noexcept {
    return [&sum](Items items) noexcept {
        for (Item const item : items)
            sum += item;
    };
}

// Gives each item of rest to one ring.  push_some of its producer gives the first items and
// tells their count.
template <class Producer>
[[gnu::always_inline]] inline void push_each(Producer& producer, Items rest) noexcept {
    for (;;) {
        rest = rest.suffix_after(producer.push_some(rest));
        if (rest.size() == 0) return;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// One op of a row: the producers of the row, which push(items) serves, and the items.
template <class Producers>
struct OneOp final {
    Producers producers;
    Items items;

    void operator()() noexcept { producers.push(items); }
};

// Runs the reader on the thread of a slot until the row stops, and continuation beside it.
template <class Reader, class Continuation>
[[nodiscard]] RowResult run_beside_reader(Row const& row, std::size_t slot, Reader reader,
                                          Continuation continuation) noexcept {
    ::fixy::CpuIndex const cpu = row.spread.of_slot(bench::ThreadSlot{static_cast<std::uint32_t>(slot)})
                                     .expect("a row has at most the slots of the spread");
    ::fixy::thread::ThreadOptions const options{
        .name = "bench-reader",
        .affinity = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a spread has a mask"),
    };
    auto values = ::fixy::thread::run_beside(
                      Starter{eff::testing::bg()}, options,
                      [&control = row.control, own = std::move(reader)]() mutable noexcept {
                          Item sum = 0;
                          static_cast<void>(control.ready.fetch_add_acq_rel(1));
                          while (!control.should_stop.load_acquire())
                              own.read(sum);
                          bench::do_not_optimize(sum);
                          std::move(own).end_reads();
                      },
                      std::move(continuation))
                      .expect("the thread door starts a consumer of a row");
    return std::move(values.at(::foundation::core::index<1>()));
}

// The two phases of the main thread.  It owns the producers of the row, and it ends them after
// the last op.
template <class Producers>
[[nodiscard]] RowResult measure_main(Row const& row, Producers producers) noexcept {
    while (row.control.ready.load_acquire() < row.consumers)
        CRUCIBLE_SPIN_PAUSE;
    OneOp<Producers> op{std::move(producers), kItems.view().prefix_up_to(row.items_of_an_op)};
    ::fixy::CpuIndex const main_cpu = row.spread.of_slot(bench::kMeasuringSlot).expect("a spread has a slot");
    RowResult result{};
    {
        bench::CoreHold const hold{main_cpu};
        ::fixy::InitLoadCtx const startup{eff::testing::init()};
        auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(startup);
        auto const now = [&clock]() noexcept {
            return clock.read(eff::testing::test().nondet).expect("a read of the monotonic clock").peek();
        };
        std::uint64_t ops = 0;
        std::uint64_t const start = now();
        std::uint64_t end = start;
        while (end - start < kWindowNs) {
            for (std::uint64_t count = 0; count < kOpsPerClock; ++count)
                op();
            ops += kOpsPerClock;
            end = now();
        }
        result.centi_mops = ops * row.items_of_an_op * 100000 / (end - start);
    }
    ::fixy::FixedText<96> name{};
    static_cast<void>(::fixy::format(name, "{} {} to {} consumers", row.form,
                                     row.items_of_an_op == 1 ? ::fixy::TextView{"push"} : ::fixy::TextView{"batch"},
                                     row.consumers));
    bench::Run run{name};
    result.latency = run.core(main_cpu).batch(1).samples(200000).warmup(10000).max_wall_ms(500).measure(op);
    row.control.should_stop.store_release(true);
    std::move(op.producers).end();
    return result;
}

// The owner of a broadcast ring: it makes the proof of a side for one call.
struct RingOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
};
using Ring = cc::BroadcastRing<Item, kCapacity, RingOwner>;

struct BroadcastReader final {
    Ring& ring;
    Ring::ConsumerPosition own;

    void read(Item& sum) noexcept {
        static_cast<void>(ring.try_visit_proven(RingOwner::prove<Ring::consumer_proof>(), own, add_to(sum)));
    }
    void end_reads() && noexcept { ring.end_consumer_proven(RingOwner::prove<Ring::consumer_proof>(), std::move(own)); }
};

struct BroadcastProducer final {
    Ring& ring;
    Ring::ProducerPosition own;

    [[nodiscard]] std::size_t push_some(Items rest) noexcept {
        if (rest.size() != 1) return ring.try_push_batch_proven(RingOwner::prove<Ring::producer_proof>(), own, rest);
        return ring.try_push_proven(RingOwner::prove<Ring::producer_proof>(), own, *rest.begin()) ? 1 : 0;
    }
    void push(Items items) noexcept { push_each(*this, items); }
    void end() && noexcept { ring.end_producer_proven(RingOwner::prove<Ring::producer_proof>(), std::move(own)); }
};

template <std::size_t Left>
[[nodiscard]] RowResult run_broadcast(Row const& row, Ring& ring) noexcept {
    if constexpr (Left == 0) {
        return measure_main(row, BroadcastProducer{ring, ring.open_producer(RingOwner::prove<Ring::producer_proof>())});
    } else {
        BroadcastReader reader{ring, ring.open_next_consumer(RingOwner::prove<Ring::consumer_proof>())};
        return run_beside_reader(row, row.consumers - Left + 1, std::move(reader),
                                 [&row, &ring]() noexcept { return run_broadcast<Left - 1>(row, ring); });
    }
}

template <class Consumer>
struct WireReader final {
    Consumer consumer;

    void read(Item& sum) noexcept { static_cast<void>(consumer.try_receive_batch(add_to(sum))); }
    void end_reads() && noexcept { ::foundation::linear::drop(std::move(consumer)); }
};

struct WireTag {};

// The producers of the wires that are open: the one of the last wire, and those before it.
struct NoWires final {
    void push(Items /*items*/) noexcept {}
    void end() && noexcept {}
};
template <class Before, class Producer>
struct OpenWires final {
    Before before;
    Producer last;

    [[nodiscard]] std::size_t push_some(Items rest) noexcept {
        if (rest.size() != 1) return last.try_push_batch(rest);
        return last.try_push(*rest.begin()) ? 1 : 0;
    }
    void push(Items items) noexcept {
        before.push(items);
        push_each(*this, items);
    }
    void end() && noexcept {
        ::foundation::linear::drop(std::move(last));
        std::move(before).end();
    }
};

// Opens a wire for each consumer that is left.
template <std::size_t Left, class Before>
[[nodiscard]] RowResult run_wires(Row const& row, Before before) noexcept {
    if constexpr (Left == 0) {
        return measure_main(row, std::move(before));
    } else {
        auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
        using Wire = cc::channel_t<Item, kCapacity, decltype(root)>;
        Wire wire{};
        auto [producer_token, consumer_token] =
            perm::mint_permission_split<typename Wire::producer_tag, typename Wire::consumer_tag>(std::move(root));
        RowResult result{};
        cc::with_ends(wire, std::move(producer_token), std::move(consumer_token),
                      [&row, &result, held = std::move(before)](auto producer, auto consumer) mutable noexcept {
                          OpenWires<Before, decltype(producer)> open{std::move(held), std::move(producer)};
                          result = run_beside_reader(row, row.consumers - Left + 1,
                                                     WireReader<decltype(consumer)>{std::move(consumer)},
                                                     [&row, own = std::move(open)]() mutable noexcept {
                                                         return run_wires<Left - 1>(row, std::move(own));
                                                     });
                      });
        return result;
    }
}

// The ends of the broadcast channel with one consumer, both on the main thread.  One op moves
// kRoundItems items, each one alone on the measured side and as one batch on the other side.
enum class MeasuredEnd : std::uint8_t {
    producer,
    consumer,
};
constexpr std::size_t kRoundItems = 256;
using Channel = cc::BroadcastOf<Item, cc::LaneCells{kCapacity}, cc::LaneCount{1}>;

template <MeasuredEnd Measured>
[[nodiscard]] bench::Report run_ends(bench::Spread const& spread, bench::Run run) noexcept {
    bench::Run const timed = std::move(run)
                                 .core(spread.of_slot(bench::kMeasuringSlot).expect("a spread has a slot"))
                                 .batch(16)
                                 .samples(5000)
                                 .warmup(200)
                                 .max_wall_ms(1000);
    bench::Report report{};
    auto body = [&timed, &report](auto&, auto producer, auto consumers) noexcept {
        auto consumer = consumers.take_last().expect("the channel has one consumer");
        ::fixy::FixedArray<Item, kRoundItems> const items{};
        report = timed.measure([&items, target = ::fixy::to(producer), source = ::fixy::to(consumer)]() noexcept {
            Item sum = 0;
            if constexpr (Measured == MeasuredEnd::producer) {
                std::size_t pushed = 0;
                for (Item item = 0; item < kRoundItems; ++item)
                    pushed += std::size_t{target->try_push(item)};
                bench::do_not_optimize(pushed);
                static_cast<void>(source->try_receive_batch([&sum](Items got) noexcept { sum += *got.begin(); }));
            } else {
                Items rest = items.view();
                std::size_t const pushed = target->try_push_batch(rest);
                bench::do_not_optimize(pushed);
                for (std::size_t left = kRoundItems; left != 0; --left)
                    source->try_receive().match([&sum](Item item) noexcept { sum += item + 1; },
                                                [](cc::RingEmpty) noexcept {}, [](cc::StreamEnded) noexcept {});
            }
            bench::do_not_optimize(sum);
        });
        static_cast<void>(std::move(consumer).close());
        static_cast<void>(std::move(producer).close());
        std::move(consumers).expect_empty("the main thread took the one consumer");
    };
    static_cast<void>(
        cc::mint_broadcast<Channel>(eff::testing::test().alloc, Channel::consumer_count::constant<1>(), body));
    return report;
}

using RowReports = ::fixy::FixedList<bench::Report, 22>;

template <std::size_t Consumers>
void report_consumers(RowReports& reports, bench::Spread const& spread) noexcept {
    if (spread.count() < Consumers + 1) {
        bench::print("  the rows of {} consumers need {} slots, and the run has {}\n", Consumers, Consumers + 1,
                     spread.count());
        return;
    }
    auto const keep = [&reports](RowResult result) noexcept {
        bench::print("  {}.{}{} M items/s to each consumer\n", result.centi_mops / 100, result.centi_mops % 100 / 10,
                     result.centi_mops % 10);
        result.latency.print_text();
        bench::add_report(reports, std::move(result.latency));
    };
    for (std::size_t const items : ::fixy::FixedArray<std::size_t, 2>{std::size_t{1}, kBatch}) {
        {
            RowControl control{};
            Ring ring{eff::testing::test().alloc, cc::BroadcastConsumerCount::constant<Consumers>()};
            keep(run_broadcast<Consumers>(Row{spread, control, "broadcast", Consumers, items}, ring));
        }
        RowControl control{};
        keep(run_wires<Consumers>(Row{spread, control, "wires", Consumers, items}, NoWires{}));
    }
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim)
        bench::print("  No claimed core.  Other work can use the CPUs of the slots, so each row is noisy\n");
    RowReports reports{};
    auto const keep = [&reports](bench::Report report) noexcept {
        report.print_text();
        bench::add_report(reports, std::move(report));
    };
    keep(run_ends<MeasuredEnd::producer>(spread, bench::Run{"channel, 256 pushes"}));
    keep(run_ends<MeasuredEnd::consumer>(spread, bench::Run{"channel, 256 receives"}));
    report_consumers<1>(reports, spread);
    report_consumers<2>(reports, spread);
    report_consumers<4>(reports, spread);
    report_consumers<8>(reports, spread);
    report_consumers<15>(reports, spread);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
