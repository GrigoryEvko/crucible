// The ring of fixy/concurrent/StreamRing.h keeps each item and its order, in each
// execution of some small programs.
//
// The small rings have two lines of two items and take at most three items at one time,
// so the five items of a program fill the ring and use each cell a second time.  Each
// program runs with both places of the count.  The rings of nine lines have one item in a
// line, and their batches and visits take whole lines after one look at the last of them.
//
// The items are plain memory, so a publish with no order is a data race of an item.  Each
// thread opens its side and holds the position of it in its own frame, as an end of a
// channel does.
//
// Rings with one defect
//   The programs refuse each of these rings.  A person who changes the ring plants the
//   defects again, one at a time in a copy of the header:
//     - The storage has no spare line.
//     - The room is larger than the storage.
//     - The end of a consumer publishes no tail.
//     - The empty pop publishes no tail.
//     - A refill publishes the tail of a line before the consumer popped it.
//     - A refill of the consumer takes the slots of a line that holds fewer items.
//     - A visit of whole lines leaves out the last line.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/StreamRing.h>
#include <foundation/Platform.h>
#include <foundation/core/AtomicWord.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
using model::expect_failure;
using model::expect_orders;
using model::expect_success;
using model::is_part_run;
using ::foundation::core::CountPlace;
using enum ::foundation::core::detail::WordOrder;

constexpr std::uint64_t kItems = 5;
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// An item of Words words of 8 bytes, each of them its number.
template <std::size_t Words>
struct Wide final {
    ::fixy::FixedArray<std::uint64_t, Words> words{};

    [[nodiscard]] static Wide of(std::uint64_t number) noexcept {
        Wide item{};
        item.words.fill(number);
        return item;
    }
    [[nodiscard]] bool is(std::uint64_t number) const noexcept {
        for (std::uint64_t const word : words)
            if (word != number) return false;
        return true;
    }
};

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

template <std::size_t Words, std::size_t Capacity, CountPlace Where>
using Ring = cc::StreamRing<Wide<Words>, Capacity, LaneOwner, Where>;

using CountInLine = Ring<3, 1, CountPlace::in_the_line>;
using CountApart = Ring<4, 1, CountPlace::in_its_own_line>;
static_assert(CountInLine::line_items == 2 && CountApart::line_items == 2);
using ManyLines = Ring<7, 8, CountPlace::in_the_line>;
using ManyLinesCountApart = Ring<8, 8, CountPlace::in_its_own_line>;
static_assert(ManyLines::line_items == 1 && ManyLinesCountApart::line_items == 1 && ManyLines::visit_bound == 2);

// The producer of a ring, which opens its position from the ring.
template <class R>
class Producer final {
    using Item = typename R::value_type;

public:
    explicit Producer(R& ring) noexcept : ring_{ring}, own_{ring.open_producer(LaneOwner::produce())} {}

    [[nodiscard]] bool try_push(std::uint64_t number) noexcept {
        return ring_.try_push_proven(LaneOwner::produce(), own_, Item::of(number));
    }
    void push_from(std::uint64_t first, std::uint64_t last) noexcept {
        for (std::uint64_t number = first; number <= last; ++number)
            while (!try_push(number))
                CRUCIBLE_SPIN_PAUSE;
    }
    // The numbers 1 to kItems as one batch, and the rest again until each is in the ring.
    void push_batch() noexcept {
        ::fixy::FixedArray<Item, kItems> items{};
        for (auto const at : items.indices())
            items.set(at, Item::of(at.raw() + 1));
        for (std::size_t pushed = 0; pushed != kItems;) {
            std::size_t const count =
                ring_.try_push_batch_proven(LaneOwner::produce(), own_, items.view().suffix_after(pushed));
            if (count == 0) CRUCIBLE_SPIN_PAUSE;
            pushed += count;
        }
    }

private:
    R& ring_;
    typename R::ProducerPosition own_;
};

// The consumer of a ring, which opens its position from the ring.  It has each item one
// time, in the order of the producer.
template <class R>
class Consumer final {
    using Item = typename R::value_type;

public:
    Consumer(model::Run run, R& ring, std::uint64_t taken = 0) noexcept
        : run_{run}, ring_{ring}, own_{ring.open_consumer(LaneOwner::consume())}, taken_{taken} {}

    [[nodiscard]] bool has_all() const noexcept { return taken_ == kItems; }
    [[nodiscard]] bool try_pop() noexcept {
        for (Item const& item : ring_.try_pop_proven(LaneOwner::consume(), own_)) {
            take_(item);
            return true;
        }
        return false;
    }
    void pop() noexcept {
        while (!try_pop())
            CRUCIBLE_SPIN_PAUSE;
    }
    template <std::size_t Size>
    void pop_batch() noexcept {
        for (;;) {
            auto const [count, items] =
                ::fixy::build_fixed_array<Item, Size>([&ring = ring_, &own = own_](auto out) noexcept -> std::size_t {
                    return ring.try_pop_batch_proven(LaneOwner::consume(), own, std::move(out));
                });
            for (Item const& item : items.view().prefix_up_to(count))
                take_(item);
            if (count != 0) return;
            CRUCIBLE_SPIN_PAUSE;
        }
    }
    void visit() noexcept {
        while (ring_.try_visit_proven(LaneOwner::consume(), own_,
                                      [run = run_, &taken = taken_](::fixy::View<Item const> items) noexcept {
                                          for (Item const& item : items)
                                              run.require(item.is(++taken), kWrong);
                                      })
               == 0)
            CRUCIBLE_SPIN_PAUSE;
    }
    // Gives the role back.
    void end() && noexcept { ring_.end_consumer_proven(LaneOwner::consume(), std::move(own_)); }

private:
    static constexpr ::fixy::TextView kWrong{"an item is lost or out of order"};
    void take_(Item const& item) noexcept { run_.require(item.is(++taken_), kWrong); }

    model::Run run_;
    R& ring_;
    typename R::ConsumerPosition own_;
    std::uint64_t taken_;
};

template <class R>
void run_pops(model::Run run) noexcept {
    R ring{};
    run.threads([&]() noexcept { Producer<R>{ring}.push_from(1, kItems); },
                [&]() noexcept {
                    for (Consumer<R> consumer{run, ring}; !consumer.has_all();)
                        consumer.pop();
                });
}

template <class R, std::size_t Size>
void run_batches(model::Run run) noexcept {
    R ring{};
    run.threads([&]() noexcept { Producer<R>{ring}.push_batch(); },
                [&]() noexcept {
                    for (Consumer<R> consumer{run, ring}; !consumer.has_all();)
                        consumer.template pop_batch<Size>();
                });
}

// The body of a visit reads the cells in place, so a tail that moves before the body
// returned is a data race of a cell.
template <class R>
void run_visits(model::Run run) noexcept {
    R ring{};
    run.threads([&]() noexcept { Producer<R>{ring}.push_from(1, kItems); },
                [&]() noexcept {
                    for (Consumer<R> consumer{run, ring}; !consumer.has_all();)
                        consumer.visit();
                });
}

// A second consumer takes the role after the first one ended inside a line.  The first
// one publishes its tail when it gives the role back.  The flag gives the order that the
// ring asks of its caller.
enum class RoleEnd : std::uint8_t {
    gives_back,
    forgets,
};
template <class R, RoleEnd End, ::foundation::core::detail::WordOrder Store, ::foundation::core::detail::WordOrder Load>
void run_next_consumer(model::Run run) noexcept {
    R ring{};
    model::Cell has_ended{};
    run.threads([&]() noexcept { Producer<R>{ring}.push_from(1, kItems); },
                [&]() noexcept {
                    Consumer<R> consumer{run, ring};
                    consumer.pop();
                    if constexpr (End == RoleEnd::gives_back) std::move(consumer).end();
                    has_ended.store<Store>(1);
                },
                [&]() noexcept {
                    while (has_ended.load<Load>() == 0)
                        CRUCIBLE_SPIN_PAUSE;
                    for (Consumer<R> consumer{run, ring, 1}; !consumer.has_all();)
                        consumer.pop();
                });
}

// A second producer takes the role after the first one ended inside a line.  It opens its
// position from the ring, and its first push can use a cell that the open saw as free.
template <class R, ::foundation::core::detail::WordOrder Store, ::foundation::core::detail::WordOrder Load>
void run_next_producer(model::Run run) noexcept {
    R ring{};
    model::Cell has_ended{};
    run.threads(
        [&]() noexcept {
            Producer<R>{ring}.push_from(1, 3);
            has_ended.store<Store>(1);
        },
        [&]() noexcept {
            while (has_ended.load<Load>() == 0)
                CRUCIBLE_SPIN_PAUSE;
            Producer<R>{ring}.push_from(4, kItems);
        },
        [&]() noexcept {
            for (Consumer<R> consumer{run, ring}; !consumer.has_all();)
                consumer.pop();
        });
}

// Two producers at one time break the rule of the ring.
template <class R>
void run_two_producers(model::Run run) noexcept {
    R ring{};
    auto push_one = [&]() noexcept { static_cast<void>(Producer<R>{ring}.try_push(1)); };
    run.threads(push_one, push_one);
}

// A third thread sees an empty ring after the consumer met one.  The pop that finds no item
// publishes the pops before it, so a consumer that leaves that pop out is a ring whose empty
// pop publishes nothing.
enum class EmptyPop : std::uint8_t {
    publishes,
    is_left_out,
};
template <class R, EmptyPop Last>
void run_look_after_the_last_pop(model::Run run) noexcept {
    R ring{};
    model::Cell is_empty{};
    run.threads([&]() noexcept { Producer<R>{ring}.push_from(1, 1); },
                [&]() noexcept {
                    Consumer<R> consumer{run, ring};
                    consumer.pop();
                    if constexpr (Last == EmptyPop::publishes)
                        run.require(!consumer.try_pop(), "the ring has an item that no producer pushed");
                    is_empty.store<release>(1);
                },
                [&]() noexcept {
                    while (is_empty.load<acquire>() == 0)
                        CRUCIBLE_SPIN_PAUSE;
                    run.require(ring.empty_approx(kNondet) && ring.size_approx(kNondet) == 0,
                                "a third thread sees items in an empty ring");
                });
}

template <class R>
void run_each_program_of(model::Run run) noexcept {
    switch (run.pick(6)) {
        case 0:
            return run_pops<R>(run);
        case 1:
            return run_batches<R, 2>(run);
        case 2:
            return run_visits<R>(run);
        case 3:
            return run_next_consumer<R, RoleEnd::gives_back, release, acquire>(run);
        case 4:
            return run_next_producer<R, release, acquire>(run);
        default:
            return run_look_after_the_last_pop<R, EmptyPop::publishes>(run);
    }
}

template <class R>
void test_small_ring() {
    expect_success("pops", run_pops<R>);
    expect_success("batches", run_batches<R, 2>);
    expect_success("visits", run_visits<R>);
    expect_success("the next consumer", run_next_consumer<R, RoleEnd::gives_back, release, acquire>);
    expect_failure("a consumer that keeps its tail", "an item is lost or out of order",
                   run_next_consumer<R, RoleEnd::forgets, release, acquire>);
    expect_success("the next producer", run_next_producer<R, release, acquire>);
    expect_failure("the next producer with no order", "a data race", run_next_producer<R, relaxed, relaxed>);
    expect_failure("two producers", "a data race", run_two_producers<R>);
    expect_success("a look after the last pop", run_look_after_the_last_pop<R, EmptyPop::publishes>);
    expect_failure("a look with no empty pop before it", "a third thread sees items in an empty ring",
                   run_look_after_the_last_pop<R, EmptyPop::is_left_out>);
    // Each order of the ring is necessary, apart from the tail of the two looks of a third
    // thread.  Their answer can be old, and a count behind the tail reads as zero.  The
    // cell of the tail has no weaker load for a thread that does not write it.
    expect_orders("StreamRing.h", "empty_approx: load acquire: relaxed\nsize_approx: load acquire: relaxed\n",
                  run_each_program_of<R>);
    expect_orders("StreamLines.h", "", run_each_program_of<R>);
}

}  // namespace

int main() {
    // Each place of the count has the same programs, and both together take too long for one test.
    if (is_part_run("count_apart")) {
        test_small_ring<CountApart>();
        expect_success("batches of whole lines, one count", run_batches<ManyLinesCountApart, 2>);
        expect_success("visits of whole lines, one count", run_visits<ManyLinesCountApart>);
        return 0;
    }
    test_small_ring<CountInLine>();
    expect_success("batches of whole lines", run_batches<ManyLines, 2>);
    expect_success("visits of whole lines", run_visits<ManyLines>);
    return 0;
}
