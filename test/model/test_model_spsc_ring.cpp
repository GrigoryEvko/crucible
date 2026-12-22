// The ring of fixy/concurrent/SpscRing.h keeps each item and its order, in each
// execution of some small programs.
//
// The ring has two cells and takes five items, so each program fills the ring, waits
// for a free cell and uses each cell two times.  The cells are plain memory, so a
// publish with no order is a data race of a cell.  The programs use each form of the
// push and of the pop, and a consumer that takes the role from another thread.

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

class Lane final {
public:
    [[nodiscard]] bool try_push(Item item) noexcept { return ring_.try_push_proven(LaneOwner::produce(), item); }
    void push(Item item) noexcept {
        while (!try_push(item))
            CRUCIBLE_SPIN_PAUSE;
    }
    void push_batch(::fixy::View<Item const> items) noexcept {
        for (std::size_t pushed = 0; pushed != items.size();) {
            std::size_t const count = ring_.try_push_batch_proven(LaneOwner::produce(), items.suffix_after(pushed));
            if (count == 0) CRUCIBLE_SPIN_PAUSE;
            pushed += count;
        }
    }

    [[nodiscard]] Item pop() noexcept {
        return wait_([this]() noexcept { return ring_.try_pop_proven(LaneOwner::consume()); });
    }
    [[nodiscard]] Item pop_deferred() noexcept {
        return wait_([this]() noexcept { return ring_.try_pop_deferred_proven<kCells>(LaneOwner::consume()); });
    }
    // The next items, at most kCells and at least one.
    template <bool IsDeferred>
    [[nodiscard]] ::fixy::FixedList<Item, kCells> pop_batch() noexcept {
        for (;;) {
            auto [count, cells] = ::fixy::build_fixed_array<Item, kCells>([this](auto run) noexcept -> std::size_t {
                if constexpr (IsDeferred)
                    return ring_.try_pop_batch_deferred_proven(LaneOwner::consume(), std::move(run));
                else
                    return ring_.try_pop_batch_proven(LaneOwner::consume(), std::move(run));
            });
            if constexpr (IsDeferred) ring_.publish_tail_proven(LaneOwner::consume());
            ::fixy::FixedList<Item, kCells> items{};
            for (Item const item : cells.view().prefix_up_to(count))
                static_cast<void>(items.append(item).expect("a batch has at most the cells of the ring"));
            if (count != 0) return items;
            CRUCIBLE_SPIN_PAUSE;
        }
    }

private:
    template <class Pop>
    [[nodiscard]] static Item wait_(Pop const& pop) noexcept {
        for (;;) {
            for (Item const item : pop())
                return item;
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    cc::SpscRing<Item, kCells, LaneOwner> ring_{};
};

void push_each(Lane& lane) noexcept {
    for (Item item = 1; item <= kItems; ++item)
        lane.push(item);
}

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

void run_pop(model::Run run) noexcept {
    Lane lane{};
    run.threads([&]() noexcept { push_each(lane); },
                [&]() noexcept {
                    for (Received received{run}; !received.has_all();)
                        received.take(lane.pop());
                });
}

void run_pop_deferred(model::Run run) noexcept {
    Lane lane{};
    run.threads([&]() noexcept { push_each(lane); },
                [&]() noexcept {
                    for (Received received{run}; !received.has_all();)
                        received.take(lane.pop_deferred());
                });
}

template <bool IsDeferred>
void run_batches(model::Run run) noexcept {
    static constexpr ::fixy::FixedArray<Item, kItems> kEach{1, 2, 3, 4, 5};
    Lane lane{};
    run.threads([&]() noexcept { lane.push_batch(kEach.view()); },
                [&]() noexcept {
                    for (Received received{run}; !received.has_all();)
                        for (Item const item : lane.pop_batch<IsDeferred>())
                            received.take(item);
                });
}

// A second consumer takes the role after the first one ended.  The flag gives the order
// that the ring asks of its caller.
template <::foundation::core::detail::WordOrder Store, ::foundation::core::detail::WordOrder Load>
void run_next_consumer(model::Run run) noexcept {
    Lane lane{};
    model::Cell has_ended{};
    run.threads([&]() noexcept { push_each(lane); },
                [&]() noexcept {
                    run.require(lane.pop() == 1, "the first consumer has a different item");
                    has_ended.store<Store>(1);
                },
                [&]() noexcept {
                    while (has_ended.load<Load>() == 0)
                        CRUCIBLE_SPIN_PAUSE;
                    for (Item item = 2; item <= kItems; ++item)
                        run.require(lane.pop() == item, "the second consumer has a different item");
                });
}

// Two producers at one time break the rule of the ring.
void run_two_producers(model::Run run) noexcept {
    Lane lane{};
    auto push_one = [&]() noexcept { static_cast<void>(lane.try_push(1)); };
    run.threads(push_one, push_one);
}

void run_each_program(model::Run run) noexcept {
    switch (run.pick(5)) {
        case 0:
            return run_pop(run);
        case 1:
            return run_pop_deferred(run);
        case 2:
            return run_batches<false>(run);
        case 3:
            return run_batches<true>(run);
        default:
            return run_next_consumer<release, acquire>(run);
    }
}

}  // namespace

int main() {
    expect_success("a pop of one item", run_pop);
    expect_success("a deferred pop", run_pop_deferred);
    expect_success("a batch", run_batches<false>);
    expect_success("a deferred batch", run_batches<true>);
    expect_success("the next consumer", run_next_consumer<release, acquire>);
    expect_failure("the next consumer with no order", "a data race", run_next_consumer<relaxed, relaxed>);
    expect_failure("two producers", "a data race", run_two_producers);
    // Each order of the ring is necessary.
    expect_orders("SpscRing.h", "", run_each_program);
    return 0;
}
