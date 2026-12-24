#pragma once

// The envelope of the remote free of the allocator of the base, and the slot
// of the outbox that fills it (design 7.2).
//
//   envelope_words_of  the words that an envelope of a class takes before its
//                      post
//   Envelope           512 bytes of metadata: the link of the inbox of the
//                      owner, the key, the count, the link of the envelope
//                      to itself and to the next spare, and 61 addresses of
//                      blocks of one class of one owner heap
//   EnvelopeTableTag   the tag of the envelope table of the root, and its
//   EnvelopeBuilt,     tokens: the Built of an envelope, a link to one, and
//   EnvelopeLink,      the head of a spare list, a link with a tag
//   SpareHead          (foundation/alloc/Records.h, the envelope table)
//   EnvelopeKey        the owner heap and the class of an envelope, and none,
//                      over a PackedWord of four fields
//   envelope_key_of    the key of (owner, class), the one door to a key
//   OutboxSlot         an open envelope of the outbox of a freeing heap: the
//                      cursor and the end of its words, its key and its link
//   outbox_slot_of     the slot of (owner, class): (owner * 21 + class) & 63
//   EnvelopeBudget     the envelopes that one drain of an inbox takes at most:
//                      some of them, or all (the budget of a drain)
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
//   the posts in flight and by the envelopes that wait for a refill (the
//   waiting envelopes of foundation/alloc/HeapState.h).  A heap with no spare
//   takes the returned envelopes of its inbox, and then it gives one waiting
//   envelope home, before it takes a fresh one of the table.  An envelope lives in
//   the envelope table of the root, so no block of a heap holds one, and a
//   write after a free cannot change an envelope.
//
//   An envelope of a class above 1 KiB takes fewer words, so that they name at
//   most 64 KiB of slots (envelope_words_of).  A class above 32 KiB posts each
//   block at once.  An open envelope keeps its blocks from their owner until its
//   post.  So the 64 open envelopes of one thread keep at most 4 MiB, and with 61
//   words of each class they would keep up to 976 MiB.  The bound does not cover
//   an envelope that a thread posted: it waits in the inbox or in a list of its
//   owner, and the budget limits the bytes of each one and not their count.
//
//   The owner gives the words of an envelope back with the checks of each block.
//   The top bit of the key is the kind bit of the device design (kind 1: 31 pairs
//   of an address and a mark).  The host never sets it.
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
//   The slot of (owner, class) is (owner * 21 + class) & 63, so a change of the
//   owner moves to another slot and posts no part-full envelope, as a slot of
//   the class alone would (design 6, PF3).  Heaps get their numbers in order, so
//   threads that start together have neighbour owners.  The stride keeps the 20
//   waiting classes of two neighbours on slots of their own, and those of four
//   neighbours on 61 of the 64 slots.  With a stride of one, the class c + 1 of an
//   owner and the class c of the next one would share a slot, and a thread that
//   frees both in turns would post an envelope for each block.
//
//   A slot is 32 bytes, so its index is a shift.  The cursor and the end are
//   addresses of the words of the open envelope, which a free writes, and the
//   link names the envelope for its post.  A slot with the key none holds no
//   envelope: each slot of a new heap and of the sentinel, so the first remote
//   free of a slot takes the cold post.
//
// Full table
//   The table has a fixed count of envelopes, and an owner that sleeps gives
//   none back.  A release has no way to give an error.  So a remote free that
//   finds no envelope puts the block itself onto the list of its owner
//   (foundation/alloc/ReturnedBlocks.h).  That way costs one swap for each block
//   and takes no memory.
//
// Few words in an envelope
//   A post sends an envelope with the words that it has.  A thread that frees the
//   blocks of more than 64 owners in turns finds another key in the slot each time,
//   and each envelope then carries one word: 512 bytes for one block.  An owner that
//   sleeps keeps all of them.  So a heap takes its first kFreeClaims envelopes with
//   no condition.  After them it keeps an envelope with fewer than kFewWords words,
//   and its blocks go onto the list of their owner as one run, with one swap for the
//   run.  Then the envelopes in flight take at most kFreeClaims for each heap and 32
//   bytes for each block.  An envelope that is full for its class always goes.  When
//   its class gives it fewer than kFewWords words, each block is larger than 4 KiB.
//
//   A run writes the first 8 bytes of each of its blocks: the link to the block
//   before it.  It writes no other byte.  The owner checks each block of a run before
//   it reads the link in it, so these places find a second release of a block:
//     - in one run, the post reads each link again and finds one that is not its own
//     - in two runs, or in a run and an envelope that both go home, the owner finds
//       the slot free at the second one (give_back_words_)
//     - in a run and an envelope whose words fill a bin, only a flush of that bin
//       can find it, as for two envelopes (the waiting envelopes of
//       foundation/alloc/HeapState.h)
//     - after the heap gave the block out again, nothing finds it, as for an
//       envelope.  The link then lands in the block of its next owner.
//
// Budget of a drain
//   Many envelopes can wait for an owner that slept.  A slow path of a running
//   thread takes at most kSlowPathEnvelopes of them, and the next slow path goes
//   on.  The drain of a tick runs in slices (the ticks of
//   foundation/alloc/HeapState.h).  The flush of all bins, the end of a thread and
//   the claim of an orphan take all.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, so
// foundation/alloc/HeapState.h can hold the outbox and the inbox.

#include <foundation/ByteSeal.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Records.h>
#include <foundation/core/Array.h>
#include <foundation/core/Convert.h>
#include <foundation/core/IntrusiveMpscQueue.h>
#include <foundation/core/PackedWord.h>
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

// The domain of the fresh envelopes that a heap takes from the table.
struct ClaimedEnvelopeTag final {};

// A count of the fresh envelopes of a heap.
using ClaimedEnvelopes = ::foundation::core::CountOf<ClaimedEnvelopeTag, std::uint32_t>;

// The fresh envelopes that a heap takes before it saves them, and the words that an
// envelope then needs for its post (few words in an envelope).  512 envelopes are
// 256 KiB for each heap, so 224 heaps take at most 56 MiB of them.
inline constexpr ClaimedEnvelopes kFreeClaims{std::uint32_t{512}};
inline constexpr EnvelopeWords kFewWords{std::uint16_t{16}};

// The domain of the envelopes that a drain takes.
struct DrainedEnvelopeTag final {};

// A count of the envelopes that a drain takes.
using DrainedEnvelopes = ::foundation::core::CountOf<DrainedEnvelopeTag, std::uint32_t>;

// The envelopes that one slow path of a running thread takes (the budget of a
// drain).  A refill gives at most 64 blocks, and an envelope can carry one word.  So
// with 128 envelopes the next refills find their blocks in the lists of their
// classes, and an inbox gets shorter also when each envelope carries one word.
inline constexpr DrainedEnvelopes kSlowPathEnvelopes{std::uint32_t{128}};

// The envelopes that one drain takes at most: some, or all (the budget of a
// drain).
class EnvelopeBudget final {
public:
    // At most count envelopes, for a slow path of a running thread.
    constexpr explicit EnvelopeBudget(DrainedEnvelopes count) noexcept : left_{count.raw()} {}
    // Each envelope that is there.  No inbox holds 2^64 of them.
    [[nodiscard]] static constexpr EnvelopeBudget all() noexcept { return EnvelopeBudget{~std::uint64_t{0}}; }

    // Counts one more envelope, or gives false when the budget is spent.
    // Complexity: O(1).
    [[nodiscard]] constexpr bool try_spend() noexcept {
        if (left_ == 0) return false;
        --left_;
        return true;
    }

private:
    constexpr explicit EnvelopeBudget(std::uint64_t left) noexcept : left_{left} {}

    std::uint64_t left_ = 0;
};

// The bytes of the slots that the words of one envelope name at most, for a class
// whose slot is no larger (the envelope).  This one line chooses between memory
// and tail, because fewer words mean more posts.  With 16 KiB, larson at 192
// threads holds 25 MiB less of 248 MiB at its peak.  The p99.9 of one op then
// rises by 8 to 18 percent at 2 to 8 threads (bench_alloc_scaling).
inline constexpr std::size_t kEnvelopeSlotBytes = std::size_t{64} << 10;

// The words that an envelope of the class takes before its post: the slots of
// kEnvelopeSlotBytes, at least one and at most kEnvelopeBlocks.  Complexity:
// O(1), one division.
[[nodiscard]] constexpr EnvelopeWords envelope_words_of(SizeClass size_class) noexcept {
    std::size_t const words = kEnvelopeSlotBytes / slot_bytes(size_class).raw();
    if (words == 0) return EnvelopeWords{std::uint16_t{1}};
    if (words >= kEnvelopeBlocks.raw()) return kEnvelopeBlocks;
    return EnvelopeWords{::foundation::core::wrapping_narrow<std::uint16_t>(words)};
}

// The fields of the word of a key: the class in the bits 0 to 7, the owner
// entry in the bits 8 to 23, seven bits that no key sets, and the kind bit
// 31, which a device envelope of 31 pairs of an address and a mark sets.
struct EnvelopeClassField final {};
struct EnvelopeOwnerField final {};
struct EnvelopeUnusedField final {};
struct EnvelopeKindField final {};
using EnvelopeKeyWord =
    core::PackedWord<std::uint32_t, core::BitField<EnvelopeClassField, 8>, core::BitField<EnvelopeOwnerField, 16>,
                     core::BitField<EnvelopeUnusedField, 7>, core::BitField<EnvelopeKindField, 1>>;

// The owner heap and the class of an envelope, or none: the word of zero
// bits, the key of a value-initialized envelope or slot.  Only
// envelope_key_of builds a key that is not none, and no door builds a key
// from a number, so no code forges the key of another owner or class.  The
// owner entry of a heap is not zero, so no key of a heap is none.  No host
// post sets the kind bit.
class EnvelopeKey final {
public:
    // The key none.
    constexpr EnvelopeKey() noexcept = default;

    // True when the key names no owner and no class.
    [[nodiscard]] constexpr bool is_none() const noexcept { return word_.bits() == 0; }

    [[nodiscard]] friend constexpr bool operator==(EnvelopeKey left, EnvelopeKey right) noexcept {
        return left.word_ == right.word_;
    }

    // The owner entry of the key.
    [[nodiscard]] constexpr ChunkOwner owner() const noexcept {
        return ChunkOwner{word_.template get<EnvelopeOwnerField>()};
    }

    // The class of the key, or none for a byte outside 1 to 64, such as the
    // byte of the key none: the decode of the class field.
    [[nodiscard]] constexpr ::foundation::core::Option<SizeClass> size_class() const noexcept {
        return SizeClass::check(word_.template get<EnvelopeClassField>());
    }

    // True when the kind bit of a device envelope is set.
    [[nodiscard]] constexpr bool is_device_kind() const noexcept {
        return word_.template get<EnvelopeKindField>() != 0;
    }

private:
    friend constexpr EnvelopeKey envelope_key_of(ChunkOwner owner, SizeClass size_class) noexcept;

    constexpr explicit EnvelopeKey(EnvelopeKeyWord word) noexcept : word_{word} {}

    EnvelopeKeyWord word_{};
    // The seal refuses std::bit_cast and a lifetime start over bytes, so no
    // byte route builds a key that envelope_key_of did not make.
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The key of (owner, class).  Each field takes its value whole: the owner
// entry is 16 bits and the class 8 bits, so the type proves the fit.
[[nodiscard]] constexpr EnvelopeKey envelope_key_of(ChunkOwner owner, SizeClass size_class) noexcept {
    return EnvelopeKey{EnvelopeKeyWord{}
                           .with_fitting<EnvelopeClassField>(size_class.number)
                           .with_fitting<EnvelopeOwnerField>(static_cast<std::uint16_t>(owner))};
}

[[nodiscard]] constexpr ChunkOwner owner_of_key(EnvelopeKey key) noexcept { return key.owner(); }

[[nodiscard]] constexpr ::foundation::core::Option<SizeClass> class_of_key(EnvelopeKey key) noexcept {
    return key.size_class();
}

// True when the key is a key of a host envelope with words: the kind bit is
// clear, and the class field decodes to a class of the heap.  A drain reads
// the words of an envelope only under this test, so a key with another class
// or kind never indexes a table of the classes.
[[nodiscard]] constexpr bool is_host_key(EnvelopeKey key) noexcept {
    return !key.is_device_kind() && class_of_key(key).is_some();
}

// The slots from the keys of one owner to the keys of the next one (the outbox
// slot).
inline constexpr std::uint32_t kOutboxOwnerStride = 21;

// The slot of the outbox of (owner, class) (the outbox slot).
[[nodiscard]] constexpr std::uint32_t outbox_slot_of(ChunkOwner owner, SizeClass size_class) noexcept {
    return kOutboxSlots.remainder(std::uint32_t{static_cast<std::uint16_t>(owner)} * kOutboxOwnerStride
                                  + std::uint32_t{size_class.number});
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
    EnvelopeKey key{};
    // The words that the freeing heap wrote, from the first: at most
    // kEnvelopeBlocks.
    EnvelopeWords count{std::uint16_t{0}};
    // The owner entry of the heap that posted the envelope (the origin).
    ChunkOwner origin{ChunkOwner::none};
    // The link of the envelope to itself, which the claim of the table
    // writes, so a lease of the envelope gives its Built back (the envelope
    // table).
    EnvelopeLink self{};
    // The next envelope of the list that holds this one, or none: the spare list
    // of its heap, or the list of its class in the heap of its words.
    EnvelopeLink next_listed{};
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
    EnvelopeKey key{};
    std::uint32_t padding = 0;
    EnvelopeLink envelope{};
    std::uint32_t link_padding = 0;
};

}  // namespace foundation::alloc
