#pragma once

// A loop of chunks: one writer passes large contents to one reader, part by part, in a fixed
// number of chunks that go round (fixy/concurrent/ChunkRing.h).
//
//   using Shape = ChunksOf<T, ChunkBytes{std::size_t{64} << 10}, MostChunks{64}>;
//   mint_chunk_loop<Shape>(host_facts, [&](auto& loop, auto writer, auto reader) noexcept {
//       ... one thread owns the writer, and another one owns the reader ...
//   });
//   writer.write_content(ctx, [&](auto& sink) noexcept { ... }).match(on_passed, on_consumer_gone);
//   sink.put(item), sink.put_each(count, make), sink.put_run(items)
//                                             // false when a closed reader gives no next chunk
//   reader.read_content(ctx, on_items).match(on_whole, on_cut, on_stream_end);
//   reader.read_waiting(ctx, on_items).match(on_goes_on, on_whole, on_cut, on_stream_end);
//   reader.try_read(ctx, on_items).match(on_goes_on, on_whole, on_cut, on_empty, on_stream_end);
//   std::move(end).close(ctx);
//
// Reason
//   With one block for a whole content, the reader starts after the last byte of the writer, and
//   the memory is the bytes of each content under way.  Here the reader starts after the first
//   chunk, and a chunk that it read serves the writer again.  So the memory is the chunks and
//   not the contents.  A content that its reader needs in one run stays one block.
//
// No chunk in the hand of a caller
//   A caller gets the items of a chunk only in a body, and no door gives it the chunk.  So no
//   caller gives a chunk back two times or forgets it, no View of a chunk outlives its body, and
//   the writer fills no chunk that the reader reads.
//
// End of a content
//   write_content puts the mark of the end into the last chunk after its body returned.  So a
//   content with no marked end cannot be written.  The body gives void, or a ContentEnd: whole, or
//   cut for a content that its writer leaves in the middle.  Each read has one arm for each mark,
//   so a reader that forgets the end of a content does not compile.  A content of no item is one
//   chunk with the mark alone, and the body of the reader gets no call for it.
//
// Number of chunks
//   The mint takes the facts of the host, and the chunks hold two times the second cache of a
//   core (count_chunks_for).  With fewer bytes, the writer fills lines that still lie in the cache
//   of the reader, and each of these lines waits for a trip to that core.  A host with a small
//   cache gets few chunks by itself.  The shape bounds the number, so the compiler knows the most
//   memory of the loop (place_facts).
//
//   The writer makes a chunk only when it needs one.  While the reader keeps up, contents of one
//   part use the memory of one or two chunks.  A content of many parts, or a reader that falls
//   behind, takes the whole number.
//
// Threads in two L3 groups
//   Each side reads its L3 group for each chunk.  When the two are different, the reader takes the
//   lines of the chunk before it returns it (the lines that go back of
//   fixy/concurrent/ChunkRing.h).
//
//   The kernel can move a thread to another group during a content.  The items stay the same, because
//   the groups decide no store of a value and no order.  Only the time changes: a chunk whose side
//   moved after its read of the group goes round with the old answer, and the next chunk has the new
//   one.
//
// Choice between chunks and whole blocks
//   Chunks give a content to its reader sooner, and they bound the memory.  One case is faster with
//   whole blocks: a stream of contents in one L3 group, larger than the second cache and smaller
//   than the L3 cache, whose two sides do almost no work for each word.  The reader then follows the
//   writer so closely that it takes the lines out of the cache of that core.  With whole blocks they
//   lie in the L3 cache.  A shape whose chunk holds a whole content gives two whole blocks.
//
//   The numbers are medians of bench/bench_chunk_loop.cpp on an EPYC 9754, for one content of a
//   stream in one L3 group, in whole blocks and in 32 chunks of 64 KiB:
//     - both sides only add, 256 KiB: 51 us and 14 us
//     - both sides only add, 3 MiB: 78 us and 108 to 116 us
//     - both sides only add, 24 MiB: 1.27 ms and 0.85 to 0.92 ms
//     - one multiply for each word at both sides, 256 KiB to 24 MiB: level within 1 %
//
// End of a side
//   When the writer closes, the reader gets the chunks that wait, and then StreamEnded.  Each close
//   wakes the other side.  So no side waits for one that is gone.
//
//   The reader can close at any time, also in the middle of a content.  The writer learns of it when
//   it asks for its next chunk.  So the puts that still fit in the chunk in its hand are taken, and
//   those items reach nobody: they are at most the items of one chunk.  Each put after them gives
//   false and writes no item, and write_content answers ConsumerGone.  A content that ends inside of
//   that chunk answers ContentPassed, and the next content then answers ConsumerGone.
//
// Lost ends
//   An end can be lost where no rule sees it, such as in a holder whose own && member returns early.
//   The other side would then wait for ever.  So the destructor of an end that did not close ends the
//   process.
//
//   The mint also reads the end of each side after its body, and it ends the process when one did not
//   close (the look at each side of fixy/concurrent/BroadcastChannel.h).
//
// One thread between two loops
//   A thread cannot read one loop and put the items into a content of another loop.  write_content
//   refuses a body that reaches the reader of any loop, and a read refuses a body that reaches a
//   writer.  So a stage in the middle copies the items of a read into memory of its own and writes
//   them after the read.  It copies a whole content, or it makes a content of each read and loses the
//   ends of the contents.
//
// Waits
//   The loop owns the two event counts of its waits, so no caller pairs a wait with a wrong
//   notify.  Each chunk costs each side one release store and one notify: a fence and a load, and
//   a call of the kernel only when the other side sleeps.

#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/ChunkRing.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <fixy/concurrent/SlotScope.h>
#include <fixy/concurrent/WorkingSet.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Topology.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claims of the carriers of this header that no lattice grades
// (foundation/diag/RowHash.h).
namespace fixy::row_discipline {
struct chunk_loop;
struct chunk_writer;
struct chunk_reader;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// How the body of write_content ends its content (the end of a content).
enum class ContentEnd : std::uint8_t {
    whole = 0,
    cut = 1,
};

// The answers of a read, as types of their own.  Each one says that the body got the items of a
// chunk, and what the chunk is in its content (PartMark of fixy/concurrent/ChunkRing.h).
struct ContentGoesOn final {
    [[nodiscard]] friend constexpr bool operator==(ContentGoesOn, ContentGoesOn) noexcept = default;
};
struct ContentWhole final {
    [[nodiscard]] friend constexpr bool operator==(ContentWhole, ContentWhole) noexcept = default;
};
struct ContentCut final {
    [[nodiscard]] friend constexpr bool operator==(ContentCut, ContentCut) noexcept = default;
};

// The loop holds each part of the content.  That is no promise of a read: the reader can close
// before it.
struct ContentPassed final {
    [[nodiscard]] friend constexpr bool operator==(ContentPassed, ContentPassed) noexcept = default;
};

// The answer of write_content.
using ContentSent = ::foundation::core::OneOf<ContentPassed, ConsumerGone>;

// The count of the chunks of Bytes bytes for a host: two times the second cache of a core (the
// number of chunks), at least 2 and at most Most.
template <ChunkBytes Bytes, MostChunks Most>
[[nodiscard]] constexpr ChunkCount<Most> count_chunks_for(HostFacts const& host) noexcept {
    std::size_t const wanted =
        ::foundation::core::saturating_mul(host.l2_bytes, std::size_t{2}) / static_cast<std::size_t>(Bytes);
    std::size_t const at_least = wanted < 2 ? 2 : wanted;
    std::size_t const most = static_cast<std::size_t>(Most);
    return ChunkCount<Most>::check(at_least < most ? at_least : most)
        .expect("the two compares above keep the bounds of the count");
}

// The L3 group of the CPU on which the caller runs now (the lines that go back of
// fixy/concurrent/ChunkRing.h).  It is no group before the load of the host facts, on a host that
// names no L3 group, and in a search of the model checker, whose threads have no CPU.
// Complexity: one read of the CPU, and three loads.
template <class Ctx>
    requires ::fixy::sched::CtxFitsCurrentCpuRead<Ctx>
[[nodiscard]] CachePlace read_cache_place([[maybe_unused]] Ctx const& ctx) noexcept {
#if defined(CRUCIBLE_MODEL_CHECK)
    return CachePlace{};
#else
    auto const no_group = []() noexcept { return CachePlace{}; };
    return ParallelismRule::with_host_topology(
        [&ctx, &no_group](::fixy::topology::Topology const& host) noexcept {
            return ::fixy::sched::read_current_cpu(ctx).match(
                [&host, &no_group](auto cpu) noexcept {
                    return host.facts_of(cpu).match(
                        [&no_group](::fixy::topology::CpuFacts facts) noexcept {
                            return facts.l3().match(
                                [](::fixy::topology::L3Slot group) noexcept { return CachePlace{group}; }, no_group);
                        },
                        no_group);
                },
                no_group);
        },
        no_group);
#endif
}

template <class Loop>
class ChunkWriter;
template <class Loop>
class ChunkReader;

// The body of a read: it takes the View of the items of one chunk, gives void and keeps no
// borrow.  A read can call it for each chunk of a content.  It reaches no end of the loop, because
// a read inside a read would take one chunk two times.
template <class Body, class Loop>
concept ChunkReadBody = detail::SpscRunBody<Body, typename Loop::item_type, Loop, ChunkReader<Loop>, ChunkWriter<Loop>>;

// The body of put_each of a sink: it takes the position of an item and gives the item.  It keeps
// no borrow and reaches no sink, because a put inside of it would write the cells that wait for its
// result.
template <class Make, class Sink>
concept SinkMake = ::foundation::linear::LentNothrowCallTo<typename Sink::item_type, Make&, std::size_t>
                && ::foundation::core::RepeatGates<Make, std::size_t>
                && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Make>, Sink>
                && ::foundation::core::ReachesNoErasedObject<Make>;

// The sink of one content (the end of a content).  Only write_content makes one, and it lends it
// to its body.
template <class Loop, WaitPolicy Policy, class Ctx>
class [[nodiscard]] ContentSink final : ::foundation::Pinned<ContentSink<Loop, Policy, Ctx>> {
public:
    using item_type = typename Loop::item_type;

private:
    using box_type = typename Loop::box_type;
    using cell_index = ::foundation::core::Index<Loop::chunk_items>;

    ChunkWriter<Loop>& writer_;
    Ctx const& ctx_;
    // The chunk that the sink fills, or no object after the reader closed.
    box_type chunk_;
    // The items of the chunk.  It stays at the count of a full chunk after the reader closed, so a
    // put tests one number.
    std::size_t filled_ = 0;

    friend class ChunkWriter<Loop>;
    [[nodiscard]] ContentSink(ChunkWriter<Loop>& writer, Ctx const& ctx, box_type&& chunk) noexcept
        : writer_{writer}, ctx_{ctx}, chunk_{std::move(chunk)} {}

    // The chunk of the sink as one word, for the call at the end of a chunk (the word of a Box of
    // foundation/core/Ref.h).
    using chunk_key_ = ::foundation::core::box_word_key<ContentSink>;
    using chunk_word_ = ::foundation::core::BoxCell<typename Loop::chunk_type, ContentSink>;

    // Passes a full chunk and gives the next one, or the empty word when the reader closed.  The
    // chunk goes in and out in a register, and the call gets no address of the sink.  So the loop
    // that puts the items makes one call at the end of a chunk and ends no Box after it.  The words
    // of the sink and the state of the caller then stay in registers.
    [[nodiscard]] CRUCIBLE_COLD static chunk_word_ pass_and_take_(ChunkWriter<Loop>& writer, Ctx const& ctx,
                                                                  chunk_word_ full) noexcept {
        chunk_key_ const key{};
        writer.pass_(ctx, ChunkHeader{.items = static_cast<std::uint32_t>(Loop::chunk_items)},
                     ::foundation::core::claim_box(std::move(full).open(key), key));
        return writer.template take_empty_<Policy>(ctx, PartPlace::later)
            .match([&key](box_type next) noexcept { return std::move(next).release_to_word(key).seal(key); },
                   []() noexcept { return chunk_word_{}; });
    }

    // Makes room for an item in a new chunk.  False when the reader closed.
    [[nodiscard, gnu::always_inline]] bool make_room_() noexcept {
        if (!chunk_.holds_object()) return false;
        chunk_key_ const key{};
        chunk_word_ next = pass_and_take_(writer_, ctx_, std::move(chunk_).release_to_word(key).seal(key));
        if (next.is_empty()) return false;
        chunk_ = ::foundation::core::claim_box(std::move(next).open(key), key);
        filled_ = 0;
        return true;
    }

    // The end of the content, after the body.
    [[nodiscard, gnu::always_inline]] ContentSent end_(ContentEnd how) noexcept {
        if (!chunk_.holds_object()) return ContentSent{ConsumerGone{}};
        PartMark const mark = how == ContentEnd::whole ? PartMark::whole : PartMark::cut;
        writer_.pass_(ctx_, ChunkHeader{.items = static_cast<std::uint32_t>(filled_), .mark = mark}, std::move(chunk_));
        return ContentSent{ContentPassed{}};
    }

public:
    ~ContentSink() = default;

    // Puts the item after the last one of the content.  False when the chunk is full and the reader
    // closed: each later put gives false too, so the body can return (the end of a side).  Each put
    // tests the room, and one put_each tests it one time for each chunk.  Complexity: one store, and
    // one publish for each chunk.
    [[nodiscard, gnu::always_inline]] bool put(item_type const& item) & noexcept {
        if (filled_ == Loop::chunk_items) [[unlikely]] {
            if (!make_room_()) return false;
        }
        chunk_->cells.store(cell_index::check(filled_).expect("the test above found a free cell"), item);
        ++filled_;
        return true;
    }

    // Puts make(0), make(1) and so on, count items in all.  It tests the room one time for each
    // chunk, so it is the fast door for items that the writer computes.  False as for put, and make
    // got a call only for the items that a chunk took.  Complexity: count calls of make.
    template <class Make>
        requires SinkMake<Make, ContentSink>
    [[nodiscard]] bool put_each(std::size_t count, Make&& make) & noexcept {
        ::foundation::core::repeat_body_t<Make, std::size_t>& item_at = make;
        for (std::size_t position = 0; position != count;) {
            if (filled_ == Loop::chunk_items) [[unlikely]] {
                if (!make_room_()) return false;
            }
            std::size_t const room = Loop::chunk_items - filled_;
            std::size_t const run = count - position < room ? count - position : room;
            chunk_->cells.store_each(cell_index::check(filled_).expect("the test above found a free cell"), run,
                                     [&item_at, position](std::size_t offset) noexcept {
                                         return ::foundation::linear::call_lent(item_at, position + offset);
                                     });
            filled_ += run;
            position += run;
        }
        return true;
    }

    // Puts each item of the run.  False as for put.  Complexity: linear in the items.
    [[nodiscard]] bool put_run(::foundation::core::View<item_type const> items) & noexcept {
        while (items.size() != 0) {
            if (filled_ == Loop::chunk_items) [[unlikely]] {
                if (!make_room_()) return false;
            }
            ::foundation::core::View<item_type const> const part = items.prefix_up_to(Loop::chunk_items - filled_);
            chunk_->cells.store_run_to_end(cell_index::check(filled_).expect("the test above found a free cell"), part);
            filled_ += part.size();
            items = items.suffix_after(part.size());
        }
        return true;
    }
};

// The body of write_content: it takes the sink by reference, and it gives void or a ContentEnd.
// It keeps no borrow and reaches no end of the loop, because a second content inside of this one
// would mix the parts of the two.
template <class Body, class Loop, class Sink>
concept ContentBody = ::foundation::core::FrameGates<Body> && ::foundation::linear::LentNothrowCall<Body&, Sink&>
                   && (std::is_void_v<::foundation::linear::lent_result_t<Body&, Sink&>>
                       || std::same_as<::foundation::linear::lent_result_t<Body&, Sink&>, ContentEnd>)
                   && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, Loop>
                   && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, ChunkWriter<Loop>>
                   && ::foundation::core::ReachesNoWriterOf<std::remove_cvref_t<Body>, ChunkReader<Loop>>
                   && ::foundation::core::ReachesNoErasedObject<Body>;

// A context that a wait of an end takes.
template <class Ctx, class Policy>
concept ChunkWaitCtx = CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx>;

// The one writer of a loop.  Only the loop makes the binding key of the constructor.
template <class Loop>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    ChunkWriter final {
    using box_type = typename Loop::box_type;

    ::foundation::ChannelBinding<Loop> loop_;
    typename Loop::writer_position own_;

    // The key of the doors through which only the writer passes chunks and ends.
    using key_ = ::foundation::algebra::grade_key<ChunkWriter>;

    template <class AnyLoop, WaitPolicy Policy, class Ctx>
    friend class ContentSink;

    // The empty chunk for a part, with a wait by Policy, or none when the reader closed.
    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] ::foundation::core::Option<box_type> take_empty_(Ctx const& ctx, PartPlace place) noexcept {
        return loop_->template take_empty<Policy>(key_{}, ctx, own_, place);
    }
    template <class Ctx>
    void pass_(Ctx const& ctx, ChunkHeader header, box_type&& chunk) noexcept {
        loop_->pass(key_{}, ctx, own_, header, std::move(chunk));
    }

public:
    using channel_type = Loop;
    using brand_type = typename Loop::brand_type;
    using row_discipline = ::fixy::row_discipline::chunk_writer;
    using row_payload = typename Loop::item_type;
    static constexpr std::size_t channel_capacity = Loop::channel_capacity;
    // A content goes through each byte of its chunks.
    static constexpr std::size_t per_call_working_set = Loop::chunk_bytes;

    [[nodiscard]] ChunkWriter(Loop& loop, ::foundation::BindingKey<Loop> key,
                              typename Loop::writer_position&& own) noexcept
        : loop_{loop, key}, own_{std::move(own)} {}
    ChunkWriter(ChunkWriter const&) = delete("a loop of chunks has one writer");
    ChunkWriter& operator=(ChunkWriter const&) = delete("a loop of chunks has one writer");
    [[nodiscard]] ChunkWriter(ChunkWriter&&) noexcept = default;
    ChunkWriter& operator=(ChunkWriter&&) = delete("a writer binds one loop for its life");
    // A writer that is lost ends the process here (the lost ends).
    ~ChunkWriter() {
        if (loop_.is_bound()) [[unlikely]] {
            ::foundation::core::fatal("the writer of a loop of chunks ended with no close, and its reader would wait "
                                      "for ever");
        }
    }

    // Writes one content: body puts its items into the sink, and the door marks its end (the end
    // of a content).  While each chunk is under way, a put waits by Policy.  With a reader that
    // closed, the door calls no body.  Complexity: the cost of body, and one publish for each
    // chunk.
    template <WaitPolicy Policy = DefaultSpin, class Ctx, class Body>
        requires ChunkWaitCtx<Ctx, Policy> && ContentBody<Body, Loop, ContentSink<Loop, Policy, Ctx>>
    [[nodiscard]] ContentSent write_content(Ctx const& ctx, Body&& body) & noexcept {
        using Sink = ContentSink<Loop, Policy, Ctx>;
        CRUCIBLE_LET_ELSE(first, take_empty_<Policy>(ctx, PartPlace::first), ContentSent{ConsumerGone{}});
        Sink sink{*this, ctx, std::move(first)};
        if constexpr (std::is_void_v<::foundation::linear::lent_result_t<Body&, Sink&>>) {
            ::foundation::linear::call_lent(body, sink);
            return sink.end_(ContentEnd::whole);
        } else {
            ContentEnd const how = ::foundation::linear::call_lent(body, sink);
            return sink.end_(how);
        }
    }

    // Ends the stream after the last content, and wakes the reader.  The proof says so.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    auto close(Ctx const& ctx) && noexcept -> ::foundation::EndProof<ChunkWriter> {
        loop_->end_writer(key_{}, ctx, std::move(own_));
        loop_.unbind();
        return {};
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Loop> channel_identity() const noexcept {
        return loop_.identity();
    }
};

// The one reader of a loop.
template <class Loop>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    ChunkReader final {
    ::foundation::ChannelBinding<Loop> loop_;
    typename Loop::reader_position own_;

    using key_ = ::foundation::algebra::grade_key<ChunkReader>;

    // The mark of the next chunk after a wait by Policy, or the end of the stream.
    using Marked = ::foundation::core::OneOf<PartMark, StreamEnded>;
    template <WaitPolicy Policy, class Ctx, class Body>
    [[nodiscard]] Marked read_mark_(Ctx const& ctx, Body& body) noexcept {
        loop_->template wait_for_chunk<Policy>(key_{}, ctx, own_);
        return loop_->read(key_{}, ctx, own_, body)
            .match([](PartMark mark) noexcept { return Marked{mark}; },
                   [](RingEmpty) noexcept -> Marked { detail::abort_wait_with_no_answer(); },
                   [](StreamEnded end) noexcept { return Marked{end}; });
    }

    // The answer for a chunk with the mark.
    template <class Answer>
    [[nodiscard]] static constexpr Answer answer_(PartMark mark) noexcept {
        if (mark == PartMark::goes_on) return Answer{ContentGoesOn{}};
        if (mark == PartMark::whole) return Answer{ContentWhole{}};
        return Answer{ContentCut{}};
    }

public:
    using channel_type = Loop;
    using brand_type = typename Loop::brand_type;
    using row_discipline = ::fixy::row_discipline::chunk_reader;
    using row_payload = typename Loop::item_type;
    static constexpr std::size_t channel_capacity = Loop::channel_capacity;
    static constexpr std::size_t per_call_working_set = Loop::chunk_bytes;

    // The answers of the three reads.
    using Tried = ::foundation::core::OneOf<ContentGoesOn, ContentWhole, ContentCut, RingEmpty, StreamEnded>;
    using Waited = ::foundation::core::OneOf<ContentGoesOn, ContentWhole, ContentCut, StreamEnded>;
    using Finished = ::foundation::core::OneOf<ContentWhole, ContentCut, StreamEnded>;

    [[nodiscard]] ChunkReader(Loop& loop, ::foundation::BindingKey<Loop> key,
                              typename Loop::reader_position&& own) noexcept
        : loop_{loop, key}, own_{std::move(own)} {}
    ChunkReader(ChunkReader const&) = delete("a loop of chunks has one reader");
    ChunkReader& operator=(ChunkReader const&) = delete("a loop of chunks has one reader");
    [[nodiscard]] ChunkReader(ChunkReader&&) noexcept = default;
    ChunkReader& operator=(ChunkReader&&) = delete("a reader binds one loop for its life");
    // A reader that is lost ends the process here (the lost ends).
    ~ChunkReader() {
        if (loop_.is_bound()) [[unlikely]] {
            ::foundation::core::fatal("the reader of a loop of chunks ended with no close, and its writer would wait "
                                      "for ever");
        }
    }

    // Lends the items of the next chunk to body and returns the chunk, with no wait.
    // Complexity: the cost of body.
    template <class Ctx, class Body>
        requires ::fixy::futex::CtxMayUseFutex<Ctx> && ::fixy::sched::CtxFitsCurrentCpuRead<Ctx>
              && ChunkReadBody<Body, Loop>
    [[nodiscard]] Tried try_read(Ctx const& ctx, Body&& body) & noexcept {
        return loop_->read(key_{}, ctx, own_, body)
            .match([](PartMark mark) noexcept { return answer_<Tried>(mark); },
                   [](RingEmpty why) noexcept { return Tried{why}; },
                   [](StreamEnded end) noexcept { return Tried{end}; });
    }

    // The same, and it waits by Policy until a chunk or the end of the stream comes.
    template <WaitPolicy Policy = DefaultSpin, class Ctx, class Body>
        requires ChunkWaitCtx<Ctx, Policy> && ChunkReadBody<Body, Loop>
    [[nodiscard]] Waited read_waiting(Ctx const& ctx, Body&& body) & noexcept {
        return read_mark_<Policy>(ctx, body).match([](PartMark mark) noexcept { return answer_<Waited>(mark); },
                                                   [](StreamEnded end) noexcept { return Waited{end}; });
    }

    // Lends each chunk up to the end of the content to body, in the order of the items, and
    // waits by Policy for each one.  A reader that already read a part of the content gets the
    // rest.  Complexity: the cost of body for each chunk.
    template <WaitPolicy Policy = DefaultSpin, class Ctx, class Body>
        requires ChunkWaitCtx<Ctx, Policy> && ChunkReadBody<Body, Loop>
    [[nodiscard]] Finished read_content(Ctx const& ctx, Body&& body) & noexcept {
        for (;;) {
            Marked const got = read_mark_<Policy>(ctx, body);
            if (got.template is<StreamEnded>()) return Finished{StreamEnded{}};
            if (got == Marked{PartMark::whole}) return Finished{ContentWhole{}};
            if (got == Marked{PartMark::cut}) return Finished{ContentCut{}};
        }
    }

    // Ends the reader, also in the middle of a content, and wakes the writer.  The proof says so.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    auto close(Ctx const& ctx) && noexcept -> ::foundation::EndProof<ChunkReader> {
        loop_->end_reader(key_{}, ctx, std::move(own_));
        loop_.unbind();
        return {};
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Loop> channel_identity() const noexcept {
        return loop_.identity();
    }
};

// The loop.  Only mint_chunk_loop builds one.  It is the owner of its ring, so only its doors make
// the proof of a side, and each of them takes the key of an end.
template <class T, ChunkBytes Bytes, MostChunks Most, ::foundation::brand::IsBrand Brand>
    requires ChunkRingSizes<T, Bytes, Most>
class[[= ::foundation::transfer::synchronized{}]] ChunkLoop
    : public ::foundation::Pinned<ChunkLoop<T, Bytes, Most, Brand>> {
    using ring_type_ = ChunkRing<T, Bytes, Most, ChunkLoop>;
    using writer_proof_ = typename ring_type_::writer_proof;
    using reader_proof_ = typename ring_type_::reader_proof;

public:
    using item_type = T;
    // The content of a place is a chunk.
    using chunk_type = typename ring_type_::chunk_type;
    using box_type = typename ring_type_::box_type;
    using value_type = box_type;
    using brand_type = Brand;
    using row_discipline = ::fixy::row_discipline::chunk_loop;
    using row_payload = T;
    static constexpr std::size_t channel_capacity = ring_type_::channel_capacity;
    static constexpr std::size_t chunk_items = ring_type_::chunk_items;
    static constexpr std::size_t chunk_bytes = sizeof(chunk_type);

    // The facts of the loop as a part that holds contents (foundation/alloc/PlaceFacts.h).  The
    // places count each chunk of the loop, also an empty one and one in the hand of a side.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        using ::foundation::core::ElementCount;
        return ::foundation::alloc::PlaceFacts{
            .places = ElementCount{channel_capacity},
            .starters = ::foundation::alloc::SideCount::one,
            .enders = ::foundation::alloc::SideCount::one,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::waits,
            .held_by_starter = ElementCount{std::size_t{1}},
            .held_by_ender = ElementCount{std::size_t{1}},
            .in_hand = ::foundation::alloc::HandCount::in_places,
        };
    }

    // The ends, and what the body of the mint gets after the loop.
    using writer_position = typename ring_type_::WriterPosition;
    using reader_position = typename ring_type_::ReaderPosition;
    using WriterEnd = ChunkWriter<ChunkLoop>;
    using ReaderEnd = ChunkReader<ChunkLoop>;
    using Rights = ::foundation::core::Record<WriterEnd, ReaderEnd>;

    // A loop with no chunk.  Only the scope of the loop calls it.  Complexity: linear in Most.
    ChunkLoop(detail::slot_scope::ScopeKey const& /*key*/, ChunkCount<Most> count) noexcept : ring_{count} {}

    // The two ends.  The scope calls it one time, before a second thread has the loop.
    [[nodiscard]] Rights rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        return Rights{WriterEnd{*this, ::foundation::BindingKey<ChunkLoop>{}, ring_.open_writer(writer_proof_{})},
                      ReaderEnd{*this, ::foundation::BindingKey<ChunkLoop>{}, ring_.open_reader(reader_proof_{})}};
    }

    // The doors of the writer.  take_empty waits by Policy, and it gives none when the reader
    // closed.
    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] ::foundation::core::Option<box_type>
    take_empty(::foundation::algebra::grade_key<WriterEnd> const& /*key*/, Ctx const& ctx, writer_position& own,
               PartPlace place) noexcept {
        using Taken = ::foundation::core::Option<box_type>;
        ::foundation::effects::Alloc const alloc =
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx);
        for (;;) {
            Sent<box_type> taken = ring_.take_empty_proven(writer_proof_{}, alloc, own, place);
            if (!taken.template is<LaneFull>()) {
                return std::move(taken).match([](box_type chunk) noexcept { return Taken::some(std::move(chunk)); },
                                              [](LaneFull) noexcept { return Taken{::foundation::core::none}; },
                                              [](ConsumerGone) noexcept { return Taken{::foundation::core::none}; });
            }
            detail::wait_unasked_<Policy>(ctx, room_,
                                          [&ring = ring_, &own]() noexcept { return ring.has_room_or_end(own); });
        }
    }
    template <class Ctx>
    void pass(::foundation::algebra::grade_key<WriterEnd> const& /*key*/, Ctx const& ctx, writer_position& own,
              ChunkHeader header, box_type&& chunk) noexcept {
        header.place = read_cache_place(ctx);
        ring_.pass_proven(writer_proof_{}, own, header, std::move(chunk));
        chunks_.notify_one(ctx);
    }
    template <class Ctx>
    void end_writer(::foundation::algebra::grade_key<WriterEnd> const& /*key*/, Ctx const& ctx,
                    writer_position&& own) noexcept {
        ring_.end_writer_proven(writer_proof_{}, std::move(own));
        chunks_.notify_one(ctx);
    }

    // The doors of the reader.
    template <class Ctx, class Body>
        requires ChunkReadBody<Body, ChunkLoop>
    [[nodiscard]] Received<PartMark> read(::foundation::algebra::grade_key<ReaderEnd> const& /*key*/, Ctx const& ctx,
                                          reader_position& own, Body& body) noexcept {
        Received<PartMark> const got = ring_.try_read_proven(reader_proof_{}, own, read_cache_place(ctx), body);
        if (got.template is<PartMark>()) room_.notify_one(ctx);
        return got;
    }
    template <WaitPolicy Policy, class Ctx>
    void wait_for_chunk(::foundation::algebra::grade_key<ReaderEnd> const& /*key*/, Ctx const& ctx,
                        reader_position const& own) noexcept {
        detail::wait_unasked_<Policy>(ctx, chunks_,
                                      [&ring = ring_, &own]() noexcept { return ring.has_chunk_or_end(own); });
    }
    template <class Ctx>
    void end_reader(::foundation::algebra::grade_key<ReaderEnd> const& /*key*/, Ctx const& ctx,
                    reader_position&& own) noexcept {
        ring_.end_reader_proven(reader_proof_{}, std::move(own));
        room_.notify_one(ctx);
    }

    // True when each side closed (the end of a side).
    [[nodiscard]] bool has_each_side_ended() const noexcept { return ring_.has_each_side_ended(); }

    // The most chunks that this loop makes.
    [[nodiscard]] std::size_t limit() const noexcept { return ring_.limit(); }

private:
    ring_type_ ring_;
    // The reader waits on chunks_, and the writer on room_.
    EventCount chunks_{};
    EventCount room_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The shape of a loop: chunks of Bytes bytes with items of T, and at most Most chunks.
template <class T, ChunkBytes Bytes, MostChunks Most>
    requires ChunkRingSizes<T, Bytes, Most>
struct ChunksOf final {
    using item_type = T;
    static constexpr ChunkBytes chunk_bytes = Bytes;
    static constexpr MostChunks most_chunks = Most;
    template <::foundation::brand::IsBrand Brand>
    using channel = ChunkLoop<T, Bytes, Most, Brand>;
};

// A shape of a loop of chunks, and a body that fits the scope of its loop.
template <class Shape, class Body, class Brand>
concept ChunkLoopBody = detail::slot_scope::BodyLeavesScope<Body, typename Shape::template channel<Brand>>;

// Builds a loop for the host, calls body(loop, writer, reader) one time, and gives the value of
// the body, or Unit.  The writer makes the chunks later, with the allocation capability of its own
// context.  The pack Refused takes each explicit template argument after the shape and refuses it,
// so no caller names the brand of the scope.  Complexity: linear in the most chunks.
template <class Shape, class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && ChunkLoopBody<Shape, Body, Fresh>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, typename Shape::template channel<Fresh>>
mint_chunk_loop(HostFacts const& host, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<typename Shape::template channel<Fresh>>(
        count_chunks_for<Shape::chunk_bytes, Shape::most_chunks>(host), static_cast<Body&&>(body),
        [](auto const& loop, detail::slot_scope::ScopeKey const& /*key*/) noexcept {
            CRUCIBLE_FATAL_INVARIANT(loop.has_each_side_ended());
        });
}

// A body that does not fit the scope binds to this overload, so the refusal gives the reasons.
template <class Shape, class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && (!ChunkLoopBody<Shape, Body, Fresh>)
void mint_chunk_loop(HostFacts const& host, Body&& body) = delete("mint_chunk_loop: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

}  // namespace fixy::concurrent
