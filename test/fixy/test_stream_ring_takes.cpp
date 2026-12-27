// The consumer of fixy/concurrent/StreamRing.h stores into the lines that it read, and no such
// store goes into a slot that its tail gave back (the lines that come back).  Two threads bring
// the producer to those slots at the time of the store.  The test means the most under
// ThreadSanitizer.
//
// Rings with one defect
//   Each of these rings fails the test under ThreadSanitizer.  A person who changes the takes
//   plants the defects again, one at a time in a copy of the header:
//     - A visit, a batch or the publish of an empty pop, or a position that opens, forgets that
//       its tail stands inside the line.
//     - A pop takes a whole line with a tail inside it, and a batch or a visit starts its take
//       one slot before the tail.
//     - A batch, or a visit that goes line by line, takes its lines after the publish of its tail.
//   The model checker finds the other late takes (test/model/test_model_stream_ring.cpp).

#include "stream_ring_threads.h"

#include <fixy/os/OwnedThread.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
using namespace fixy_test::stream_ring;

// What publishes the tail in the middle of a line.
enum class TailBy : std::uint8_t {
    batch,
    empty_pop,
    end_of_the_consumer,
};

// The items that wait when the door takes the rest of the line.
enum class Fill : std::uint8_t {
    // The ring was full before the tail too, so the consumer is behind.
    full_from_the_start,
    // The ring was short at the last look of the consumer.  Then the producer filled it up to
    // the slots before the tail, so it writes them while the door runs.
    up_to_the_line,
    // The same, and the producer wrote those slots too.  So it writes the slots of the door as
    // soon as a tail gives them back.
    full,
};

struct Round final {
    TakeBy by = TakeBy::pop;
    Fill fill = Fill::full;
    TailBy tail = TailBy::batch;
};

// A batch takes its first line while the producer writes the slots before the tail, and its last
// line before the producer has it back.  So the short batches come with both fills.
inline constexpr ::fixy::FixedArray<Round, 9> kKinds{
    Round{TakeBy::pop, Fill::full_from_the_start},
    Round{TakeBy::batch, Fill::full_from_the_start},
    Round{TakeBy::visit, Fill::full_from_the_start},
    Round{TakeBy::pop, Fill::up_to_the_line},
    Round{TakeBy::batch, Fill::up_to_the_line},
    Round{TakeBy::batch, Fill::full},
    Round{TakeBy::visit, Fill::up_to_the_line},
    Round{TakeBy::pop, Fill::up_to_the_line, TailBy::empty_pop},
    Round{TakeBy::pop, Fill::up_to_the_line, TailBy::end_of_the_consumer},
};

// Each round brings a tail to the middle of a line, and its tail gives the first slots of that
// line back.  Then a door takes the rest of the line with the count that the consumer knows.  So
// a store of the consumer into a slot that a tail gave back meets a write of the producer.
template <class Ring>
void test_no_store_goes_behind_the_tail() {
    using Item = typename Ring::value_type;
    using Position = typename Ring::ConsumerPosition;
    constexpr std::uint64_t kRoundsOfAKind = 40;
    constexpr std::uint64_t kLine = Ring::line_items;
    constexpr std::uint64_t kHalf = kLine / 2;
    constexpr std::size_t kMostBatch = 2 * kLine;
    // The producer may push that many items after a full ring, so it waits for room there.
    constexpr std::uint64_t kBeyond = 4 * kLine;
    static_assert(kLine > 2, "the first tail of a round stands inside a line");
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Ring ring{};
    Waits waits{};
    // The producer pushes while fewer items than allowed went into the ring, until the end.
    ::fixy::Atomic<std::uint64_t> allowed{0};
    ::fixy::Atomic<bool> is_ended{false};
    ::fixy::Atomic<std::uint64_t> pushed{0};
    std::uint64_t taken = 0;
    bool is_right = true;
    auto producer = [&ring, &waits, &allowed, &is_ended, &pushed](auto const& bg) noexcept {
        auto own = ring.open_producer(StreamOwner::producer<Ring>());
        for (std::uint64_t next = 0; !is_ended.load_acquire();) {
            bool is_pushed = false;
            c::wait_for<Waits::Policy>(bg, waits.room, [&]() noexcept {
                is_pushed = next < allowed.load_acquire()
                         && ring.try_push_proven(StreamOwner::producer<Ring>(), own, item_of<Item>(next));
                return is_pushed || is_ended.load_acquire();
            });
            if (!is_pushed) return;
            pushed.store_release(++next);
            waits.items.notify_one(bg);
        }
    };
    auto consumer = [&ring, &waits, &allowed, &is_ended, &pushed, &taken, &is_right](auto const& bg) noexcept {
        auto const judge = [&taken, &is_right](Item const& item) noexcept {
            is_right = is_right && is_item(item, taken);
            ++taken;
        };
        auto const open = [&ring]() noexcept { return ring.open_consumer(StreamOwner::consumer<Ring>()); };
        auto const end = [&](Position&& own) noexcept {
            ring.end_consumer_proven(StreamOwner::consumer<Ring>(), std::move(own));
            waits.room.notify_one(bg);
        };
        // Each door below takes what waits, and it does not wait for an item.
        auto const pop = [&](Position& own, std::uint64_t pops) noexcept {
            for (; pops != 0; --pops) {
                for (Item const& item : ring.try_pop_proven(StreamOwner::consumer<Ring>(), own))
                    judge(item);
            }
        };
        auto const take_batch = [&](Position& own, std::uint64_t most) noexcept {
            auto const [count, items] = ::fixy::build_fixed_array<Item, kMostBatch>([&](auto out) noexcept {
                return ring.try_pop_batch_proven(StreamOwner::consumer<Ring>(), own,
                                                 ::foundation::core::take_prefix_up_to(std::move(out), most));
            });
            for (Item const& item : items.view().prefix_up_to(count))
                judge(item);
        };
        auto const visit = [&](Position& own) noexcept {
            static_cast<void>(ring.try_visit_proven(StreamOwner::consumer<Ring>(), own,
                                                    [&judge](::fixy::View<Item const> run) noexcept {
                                                        for (Item const& item : run)
                                                            judge(item);
                                                    }));
        };
        auto const allow = [&](std::uint64_t count) noexcept {
            allowed.store_release(count);
            waits.room.notify_one(bg);
        };
        auto const wait_until_pushed = [&](std::uint64_t count) noexcept {
            c::wait_for<Waits::Policy>(bg, waits.items,
                                       [&pushed, count]() noexcept { return pushed.load_acquire() >= count; });
        };
        auto const allow_and_wait = [&](std::uint64_t count) noexcept {
            allow(count);
            wait_until_pushed(count);
        };
        auto const take_each = [&](Position& own) noexcept {
            for (std::uint64_t const last = allowed.load_acquire(); taken < last;) {
                std::uint64_t const before = taken;
                c::wait_for<Waits::Policy>(bg, waits.items, [&]() noexcept {
                    take_batch(own, kMostBatch);
                    return taken != before;
                });
                waits.room.notify_one(bg);
            }
        };
        // Takes each item, and then single items up to the middle of the next line.  The last pop
        // finds an empty ring.
        auto const pop_to_the_middle = [&](Position& own, bool has_empty_pop) noexcept {
            take_each(own);
            std::uint64_t const part = kLine - taken % kLine + kHalf;
            allow_and_wait(taken + part);
            pop(own, part + (has_empty_pop ? 1 : 0));
        };
        auto const run_round = [&](Round const& kind) noexcept {
            bool const is_full = kind.fill == Fill::full_from_the_start;
            if (kind.tail == TailBy::end_of_the_consumer) {
                Position before = open();
                pop_to_the_middle(before, false);
                end(std::move(before));
            }
            Position own = open();
            if (kind.tail == TailBy::empty_pop) pop_to_the_middle(own, true);
            std::uint64_t tail = taken;
            if (kind.tail == TailBy::batch) {
                if (!is_full) take_each(own);
                // The items up to the middle of the next line, and enough items for the door that
                // follows, so that it does not look again.
                std::uint64_t const part = kLine - taken % kLine + kHalf;
                std::uint64_t const first = is_full ? Ring::most_items : part + kMostBatch + 1;
                allow(taken + first + (is_full ? kBeyond : 0));
                wait_until_pushed(taken + first);
                take_batch(own, part);
                tail = taken;
            } else {
                // The pop of one item looks at the ring while few items wait there.
                allow_and_wait(taken + kMostBatch + 1);
                pop(own, 1);
            }
            allow(tail + Ring::most_items + kBeyond);
            if (!is_full) wait_until_pushed(tail + Ring::most_items - (kind.fill == Fill::full ? 0 : kHalf));
            // The last pop goes on to the next line, and that pop publishes a tail.
            if (kind.by == TakeBy::pop) pop(own, kLine - taken % kLine + 1);
            if (kind.by == TakeBy::batch) take_batch(own, kMostBatch);
            if (kind.by == TakeBy::visit) visit(own);
            take_batch(own, kMostBatch);
            end(std::move(own));
        };
        for (std::uint64_t round = 0; round < kRoundsOfAKind; ++round) {
            for (Round const& kind : kKinds)
                run_round(kind);
        }
        Position last = open();
        take_each(last);
        end(std::move(last));
        is_ended.store_release(true);
        waits.room.notify_one(bg);
    };
    ::fixy::thread::run_joined_raw_probe(ctx, kTest, "the bare ring is the state under test",
                                         ::fixy::thread::ThreadOptions{}, std::move(producer), std::move(consumer))
        .expect("the thread door starts the producer and the consumer of the rounds");
    CRUCIBLE_TEST_ASSERT(kTest, is_right && taken == pushed.load_acquire());
}

}  // namespace

int main() {
    // Each door of these rings takes its lines, in the smallest rings that do so.
    test_no_store_goes_behind_the_tail<Stream<Wide<3>, 1536>>();
    test_no_store_goes_behind_the_tail<Stream<std::uint64_t, 4096>>();
    // The visits of these rings hold their body three times and ask for a line ahead.  The first
    // ring is the smallest one that asks, and the second one also takes its lines.
    test_on_one_thread<Stream<std::uint64_t, 140>>();
    test_on_one_thread<Stream<std::uint64_t, 4096>>();
    return 0;
}
