// Tests of foundation/core/IntrusiveMpscQueue.h.
//
//   - On one thread, an empty queue answers empty, and three nodes come out
//     in the order of their pushes, through the stub, and the queue is empty
//     again.  has_linked_node answers true exactly while a take can give a
//     node, also for a node behind the stub.
//   - A push that stops between its exchange and its link store makes a take
//     answer link_missing, with no node.  After the store, a take gives each
//     node in order.
//   - A push that stops for good, as after a fork, with a later push behind
//     it: the abandon gives the front and the back node and empties the
//     queue, and a push after it reaches the consumer.
//   - Under stress, two producers push kItems nodes each, with a pause that
//     widens the window between the exchange and the link store, while one
//     consumer drains.  One push of the first producer stops in that window
//     until the consumer meets its missing link, so each run holds one.  The
//     consumer gets each node one time, in the order of each producer.
//   - Control: the same stress with a planted drain that ends at the first
//     missing link loses nodes, and the check of the count sees the loss.
//
// The consumer of each queue holds the token of the consumer, which each door
// of the take asks for.  Each node lives in a Box, and the list of each
// producer keeps its Boxes until the threads join.  A push takes the lease of
// a node in its Box, and each lease that a take gives ends with the reason
// that the Box keeps the node.  A link names a node of another owner, so no node
// lives in an arena.  The test runs in the tsan preset with no suppression.

#include <foundation/core/IntrusiveMpscQueue.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
struct Item {
    core::MpscLink<Item> link{};
    std::uint32_t producer = 0;
    std::uint32_t sequence = 0;
};

// The nodes of each producer of the stress test.
constexpr std::uint32_t kItems = 20000;

// A node in a Box of its own.
[[nodiscard]] core::Box<Item> make_item(std::uint32_t producer, std::uint32_t sequence) noexcept {
    core::Box<Item> item = core::mint_box<Item>(::foundation::effects::testing::test().alloc);
    item->producer = producer;
    item->sequence = sequence;
    return item;
}

// The Boxes of the nodes of one producer, which live until the threads join.
using Held = core::FixedList<core::Box<Item>, kItems>;

// The token of the consumer of a queue of the test.  Each test makes one
// token for its one consumer.
class[[= ::foundation::linear::authority{}]] Consumer final {
public:
    Consumer(Consumer const&) = delete("a queue has one consumer, which holds one token");
    Consumer& operator=(Consumer const&) = delete("a queue has one consumer, which holds one token");
    ~Consumer() = default;

    [[nodiscard]] static Consumer make() noexcept { return Consumer{}; }

private:
    Consumer() noexcept = default;
};

template <class Pause>
using Queue = core::IntrusiveMpscQueue<Item, &Item::link, Consumer, Pause>;
using Lease = core::NodeLease<Item, &Item::link>;

// The lease of a node in its Box, which the test pushes.  The Box keeps the
// node, and the lease names it until the push.
[[nodiscard]] Lease lease_of(Item& item) noexcept {
    return core::mint_node_lease<Item, &Item::link>(core::detail::NodeLeaseKey{}, item);
}

// The answer of one take of the test: a taken node, or the miss of the
// queue.
enum class Kind : std::uint8_t {
    taken,
    empty,
    link_missing,
};

// Takes the front node, gives it to body, and ends its lease: the Box of the
// test keeps the node.  Gives the answer of the take.
template <class Q, class Body>
[[nodiscard]] Kind take_with(Q& queue, Consumer& consumer, Body const& body) noexcept {
    return queue.take(consumer).match(
        [&body](Lease lease) noexcept {
            body(*lease);
            static_cast<Lease&&>(lease).end("the Box of the test keeps the node");
            return Kind::taken;
        },
        [](core::MpscMiss miss) noexcept { return miss == core::MpscMiss::empty ? Kind::empty : Kind::link_missing; });
}

// The gate of the gated pause: 1 arms it, the paused push stores 2 when it
// stops, and 0 lets it go on.
constinit core::Atomic<std::uint32_t> gate{0};

// A pause that stops the armed push until the taker opens the gate.
struct GatePause final {
    static void between_exchange_and_link() noexcept {
        if (gate.load_acquire() != 1) return;
        gate.store_release(2);
        while (gate.load_acquire() != 0) {
            CRUCIBLE_SPIN_PAUSE;
        }
    }
};

// The push of the gated producer that stops until the consumer meets its
// missing link, and the cell that tells it.
constexpr std::uint32_t kGatedTurn = 1000;
constinit core::Atomic<std::uint32_t> missing_seen{0};

// A pause that widens the window of each fourth push by some spins.  The
// push kGatedTurn of the gated producer stops until the consumer has met a
// missing link, so each stress run holds at least one.
struct StressPause final {
    static thread_local inline bool is_gated = false;

    static void between_exchange_and_link() noexcept {
        thread_local std::uint32_t turn = 0;
        ++turn;
        if (is_gated && turn == kGatedTurn) {
            while (missing_seen.load_acquire() == 0) {
                CRUCIBLE_SPIN_PAUSE;
            }
        }
        if ((turn & 3U) != 0) return;
        for (std::uint32_t spin = 0; spin < (turn & 63U); ++spin) {
            CRUCIBLE_SPIN_PAUSE;
        }
    }
};

// The sequence of each taken node, on one thread.
struct Taken {
    std::uint32_t count = 0;
    std::uint32_t last = 0;
};

void empty_and_order_on_one_thread(TestRunnerCtx const& test) {
    Queue<core::NoMpscPause> queue{};
    Consumer consumer = Consumer::make();
    Taken taken{};
    auto const record = [&taken](Item& item) noexcept {
        ++taken.count;
        taken.last = item.sequence;
    };
    CRUCIBLE_TEST_ASSERT(test, take_with(queue, consumer, record) == Kind::empty);
    CRUCIBLE_TEST_ASSERT(test, !queue.has_linked_node(consumer));
    bool is_in_order = true;
    core::Box<Item> first = make_item(0, 1);
    core::Box<Item> second = make_item(0, 2);
    core::Box<Item> third = make_item(0, 3);
    queue.push(lease_of(*first));
    CRUCIBLE_TEST_ASSERT(test, queue.has_linked_node(consumer));
    queue.push(lease_of(*second));
    queue.push(lease_of(*third));
    for (std::uint32_t sequence = 1; sequence <= 3; ++sequence) {
        is_in_order = is_in_order && queue.has_linked_node(consumer)
                   && take_with(queue, consumer, record) == Kind::taken && taken.last == sequence;
    }
    CRUCIBLE_TEST_ASSERT(test, is_in_order && taken.count == 3);
    CRUCIBLE_TEST_ASSERT(test, !queue.has_linked_node(consumer));
    CRUCIBLE_TEST_ASSERT(test, take_with(queue, consumer, record) == Kind::empty);
    // A node after the stub went back: the stub holds its link.
    queue.push(lease_of(*first));
    CRUCIBLE_TEST_ASSERT(test, queue.has_linked_node(consumer) && take_with(queue, consumer, record) == Kind::taken);
    CRUCIBLE_TEST_ASSERT(test, !queue.has_linked_node(consumer));
    pass(test, "  empty_and_order_on_one_thread: PASSED\n");
}

// The pushes of the gated test: the first node is in the queue, and the
// second push stops at the gate.
void link_missing_is_seen(TestRunnerCtx const& test) {
    Queue<GatePause> queue{};
    Consumer consumer = Consumer::make();
    core::Box<Item> first = make_item(0, 1);
    core::Box<Item> second = make_item(0, 2);
    queue.push(lease_of(*first));
    core::Atomic<std::uint32_t> kind_seen{0};
    gate.store_release(1);
    auto pusher = [&queue, &second]() noexcept { queue.push(lease_of(*second)); };
    auto taker = [&queue, &consumer, &kind_seen]() noexcept {
        while (gate.load_acquire() != 2) {
            CRUCIBLE_SPIN_PAUSE;
        }
        Kind const kind = take_with(queue, consumer, [](Item&) noexcept {});
        kind_seen.store_release(static_cast<std::uint32_t>(kind));
        gate.store_release(0);
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the queue and the gate under test are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, std::move(pusher), std::move(taker))
        .expect("the thread door starts the pusher and the taker");
    CRUCIBLE_TEST_ASSERT(test, kind_seen.load_acquire() == static_cast<std::uint32_t>(Kind::link_missing));
    Taken taken{};
    auto const record = [&taken](Item& item) noexcept {
        ++taken.count;
        taken.last = item.sequence;
    };
    bool const takes_first = take_with(queue, consumer, record) == Kind::taken && taken.last == 1;
    bool const takes_second = take_with(queue, consumer, record) == Kind::taken && taken.last == 2;
    CRUCIBLE_TEST_ASSERT(test, takes_first && takes_second && take_with(queue, consumer, record) == Kind::empty);
    pass(test, "  link_missing_is_seen: PASSED\n");
}

// A producer that stops between its exchange and its link, as a thread that
// a fork left out stops for good, and a later push behind it.  The take
// meets the missing link, and the abandon gives the front and the back node:
// the node of the stopped producer has no name and leaves the queue.  A push
// after the abandon reaches the consumer.
void abandon_after_fork_gives_the_ends(TestRunnerCtx const& test) {
    Queue<GatePause> queue{};
    Consumer consumer = Consumer::make();
    core::Box<Item> first = make_item(0, 1);
    core::Box<Item> stopped = make_item(0, 2);
    core::Box<Item> back = make_item(0, 3);
    core::Box<Item> later = make_item(0, 4);
    queue.push(lease_of(*first));
    core::Atomic<std::uint32_t> kind_seen{0};
    core::Atomic<std::uint32_t> ends_sum{0};
    core::Atomic<std::uint32_t> ends_count{0};
    core::Atomic<std::uint32_t> later_seen{0};
    gate.store_release(1);
    auto pusher = [&queue, &stopped]() noexcept { queue.push(lease_of(*stopped)); };
    auto taker = [&queue, &consumer, &back, &later, &kind_seen, &ends_sum, &ends_count, &later_seen]() noexcept {
        while (gate.load_acquire() != 2) {
            CRUCIBLE_SPIN_PAUSE;
        }
        queue.push(lease_of(*back));
        Kind const kind = take_with(queue, consumer, [](Item&) noexcept {});
        kind_seen.store_release(static_cast<std::uint32_t>(kind));
        queue.abandon_after_fork(consumer, [&ends_sum, &ends_count](Lease lease) noexcept {
            static_cast<void>(ends_sum.fetch_add_acq_rel(lease->sequence));
            static_cast<void>(ends_count.fetch_add_acq_rel(1U));
            static_cast<Lease&&>(lease).end("the Box of the test keeps the node");
        });
        queue.push(lease_of(*later));
        static_cast<void>(take_with(queue, consumer,
                                    [&later_seen](Item& item) noexcept { later_seen.store_release(item.sequence); }));
        gate.store_release(0);
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the queue and the gate under test are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, std::move(pusher), std::move(taker))
        .expect("the thread door starts the pusher and the taker");
    CRUCIBLE_TEST_ASSERT(test, kind_seen.load_acquire() == static_cast<std::uint32_t>(Kind::link_missing));
    CRUCIBLE_TEST_ASSERT(test, ends_count.load_acquire() == 2 && ends_sum.load_acquire() == 1 + 3);
    CRUCIBLE_TEST_ASSERT(test, later_seen.load_acquire() == 4);
    pass(test, "  abandon_after_fork_gives_the_ends: PASSED\n");
}

// The drain of the consumer of the stress test.
enum class Drain : std::uint8_t {
    // Takes again after a missing link: the drain of the queue.
    keeps_going,
    // Ends at the first missing link: the planted defect.
    ends_at_missing_link,
};

// The tally of the consumer: the nodes of each producer, the next sequence
// of each, the breaks of the order, and the missing links that it met.
struct Tally {
    core::FixedArray<std::uint32_t, 2> next{};
    std::uint32_t taken = 0;
    std::uint32_t out_of_order = 0;
    std::uint32_t missing_links = 0;
};

// One stress run of two producers and one consumer.
template <Drain Mode>
[[nodiscard]] Tally run_stress() noexcept {
    ::foundation::effects::Alloc const alloc = ::foundation::effects::testing::test().alloc;
    core::Box<Held> first_held = core::mint_box<Held>(alloc);
    core::Box<Held> second_held = core::mint_box<Held>(alloc);
    Queue<StressPause> queue{};
    core::Atomic<std::uint32_t> finished{0};
    Tally tally{};
    missing_seen.store_release(0);
    auto const produce = [&queue, &finished](Held& held, std::uint32_t producer) noexcept {
        StressPause::is_gated = producer == 0;
        for (std::uint32_t sequence = 0; sequence < kItems; ++sequence) {
            core::Box<Item> item = make_item(producer, sequence);
            queue.push(lease_of(*item));
            static_cast<void>(held.append(std::move(item)).expect("the list holds each node of a producer"));
        }
        static_cast<void>(finished.fetch_add_acq_rel(1));
    };
    auto first = [&produce, &first_held]() noexcept { produce(*first_held, 0); };
    auto second = [&produce, &second_held]() noexcept { produce(*second_held, 1); };
    auto consumer = [&queue, &finished, &tally]() noexcept {
        Consumer token = Consumer::make();
        auto const record = [&tally](Item& item) noexcept {
            core::Index<2> const producer = core::Index<2>::check(item.producer).expect("two producers");
            if (item.sequence != tally.next.at(producer)) ++tally.out_of_order;
            tally.next.set(producer, item.sequence + 1);
            ++tally.taken;
        };
        while (true) {
            bool const is_done = finished.load_acquire() == 2;
            Kind const kind = take_with(queue, token, record);
            if (kind == Kind::link_missing) {
                ++tally.missing_links;
                missing_seen.store_release(1);
                if constexpr (Mode == Drain::ends_at_missing_link) return;
            }
            if (kind == Kind::empty && is_done) return;
            if (kind != Kind::taken) CRUCIBLE_SPIN_PAUSE;
        }
    };
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined_raw_probe(bg, ::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                                         "the queue and the tally under test are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, std::move(first), std::move(second),
                                         std::move(consumer))
        .expect("the thread door starts the producers and the consumer");
    return tally;
}

void stress_keeps_each_node(TestRunnerCtx const& test) {
    Tally const tally = run_stress<Drain::keeps_going>();
    CRUCIBLE_TEST_ASSERT(test, tally.taken == 2 * kItems);
    CRUCIBLE_TEST_ASSERT(test, tally.out_of_order == 0);
    CRUCIBLE_TEST_ASSERT(test, tally.next.at(core::index<0>()) == kItems && tally.next.at(core::index<1>()) == kItems);
    CRUCIBLE_TEST_ASSERT(test, tally.missing_links != 0);
    pass(test, "  stress_keeps_each_node: PASSED\n");
}

// The control: the planted drain ends at a missing link, and the count of
// the taken nodes shows the loss.
void planted_drain_loses_nodes(TestRunnerCtx const& test) {
    Tally const tally = run_stress<Drain::ends_at_missing_link>();
    CRUCIBLE_TEST_ASSERT(test, tally.missing_links == 1);
    CRUCIBLE_TEST_ASSERT(test, tally.taken < 2 * kItems);
    pass(test, "  planted_drain_loses_nodes: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    empty_and_order_on_one_thread(test);
    link_missing_is_seen(test);
    abandon_after_fork_gives_the_ends(test);
    stress_keeps_each_node(test);
    planted_drain_loses_nodes(test);
    pass(test, "test_core_intrusive_mpsc_queue: PASSED\n");
    return 0;
}
