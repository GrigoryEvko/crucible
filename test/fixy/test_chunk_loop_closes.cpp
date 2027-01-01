// What each side of the loop of chunks of fixy/concurrent/ChunkLoop.h sees of a close of the other one,
// and the Views of items whose size divides neither a chunk nor a View.
//
//   close_with_a_chunk_in_hand
//                     The reader closes while the writer holds a chunk with free cells.  The puts that fit
//                     in that chunk are taken, and the first put after it finds no reader
//   close_before_the_last_part
//                     The same with a content that ends inside of the chunk in hand
//   close_at_each_point
//                     One thread writes some contents, reads some chunks and closes both sides, in each
//                     order of the two closes.  The chunks end with the loop, and AddressSanitizer finds
//                     one that does not
//   walk_the_wide_items
//                     A content of each size gives the same Views for each way to put its items, with and
//                     without a take of the lines
//   race_the_wide_items
//                     The two sides tell two L3 groups, and the writer gets each chunk back after the
//                     take of its lines

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <fixy/concurrent/ChunkRing.h>
#include <fixy/os/Topology.h>

#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::slot_rig::ParkAtOnce;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
using Items = ::fixy::View<Item const>;
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

constexpr std::size_t kItems = 7;
using Shape = c::ChunksOf<Item, c::ChunkBytes{64 + kItems * sizeof(Item)}, c::MostChunks{8}>;

// A host whose second cache gives a loop of that many chunks.
[[nodiscard]] constexpr c::HostFacts host_of(std::size_t chunks) noexcept {
    return c::HostFacts{.l2_bytes = (chunks * static_cast<std::size_t>(Shape::chunk_bytes) + 1) / 2};
}

// A point that one thread reaches and the other one waits for.
class Point final {
    ::fixy::Atomic<bool> is_reached_{false};

public:
    void reach() noexcept { is_reached_.store_release(true); }
    void wait() const noexcept {
        while (!is_reached_.load_acquire())
            CRUCIBLE_SPIN_PAUSE;
    }
};

// The door through which an item goes into a content.
enum class Door : std::uint8_t {
    put,
    put_each,
    put_run,
};

template <class Sink>
[[nodiscard]] bool put_one(Sink& sink, Door door) noexcept {
    if (door == Door::put) return sink.put(5);
    if (door == Door::put_each) return sink.put_each(1, [](std::size_t) noexcept { return Item{5}; });
    ::fixy::FixedArray<Item, 2> const two{5, 5};
    return sink.put_run(two.view().prefix_up_to(1));
}

// The writer puts three items into a chunk of seven, the reader closes, and the writer then puts more.
void close_with_a_chunk_in_hand(Door door, Item later_puts) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    Point is_open{};
    Point is_closed{};
    Item taken = 0;
    bool is_passed = false;
    bool is_called = false;
    static_cast<void>(c::mint_chunk_loop<Shape>(host_of(3), [&](auto&, auto writer, auto reader) noexcept {
        ::slot_rig::run_two_sides(
            ctx,
            [&is_open, &is_closed, own = std::move(reader)](auto const& own_ctx) mutable noexcept {
                is_open.wait();
                static_cast<void>(std::move(own).close(own_ctx));
                is_closed.reach();
            },
            [&, own = std::move(writer)]() mutable noexcept {
                is_passed = own.template write_content<ParkAtOnce>(ctx,
                                                                   [&](auto& sink) noexcept {
                                                                       for (Item put = 0; put < 3; ++put)
                                                                           CRUCIBLE_TEST_ASSERT(kTest, sink.put(put));
                                                                       is_open.reach();
                                                                       is_closed.wait();
                                                                       for (Item put = 0; put < later_puts; ++put)
                                                                           if (put_one(sink, door)) ++taken;
                                                                   })
                                .template is<c::ContentPassed>();
                CRUCIBLE_TEST_ASSERT(
                    kTest,
                    own.write_content(ctx, [&](auto&) noexcept { is_called = true; }).template is<c::ConsumerGone>());
                static_cast<void>(std::move(own).close(ctx));
            });
    }));
    // The chunk in the hand of the writer has four free cells.
    CRUCIBLE_TEST_ASSERT(kTest, taken == ::fixy::min(later_puts, Item{4}));
    CRUCIBLE_TEST_ASSERT(kTest, is_passed == (later_puts <= 4));
    CRUCIBLE_TEST_ASSERT(kTest, !is_called);
}

// Writes contents of eight items, two chunks each, reads some chunks and closes.
void close_at_each_point(std::size_t limit, Item contents, Item reads, bool writer_first) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_chunk_loop<Shape>(host_of(limit), [&](auto& loop, auto writer, auto reader) noexcept {
        for (Item content = 0; content < contents; ++content) {
            CRUCIBLE_TEST_ASSERT(kTest, writer
                                            .write_content(ctx,
                                                           [](auto& sink) noexcept {
                                                               static_cast<void>(sink.put_each(
                                                                   kItems + 1, [](std::size_t position) noexcept {
                                                                       return Item{position};
                                                                   }));
                                                           })
                                            .template is<c::ContentPassed>());
        }
        for (Item read = 0; read < reads; ++read)
            static_cast<void>(reader.try_read(ctx, [](Items) noexcept {}));
        // One more content reuses a chunk that came back, when two of them are free.
        if (2 * contents + 2 <= limit + reads) {
            CRUCIBLE_TEST_ASSERT(kTest, writer
                                            .write_content(ctx,
                                                           [](auto& sink) noexcept {
                                                               for (Item put = 0; put <= kItems; ++put)
                                                                   static_cast<void>(sink.put(put));
                                                           })
                                            .template is<c::ContentPassed>());
        }
        if (writer_first) {
            static_cast<void>(std::move(writer).close(ctx));
            static_cast<void>(std::move(reader).close(ctx));
        } else {
            static_cast<void>(std::move(reader).close(ctx));
            CRUCIBLE_TEST_ASSERT(kTest,
                                 writer.write_content(ctx, [](auto&) noexcept {}).template is<c::ConsumerGone>());
            static_cast<void>(std::move(writer).close(ctx));
        }
        CRUCIBLE_TEST_ASSERT(kTest, loop.has_each_side_ended());
    }));
}

// An item of 24 bytes.  A View holds 170 of them, which end inside of a line, and a chunk of 10,000 bytes
// holds 414.
struct Wide final {
    ::fixy::FixedArray<Item, 3> words{};
};
using Wides = ::fixy::View<Wide const>;

[[nodiscard]] constexpr Wide wide_of(Item position) noexcept {
    return Wide{.words = {position, position * 3, ~position}};
}
[[nodiscard]] bool is_wide_of(Wide const& wide, Item position) noexcept {
    return wide.words.at(::fixy::index<0>()) == position && wide.words.at(::fixy::index<1>()) == position * 3
        && wide.words.at(::fixy::index<2>()) == ~position;
}

struct WideOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
};
using WideRing = c::ChunkRing<Wide, c::ChunkBytes{10000}, c::MostChunks{4}, WideOwner>;
static_assert(WideRing::chunk_items == 414 && WideRing::run_items == 170);
constexpr c::CachePlace kFirst{::fixy::topology::L3Slot{std::uint16_t{0}}};
constexpr c::CachePlace kSecond{::fixy::topology::L3Slot{std::uint16_t{1}}};

// A content of each size around the borders of a View and of a chunk.
using WideShape = c::ChunksOf<Wide, c::ChunkBytes{10000}, c::MostChunks{4}>;
void walk_the_wide_items() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    for (Item const items :
         ::fixy::FixedArray<Item, 14>{0, 1, 169, 170, 171, 340, 341, 413, 414, 415, 828, 829, 1655, 1656}) {
        static_cast<void>(c::mint_chunk_loop<WideShape>(
            c::HostFacts{.l2_bytes = 20000}, [&ctx, items](auto& loop, auto writer, auto reader) noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, loop.limit() == 4);
                for (Door const door : ::fixy::FixedArray<Door, 3>{Door::put, Door::put_each, Door::put_run}) {
                    bool const is_passed =
                        writer
                            .write_content(ctx,
                                           [items, door](auto& sink) noexcept {
                                               if (door == Door::put_each) {
                                                   static_cast<void>(sink.put_each(
                                                       items, [](std::size_t at) noexcept { return wide_of(at); }));
                                                   return;
                                               }
                                               if (door == Door::put) {
                                                   for (Item at = 0; at < items; ++at)
                                                       static_cast<void>(sink.put(wide_of(at)));
                                                   return;
                                               }
                                               // Runs of at most five items, so a run also crosses the
                                               // end of a chunk.
                                               for (Item at = 0; at < items; at += 5) {
                                                   ::fixy::FixedArray<Wide, 5> run{};
                                                   for (::fixy::Index<5> const place : ::fixy::IndexRange<5>{})
                                                       run.set(place, wide_of(at + place.raw()));
                                                   static_cast<void>(sink.put_run(run.view().prefix_up_to(items - at)));
                                               }
                                           })
                            .template is<c::ContentPassed>();
                    CRUCIBLE_TEST_ASSERT(kTest, is_passed);
                    Item seen = 0;
                    bool is_same = true;
                    static_cast<void>(reader.read_content(ctx, [&seen, &is_same, items](Wides part) noexcept {
                        // The length of each View from the count of the items alone.
                        Item const in_chunk = seen % 414;
                        Item const wanted = ::fixy::min(::fixy::min(Item{170}, 414 - in_chunk), items - seen);
                        is_same = is_same && part.size() == wanted && in_chunk % 170 == 0;
                        for (Wide const& wide : part)
                            is_same = is_same && is_wide_of(wide, seen++);
                    }));
                    CRUCIBLE_TEST_ASSERT(kTest, is_same && seen == items);
                }
                static_cast<void>(std::move(writer).close(ctx));
                static_cast<void>(std::move(reader).close(ctx));
            }));
    }
}

void race_the_wide_items() noexcept {
    constexpr Item kChunks = 3000;
    WorkerCtx const ctx{eff::testing::bg()};
    WideRing ring{c::ChunkCount<c::MostChunks{4}>::constant<2>()};
    auto writes = ring.open_writer(WideOwner::prove<WideRing::writer_proof>());
    auto reads = ring.open_reader(WideOwner::prove<WideRing::reader_proof>());
    ::slot_rig::run_two_sides(
        ctx,
        [&ring, own = std::move(reads)]() mutable noexcept {
            Item seen = 0;
            bool is_same = true;
            for (bool has_ended = false; !has_ended;) {
                ring.try_read_proven(WideOwner::prove<WideRing::reader_proof>(), own, kSecond,
                                     [&seen, &is_same](Wides part) noexcept {
                                         for (Wide const& wide : part)
                                             is_same = is_same && is_wide_of(wide, seen++);
                                     })
                    .match([](c::PartMark) noexcept {}, [](c::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                           [&has_ended](c::StreamEnded) noexcept { has_ended = true; });
            }
            CRUCIBLE_TEST_ASSERT(kTest, is_same && seen == kChunks * WideRing::chunk_items);
            ring.end_reader_proven(WideOwner::prove<WideRing::reader_proof>(), std::move(own));
        },
        [&ring, own = std::move(writes)]() mutable noexcept {
            for (Item chunk = 0; chunk != kChunks;) {
                ring.take_empty_proven(WideOwner::prove<WideRing::writer_proof>(), eff::testing::test().alloc, own,
                                       c::PartPlace::first)
                    .match(
                        [&ring, &own, &chunk](WideRing::box_type empty) noexcept {
                            empty->cells.store_each(::fixy::index<0>(), WideRing::chunk_items,
                                                    [chunk](std::size_t at) noexcept {
                                                        return wide_of(chunk * WideRing::chunk_items + at);
                                                    });
                            ring.pass_proven(WideOwner::prove<WideRing::writer_proof>(), own,
                                             c::ChunkHeader{.items = WideRing::chunk_items, .place = kFirst},
                                             std::move(empty));
                            ++chunk;
                        },
                        [](c::LaneFull) noexcept { CRUCIBLE_SPIN_PAUSE; },
                        [](c::ConsumerGone) noexcept { ::fixy::fatal("the reader reads to the end"); });
            }
            ring.end_writer_proven(WideOwner::prove<WideRing::writer_proof>(), std::move(own));
        });
}

}  // namespace

int main() {
    for (Door const door : ::fixy::FixedArray<Door, 3>{Door::put, Door::put_each, Door::put_run}) {
        for (Item const later : ::fixy::FixedArray<Item, 5>{0, 1, 4, 5, 9})
            close_with_a_chunk_in_hand(door, later);
    }
    for (std::size_t const limit : ::fixy::FixedArray<std::size_t, 3>{2, 3, 8}) {
        for (Item contents = 0; 2 * contents <= limit; ++contents) {
            for (Item reads = 0; reads <= 2 * contents; ++reads) {
                close_at_each_point(limit, contents, reads, true);
                close_at_each_point(limit, contents, reads, false);
            }
        }
    }
    walk_the_wide_items();
    race_the_wide_items();
    ::fixy::check::pass(kTest, "test_chunk_loop_closes: PASSED\n");
    return 0;
}
