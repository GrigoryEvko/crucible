// The loop of chunks of fixy/concurrent/ChunkLoop.h gives each item of each content to its reader,
// with the end of the content, in each execution of some small programs.
//
//   run_contents      two chunks that go round, contents of one part, of more parts than chunks and
//                     of no item, and the end of the stream
//   run_a_reader_that_closes
//                     the reader closes before the end of a content, and the writer ends too
//   run_a_close_inside_a_call
//                     the same, and the end of a chunk comes inside one put_each
//   run_a_close_between_contents
//                     each chunk is the first part of a content, and the reader closes between two
//                     contents
//   run_with_no_join  the loop ends as soon as its look finds the end of each side, and no join
//                     comes before that.  So the orders of the loop alone put each access of the two
//                     threads before the end of the chunks
//
// A chunk holds two items.  Each wait parks at once, so a missing notify leaves a thread with no
// step.  The part orders weakens each order of the file of the ring, one at a time, and one of the
// programs then fails.

#include "Litmus.h"
#include "Runtime.h"

#include <fixy/Core.h>
#include <fixy/concurrent/ChunkLoop.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace model = crucible::test::model;
namespace cc = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using cc::operator""_us;
using ParkAtOnce = cc::SpinFor<0_us>;
using Item = std::uint32_t;
using Items = ::fixy::View<Item const>;
using WaitCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kItems = 2;
constexpr cc::MostChunks kMost{2};
using Shape = cc::ChunksOf<Item, cc::ChunkBytes{cc::chunk_header_bytes + kItems * sizeof(Item)}, kMost>;

template <class Body>
void with_loop(model::Run run, Body&& body) noexcept {
    auto const expect_ends = [run](auto const& loop, auto const& /*key*/) noexcept {
        run.require(loop.has_each_side_ended(), "the mint found a side that did not end");
    };
    model::with_channel<Shape>(cc::ChunkCount<kMost>::constant<2>(), static_cast<Body&&>(body), expect_ends);
}

// Writes contents of the sizes, whose items count on from zero, and closes.
template <class Writer, class... Sizes>
void write_and_close(model::Run run, Writer writer, Sizes... sizes) noexcept {
    WaitCtx const ctx{eff::testing::bg()};
    Item next = 0;
    auto const write = [run, &ctx, &writer, &next](Item size) noexcept {
        bool const is_passed = writer
                                   .template write_content<ParkAtOnce>(ctx,
                                                                       [&next, size](auto& sink) noexcept {
                                                                           for (Item put = 0; put != size; ++put)
                                                                               if (sink.put(next)) ++next;
                                                                       })
                                   .template is<cc::ContentPassed>();
        run.require(is_passed, "the reader stays to the end");
    };
    (write(sizes), ...);
    static_cast<void>(std::move(writer).close(ctx));
}

// Reads to the end of the stream and closes.  The stream has that many contents and items.
template <class Reader>
void read_and_close(model::Run run, Reader reader, Item contents, Item items) noexcept {
    WaitCtx const ctx{eff::testing::bg()};
    Item next = 0;
    Item ended = 0;
    for (bool has_ended = false; !has_ended;) {
        auto const look = [run, &next](Items part) noexcept {
            for (Item const item : part)
                run.require(item == next++, "an item is lost or out of order");
        };
        reader.template read_content<ParkAtOnce>(ctx, look).match(
            [&ended](cc::ContentWhole) noexcept { ++ended; },
            [run](cc::ContentCut) noexcept { run.require(false, "no content of the program is cut"); },
            [&has_ended](cc::StreamEnded) noexcept { has_ended = true; });
    }
    run.require(ended == contents && next == items, "the stream ended before an item or a content");
    static_cast<void>(std::move(reader).close(ctx));
}

template <Item... Sizes>
void run_contents(model::Run run) noexcept {
    with_loop(run, [run](auto&, auto writer, auto reader) noexcept {
        model::run_owning_threads(
            run, [run, own = std::move(writer)]() mutable noexcept { write_and_close(run, std::move(own), Sizes...); },
            [run, own = std::move(reader)]() mutable noexcept {
                read_and_close(run, std::move(own), sizeof...(Sizes), (Sizes + ...));
            });
    });
}

// The writer has a content with no end, and it goes on until a put finds no reader.
template <class Writer>
void write_until_gone(model::Run run, Writer writer) noexcept {
    WaitCtx const ctx{eff::testing::bg()};
    bool const is_gone = writer
                             .template write_content<ParkAtOnce>(ctx,
                                                                 [](auto& sink) noexcept {
                                                                     Item next = 0;
                                                                     while (sink.put(next))
                                                                         ++next;
                                                                 })
                             .template is<cc::ConsumerGone>();
    run.require(is_gone, "the content has no end of its own");
    static_cast<void>(std::move(writer).close(ctx));
}

template <class Reader>
void read_some_and_close(model::Run run, Reader reader, Item chunks) noexcept {
    WaitCtx const ctx{eff::testing::bg()};
    Item next = 0;
    for (Item chunk = 0; chunk != chunks; ++chunk) {
        bool const goes_on =
            reader
                .template read_waiting<ParkAtOnce>(ctx,
                                                   [run, &next](Items part) noexcept {
                                                       for (Item const item : part)
                                                           run.require(item == next++, "an item is lost");
                                                   })
                .template is<cc::ContentGoesOn>();
        run.require(goes_on, "the content has no end");
    }
    static_cast<void>(std::move(reader).close(ctx));
}

template <Item Chunks>
void run_a_reader_that_closes(model::Run run) noexcept {
    with_loop(run, [run](auto&, auto writer, auto reader) noexcept {
        model::run_owning_threads(
            run, [run, own = std::move(writer)]() mutable noexcept { write_until_gone(run, std::move(own)); },
            [run, own = std::move(reader)]() mutable noexcept { read_some_and_close(run, std::move(own), Chunks); });
    });
}

// The same with one call that makes five items, so the end of a chunk comes inside the call.
template <Item Chunks>
void run_a_close_inside_a_call(model::Run run) noexcept {
    with_loop(run, [run](auto&, auto writer, auto reader) noexcept {
        model::run_owning_threads(
            run,
            [run, own = std::move(writer)]() mutable noexcept {
                WaitCtx const ctx{eff::testing::bg()};
                bool is_put = true;
                bool const is_passed =
                    own.template write_content<ParkAtOnce>(ctx,
                                                           [&is_put](auto& sink) noexcept {
                                                               is_put =
                                                                   sink.put_each(5, [](std::size_t position) noexcept {
                                                                       return static_cast<Item>(position);
                                                                   });
                                                           })
                        .template is<cc::ContentPassed>();
                // A reader that closes late lets the last chunk go.
                run.require(is_put || !is_passed, "a content with a refused put is passed");
                static_cast<void>(std::move(own).close(ctx));
            },
            [run, own = std::move(reader)]() mutable noexcept { read_some_and_close(run, std::move(own), Chunks); });
    });
}

// The writer has contents of one item with no last one, so each chunk is the first part of a content.
// The reader closes after some of them, and the next content finds no reader.
template <Item Contents>
void run_a_close_between_contents(model::Run run) noexcept {
    with_loop(run, [run](auto&, auto writer, auto reader) noexcept {
        model::run_owning_threads(
            run,
            [own = std::move(writer)]() mutable noexcept {
                WaitCtx const ctx{eff::testing::bg()};
                Item next = 0;
                while (own.template write_content<ParkAtOnce>(
                              ctx, [next](auto& sink) noexcept { static_cast<void>(sink.put(next)); })
                           .template is<cc::ContentPassed>())
                    ++next;
                static_cast<void>(std::move(own).close(ctx));
            },
            [run, own = std::move(reader)]() mutable noexcept {
                WaitCtx const ctx{eff::testing::bg()};
                Item next = 0;
                for (Item content = 0; content != Contents; ++content) {
                    bool const is_whole =
                        own.template read_content<ParkAtOnce>(ctx,
                                                              [run, &next](Items part) noexcept {
                                                                  for (Item const item : part)
                                                                      run.require(item == next++, "an item is lost");
                                                              })
                            .template is<cc::ContentWhole>();
                    run.require(is_whole && next == content + 1, "a content of one item is whole");
                }
                static_cast<void>(std::move(own).close(ctx));
            });
    });
}

// A Box whose word nobody claims: the control of the check for a block that is live at the end.
struct Loser final {
    static void lose(::fixy::Box<Item> box) noexcept {
        ::foundation::core::box_word_key<Loser> const key{};
        static_cast<void>(std::move(box).release_to_word(key).seal(key));
    }
};
void run_a_lost_block(model::Run /*run*/) noexcept {
    Loser::lose(::fixy::mint_box<Item>(eff::testing::test().alloc, Item{1}));
}

// The owner of the ring of the programs with no join: it makes the proof of a side for one call.
struct RingOwner final {
    template <class Proof>
    [[nodiscard]] static Proof prove() noexcept {
        return Proof{};
    }
};
using Ring = cc::ChunkRing<Item, Shape::chunk_bytes, kMost, RingOwner>;
using WriterProof = Ring::writer_proof;
using ReaderProof = Ring::reader_proof;
constexpr Item kParts = 3;
// The writer and the reader of these programs run in two L3 groups, so the reader takes the lines
// of each chunk before it returns it.
constexpr cc::CachePlace kWriterPlace{::fixy::topology::L3Slot{std::uint16_t{0}}};
constexpr cc::CachePlace kReaderPlace{::fixy::topology::L3Slot{std::uint16_t{1}}};

// Passes parts of one item each, and ends the writer after the last one or when the reader is gone.
void write_parts(model::Run run, Ring& ring, Ring::WriterPosition own, bool can_be_gone) noexcept {
    eff::Alloc const alloc = eff::testing::test().alloc;
    bool is_gone = false;
    for (Item part = 0; part != kParts && !is_gone;) {
        ring.take_empty_proven(RingOwner::prove<WriterProof>(), alloc, own, cc::PartPlace::later)
            .match(
                [&ring, &own, &part](Ring::box_type chunk) noexcept {
                    chunk->cells.store(::fixy::index<0>(), part);
                    ring.pass_proven(RingOwner::prove<WriterProof>(), own,
                                     cc::ChunkHeader{.items = 1, .place = kWriterPlace}, std::move(chunk));
                    ++part;
                },
                [](cc::LaneFull) noexcept { CRUCIBLE_SPIN_PAUSE; },
                [&is_gone](cc::ConsumerGone) noexcept { is_gone = true; });
    }
    run.require(can_be_gone || !is_gone, "the reader stays to the end");
    ring.end_writer_proven(RingOwner::prove<WriterProof>(), std::move(own));
}

// Reads that many parts and ends the reader.
void read_parts(model::Run run, Ring& ring, Ring::ReaderPosition own, Item parts) noexcept {
    Item next = 0;
    while (next != parts) {
        auto const look = [run, &next](Items part) noexcept {
            for (Item const item : part)
                run.require(item == next++, "an item is lost or out of order");
        };
        ring.try_read_proven(RingOwner::prove<ReaderProof>(), own, kReaderPlace, look)
            .match([](cc::PartMark) noexcept {}, [](cc::RingEmpty) noexcept { CRUCIBLE_SPIN_PAUSE; },
                   [run](cc::StreamEnded) noexcept { run.require(false, "the stream ended before a part"); });
    }
    ring.end_reader_proven(RingOwner::prove<ReaderProof>(), std::move(own));
}

// The threads use the doors of the ring alone, because a notify after the last store of a side
// touches its event count, and the owner of a loop keeps the loop until each notify returned.
template <Item ReadParts>
void run_with_no_join(model::Run run) noexcept {
    ::fixy::Box<Ring> owner = ::fixy::mint_box<Ring>(eff::testing::test().alloc, cc::ChunkCount<kMost>::constant<2>());
    Ring& ring = *owner;
    auto writes = ring.open_writer(RingOwner::prove<WriterProof>());
    auto reads = ring.open_reader(RingOwner::prove<ReaderProof>());
    model::run_owning_threads(
        run,
        [held = std::move(owner)]() mutable noexcept {
            while (!held->has_each_side_ended())
                CRUCIBLE_SPIN_PAUSE;
            ::fixy::Box<Ring> const last = std::move(held);
        },
        [run, &ring, own = std::move(writes)]() mutable noexcept {
            write_parts(run, ring, std::move(own), ReadParts != kParts);
        },
        [run, &ring, own = std::move(reads)]() mutable noexcept { read_parts(run, ring, std::move(own), ReadParts); });
}
void run_each_with_no_join(model::Run run) noexcept {
    return run.pick(2) == 0 ? run_with_no_join<kParts>(run) : run_with_no_join<1>(run);
}

}  // namespace

int main() {
    if (model::is_part_run("orders")) {
        model::expect_orders("ChunkRing.h", "", run_each_with_no_join);
        return 0;
    }
    // Each of these programs also ends each block that it takes.
    constexpr model::Limits kOne{.preemptions = 1, .refuses_lost_blocks = true};
    constexpr model::Limits kTwo{.preemptions = 2, .refuses_lost_blocks = true};
    if (model::is_part_run("closes")) {
        model::expect_failure("a lost block", "a block of the execution is live at its end", run_a_lost_block, kTwo);
        model::expect_success("a reader that closes at once, inside a call", run_a_close_inside_a_call<0>, kTwo);
        model::expect_success("a reader that closes after a part, inside a call", run_a_close_inside_a_call<1>, kOne);
        model::expect_success("a reader that closes before each content", run_a_close_between_contents<0>, kTwo);
        model::expect_success("a reader that closes after a content", run_a_close_between_contents<1>, kTwo);
        model::expect_success("a reader that closes after two contents", run_a_close_between_contents<2>, kOne);
        model::expect_success("a content of exactly the two chunks", run_contents<4>, kOne);
        model::expect_success("a ring that ends with no join", run_each_with_no_join, {.refuses_lost_blocks = true});
        return 0;
    }
    // Two minutes of one core on an EPYC 9754, green on 2027-01-01.
    if (model::is_large_run()) {
        constexpr model::Limits kThree{.preemptions = 3, .refuses_lost_blocks = true};
        model::expect_success("a reader that closes after a part", run_a_reader_that_closes<1>, kThree);
        model::expect_success("a reader that closes after a content", run_a_close_between_contents<1>, kThree);
        model::expect_success("one content of 5 items in 2 chunks", run_contents<5>, kTwo);
        return 0;
    }
    model::expect_success("a ring that ends with no join", run_each_with_no_join);
    model::expect_success("one content of 2 items", run_contents<2>);
    model::expect_success("a content of no item", run_contents<0>);
    // With the parks of both sides, each further part makes the search some hundred times larger.
    constexpr model::Limits kBounded{.preemptions = 2};
    model::expect_success("contents of 2 and 1 items", run_contents<2, 1>, kBounded);
    model::expect_success("one content of 5 items in 2 chunks", run_contents<5>, {.preemptions = 1});
    model::expect_success("a reader that closes at once", run_a_reader_that_closes<0>, kBounded);
    model::expect_success("a reader that closes after a part", run_a_reader_that_closes<1>, kBounded);
    return 0;
}
