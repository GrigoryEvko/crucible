#pragma once

// The envelope of the remote free of the allocator of the base, and the slot
// of the outbox that fills it (design 7.2).
//
//   Envelope           512 bytes of metadata: the link of the inbox of the
//                      owner, the key, the count, the link of the envelope
//                      to itself and to the next spare, and 61 addresses of
//                      blocks of one class of one owner heap
//   EnvelopeTableTag   the tag of the envelope table of the root, and its
//   EnvelopeBuilt,     tokens: the Built of an envelope, a link to one, and
//   EnvelopeLink,      the head of a spare list, a link with a tag
//   SpareHead          (foundation/alloc/Records.h, the envelope table)
//   EnvelopeKey        the owner heap and the class of an envelope, and none
//   OutboxSlot         an open envelope of the outbox of a freeing heap: the
//                      cursor and the end of its words, its key and its link
//   outbox_slot_of     the slot of (owner, class): (owner + class) & 63
//
// Envelope
//   A free of a block of another heap writes the address into the open
//   envelope of (owner, class) in the outbox of the freeing heap.  The
//   envelope never touches the freed block.  A full envelope goes to the
//   inbox of the owner (the IntrusiveMpscQueue of
//   foundation/core/IntrusiveMpscQueue.h), so 61 remote frees cost one
//   exchange.  The owner gives the blocks back to its bins or its bitmaps.
//   It keeps the empty envelope for its own posts while it holds fewer than
//   kKeptEnvelopes spares.  Else it pushes the envelope back to the inbox of
//   its origin with the key none and the count zero, and the origin keeps it
//   (the return).  So a thread that only frees the blocks of another thread
//   gets its envelopes back, and the envelopes of a process stay bounded by
//   the posts in flight.  A heap with no spare drains its own inbox before
//   it takes a fresh envelope of the table.  An envelope lives in
//   the envelope table of the root, so no block of a heap holds one, and a
//   write after a free cannot change an envelope.
//
//   The words of an envelope are raw words of the erased release, so the
//   owner gives them back with the checks of each block.  The top bit of the
//   key is the kind bit of the device design (kind 1: 31 pairs of an address
//   and a mark).  The host never sets it.
//
// Envelope table
//   The envelope table of the root is a record table of foundation/alloc/
//   RecordTable.h, and its claim builds each envelope with its link to
//   itself.  An open slot and a spare list name an envelope by a link, the
//   index plus one with none at zero, so a heap of zero bytes names none.
//   Only the view of the table turns the Built of a link into a Ref of the
//   envelope, so no word becomes an envelope that the table did not build.
//   A lease of an envelope gives its Built back through its link to itself.
//
// Outbox slot
//   The slot of (owner, class) is (owner + class) & 63, so a change of the
//   owner moves to another slot and posts no part-full envelope, as a slot of
//   the class alone would (design 6, PF3).  A slot is 32 bytes, so its index
//   is a shift.  The cursor and the end are addresses of the words of the
//   open envelope, which a free writes, and the link names the envelope for
//   its post.  A slot with the key none holds no envelope: each slot of a new
//   heap and of the sentinel, so the first remote free of a slot takes the
//   cold post.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, so
// foundation/alloc/HeapState.h can hold the outbox and the inbox.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Records.h>
#include <foundation/core/Array.h>
#include <foundation/core/IntrusiveMpscQueue.h>
#include <foundation/core/PowerOfTwo.h>
#include <foundation/core/Quantity.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The domain of the count of the slots of an outbox.
struct OutboxSlotsTag final {};

// A count of the slots of an outbox, a power of two, so the slot of a pair
// is one AND.
using OutboxSlots = core::PowerOfTwo<OutboxSlotsTag, std::uint32_t>;

// The domain of the words of an envelope: the addresses of the freed blocks.
struct EnvelopeWordTag final {};

// A count of the words of an envelope.
using EnvelopeWords = ::foundation::core::CountOf<EnvelopeWordTag, std::uint16_t>;

// The domain of the spare envelopes that a heap keeps.
struct SpareEnvelopeTag final {};

// A count of the spare envelopes of a heap.
using SpareEnvelopes = ::foundation::core::CountOf<SpareEnvelopeTag, std::uint32_t>;

// The words of an envelope, the slots of an outbox, and the spare envelopes
// that a heap keeps before it sends an empty envelope back to its origin.
inline constexpr EnvelopeWords kEnvelopeBlocks{std::uint16_t{61}};
inline constexpr OutboxSlots kOutboxSlots{std::uint32_t{64}};
inline constexpr SpareEnvelopes kKeptEnvelopes{std::uint32_t{16}};

// The owner heap and the class of an envelope: the owner entry in the bits
// 8 to 23 and the class in the bits 0 to 7.  The owner entry of a heap is not
// zero, so no key of an envelope is none.
enum class EnvelopeKey : std::uint32_t {
    none = 0,
};

[[nodiscard]] constexpr EnvelopeKey envelope_key_of(ChunkOwner owner, SizeClass size_class) noexcept {
    return EnvelopeKey{(std::uint32_t{static_cast<std::uint16_t>(owner)} << 8)
                       | std::uint32_t{static_cast<std::uint8_t>(size_class)}};
}

[[nodiscard]] constexpr ChunkOwner owner_of_key(EnvelopeKey key) noexcept {
    return ChunkOwner{static_cast<std::uint16_t>((static_cast<std::uint32_t>(key) >> 8) & 0xFFFFU)};
}

[[nodiscard]] constexpr SizeClass class_of_key(EnvelopeKey key) noexcept {
    return SizeClass{static_cast<std::uint8_t>(static_cast<std::uint32_t>(key) & 0xFFU)};
}

// The kind bit of a key: bit 31, which a device envelope of 31 pairs of an
// address and a mark sets.  No host post sets it.
inline constexpr std::uint32_t kEnvelopeKindBit = std::uint32_t{1} << 31;

// True when the key is a key of a host envelope with words: the kind bit is
// clear, and the class is a class of the heap.  A drain reads the words of
// an envelope only under this test, so a key with another class or kind
// never indexes a table of the classes.
[[nodiscard]] constexpr bool is_host_key(EnvelopeKey key) noexcept {
    return (static_cast<std::uint32_t>(key) & kEnvelopeKindBit) == 0 && is_size_class(class_of_key(key));
}

// The slot of the outbox of (owner, class) (the outbox slot).
[[nodiscard]] constexpr std::uint32_t outbox_slot_of(ChunkOwner owner, SizeClass size_class) noexcept {
    return kOutboxSlots.remainder(std::uint32_t{static_cast<std::uint16_t>(owner)}
                                  + std::uint32_t{static_cast<std::uint8_t>(size_class)});
}

struct Envelope;

// The tag of the envelope table of the root, and the tokens of its
// envelopes: the Built of an envelope, a link to one, and the head of a
// spare list, a link with a tag (foundation/alloc/Records.h, the envelope
// table).
struct EnvelopeTableTag final {};
using EnvelopeBuilt = Built<Envelope, EnvelopeTableTag>;
using EnvelopeLink = RecordLink<Envelope, EnvelopeTableTag>;
using SpareHead = TaggedLink<Envelope, EnvelopeTableTag>;
using EnvelopeView = RecordView<Envelope, EnvelopeTableTag>;

// One envelope (the envelope): a plain record, whose fields the cold bodies
// of src/foundation/alloc/Remote.cpp write.  The words lie at the end, so the
// end of the words is the end of the envelope.  The link does not copy, so an
// envelope does not copy either: it is in one queue or one outbox at a time.
struct alignas(64) Envelope final {
    // The link of the inbox of the owner.
    ::foundation::core::MpscLink<Envelope> link{};
    // The owner and the class of the words, or none for an empty envelope on
    // its way back to its origin.
    EnvelopeKey key{EnvelopeKey::none};
    // The words that the freeing heap wrote, from the first: at most
    // kEnvelopeBlocks.
    EnvelopeWords count{std::uint16_t{0}};
    // The owner entry of the heap that posted the envelope (the origin).
    ChunkOwner origin{ChunkOwner::none};
    // The link of the envelope to itself, which the claim of the table
    // writes, so a lease of the envelope gives its Built back (the envelope
    // table).
    EnvelopeLink self{};
    // The next spare envelope of the heap of a spare envelope, or none.
    EnvelopeLink next_spare{};
    // The addresses of the freed blocks.
    ::foundation::core::FixedArray<AddressWord, kEnvelopeBlocks.raw()> blocks{};
};

// The bytes from the start of an envelope to its first word.
inline constexpr std::size_t kEnvelopeHeaderBytes = 24;

// The lease of an envelope that is in no inbox (the nodes of
// foundation/core/IntrusiveMpscQueue.h): a post makes one from the Ref of the
// envelope of the link of its slot, a push to an inbox takes it, and a drain
// gives one for each envelope that it takes.
using EnvelopeLease = ::foundation::core::NodeLease<Envelope, &Envelope::link>;

// One slot of the outbox (the outbox slot): the cursor and the end of the
// words of the open envelope, its key, and its link, which the post reads.
struct OutboxSlot final {
    std::uint64_t cursor = 0;
    std::uint64_t end = 0;
    EnvelopeKey key{EnvelopeKey::none};
    std::uint32_t padding = 0;
    EnvelopeLink envelope{};
    std::uint32_t link_padding = 0;
};

}  // namespace foundation::alloc
