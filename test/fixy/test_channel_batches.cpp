// The batch doors of the ends of a wire and of a merge (the batches of
// fixy/concurrent/PermissionedChannel.h).
//
//   - A batch push into a channel with too little room keeps its rest in the
//     View of the caller, and a push of that View again sends no item two
//     times.
//   - A batch receive lends the items in the order of the pushes, also when the
//     program mixes it with the calls of one item.  One receive lends at most
//     the visit_bound of the ring, over all its bodies, and no body gets an
//     empty View.
//   - An empty channel with a live producer gives NoItem::Empty.  After the end
//     of the last producer, each receive gives the items that are left, and
//     then NoItem::Closed.
//   - Items that wrap come in two receives: one up to the end of the cells, and
//     the next one from their start.  The walk starts at each offset.  A close
//     with such items in the ring loses none of them.
//   - Two producers meet a full lane while a body runs.  Each one pushes its
//     rest after the body returned, and no item is lost.
//   - Two producers push and close while a body runs.  Each item arrives before
//     the end of the stream, in the order of its producer.
//   - Producers on threads of their own, 1, 2, 4 and 16 of them, push their
//     items in batches of 1 to 40 items and then close.  The consumer receives
//     batches until the end.  It gets each item one time, the items of each
//     producer in the order of their pushes, and NoItem::Closed only after the
//     last item.
//
// A thread that waits for another parks on an event count, so a thread whose
// peer does not run sleeps in the kernel.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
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
using WorkerCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
// A wait spins for 2 us, and then it parks (fixy/concurrent/EventCount.h).
using WaitPolicy = cc::SpinThenPark<2000>;

struct WireTag final {};
struct MergeTag final {};
struct ThreadedTag final {};

// ── The walks on one thread ────────────────────────────────────────────

// The wire and each lane of the walks have 16 cells, so one receive lends at
// most 4 items.
inline constexpr std::size_t kCells = 16;
inline constexpr std::size_t kBound = 4;

// The items of one receive, or the reason why it gave none.
struct Taken {
    ::fixy::FixedList<Item, kBound> items{};
    ::fixy::Option<cc::NoItem> end{::fixy::none};
};

// One batch receive.  The tag is the tag of Nondet for a merge, and absent for
// a wire.  The receive gives the count of the items of all its bodies, and no
// body gets an empty View.
template <class Consumer, class... Tag>
[[nodiscard]] Taken receive(Consumer& consumer, Tag... tag) noexcept {
    Taken taken{};
    bool has_empty_view = false;
    ::fixy::Result<std::size_t, cc::NoItem> received =
        consumer.try_receive_batch(tag..., [&taken, &has_empty_view](::fixy::View<Item const> items) noexcept {
            has_empty_view = has_empty_view || items.size() == 0;
            for (Item const item : items)
                static_cast<void>(taken.items.append(item).expect("one receive lends at most the bound of a visit"));
        });
    std::size_t const count = std::move(received).match([](std::size_t given) noexcept { return given; },
                                                        [&taken](cc::NoItem end) noexcept {
                                                            taken.end = ::fixy::some(end);
                                                            return std::size_t{0};
                                                        });
    CRUCIBLE_FATAL_INVARIANT(count == taken.items.size() && !has_empty_view);
    return taken;
}

// True when a receive gave exactly the items of expected, in order.
template <std::size_t Count>
[[nodiscard]] bool holds(Taken const& taken, ::fixy::FixedArray<Item, Count> const& expected) noexcept {
    return taken.end.is_none() && ::fixy::equal(taken.items.view(), expected.view());
}

[[nodiscard]] bool gives(Taken const& taken, cc::NoItem end) noexcept {
    return taken.items.size() == 0 && taken.end == ::fixy::some(end);
}

// The walk of one producer and one consumer.  The two forms give the same
// items.
struct WalkBatches {
    template <class Producer, class Consumer, class... Tag>
    [[nodiscard]] static bool walk(Producer producer, Consumer& consumer, Tag... tag) noexcept {
        bool is_right = gives(receive(consumer, tag...), cc::NoItem::Empty);

        // 13 single pushes leave three free cells, so three items of the batch
        // go in, and the rest waits in the View.
        for (Item item = 0; item < 13; ++item)
            is_right = is_right && producer.try_push(item);
        ::fixy::FixedArray<Item, 6> const batch{13, 14, 15, 16, 17, 18};
        ::fixy::View<Item const> rest = batch.view();
        is_right = is_right && producer.try_push_batch(rest) == 3 && rest.size() == 3;
        is_right = is_right && producer.try_push_batch(rest) == 0 && rest.size() == 3;

        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 4>{0, 1, 2, 3});
        is_right = is_right && consumer.try_pop(tag...).value_or(0) == 4;
        // A single pop of a merge can defer the publish of its tail, and the
        // next receive publishes it with its own.
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 4>{5, 6, 7, 8});
        is_right = is_right && producer.try_push_batch(rest) == 3 && rest.size() == 0;
        is_right = is_right && producer.try_push_batch(rest) == 0;
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 4>{9, 10, 11, 12});
        // The end of the cells is after item 15.
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 3>{13, 14, 15});
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 3>{16, 17, 18});
        is_right = is_right && gives(receive(consumer, tag...), cc::NoItem::Empty);

        // The end of the producer comes before the receives, and each item
        // comes before the end of the stream.
        ::fixy::FixedArray<Item, 5> const last{19, 20, 21, 22, 23};
        ::fixy::View<Item const> left = last.view();
        is_right = is_right && producer.try_push_batch(left) == 5;
        std::move(producer).close();
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 4>{19, 20, 21, 22});
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 1>{23});
        is_right = is_right && gives(receive(consumer, tag...), cc::NoItem::Closed);
        return is_right && gives(receive(consumer, tag...), cc::NoItem::Closed);
    }
};

// Fills the 16 cells from each offset and receives them.  Each receive ends at
// the bound of a visit, at the end of the cells or at the last item, and the
// items keep their order over the wrap.
struct WalkEachOffset {
    template <class Producer, class Consumer, class... Tag>
    [[nodiscard]] static bool walk(Producer producer, Consumer& consumer, Tag... tag) noexcept {
        bool is_right = true;
        Item next_pushed = 0;
        Item next_taken = 0;
        for (std::size_t offset = 0; offset < kCells; ++offset) {
            ::fixy::FixedArray<Item, kCells> batch{};
            for (::fixy::Index<kCells> const at : batch.indices())
                batch.set(at, next_pushed + at.raw());
            ::fixy::View<Item const> rest = batch.view();
            is_right = is_right && producer.try_push_batch(rest) == kCells && rest.size() == 0;
            next_pushed += kCells;
            std::size_t left = kCells;
            std::size_t place = offset;
            while (is_right && left != 0) {
                Taken const taken = receive(consumer, tag...);
                std::size_t const expected = ::fixy::min(::fixy::min(kBound, left), kCells - place);
                is_right = taken.end.is_none() && taken.items.size() == expected;
                for (Item const item : taken.items.view()) {
                    is_right = is_right && item == next_taken;
                    ++next_taken;
                }
                left -= expected;
                place = (place + expected) % kCells;
            }
            // One more item moves the start of the next round by one cell.
            is_right = is_right && producer.try_push(next_pushed);
            Taken const single = receive(consumer, tag...);
            is_right = is_right && holds(single, ::fixy::FixedArray<Item, 1>{next_taken});
            ++next_pushed;
            ++next_taken;
        }
        std::move(producer).close();
        return is_right && gives(receive(consumer, tag...), cc::NoItem::Closed);
    }
};

// Closes the stream with five items in the ring that wrap: two lie before the end of
// the cells and three from their start.  Each receive after the close gives one part,
// and the end of the stream comes after the last item.
struct WalkCloseOverTheWrap {
    template <class Producer, class Consumer, class... Tag>
    [[nodiscard]] static bool walk(Producer producer, Consumer& consumer, Tag... tag) noexcept {
        bool is_right = true;
        for (Item item = 0; item < 14; ++item)
            is_right = is_right && producer.try_push(item);
        for (Item item = 0; item < 14; ++item)
            is_right = is_right && consumer.try_pop(tag...) == ::fixy::some(item);
        ::fixy::FixedArray<Item, 5> const last{14, 15, 16, 17, 18};
        ::fixy::View<Item const> left = last.view();
        is_right = is_right && producer.try_push_batch(left) == 5;
        std::move(producer).close();
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 2>{14, 15});
        is_right = is_right && holds(receive(consumer, tag...), ::fixy::FixedArray<Item, 3>{16, 17, 18});
        is_right = is_right && gives(receive(consumer, tag...), cc::NoItem::Closed);
        return is_right && gives(receive(consumer, tag...), cc::NoItem::Closed);
    }
};

// Runs a walk on the two ends of a wire.
template <class Walk>
[[nodiscard]] bool walk_a_wire() noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::wire, WireTag>>();
    using Wire = cc::channel_t<Item, kCells, decltype(root)>;
    static_assert(Wire::ring_type::visit_bound == kBound);
    auto [producer_perm, consumer_perm] =
        perm::mint_permission_split<typename Wire::producer_tag, typename Wire::consumer_tag>(std::move(root));
    Wire channel{};
    return cc::with_ends(channel, std::move(producer_perm), std::move(consumer_perm),
                         [](auto producer, auto consumer) noexcept {
                             bool const is_right = Walk::walk(std::move(producer), consumer);
                             ::foundation::linear::drop(std::move(consumer));
                             return is_right;
                         });
}

// Runs a walk on one producer and the consumer of a merge of three lanes.
template <class Walk>
[[nodiscard]] bool walk_a_merge() noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::merge, MergeTag>>();
    using Merge = cc::channel_t<Item, kCells, decltype(root), cc::LaneCount{3}>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<typename Merge::producer_tag, typename Merge::consumer_tag>(std::move(root));
    Merge channel{std::move(producer_root)};
    return cc::with_consumer(channel, std::move(consumer_perm), [&channel](auto consumer) noexcept {
        return cc::with_producer(channel, kNondet,
                                 [owned = std::move(consumer)](auto producer) mutable noexcept {
                                     bool const is_right = Walk::walk(std::move(producer), owned, kNondet);
                                     ::foundation::linear::drop(std::move(owned));
                                     return is_right;
                                 })
            .value_or(false);
    });
}

void the_batches_keep_the_order(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, walk_a_wire<WalkBatches>());
    CRUCIBLE_TEST_ASSERT(test, walk_a_merge<WalkBatches>());
    pass(test, "  the_batches_keep_the_order: PASSED for a wire and a merge\n");
}

void a_run_ends_at_the_end_of_the_cells(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, walk_a_wire<WalkEachOffset>());
    CRUCIBLE_TEST_ASSERT(test, walk_a_merge<WalkEachOffset>());
    CRUCIBLE_TEST_ASSERT(test, walk_a_wire<WalkCloseOverTheWrap>());
    CRUCIBLE_TEST_ASSERT(test, walk_a_merge<WalkCloseOverTheWrap>());
    pass(test, "  a_run_ends_at_the_end_of_the_cells: PASSED for each offset of {} cells\n", kCells);
}

// ── The producers on threads of their own ──────────────────────────────

inline constexpr std::size_t kMostProducers = 16;
using ProducerCount = ::fixy::thread::BesideCount<kMostProducers>;

// The item of a producer: its index in the high word and its place in the low
// word.
[[nodiscard]] Item item_of(std::uint64_t producer, std::uint64_t place) noexcept { return (producer << 32) | place; }

// What the consumer saw: the items, whether each one came at the next place of
// its producer, and whether the stream ended.
template <std::size_t Producers>
struct Seen {
    ::fixy::FixedArray<std::uint64_t, Producers> next{};
    std::uint64_t received = 0;
    bool is_in_order = true;
    bool is_closed = false;

    void take(::fixy::View<Item const> items) noexcept {
        for (Item const item : items) {
            auto const producer = ::fixy::Index<Producers>::check(item >> 32).expect("an item names its producer");
            is_in_order = is_in_order && (item & 0xFFFFFFFFu) == next.at(producer);
            next.set(producer, next.at(producer) + 1);
            ++received;
        }
    }
};

// One batch receive that waits on events while the channel is empty and open.
// At the end of the stream it marks seen as closed.
template <class Consumer, std::size_t Producers, class Body>
void receive_next(::fixy::BgLoadCtx const& bg, cc::EventCount& events, Consumer& consumer, Seen<Producers>& seen,
                  Body const& body) noexcept {
    cc::wait_for<WaitPolicy>(bg, events, consumer, [&seen, &body](Consumer& lent) noexcept {
        return lent.try_receive_batch(kNondet, body)
            .match([](std::size_t /*count*/) noexcept { return true; },
                   [&seen](cc::NoItem end) noexcept {
                       seen.is_closed = end == cc::NoItem::Closed;
                       return seen.is_closed;
                   });
    });
}

// Runs a copy of feed(bg, producer end, index) on a thread for each producer,
// and drain(bg, consumer end) on the calling thread, over a merge with a lane
// of Cells cells for each producer.  It gives the result of drain.
template <std::size_t Cells, std::size_t Producers, class Feed, class Drain>
[[nodiscard]] auto run_a_merge(Feed const& feed, Drain const& drain) noexcept {
    auto root = perm::mint_permission_root<cc::channel_tag::Whole<cc::ChannelForm::merge, ThreadedTag>>();
    using Merge = cc::channel_t<Item, Cells, decltype(root), cc::LaneCount{Producers}>;
    auto [producer_root, consumer_perm] =
        perm::mint_permission_split<typename Merge::producer_tag, typename Merge::consumer_tag>(std::move(root));
    Merge channel{std::move(producer_root)};
    return cc::with_consumer(channel, std::move(consumer_perm), [&channel, &feed, &drain](auto consumer) noexcept {
        return ::fixy::thread::run_beside_each(
                   WorkerCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                   ProducerCount::check(Producers).expect("the count of producers is at most the bound"),
                   [&channel, feed](::fixy::thread::BesideIndex index) noexcept {
                       ::fixy::BgLoadCtx const bg{eff::testing::bg()};
                       std::uint64_t const producer = index.raw();
                       static_cast<void>(cc::with_producer(channel, kNondet, [&feed, &bg, producer](auto end) noexcept {
                                             feed(bg, std::move(end), producer);
                                         }).expect("the merge lends a lane to each producer"));
                   },
                   [owned = std::move(consumer), &drain]() mutable noexcept {
                       ::fixy::BgLoadCtx const bg{eff::testing::bg()};
                       auto const result = drain(bg, owned);
                       ::foundation::linear::drop(std::move(owned));
                       return result;
                   })
            .expect("the host starts the threads of the test");
    });
}

// ── Producers that act while a body runs ───────────────────────────────

// What the producers do while the first body of the consumer runs.
enum class InBody : std::uint8_t {
    // Each lane is full, so each push is refused.  The producer pushes its rest
    // after the body returned, and then it closes.
    meets_a_full_lane,
    // Each lane has room, so each producer pushes its rest and closes.
    pushes_and_closes,
};

// The steps of the producers and of the consumer.  Each change notifies events.
struct Steps {
    ::fixy::Atomic<std::uint64_t> filled{0};
    ::fixy::Atomic<bool> is_in_body{false};
    ::fixy::Atomic<std::uint64_t> acted{0};
    ::fixy::Atomic<std::uint64_t> wrong{0};
    cc::EventCount events{};
};

template <InBody Act>
[[nodiscard]] bool producers_act_in_a_body() noexcept {
    constexpr std::size_t producers = 2;
    // The items before the body fill a lane of 16 cells, or leave room for the
    // items of the body.
    constexpr std::size_t before = Act == InBody::meets_a_full_lane ? kCells : 2;
    constexpr std::size_t during = 6;
    Steps steps{};
    auto const feed = [&steps](::fixy::BgLoadCtx const& bg, auto end, std::uint64_t producer) noexcept {
        ::fixy::FixedArray<Item, before + during> items{};
        for (::fixy::Index<before + during> const at : items.indices())
            items.set(at, item_of(producer, at.raw()));
        ::fixy::View<Item const> first = items.view().prefix_up_to(before);
        ::fixy::View<Item const> rest = items.view().suffix_after(before);
        bool is_right = end.try_push_batch(first) == before;
        static_cast<void>(steps.filled.fetch_add_acq_rel(1));
        steps.events.notify_all(bg);
        cc::wait_for<WaitPolicy>(bg, steps.events, [&steps]() noexcept { return steps.is_in_body.load_acquire(); });

        std::size_t const pushed = end.try_push_batch(rest);
        if constexpr (Act == InBody::meets_a_full_lane) {
            is_right = is_right && pushed == 0 && rest.size() == during;
            static_cast<void>(steps.acted.fetch_add_acq_rel(1));
            steps.events.notify_all(bg);
            while (rest.size() != 0) {
                std::size_t taken = 0;
                cc::wait_for<WaitPolicy>(bg, steps.events, [&end, rest, &taken]() noexcept {
                    ::fixy::View<Item const> left = rest;
                    taken = end.try_push_batch(left);
                    return taken != 0;
                });
                rest = rest.suffix_after(taken);
                steps.events.notify_all(bg);
            }
            std::move(end).close();
        } else {
            is_right = is_right && pushed == during && rest.size() == 0;
            std::move(end).close();
            static_cast<void>(steps.acted.fetch_add_acq_rel(1));
        }
        if (!is_right) static_cast<void>(steps.wrong.fetch_add_acq_rel(1));
        steps.events.notify_all(bg);
    };
    auto const drain = [&steps](::fixy::BgLoadCtx const& bg, auto& consumer) noexcept {
        cc::wait_for<WaitPolicy>(bg, steps.events,
                                 [&steps]() noexcept { return steps.filled.load_acquire() == producers; });
        Seen<producers> seen{};
        while (!seen.is_closed) {
            // The first body waits until each producer acted.
            receive_next(bg, steps.events, consumer, seen,
                         [&steps, &bg, &seen](::fixy::View<Item const> items) noexcept {
                             if (!steps.is_in_body.load_acquire()) {
                                 steps.is_in_body.store_release(true);
                                 steps.events.notify_all(bg);
                                 cc::wait_for<WaitPolicy>(bg, steps.events, [&steps]() noexcept {
                                     return steps.acted.load_acquire() == producers;
                                 });
                             }
                             seen.take(items);
                         });
            steps.events.notify_all(bg);
        }
        return seen.is_in_order && seen.received == producers * (before + during);
    };
    bool const is_whole = run_a_merge<kCells, producers>(feed, drain);
    return is_whole && steps.wrong.load_acquire() == 0;
}

void a_full_lane_in_a_body_loses_no_item(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, producers_act_in_a_body<InBody::meets_a_full_lane>());
    pass(test, "  a_full_lane_in_a_body_loses_no_item: PASSED\n");
}

void a_close_in_a_body_comes_after_each_item(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, producers_act_in_a_body<InBody::pushes_and_closes>());
    pass(test, "  a_close_in_a_body_comes_after_each_item: PASSED\n");
}

// ── The race of the producers ──────────────────────────────────────────

inline constexpr std::uint64_t kItemsEach = 40000;
inline constexpr std::size_t kMostBatch = 40;

// The waits of the race.  The consumer waits on items, and each producer on
// room.  Each producer also waits until each one opened its frame, so no
// producer closes the stream before the last one opened.
struct RaceWaits {
    cc::EventCount items{};
    cc::EventCount room{};
    cc::EventCount opened{};
    ::fixy::Atomic<std::uint64_t> open_count{0};
};

template <std::size_t Producers>
[[nodiscard, gnu::noinline]] Seen<Producers> run_the_race() noexcept {
    RaceWaits waits{};
    // The batches of a producer have 1 to kMostBatch items, and each one goes in
    // over as many pushes as the room of the lane asks for.
    auto const feed = [&waits](::fixy::BgLoadCtx const& bg, auto end, std::uint64_t producer) noexcept {
        if (waits.open_count.fetch_add_acq_rel(1) + 1 == Producers) waits.opened.notify_all(bg);
        cc::wait_for<WaitPolicy>(bg, waits.opened,
                                 [&waits]() noexcept { return waits.open_count.load_acquire() >= Producers; });
        std::size_t size = 1 + producer % kMostBatch;
        for (std::uint64_t place = 0; place < kItemsEach;) {
            ::fixy::FixedArray<Item, kMostBatch> batch{};
            for (::fixy::Index<kMostBatch> const at : batch.indices())
                batch.set(at, item_of(producer, place + at.raw()));
            std::uint64_t const count = ::fixy::min(std::uint64_t{size}, kItemsEach - place);
            ::fixy::View<Item const> rest = batch.view().prefix_up_to(count);
            while (rest.size() != 0) {
                std::size_t taken = 0;
                cc::wait_for<WaitPolicy>(bg, waits.room, [&end, rest, &taken]() noexcept {
                    ::fixy::View<Item const> left = rest;
                    taken = end.try_push_batch(left);
                    return taken != 0;
                });
                rest = rest.suffix_after(taken);
                waits.items.notify_one(bg);
            }
            place += count;
            size = 1 + (size * 7) % kMostBatch;
        }
        std::move(end).close();
        waits.items.notify_one(bg);
    };
    auto const drain = [&waits](::fixy::BgLoadCtx const& bg, auto& consumer) noexcept {
        Seen<Producers> seen{};
        while (!seen.is_closed) {
            receive_next(bg, waits.items, consumer, seen,
                         [&seen](::fixy::View<Item const> items) noexcept { seen.take(items); });
            waits.room.notify_all(bg);
        }
        return seen;
    };
    return run_a_merge<64, Producers>(feed, drain);
}

template <std::size_t Producers>
void check_the_race(TestRunnerCtx const& test) {
    Seen<Producers> const seen = run_the_race<Producers>();
    CRUCIBLE_TEST_ASSERT(test, seen.is_closed);
    CRUCIBLE_TEST_ASSERT(test, seen.received == Producers * kItemsEach);
    CRUCIBLE_TEST_ASSERT(test, seen.is_in_order);
}

void batches_keep_each_item_up_to_the_close(TestRunnerCtx const& test) {
    check_the_race<1>(test);
    check_the_race<2>(test);
    check_the_race<4>(test);
    check_the_race<16>(test);
    pass(test, "  batches_keep_each_item_up_to_the_close: PASSED for {} items of each producer\n", kItemsEach);
}

}  // namespace

int main() {
    TestRunnerCtx const test{eff::testing::test()};
    the_batches_keep_the_order(test);
    a_run_ends_at_the_end_of_the_cells(test);
    a_full_lane_in_a_body_loses_no_item(test);
    a_close_in_a_body_comes_after_each_item(test);
    batches_keep_each_item_up_to_the_close(test);
    pass(test, "test_channel_batches: PASSED\n");
    return 0;
}
