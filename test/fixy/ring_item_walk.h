#pragma once

// The walk of each kind of item of ../foundation/ring_items.h through the doors of one ring:
// the single and the batch push, the single and the batch pop, and the visit in place where
// the kind and the ring have one.
//
//   test_a_ring<Doors>()   walks each kind through Doors<Item>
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
    // Visits until the ring is empty.
    void visit_all() {
        while (popped != pushed) {
            std::uint64_t const from = popped;
            bool is_same = false;
            std::size_t const count = doors.visit([from, &is_same](::fixy::View<Item const> items) noexcept {
                is_same = foundation_test::are_made_from<Kind>(items, from);
            });
            CRUCIBLE_TEST_ASSERT(kRingTest, count != 0 && is_same);
            popped += count;
        }
    }

    void run() {
        for (int lap = 0; lap < 4; ++lap) {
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

template <template <class> class Doors>
void test_a_ring() {
    foundation_test::for_each_ring_item([]<class Kind>() {
        RingWalk<Kind, Doors<typename Kind::Item>> walk{};
        walk.run();
    });
}

}  // namespace fixy_test
