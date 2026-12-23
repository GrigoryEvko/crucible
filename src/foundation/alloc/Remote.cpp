// The cold bodies of the remote free of a heap of the allocator of the base
// (the remote free of foundation/alloc/HeapState.h): the post of an open
// envelope, the open of a fresh one, the post of each open envelope of the
// outbox, and the drain of the inbox.  The take of a fresh envelope and the
// address of the heap of an owner are doors of the root in
// src/foundation/alloc/Root.cpp.  This file holds no variable.
//
// Post
//   The cold post sends the open envelope of a slot to the inbox of its
//   owner: it writes the count, the key and the origin, and pushes the
//   envelope with one exchange and one release store
//   (foundation/core/IntrusiveMpscQueue.h).  Then it opens an envelope of
//   the new key: a spare envelope of this heap, else a spare that the drain
//   of its own inbox gives back, else a fresh one of the envelope table, and
//   writes the block into it.
//   An envelope of a class of the large runs posts at once, with its one
//   block of 64 KiB or more.  A full envelope of such blocks would hold up to
//   122 MiB back from its owner, and the cost of a post is small beside the
//   use of such a block.
//
// Drain
//   The owner takes each linked envelope of its inbox.  At a refill, the
//   words of an envelope of the class of the refill go into the empty bin of
//   that class, from its end down, and the bin gets the erased mark, because
//   each word is a raw word of an ambient free.  Each other word goes back to
//   its slab with the checks of each block, so a word that came to the wrong
//   heap, a word inside a slot and a second release each end the process.
//   The words of a full envelope lie on eight lines that the core of the
//   producer wrote.  So the drain asks for each line of words before it reads
//   the first word, and the lines come at the same time and not one by one.
//   The drain stops at a missing link and returns, so it never waits for a
//   producer.  An empty envelope becomes a spare of this heap while the heap
//   holds fewer than kKeptEnvelopes spares.  Else it goes back to the inbox
//   of its origin with the key none and no word, and the origin keeps it
//   (the return of foundation/alloc/Envelope.h).  A returned envelope never
//   goes back again.

#include <foundation/alloc/HeapState.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Envelope.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/IntrusiveMpscQueue.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Report.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace foundation::alloc {

namespace {

// The words of an envelope on one cache line, and the words on its first line,
// after the header.
constexpr std::size_t kLineWords = 64 / sizeof(AddressWord);
constexpr std::size_t kFirstLineWords = (64 - kEnvelopeHeaderBytes) / sizeof(AddressWord);

// The fatal text of a remote free of a block whose chunk names no heap.
[[noreturn]] CRUCIBLE_COLD void die_no_owner(AddressWord block, ChunkOwner owner) noexcept {
    core::fatal("foundation: a release gave the address {} to the ambient free, and its chunk has the entry {}, which "
                "names no heap.  A block goes home only to the heap of its chunk",
                static_cast<std::uint64_t>(block), std::uint32_t{static_cast<std::uint16_t>(owner)});
}

// The fatal text of an ambient free of an address outside the window of the
// heap, such as an address of the C library, of a stack or of a page owner.
[[noreturn]] CRUCIBLE_COLD void die_outside_window(AddressWord block, ChunkOwner heap) noexcept {
    core::fatal("foundation: a release gave the address {} to the ambient free of the heap {}, and the address is "
                "outside the window of the heap.  Only a block of the allocator goes back through a release",
                static_cast<std::uint64_t>(block), std::uint32_t{static_cast<std::uint16_t>(heap)});
}

// The address of the first word of the envelope, as a number: the cursor of a
// slot starts there, and a free writes each word through it.  No word turns
// back into an envelope: the post reaches the envelope through the link of
// its slot.
[[nodiscard]] std::uint64_t first_word_of(Envelope const& envelope) noexcept {
    return __builtin_bit_cast(std::uint64_t, &envelope.blocks);
}

}  // namespace

namespace detail {

// The cold bodies of the remote free that read the private fields of a
// HeapState.  foundation/alloc/HeapState.h declares the door, and HeapState
// befriends it.
struct RemoteDoor {
    // Pushes the envelope to the inbox of the heap of the entry.  The door of
    // the root reaches only the HeapInbox of the heap, and no other field of
    // the owner.  Complexity: O(1), one exchange.
    static void push_to(ChunkOwner owner, EnvelopeLease envelope) noexcept {
        push_to_inbox_(owner, static_cast<EnvelopeLease&&>(envelope));
    }

    // True when the outbox of the heap holds an open envelope: one load.
    [[nodiscard]] static bool has_open_envelope(HeapState const& heap) noexcept { return heap.open_envelopes_ != 0; }

    // Posts the open envelope of the slot of the heap to the inbox of its
    // owner, and leaves the slot with no envelope.  The heap counts one open
    // envelope less.  Complexity: O(1), one exchange.
    static void post_slot(HeapState& heap, OutboxSlot& slot) noexcept {
        CRUCIBLE_FATAL_INVARIANT(heap.open_envelopes_ != 0);
        --heap.open_envelopes_;
        EnvelopeBuilt const built = slot.envelope.built().expect("an open slot links its envelope");
        Envelope& opened = *envelope_view_().at(built);
        // The envelope of an open slot is in no inbox, and the slot is its
        // one name, so the post makes its lease.
        EnvelopeLease envelope = core::mint_node_lease<Envelope, &Envelope::link>(core::detail::NodeLeaseKey{}, opened);
        std::uint64_t const first = first_word_of(opened);
        envelope->count = EnvelopeWords{core::narrow<std::uint16_t>((slot.cursor - first) / sizeof(AddressWord))
                                            .expect("an envelope holds at most kEnvelopeBlocks words")};
        envelope->key = slot.key;
        envelope->origin = heap.self_;
        ChunkOwner const owner = owner_of_key(slot.key);
        slot = OutboxSlot{};
        if (is_sealed_heap_(owner)) [[unlikely]] {
            // A repair after a fork sealed the owner, so no drain takes the
            // envelope: its blocks are dropped and counted, and the envelope
            // stays a spare of this heap.
            count_dropped_blocks_(envelope->count);
            keep_spare(heap, static_cast<EnvelopeLease&&>(envelope));
            return;
        }
        push_to(owner, static_cast<EnvelopeLease&&>(envelope));
    }

    // A spare envelope of the heap, else a spare that a drain of its inbox
    // gives back, else a fresh one of the envelope table.  Complexity: O(1)
    // with a spare, else the drain of the inbox.
    [[nodiscard]] static EnvelopeBuilt take_spare(HeapState& heap) noexcept {
        if (heap.spare_head_.link().is_none()) static_cast<void>(heap.drain_linked_inbox_(core::none));
        SpareHead const head = heap.spare_head_;
        core::Option<EnvelopeBuilt> top = head.link().built();
        if (top.is_none()) return claim_envelope_();
        EnvelopeBuilt const spare = std::move(top).expect("the test above found a spare");
        heap.spare_head_ = head.moved_to(envelope_view_().at(spare)->next_spare);
        heap.spare_count_ = core::checked_sub(heap.spare_count_, SpareEnvelopes{std::uint32_t{1}})
                                .expect("a heap counts each spare envelope that it holds");
        return spare;
    }

    // Keeps the empty envelope as a spare of the heap.  The list of the spares
    // names the envelope by its link from then on, so the lease ends.
    static void keep_spare(HeapState& heap, EnvelopeLease envelope) noexcept {
        envelope->key = EnvelopeKey{};
        envelope->count = EnvelopeWords{std::uint16_t{0}};
        EnvelopeBuilt const built = envelope->self.built().expect("the table links each envelope to itself");
        envelope->next_spare = heap.spare_head_.link();
        heap.spare_head_ = heap.spare_head_.moved_to(EnvelopeLink{built});
        heap.spare_count_ = core::checked_add(heap.spare_count_, SpareEnvelopes{std::uint32_t{1}})
                                .expect("the envelope table holds fewer envelopes than a count of 32 bits");
        static_cast<EnvelopeLease&&>(envelope).end("the spare list of the heap names the envelope by its link");
    }

    // Keeps the drained envelope as a spare of the heap while the heap holds
    // fewer than kKeptEnvelopes spares, else sends it back to its origin
    // with the key none and no word (the return).  An origin that a repair
    // after a fork sealed takes no return, so the heap keeps the envelope.
    static void keep_or_return(HeapState& heap, EnvelopeLease envelope) noexcept {
        if (heap.spare_count_ < kKeptEnvelopes || envelope->origin == heap.self_ || is_sealed_heap_(envelope->origin)) {
            keep_spare(heap, static_cast<EnvelopeLease&&>(envelope));
            return;
        }
        envelope->key = EnvelopeKey{};
        envelope->count = EnvelopeWords{std::uint16_t{0}};
        ChunkOwner const origin = envelope->origin;
        push_to(origin, static_cast<EnvelopeLease&&>(envelope));
    }
};

}  // namespace detail

void HeapState::post_and_open_(SizeClass size_class, AddressWord block) noexcept {
    if (is_sentinel(*this)) {
        detail::claim_calling_heap_().release_any(size_class, block);
        return;
    }
    // A child of a fork with no hook repairs before its first post, so the
    // post knows the sealed heaps.
    detail::repair_after_fork_();
    count_slow_path_(core::none);
    if (static_cast<std::uint64_t>(block) - static_cast<std::uint64_t>(window_base_) >= window_bytes_) {
        die_outside_window(block, self_);
    }
    ChunkOwner const owner = chunk_map_.owner_of(block);
    if (heap_of(owner).is_none()) die_no_owner(block, owner);
    OutboxSlot& slot = outbox_[outbox_slot_of(owner, size_class)];
    if (!slot.key.is_none()) detail::RemoteDoor::post_slot(*this, slot);
    EnvelopeBuilt const fresh = detail::RemoteDoor::take_spare(*this);
    Envelope& opened = *detail::envelope_view_().at(fresh);
    opened.blocks.set(core::index<0>(), block);
    std::uint64_t const first = first_word_of(opened);
    slot.cursor = first + sizeof(AddressWord);
    slot.end = first + std::uint64_t{kEnvelopeBlocks.raw()} * sizeof(AddressWord);
    slot.key = envelope_key_of(owner, size_class);
    slot.envelope = EnvelopeLink{fresh};
    ++open_envelopes_;
    if (is_large_class(size_class)) detail::RemoteDoor::post_slot(*this, slot);
}

void HeapState::flush_outbox() noexcept {
    if (is_sentinel(*this)) return;
    detail::repair_after_fork_();
    for (OutboxSlot& slot : outbox_) {
        if (!slot.key.is_none()) detail::RemoteDoor::post_slot(*this, slot);
    }
    CRUCIBLE_FATAL_INVARIANT(open_envelopes_ == 0);
}

void HeapState::tick_(core::Option<SizeClass> active) noexcept {
    // The tick posts first, so the drain can keep the spares that the posts
    // need next.
    if (open_envelopes_ != 0) flush_outbox();
    static_cast<void>(drain_linked_inbox_(core::none));
    shrink_idle_bins_();
    active_classes_.clear();
    note_active_(active);
}

OutboxFlushed detail::flush_calling_outbox_() noexcept {
    HeapState& heap = current_heap();
    if (detail::RemoteDoor::has_open_envelope(heap)) [[unlikely]] {
        heap.flush_outbox();
    }
    return OutboxFlushed{};
}

void HeapState::give_back_envelope_(EnvelopeLease lease, core::Option<SizeClass> wanted, std::size_t& filled) noexcept {
    // An envelope that came back from the owner of its words holds none.
    if (lease->key.is_none()) {
        detail::RemoteDoor::keep_spare(*this, static_cast<EnvelopeLease&&>(lease));
        return;
    }
    Envelope& envelope = *lease;
    // Each envelope with words is a host envelope of a class of the heap with
    // at most kEnvelopeBlocks words, so its class indexes the tables of the
    // classes and its count stays in its words.
    CRUCIBLE_FATAL_INVARIANT(is_host_key(envelope.key) && envelope.count <= kEnvelopeBlocks);
    SizeClass const size_class = class_of_key(envelope.key).expect("the key of a host envelope names a class");
    std::size_t const count = envelope.count.raw();
    auto* const words =
        __builtin_bit_cast(AddressWord*, __builtin_bit_cast(std::uint64_t, &envelope) + kEnvelopeHeaderBytes);
    // The first line came with the key.  Each other line that holds a word
    // takes one prefetch.
    for (std::size_t index = kFirstLineWords; index < count; index += kLineWords) {
        core::prefetch<core::PrefetchAccess::read, 3>(words[index]);
    }
    std::size_t put = 0;
    if (wanted == core::Option<SizeClass>::some(size_class)) {
        // The bin of the class is empty, and its words fill from its end down
        // to the half of the bin, as a refill does, so the next releases find
        // room.
        Bin const& bin = bins_[size_class.row().raw()];
        std::size_t const room =
            (bin.empty_end - (bin.full_limit - detail::BinHead::mark_mask)) / sizeof(AddressWord) / 2 - filled;
        put = count < room ? count : room;
        for (std::size_t index = 0; index < put; ++index) {
            std::uint64_t const word = bin.empty_end - (filled + index + 1) * sizeof(AddressWord);
            *__builtin_bit_cast(AddressWord*, word) = words[count - 1 - index];
        }
        filled += put;
    }
    if (count != put) {
        give_back_marked_(detail::BlockChecks::each_block, size_class, words, core::ElementCount{count - put});
    }
    detail::RemoteDoor::keep_or_return(*this, static_cast<EnvelopeLease&&>(lease));
}

core::ElementCount HeapState::drain_inbox_(core::Option<SizeClass> wanted) noexcept {
    std::size_t filled = 0;
    HeapInboxConsumer consumer{};
    bool is_taken = true;
    while (is_taken) {
        is_taken = inbox_.queue_.take(consumer).match(
            [this, wanted, &filled](EnvelopeLease lease) noexcept {
                give_back_envelope_(static_cast<EnvelopeLease&&>(lease), wanted, filled);
                return true;
            },
            [](core::MpscMiss /*miss*/) noexcept { return false; });
    }
    return core::ElementCount{filled};
}

void HeapState::reset_inbox_after_fork_() noexcept {
    std::size_t filled = 0;
    HeapInboxConsumer consumer{};
    core::MpscMiss miss = core::MpscMiss::empty;
    bool is_taken = true;
    while (is_taken) {
        is_taken = inbox_.queue_.take(consumer).match(
            [this, &filled](EnvelopeLease lease) noexcept {
                give_back_envelope_(static_cast<EnvelopeLease&&>(lease), core::none, filled);
                return true;
            },
            [&miss](core::MpscMiss seen) noexcept {
                miss = seen;
                return false;
            });
    }
    if (miss != core::MpscMiss::link_missing) return;
    // No producer of the child stores the missing link, so the inbox gives
    // its two named ends back and starts empty.
    inbox_.queue_.abandon_after_fork(consumer, [this, &filled](EnvelopeLease lease) noexcept {
        give_back_envelope_(static_cast<EnvelopeLease&&>(lease), core::none, filled);
    });
}

}  // namespace foundation::alloc
