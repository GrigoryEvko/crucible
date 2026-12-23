// Each ring of fixy/concurrent/ takes each kind of item of ../foundation/ring_items.h
// through each of its doors: the single and the batch push, the single and the batch pop,
// and the visit in place where the kind and the ring have one.
//
// The doors copy an item in different ways, and a copy can refuse a kind at compile time.
// So this test mostly shows that each pair of a ring and a kind compiles.  The walk then
// shows that each item comes out with its value, in the order of the pushes, over more than
// two laps of the cells.  Each walk runs on one thread.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/MpmcRing.h>
#include <fixy/concurrent/MpscRing.h>
#include <fixy/concurrent/SpscRing.h>
#include <foundation/effects/Effect.h>

#include "../foundation/ring_items.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace cc = ::fixy::concurrent;
using foundation_test::are_made_from;
using foundation_test::make_items;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::cap::Nondet kNondet = ::foundation::effects::testing::test().nondet;

constexpr std::size_t kCells = 32;

// The owner of the rings of the test.  It makes each proof, because one thread runs each side
// of a ring.
struct ItemsOwner final {
    template <class Ring>
    [[nodiscard]] static typename Ring::producer_proof producer() noexcept {
        return typename Ring::producer_proof{};
    }
    template <class Ring>
    [[nodiscard]] static typename Ring::consumer_proof consumer() noexcept {
        return typename Ring::consumer_proof{};
    }
    template <class Ring>
    [[nodiscard]] static typename Ring::ConsumerProof lanes_consumer() noexcept {
        return typename Ring::ConsumerProof{};
    }
    template <class Ring>
    [[nodiscard]] static typename Ring::LaneProof first_lane() noexcept {
        return typename Ring::LaneProof{Ring::lane_index::mask(0)};
    }
};

// The doors of each ring under one set of names.  A ring with no batch has no push_batch and
// no pop_batch, and a ring with no visit has no visit.

template <class Item>
struct SpscDoors final {
    using Ring = cc::SpscRing<Item, kCells, ItemsOwner>;
    Ring ring{};
    typename Ring::ProducerPosition producer{ring.open_producer(ItemsOwner::producer<Ring>())};
    typename Ring::ConsumerPosition consumer{ring.open_consumer(ItemsOwner::consumer<Ring>())};

    [[nodiscard]] bool push(Item const& item) noexcept {
        return ring.try_push_proven(ItemsOwner::producer<Ring>(), producer, item);
    }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept {
        return ring.try_push_batch_proven(ItemsOwner::producer<Ring>(), producer, items);
    }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept {
        return ring.try_pop_proven(ItemsOwner::consumer<Ring>(), consumer);
    }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>(
            [&from = ring, &own = consumer](auto run) noexcept -> std::size_t {
                return from.try_pop_batch_proven(ItemsOwner::consumer<Ring>(), own, std::move(run));
            });
    }
    template <class Body>
    [[nodiscard]] std::size_t visit(Body&& body) noexcept {
        return ring.try_visit_proven(ItemsOwner::consumer<Ring>(), consumer, std::forward<Body>(body));
    }
};

template <class Item>
struct MpscDoors final {
    using Ring = cc::MpscRing<Item, kCells, ItemsOwner>;
    Ring ring{};

    [[nodiscard]] bool push(Item const& item) noexcept { return ring.try_push(item); }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept { return ring.try_push_batch(items); }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept { return ring.try_pop(ItemsOwner::consumer<Ring>(), kNondet); }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>([&from = ring](auto run) noexcept -> std::size_t {
            return from.try_pop_batch(ItemsOwner::consumer<Ring>(), kNondet, std::move(run));
        });
    }
};

template <class Item>
struct MpmcDoors final {
    cc::MpmcRing<Item, kCells> ring{};

    [[nodiscard]] bool push(Item const& item) noexcept { return ring.try_push(item); }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept { return ring.try_push_batch(items); }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept { return ring.try_pop(kNondet); }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>(
            [&from = ring](auto run) noexcept -> std::size_t { return from.try_pop_batch(kNondet, std::move(run)); });
    }
};

template <class Item>
struct LaneDoors final {
    using Ring = cc::LaneRing<Item, kCells, cc::LaneCount{1}, ItemsOwner>;
    Ring ring{};
    typename Ring::LaneProducer producer{ring.open_lane(ItemsOwner::first_lane<Ring>())};

    [[nodiscard]] bool push(Item const& item) noexcept { return ring.try_push(producer, item); }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept { return ring.try_pop(ItemsOwner::lanes_consumer<Ring>()); }
};

template <class Item>
struct MergeDoors final {
    using Ring = cc::MergeRing<Item, cc::LaneCells{kCells}, cc::LaneCount{1}, ItemsOwner>;
    Ring ring{};
    typename Ring::LaneLease lease{ring.claim_lane(kNondet).expect("the ring has a free lane")};

    [[nodiscard]] bool push(Item const& item) noexcept { return lease.try_push(item); }
    [[nodiscard]] std::size_t push_batch(::fixy::View<Item const> items) noexcept {
        return lease.try_push_batch(items);
    }
    [[nodiscard]] ::fixy::Option<Item> pop() noexcept {
        return ring.try_pop(ItemsOwner::lanes_consumer<Ring>(), kNondet);
    }
    template <std::size_t Count>
    [[nodiscard]] auto pop_batch() noexcept {
        return ::fixy::build_fixed_array<Item, Count>([&from = ring](auto run) noexcept -> std::size_t {
            return from.try_pop_batch(ItemsOwner::lanes_consumer<Ring>(), kNondet, std::move(run));
        });
    }
    template <class Body>
    [[nodiscard]] std::size_t visit(Body&& body) noexcept {
        return ring.try_visit(ItemsOwner::lanes_consumer<Ring>(), kNondet, std::forward<Body>(body));
    }
};

// The walk of one kind through the doors of one ring.  pushed and popped count the items, so
// each step goes on with the numbers of the one before.
template <class Kind, class Doors>
struct Walk final {
    using Item = typename Kind::Item;
    Doors doors{};
    std::uint64_t pushed = 0;
    std::uint64_t popped = 0;

    template <std::size_t Count>
    void push_one_by_one() {
        for (std::size_t each = 0; each < Count; ++each)
            CRUCIBLE_TEST_ASSERT(kTest, doors.push(Kind::make(pushed++)));
    }
    template <std::size_t Count>
    void pop_one_by_one() {
        for (std::size_t each = 0; each < Count; ++each) {
            ::fixy::Option<Item> const item = doors.pop();
            CRUCIBLE_TEST_ASSERT(kTest, item.is_some() && item == ::fixy::Option<Item>::some(Kind::make(popped)));
            ++popped;
        }
    }
    template <std::size_t Count>
    void push_in_a_batch() {
        auto const items = make_items<Kind, Count>(pushed);
        CRUCIBLE_TEST_ASSERT(kTest, doors.push_batch(items.view()) == Count);
        pushed += Count;
    }
    // Pops Count items in batches of at most Count.  A batch can take fewer items than wait,
    // such as at the end of the quota of a lane (fixy/concurrent/MergeRing.h).
    template <std::size_t Count>
    void pop_in_batches() {
        std::uint64_t const end = popped + Count;
        while (popped != end) {
            auto const [count, items] = doors.template pop_batch<Count>();
            CRUCIBLE_TEST_ASSERT(kTest, count != 0 && popped + count <= end);
            CRUCIBLE_TEST_ASSERT(kTest, are_made_from<Kind>(items.view().prefix_up_to(count), popped));
            popped += count;
        }
    }
    // Visits until the ring is empty.
    void visit_all() {
        while (popped != pushed) {
            std::uint64_t const from = popped;
            bool is_same = false;
            std::size_t const count = doors.visit([from, &is_same](::fixy::View<Item const> items) noexcept {
                is_same = are_made_from<Kind>(items, from);
            });
            CRUCIBLE_TEST_ASSERT(kTest, count != 0 && is_same);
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
        CRUCIBLE_TEST_ASSERT(kTest, doors.pop().is_none());
    }
};

template <template <class> class Doors>
void test_a_ring() {
    foundation_test::for_each_ring_item([]<class Kind>() {
        Walk<Kind, Doors<typename Kind::Item>> walk{};
        walk.run();
    });
}

}  // namespace

int main() {
    test_a_ring<SpscDoors>();
    test_a_ring<MpscDoors>();
    test_a_ring<MpmcDoors>();
    test_a_ring<LaneDoors>();
    test_a_ring<MergeDoors>();
    return 0;
}
