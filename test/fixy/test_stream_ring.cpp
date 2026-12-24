// Tests of fixy/concurrent/StreamRing.h.  A walk on one thread mixes pushes, pops,
// batches, visits and new openings of each side against a plain count.  A second
// walk holds that a push succeeds whenever fewer items wait than the capacity.  Two
// threads then hand items and roles to each other, which means the most under
// ThreadSanitizer.

#include <fixy/concurrent/StreamRing.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/core/Array.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
using ::foundation::core::CountPlace;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

// An item of Words words of 8 bytes.  Each word comes from the number of the item,
// so an item with words of two pushes is a wrong item.
template <std::size_t Words>
struct Wide final {
    ::fixy::FixedArray<std::uint64_t, Words> words{};
};

template <class T>
[[nodiscard]] T item_of(std::uint64_t number) noexcept {
    if constexpr (std::is_integral_v<T>) {
        return ::fixy::wrapping_narrow<T>(number);
    } else {
        T item{};
        for (auto const word : item.words.indices())
            item.words.set(word, number + (std::uint64_t{word.raw()} << 40));
        return item;
    }
}

template <class T>
[[nodiscard]] bool is_item(T const& item, std::uint64_t number) noexcept {
    if constexpr (std::is_integral_v<T>) {
        return item == item_of<T>(number);
    } else {
        bool is_right = true;
        for (auto const word : item.words.indices())
            is_right = is_right && item.words.at(word) == number + (std::uint64_t{word.raw()} << 40);
        return is_right;
    }
}

// The owner of the rings of the test.  It makes the proof of each side, and each
// case runs a side on one thread at a time.
struct StreamOwner final {
    template <class Ring>
    [[nodiscard]] static constexpr typename Ring::producer_proof producer() noexcept {
        return typename Ring::producer_proof{};
    }
    template <class Ring>
    [[nodiscard]] static constexpr typename Ring::consumer_proof consumer() noexcept {
        return typename Ring::consumer_proof{};
    }
};

template <class T, std::size_t Capacity, CountPlace Where = c::stream_count_place<T>>
using Stream = c::StreamRing<T, Capacity, StreamOwner, Where>;

// A stream of numbers with a fixed seed.
class Choices final {
    std::uint64_t state_ = 7;

public:
    [[nodiscard]] std::uint64_t below(std::uint64_t bound) noexcept {
        state_ = state_ * 6364136223846793005U + 1442695040888963407U;
        return (state_ >> 33) % bound;
    }
};

// A ring with the numbers of its next push and its next pop.  Each door makes one
// call of the ring and compares what the call gives with the two numbers.
template <class Ring>
class Walked final {
    using Item = typename Ring::value_type;
    static constexpr std::uint64_t kCapacity = Ring::channel_capacity;
    static constexpr std::uint64_t kRoom = kCapacity + Ring::line_items;

    Ring ring_{};
    std::uint64_t pushed_ = 0;
    std::uint64_t taken_ = 0;

public:
    using Producer = typename Ring::ProducerPosition;
    using Consumer = typename Ring::ConsumerPosition;

    [[nodiscard]] std::uint64_t waiting() const noexcept { return pushed_ - taken_; }
    [[nodiscard]] std::uint64_t taken() const noexcept { return taken_; }

    [[nodiscard]] Producer open_producer() noexcept { return ring_.open_producer(StreamOwner::producer<Ring>()); }
    [[nodiscard]] Consumer open_consumer() const noexcept { return ring_.open_consumer(StreamOwner::consumer<Ring>()); }
    void end_consumer(Consumer&& own) noexcept {
        ring_.end_consumer_proven(StreamOwner::consumer<Ring>(), std::move(own));
    }

    [[nodiscard]] bool push(Producer& own) noexcept {
        bool const is_pushed = ring_.try_push_proven(StreamOwner::producer<Ring>(), own, item_of<Item>(pushed_));
        CRUCIBLE_TEST_ASSERT(kTest, is_pushed || waiting() >= kCapacity);
        CRUCIBLE_TEST_ASSERT(kTest, !is_pushed || waiting() < kRoom);
        if (is_pushed) ++pushed_;
        return is_pushed;
    }

    void push_batch(Producer& own, std::size_t size) noexcept {
        ::fixy::FixedArray<Item, kCapacity> source{};
        for (auto const at : source.indices())
            source.set(at, item_of<Item>(pushed_ + at.raw()));
        std::uint64_t const count =
            ring_.try_push_batch_proven(StreamOwner::producer<Ring>(), own, source.view().prefix_up_to(size));
        std::uint64_t const below_capacity = waiting() < kCapacity ? kCapacity - waiting() : 0;
        CRUCIBLE_TEST_ASSERT(kTest, count <= size && count >= ::fixy::min<std::uint64_t>(size, below_capacity));
        CRUCIBLE_TEST_ASSERT(kTest, waiting() + count <= kRoom);
        pushed_ += count;
    }

    [[nodiscard]] bool pop(Consumer& own) noexcept {
        ::fixy::Option<Item> const item = ring_.try_pop_proven(StreamOwner::consumer<Ring>(), own);
        CRUCIBLE_TEST_ASSERT(kTest, item.is_some() == (waiting() != 0));
        for (Item const& oldest : item) {
            CRUCIBLE_TEST_ASSERT(kTest, is_item(oldest, taken_));
            ++taken_;
        }
        // A consumer that found the ring empty published each of its pops.
        CRUCIBLE_TEST_ASSERT(kTest, item.is_some() || ring_.size_approx(kNondet) == 0);
        return item.is_some();
    }

    template <std::size_t Size>
    void pop_batch(Consumer& own) noexcept {
        auto const [count, items] = ::fixy::build_fixed_array<Item, Size>([this, &own](auto out) noexcept {
            return ring_.try_pop_batch_proven(StreamOwner::consumer<Ring>(), own, std::move(out));
        });
        CRUCIBLE_TEST_ASSERT(kTest, count == ::fixy::min<std::uint64_t>(waiting(), Size));
        for (Item const& item : items.view().prefix_up_to(count)) {
            CRUCIBLE_TEST_ASSERT(kTest, is_item(item, taken_));
            ++taken_;
        }
    }

    void visit(Consumer& own) noexcept {
        std::uint64_t seen = taken_;
        bool is_right = true;
        std::uint64_t const count = ring_.try_visit_proven(
            StreamOwner::consumer<Ring>(), own, [&seen, &is_right](::fixy::View<Item const> run) noexcept {
                is_right = is_right && run.size() != 0 && run.size() <= Ring::line_items;
                for (Item const& item : run) {
                    is_right = is_right && is_item(item, seen);
                    ++seen;
                }
            });
        CRUCIBLE_TEST_ASSERT(kTest, is_right && seen == taken_ + count);
        CRUCIBLE_TEST_ASSERT(kTest, count <= Ring::visit_bound && (count == 0) == (waiting() == 0));
        taken_ = seen;
    }

    // What a third thread sees: each item that waits up to the capacity, and at most
    // the pops of one line that no publish showed.
    void look() const noexcept {
        std::uint64_t const size = ring_.size_approx(kNondet);
        CRUCIBLE_TEST_ASSERT(kTest, size <= kCapacity && size >= ::fixy::min(waiting(), kCapacity));
        CRUCIBLE_TEST_ASSERT(kTest, size <= waiting() + Ring::line_items);
        CRUCIBLE_TEST_ASSERT(kTest, ring_.empty_approx(kNondet) == (size == 0));
    }
};

template <class Ring>
void take_a_step(Walked<Ring>& walked, typename Walked<Ring>::Producer& producer,
                 typename Walked<Ring>::Consumer& consumer, Choices& choices) {
    constexpr std::size_t kCapacity = Ring::channel_capacity;
    switch (choices.below(7)) {
        case 0:
            static_cast<void>(walked.push(producer));
            break;
        case 1:
            walked.push_batch(producer, 1 + choices.below(kCapacity));
            break;
        case 2:
            static_cast<void>(walked.pop(consumer));
            break;
        case 3:
            walked.visit(consumer);
            break;
        case 4:
            walked.template pop_batch<kCapacity>(consumer);
            break;
        case 5:
            walked.template pop_batch<(kCapacity < 16 ? kCapacity : 16)>(consumer);
            break;
        default:
            walked.look();
            break;
    }
}

// Many calls of each door in a random order.  One side opens again while the other
// one stays, and then the other way around, so each side meets a ring at each
// place of a line.
template <class Ring>
void test_a_walk_keeps_each_item_and_its_order() {
    Walked<Ring> walked{};
    Choices choices{};
    for (int turn = 0; turn < 24; ++turn) {
        {
            auto producer = walked.open_producer();
            for (int term = 0; term < 24; ++term) {
                auto consumer = walked.open_consumer();
                for (std::uint64_t steps = choices.below(24); steps != 0; --steps)
                    take_a_step(walked, producer, consumer, choices);
                walked.end_consumer(std::move(consumer));
            }
        }
        auto consumer = walked.open_consumer();
        for (int term = 0; term < 24; ++term) {
            auto producer = walked.open_producer();
            for (std::uint64_t steps = choices.below(24); steps != 0; --steps)
                take_a_step(walked, producer, consumer, choices);
        }
        walked.end_consumer(std::move(consumer));
    }
    CRUCIBLE_TEST_ASSERT(kTest, walked.taken() > 20 * Ring::channel_capacity);
}

// A refused push means that Capacity items wait.  After each pop that leaves fewer,
// the next push succeeds, whatever the consumer published.
template <class Ring>
void test_a_popped_item_gives_room_at_once() {
    Walked<Ring> walked{};
    auto producer = walked.open_producer();
    auto consumer = walked.open_consumer();
    for (std::uint64_t lap = 0; lap < 400; ++lap) {
        while (walked.push(producer)) {}
        CRUCIBLE_TEST_ASSERT(kTest, walked.waiting() >= Ring::channel_capacity);
        for (std::uint64_t pops = lap % (Ring::channel_capacity + 9); pops != 0; --pops) {
            if (!walked.pop(consumer)) break;
            if (walked.waiting() < Ring::channel_capacity) CRUCIBLE_TEST_ASSERT(kTest, walked.push(producer));
        }
    }
    walked.end_consumer(std::move(consumer));
}

template <class Ring>
void test_on_one_thread() {
    test_a_walk_keeps_each_item_and_its_order<Ring>();
    test_a_popped_item_gives_room_at_once<Ring>();
}

// The waits of two threads.  A side whose ring is full or empty spins for a short
// time and then parks on the event count that the other side notifies after each of
// its calls.
//
// The pop of the last item of a full ring publishes a tail.  The room holds more
// items than one line, so that pop goes on to a line after the published tail.  So
// a parked producer always gets its room.
struct Waits final {
    using Policy = c::SpinThenPark<2000>;
    c::EventCount items{};
    c::EventCount room{};
};

enum class TakeBy : std::uint8_t {
    pop,
    batch,
    visit,
};

// One producer and one consumer.  Each role moves to a new thread after each turn,
// and each turn gives the producer and the consumer other doors.
template <class Ring>
void test_two_threads_keep_the_order_over_each_move_of_a_role() {
    using Item = typename Ring::value_type;
    constexpr std::uint64_t kPerTurn = 3000;
    constexpr std::size_t kBatch = 5 < Ring::channel_capacity ? 5 : Ring::channel_capacity;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Ring ring{};
    Waits waits{};
    std::uint64_t taken = 0;
    bool is_right = true;
    for (std::uint64_t turn = 0; turn < 6; ++turn) {
        std::uint64_t const first = turn * kPerTurn;
        auto producer = [&ring, &waits, first, is_batch = turn % 2 == 1](auto const& bg) noexcept {
            auto own = ring.open_producer(StreamOwner::producer<Ring>());
            for (std::uint64_t next = first; next < first + kPerTurn;) {
                ::fixy::FixedArray<Item, kBatch> source{};
                for (auto const at : source.indices())
                    source.set(at, item_of<Item>(next + at.raw()));
                std::uint64_t const size = is_batch ? ::fixy::min<std::uint64_t>(kBatch, first + kPerTurn - next) : 1;
                std::uint64_t count = 0;
                c::wait_for<Waits::Policy>(bg, waits.room, [&]() noexcept {
                    count = ring.try_push_batch_proven(StreamOwner::producer<Ring>(), own,
                                                       source.view().prefix_up_to(size));
                    return count != 0;
                });
                next += count;
                waits.items.notify_one(bg);
            }
        };
        TakeBy const by = turn % 3 == 0 ? TakeBy::pop : turn % 3 == 1 ? TakeBy::batch : TakeBy::visit;
        auto consumer = [&ring, &waits, &taken, &is_right, first, by](auto const& bg) noexcept {
            auto own = ring.open_consumer(StreamOwner::consumer<Ring>());
            auto const judge = [&taken, &is_right](Item const& item) noexcept {
                is_right = is_right && is_item(item, taken);
                ++taken;
            };
            while (taken < first + kPerTurn) {
                std::uint64_t const before = taken;
                c::wait_for<Waits::Policy>(bg, waits.items, [&]() noexcept {
                    if (by == TakeBy::pop) {
                        for (Item const& item : ring.try_pop_proven(StreamOwner::consumer<Ring>(), own))
                            judge(item);
                    } else if (by == TakeBy::batch) {
                        auto const [count, items] = ::fixy::build_fixed_array<Item, kBatch>([&](auto out) noexcept {
                            return ring.try_pop_batch_proven(StreamOwner::consumer<Ring>(), own, std::move(out));
                        });
                        for (Item const& item : items.view().prefix_up_to(count))
                            judge(item);
                    } else {
                        static_cast<void>(ring.try_visit_proven(StreamOwner::consumer<Ring>(), own,
                                                                [&judge](::fixy::View<Item const> run) noexcept {
                                                                    for (Item const& item : run)
                                                                        judge(item);
                                                                }));
                    }
                    return taken != before;
                });
                waits.room.notify_one(bg);
            }
            ring.end_consumer_proven(StreamOwner::consumer<Ring>(), std::move(own));
        };
        ::fixy::thread::run_joined_raw_probe(ctx, kTest, "the bare ring is the state under test",
                                             ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
            .expect("the thread door starts the producer and the consumer of a turn");
        CRUCIBLE_TEST_ASSERT(kTest, is_right && taken == first + kPerTurn);
    }
    CRUCIBLE_TEST_ASSERT(kTest, ring.empty_approx(kNondet) && ring.size_approx(kNondet) == 0);
}

}  // namespace

int main() {
    // The count in the line: 56, 14 and 7 items for a line.
    test_on_one_thread<Stream<std::uint8_t, 100>>();
    test_on_one_thread<Stream<std::uint32_t, 64>>();
    test_on_one_thread<Stream<std::uint64_t, 1>>();
    test_on_one_thread<Stream<std::uint64_t, 2>>();
    test_on_one_thread<Stream<std::uint64_t, 7>>();
    test_on_one_thread<Stream<std::uint64_t, 64>>();
    test_on_one_thread<Stream<std::uint64_t, 512>>();
    test_on_one_thread<Stream<Wide<2>, 64, CountPlace::in_the_line>>();
    // The count in a line of its own: 4 items of 16 bytes for a line, and 8 items of 24
    // bytes or 4 of 48 for three lines of the cache.
    test_on_one_thread<Stream<Wide<2>, 1>>();
    test_on_one_thread<Stream<Wide<2>, 5>>();
    test_on_one_thread<Stream<Wide<2>, 256>>();
    test_on_one_thread<Stream<Wide<3>, 64>>();
    test_on_one_thread<Stream<Wide<6>, 48>>();
    test_on_one_thread<Stream<std::uint64_t, 64, CountPlace::in_its_own_line>>();

    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<std::uint64_t, 1>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<std::uint64_t, 64>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<std::uint64_t, 512>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<Wide<2>, 1>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<Wide<2>, 256>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<Wide<3>, 64>>();
    return 0;
}
