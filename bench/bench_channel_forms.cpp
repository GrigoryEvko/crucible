// Microbench of the push and the pop of three channels on one thread: the wire
// and the lanes of fixy/concurrent/PermissionedChannel.h, and the merge channel of
// fixy/concurrent/MergeChannel.h.  The last row is the parked form of the lanes
// (fixy/concurrent/ParkedChannel.h).
//
// The row "merge channel push then pop" does not compare with a record of "merge push then
// pop".  That row ran a producer of a pool, which pushed through the lease of its lane.  With
// the same ring, the row over the merge channel takes about 3 ns less.
//
// Each row gives the latency of a push and the pop of the same item through
// the handles of one channel, which one thread holds in its own cache, with
// the sink of bench::do_not_optimize in each sample.  The multi-thread rows
// of bench_permissioned_channel.cpp and the tests of each form run the same
// calls on several threads.
//
// Places of a row
//   A channel lies on the stack in part, and the harness runs the row from a frame of the same
//   stack.  The core holds a load back when its low 12 address bits equal those of a store
//   before it (the start of a position of fixy/concurrent/SpscRing.h).  So the distance of the
//   two frames can slow a row, and each build has another distance.  Over 64 distances, the row
//   of the lanes took 21.9 ns in the middle, and 25 ns at one of them.  So each row runs at three
//   places, and the bench keeps the report with the middle p50.
//
// Each call is a function of its own, aligned to 64 bytes and never inlined,
// so the code of one row does not move against the code of another row, and
// the instructions of each call stand apart in the binary.  The codegen rows
// inline a push and a pop in one loop of the caller.  Each line gives the
// percentiles of one row in picoseconds, and the coefficient of variation in
// thousandths.  Each row is a report of the harness, so loop bench judges it.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkedChannel.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace cc = ::fixy::concurrent;
namespace perm = ::foundation::permissions;

using Item = std::uint64_t;
constexpr std::size_t kCapacity = 1024;
constexpr cc::LaneCount kLanes{2};

struct WireBenchTag {};
struct LanesBenchTag {};
struct ParkedLanesBenchTag {};

// A time in nanoseconds, as the nearest count of picoseconds.
[[nodiscard]] std::uint64_t picoseconds(double nanoseconds) noexcept {
    return static_cast<std::uint64_t>(nanoseconds * 1000.0 + 0.5);
}

// The reports of the four rows.
using RowReports = ::fixy::FixedList<bench::Report, 4>;

// Writes one line, the name of the row and the percentiles of its samples, and
// keeps the report for the JSON tail.
void keep_row(RowReports& reports, bench::Report measured) noexcept {
    bench::print("{}  p50={} ps  p99={} ps  p99.9={} ps  max={} ps  cv={} permille\n", measured.name.view(),
                 picoseconds(measured.pct.p50), picoseconds(measured.pct.p99), picoseconds(measured.pct.p99_9),
                 picoseconds(measured.pct.max), static_cast<std::uint64_t>(measured.pct.cv * 1000.0 + 0.5));
    bench::add_report(reports, std::move(measured));
}

// Runs a row with the frame of the harness Shift bytes farther down the stack.
template <std::size_t Shift, class Body>
[[nodiscard, gnu::noinline]] bench::Report run_shifted(::fixy::TextView name, Body const& body) noexcept {
    ::fixy::FixedArray<std::uint8_t, Shift> shift{};
    bench::do_not_optimize(shift);
    return bench::run(name, body);
}

// Runs a row at three places of the stack, and gives the report with the middle p50 (the places
// of a row).
template <class Body>
[[nodiscard]] bench::Report run_at_places(::fixy::TextView name, Body const& body) noexcept {
    bench::Report first = run_shifted<64>(name, body);
    bench::Report second = run_shifted<1344>(name, body);
    bench::Report third = run_shifted<2688>(name, body);
    bool const is_second_slower = second.pct.p50 > first.pct.p50;
    bool const is_third_slower = third.pct.p50 > first.pct.p50;
    if (is_second_slower != is_third_slower) return first;
    bool const is_third_past_second = third.pct.p50 > second.pct.p50;
    return is_second_slower == is_third_past_second ? std::move(second) : std::move(third);
}

// The item of a pop, or zero for no item.
[[nodiscard]] Item item_or_zero(::fixy::Option<Item> popped) noexcept {
    return std::move(popped).match([](Item item) noexcept { return item; }, []() noexcept { return Item{0}; });
}

// The item of a receive, or zero for no item.
[[nodiscard]] Item item_or_zero(cc::Received<Item> received) noexcept {
    return std::move(received).match([](Item item) noexcept { return item; },
                                     [](cc::RingEmpty) noexcept { return Item{0}; },
                                     [](cc::StreamEnded) noexcept { return Item{0}; });
}

template <class Producer>
[[gnu::noinline, gnu::aligned(64)]] bool push_once(Producer& producer, Item item) noexcept {
    return producer.try_push(item);
}

template <class Consumer>
[[gnu::noinline, gnu::aligned(64)]] Item pop_wire_once(Consumer& consumer) noexcept {
    return item_or_zero(consumer.try_pop());
}

template <class Consumer>
[[gnu::noinline, gnu::aligned(64)]] Item pop_merge_once(Consumer& consumer,
                                                        ::foundation::effects::cap::Nondet merge) noexcept {
    return item_or_zero(consumer.try_pop(merge));
}

template <class Consumer>
[[gnu::noinline, gnu::aligned(64)]] Item receive_lanes_once(Consumer& consumer) noexcept {
    return item_or_zero(consumer.try_receive());
}

template <class Producer>
[[gnu::noinline, gnu::aligned(64)]] bool push_parked_once(Producer& producer, ::fixy::BgLoadCtx const& ctx,
                                                          Item item) noexcept {
    return producer.try_push(ctx, item).is_ok();
}

template <class Consumer>
[[gnu::noinline, gnu::aligned(64)]] Item receive_parked_once(Consumer& consumer,
                                                             ::fixy::BgLoadCtx const& ctx) noexcept {
    return item_or_zero(consumer.try_receive(ctx));
}

// The codegen rows: a push and a pop inlined in one loop of the caller.
template <class Producer, class Consumer>
[[gnu::noinline, gnu::aligned(64)]] Item run_wire_rounds(Producer& producer, Consumer& consumer, Item rounds) noexcept {
    Item sum = 0;
    for (Item round = 0; round < rounds; ++round) {
        sum += producer.try_push(round) ? Item{1} : Item{0};
        sum += item_or_zero(consumer.try_pop());
    }
    return sum;
}

template <class Producer, class Consumer>
[[gnu::noinline, gnu::aligned(64)]] Item run_merge_rounds(Producer& producer, Consumer& consumer,
                                                          ::foundation::effects::cap::Nondet merge,
                                                          Item rounds) noexcept {
    Item sum = 0;
    for (Item round = 0; round < rounds; ++round) {
        sum += producer.try_push(round) ? Item{1} : Item{0};
        sum += item_or_zero(consumer.try_pop(merge));
    }
    return sum;
}

template <class First, class Second, class Consumer>
[[gnu::noinline, gnu::aligned(64)]] Item run_lanes_rounds(First& first, Second& second, Consumer& consumer,
                                                          Item rounds) noexcept {
    Item sum = 0;
    for (Item round = 0; round < rounds; ++round) {
        sum += first.try_push(round) ? Item{1} : Item{0};
        sum += second.try_push(round) ? Item{1} : Item{0};
        sum += item_or_zero(consumer.try_receive());
        sum += item_or_zero(consumer.try_receive());
    }
    return sum;
}

void report_wire(RowReports& reports) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireBenchTag>>();
    using Wire = cc::channel_t<Item, kCapacity, decltype(root)>;
    Wire channel{};
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<Wire::producer_tag, Wire::consumer_tag>(std::move(root));
    // The frame of the two ends opens before the row, and the row runs in its body.
    cc::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                  [&reports](auto producer, auto consumer) noexcept {
                      bench::Report row = run_at_places("wire push then pop", [producer_ref = ::fixy::to(producer),
                                                                               consumer_ref = ::fixy::to(consumer)] {
                          bool const is_pushed = push_once(*producer_ref, 7);
                          bench::do_not_optimize(is_pushed);
                          Item const item = pop_wire_once(*consumer_ref);
                          bench::do_not_optimize(item);
                      });
                      keep_row(reports, std::move(row));
                      bench::do_not_optimize(run_wire_rounds(producer, consumer, 64));
                      ::foundation::linear::drop(std::move(producer));
                      ::foundation::linear::drop(std::move(consumer));
                  });
}

// The merge holds the lanes of the lanes row: a producer has each lane, and the producer of the
// first lane pushes.
void report_merge(RowReports& reports) noexcept {
    using Shape = cc::MergeOf<Item, cc::LaneCells{kCapacity}, kLanes>;
    ::foundation::effects::cap::Nondet const merge = ::foundation::effects::testing::test().nondet;
    // The channel opens before the row, and the row runs in its body.
    static_cast<void>(cc::mint_merge<Shape>(
        ::foundation::effects::testing::test().alloc, Shape::producer_count::constant<2>(),
        [&reports, merge](auto&, auto consumer, auto producers) noexcept {
            auto idle = producers.take_last().expect("the list holds two producers");
            auto producer = producers.take_last().expect("the list holds two producers");
            bench::Report row =
                run_at_places("merge channel push then pop",
                              [producer_ref = ::fixy::to(producer), consumer_ref = ::fixy::to(consumer), merge] {
                                  bool const is_pushed = push_once(*producer_ref, 7);
                                  bench::do_not_optimize(is_pushed);
                                  Item const item = pop_merge_once(*consumer_ref, merge);
                                  bench::do_not_optimize(item);
                              });
            keep_row(reports, std::move(row));
            bench::do_not_optimize(run_merge_rounds(producer, consumer, merge, 64));
            static_cast<void>(std::move(producer).close());
            static_cast<void>(std::move(idle).close());
            static_cast<void>(std::move(consumer).close());
            std::move(producers).expect_empty("the list held two producers");
        }));
}

void report_lanes(RowReports& reports) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, LanesBenchTag>>();
    using Lanes = cc::channel_t<Item, kCapacity, decltype(root), kLanes>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = cc::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first_token, second_token] = parts.take_lanes().expect("the first take gives the first set");
    // The lend of a lane reads the schedule, so it takes the tag of Nondet.
    ::foundation::effects::cap::Nondet const lend = ::foundation::effects::testing::test().nondet;
    // The frame of each lane and the consumer frame open before the row, and
    // the row runs in the innermost body.
    auto first_lent = cc::with_producer(
        lend, std::move(first_token),
        [&channel, &reports, lend, second_token = std::move(second_token),
         consumer_perm = std::move(consumer_perm)](auto first) mutable noexcept {
            auto second_lent = cc::with_producer(
                lend, std::move(second_token),
                [&channel, &reports, &first, consumer_perm = std::move(consumer_perm)](auto second) mutable noexcept {
                    cc::with_consumer(
                        channel, std::move(consumer_perm), [&reports, &first, &second](auto consumer) noexcept {
                            bench::Report row =
                                run_at_places("lanes push into two lanes then two receives",
                                              [first_ref = ::fixy::to(first), second_ref = ::fixy::to(second),
                                               consumer_ref = ::fixy::to(consumer)] {
                                                  bool const is_first_pushed = push_once(*first_ref, 7);
                                                  bench::do_not_optimize(is_first_pushed);
                                                  bool const is_second_pushed = push_once(*second_ref, 8);
                                                  bench::do_not_optimize(is_second_pushed);
                                                  Item const first_item = receive_lanes_once(*consumer_ref);
                                                  bench::do_not_optimize(first_item);
                                                  Item const second_item = receive_lanes_once(*consumer_ref);
                                                  bench::do_not_optimize(second_item);
                                              });
                            keep_row(reports, std::move(row));
                            bench::do_not_optimize(run_lanes_rounds(first, second, consumer, 64));
                            ::foundation::linear::drop(std::move(consumer));
                        });
                });
            static_cast<void>(std::move(second_lent).expect("the pool lends the producer of the second lane"));
        });
    std::move(first_lent).expect("the pool lends the producer of the first lane");
}

// The parked lanes beside the plain lanes: each push notifies the count of
// items, and a receive notifies the count of room of its lane after it
// published the tail of the lane.  No thread waits, so each notify is one fence
// and one load.
void report_parked_lanes(RowReports& reports) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::lanes, ParkedLanesBenchTag>>();
    using Lanes = cc::ParkedChannel<cc::channel_t<Item, kCapacity, decltype(root), kLanes>>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<Lanes::producer_tag, Lanes::consumer_tag>(std::move(root));
    auto parts = cc::mint_lanes_channel<Lanes>(std::move(producer_root));
    auto& channel = parts.channel();
    auto [first_token, second_token] = parts.take_lanes().expect("the first take gives the first set");
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    ::foundation::effects::cap::Nondet const lend = ::foundation::effects::testing::test().nondet;
    auto measure = [&ctx, &reports](auto first, auto second, auto consumer) noexcept {
        bench::Report row =
            run_at_places("parked lanes push into two lanes then two receives", [&ctx, first, second, consumer] {
                bool const is_first_pushed = push_parked_once(*first, ctx, 7);
                bench::do_not_optimize(is_first_pushed);
                bool const is_second_pushed = push_parked_once(*second, ctx, 8);
                bench::do_not_optimize(is_second_pushed);
                Item const first_item = receive_parked_once(*consumer, ctx);
                bench::do_not_optimize(first_item);
                Item const second_item = receive_parked_once(*consumer, ctx);
                bench::do_not_optimize(second_item);
            });
        keep_row(reports, std::move(row));
    };
    // The parked channel lends with no refusal, so each door gives the result
    // of its body.
    cc::with_producer(lend, std::move(first_token),
                      [&channel, &ctx, &measure, lend, second_token = std::move(second_token),
                       token = std::move(consumer_perm)](auto first) mutable noexcept {
                          cc::with_producer(lend, std::move(second_token),
                                            [&channel, &ctx, &measure, first_ref = ::fixy::to(first),
                                             token = std::move(token)](auto second) mutable noexcept {
                                                cc::with_consumer(
                                                    channel, std::move(token),
                                                    [&ctx, &measure, first_ref,
                                                     second_ref = ::fixy::to(second)](auto consumer) noexcept {
                                                        measure(first_ref, second_ref, ::fixy::to(consumer));
                                                        std::move(consumer).close(ctx);
                                                    });
                                                std::move(second).close(ctx);
                                            });
                          std::move(first).close(ctx);
                      });
}

}  // namespace

int main() {
    RowReports reports{};
    report_wire(reports);
    report_merge(reports);
    report_lanes(reports);
    report_parked_lanes(reports);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
