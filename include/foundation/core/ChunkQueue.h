#pragma once

// The queue of the Region family: rows in chunks of one size that never move.
//
//   ChunkQueue<N, Ts...>
//                       the held rows, from the oldest one to the newest one.
//                       A chunk holds N rows, with one array for each column.
//                       A queue holds no storage before its first append
//
// Position
//   Each row has a position, a count of 64 bits.  The first row has the
//   position 0, and each append gives the next one.  A drop from the front
//   changes no position, so a position names one row until clear().
//
// Operations
//   first(), end()      the position of the oldest held row, and the position
//                       of the next append
//   size()              the count of the held rows
//   holds(position)     true for the position of a held row
//   append(alloc, row...)
//                       puts a row after the newest one, one value for each
//                       column
//   append_chunk(alloc) puts N rows of default values after the newest one.
//                       The end of the queue is at the edge of a chunk
//   read<I>(position)   the copy of column I of a held row
//   prefetch_row<I, Access>(position)
//                       asks the cache for the line of column I of a held row
//   do_rows_match<I>(left, right, count, is_match)
//                       true when is_match accepts column I of each pair of rows
//                       of two runs of count held rows
//   write<I>(position, value)
//                       column I of a held row becomes value
//   read_chunk<I>(position), write_chunk<I>(position, values)
//                       the two for column I of the N rows of the chunk that
//                       starts at position, as a FixedArray of N values
//   drop_before(position)
//                       drops each row before position, and frees each chunk
//                       with no row at or after it
//   take_front(alloc, position)
//                       gives the rows before position as a queue of their own
//                       (the front of a queue, below)
//   try_append(alloc, row...), try_append_chunk(alloc)
//                       the try forms of the two appends: Unit, or the
//                       AllocError of a refused block, and then the queue
//                       holds the same rows as before
//   try_take_front_blocks(alloc, position), std::move(blocks).cut()
//                       the try form of take_front in two steps.  The first
//                       one takes the blocks of the cut and changes no row, so
//                       it can give an AllocError.  The second one cuts and
//                       takes no block.  The blocks name their queue, so no
//                       caller cuts another one with them.  An owner that cuts
//                       some queues together takes the blocks of each one
//                       first, and then it cuts each of them or none
//   clear()             drops each row, and the next row has the position 0
//   most_heap_bytes(rows)
//                       the most bytes of the heap of a queue of at most rows
//                       rows (foundation/alloc/Demand.h)
//   most_shared_heap_bytes(rows, queues)
//                       the same for some queues that hold at most rows rows
//                       together
//
// Front of a queue
//   After front = queue.take_front(alloc, position), front holds the rows from
//   the old first() to position, and queue holds the rows from position to
//   end().  Each row keeps its position in both, so the two queues divide one
//   count: front.end() == queue.first() == position.
//     - Each chunk with rows of the front alone moves by its Box.  Its rows stay
//       at their address.
//     - A position inside a chunk divides that chunk.  The front keeps it, and
//       the queue copies its own rows of it into one new chunk.
//     - At first() the front is the empty queue of the default constructor, and
//       the queue stays as it was.
//     - At end() the queue holds no row, and its next append gets the position
//       end().  When end() is inside a chunk, the new chunk is still made,
//       because an append in the middle of a chunk finds its chunk.
//   So the door makes at most one chunk, and the directory of the front.
//
// Chunks
//   A chunk is one allocation, and it stays at its address from its first row
//   to its end.  So the most expensive append is one chunk and, for few
//   appends, the next directory, where the growth of a contiguous ring moves
//   each row.  The unused rows are at most N at each end of the queue.
//
//   The directory names the chunks.  It is a power of two of slots of one
//   pointer each, and the chunk of a position is in the slot of its number
//   modulo that count.  A full directory doubles, which moves one pointer for
//   each chunk.  A read has the test of the position, and two loads before the
//   load of the value.
//
// Proofs of the types
//   N is a power of two, so the place of a row in its chunk is a mask of the
//   position, and an Index<N> proves it with no test.  Each column copies by
//   its bytes and starts from its default constructor.  So a read gives a
//   value and no borrow, no code of an element runs in a door, and no slot of a
//   chunk holds a byte that no code wrote.
//   A queue does not copy and does not move, and a const queue has no writer.
//   So the one writer is the code that reaches the queue as an object that is
//   not const, and its owner keeps the queue private.  No door that writes takes
//   a body.  The holder of the directory refuses an is_match that reaches the
//   queue (foundation/core/Keyed.h), so no code of a caller writes the queue
//   while a door reads it.
//
// Test at run time
//   A position comes from data, such as a slot of a hash table, and no type
//   tells which rows the queue holds at a time.  So each read and each write
//   tests that the queue holds the row, and it ends the process at a different
//   position.
//
// Threads
//   A read writes no state, so two threads can read one queue while no thread
//   writes it.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/alloc/Layout.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Index.h>
#include <foundation/core/Keyed.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation::core {

// The rows of one chunk: a power of two that an Index can prove an index below.
template <std::size_t N>
concept ChunkRowCount = IndexCount<N> && (N & (N - 1)) == 0;

// The element of a column of a queue: it copies by its bytes, and it starts
// from its default constructor with no throw.
template <class T, std::size_t N>
concept ChunkColumnElement =
    OwnedElement<T> && ViewExtent<T, N> && PlainPayload<T> && std::is_nothrow_default_constructible_v<T>;

// The columns of a queue: at least one.
template <std::size_t N, class... Ts>
concept ChunkColumnSet = ChunkRowCount<N> && sizeof...(Ts) > 0 && (ChunkColumnElement<Ts, N> && ...);

// A constant index of a column of a queue.
template <std::size_t I, class... Ts>
concept NamesChunkColumn = I < sizeof...(Ts);

// The test of a pair of rows (do_rows_match): it reads two elements of a column
// with no throw, gives a bool, and holds no linear value.  It lives as a const
// copy in the door.
template <class IsMatch, class T>
concept MatchesChunkRows = std::is_trivially_copyable_v<IsMatch>
                        && ::foundation::linear::LentNothrowCallTo<bool, IsMatch const&, T const&, T const&>
                        && ::foundation::linear::HoldsNoLinearValue<IsMatch>;

template <std::size_t N, class... Ts>
    requires ChunkColumnSet<N, Ts...>
class [[nodiscard]] ChunkQueue final {
    // The rows of one allocation, one array for each column.
    using Chunk = Record<FixedArray<Ts, N>...>;
    // The growth of the directory and a cut of the queue move a chunk to a different directory.
    using HeldChunk = Option<Box<Chunk, HandedOn>>;

    // The slots of the first directory.
    static constexpr std::size_t kFirstSlots = 4;

    // The slots of the directory of a count of chunks, and the bytes of a directory of so many
    // slots beside the smaller one that it replaces.
    [[nodiscard]] static consteval std::size_t slots_of_chunks_(std::size_t chunks) noexcept {
        return bit_ceil(chunks).expect("the most rows of a queue lie in fewer than 2^63 chunks");
    }
    [[nodiscard]] static consteval std::size_t directory_bytes_(std::size_t slots) noexcept {
        std::size_t const bytes = strict_mul(slots, sizeof(HeldChunk));
        return strict_add(::foundation::alloc::block_bytes(ByteCount{bytes}).raw(),
                          ::foundation::alloc::block_bytes(ByteCount{bytes / 2}).raw());
    }

    // The brand of the holder of the directory.  Each body of its doors is code
    // of this class.
    struct DirectoryBrand final {};

    Keyed<MaskedArray<HeldChunk>, DirectoryBrand> chunks_{};
    std::uint64_t first_ = 0;
    std::uint64_t end_ = 0;

    // The place of a row in its chunk.  The low bits come in a statement of their own.  With the mask of Index
    // alone, GCC 16 folds the mask and the conversion to 32 bits into one, and a loop over the rows then adds a
    // second number beside its position.  The second mask costs nothing.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr Index<N> place_of_(std::uint64_t position) noexcept {
        std::uint64_t const low = position & (N - 1);
        return Index<N>::mask(low);
    }

    // The end of the process at a held row with no chunk, which no door of the
    // queue makes.
    [[noreturn]] CRUCIBLE_COLD static void report_no_chunk_() noexcept {
        fatal("a held row of a ChunkQueue has no chunk");
    }

    // Runs body on the chunk of a held row, for a read through a lent directory.
    template <class Body>
    [[nodiscard]] CRUCIBLE_INLINE static bool read_chunk_(View<HeldChunk const> chunks, std::uint64_t position,
                                                          Body const& body) noexcept {
        return chunks.get(position / N & (chunks.size() - 1))
            .match(
                [&body](auto held) noexcept {
                    return (*held).match(
                        [&body](Box<Chunk> const& chunk) noexcept -> bool {
                            return ::foundation::linear::call_lent(body, *chunk);
                        },
                        [] noexcept -> bool { report_no_chunk_(); });
                },
                [] noexcept -> bool { report_no_chunk_(); });
    }

    // Two runs of rows, each in one chunk: their first positions and their count.
    struct RunPair final {
        std::uint64_t left = 0;
        std::uint64_t right = 0;
        std::uint64_t count = 0;
    };

    // True when each pair of rows of the runs matches.  The loop tests no result
    // before its end, so it takes vectors.
    template <std::size_t I, class IsMatch>
    [[nodiscard]] CRUCIBLE_INLINE static bool do_chunks_match_(Chunk const& left, Chunk const& right, RunPair runs,
                                                               IsMatch const& is_match) noexcept {
        auto const* const left_rows = first_of_(detail::BaseLayerRead{}, left.at(index<I>()).view()) + runs.left % N;
        auto const* const right_rows = first_of_(detail::BaseLayerRead{}, right.at(index<I>()).view()) + runs.right % N;
        bool does_match = true;
        for (std::uint64_t row = 0; row != runs.count; ++row) {
            does_match &= ::foundation::linear::call_lent(is_match, left_rows[row], right_rows[row]);
        }
        return does_match;
    }

    template <std::size_t I, class IsMatch>
    [[nodiscard]] CRUCIBLE_INLINE static bool do_runs_match_(View<HeldChunk const> chunks, RunPair runs,
                                                             IsMatch const& is_match) noexcept {
        return read_chunk_(chunks, runs.left, [chunks, runs, is_match](Chunk const& left) noexcept {
            return read_chunk_(chunks, runs.right, [&left, runs, is_match](Chunk const& right) noexcept {
                return do_chunks_match_<I>(left, right, runs, is_match);
            });
        });
    }

    // Runs body on the chunk of the row at position, which it writes in place.
    // The two frames lend the body on and copy none of its captures.
    template <class Body>
    CRUCIBLE_INLINE void write_chunk_(std::uint64_t position, Body const& body) noexcept {
        chunks_.with_masked(position / N, [&body](HeldChunk& held) noexcept {
            held.with_mut([&body](auto chunk) noexcept { ::foundation::linear::call_lent(body, *chunk); },
                          [] noexcept { report_no_chunk_(); });
        });
    }

    // Frees the chunk of a number.
    void end_chunk_(std::uint64_t chunk) noexcept {
        chunks_.with_masked(chunk, [](HeldChunk& held) noexcept { held = HeldChunk{none}; });
    }

    // The slots of the directory after the next growth: two times the slots of now.
    [[nodiscard]] MaskedCount count_wider_slots_() const noexcept {
        return MaskedCount::check(chunks_.size() == 0 ? kFirstSlots : 2 * chunks_.size())
            .expect("a ChunkQueue holds at most 2^31 chunks");
    }

    // True when the directory has no slot for one more chunk.
    [[nodiscard]] bool is_directory_full_() const noexcept { return end_ / N - first_ / N == chunks_.size(); }

    // Moves the chunks into a wider directory.  Complexity: O(the chunks).
    CRUCIBLE_COLD void move_directory_(MaskedArray<HeldChunk>&& wider) noexcept {
        MaskedArray<HeldChunk> old = chunks_.take();
        for (std::uint64_t chunk = first_ / N; chunk != end_ / N; ++chunk) {
            wider.set_masked(chunk, old.exchange_masked(chunk, HeldChunk{none}));
        }
        chunks_.replace(std::move(wider));
    }

    // A new chunk of default rows.  A new object starts as zero bytes, and then its
    // constructor writes each column.  The compiler drops one of the two only when it has
    // the constructor inside of the body, so the body takes each call inline.  Out of line,
    // each chunk is cleared two times.  Complexity: one allocation and O(N).
    [[nodiscard]] CRUCIBLE_FLATTEN static Box<Chunk> mint_chunk_(Alloc allocation) noexcept {
        return mint_box<Chunk>(allocation);
    }

    // The same chunk, or the AllocError of its storage.
    [[nodiscard]] CRUCIBLE_FLATTEN static BoxTake<Chunk> try_mint_chunk_(Alloc allocation) noexcept {
        return try_mint_box_built<Chunk>(allocation, []() noexcept { return Chunk{}; });
    }

    // Puts a new chunk after the last one.  The directory has a slot for it.
    void put_chunk_(Box<Chunk>&& fresh) noexcept {
        chunks_.with_masked(end_ / N, [&fresh](HeldChunk& held) noexcept { held = HeldChunk::some(std::move(fresh)); });
    }

    // Puts a chunk of default rows after the last one.  The end of the queue is
    // at the edge of a chunk.  Complexity: one allocation and O(N), and the
    // growth of a full directory.
    [[gnu::noinline]] void add_chunk_(Alloc allocation) noexcept {
        if (is_directory_full_()) move_directory_(mint_masked_array<HeldChunk>(allocation, count_wider_slots_()));
        put_chunk_(mint_chunk_(allocation));
    }

    // The same, or the AllocError of the first refused block.  The queue then holds the
    // rows of before, and at most a wider directory.
    [[nodiscard, gnu::noinline]] Result<Unit, ::foundation::alloc::AllocError>
    try_add_chunk_(Alloc allocation) noexcept {
        if (is_directory_full_()) {
            CRUCIBLE_TRY(wider, try_mint_masked_array<HeldChunk>(allocation, count_wider_slots_()));
            move_directory_(std::move(wider));
        }
        CRUCIBLE_TRY(fresh, try_mint_chunk_(allocation));
        put_chunk_(std::move(fresh));
        return Unit{};
    }

    // The two for the append of one row, whose usual path opens no chunk.  Only these two have the
    // mark cold.  GCC counts the code around a cold call as cold too, so a door that always
    // adds a chunk calls the two above, and its caller stays in the hot code.
    CRUCIBLE_COLD void open_chunk_(Alloc allocation) noexcept { add_chunk_(allocation); }
    [[nodiscard]] CRUCIBLE_COLD Result<Unit, ::foundation::alloc::AllocError>
    try_open_chunk_(Alloc allocation) noexcept {
        return try_add_chunk_(allocation);
    }

    // Writes a row at the end.  The body and each frame below it capture the
    // parts by reference, so a wide row has one copy, into its columns.  The
    // body is code of this class and it runs in the call, so no reference
    // outlives the parts, which are the parameters of append.
    template <std::size_t... Is>
    CRUCIBLE_INLINE void write_row_(std::index_sequence<Is...> /*columns*/, Ts const&... row) noexcept {
        write_chunk_(end_, [place = place_of_(end_), &row...](Chunk& chunk) noexcept {
            (chunk.at(index<Is>()).set(place, row), ...);
        });
    }

    // Copies the rows of two chunks from position to the edge or to end, each
    // to the same place of the other chunk.
    template <std::size_t... Is>
    static void copy_rows_(std::index_sequence<Is...> /*columns*/, Chunk const& from, Chunk& to, std::uint64_t position,
                           std::uint64_t end) noexcept {
        for (; position != end; ++position) {
            Index<N> const place = place_of_(position);
            (to.at(index<Is>()).set(place, from.at(index<Is>()).at(place)), ...);
        }
    }

    // The new chunk with the rows from position to end of a chunk that holds the
    // two.  Complexity: O(N).
    [[nodiscard]] static Box<Chunk> copy_rest_(Box<Chunk>&& fresh, Chunk const& from, std::uint64_t position,
                                               std::uint64_t end) noexcept {
        return ::foundation::core::with_mut(std::move(fresh), [&from, position, end](Chunk& rest) noexcept {
            copy_rows_(std::index_sequence_for<Ts...>{}, from, rest, position, end);
        });
    }

    // The queue of the rows from first to end in the chunks of a directory.
    [[nodiscard]] ChunkQueue(MaskedArray<HeldChunk>&& chunks, std::uint64_t first, std::uint64_t end) noexcept
        : first_{first}, end_{end} {
        chunks_.replace(std::move(chunks));
    }

    // The slots of the directory of the front before position, which is after first().
    [[nodiscard]] MaskedCount count_front_slots_(std::uint64_t position) const noexcept {
        std::uint64_t const chunks = position / N - first_ / N + (position % N != 0 ? 1 : 0);
        return MaskedCount::check(bit_ceil(max(std::uint64_t{kFirstSlots}, chunks)).expect("a count of chunks"))
            .expect("a ChunkQueue holds at most 2^31 chunks");
    }

public:
    // The element of column I.
    template <std::size_t I>
        requires NamesChunkColumn<I, Ts...>
    using element_type = Ts...[I];

    // The blocks that a cut of one queue at a position needs (the front of a queue): the
    // directory of the front, and the chunk for the rest of a divided one.  Only the queue
    // makes one, and cut() consumes it.  The blocks hold a borrow of their queue, which does
    // not move, so a cut names no queue and no caller mixes two of them up.  They move between
    // the two calls, and their end gives the blocks of a cut that did not come back to the
    // heap.
    class [[nodiscard]] FrontBlocks final {
    public:
        // The position of the cut.
        [[nodiscard]] std::uint64_t position() const noexcept { return position_; }

        // Cuts the queue of the blocks, and gives its rows before the position as a queue of
        // their own.  The queue dropped no row past the position after it gave the blocks.
        // The cut takes no block, so it gives no refusal.  Complexity: O(the chunks of the
        // front), and O(N) for a position inside a chunk.
        [[nodiscard]] ChunkQueue cut() && noexcept {
            return queue_.take_rows_before_(static_cast<FrontBlocks&&>(*this));
        }

    private:
        friend class ChunkQueue;

        explicit FrontBlocks(ChunkQueue& queue CRUCIBLE_LIFETIMEBOUND, std::uint64_t position) noexcept
            : queue_{queue}, position_{position} {}
        explicit FrontBlocks(ChunkQueue&&, std::uint64_t) = delete("the blocks of a cut borrow their queue, and a "
                                                                   "temporary queue ends with the statement");

        ChunkQueue& queue_;
        std::uint64_t position_ = 0;
        // None for a cut before the first row, which takes no block.
        Option<MaskedArray<HeldChunk, HandedOn>> directory_{};
        // None for a cut at the edge of a chunk.
        HeldChunk rest_{};
    };

    // The empty queue.  It holds no storage.
    [[nodiscard]] constexpr ChunkQueue() noexcept = default;
    ChunkQueue(ChunkQueue const&) = delete("a ChunkQueue owns its chunks alone, and a copy would allocate with no "
                                           "allocation capability at its call");
    ChunkQueue& operator=(ChunkQueue const&) = delete("a ChunkQueue owns its chunks alone, and a copy would allocate "
                                                      "with no allocation capability at its call");
    ~ChunkQueue() = default;

    [[nodiscard]] constexpr std::uint64_t first() const noexcept { return first_; }
    [[nodiscard]] constexpr std::uint64_t end() const noexcept { return end_; }
    [[nodiscard]] constexpr std::uint64_t size() const noexcept { return end_ - first_; }

    // One compare: a position before the first row wraps to a large count.
    [[nodiscard]] CRUCIBLE_INLINE constexpr bool holds(std::uint64_t position) const noexcept {
        return position - first_ < size();
    }

    // The count of the chunks that the queue holds.
    [[nodiscard]] constexpr std::uint64_t chunk_count() const noexcept { return (end_ + (N - 1)) / N - first_ / N; }

    // The most bytes of the heap of a queue that holds at most rows rows: its chunks, when the
    // first row is the last one of a chunk, and its directory beside the smaller one that it
    // replaces.  The rows are above zero.
    [[nodiscard]] static consteval ByteCount most_heap_bytes(ElementCount rows) noexcept {
        std::size_t const chunks = strict_add(strict_sub(rows.raw(), std::size_t{1}), N - 1) / N + 1;
        std::size_t const slots = max(slots_of_chunks_(chunks), kFirstSlots);
        std::size_t const chunk = ::foundation::alloc::block_bytes(ByteCount{sizeof(Chunk)}).raw();
        return ByteCount{strict_add(strict_mul(chunk, chunks), directory_bytes_(slots))};
    }

    // The most bytes of the heap of some queues that hold at most rows rows together.  A queue
    // of r rows has at most (r + N - 1) / N + 1 chunks, so each queue adds fewer than two chunks
    // to those of the rows.  A directory with more than kFirstSlots slots has more chunks than
    // half of its slots.  So such directories take at most a constant count of bytes for each
    // chunk, and each queue adds one directory of kFirstSlots slots.
    [[nodiscard]] static consteval ByteCount most_shared_heap_bytes(ElementCount rows, ElementCount queues) noexcept {
        std::size_t const chunks =
            strict_add(strict_add(rows.raw(), strict_mul(queues.raw(), N - 1)) / N, queues.raw());
        std::size_t const most_slots = slots_of_chunks_(chunks);
        std::size_t for_each_chunk = ::foundation::alloc::block_bytes(ByteCount{sizeof(Chunk)}).raw();
        std::size_t for_its_directory = 0;
        for (std::size_t slots = 2 * kFirstSlots; slots <= most_slots; slots *= 2)
            for_its_directory = max(for_its_directory, directory_bytes_(slots) / (slots / 2) + 1);
        for_each_chunk = strict_add(for_each_chunk, for_its_directory);
        return ByteCount{
            strict_add(strict_mul(for_each_chunk, chunks), strict_mul(directory_bytes_(kFirstSlots), queues.raw()))};
    }

    // Puts a row after the newest one.  Complexity: O(1), and one chunk for
    // each N rows.
    CRUCIBLE_INLINE void append(Alloc allocation, Ts... row) & noexcept {
        if ((end_ & (N - 1)) == 0) [[unlikely]] {
            open_chunk_(allocation);
        }
        write_row_(std::index_sequence_for<Ts...>{}, row...);
        ++end_;
    }

    // The try form of append, for an owner that goes on when the host has no memory (the
    // fallible doors of foundation/alloc/Layout.h).  Only the cold path of a new chunk
    // gives an AllocError, and the queue then holds the same rows as before.  The body is in
    // line, so the test of the caller folds away on each other path.  Complexity: as append.
    [[nodiscard]] CRUCIBLE_INLINE Result<Unit, ::foundation::alloc::AllocError> try_append(Alloc allocation,
                                                                                           Ts... row) & noexcept {
        if ((end_ & (N - 1)) == 0) [[unlikely]] {
            CRUCIBLE_TRY(opened, try_open_chunk_(allocation));
            static_cast<void>(opened);
        }
        write_row_(std::index_sequence_for<Ts...>{}, row...);
        ++end_;
        return Unit{};
    }

    // Puts N rows of default values after the newest one.  Complexity: one
    // allocation and O(N).
    void append_chunk(Alloc allocation) & noexcept {
        CRUCIBLE_PRE((end_ & (N - 1)) == 0);
        add_chunk_(allocation);
        end_ += N;
    }

    // The try form of append_chunk.  After an AllocError the queue holds the same rows as
    // before.
    [[nodiscard]] Result<Unit, ::foundation::alloc::AllocError> try_append_chunk(Alloc allocation) & noexcept {
        CRUCIBLE_PRE((end_ & (N - 1)) == 0);
        CRUCIBLE_TRY(added, try_add_chunk_(allocation));
        end_ += N;
        return added;
    }

    // The copy of column I of the row at a position that the queue holds.
    // Complexity: O(1).
    template <std::size_t I>
        requires NamesChunkColumn<I, Ts...>
    [[nodiscard]] CRUCIBLE_INLINE element_type<I> read(std::uint64_t position) const noexcept {
        CRUCIBLE_PRE(holds(position));
        return chunks_.with_masked(position / N, [place = place_of_(position)](HeldChunk const& held) noexcept {
            return held.match(
                [place](Box<Chunk> const& chunk) noexcept -> element_type<I> {
                    return chunk->at(index<I>()).at(place);
                },
                [] noexcept -> element_type<I> { report_no_chunk_(); });
        });
    }

    // Asks the cache for the line of column I of the row at a position that the
    // queue holds, for a walk that knows its next rows some steps ahead.  The hint
    // changes no value.  Complexity: O(1), with a read of the directory.
    template <std::size_t I, PrefetchAccess Access>
        requires NamesChunkColumn<I, Ts...>
    CRUCIBLE_INLINE void prefetch_row(std::uint64_t position) const noexcept {
        CRUCIBLE_PRE(holds(position));
        chunks_.with_masked(position / N, [place = place_of_(position)](HeldChunk const& held) noexcept {
            held.match(
                [place](Box<Chunk> const& chunk) noexcept {
                    ::foundation::core::prefetch<Access, 3>(chunk->at(index<I>()).at(place));
                },
                [] noexcept { report_no_chunk_(); });
        });
    }

    // True when is_match is true for column I of the rows left + k and right + k,
    // for each k below count.  The queue holds the rows of both runs.  The loop
    // reads one run of two chunks at a time and tests its result after the run,
    // so a compare of two integers takes vectors.  Complexity: O(count), and at
    // most 2N calls of is_match after the first pair that does not match.
    template <std::size_t I, class IsMatch>
        requires NamesChunkColumn<I, Ts...> && MatchesChunkRows<IsMatch, element_type<I>>
    [[nodiscard]] bool do_rows_match(std::uint64_t left, std::uint64_t right, std::uint64_t count,
                                     IsMatch is_match) const noexcept {
        if (count == 0) return true;
        CRUCIBLE_PRE(count <= size() && holds(left) && holds(right));
        CRUCIBLE_PRE(holds(left + (count - 1)) && holds(right + (count - 1)));
        return chunks_.with_view([left, right, count, is_match](View<HeldChunk const> chunks) noexcept {
            RunPair runs{.left = left, .right = right, .count = 0};
            for (std::uint64_t rest = count; rest != 0; rest -= runs.count) {
                runs.count = min(rest, N - max(runs.left % N, runs.right % N));
                if (!do_runs_match_<I>(chunks, runs, is_match)) return false;
                runs.left += runs.count;
                runs.right += runs.count;
            }
            return true;
        });
    }

    // Column I of the row at a position that the queue holds becomes value.  The
    // type of value states the bound of I.  Complexity: O(1).
    template <std::size_t I>
    CRUCIBLE_INLINE void write(std::uint64_t position, element_type<I> value) & noexcept {
        CRUCIBLE_PRE(holds(position));
        write_chunk_(position, [place = place_of_(position), value](Chunk& chunk) noexcept {
            chunk.at(index<I>()).set(place, value);
        });
    }

    // The copy of column I of each row of the chunk that starts at position.  The
    // queue holds the whole chunk.  Complexity: O(N).
    template <std::size_t I>
    [[nodiscard]] FixedArray<element_type<I>, N> read_chunk(std::uint64_t position) const noexcept {
        using Column = FixedArray<element_type<I>, N>;
        CRUCIBLE_PRE(holds(position) && position % N == 0 && holds(position + (N - 1)));
        return chunks_.with_masked(position / N, [](HeldChunk const& held) noexcept {
            return held.match([](Box<Chunk> const& chunk) noexcept -> Column { return chunk->at(index<I>()); },
                              [] noexcept -> Column { report_no_chunk_(); });
        });
    }

    // Column I of each row of the chunk that starts at position becomes the
    // values.  The queue holds the whole chunk.  Complexity: O(N).
    template <std::size_t I>
    void write_chunk(std::uint64_t position, FixedArray<element_type<I>, N> const& values) & noexcept {
        CRUCIBLE_PRE(holds(position) && position % N == 0 && holds(position + (N - 1)));
        write_chunk_(position, [&values](Chunk& chunk) noexcept { chunk.at(index<I>()) = values; });
    }

    // Drops each row before position, which is at most end().  A position at or
    // before first() drops nothing.  Complexity: O(1), and one free for each
    // chunk that ends before position.
    void drop_before(std::uint64_t position) & noexcept {
        CRUCIBLE_PRE(position <= end_);
        if (position <= first_) return;
        for (std::uint64_t chunk = first_ / N; chunk != position / N; ++chunk) {
            end_chunk_(chunk);
        }
        first_ = position;
    }

    // The rows before position, which is a held one or end(), as a queue of their
    // own (the front of a queue).  Complexity: O(the chunks of the front), and
    // O(N) for a position inside a chunk.  It allocates the directory of the
    // front and at most one chunk, whatever the count of the rows is.
    [[nodiscard]] ChunkQueue take_front(Alloc allocation, std::uint64_t position) & noexcept {
        CRUCIBLE_PRE(position - first_ <= size());
        FrontBlocks blocks{*this, position};
        if (position != first_)
            blocks.directory_.fill(mint_masked_array<HeldChunk>(allocation, count_front_slots_(position)));
        if (position != first_ && position % N != 0) blocks.rest_.fill(mint_chunk_(allocation));
        return std::move(blocks).cut();
    }

    // The blocks of a cut at position, which is a held one or end(), or the AllocError of
    // the first refused one.  No row changes, so an owner of some queues takes the blocks
    // of each cut before the first cut.  The blocks borrow the queue, which must live as long
    // as they do.  Complexity: at most two allocations, and O(N) for a position inside a
    // chunk.
    [[nodiscard]] Result<FrontBlocks, ::foundation::alloc::AllocError>
    try_take_front_blocks(this ChunkQueue& self CRUCIBLE_LIFETIMEBOUND, Alloc allocation,
                          std::uint64_t position) noexcept {
        CRUCIBLE_PRE(position - self.first_ <= self.size());
        FrontBlocks blocks{self, position};
        if (position == self.first_) return blocks;
        CRUCIBLE_TRY(directory, try_mint_masked_array<HeldChunk>(allocation, self.count_front_slots_(position)));
        blocks.directory_.fill(std::move(directory));
        if (position % N != 0) {
            CRUCIBLE_TRY(rest, try_mint_chunk_(allocation));
            blocks.rest_.fill(std::move(rest));
        }
        return blocks;
    }
    void try_take_front_blocks(this ChunkQueue&& self, Alloc, std::uint64_t) =
        delete("the blocks of a cut borrow their queue, and a temporary queue ends with the statement");

    // Drops each row, and starts the positions at 0 again.  The directory keeps
    // its slots.  Complexity: one free for each chunk.
    void clear() & noexcept {
        drop_before(end_);
        if ((end_ & (N - 1)) != 0) end_chunk_(end_ / N);
        first_ = 0;
        end_ = 0;
    }

private:
    // The body of FrontBlocks::cut, for blocks that this queue gave.
    [[nodiscard]] ChunkQueue take_rows_before_(FrontBlocks&& blocks) noexcept {
        std::uint64_t const position = blocks.position_;
        CRUCIBLE_PRE(position - first_ <= size());
        if (position == first_) return ChunkQueue{};
        std::uint64_t const first = first_;
        std::uint64_t const shared = position / N;
        MaskedArray<HeldChunk> front = blocks.directory_.take().expect("the blocks of a cut hold its directory");
        CRUCIBLE_PRE(front.size() >= count_front_slots_(position).raw());
        MaskedArray<HeldChunk> kept = chunks_.take();
        for (std::uint64_t chunk = first / N; chunk != shared; ++chunk) {
            front.set_masked(chunk, kept.exchange_masked(chunk, HeldChunk{none}));
        }
        if (position % N != 0) {
            Box<Chunk> divided = kept.exchange_masked(shared, HeldChunk{none}).expect("a held row has a chunk");
            Box<Chunk> rest = blocks.rest_.take().expect("the blocks of a cut inside a chunk hold one chunk");
            std::uint64_t const edge = min(end_, (shared + 1) * N);
            kept.set_masked(shared,
                            HeldChunk::some(copy_rest_(std::move(rest), *std::as_const(divided), position, edge)));
            front.set_masked(shared, HeldChunk::some(std::move(divided)));
        }
        chunks_.replace(std::move(kept));
        first_ = position;
        return ChunkQueue{std::move(front), first, position};
    }
};

}  // namespace foundation::core
