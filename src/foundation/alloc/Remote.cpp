// The cold bodies of the remote free of a heap of the allocator of the base
// (the remote free of foundation/alloc/HeapState.h): the post of an open
// envelope, the open of a fresh one, the post of each open envelope of the
// outbox, the sort of the inbox, and the words of the envelopes that a heap
// took from it.  The take of a fresh envelope and the
// address of the heap of an owner are doors of the root in
// src/foundation/alloc/Root.cpp.  This file holds no variable.
//
// Post
//   The cold post sends the open envelope of a slot to the inbox of its
//   owner: it writes the count, the key and the origin, and pushes the
//   envelope with one exchange and one release store
//   (foundation/core/IntrusiveMpscQueue.h).  Then it opens an envelope of
//   the new key: a spare envelope of this heap, else a returned one of its
//   own inbox, else a waiting one after its words went home, else a fresh one
//   of the envelope table, and writes the block into it.  When the table has
//   none, the block goes onto the list of its owner
//   (foundation/alloc/ReturnedBlocks.h).  A heap that took many fresh envelopes
//   keeps an envelope with few words, and its blocks go onto that list as one run
//   (few words in an envelope of foundation/alloc/Envelope.h).
//   A thread that can get no heap has no outbox, and each block that it releases
//   goes onto the list of its owner too.
//   An envelope of a class whose words are one block (envelope_words_of of
//   foundation/alloc/Envelope.h) posts at once: a class above 32 KiB.  The cost
//   of a post is small beside the use of such a block.
//
// Sort
//   The owner takes each linked envelope of its inbox at a refill and at a
//   flush, and reads its first line.  The first envelope of the class of the
//   refill fills the empty bin.  Each other envelope of a waiting class goes to
//   the front of the list of its class (the waiting envelopes of
//   foundation/alloc/HeapState.h), and the words of each envelope of a larger
//   class go home.  The sort stops at a missing link and returns, so it never
//   waits for a producer.  It also stops at the end of its budget (the budget of a
//   drain of foundation/alloc/Envelope.h), and a later slow path goes on.  A
//   refill whose list holds an envelope takes from the list and leaves the inbox
//   for a later slow path.
//
// Words of an envelope
//   The words that fill the empty bin of a refill go into it from its end down.
//   A word that goes home goes back to its slab with the checks of each block,
//   so a word that came to the wrong heap, a word inside a slot and a second
//   release each end the process.
//   The words of a full envelope lie on eight lines that the core of the
//   producer wrote.  So the owner asks for each line of words before it reads
//   the first word, and the lines come at the same time and not one by one.
//   An empty envelope becomes a spare of this heap while the heap holds fewer
//   than kKeptEnvelopes spares.  Else it goes back to the inbox of its origin
//   with the key none and no word, and the origin keeps it (the return of
//   foundation/alloc/Envelope.h).  A returned envelope never goes back again.

#include <foundation/alloc/HeapState.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Envelope.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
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

// The fatal text of a run of freed blocks whose links do not name its blocks.
[[noreturn]] CRUCIBLE_COLD void die_broken_run(AddressWord block, SizeClass size_class) noexcept {
    core::fatal("foundation: the link of the freed block at {} of the class {} does not name the block before it.  A "
                "second release of a block of the same envelope, a double free, or a write after a release changed it",
                static_cast<std::uint64_t>(block), std::uint32_t{size_class.number});
}

// Writes the link to the block before it into a freed block.
void write_link(AddressWord block, ReturnedBlock before) noexcept {
    *__builtin_bit_cast(BlockLink*, block) = BlockLink{before};
}

// The address of the first word of the envelope, as a number: the cursor of a
// slot starts there, and a free writes each word through it.  No word turns
// back into an envelope: the post reaches the envelope through the link of
// its slot.
[[nodiscard]] std::uint64_t first_word_of(Envelope const& envelope) noexcept {
    return __builtin_bit_cast(std::uint64_t, &envelope.blocks);
}

// The words of an envelope that a heap took, with one prefetch for each line
// after the first one that holds a word.  The first line came with the key.
[[nodiscard]] AddressWord* fetch_words_of(Envelope const& envelope, std::size_t count) noexcept {
    auto* const words = __builtin_bit_cast(AddressWord*, first_word_of(envelope));
    for (std::size_t index = kFirstLineWords; index < count; index += kLineWords) {
        core::prefetch<core::PrefetchAccess::read, 3>(words[index]);
    }
    return words;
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
    [[nodiscard]] static bool has_open_envelope(HeapState const& heap) noexcept {
        return heap.front_.open_envelopes_ != 0;
    }

    // The look of a heap at a task boundary (the page steps of
    // foundation/alloc/HeapState.h).  A boundary counts no slow path, so it runs the
    // slice of the look itself.  The thread can sleep after the boundary, so it also runs a
    // slice while a box has no answer: a box that came back goes to the purger again.  The
    // sentinel heap has no source and no page.  Complexity: one pass of the gate and two compares,
    // and after a flip or beside an open box one slice.
    static void look_at_boundary(HeapState& heap) noexcept {
        if (is_sentinel(heap)) return;
        bool const has_flip = heap.has_news_();
        heap.run_slow_path_([&heap, has_flip]() noexcept {
            if (has_flip || heap.has_open_box_()) [[unlikely]] {
                heap.run_page_slice_(heap.pace_);
            }
        });
    }

    // Posts the open envelope of the slot of the heap to the inbox of its
    // owner, and leaves the slot with no envelope.  The heap counts one open
    // envelope less.  Complexity: O(1), one exchange.
    static void post_slot(HeapState& heap, OutboxSlot& slot) noexcept {
        CRUCIBLE_FATAL_INVARIANT(heap.front_.open_envelopes_ != 0);
        --heap.front_.open_envelopes_;
        EnvelopeBuilt const built = slot.envelope.built().expect("an open slot links its envelope");
        Envelope& opened = *envelope_view_().at(built);
        // The envelope of an open slot is in no inbox, and the slot is its
        // one name, so the post makes its lease.
        EnvelopeLease envelope = core::mint_node_lease<Envelope, &Envelope::link>(core::detail::NodeLeaseKey{}, opened);
        std::uint64_t const first = first_word_of(opened);
        envelope->count = EnvelopeWords{core::narrow<std::uint16_t>((slot.cursor - first) / sizeof(AddressWord))
                                            .expect("an envelope holds at most kEnvelopeBlocks words")};
        envelope->key = slot.key;
        envelope->origin = heap.self();
        ChunkOwner const owner = owner_of_key(slot.key);
        slot = OutboxSlot{};
        GiveRoute const route = route_of_give_(owner);
        if (route != GiveRoute::inbox) [[unlikely]] {
            // A repair after a fork sealed the owner, so no drain takes the
            // envelope, and it stays a spare of this heap.  Its blocks go onto the
            // list of a heap whose thread can live, or they are dropped and
            // counted.
            if (route == GiveRoute::returned_blocks) {
                push_run(owner, checked_class_of(*envelope), *envelope);
            } else {
                count_dropped_blocks_(envelope->count);
            }
            keep_spare(heap, static_cast<EnvelopeLease&&>(envelope));
            return;
        }
        if (heap.claimed_count_ >= kFreeClaims) [[unlikely]] {
            SizeClass const size_class = checked_class_of(*envelope);
            if (envelope->count < kFewWords && envelope->count < envelope_words_of(size_class)) {
                push_run(owner, size_class, *envelope);
                keep_spare(heap, static_cast<EnvelopeLease&&>(envelope));
                return;
            }
        }
        push_to(owner, static_cast<EnvelopeLease&&>(envelope));
    }

    // Pushes the blocks of an envelope with few words to the inbox of their owner as
    // one run (few words in an envelope of foundation/alloc/Envelope.h).  Each block
    // links the one before it, and the push links the oldest one.  A block that is in
    // the envelope two times gets two links, so one of the places then reads a link
    // that is not its own, and the process ends.  Complexity: O(n) for n blocks, and
    // the push of foundation/alloc/ReturnedBlocks.h.
    [[gnu::cold, gnu::noinline]] static void push_run(ChunkOwner owner, SizeClass size_class,
                                                      Envelope const& envelope) noexcept {
        std::size_t const count = envelope.count.raw();
        CRUCIBLE_FATAL_INVARIANT(count != 0);
        AddressWord const* const words = fetch_words_of(envelope, count);
        write_link(words[0], ReturnedBlock{});
        for (std::size_t index = 1; index < count; ++index)
            write_link(words[index], ReturnedBlock{words[index - 1], size_class});
        ReturnedBlock before{};
        for (std::size_t index = 0; index < count; ++index) {
            if (__builtin_bit_cast(BlockLink const*, words[index])->block_before() != before) [[unlikely]] {
                die_broken_run(words[index], size_class);
            }
            before = ReturnedBlock{words[index], size_class};
        }
        push_run_to_inbox_(owner, before, words[0]);
    }

    // Pushes one freed block with no envelope to the inbox of its owner (the full
    // table of foundation/alloc/Envelope.h).  A block of a heap whose thread is not
    // in this process is dropped and counted, as in post_slot.  Complexity: as
    // the push of foundation/alloc/ReturnedBlocks.h.
    static void push_block(ChunkOwner owner, SizeClass size_class, AddressWord block) noexcept {
        if (route_of_give_(owner) == GiveRoute::nowhere) [[unlikely]] {
            count_dropped_blocks_(EnvelopeWords{std::uint16_t{1}});
            return;
        }
        push_run_to_inbox_(owner, ReturnedBlock{block, size_class}, block);
    }

    // The release of a block by a thread that has its heap now.
    static void release_on_calling_heap(SizeClass size_class, AddressWord block) noexcept {
        HeapState::release_any(current_front(), size_class, block);
    }

    // The release of a block by a thread that can get no heap (release_with_a_claim_
    // of foundation/alloc/HeapState.h).  The block goes onto the list of the blocks
    // of its owner, which takes no memory.  An address outside the window and a chunk
    // with no heap end the process, as in post_block_.  A process with no ready root
    // has no window, so each address is outside of it.  Complexity: the push of
    // foundation/alloc/ReturnedBlocks.h.
    [[gnu::cold, gnu::noinline]] static void release_with_no_heap(SizeClass size_class, AddressWord block) noexcept {
        AddressWord const word = strip_tag(block);
        if (!alloc_root_.is_ready()) die_outside_window(word, ChunkOwner::none);
        WindowRecord const window = alloc_root_.window(kHostWindow);
        if (static_cast<std::uint64_t>(word) - static_cast<std::uint64_t>(window.base()) >= window.length().raw()) {
            die_outside_window(word, ChunkOwner::none);
        }
        // A child of a fork with no hook repairs first, so the push knows the sealed heaps.
        repair_after_fork_();
        ChunkOwner const owner = window.chunk_map().owner_of(word);
        if (heap_of(owner).is_none()) die_no_owner(word, owner);
        push_block(owner, size_class, word);
    }

    // A fresh envelope of the table, which the heap counts, or none.  Complexity:
    // O(1).
    [[nodiscard, gnu::cold, gnu::noinline]] static core::Option<EnvelopeBuilt> claim_fresh(HeapState& heap) noexcept {
        core::Option<EnvelopeBuilt> fresh = claim_envelope_();
        if (!fresh.is_none()) {
            heap.claimed_count_ = core::checked_add(heap.claimed_count_, ClaimedEnvelopes{std::uint32_t{1}})
                                      .expect("the envelope table holds fewer envelopes than a count of 32 bits");
        }
        return fresh;
    }

    // A spare envelope of the heap, else a returned one of its inbox, else a
    // waiting one after its words went home, else a fresh one of the envelope
    // table, else none.  Complexity: O(1) with a spare, else the sort of some
    // envelopes and the give-back of one.
    [[nodiscard]] static core::Option<EnvelopeBuilt> take_spare(HeapState& heap) noexcept {
        if (heap.spare_head_.link().is_none()) static_cast<void>(heap.sort_linked_inbox_(core::none));
        if (heap.spare_head_.link().is_none()) heap.give_back_one_waiting_();
        SpareHead const head = heap.spare_head_;
        core::Option<EnvelopeBuilt> top = head.link().built();
        if (top.is_none()) return claim_fresh(heap);
        EnvelopeBuilt const spare = std::move(top).expect("the test above found a spare");
        heap.spare_head_ = head.moved_to(envelope_view_().at(spare)->next_listed);
        heap.spare_count_ = core::checked_sub(heap.spare_count_, SpareEnvelopes{std::uint32_t{1}})
                                .expect("a heap counts each spare envelope that it holds");
        return core::Option<EnvelopeBuilt>::some(spare);
    }

    // Takes the first envelope out of a list of waiting envelopes that is not
    // empty, and gives its lease to the body.  The list was the one name of the
    // envelope, so the take makes its lease.  Complexity: O(1) and the body.
    template <class Body>
    static void take_first(EnvelopeLink& front, Body const& body) noexcept {
        Envelope& first = *envelope_view_().at(front.built().expect("the caller found an envelope in the list"));
        front = first.next_listed;
        EnvelopeLease lease = core::mint_node_lease<Envelope, &Envelope::link>(core::detail::NodeLeaseKey{}, first);
        body(static_cast<EnvelopeLease&&>(lease));
    }

    // The words of the first envelope of a list that is not empty.
    [[nodiscard]] static std::size_t words_of_first(EnvelopeLink front) noexcept {
        return envelope_view_().at(front.built().expect("the caller found an envelope in the list"))->count.raw();
    }

    // The class of an envelope with words.  Each one is a host envelope of a
    // class of the heap with at most kEnvelopeBlocks words, so its class indexes
    // the tables of the classes and its count stays in its words.  Another key
    // or count ends the process.
    [[nodiscard]] static SizeClass checked_class_of(Envelope const& envelope) noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_host_key(envelope.key));
        CRUCIBLE_FATAL_INVARIANT(envelope.count <= kEnvelopeBlocks);
        return class_of_key(envelope.key).expect("the key of a host envelope names a class");
    }

    // Keeps the empty envelope as a spare of the heap.  The list of the spares
    // names the envelope by its link from then on, so the lease ends.
    static void keep_spare(HeapState& heap, EnvelopeLease envelope) noexcept {
        envelope->key = EnvelopeKey{};
        envelope->count = EnvelopeWords{std::uint16_t{0}};
        EnvelopeBuilt const built = envelope->self.built().expect("the table links each envelope to itself");
        envelope->next_listed = heap.spare_head_.link();
        heap.spare_head_ = heap.spare_head_.moved_to(EnvelopeLink{built});
        heap.spare_count_ = core::checked_add(heap.spare_count_, SpareEnvelopes{std::uint32_t{1}})
                                .expect("the envelope table holds fewer envelopes than a count of 32 bits");
        static_cast<EnvelopeLease&&>(envelope).end("the spare list of the heap names the envelope by its link");
    }

    // Keeps the emptied envelope as a spare of the heap while the heap holds
    // fewer than kKeptEnvelopes spares, else sends it back to its origin
    // with the key none and no word (the return).  An origin that a repair
    // after a fork sealed takes no return, so the heap keeps the envelope.
    static void keep_or_return(HeapState& heap, EnvelopeLease envelope) noexcept {
        if (heap.spare_count_ < kKeptEnvelopes || envelope->origin == heap.self()
            || route_of_give_(envelope->origin) != GiveRoute::inbox) {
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

void HeapState::release_any_cold_(HeapFront& front, SizeClass size_class, AddressWord block) noexcept {
    AddressWord const word = strip_tag(block);
    // An address outside the window reads no entry of the map.
    if (static_cast<std::uint64_t>(word) - static_cast<std::uint64_t>(front.window_base_) < front.window_bytes_) {
        if (front.chunk_map_.owner_of(word) == front.self_) {
            front.release(size_class, word);
            return;
        }
    }
    front.post_and_open_(size_class, word);
}

void HeapFront::post_and_open_(SizeClass size_class, AddressWord block) noexcept {
    if (is_sentinel(*this)) {
        detail::release_with_a_claim_(size_class, block);
        return;
    }
    HeapState::behind(*this).post_block_(size_class, block);
}

void detail::release_with_a_claim_(SizeClass size_class, AddressWord block) noexcept {
    if (try_claim_calling_heap_().is_ok()) {
        RemoteDoor::release_on_calling_heap(size_class, block);
        return;
    }
    RemoteDoor::release_with_no_heap(size_class, block);
}

void HeapState::post_block_(SizeClass size_class, AddressWord block) noexcept {
    ChunkOwner owner = ChunkOwner::none;
    core::Option<EnvelopeBuilt> spare = core::none;
    // The search for a spare can sort the inbox and give blocks to the slabs, so it stands in the gate of the heap too
    // (the visits of foundation/alloc/HeapState.h).
    run_slow_path_([this, size_class, block, &owner, &spare]() noexcept {
        // A child of a fork with no hook repairs before its first post, so the
        // post knows the sealed heaps.
        count_slow_path_();
        if (static_cast<std::uint64_t>(block) - static_cast<std::uint64_t>(front_.window_base_)
            >= front_.window_bytes_) {
            die_outside_window(block, self());
        }
        owner = chunk_map().owner_of(block);
        if (heap_of(owner).is_none()) die_no_owner(block, owner);
        OutboxSlot& open = outbox_[outbox_slot_of(owner, size_class)];
        if (!open.key.is_none()) detail::RemoteDoor::post_slot(*this, open);
        spare = detail::RemoteDoor::take_spare(*this);
    });
    OutboxSlot& slot = outbox_[outbox_slot_of(owner, size_class)];
    if (spare.is_none()) [[unlikely]] {
        detail::RemoteDoor::push_block(owner, size_class, block);
        return;
    }
    EnvelopeBuilt const fresh = std::move(spare).expect("the test above found an envelope");
    Envelope& opened = *detail::envelope_view_().at(fresh);
    opened.blocks.set(core::index<0>(), block);
    std::uint64_t const first = first_word_of(opened);
    slot.cursor = first + sizeof(AddressWord);
    EnvelopeWords const words = envelope_words_of(size_class);
    slot.end = first + std::uint64_t{words.raw()} * sizeof(AddressWord);
    slot.key = envelope_key_of(owner, size_class);
    slot.envelope = EnvelopeLink{fresh};
    ++front_.open_envelopes_;
    if (words == EnvelopeWords{std::uint16_t{1}}) detail::RemoteDoor::post_slot(*this, slot);
}

void HeapState::flush_outbox() noexcept {
    if (is_sentinel(*this)) return;
    detail::repair_after_fork_();
    for (OutboxSlot& slot : outbox_) {
        if (!slot.key.is_none()) detail::RemoteDoor::post_slot(*this, slot);
    }
    CRUCIBLE_FATAL_INVARIANT(front_.open_envelopes_ == 0);
}

void HeapState::tick_(core::Option<SizeClass> active) noexcept {
    // The drain of this tick then takes each block that came while the heap was sealed.
    detail::keep_sealed_caller_();
    // The tick posts first, so the drain can keep the spares that the posts need
    // next.
    if (front_.open_envelopes_ != 0) flush_outbox();
    if (drain_class_ == kNoDrain) drain_class_ = 1;
    shrink_idle_bins_();
    // The blocks of the idle bins and of the last drain went home, so their chunks
    // can be empty now.
    std::uint32_t const kept = kept_empty_chunks(front_.owned_chunks_);
    if (empty_chunks_ > kept) give_surplus_chunks_(kept);
    active_classes_.clear();
    note_active_(active);
}

void HeapState::look_at_news_() noexcept {
    pass_gate_([this]() noexcept {
        detail::repair_after_fork_();
        // The word comes before the epoch that the slice reads, and the purger writes them
        // the other way round.  So the slice sees each flip whose word the heap keeps.
        seen_look_ = alloc_root_.live_look(claimed_());
        look_epoch_.store_release(alloc_root_.purge_epoch(claimed_()));
        HeapTick const count = front_.ticks();
        std::uint32_t const now = core::wrapping_narrow<std::uint32_t>(count.word());
        bool const is_busy = pace_ == HeapPace::unknown || core::wrapping_sub(now, look_tick_) >= kBusyHeapPaths;
        pace_ = is_busy ? HeapPace::busy : HeapPace::slow;
        look_tick_ = now;
        set_next_event_(count.advanced(std::uint64_t{1}));
    });
}

void HeapState::run_event_(core::Option<SizeClass> active) noexcept {
    std::uint64_t const count = front_.ticks().word();
    if (count % kIdleBinPeriod == 0) run_idle_turn_(active);
    // The drain gives its blocks home first, so the slice of the page step sees their
    // pages free.
    if (count % kHeapTickPeriod == 0) {
        // The period is a whole count of the gaps of a drain.  A tick can make the call of this slow path for a
        // chunk of a box, or wait for one, and then the slice comes at the next event.  Only a heap that had
        // an open box can do that, so another heap does not read its boxes.
        bool const had_open_box = has_open_box_();
        tick_(active);
        run_drain_slice_();
        SlowPath const path{core::wrapping_narrow<std::uint32_t>(count)};
        if (had_open_box && run_boxes_().is_call_spent(path)) {
            set_next_event_(HeapTick{count + kPageSliceGap});
            return;
        }
    } else if (count % kDrainSliceGap == 0) {
        run_drain_slice_();
    }
    run_page_slice_(pace_);
}

void HeapState::run_drain_slice_() noexcept {
    if (drain_class_ == kNoDrain) return;
    static_cast<void>(sort_inbox_(core::none, EnvelopeBudget{kSlowPathEnvelopes}));
    EnvelopeBudget budget{kDrainSlice};
    EnvelopeLink& taken = waiting_[0];
    for (;;) {
        while (!taken.is_none()) {
            if (!budget.try_spend()) return;
            detail::RemoteDoor::take_first(taken, [this](EnvelopeLease lease) noexcept {
                give_back_envelope_(static_cast<EnvelopeLease&&>(lease));
            });
        }
        if (drain_class_ > kLastWaitingClass) break;
        taken = waiting_[drain_class_];
        waiting_[drain_class_] = EnvelopeLink{};
        ++drain_class_;
    }
    drain_class_ = kNoDrain;
}

OutboxFlushed detail::flush_calling_outbox_() noexcept {
    HeapState& heap = current_heap();
    if (detail::RemoteDoor::has_open_envelope(heap)) [[unlikely]] {
        heap.flush_outbox();
    }
    // A thread with no slow path, such as a worker of a pool, sees a flip here (the
    // page steps).
    detail::RemoteDoor::look_at_boundary(heap);
    return OutboxFlushed{};
}

void HeapState::give_back_envelope_(EnvelopeLease lease) noexcept {
    // An envelope that came back from the owner of its words holds none.
    if (lease->key.is_none()) {
        detail::RemoteDoor::keep_spare(*this, static_cast<EnvelopeLease&&>(lease));
        return;
    }
    SizeClass const size_class = detail::RemoteDoor::checked_class_of(*lease);
    std::size_t const count = lease->count.raw();
    if (count != 0) {
        give_back_words_(size_class, fetch_words_of(*lease, count), core::ElementCount{count});
    }
    detail::RemoteDoor::keep_or_return(*this, static_cast<EnvelopeLease&&>(lease));
}

void HeapState::fill_from_envelope_(EnvelopeLease lease, SizeClass size_class, std::size_t& filled) noexcept {
    // The bin of the class is empty, and its words fill from its end down to the
    // half of the bin, as a refill does, so the next releases find room.
    HeapFront::Bin const& bin = front_.bins_[size_class.row().raw()];
    std::size_t const room = half_of_(bin) - filled;
    std::size_t const count = lease->count.raw();
    AddressWord* const words = fetch_words_of(*lease, count);
    std::size_t const put = count < room ? count : room;
    for (std::size_t index = 0; index < put; ++index) {
        std::uint64_t const word = bin.empty_end - (filled + index + 1) * sizeof(AddressWord);
        *__builtin_bit_cast(AddressWord*, word) = words[count - 1 - index];
    }
    filled += put;
    if (count != put) {
        give_back_words_(size_class, words, core::ElementCount{count - put});
    }
    detail::RemoteDoor::keep_or_return(*this, static_cast<EnvelopeLease&&>(lease));
}

void HeapState::sort_envelope_(EnvelopeLease lease, core::Option<SizeClass> wanted, std::size_t& filled) noexcept {
    if (!lease->key.is_none()) {
        SizeClass const size_class = detail::RemoteDoor::checked_class_of(*lease);
        if (filled == 0) {
            if (wanted == core::Option<SizeClass>::some(size_class)) {
                fill_from_envelope_(static_cast<EnvelopeLease&&>(lease), size_class, filled);
                return;
            }
        }
        if (is_waiting_class(size_class)) {
            EnvelopeLink& front = waiting_[size_class.row().raw()];
            EnvelopeBuilt const built = lease->self.built().expect("the table links each envelope to itself");
            lease->next_listed = front;
            front = EnvelopeLink{built};
            static_cast<EnvelopeLease&&>(lease).end("the list of its class names the envelope by its link");
            return;
        }
    }
    give_back_envelope_(static_cast<EnvelopeLease&&>(lease));
}

core::ElementCount HeapState::sort_inbox_(core::Option<SizeClass> wanted, EnvelopeBudget budget) noexcept {
    // The test stands here and not only in the cold body.  GCC takes a function that
    // always calls a cold one for cold code too, and the sort would be code for size.
    if (has_returned_()) [[unlikely]] {
        give_back_returned_(budget);
    }
    std::size_t filled = 0;
    HeapInboxConsumer consumer{};
    bool is_taken = true;
    while (is_taken) {
        if (!budget.try_spend()) break;
        is_taken = inbox_.queue_.take(consumer).match(
            [this, wanted, &filled](EnvelopeLease lease) noexcept {
                sort_envelope_(static_cast<EnvelopeLease&&>(lease), wanted, filled);
                return true;
            },
            [](core::MpscMiss /*miss*/) noexcept { return false; });
    }
    return core::ElementCount{filled};
}

core::ElementCount HeapState::fill_from_waiting_(SizeClass size_class) noexcept {
    std::size_t const half = half_of_(front_.bins_[size_class.row().raw()]);
    std::size_t filled = 0;
    EnvelopeLink& front = waiting_[size_class.row().raw()];
    while (!front.is_none()) {
        // An envelope that does not fit whole beside the words of another one
        // waits for the next refill.
        if (filled != 0) {
            if (detail::RemoteDoor::words_of_first(front) > half - filled) break;
        }
        detail::RemoteDoor::take_first(front, [this, size_class, &filled](EnvelopeLease lease) noexcept {
            fill_from_envelope_(static_cast<EnvelopeLease&&>(lease), size_class, filled);
        });
    }
    return core::ElementCount{filled};
}

void HeapState::give_back_list_(EnvelopeLink& front) noexcept {
    while (!front.is_none()) {
        detail::RemoteDoor::take_first(
            front, [this](EnvelopeLease lease) noexcept { give_back_envelope_(static_cast<EnvelopeLease&&>(lease)); });
    }
}

void HeapState::give_back_returned_(EnvelopeBudget budget) noexcept {
    // The walk keeps its place in a local word, so it writes the line of the list one
    // time and not at each block.
    ReturnedBlock next = inbox_.kept_returned_;
    while (budget.try_spend()) {
        if (next.is_none()) {
            if (!inbox_.returned_.has_block()) break;
            next = inbox_.returned_.take_all();
        }
        // The word of each block but the first one lay in a freed block, so a write
        // after the release can have changed its address.  The give-back checks the
        // window, the chunk, the class and the slot of the block, and it frees the
        // slot.  Only then does the walk read the link in the block.  So a circle
        // of a second release ends at the slot that is free already.
        SizeClass const size_class = next.size_class().expect("a block of a list has a class");
        AddressWord const block = next.block();
        give_back_words_(size_class, &block, core::ElementCount{std::size_t{1}});
        next = __builtin_bit_cast(BlockLink const*, block)->block_before();
    }
    inbox_.kept_returned_ = next;
}

void HeapState::give_back_one_waiting_() noexcept {
    for (EnvelopeLink& front : waiting_) {
        if (front.is_none()) continue;
        detail::RemoteDoor::take_first(
            front, [this](EnvelopeLease lease) noexcept { give_back_envelope_(static_cast<EnvelopeLease&&>(lease)); });
        return;
    }
}

void HeapState::give_back_all_waiting_() noexcept {
    static_cast<void>(sort_inbox_(core::none, EnvelopeBudget::all()));
    for (EnvelopeLink& front : waiting_)
        give_back_list_(front);
    // No drain has a rest now.  An orphan starts its next drain at the first tick of
    // its next thread, so the turn of a slice depends on the calls of that thread.
    drain_class_ = kNoDrain;
}

void HeapState::reset_inbox_after_fork_() noexcept {
    // Each block of the list is there whole: a push that the fork cut off put no
    // block onto it.
    give_back_returned_(EnvelopeBudget::all());
    HeapInboxConsumer consumer{};
    core::MpscMiss miss = core::MpscMiss::empty;
    bool is_taken = true;
    while (is_taken) {
        is_taken = inbox_.queue_.take(consumer).match(
            [this](EnvelopeLease lease) noexcept {
                give_back_envelope_(static_cast<EnvelopeLease&&>(lease));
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
    inbox_.queue_.abandon_after_fork(
        consumer, [this](EnvelopeLease lease) noexcept { give_back_envelope_(static_cast<EnvelopeLease&&>(lease)); });
}

}  // namespace foundation::alloc
