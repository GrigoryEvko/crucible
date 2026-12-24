#pragma once

// The walk of each kind of item of ../foundation/ring_items.h through the doors of one ring:
// the single and the batch push, the single and the batch pop, and the visit in place where
// the kind and the ring have one.
//
//   test_a_ring<Doors>()   walks each kind through Doors<Item>
//   SideDoors<Ring>        the doors of a ring whose two sides hold a position each
//
// The doors of a ring copy an item in different ways, and a copy can refuse a kind at compile
// time.  So the walk mostly shows that each pair of a ring and a kind compiles.  It then
// shows that each item comes out with its value, in the order of the pushes, over more than
// two laps of the cells.  Each walk runs on one thread.
//
// Each ring has a test of its own, test_ring_items_*.cpp, so an edit of one ring compiles one
// unit.  The test gives the doors of its ring under one set of names.  A ring with no batch
// has no push_batch and no pop_batch, and a ring with no visit has no visit.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "../foundation/ring_items.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace fixy_test {

inline constexpr ::fixy::TestRunnerCtx kRingTest{::foundation::effects::testing::test()};
inline constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

inline constexpr std::size_t kRingCells = 32;

// The owner of the rings of a test.  It makes each proof, because one thread runs each side
// of a ring.
struct ItemsOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
    template <class Ring>
    [[nodiscard]] static typename Ring::LaneProof first_lane() noexcept {
        return typename Ring::LaneProof{Ring::lane_index::mask(0)};
    }
};

// The doors of a ring of one producer and one consumer whose sides hold their positions.
template <class Ring>
struct SideDoors final {
    using Item = typename Ring::value_type;
    using ProducerProof = typename Ring::producer_proof;
    using ConsumerProof = typename Ring::consumer_proof;
    Ring ring{};
    typename Ring::ProducerPosition producer{ring.open_producer(ItemsOwner::prove<ProducerProof>())};
    typename Ring::ConsumerPosition consumer{ring.open_consumer(ItemsOwner::prove<ConsumerProof>())};

    [[nodiscard]] bool push(Item const& item) noexcept {
        return ring.try_push_proven(ItemsOwner::prove<ProducerProof>(), producer, item);
    }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept {
        return ring.try_push_batch_proven(ItemsOwner::prove<ProducerProof>(), producer, items);
    }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept {
        return ring.try_pop_proven(ItemsOwner::prove<ConsumerProof>(), consumer);
    }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>(
            [&from = ring, &own = consumer](auto run) noexcept -> std::size_t {
                return from.try_pop_batch_proven(ItemsOwner::prove<ConsumerProof>(), own, std::move(run));
            });
    }
    template <class Body>
    [[nodiscard]] std::size_t visit(Body&& body) noexcept {
        return ring.try_visit_proven(ItemsOwner::prove<ConsumerProof>(), consumer, std::forward<Body>(body));
    }
};

// The walk of one kind through the doors of one ring.  pushed and popped count the items, so
// each step goes on with the numbers of the one before.
template <class Kind, class Doors>
struct RingWalk final {
    using Item = typename Kind::Item;
    Doors doors{};
    std::uint64_t pushed = 0;
    std::uint64_t popped = 0;

    template <std::size_t Count>
    void push_one_by_one() {
        for (std::size_t each = 0; each < Count; ++each)
            CRUCIBLE_TEST_ASSERT(kRingTest, doors.push(Kind::make(pushed++)));
    }
    template <std::size_t Count>
    void pop_one_by_one() {
        for (std::size_t each = 0; each < Count; ++each) {
            ::fixy::Option<Item> const item = doors.pop();
            CRUCIBLE_TEST_ASSERT(kRingTest, item.is_some() && item == ::fixy::Option<Item>::some(Kind::make(popped)));
            ++popped;
        }
    }
    template <std::size_t Count>
    void push_in_a_batch() {
        auto const items = foundation_test::make_items<Kind, Count>(pushed);
        CRUCIBLE_TEST_ASSERT(kRingTest, doors.push_batch(items.view()) == Count);
        pushed += Count;
    }
    // Pops Count items in batches of at most Count.  A batch can take fewer items than wait,
    // such as at the end of the quota of a lane (fixy/concurrent/MergeRing.h).
    template <std::size_t Count>
    void pop_in_batches() {
        std::uint64_t const end = popped + Count;
        while (popped != end) {
            auto const [count, items] = doors.template pop_batch<Count>();
            CRUCIBLE_TEST_ASSERT(kRingTest, count != 0 && popped + count <= end);
            CRUCIBLE_TEST_ASSERT(kRingTest,
                                 foundation_test::are_made_from<Kind>(items.view().prefix_up_to(count), popped));
            popped += count;
        }
    }
    // Visits until the ring is empty.  A visit can call the body more than one time, such as
    // for each line of a StreamRing.
    void visit_all() {
        while (popped != pushed) {
            std::uint64_t next = popped;
            bool is_same = true;
            std::size_t const count = doors.visit([&next, &is_same](::fixy::View<Item const> items) noexcept {
                is_same = is_same && foundation_test::are_made_from<Kind>(items, next);
                next += items.size();
            });
            CRUCIBLE_TEST_ASSERT(kRingTest, count != 0 && is_same && next == popped + count);
            popped += count;
        }
    }

    // Each turn of the walk pushes and takes at least 30 items, and 75 with a batch and a visit.
    template <std::size_t Turns = 4>
    void run() {
        for (std::size_t turn = 0; turn < Turns; ++turn) {
            push_one_by_one<5>();
            pop_one_by_one<5>();
            if constexpr (requires(Doors& at, ::fixy::View<Item const> items) { at.push_batch(items); }) {
                push_in_a_batch<5>();
                pop_in_batches<5>();
                push_in_a_batch<20>();
                pop_in_batches<20>();
                push_one_by_one<5>();
                pop_in_batches<5>();
                push_in_a_batch<20>();
                pop_one_by_one<20>();
            }
            if constexpr (::foundation::core::RingLendValue<Item>
                          && requires(Doors& at) { at.visit([](::fixy::View<Item const>) noexcept {}); }) {
                push_in_a_batch<20>();
                visit_all();
            }
        }
        CRUCIBLE_TEST_ASSERT(kRingTest, doors.pop().is_none());
    }
};

template <template <class> class Doors, std::size_t Turns = 4>
void test_a_ring() {
    foundation_test::for_each_ring_item([]<class Kind>() {
        RingWalk<Kind, Doors<typename Kind::Item>> walk{};
        walk.template run<Turns>();
    });
}

}  // namespace fixy_test
