// The compile-time checks of fixy/concurrent/ChunkRing.h.

#include <fixy/concurrent/ChunkRing.h>

#include <fixy/os/Topology.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Array.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace fixy::concurrent::detail::chunk_ring_checks {

struct RingOwner final {};
constexpr ChunkBytes kChunk{std::size_t{64} << 10};
using Ring = ChunkRing<std::uint64_t, kChunk, MostChunks{64}, RingOwner>;
// Items of 128 bytes and of 8 KiB.
struct Wide final {
    ::foundation::core::FixedArray<std::uint64_t, 16> words{};
};
struct Large final {
    ::foundation::core::FixedArray<std::uint64_t, 1024> words{};
};

// The marks of the ring hold with no fact by hand of a part of it.
static_assert(::foundation::core::detail::synchronized_by_proof_check_v<Ring>);
static_assert(::foundation::transfer::Synchronized<Ring>);

// A chunk takes exactly the stated bytes when its items fill them, and its header has one line.
static_assert(sizeof(Ring::chunk_type) == static_cast<std::size_t>(kChunk));
static_assert(Ring::chunk_items == (static_cast<std::size_t>(kChunk) - chunk_header_bytes) / sizeof(std::uint64_t));
static_assert(sizeof(ChunkHeader) == 8);

// The ring has a line for the word of each side, the cells, and one line for its limit and its end.
static_assert(sizeof(Ring) == 64 + 64 + 64 * sizeof(std::uint64_t) + 64);

// A position goes to a thread with its holder, two threads do not share one, and nobody makes one
// or copies one.
template <class Position>
inline constexpr bool belongs_to_one_holder =
    ::foundation::transfer::Sendable<Position> && !::foundation::transfer::Shareable<Position>
    && std::is_nothrow_move_constructible_v<Position> && !std::is_copy_constructible_v<Position>
    && !std::is_move_assignable_v<Position> && !std::is_default_constructible_v<Position>;
static_assert(belongs_to_one_holder<Ring::WriterPosition> && belongs_to_one_holder<Ring::ReaderPosition>);

// Only the owner makes the proof of a side.
template <class Proof>
inline constexpr bool only_its_owner_makes =
    !std::is_default_constructible_v<Proof> && !std::is_copy_constructible_v<Proof> && !std::is_aggregate_v<Proof>;
static_assert(only_its_owner_makes<Ring::writer_proof> && only_its_owner_makes<Ring::reader_proof>);

// A View of a read has 4 KiB of items, or one item that is larger.
static_assert(Ring::run_items == 512);
static_assert(ChunkRing<Wide, kChunk, MostChunks{2}, RingOwner>::run_items == 32);
static_assert(ChunkRing<Large, kChunk, MostChunks{2}, RingOwner>::run_items == 1);

// The sizes of a ring: one item for each chunk at least, two chunks at least, and a power of two of
// cells.
static_assert(ChunkRingSizes<std::uint64_t, ChunkBytes{72}, MostChunks{2}>);
static_assert(!ChunkRingSizes<std::uint64_t, ChunkBytes{71}, MostChunks{2}>);
static_assert(!ChunkRingSizes<std::uint64_t, ChunkBytes{0}, MostChunks{2}>);
static_assert(!ChunkRingSizes<Wide, ChunkBytes{128}, MostChunks{2}>
              && ChunkRingSizes<Wide, ChunkBytes{192}, MostChunks{2}>);
static_assert(!ChunkRingSizes<std::uint64_t, kChunk, MostChunks{1}>);
static_assert(!ChunkRingSizes<std::uint64_t, kChunk, MostChunks{24}>);
static_assert(ChunkCount<MostChunks{8}>::check(1).is_none() && ChunkCount<MostChunks{8}>::check(9).is_none());

// An item holds no address.
struct Borrower final {
    ::foundation::core::View<int const> text{};
};
static_assert(ChunkItem<std::uint64_t> && !ChunkItem<Borrower> && !ChunkItem<::foundation::core::Box<int>>);

// Only two known and different groups are apart.
constexpr CachePlace kFirst{::fixy::topology::L3Slot{std::uint16_t{0}}};
constexpr CachePlace kSecond{::fixy::topology::L3Slot{std::uint16_t{1}}};
static_assert(kFirst.is_apart_from(kSecond) && kSecond.is_apart_from(kFirst) && !kFirst.is_apart_from(kFirst));
static_assert(!kFirst.is_apart_from(CachePlace{}) && !CachePlace{}.is_apart_from(kFirst));
static_assert(!CachePlace{}.is_apart_from(CachePlace{}));

// The facts of the ring as a part that holds chunks.  The places count a chunk in the hand of a side, and
// the writer can have each one in hand.
using ::foundation::core::ElementCount;
static_assert(::foundation::alloc::StatesPlaces<Ring>);
static_assert(Ring::place_facts()
              == ::foundation::alloc::PlaceFacts{.places = ElementCount{std::size_t{64}},
                                                 .order = ::foundation::alloc::EndOrder::first_in_first_out,
                                                 .held_by_starter = ElementCount{std::size_t{64}},
                                                 .held_by_ender = ElementCount{std::size_t{1}},
                                                 .in_hand = ::foundation::alloc::HandCount::in_places});

}  // namespace fixy::concurrent::detail::chunk_ring_checks
