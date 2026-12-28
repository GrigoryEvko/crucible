// The ring of fixy/concurrent/BroadcastRing.h gives each item to each consumer, in each
// execution of some small programs.
//
// The cells are plain memory, so a publish with no order is a data race of a cell.  Each
// program pushes more items than the ring has cells, so the producer walks the counts of the
// consumers beside their steps and their ends.  In a ring of one cell, the walk names one
// consumer while the other one passes the cell first or last.  A producer that waits for a
// consumer that passed would then spin for ever, and the search would fail.
//
// The second part plants the wrong forms of the protocol in a small ring of this file.  The
// search finds each of them.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastRing.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using Item = std::uint32_t;

// Item k of the stream.
[[nodiscard]] constexpr Item item_at(Item position) noexcept { return position + 7; }

// The owner of the rings of the programs: it makes the proof of a side for one call.
struct RingOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::producer_proof produce() noexcept {
        return typename Ring::producer_proof{};
    }
    template <class Ring>
    [[nodiscard]] static typename Ring::consumer_proof consume() noexcept {
        return typename Ring::consumer_proof{};
    }
};

template <std::size_t Cells>
using Ring = cc::BroadcastRing<Item, Cells, RingOwner>;

// The two ends of a ring, each with its position, for the thread that holds it.
template <class Of>
class Producer final {
    Of& ring_;
    typename Of::ProducerPosition own_;

public:
    explicit Producer(Of& ring) noexcept : ring_{ring}, own_{ring.open_producer(RingOwner::produce<Of>())} {}
    [[nodiscard]] bool try_push(Item item) noexcept {
        return ring_.try_push_proven(RingOwner::produce<Of>(), own_, item);
    }
    [[nodiscard]] std::size_t try_push_batch(::fixy::View<Item const> items) noexcept {
        return ring_.try_push_batch_proven(RingOwner::produce<Of>(), own_, items);
    }
    [[nodiscard]] bool has_no_consumer() const noexcept { return own_.has_no_consumer(); }
    void end() noexcept { ring_.end_producer_proven(RingOwner::produce<Of>(), std::move(own_)); }
};
template <class Of>
class Consumer final {
    Of& ring_;
    typename Of::ConsumerPosition own_;

public:
    explicit Consumer(Of& ring) noexcept : ring_{ring}, own_{ring.open_next_consumer(RingOwner::consume<Of>())} {}
    template <class Body>
    [[nodiscard]] ::fixy::Result<std::size_t, cc::NoItem> try_visit(Body const& body) noexcept {
        return ring_.try_visit_proven(RingOwner::consume<Of>(), own_, body);
    }
    void end() noexcept { ring_.end_consumer_proven(RingOwner::consume<Of>(), std::move(own_)); }
};

[[nodiscard]] cc::BroadcastConsumerCount count_of(std::int64_t consumers) noexcept {
    return cc::BroadcastConsumerCount::check(consumers).expect("a ring has at least one consumer");
}

// Reads to the end of the stream, and asks for each item one time and in order.
template <class Of>
void read_to_the_end(model::Run run, Consumer<Of>& consumer, Item all) noexcept {
    Item next = 0;
    bool has_ended = false;
    auto const read = [run, &next](::fixy::View<Item const> items) noexcept {
        for (Item const item : items) {
            run.require(item == item_at(next), "an item is lost, changed or out of order");
            ++next;
        }
    };
    while (!has_ended)
        consumer.try_visit(read).match([](std::size_t /*count*/) noexcept {},
                                       [&has_ended](cc::NoItem why) noexcept {
                                           has_ended = why == cc::NoItem::Closed;
                                           if (!has_ended) CRUCIBLE_SPIN_PAUSE;
                                       });
    run.require(next == all, "the stream ended before an item");
}

template <class Of>
void push_and_end(Producer<Of>& producer, Item all) noexcept {
    for (Item position = 0; position < all; ++position)
        while (!producer.try_push(item_at(position)))
            CRUCIBLE_SPIN_PAUSE;
    producer.end();
}

template <std::size_t Cells, Item All>
void run_two_readers(model::Run run) noexcept {
    Ring<Cells> ring{::foundation::effects::testing::test().alloc, count_of(2)};
    Consumer<Ring<Cells>> first{ring};
    Consumer<Ring<Cells>> second{ring};
    Producer<Ring<Cells>> producer{ring};
    run.threads([&]() noexcept { push_and_end(producer, All); }, [&]() noexcept { read_to_the_end(run, first, All); },
                [&]() noexcept { read_to_the_end(run, second, All); });
}

// The walk can name each of three consumers, and the name can change two times at one
// position.  The third consumer reads each item too, or it ends at once.
template <Item All, bool HasAnEarlyEnd>
void run_three_readers(model::Run run) noexcept {
    Ring<1> ring{::foundation::effects::testing::test().alloc, count_of(3)};
    Consumer<Ring<1>> first{ring};
    Consumer<Ring<1>> second{ring};
    Consumer<Ring<1>> third{ring};
    Producer<Ring<1>> producer{ring};
    run.threads([&]() noexcept { push_and_end(producer, All); }, [&]() noexcept { read_to_the_end(run, first, All); },
                [&]() noexcept { read_to_the_end(run, second, All); },
                [&]() noexcept {
                    if constexpr (HasAnEarlyEnd) {
                        third.end();
                    } else {
                        read_to_the_end(run, third, All);
                    }
                });
}

// Six items in batches of at most three into four cells, so a batch goes in parts and wraps.
void run_batches(model::Run run) noexcept {
    constexpr Item kAll = 6;
    Ring<4> ring{::foundation::effects::testing::test().alloc, count_of(1)};
    Consumer<Ring<4>> consumer{ring};
    Producer<Ring<4>> producer{ring};
    run.threads(
        [&]() noexcept {
            ::fixy::FixedArray<Item, kAll> const items{item_at(0), item_at(1), item_at(2),
                                                       item_at(3), item_at(4), item_at(5)};
            ::fixy::View<Item const> rest{items.view()};
            while (rest.size() != 0) {
                std::size_t const pushed = producer.try_push_batch(rest.prefix_up_to(3));
                if (pushed == 0) CRUCIBLE_SPIN_PAUSE;
                rest = rest.suffix_after(pushed);
            }
            producer.end();
        },
        [&]() noexcept { read_to_the_end(run, consumer, kAll); });
}

// The second consumer ends after one try, while the producer walks.  The first one gets each
// item, and the producer does not wait for the second one.
template <std::size_t Cells, Item All>
void run_one_that_ends(model::Run run) noexcept {
    Ring<Cells> ring{::foundation::effects::testing::test().alloc, count_of(2)};
    Consumer<Ring<Cells>> first{ring};
    Consumer<Ring<Cells>> second{ring};
    Producer<Ring<Cells>> producer{ring};
    run.threads([&]() noexcept { push_and_end(producer, All); }, [&]() noexcept { read_to_the_end(run, first, All); },
                [&]() noexcept {
                    static_cast<void>(second.try_visit([run](::fixy::View<Item const> items) noexcept {
                        run.require(items.size() != 0 && *items.begin() == item_at(0),
                                    "a cell changed under its reader");
                    }));
                    second.end();
                });
}

// Each consumer ends, so the producer ends its loop, and the answer is final.
void run_no_reader_left(model::Run run) noexcept {
    Ring<2> ring{::foundation::effects::testing::test().alloc, count_of(2)};
    Consumer<Ring<2>> first{ring};
    Consumer<Ring<2>> second{ring};
    Producer<Ring<2>> producer{ring};
    run.threads(
        [&]() noexcept {
            Item pushed = 0;
            while (!producer.has_no_consumer()) {
                if (producer.try_push(item_at(pushed))) {
                    ++pushed;
                } else if (!producer.has_no_consumer()) {
                    CRUCIBLE_SPIN_PAUSE;
                }
            }
            run.require(!producer.try_push(0) && producer.has_no_consumer(), "a push after each end found room");
        },
        [&]() noexcept {
            static_cast<void>(first.try_visit([](::fixy::View<Item const> /*items*/) noexcept {}));
            first.end();
        },
        [&]() noexcept { second.end(); });
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(5)) {
        case 0:
            return run_two_readers<1, 2>(run);
        case 1:
            return run_two_readers<2, 3>(run);
        case 2:
            return run_batches(run);
        case 3:
            return run_one_that_ends<1, 3>(run);
        default:
            return run_no_reader_left(run);
    }
}

// The wrong forms of the protocol.
enum class Plant : std::uint8_t {
    none,
    // The end of a consumer stores nothing.
    end_with_no_store,
    // A consumer stores its end before its last visit.
    end_before_the_last_visit,
    // The end of the stream stands in a word of its own.
    end_in_its_own_word,
    // The walk leaves out the last consumer.
    walk_leaves_out_a_consumer,
    // The cursor moves before the cell has its item.
    cursor_before_the_cell,
    // The walk takes the consumer of the last walk for the slowest one for ever.
    walk_keeps_its_first_name,
    // The producer does not see that the consumer of the last walk ended.
    named_consumer_ends_unseen,
};

// The protocol of the ring with one cell for two consumers, and one wrong step.
template <Plant Is>
struct PlantedRing final {
    static constexpr Item kEnd = Item{1} << 31;
    ::fixy::Atomic<Item> cursor{0};
    ::fixy::Atomic<Item> has_ended{0};
    ::fixy::Atomic<Item> first{0};
    ::fixy::Atomic<Item> second{0};
    ::foundation::core::RingCell<Item> cell{};

    [[nodiscard]] ::fixy::Atomic<Item>& count_of(Item consumer) noexcept { return consumer == 0 ? first : second; }

    // Pushes the item at that position when each consumer passed the cell.  named is the
    // slowest consumer of the last walk.
    [[nodiscard]] bool try_push(Item position, Item& named) noexcept {
        if (position != 0) {
            Item const slowest = count_of(named).load_acquire();
            if constexpr (Is == Plant::named_consumer_ends_unseen) {
                if ((slowest & ~kEnd) + 1 == position) return false;
            }
            if (slowest + 1 == position) return false;
            if constexpr (Is != Plant::walk_keeps_its_first_name) {
                for (Item consumer = 0; consumer < (Is == Plant::walk_leaves_out_a_consumer ? 1 : 2); ++consumer) {
                    if (count_of(consumer).load_acquire() + 1 == position) {
                        named = consumer;
                        return false;
                    }
                }
            }
        }
        if constexpr (Is == Plant::cursor_before_the_cell) cursor.store_release(position + 1);
        cell.store(item_at(position));
        if constexpr (Is != Plant::cursor_before_the_cell) cursor.store_release(position + 1);
        return true;
    }
    void end_stream(Item all) noexcept {
        if constexpr (Is == Plant::end_in_its_own_word) {
            has_ended.store_release(1);
        } else {
            cursor.store_release(all | kEnd);
        }
    }
    // The items that the consumer passed after one try, and the end bit after the last one.
    [[nodiscard]] Item visit(model::Run run, Item consumer, Item own) noexcept {
        Item const seen = cursor.load_acquire();
        if ((seen & ~kEnd) == own) {
            bool const is_over = Is == Plant::end_in_its_own_word ? has_ended.load_acquire() != 0 : (seen & kEnd) != 0;
            return is_over ? own | kEnd : own;
        }
        run.require(cell.load() == item_at(own), "an item is lost, changed or out of order");
        count_of(consumer).store_release(own + 1);
        return own + 1;
    }
};

// The first consumer reads each item.  The second one does the same, or it ends after one try.
template <Plant Is, Item All, bool HasAnEarlyEnd>
void run_a_plant(model::Run run) noexcept {
    using Of = PlantedRing<Is>;
    Of ring{};
    auto const read_all = [run, &ring](Item consumer) noexcept {
        Item own = 0;
        while ((own & Of::kEnd) == 0) {
            Item const next = ring.visit(run, consumer, own);
            if (next == own) CRUCIBLE_SPIN_PAUSE;
            own = next;
        }
        run.require((own & ~Of::kEnd) == All, "the stream ended before an item");
    };
    run.threads(
        [&]() noexcept {
            Item named = 0;
            for (Item position = 0; position < All; ++position)
                while (!ring.try_push(position, named))
                    CRUCIBLE_SPIN_PAUSE;
            ring.end_stream(All);
        },
        [&]() noexcept { read_all(0); },
        [&]() noexcept {
            if constexpr (!HasAnEarlyEnd) {
                read_all(1);
            } else {
                if constexpr (Is == Plant::end_before_the_last_visit) ring.count_of(1).store_release(Of::kEnd);
                Item const seen = ring.cursor.load_acquire();
                if ((seen & ~Of::kEnd) != 0)
                    run.require(ring.cell.load() == item_at(0), "a cell changed under its reader");
                if constexpr (Is != Plant::end_with_no_store) ring.count_of(1).store_release(Of::kEnd);
            }
        });
}

constexpr ::fixy::TextView kLost{"an item is lost, changed or out of order"};
constexpr ::fixy::TextView kNoStore{"a spin waits for a store that no thread does"};

}  // namespace

int main() {
    if (model::is_part_run("orders")) {
        // The look at the consumer of the last walk only decides whether to walk.  Each other
        // order of the ring is necessary.
        expect_orders("BroadcastRing.h", "walk_: load acquire: relaxed\n", run_each_program);
        return 0;
    }
    expect_success("two consumers, one cell", run_two_readers<1, 2>);
    expect_success("two consumers, two cells", run_two_readers<2, 3>);
    expect_success("three consumers", run_three_readers<2, false>);
    expect_success("three consumers, one ends at once", run_three_readers<3, true>);
    expect_success("batches", run_batches);
    expect_success("one consumer ends, one cell", run_one_that_ends<1, 3>);
    expect_success("one consumer ends, two cells", run_one_that_ends<2, 3>);
    expect_success("no consumer is left", run_no_reader_left);

    expect_success("the small ring", run_a_plant<Plant::none, 2, false>);
    expect_success("the small ring with an early end", run_a_plant<Plant::none, 2, true>);
    expect_failure("an end with no store", kNoStore, run_a_plant<Plant::end_with_no_store, 2, true>);
    expect_failure("an end before the last visit", "a cell changed under its reader",
                   run_a_plant<Plant::end_before_the_last_visit, 2, true>);
    expect_failure("an end in its own word", "the stream ended before an item",
                   run_a_plant<Plant::end_in_its_own_word, 1, false>);
    expect_failure("a walk that leaves out a consumer", kLost,
                   run_a_plant<Plant::walk_leaves_out_a_consumer, 2, false>);
    expect_failure("a cursor before its cell", "a data race", run_a_plant<Plant::cursor_before_the_cell, 1, false>);
    expect_failure("a walk that keeps its first name", kLost, run_a_plant<Plant::walk_keeps_its_first_name, 2, false>);
    expect_failure("a named consumer that ends unseen", kNoStore,
                   run_a_plant<Plant::named_consumer_ends_unseen, 3, true>);
    return 0;
}
