// Tests of the bounded MPMC ring of fixy/concurrent/MpmcRing.h.
//
// The walks on one thread check the turns: the full and the empty edges, the
// wrap of the rounds of rings of one, two and eight cells, the batch push
// that is all or nothing, and the batch pop that takes the published run.
// The runs of many threads check the claims: each item leaves the ring
// exactly one time, and each consumer reads the items of one producer in the
// order of its pushes.  A thread of a run waits on an event count that its
// peers notify, so a thread whose peer has no core parks and frees its core.
// The tsan preset runs the same binary.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/MpmcRing.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr eff::cap::Nondet kNondet = eff::testing::test().nondet;

// A thread of a run spins for kWaitSpinNanos, and then parks on the event
// count that a peer notifies after its step.  The spin is longer than a step
// when each thread has a core, so the threads race with no park.  A thread
// whose peer has no core parks, and its core runs the peer.
constexpr std::uint32_t kWaitSpinNanos = 20000;
using WaitPolicy = c::SpinThenPark<kWaitSpinNanos>;

// The value of a pop that the walk expects to give an item, or a value that
// no walk pushes.
constexpr std::uint32_t kNoItem = 0xffffffffU;

template <class Ring>
[[nodiscard]] std::uint32_t pop_value(Ring& ring) noexcept {
    return ring.try_pop(kNondet).value_or(kNoItem);
}

// The cells of a batch call.  A batch push takes a View, and a batch pop takes
// the ViewMut of a frame, which with_each lends.
template <std::size_t N>
class Batch final {
    ::fixy::FixedArray<std::uint32_t, N> cells_{};

public:
    [[nodiscard]] std::uint32_t at(std::size_t position) const noexcept {
        return *cells_.get(position).expect("a position of a batch is below its count");
    }

    void set(::fixy::Index<N> position, std::uint32_t value) noexcept { cells_.set(position, value); }

    [[nodiscard]] ::fixy::View<std::uint32_t const> first(std::size_t count) const noexcept {
        return cells_.view().window(0, count).expect("a batch holds the count of a push");
    }

    // Lends each cell to body as the ViewMut of a frame, and gives the count
    // that body gives.
    template <class Body>
    [[nodiscard]] std::size_t with_each(Body&& body) noexcept {
        auto [popped, cells] = ::fixy::build_fixed_array<std::uint32_t, N>(
            [&body](auto run) noexcept -> std::size_t { return body(std::move(run)); });
        cells_.copy_window(0, cells.view().window(0, popped).expect("a pop fits the batch"))
            .expect("the cells hold each popped value");
        return popped;
    }
};

// An empty ring gives no item, and a full ring refuses a push.  One thread
// reads the items in the order of its pushes, also across many rounds.
template <std::size_t Capacity, c::CellSpacing Spacing>
void walk_the_rounds() noexcept {
    c::MpmcRing<std::uint32_t, Capacity, Spacing> ring{};
    CRUCIBLE_TEST_ASSERT(kTest, ring.empty_approx(kNondet));
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop(kNondet).is_none());
    std::uint32_t next_push = 0;
    std::uint32_t next_pop = 0;
    for (std::uint32_t round = 0; round < 5; ++round) {
        for (std::size_t place = 0; place < Capacity; ++place) {
            CRUCIBLE_TEST_ASSERT(kTest, ring.try_push(next_push));
            ++next_push;
        }
        CRUCIBLE_TEST_ASSERT(kTest, !ring.try_push(next_push));
        CRUCIBLE_TEST_ASSERT(kTest, ring.size_approx(kNondet) == Capacity);
        CRUCIBLE_TEST_ASSERT(kTest, !ring.empty_approx(kNondet));
        for (std::size_t place = 0; place < Capacity; ++place) {
            CRUCIBLE_TEST_ASSERT(kTest, pop_value(ring) == next_pop);
            ++next_pop;
        }
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop(kNondet).is_none());
        CRUCIBLE_TEST_ASSERT(kTest, ring.empty_approx(kNondet));
    }
    // A push and a pop in turn move the tickets past the cells one at a time.
    for (std::size_t step = 0; step < 3 * Capacity + 1; ++step) {
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_push(next_push));
        ++next_push;
        CRUCIBLE_TEST_ASSERT(kTest, pop_value(ring) == next_pop);
        ++next_pop;
    }
}

// A batch that does not fit pushes no item.  A batch pop takes the published
// run, at most the size of its frame.
void walk_the_batches() noexcept {
    c::MpmcRing<std::uint32_t, 8> ring{};
    Batch<9> nine{};
    std::uint32_t value = 10;
    for (::fixy::Index<9> const place : ::fixy::IndexRange<9>{}) {
        nine.set(place, value);
        ++value;
    }
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_push_batch(nine.first(6)) == 6);
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_push_batch(nine.first(3)) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, ring.size_approx(kNondet) == 6);

    Batch<4> four{};
    CRUCIBLE_TEST_ASSERT(kTest, four.with_each([&ring](auto cells) noexcept {
        return ring.try_pop_batch(kNondet, std::move(cells));
    }) == 4);
    CRUCIBLE_TEST_ASSERT(kTest, four.at(0) == 10 && four.at(3) == 13);
    CRUCIBLE_TEST_ASSERT(kTest, four.with_each([&ring](auto cells) noexcept {
        return ring.try_pop_batch(kNondet, std::move(cells));
    }) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, four.at(0) == 14 && four.at(1) == 15);
    CRUCIBLE_TEST_ASSERT(kTest, four.with_each([&ring](auto cells) noexcept {
        return ring.try_pop_batch(kNondet, std::move(cells));
    }) == 0);

    // The second batch crosses the end of the cells, and a batch past the
    // capacity pushes nothing.
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_push_batch(nine.first(6)) == 6);
    CRUCIBLE_TEST_ASSERT(kTest, pop_value(ring) == 10);
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_push_batch(nine.first(9)) == 0);
    Batch<9> rest{};
    CRUCIBLE_TEST_ASSERT(kTest, rest.with_each([&ring](auto cells) noexcept {
        return ring.try_pop_batch(kNondet, std::move(cells));
    }) == 5);
    CRUCIBLE_TEST_ASSERT(kTest, rest.at(0) == 11 && rest.at(4) == 15);
    CRUCIBLE_TEST_ASSERT(kTest, ring.empty_approx(kNondet));
}

// The items that the drop of the drain below ended.  The drop of a drain holds
// no state, so it counts into a cell of static storage.
Atomic<std::uint32_t> drained_items{0};

// A drain gives each item to its drop and leaves the ring empty, also across
// the end of the cells.
void walk_the_drain() noexcept {
    c::MpmcRing<std::uint32_t, 4> ring{};
    for (std::uint32_t item = 0; item < 3; ++item)
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_push(item));
    CRUCIBLE_TEST_ASSERT(kTest, pop_value(ring) == 0);
    for (std::uint32_t item = 3; item < 5; ++item)
        CRUCIBLE_TEST_ASSERT(kTest, ring.try_push(item));
    ring.drain([](std::uint32_t /*item*/) noexcept { static_cast<void>(drained_items.fetch_add_acq_rel(1)); });
    CRUCIBLE_TEST_ASSERT(kTest, drained_items.load_acquire() == 4);
    CRUCIBLE_TEST_ASSERT(kTest, ring.empty_approx(kNondet));
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop(kNondet).is_none());
}

// One item of the runs of many threads: the producer and its count of
// earlier pushes.
struct Item {
    std::uint32_t producer = 0;
    std::uint32_t sequence = 0;
};

constexpr std::uint32_t kPerProducer = 4000;
constexpr std::uint32_t kMaxProducers = 8;

// The shared state of one run.  The consumers count each pop, and each adds
// the key of each item that it popped, and the square of the key, at its
// end.  A lost item or an item popped two times moves the count or the sums.
// A producer waits on room, which each pop notifies, and a consumer waits on
// items, which each push notifies.
struct Run {
    Atomic<std::uint32_t> popped{0};
    Atomic<std::uint64_t> key_sum{0};
    Atomic<std::uint64_t> square_sum{0};
    Atomic<bool> has_failed{false};
    c::EventCount room{};
    c::EventCount items{};
};

// The key of an item: its place among each item of the run.
[[nodiscard]] std::uint64_t key_of(Item item) noexcept {
    return std::uint64_t{item.producer} * kPerProducer + item.sequence;
}

// Runs producers and consumers on one ring at the same time.  Each producer
// pushes kPerProducer items, and the consumers pop until each item left.
// Each consumer checks that the items of one producer reach it in the order
// of their pushes.  A producer tries its push in a wait on room, and then
// notifies items.  A consumer tries its pop in a wait on items until the pop
// gives an item or each item left, and then notifies room.  The consumer of
// the last item notifies each other consumer, so each one reads the end.
template <c::CellSpacing Spacing>
void run_many_threads(std::uint32_t producers, std::uint32_t consumers) noexcept {
    CRUCIBLE_PRE(producers <= kMaxProducers && producers + consumers <= 16);
    c::MpmcRing<Item, 64, Spacing> ring{};
    Run run{};
    std::uint32_t const total = producers * kPerProducer;
    auto body = [&ring, &run, producers, total](::fixy::thread::BesideIndex index) noexcept {
        // The door gives the body no context, and a context names the thread
        // of its owner, so each thread makes its own.
        ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
        std::uint32_t const who = index.raw();
        if (who < producers) {
            for (std::uint32_t sequence = 0; sequence < kPerProducer; ++sequence) {
                c::wait_for<WaitPolicy>(ctx, run.room, [&ring, who, sequence]() noexcept {
                    return ring.try_push(Item{.producer = who, .sequence = sequence});
                });
                run.items.notify_one(ctx);
            }
            return;
        }
        ::fixy::FixedArray<std::uint32_t, kMaxProducers> next_of{};
        std::uint64_t key_sum = 0;
        std::uint64_t square_sum = 0;
        for (;;) {
            ::fixy::Option<Item> popped{};
            c::wait_for<WaitPolicy>(ctx, run.items, [&ring, &run, &popped, total]() noexcept {
                popped = ring.try_pop(kNondet);
                return popped.is_some() || run.popped.load_acquire() >= total;
            });
            if (popped.is_none()) break;
            run.room.notify_one(ctx);
            Item const item = std::move(popped).expect("the test above found an item");
            if (item.producer >= producers) {
                run.has_failed.store_release(true);
                continue;
            }
            ::fixy::Index<kMaxProducers> const producer =
                ::fixy::Index<kMaxProducers>::check(item.producer).expect("the producer is below the bound");
            if (item.sequence < next_of.at(producer)) run.has_failed.store_release(true);
            next_of.set(producer, item.sequence + 1);
            std::uint64_t const key = key_of(item);
            key_sum += key;
            square_sum += key * key;
            if (run.popped.fetch_add_acq_rel(1) + 1 == total) run.items.notify_all(ctx);
        }
        static_cast<void>(run.key_sum.fetch_add_acq_rel(key_sum));
        static_cast<void>(run.square_sum.fetch_add_acq_rel(square_sum));
    };
    using Count = ::fixy::thread::BesideCount<16>;
    ::fixy::thread::run_beside_each(::fixy::BgLoadCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                    Count::check(producers + consumers).expect("the count is at most 16"), body,
                                    []() noexcept {})
        .expect("the door starts the producers and the consumers");
    std::uint64_t key_sum = 0;
    std::uint64_t square_sum = 0;
    for (std::uint64_t key = 0; key < total; ++key) {
        key_sum += key;
        square_sum += key * key;
    }
    CRUCIBLE_TEST_ASSERT(kTest, !run.has_failed.load_acquire());
    CRUCIBLE_TEST_ASSERT(kTest, run.popped.load_acquire() == total);
    CRUCIBLE_TEST_ASSERT(kTest, run.key_sum.load_acquire() == key_sum);
    CRUCIBLE_TEST_ASSERT(kTest, run.square_sum.load_acquire() == square_sum);
    CRUCIBLE_TEST_ASSERT(kTest, ring.try_pop(kNondet).is_none());
}

}  // namespace

int main() {
    walk_the_rounds<1, c::CellSpacing::line>();
    walk_the_rounds<2, c::CellSpacing::packed>();
    walk_the_rounds<8, c::CellSpacing::line>();
    walk_the_rounds<8, c::CellSpacing::packed>();
    walk_the_batches();
    walk_the_drain();
    run_many_threads<c::CellSpacing::line>(1, 1);
    run_many_threads<c::CellSpacing::line>(4, 4);
    run_many_threads<c::CellSpacing::packed>(4, 4);
    run_many_threads<c::CellSpacing::line>(8, 2);
    run_many_threads<c::CellSpacing::line>(2, 8);
    ::fixy::check::pass(kTest, "test_concurrent_mpmc_ring: OK\n");
    return 0;
}
