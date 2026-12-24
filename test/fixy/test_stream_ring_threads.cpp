// Two threads over fixy/concurrent/StreamRing.h: one pushes and one takes, and each role
// moves to a new thread after each turn.  The test means the most under ThreadSanitizer.

#include "stream_ring_walk.h"

#include <fixy/concurrent/EventCount.h>
#include <fixy/os/OwnedThread.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
using namespace fixy_test::stream_ring;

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
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<std::uint64_t, 1>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<std::uint64_t, 64>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<std::uint64_t, 512>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<Wide<2>, 1>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<Wide<2>, 256>>();
    test_two_threads_keep_the_order_over_each_move_of_a_role<Stream<Wide<3>, 64>>();
    return 0;
}
