#pragma once

// A ring of chunks that go round between one writer and one reader.  fixy/concurrent/ChunkLoop.h
// puts the ends, the contents and the waits on it.
//
//   ring.take_empty_proven(proof, alloc, own, place)   an empty chunk for the writer
//   ring.pass_proven(proof, own, header, chunk)        gives a filled chunk to the reader
//   ring.try_read_proven(proof, own, place, body)      lends the next chunk to body
//   ring.end_writer_proven(proof, own), ring.end_reader_proven(proof, own)
//
// Life of a chunk
//   A chunk is a Box, and one side holds it at each time:
//     1. The writer takes a chunk that came back out of its cell, or makes one while the ring has
//        fewer than its limit.
//     2. The writer fills the chunk and stores it into the cell of its position.  Then it
//        publishes the count of its passed chunks.
//     3. The reader takes the chunk out of the cell, lends its items to a body, and stores the
//        chunk into the same cell again.  Then it publishes the count of its returned chunks.
//   The chunks in the cells are those from the count that the writer took back up to the count
//   that it passed.  Their number is at most the limit, so the cell of a new position is free.
//
// Orders
//   Each side publishes one StreamCount, its count and its end, with a release store.  The other
//   side reads it with acquire before it touches a cell.  So the cells and the chunks are plain
//   memory, and no step is a read-modify-write.
//
// Which chunk the writer takes
//   A writer that reuses a chunk at once writes lines that still lie in the cache of the reader,
//   and each of these lines waits for a trip to that core.  So a later part of a content takes a
//   new chunk up to the limit, and only then one that came back.  The first part of a content
//   takes a chunk that came back.  So contents of one part use the memory of one or two chunks while
//   the reader keeps up.
//
// Lines that go back
//   Two cores of one L3 group share the lines that left their own caches, so a ring of enough
//   chunks needs no more.  Two cores of different groups share nothing.  Each line of a chunk that
//   came back is then still a shared copy at both sides, and a store of the writer waits until
//   the other copy ended.  So a reader in another group than the writer takes the lines of the chunk
//   before it returns it (foundation/core/OwnLines.h).
//
//   Each side tells its L3 group for each chunk (CachePlace), so the answer follows a thread that
//   moves.  A side that does not know its group gets no take.
//
//   The numbers are from an EPYC 9754, for a stream of contents of 24 MiB in 32 chunks of 64 KiB,
//   whose two sides only add.  They are the time of one content between two groups:
//     - no take: 12.5 ms
//     - a store into each line after each 4 KiB: 1.8 ms
//     - a store into each line after each chunk: 2.0 ms
//     - a prefetch for a write, by the reader or by the writer, 8 lines, 32 lines or 4 KiB ahead:
//       12.4 to 12.6 ms
//     - two whole blocks that take turns, with no take: 3.1 ms
//   In one group a take makes a content 1 to 2.5 % slower when the reader is the slower side.
//
// Views of a read
//   A read lends the items of a chunk in Views of at most 4 KiB, in their order.  So the reader takes
//   the lines of a View while they lie in its first cache.  The items of a content alone decide the
//   length of each View, and never the L3 groups or the time of a side.  So a body that adds floats in
//   lanes of its View gives the same bits in each run.
//
// Positions
//   The position of a side lives with its holder and not in the ring, as in
//   fixy/concurrent/SpscRing.h.  The owner opens one position for each side, and it ends each
//   side.  The end of the ring ends each chunk that lies in a cell, so both sides ended before it.
//
// Proofs
//   Owner is the class that makes the proof of each side, as for the broadcast ring
//   (fixy/concurrent/BroadcastRing.h).

#include <fixy/Mutation.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/StreamCount.h>
#include <fixy/os/Topology.h>

#include <foundation/ByteSeal.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Index.h>
#include <foundation/core/LoanKeyTrait.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claim of the carrier of this header that no lattice grades
// (foundation/diag/RowHash.h).
namespace fixy::row_discipline {
struct chunk_ring;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The bytes of one chunk with its header, and the most chunks of a ring.  Each one is an enum,
// so the two cannot swap in a list of template arguments.
enum class ChunkBytes : std::size_t {
};
enum class MostChunks : std::size_t {
};

// The roles of the two proofs of a writer of the ring (the proofs).
struct ChunkWriterRole final {};
struct ChunkReaderRole final {};

// What a chunk is in its content: a part with more parts after it, the last part of a whole
// content, or the last part of a content that its writer left in the middle.
enum class PartMark : std::uint8_t {
    goes_on = 0,
    whole = 1,
    cut = 2,
};

// The place of a part in its content (which chunk the writer takes).
enum class PartPlace : std::uint8_t {
    first,
    later,
};

// The L3 group in which a side ran when it asked, or no group (the lines that go back).
class CachePlace final {
    // The position that no table of a topology reaches (CpuFacts of fixy/os/Topology.h).
    static constexpr std::uint16_t none_ = 0xFFFF;

    std::uint16_t slot_ = none_;

public:
    constexpr CachePlace() noexcept = default;
    explicit constexpr CachePlace(::fixy::topology::L3Slot group) noexcept : slot_{group.raw()} {}

    // True for two groups that are known and different.
    [[nodiscard]] constexpr bool is_apart_from(CachePlace other) const noexcept {
        return slot_ != other.slot_ && slot_ != none_ && other.slot_ != none_;
    }
};

// The header of a chunk: the count of its items, its mark, and the place of its writer.
struct ChunkHeader final {
    std::uint32_t items = 0;
    CachePlace place{};
    PartMark mark = PartMark::goes_on;
    std::uint8_t pad = 0;
};

// The bytes that the header takes: one line, so the items start at a line.
inline constexpr std::size_t chunk_header_bytes = 64;
// The most bytes of the items of one View that a read lends (the Views of a read).
inline constexpr std::size_t chunk_run_bytes = 4096;

// An item of a chunk: it copies by its bytes, it holds no address, and another thread can read it.
template <class T>
concept ChunkItem = ChannelValue<T> && ::foundation::core::RingLendValue<T>;

// The items of a chunk of Bytes bytes.
template <ChunkItem T, ChunkBytes Bytes>
inline constexpr std::size_t chunk_items_v = static_cast<std::size_t>(Bytes) <= chunk_header_bytes
                                               ? 0
                                               : (static_cast<std::size_t>(Bytes) - chunk_header_bytes) / sizeof(T);

// The sizes of a ring: a chunk holds one item or more, and its count fits the header.  A ring has
// two chunks or more, so the reader can read one while the writer fills another one.  The most
// chunks are a power of two, because the cell of a position is its low bits.
template <class T, ChunkBytes Bytes, MostChunks Most>
concept ChunkRingSizes =
    ChunkItem<T> && (chunk_items_v<T, Bytes> >= 1) && (chunk_items_v<T, Bytes> <= 0xFFFFFFFF)
    && (static_cast<std::size_t>(Most) >= 2) && ::foundation::core::has_single_bit(static_cast<std::size_t>(Most))
    && ::fixy::WideStepBound<static_cast<std::size_t>(Most)>;

// The count of the chunks of a ring: 2 to Most.  Its bounds stand in the type.
template <MostChunks Most>
using ChunkCount = ::foundation::core::Ranged<2, static_cast<std::int64_t>(Most)>;

// One chunk.  The build writes zero into each item one time.
template <class T, std::size_t Items>
struct Chunk final {
    alignas(chunk_header_bytes)::foundation::core::RingCell<ChunkHeader> header{};
    alignas(chunk_header_bytes)::foundation::core::RingCells<T, Items> cells{};
};

// Owner is a class, the one maker of the proofs of the two sides.
template <class T, ChunkBytes Bytes, MostChunks Most, class Owner>
    requires ChunkRingSizes<T, Bytes, Most> && std::is_class_v<Owner>
class[[= ::foundation::transfer::synchronized{}]][[= ::foundation::core::synchronized_by_proof{}]]
     [[= ::foundation::core::ends_only_its_parts{}]] ChunkRing
    : public ::foundation::Pinned<ChunkRing<T, Bytes, Most, Owner>> {
    static constexpr std::size_t most_ = static_cast<std::size_t>(Most);

public:
    static constexpr std::size_t chunk_items = chunk_items_v<T, Bytes>;
    // The most items of one View that a read lends: 4 KiB of items, or one larger item.
    static constexpr std::size_t run_items = sizeof(T) < chunk_run_bytes ? chunk_run_bytes / sizeof(T) : 1;
    using item_type = T;
    using chunk_type = Chunk<T, chunk_items>;
    using box_type = ::foundation::core::Box<chunk_type, ::foundation::core::HandedOn>;
    // The content of a place is a chunk.
    using value_type = box_type;
    static constexpr std::size_t channel_capacity = most_;
    // The facts of the ring as a part that holds contents (foundation/alloc/PlaceFacts.h).  The
    // places count each chunk of the ring, also an empty one and one in the hand of a side.  A
    // writer can take each empty chunk before it passes one, and a read lends one chunk.  A writer
    // that finds no empty chunk gives none away.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        using ::foundation::core::ElementCount;
        return ::foundation::alloc::PlaceFacts{
            .places = ElementCount{channel_capacity},
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
            .held_by_starter = ElementCount{channel_capacity},
            .held_by_ender = ElementCount{std::size_t{1}},
            .in_hand = ::foundation::alloc::HandCount::in_places,
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    using row_discipline = ::fixy::row_discipline::chunk_ring;
    using row_payload = T;
    using owner_type = Owner;

    // The proof of one side of the ring.  Only Owner makes one, for the call of the holder of
    // that side, and it does not copy or move.
    template <class Role>
    class[[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]] SideProof final {
        // The seal refuses each byte route, such as std::bit_cast, so no bytes become a proof.
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        constexpr SideProof() noexcept {}
        friend Owner;

    public:
        SideProof(SideProof const&) = delete("a proof of a side lives for the call of its owner");
        SideProof& operator=(SideProof const&) = delete("a proof of a side lives for the call of its owner");
        ~SideProof() = default;
    };
    using writer_proof = SideProof<ChunkWriterRole>;
    using reader_proof = SideProof<ChunkReaderRole>;

private:
    using Count_ = ::fixy::WideMonotonic<most_>;
    using cell_index_ = ::foundation::core::Index<most_>;
    using passed_writer_ = ::fixy::SoleWriterProof<ChunkRing, ChunkWriterRole>;
    using returned_writer_ = ::fixy::SoleWriterProof<ChunkRing, ChunkReaderRole>;

public:
    // The position of the writer: the chunks that it passed, took back and made.
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]] WriterPosition final {
        Count_ passed_ = ::fixy::mint_wide_monotonic<most_>();
        Count_ taken_back_ = ::fixy::mint_wide_monotonic<most_>();
        std::uint64_t made_ = 0;

        WriterPosition() noexcept = default;
        friend class ChunkRing;

    public:
        WriterPosition(WriterPosition const&) = delete("a ring of chunks has one writer");
        WriterPosition& operator=(WriterPosition const&) = delete("a ring of chunks has one writer");
        WriterPosition(WriterPosition&&) noexcept = default;
        WriterPosition& operator=(WriterPosition&&) = delete("a position belongs to one ring for its life");
        ~WriterPosition() = default;
    };

    // The position of the reader: the chunks that it returned.  No object of static or thread
    // storage holds it, because a read whose body reads again would take one chunk two times (the
    // pop inside a visit of fixy/concurrent/SpscRing.h).
    class [[nodiscard]][[= ::foundation::transfer::not_shareable{}]][[= ::foundation::core::loan_key_mark{}]]
        ReaderPosition final {
        Count_ returned_ = ::fixy::mint_wide_monotonic<most_>();

        ReaderPosition() noexcept = default;
        friend class ChunkRing;

    public:
        ReaderPosition(ReaderPosition const&) = delete("a ring of chunks has one reader");
        ReaderPosition& operator=(ReaderPosition const&) = delete("a ring of chunks has one reader");
        ReaderPosition(ReaderPosition&&) noexcept = default;
        ReaderPosition& operator=(ReaderPosition&&) = delete("a position belongs to one ring for its life");
        ~ReaderPosition() = default;
    };

    // A ring with no chunk.  The writer makes at most limit of them.  Complexity: linear in Most.
    explicit ChunkRing(ChunkCount<Most> limit) noexcept : limit_{static_cast<std::uint64_t>(limit.raw())} {}

    // Each chunk that lies in a cell ends here.  Complexity: linear in the chunks.
    ~ChunkRing() {
        for (std::uint64_t position = first_in_a_cell_; position != end_of_the_cells_; ++position)
            static_cast<void>(open_(cell_of_(position)));
    }

    // The position of the one writer and of the one reader.  The owner calls each one time.
    [[nodiscard]] WriterPosition open_writer(writer_proof const& /*proof*/) noexcept { return WriterPosition{}; }
    [[nodiscard]] ReaderPosition open_reader(reader_proof const& /*proof*/) noexcept { return ReaderPosition{}; }

    // An empty chunk for the part at place.  LaneFull says that each chunk of the ring is under
    // way, and ConsumerGone that the reader ended.  Complexity: one load, and the make of a chunk.
    [[nodiscard]] Sent<box_type> take_empty_proven(writer_proof const& /*proof*/, ::foundation::effects::Alloc alloc,
                                                   WriterPosition& own, PartPlace place) noexcept {
        StreamCount const seen = returned_->load_acquire();
        if (seen.has_ended()) [[unlikely]] {
            return Sent<box_type>{ConsumerGone{}};
        }
        bool const can_make = own.made_ != limit_;
        bool const has_come_back = seen.count() != own.taken_back_.get();
        if (has_come_back && (place == PartPlace::first || !can_make)) {
            cell_index_ const cell = cell_of_(own.taken_back_.get());
            own.taken_back_.bump();
            return Sent<box_type>{open_(cell)};
        }
        if (!can_make) return Sent<box_type>{LaneFull{}};
        ++own.made_;
        return Sent<box_type>{
            ::foundation::core::mint_box_built<chunk_type>(alloc, []() noexcept { return chunk_type{}; })};
    }

    // Gives a filled chunk to the reader, with its header.
    void pass_proven(writer_proof const& /*proof*/, WriterPosition& own, ChunkHeader header,
                     box_type&& chunk) noexcept {
        chunk->header.store(header);
        store_(cell_of_(own.passed_.get()), std::move(chunk));
        own.passed_.bump();
        passed_->store_release(passed_writer_{}, StreamCount::running(own.passed_));
    }

    // Lends the items of the next chunk to body, returns the chunk, and gives its mark.  A chunk
    // of no item calls no body.  RingEmpty says that the writer can still pass a chunk, and
    // StreamEnded that the reader read each one.  The caller runs at place.  Complexity: the cost of
    // body for each View, and one store for each line of the items when the writer ran in another L3
    // group.
    template <class Body>
        requires detail::SpscRunBody<Body, T, ChunkRing, ReaderPosition>
    [[nodiscard]] Received<PartMark> try_read_proven(reader_proof const& /*proof*/, ReaderPosition& own,
                                                     CachePlace place, Body&& body) noexcept {
        StreamCount const seen = passed_->load_acquire();
        if (seen.count() == own.returned_.get()) {
            if (seen.has_ended()) return Received<PartMark>{StreamEnded{}};
            return Received<PartMark>{RingEmpty{}};
        }
        cell_index_ const cell = cell_of_(own.returned_.get());
        box_type chunk = open_(cell);
        ChunkHeader const header = chunk->header.load();
        lend_items_(*chunk, header.items, place.is_apart_from(header.place), body);
        store_(cell, std::move(chunk));
        own.returned_.bump();
        returned_->store_release(returned_writer_{}, StreamCount::running(own.returned_));
        return Received<PartMark>{header.mark};
    }

    // Ends one side.  The writer holds no chunk then: it passed each one that it took.
    void end_writer_proven(writer_proof const& /*proof*/, WriterPosition&& own) noexcept {
        first_in_a_cell_ = own.taken_back_.get();
        end_of_the_cells_ = own.passed_.get();
        passed_->store_release(passed_writer_{}, StreamCount::ended(own.passed_));
    }
    void end_reader_proven(reader_proof const& /*proof*/, ReaderPosition&& own) noexcept {
        returned_->store_release(returned_writer_{}, StreamCount::ended(own.returned_));
    }

    // True when the next call of the side gives another answer than LaneFull or RingEmpty.  The
    // condition of a wait asks it.  Each read has acquire order.
    [[nodiscard]] bool has_room_or_end(WriterPosition const& own) const noexcept {
        StreamCount const seen = returned_->load_acquire();
        return seen.count() != own.taken_back_.get() || seen.has_ended() || own.made_ != limit_;
    }
    [[nodiscard]] bool has_chunk_or_end(ReaderPosition const& own) const noexcept {
        StreamCount const seen = passed_->load_acquire();
        return seen.count() != own.returned_.get() || seen.has_ended();
    }

    // True when each side ended.  A true answer comes after the last store of each side.
    [[nodiscard]] bool has_each_side_ended() const noexcept {
        return passed_->load_acquire().has_ended() && returned_->load_acquire().has_ended();
    }

    // The most chunks that this ring makes.
    [[nodiscard]] std::size_t limit() const noexcept { return limit_; }

private:
    // Lends the first items of the chunk to body, in Views of run_items, and takes the lines of each
    // View after the body returned it.  The lines then lie in the first cache, so the take costs almost
    // nothing.  The caller holds the chunk, so no other code reads or writes it.
    template <class Body>
    static void lend_items_(chunk_type& chunk, std::size_t items, bool does_take, Body& body) noexcept {
        for (std::size_t first = 0; first < items; first += run_items) {
            auto const at = ::foundation::core::Index<chunk_items>::check(first).expect("a chunk holds its items");
            std::size_t const left = items - first;
            std::size_t const count = left < run_items ? left : run_items;
            static_cast<void>(chunk.cells.lend_run(at, count, body));
            if (does_take) chunk.cells.own_run(at, count);
        }
    }

    using cell_type_ = ::foundation::core::BoxCell<chunk_type, ChunkRing>;

    [[nodiscard]] static constexpr cell_index_ cell_of_(std::uint64_t position) noexcept {
        return cell_index_::mask(static_cast<std::size_t>(position));
    }

    // The chunk of a cell, and the store of a chunk into a cell.  The side that holds the cell
    // calls them, and it opens each stored chunk one time.
    [[nodiscard]] box_type open_(cell_index_ cell) noexcept {
        ::foundation::core::box_word_key<ChunkRing> const key{};
        return ::foundation::core::claim_box(cells_.load(cell).open(key), key);
    }
    void store_(cell_index_ cell, box_type&& chunk) noexcept {
        ::foundation::core::box_word_key<ChunkRing> const key{};
        cells_.store(cell, std::move(chunk).release_to_word(key).seal(key));
    }

    // The word of each side, on a line of its own.
    ::foundation::core::CacheLine<::foundation::core::Atomic<StreamCount, passed_writer_>> passed_{};
    ::foundation::core::CacheLine<::foundation::core::Atomic<StreamCount, returned_writer_>> returned_{};
    alignas(64)::foundation::core::RingCells<cell_type_, most_> cells_{};
    std::uint64_t const limit_;
    // The positions of the chunks in the cells, which the end of the writer stores for the end of
    // the ring.
    std::uint64_t first_in_a_cell_ = 0;
    std::uint64_t end_of_the_cells_ = 0;
};

}  // namespace fixy::concurrent
