// The ring of fixy/concurrent/SpscRing.h keeps each item and its order, in each
// execution of some small programs.
//
// The ring has two cells and takes five items, so each program fills the ring, waits
// for a free cell and uses each cell two times.  The cells are plain memory, so a
// publish with no order is a data race of a cell.  The programs use each form of the
// push, of the pop and of the visit in place, and a producer and a consumer that take
// the role from another thread.
//
// Each thread opens its side and holds the position of it in its own frame, as an end of
// a channel does.  A consumer that defers its publish holds a position beside the ring.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/SpscRing.h>
#include <foundation/Platform.h>
#include <foundation/core/AtomicWord.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using enum ::foundation::core::detail::WordOrder;

constexpr std::size_t kCells = 2;
constexpr std::uint32_t kItems = 5;
using Item = std::uint32_t;

// The maker of the proofs of the two sides.  Each program runs a side on one thread at
// a time.
struct LaneOwner final {
    [[nodiscard]] static constexpr ::fixy::SoleWriterProof<LaneOwner, cc::SpscProducerRole> produce() noexcept {
        return {};
    }
    [[nodiscard]] static constexpr ::fixy::SoleWriterProof<LaneOwner, cc::SpscConsumerRole> consume() noexcept {
        return {};
    }
};

using Ring = cc::SpscRing<Item, kCells, LaneOwner>;

// The ring, and the position of a consumer that defers its publish.
struct Lane final {
    Ring ring{};
    Ring::DeferredPosition deferred{};
};

// The producer of a lane, which opens its position from the ring.
class Producer final {
public:
    explicit Producer(Lane& lane) noexcept : ring_{lane.ring}, own_{lane.ring.open_producer(LaneOwner::produce())} {}

    [[nodiscard]] bool try_push(Item item) noexcept { return ring_.try_push_proven(LaneOwner::produce(), own_, item); }
    void push(Item item) noexcept {
        while (!try_push(item))
            CRUCIBLE_SPIN_PAUSE;
    }
    void push_from(Item first, Item last) noexcept {
        for (Item item = first; item <= last; ++item)
            push(item);
    }
    void push_batch(::fixy::View<Item const> items) noexcept {
        for (std::size_t pushed = 0; pushed != items.size();) {
            std::size_t const count =
                ring_.try_push_batch_proven(LaneOwner::produce(), own_, items.suffix_after(pushed));
            if (count == 0) CRUCIBLE_SPIN_PAUSE;
            pushed += count;
        }
    }

private:
    Ring& ring_;
    Ring::ProducerPosition own_;
};

// Waits for the item of a pop.
template <class Pop>
[[nodiscard]] Item wait_for_item(Pop const& pop) noexcept {
    for (;;) {
        for (Item const item : pop())
            return item;
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The items of a batch pop.
using Items = ::fixy::FixedList<Item, kCells>;
[[nodiscard]] Items items_of(::fixy::View<Item const> popped) noexcept {
    Items items{};
    for (Item const item : popped)
        static_cast<void>(items.append(item).expect("a batch has at most the cells of the ring"));
    return items;
}

// The consumer of a lane, which opens its position from the ring.  Each of its calls
// publishes the tail.
class Consumer final {
public:
    explicit Consumer(Lane& lane) noexcept : ring_{lane.ring}, own_{lane.ring.open_consumer(LaneOwner::consume())} {}

    [[nodiscard]] Item pop() noexcept {
        return wait_for_item([this]() noexcept { return ring_.try_pop_proven(LaneOwner::consume(), own_); });
    }
    // The next items, at most kCells and at least one.
    [[nodiscard]] Items pop_batch() noexcept {
        for (;;) {
            auto [count, cells] =
                ::fixy::build_fixed_array<Item, kCells>([&ring = ring_, &own = own_](auto run) noexcept -> std::size_t {
                    return ring.try_pop_batch_proven(LaneOwner::consume(), own, std::move(run));
                });
            if (count != 0) return items_of(cells.view().prefix_up_to(count));
            CRUCIBLE_SPIN_PAUSE;
        }
    }
    template <class Body>
    void visit(Body const& body) noexcept {
        while (ring_.try_visit_proven(LaneOwner::consume(), own_, body) == 0)
            CRUCIBLE_SPIN_PAUSE;
    }

private:
    Ring& ring_;
    Ring::ConsumerPosition own_;
};

// The consumer of a lane that defers its publish.  The publish after each batch and
// after each visit is a rule of the ring, and Publish::never leaves it out.
enum class Publish : std::uint8_t {
    after_each_call,
    never,
};

class DeferringConsumer final {
public:
    explicit DeferringConsumer(Lane& lane) noexcept : lane_{lane} {}

    [[nodiscard]] Item pop() noexcept {
        return wait_for_item([this]() noexcept {
            return lane_.ring.try_pop_deferred_proven<kCells>(LaneOwner::consume(), lane_.deferred);
        });
    }
    // The next items, at most kCells and at least one.
    [[nodiscard]] Items pop_batch() noexcept {
        for (;;) {
            auto [count, cells] =
                ::fixy::build_fixed_array<Item, kCells>([&lane = lane_](auto run) noexcept -> std::size_t {
                    return lane.ring.try_pop_batch_deferred_proven(LaneOwner::consume(), lane.deferred, std::move(run));
                });
            lane_.ring.publish_tail_proven(LaneOwner::consume(), lane_.deferred);
            if (count != 0) return items_of(cells.view().prefix_up_to(count));
            CRUCIBLE_SPIN_PAUSE;
        }
    }
    template <Publish When, class Body>
    void visit(Body const& body) noexcept {
        while (lane_.ring.try_visit_deferred_proven(LaneOwner::consume(), lane_.deferred, kCells, body) == 0)
            CRUCIBLE_SPIN_PAUSE;
        if constexpr (When == Publish::after_each_call)
            lane_.ring.publish_tail_proven(LaneOwner::consume(), lane_.deferred);
    }

private:
    Lane& lane_;
};

void push_each(Lane& lane) noexcept { Producer{lane}.push_from(1, kItems); }

// The consumer has each item one time, in the order of the producer.
class Received final {
public:
    explicit Received(model::Run run) noexcept : run_{run} {}
    void take(Item item) noexcept { run_.require(item == ++last_, "an item is lost or out of order"); }
    [[nodiscard]] bool has_all() const noexcept { return last_ == kItems; }

private:
    model::Run run_;
    Item last_ = 0;
};

template <class OneConsumer>
void run_pop(model::Run run) noexcept {
    Lane lane{};
    run.threads([&]() noexcept { push_each(lane); },
                [&]() noexcept {
                    OneConsumer consumer{lane};
                    for (Received received{run}; !received.has_all();)
                        received.take(consumer.pop());
                });
}

template <class OneConsumer>
void run_batches(model::Run run) noexcept {
    static constexpr ::fixy::FixedArray<Item, kItems> kEach{1, 2, 3, 4, 5};
    Lane lane{};
    run.threads([&]() noexcept { Producer{lane}.push_batch(kEach.view()); },
                [&]() noexcept {
                    OneConsumer consumer{lane};
                    for (Received received{run}; !received.has_all();)
                        for (Item const item : consumer.pop_batch())
                            received.take(item);
                });
}

// The body of a visit reads the cells in place, so a tail that moves before the body
// returned is a data race of a cell.
void run_visits(model::Run run) noexcept {
    Lane lane{};
    run.threads([&]() noexcept { push_each(lane); },
                [&]() noexcept {
                    Consumer consumer{lane};
                    for (Received received{run}; !received.has_all();)
                        consumer.visit([&received](::fixy::View<Item const> items) noexcept {
                            for (Item const item : items)
                                received.take(item);
                        });
                });
}

template <Publish When>
void run_deferred_visits(model::Run run) noexcept {
    Lane lane{};
    run.threads([&]() noexcept { push_each(lane); },
                [&]() noexcept {
                    DeferringConsumer consumer{lane};
                    for (Received received{run}; !received.has_all();)
                        consumer.visit<When>([&received](::fixy::View<Item const> items) noexcept {
                            for (Item const item : items)
                                received.take(item);
                        });
                });
}

// A second consumer takes the role after the first one ended, and opens its position
// from the ring.  The flag gives the order that the ring asks of its caller.
template <::foundation::core::detail::WordOrder Store, ::foundation::core::detail::WordOrder Load>
void run_next_consumer(model::Run run) noexcept {
    Lane lane{};
    model::Cell has_ended{};
    run.threads([&]() noexcept { push_each(lane); },
                [&]() noexcept {
                    run.require(Consumer{lane}.pop() == 1, "the first consumer has a different item");
                    has_ended.store<Store>(1);
                },
                [&]() noexcept {
                    while (has_ended.load<Load>() == 0)
                        CRUCIBLE_SPIN_PAUSE;
                    Consumer consumer{lane};
                    for (Item item = 2; item <= kItems; ++item)
                        run.require(consumer.pop() == item, "the second consumer has a different item");
                });
}

// A second producer takes the role after the first one filled the ring and ended.  It
// opens its position from the ring, and its first push can use a cell that the open saw
// as free.
template <::foundation::core::detail::WordOrder Store, ::foundation::core::detail::WordOrder Load>
void run_next_producer(model::Run run) noexcept {
    Lane lane{};
    model::Cell has_ended{};
    run.threads(
        [&]() noexcept {
            Producer{lane}.push_from(1, kCells);
            has_ended.store<Store>(1);
        },
        [&]() noexcept {
            while (has_ended.load<Load>() == 0)
                CRUCIBLE_SPIN_PAUSE;
            Producer{lane}.push_from(kCells + 1, kItems);
        },
        [&]() noexcept {
            Consumer consumer{lane};
            for (Received received{run}; !received.has_all();)
                received.take(consumer.pop());
        });
}

// Two producers at one time break the rule of the ring.
void run_two_producers(model::Run run) noexcept {
    Lane lane{};
    auto push_one = [&]() noexcept { static_cast<void>(Producer{lane}.try_push(1)); };
    run.threads(push_one, push_one);
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(8)) {
        case 0:
            return run_pop<Consumer>(run);
        case 1:
            return run_pop<DeferringConsumer>(run);
        case 2:
            return run_batches<Consumer>(run);
        case 3:
            return run_batches<DeferringConsumer>(run);
        case 4:
            return run_visits(run);
        case 5:
            return run_deferred_visits<Publish::after_each_call>(run);
        case 6:
            return run_next_consumer<release, acquire>(run);
        default:
            return run_next_producer<release, acquire>(run);
    }
}

}  // namespace

int main() {
    expect_success("a pop of one item", run_pop<Consumer>);
    expect_success("a deferred pop", run_pop<DeferringConsumer>);
    expect_success("a batch", run_batches<Consumer>);
    expect_success("a deferred batch", run_batches<DeferringConsumer>);
    expect_success("a visit", run_visits);
    expect_success("a deferred visit", run_deferred_visits<Publish::after_each_call>);
    // The producer of the full ring waits for ever for a free cell.
    expect_failure("a visit with no publish", "a spin waits for a store that no thread does",
                   run_deferred_visits<Publish::never>);
    expect_success("the next consumer", run_next_consumer<release, acquire>);
    // The second consumer can load a head behind the tail that it opened with.  The count
    // of its position only grows, so the load ends the process.
    expect_failure("the next consumer with no order", "the program ended the process",
                   run_next_consumer<relaxed, relaxed>);
    expect_success("the next producer", run_next_producer<release, acquire>);
    expect_failure("the next producer with no order", "a data race", run_next_producer<relaxed, relaxed>);
    expect_failure("two producers", "a data race", run_two_producers);
    // Each order of the ring is necessary.
    expect_orders("SpscRing.h", "", run_each_program);
    return 0;
}
