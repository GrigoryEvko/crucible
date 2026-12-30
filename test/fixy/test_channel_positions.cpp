// The positions of the ends of a channel over a row of ends (the positions of
// fixy/concurrent/SpscRing.h).
//
// An end reads its position from the ring when it opens, and it gives nothing
// back when it ends.  So each case below opens one end after another on one
// channel, and the last end leaves at a different point of its work each time.
// The channel keeps the order of its items, it loses no item, and no consumer
// gets an item two times.
//
//   - The consumer of a wire ends after single pops, after a batch receive, and
//     with an early return out of its frame, on a ring that is empty, partly
//     full and full.
//   - The producer of a wire ends after single pushes and after a batch push that
//     met a full ring.  The next producer finds the free cells.
//   - A producer of a merge channel ends, and the pool opens the next one in its
//     lane.  It goes on after the items that the last one left in the lane.
//
// A merge channel has one consumer for its life.  test_merge_channel moves it from
// thread to thread in the middle of a walk.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/ProducerPool.h>
#include <foundation/Linear.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

using Item = std::uint64_t;

struct WireTag final {};
// A wire of this tag carries a stream, so it takes the ring over lines of items
// (fixy/concurrent/WireRing.h).
struct[[= cc::item_stream{}]] StreamTag final {};

inline constexpr std::size_t kCells = 16;
// A row of ends that is longer than some laps of the cells.
inline constexpr std::uint64_t kTurns = 400;

// The items that the producers of a case pushed and that its consumers got, and
// whether each item came at its place.  A push succeeds while fewer than Cells items
// wait, and no more than Most items wait at one time.
template <std::size_t Cells, std::size_t Most = Cells>
struct Stream {
    Item pushed = 0;
    Item taken = 0;
    bool is_right = true;

    void take(Item item) noexcept {
        is_right = is_right && item == taken;
        ++taken;
    }
    void take_run(::fixy::View<Item const> items) noexcept {
        for (Item const item : items)
            take(item);
    }
    // Pushes the next count items one by one, as many as the channel takes, and
    // checks the room that the producer sees.
    template <class Producer>
    void push_some(Producer& producer, std::uint64_t count) noexcept {
        for (std::uint64_t step = 0; step < count; ++step) {
            std::uint64_t const waiting = pushed - taken;
            bool const is_pushed = producer.try_push(pushed);
            is_right = is_right && (is_pushed ? waiting < Most : waiting >= Cells);
            if (is_pushed) ++pushed;
        }
    }
    // Pushes the next count items as one batch, with the same check.
    template <class Producer>
    void push_run(Producer& producer, std::uint64_t count) noexcept {
        ::fixy::FixedArray<Item, Cells> batch{};
        for (auto const at : batch.indices())
            batch.set(at, pushed + at.raw());
        ::fixy::View<Item const> rest = batch.view().prefix_up_to(count);
        std::uint64_t const waiting = pushed - taken;
        std::uint64_t const room = waiting < Cells ? Cells - waiting : 0;
        std::size_t const given = producer.try_push_batch(rest);
        is_right = is_right && given <= count && given >= ::fixy::min(room, count) && waiting + given <= Most;
        pushed += given;
    }
};

// How a consumer of a turn leaves its frame.
enum class Leave : std::uint8_t {
    after_single_pops,
    after_a_batch,
    with_an_early_return,
    with_no_receive,
};

// The work of one consumer: some receives, and then the end of the handle on the
// path that leave names.  Each path gives the token back.
template <class Consumer, std::size_t Cells, std::size_t Most>
[[nodiscard]] auto take_and_leave(Consumer consumer, Stream<Cells, Most>& stream, Leave leave,
                                  std::uint64_t count) noexcept {
    if (leave == Leave::with_no_receive) return std::move(consumer).release();
    for (std::uint64_t step = 0; step < count; ++step) {
        bool const has_item = stream.pushed != stream.taken;
        Item const none = ~Item{0};
        Item const item = consumer.try_pop().value_or(none);
        stream.is_right = stream.is_right && (item != none) == has_item;
        if (item == none) break;
        stream.take(item);
        if (leave == Leave::with_an_early_return && step == count / 2) return std::move(consumer).release();
    }
    if (leave == Leave::after_a_batch) {
        std::size_t const got =
            consumer.try_receive_batch([&stream](::fixy::View<Item const> items) noexcept { stream.take_run(items); })
                .match([](std::size_t given) noexcept { return given; },
                       [](cc::RingEmpty) noexcept { return std::size_t{0}; },
                       [](cc::StreamEnded) noexcept { return std::size_t{0}; });
        stream.is_right = stream.is_right && (got != 0 || stream.pushed == stream.taken);
    }
    return std::move(consumer).release();
}

// The path of a turn, so each path meets each filling of the ring.
[[nodiscard]] Leave leave_of(std::uint64_t turn) noexcept {
    switch (turn % 4) {
        case 0:
            return Leave::after_single_pops;
        case 1:
            return Leave::after_a_batch;
        case 2:
            return Leave::with_an_early_return;
        default:
            return Leave::with_no_receive;
    }
}

template <class Tag, std::size_t Cells>
void each_consumer_of_a_wire_goes_on(TestRunnerCtx const& test) {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, Tag>>();
    using Wire = cc::channel_t<Item, Cells, decltype(root)>;
    // The ring over lines can hold the 7 items of one line more.
    static_assert(Wire::ring_type::most_items
                  == Cells + (cc::traffic_of<Tag> == cc::WireTraffic::stream ? std::size_t{7} : std::size_t{0}));
    auto [producer_token, consumer_token] =
        perm::mint_permission_split<typename Wire::producer_tag, typename Wire::consumer_tag>(std::move(root));
    Wire channel{};
    Stream<Cells, Wire::ring_type::most_items> stream{};
    cc::with_producer(channel, std::move(producer_token),
                      [&channel, &stream, token = std::move(consumer_token)](auto producer) mutable noexcept {
                          for (std::uint64_t turn = 0; turn < kTurns; ++turn) {
                              stream.push_some(producer, turn * 7 % 19);
                              token =
                                  cc::with_consumer(channel, std::move(token), [&stream, turn](auto consumer) noexcept {
                                      return take_and_leave(std::move(consumer), stream, leave_of(turn), turn * 5 % 11);
                                  });
                          }
                          std::move(producer).close();
                          ::foundation::linear::drop(std::move(token));
                      });
    CRUCIBLE_TEST_ASSERT(test, stream.is_right);
    CRUCIBLE_TEST_ASSERT(test, stream.taken > 8 * Cells);
    pass(test, "  each_consumer_of_a_wire_goes_on: PASSED for {} items over {} cells\n", stream.taken, Cells);
}

template <class Tag, std::size_t Cells>
void each_producer_of_a_wire_goes_on(TestRunnerCtx const& test) {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, Tag>>();
    using Wire = cc::channel_t<Item, Cells, decltype(root)>;
    auto [producer_token, consumer_token] =
        perm::mint_permission_split<typename Wire::producer_tag, typename Wire::consumer_tag>(std::move(root));
    Wire channel{};
    Stream<Cells, Wire::ring_type::most_items> stream{};
    cc::with_consumer(
        channel, std::move(consumer_token),
        [&channel, &stream, token = std::move(producer_token)](auto consumer) mutable noexcept {
            for (std::uint64_t turn = 0; turn < kTurns; ++turn) {
                token = cc::with_producer(channel, std::move(token), [&stream, turn](auto producer) noexcept {
                    if (turn % 2 == 0) {
                        stream.push_some(producer, turn * 7 % 19);
                    } else {
                        stream.push_run(producer, turn * 7 % Cells);
                    }
                    return std::move(producer).release();
                });
                for (std::uint64_t step = 0; step < turn * 5 % 11 && stream.taken != stream.pushed; ++step)
                    stream.take(consumer.try_pop().value_or(~Item{0}));
            }
            ::foundation::linear::drop(std::move(consumer));
            ::foundation::linear::drop(std::move(token));
        });
    CRUCIBLE_TEST_ASSERT(test, stream.is_right);
    CRUCIBLE_TEST_ASSERT(test, stream.taken > 8 * Cells);
    pass(test, "  each_producer_of_a_wire_goes_on: PASSED for {} items over {} cells\n", stream.taken, Cells);
}

void each_producer_of_a_lane_goes_on(TestRunnerCtx const& test) {
    // One lane, so the pool opens each producer in the lane of the producer before it.
    using Shape = cc::Late<cc::MergeOf<Item, cc::LaneCells{kCells}, cc::LaneCount{1}>>;
    Stream<kCells> stream{};
    static_cast<void>(cc::mint_merge<Shape>(
        eff::testing::test().alloc, Shape::producer_count::constant<0, 1>(),
        [&stream](auto&, auto consumer, auto producers, auto pool) noexcept {
            std::move(producers).expect_empty("the channel starts with no producer");
            for (std::uint64_t turn = 0; turn < kTurns; ++turn) {
                auto producer = pool.open(kNondet).expect("the lane of the last producer is free");
                if (turn % 2 == 0) {
                    stream.push_some(producer, turn * 7 % 19);
                } else {
                    stream.push_run(producer, turn * 7 % kCells);
                }
                static_cast<void>(std::move(producer).close());
                // A batch receive publishes the tail, so the next producer sees each free cell.
                for (std::uint64_t step = 0; step < turn % 3; ++step) {
                    static_cast<void>(consumer.try_receive_batch(
                        kNondet, [&stream](::fixy::View<Item const> items) noexcept { stream.take_run(items); }));
                }
            }
            static_cast<void>(std::move(pool).close());
            static_cast<void>(std::move(consumer).close());
        }));
    CRUCIBLE_TEST_ASSERT(test, stream.is_right);
    CRUCIBLE_TEST_ASSERT(test, stream.taken > 8 * kCells);
    pass(test, "  each_producer_of_a_lane_goes_on: PASSED for {} items\n", stream.taken);
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    // Only the wire that states a stream takes the ring over lines (fixy/concurrent/WireRing.h).
    static_assert(cc::takes_stream_ring<Item, 64>);
    each_consumer_of_a_wire_goes_on<WireTag, kCells>(test);
    each_consumer_of_a_wire_goes_on<WireTag, 64>(test);
    each_consumer_of_a_wire_goes_on<StreamTag, 64>(test);
    each_producer_of_a_wire_goes_on<WireTag, kCells>(test);
    each_producer_of_a_wire_goes_on<WireTag, 64>(test);
    each_producer_of_a_wire_goes_on<StreamTag, 64>(test);
    each_producer_of_a_lane_goes_on(test);
    pass(test, "test_channel_positions: PASSED\n");
    return 0;
}
