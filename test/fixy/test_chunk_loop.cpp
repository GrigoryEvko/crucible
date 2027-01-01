// Tests of the loop of chunks of fixy/concurrent/ChunkLoop.h.
//
//   count_the_chunks    The number of chunks follows the second cache of the host and the bounds
//                       of the shape.
//   walk_the_sizes      One thread writes a content of each size from no item to many chunks, and
//                       reads the same items back with the mark of the end.
//   walk_the_marks      A cut content, an empty content, and the end of the stream.
//   mint_at_one_site    One call site gives several loops in turn.
//   walk_the_views      A read gives the same Views when the two sides run in two L3 groups.
//   lose_an_end         The writer or the reader ends with no close, and its destructor ends the
//                       process.
//   lose_an_end_beside_a_wait
//                       The same on a thread of its own, while the other side sleeps in the kernel.
//   race_the_contents   The writer and the reader are on two threads.  Each content has another
//                       size, and one side is slower than the other one.
//   race_the_close      The reader closes in the middle of a content.  The writer learns it, waits
//                       for nothing and ends.
//   race_between_groups
//                       The two sides of a ring tell L3 groups that change from chunk to chunk, as
//                       the threads of a program that the kernel moves.  Each item stays the same.
//
// The memory of a loop stands in test_chunk_loop_memory.cpp, and each order of the two threads in
// test/model/test_model_chunk_loop.cpp.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <fixy/concurrent/ChunkRing.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>

#include <foundation/Linear.h>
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
using ::slot_rig::ShortSpin;
using ::slot_rig::WorkerCtx;

using Item = std::uint64_t;
using Items = ::fixy::View<Item const>;
constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// A chunk of 7 items, so a content of some hundred items goes through many chunks.
constexpr std::size_t kItems = 7;
constexpr c::ChunkBytes kSmall{64 + kItems * sizeof(Item)};
using Shape = c::ChunksOf<Item, kSmall, c::MostChunks{8}>;

// A host whose second cache gives a loop of that many small chunks.
[[nodiscard]] constexpr c::HostFacts host_of(std::size_t chunks) noexcept {
    return c::HostFacts{.l2_bytes = (chunks * static_cast<std::size_t>(kSmall) + 1) / 2};
}

// The item at a position of a content, so no two contents hold the same items.
[[nodiscard]] constexpr Item item_of(Item content, Item position) noexcept {
    return (content + 1) * 0x9E3779B97F4A7C15u + position;
}

void count_the_chunks() noexcept {
    constexpr c::ChunkBytes kChunk{std::size_t{64} << 10};
    constexpr c::MostChunks kMost{64};
    auto const chunks = [](std::size_t l2_bytes) noexcept {
        return c::count_chunks_for<kChunk, kMost>(c::HostFacts{.l2_bytes = l2_bytes}).raw();
    };
    CRUCIBLE_TEST_ASSERT(kTest, chunks(std::size_t{1} << 20) == 32);
    CRUCIBLE_TEST_ASSERT(kTest, chunks(std::size_t{2} << 20) == 64);
    CRUCIBLE_TEST_ASSERT(kTest, chunks(std::size_t{256} << 10) == 8);
    // A small device, a host with no fact, and a host past the bound of the shape.
    CRUCIBLE_TEST_ASSERT(kTest, chunks(std::size_t{32} << 10) == 2 && chunks(0) == 2);
    CRUCIBLE_TEST_ASSERT(kTest, chunks(std::size_t{1} << 30) == 64 && chunks(~std::size_t{0}) == 64);
}

// What a reader got of one content.
struct Seen {
    Item content = 0;
    Item items = 0;
    bool is_same = true;
};

[[nodiscard]] auto look_at(Seen& seen) noexcept {
    return [&seen](Items items) noexcept {
        for (Item const item : items) {
            seen.is_same = seen.is_same && item == item_of(seen.content, seen.items);
            ++seen.items;
        }
    };
}

// The codes of the answers of a read.
enum class Answer : std::uint8_t {
    goes_on,
    whole,
    cut,
    empty,
    ended,
};

template <class Got>
[[nodiscard]] Answer answer_of(Got const& got) noexcept {
    if (got.template is<c::StreamEnded>()) return Answer::ended;
    if (got.template is<c::ContentWhole>()) return Answer::whole;
    if (got.template is<c::ContentCut>()) return Answer::cut;
    if constexpr (requires { got.template is<c::RingEmpty>(); }) {
        if (got.template is<c::RingEmpty>()) return Answer::empty;
    }
    return Answer::goes_on;
}

[[nodiscard]] bool is_passed(c::ContentSent const& sent) noexcept { return sent.is<c::ContentPassed>(); }

// How a content goes into its sink: one put for each item, one call that makes each item, or runs of
// a length that is no divisor of a chunk.
enum class Put : std::uint8_t {
    one_by_one,
    made,
    in_runs,
};
constexpr ::fixy::FixedArray<Put, 3> kPuts{Put::one_by_one, Put::made, Put::in_runs};

template <class Sink>
void write_items(Sink& sink, Item content, Item items, Put how) noexcept {
    if (how == Put::one_by_one) {
        for (Item position = 0; position < items; ++position)
            if (!sink.put(item_of(content, position))) return;
        return;
    }
    if (how == Put::made) {
        static_cast<void>(
            sink.put_each(items, [content](std::size_t position) noexcept { return item_of(content, position); }));
        return;
    }
    ::fixy::FixedArray<Item, 10> run{};
    for (Item position = 0; position < items;) {
        Item const count = ::fixy::min(items - position, Item{10});
        for (::fixy::Index<10> const place : ::fixy::IndexRange<10>{})
            run.set(place, item_of(content, position + place.raw()));
        if (!sink.put_run(run.view().prefix_up_to(count))) return;
        position += count;
    }
}

void walk_the_sizes() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    // Eight chunks hold 56 items, and one thread reads only after it wrote.
    for (Item const chunks : ::fixy::FixedArray<Item, 3>{2, 3, 8}) {
        static_cast<void>(c::mint_chunk_loop<Shape>(host_of(chunks), [&ctx, chunks](auto& loop, auto writer,
                                                                                    auto reader) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, loop.limit() == chunks);
            Item content = 0;
            for (Item items = 0; items <= chunks * kItems; ++items) {
                for (Put const how : kPuts) {
                    CRUCIBLE_TEST_ASSERT(kTest, is_passed(writer.write_content(ctx, [&](auto& sink) noexcept {
                                             write_items(sink, content, items, how);
                                         })));
                    Seen seen{.content = content};
                    CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.read_content(ctx, look_at(seen))) == Answer::whole);
                    CRUCIBLE_TEST_ASSERT(kTest, seen.is_same && seen.items == items);
                    CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.try_read(ctx, look_at(seen))) == Answer::empty);
                    ++content;
                }
            }
            static_cast<void>(std::move(writer).close(ctx));
            static_cast<void>(std::move(reader).close(ctx));
        }));
    }
}

void walk_the_marks() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_chunk_loop<Shape>(host_of(8), [&ctx](auto& loop, auto writer, auto reader) noexcept {
        // A content of two parts and a content that its writer leaves.
        CRUCIBLE_TEST_ASSERT(kTest, is_passed(writer.write_content(ctx, [](auto& sink) noexcept {
                                 write_items(sink, 0, kItems + 1, Put::one_by_one);
                             })));
        CRUCIBLE_TEST_ASSERT(kTest, is_passed(writer.write_content(ctx, [](auto& sink) noexcept {
                                 write_items(sink, 1, 3, Put::made);
                                 return c::ContentEnd::cut;
                             })));
        // No item: the mark alone.
        CRUCIBLE_TEST_ASSERT(kTest, is_passed(writer.write_content(ctx, [](auto&) noexcept {})));
        static_cast<void>(std::move(writer).close(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, !loop.has_each_side_ended());

        Seen seen{};
        CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.try_read(ctx, look_at(seen))) == Answer::goes_on);
        CRUCIBLE_TEST_ASSERT(kTest, seen.items == kItems);
        CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.read_waiting(ctx, look_at(seen))) == Answer::whole);
        CRUCIBLE_TEST_ASSERT(kTest, seen.items == kItems + 1 && seen.is_same);
        seen = Seen{.content = 1};
        CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.read_content(ctx, look_at(seen))) == Answer::cut);
        CRUCIBLE_TEST_ASSERT(kTest, seen.items == 3 && seen.is_same);
        bool is_called = false;
        CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.try_read(ctx, [&is_called](Items) noexcept { is_called = true; }))
                                        == Answer::whole);
        CRUCIBLE_TEST_ASSERT(kTest, !is_called);
        CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.try_read(ctx, look_at(seen))) == Answer::ended);
        CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.read_waiting(ctx, look_at(seen))) == Answer::ended);
        CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.read_content(ctx, look_at(seen))) == Answer::ended);
        static_cast<void>(std::move(reader).close(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, loop.has_each_side_ended());
    }));
}

// The brand of each loop here is that of the one call site, so their ends have one type.
void mint_at_one_site() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    for (Item round = 0; round < 3; ++round) {
        Item const got =
            c::mint_chunk_loop<Shape>(host_of(2 + round), [&ctx, round](auto&, auto writer, auto reader) noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, is_passed(writer.write_content(ctx, [round](auto& sink) noexcept {
                                         write_items(sink, round, round, Put::in_runs);
                                     })));
                // The chunk of this content stays in the loop, and it ends with it.
                CRUCIBLE_TEST_ASSERT(kTest, is_passed(writer.write_content(ctx, [](auto&) noexcept {})));
                static_cast<void>(std::move(writer).close(ctx));
                Seen seen{.content = round};
                CRUCIBLE_TEST_ASSERT(kTest, answer_of(reader.read_content(ctx, look_at(seen))) == Answer::whole);
                CRUCIBLE_TEST_ASSERT(kTest, seen.is_same);
                static_cast<void>(std::move(reader).close(ctx));
                return seen.items;
            });
        CRUCIBLE_TEST_ASSERT(kTest, got == round);
    }
}

// A holder whose member returns early, so its end is lost and no rule sees it.
template <class End>
struct ForgetfulHolder final {
    End end;

    template <class Ctx>
    void finish(Ctx const& ctx, bool is_early) && noexcept {
        if (is_early) return;
        static_cast<void>(std::move(end).close(ctx));
    }
};

enum class LostEnd : std::uint8_t {
    writer,
    reader,
};

template <LostEnd Lost>
void lose_an_end() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_chunk_loop<Shape>(host_of(2), [&ctx](auto&, auto writer, auto reader) noexcept {
        ForgetfulHolder first{std::move(writer)};
        ForgetfulHolder second{std::move(reader)};
        std::move(first).finish(ctx, Lost == LostEnd::writer);
        std::move(second).finish(ctx, Lost == LostEnd::reader);
    }));
}

// A thread loses the end of its side while the other side waits in the kernel for it.
template <class End, class Waiting>
void lose_beside(WorkerCtx const& ctx, End end, Waiting waiting) noexcept {
    ::slot_rig::run_two_sides(
        ctx,
        [own = std::move(end)](auto const& own_ctx) mutable noexcept {
            ForgetfulHolder holder{std::move(own)};
            std::move(holder).finish(own_ctx, true);
        },
        std::move(waiting));
}

template <LostEnd Lost>
void lose_an_end_beside_a_wait() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_chunk_loop<Shape>(host_of(2), [&ctx](auto&, auto writer, auto reader) noexcept {
        if constexpr (Lost == LostEnd::writer) {
            lose_beside(ctx, std::move(writer), [&ctx, own = std::move(reader)]() mutable noexcept {
                static_cast<void>(own.template read_content<ParkAtOnce>(ctx, [](Items) noexcept {}));
                static_cast<void>(std::move(own).close(ctx));
            });
        } else {
            lose_beside(ctx, std::move(reader), [&ctx, own = std::move(writer)]() mutable noexcept {
                while (is_passed(own.template write_content<ParkAtOnce>(
                    ctx, [](auto& sink) noexcept { static_cast<void>(sink.put(1)); }))) {}
                static_cast<void>(std::move(own).close(ctx));
            });
        }
    }));
}

// The side that works longer for each item.
enum class Slower : std::uint8_t {
    none,
    writer,
    reader,
};

void work_a_little(bool is_slower) noexcept {
    if (!is_slower) return;
    for (std::uint32_t pause = 0; pause < 20; ++pause)
        CRUCIBLE_SPIN_PAUSE;
}

constexpr Item kContents = 60;
// Sizes from no item to more than eight chunks, in an order that is no line.
[[nodiscard]] constexpr Item size_of_content(Item content) noexcept { return content * content * 13 % 101; }

template <c::WaitPolicy Policy>
void race_the_contents(std::size_t chunks, Slower slower) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(
        c::mint_chunk_loop<Shape>(host_of(chunks), [&ctx, slower](auto&, auto writer, auto reader) noexcept {
            ::slot_rig::run_two_sides(
                ctx,
                [slower, own = std::move(reader)](auto const& own_ctx) mutable noexcept {
                    Item content = 0;
                    for (bool has_ended = false; !has_ended;) {
                        Seen seen{.content = content};
                        auto const look = look_at(seen);
                        Answer const answer =
                            answer_of(own.template read_content<Policy>(own_ctx, [&look, slower](Items items) noexcept {
                                work_a_little(slower == Slower::reader);
                                look(items);
                            }));
                        has_ended = answer == Answer::ended;
                        if (has_ended) continue;
                        CRUCIBLE_TEST_ASSERT(kTest, answer == Answer::whole && seen.is_same);
                        CRUCIBLE_TEST_ASSERT(kTest, seen.items == size_of_content(content));
                        ++content;
                    }
                    CRUCIBLE_TEST_ASSERT(kTest, content == kContents);
                    static_cast<void>(std::move(own).close(own_ctx));
                },
                [&ctx, slower, own = std::move(writer)]() mutable noexcept {
                    for (Item content = 0; content < kContents; ++content) {
                        CRUCIBLE_TEST_ASSERT(
                            kTest, is_passed(own.template write_content<Policy>(ctx, [&](auto& sink) noexcept {
                                work_a_little(slower == Slower::writer);
                                write_items(sink, content, size_of_content(content),
                                            *kPuts.get(content % 3).expect("one of the three puts"));
                            })));
                    }
                    static_cast<void>(std::move(own).close(ctx));
                });
        }));
}

template <c::WaitPolicy Policy>
void race_the_close(std::size_t chunks, Item chunks_before_the_close) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_chunk_loop<Shape>(host_of(chunks), [&ctx, chunks_before_the_close](auto&, auto writer,
                                                                                                 auto reader) noexcept {
        ::slot_rig::run_two_sides(
            ctx,
            [chunks_before_the_close, own = std::move(reader)](auto const& own_ctx) mutable noexcept {
                Seen seen{};
                for (Item chunk = 0; chunk < chunks_before_the_close; ++chunk) {
                    CRUCIBLE_TEST_ASSERT(kTest, answer_of(own.template read_waiting<Policy>(own_ctx, look_at(seen)))
                                                    == Answer::goes_on);
                }
                CRUCIBLE_TEST_ASSERT(kTest, seen.is_same && seen.items == chunks_before_the_close * kItems);
                static_cast<void>(std::move(own).close(own_ctx));
            },
            [&ctx, own = std::move(writer)]() mutable noexcept {
                // The content has no end, so only the close of the reader ends the body.
                CRUCIBLE_TEST_ASSERT(kTest, !is_passed(own.template write_content<Policy>(ctx, [](auto& sink) noexcept {
                                         Item position = 0;
                                         while (sink.put(item_of(0, position)))
                                             ++position;
                                         CRUCIBLE_TEST_ASSERT(kTest, !sink.put(0));
                                         bool is_made = false;
                                         CRUCIBLE_TEST_ASSERT(kTest,
                                                              !sink.put_each(1, [&is_made](std::size_t) noexcept {
                                                                  is_made = true;
                                                                  return Item{0};
                                                              }));
                                         CRUCIBLE_TEST_ASSERT(kTest, !is_made);
                                     })));
                bool is_called = false;
                CRUCIBLE_TEST_ASSERT(
                    kTest, !is_passed(own.write_content(ctx, [&is_called](auto&) noexcept { is_called = true; })));
                CRUCIBLE_TEST_ASSERT(kTest, !is_called);
                static_cast<void>(std::move(own).close(ctx));
            });
    }));
}

// The owner of a ring with no loop around it, which gives the L3 groups that a test wants.
struct RingOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
};
using Ring = c::ChunkRing<Item, kSmall, c::MostChunks{8}, RingOwner>;

// A read of 1300 items gives the same Views with a take of the lines and with none.
void walk_the_views() noexcept {
    using WideRing = c::ChunkRing<Item, c::ChunkBytes{std::size_t{64} << 10}, c::MostChunks{2}, RingOwner>;
    static_assert(WideRing::run_items == 512);
    constexpr std::uint32_t kWideItems = 1300;
    constexpr c::CachePlace kFirst{::fixy::topology::L3Slot{std::uint16_t{0}}};
    constexpr c::CachePlace kSecond{::fixy::topology::L3Slot{std::uint16_t{1}}};
    WideRing ring{c::ChunkCount<c::MostChunks{2}>::constant<2>()};
    auto writes = ring.open_writer(RingOwner::prove<WideRing::writer_proof>());
    auto reads = ring.open_reader(RingOwner::prove<WideRing::reader_proof>());
    for (c::CachePlace const place : ::fixy::FixedArray<c::CachePlace, 3>{c::CachePlace{}, kFirst, kSecond}) {
        auto chunk = ring.take_empty_proven(RingOwner::prove<WideRing::writer_proof>(), eff::testing::test().alloc,
                                            writes, c::PartPlace::first)
                         .match([](WideRing::box_type empty) noexcept { return empty; },
                                [](c::LaneFull) noexcept -> WideRing::box_type { ::fixy::fatal("a chunk is empty"); },
                                [](c::ConsumerGone) noexcept -> WideRing::box_type { ::fixy::fatal("it reads"); });
        for (std::uint32_t position = 0; position < kWideItems; ++position)
            chunk->cells.store(
                ::fixy::Index<WideRing::chunk_items>::check(position).expect("a chunk has more items than the test"),
                item_of(0, position));
        ring.pass_proven(RingOwner::prove<WideRing::writer_proof>(), writes,
                         c::ChunkHeader{.items = kWideItems, .place = kFirst}, std::move(chunk));
        Seen seen{};
        ::fixy::FixedList<std::size_t, 4> sizes{};
        auto const got = ring.try_read_proven(RingOwner::prove<WideRing::reader_proof>(), reads, place,
                                              [&seen, &sizes](Items items) noexcept {
                                                  static_cast<void>(sizes.append(items.size()).expect("four Views"));
                                                  look_at(seen)(items);
                                              });
        CRUCIBLE_TEST_ASSERT(kTest, got.is<c::PartMark>() && seen.is_same && seen.items == kWideItems);
        ::fixy::FixedArray<std::size_t, 3> const wanted{512, 512, 276};
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::equal(sizes.view(), wanted.view()));
    }
    ring.end_writer_proven(RingOwner::prove<WideRing::writer_proof>(), std::move(writes));
    ring.end_reader_proven(RingOwner::prove<WideRing::reader_proof>(), std::move(reads));
}

// The group of a side at a chunk: none, the first one or the second one.
[[nodiscard]] c::CachePlace place_at(Item chunk, Item turns) noexcept {
    Item const turn = chunk / turns % 3;
    if (turn == 0) return c::CachePlace{};
    return c::CachePlace{::fixy::topology::L3Slot{turn == 1 ? std::uint16_t{0} : std::uint16_t{1}}};
}

void race_between_groups() noexcept {
    constexpr Item kChunks = 2000;
    WorkerCtx const ctx{eff::testing::bg()};
    Ring ring{c::ChunkCount<c::MostChunks{8}>::constant<3>()};
    auto writes = ring.open_writer(RingOwner::prove<Ring::writer_proof>());
    auto reads = ring.open_reader(RingOwner::prove<Ring::reader_proof>());
    ::slot_rig::run_two_sides(
        ctx,
        [&ring, own = std::move(reads)]() mutable noexcept {
            Seen seen{};
            Item chunk = 0;
            for (bool has_ended = false; !has_ended;) {
                ring.try_read_proven(RingOwner::prove<Ring::reader_proof>(), own, place_at(chunk, 2), look_at(seen))
                    .match([&chunk](c::PartMark) noexcept { ++chunk; },
                           [](c::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                           [&has_ended](c::StreamEnded) noexcept { has_ended = true; });
            }
            CRUCIBLE_TEST_ASSERT(kTest, chunk == kChunks && seen.is_same && seen.items == kChunks * kItems);
            ring.end_reader_proven(RingOwner::prove<Ring::reader_proof>(), std::move(own));
        },
        [&ring, own = std::move(writes)]() mutable noexcept {
            for (Item chunk = 0; chunk != kChunks;) {
                ring.take_empty_proven(RingOwner::prove<Ring::writer_proof>(), eff::testing::test().alloc, own,
                                       c::PartPlace::later)
                    .match(
                        [&ring, &own, &chunk](Ring::box_type empty) noexcept {
                            for (::fixy::Index<kItems> const place : ::fixy::IndexRange<kItems>{})
                                empty->cells.store(place, item_of(0, chunk * kItems + place.raw()));
                            ring.pass_proven(RingOwner::prove<Ring::writer_proof>(), own,
                                             c::ChunkHeader{.items = kItems, .place = place_at(chunk, 3)},
                                             std::move(empty));
                            ++chunk;
                        },
                        [](c::LaneFull) noexcept { CRUCIBLE_SPIN_PAUSE; },
                        [](c::ConsumerGone) noexcept { ::fixy::fatal("the reader reads to the end"); });
            }
            ring.end_writer_proven(RingOwner::prove<Ring::writer_proof>(), std::move(own));
        });
}

}  // namespace

int main() {
    // The children start while the test has one thread.
    constexpr ::fixy::TextView kLostWriter{"the writer of a loop of chunks ended with no close"};
    constexpr ::fixy::TextView kLostReader{"the reader of a loop of chunks ended with no close"};
    ::fixy::check::expect_dies(kTest, lose_an_end<LostEnd::writer>, kLostWriter);
    ::fixy::check::expect_dies(kTest, lose_an_end<LostEnd::reader>, kLostReader);
    ::fixy::check::expect_dies(kTest, lose_an_end_beside_a_wait<LostEnd::writer>, kLostWriter);
    ::fixy::check::expect_dies(kTest, lose_an_end_beside_a_wait<LostEnd::reader>, kLostReader);
    count_the_chunks();
    walk_the_sizes();
    walk_the_marks();
    mint_at_one_site();
    walk_the_views();
    ::fixy::check::pass(kTest, "  a content of each size arrives with its end\n");
    for (std::uint32_t round = 0; round < 10; ++round) {
        for (std::size_t const chunks : ::fixy::FixedArray<std::size_t, 3>{2, 3, 8}) {
            for (Slower const slower : ::fixy::FixedArray<Slower, 3>{Slower::none, Slower::writer, Slower::reader}) {
                race_the_contents<ShortSpin>(chunks, slower);
                race_the_contents<ParkAtOnce>(chunks, slower);
            }
            for (Item const before : ::fixy::FixedArray<Item, 3>{0, 1, 9}) {
                race_the_close<ShortSpin>(chunks, before);
                race_the_close<ParkAtOnce>(chunks, before);
            }
        }
        race_between_groups();
    }
    ::fixy::check::pass(kTest, "test_chunk_loop: PASSED\n");
    return 0;
}
