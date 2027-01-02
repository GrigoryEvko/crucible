// The cold bodies of the root of the allocator of the base
// (foundation/alloc/Root.h) and the one writer of a HeapState
// (foundation/alloc/HeapState.h).  This file holds no variable: each mutable
// word is a field of the three process-wide objects of the two headers.

#include <foundation/alloc/Root.h>

#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/LargeBlocks.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Orphans.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/alloc/SlabHeap.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Format.h>
#include <foundation/core/ClosedGates.h>
#include <foundation/core/List.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/RecallGate.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/ProcessBarrier.h>
#include <foundation/os/ThreadExit.h>
#include <foundation/os/WaitEngine.h>

#include <cstddef>
#include <cstdint>
#include <new>
#include <utility>

namespace foundation::alloc::detail {

struct HeapStateDoor {
    static void set_chunk_map(HeapState& heap, BiasedChunkMap chunk_map) noexcept {
        heap.front_.chunk_map_ = chunk_map;
    }

    // The front of a heap, which the cell of its thread names.
    [[nodiscard]] static HeapFront& front_of(HeapState& heap) noexcept { return heap.front_; }

    // Writes the state of a heap that the heap table built in its slot, with
    // the facts of its window and the three addresses of each bin into the
    // bin stacks in the tail of the slot (the bin stacks of
    // foundation/alloc/HeapState.h).  It writes the HeapState, and no word of
    // the stacks.  The heap has no page yet, so it takes the present word of the look as
    // seen, and its first slow path starts no step.  look_address is the place of that word.
    static void start(RecordView<HeapState, HeapSlotTag> slots, Built<HeapState, HeapSlotTag> slot, HeapId id,
                      ChunkSource const& source, HeapNode node, SeenLook const& seen,
                      std::uint64_t look_address) noexcept {
        auto const heap = slots.at(slot);
        WindowRecord const record = source.record();
        HeapFront& front = heap->front_;
        front.chunk_map_ = record.chunk_map();
        front.self_ = owner_entry_of(id);
        front.window_base_ = record.base();
        front.window_bytes_ = record.length().raw();
        heap->node_ = node;
        heap->seen_look_ = seen;
        heap->look_address_ = look_address;
        heap->look_epoch_.store_release(source.told_epoch());
        heap->slab_records_ = source.slab_view();
        heap->chunk_records_ = source.chunk_view();
        std::uint64_t const stacks = slots.tail_of(slot);
        for (std::uint32_t value = 1; value <= kSizeClassCount; ++value) {
            HeapFront::Bin& bin = front.bins_[value];
            bin.full_begin = stacks + std::uint64_t{detail::kBinStacks.first[value]} * sizeof(AddressWord);
            bin.empty_end = stacks + std::uint64_t{detail::kBinStacks.first[value + 1]} * sizeof(AddressWord);
            bin.head = bin.empty_end;
        }
    }

    // Takes the holder of a heap that a claim took off a stack or out of the
    // table, for the calling thread (the life of a heap).
    static void hold(HeapState& heap) noexcept {
        if (!heap.holder_.try_claim_by_caller()) {
            core::fatal("foundation: a claim took the heap {} while a thread held it, so the orphan stacks of the "
                        "allocator hold a heap that no detach freed",
                        std::uint32_t{static_cast<std::uint16_t>(heap.self())});
        }
    }

    // Empties the heap of the calling thread, gives its empty chunks to the
    // source, and runs one slice of a page step that is due (the life of a heap).
    // A thread can end before its first tick, so its end is the one place where
    // such a thread gives its free pages back (the page steps).  It ends the
    // process while a HeapScope of the heap is open.  Complexity: linear in the
    // blocks of the bins and the envelopes of the inbox, the give-back, one
    // slice, and the rest of a visit that runs.
    static void empty(HeapState& heap, ChunkSource& source) noexcept {
        heap.scope_lends_.refuse_while_lent<&die_detach_in_open_scope>();
        heap.flush_outbox();
        heap.pass_gate_([&heap, &source]() noexcept {
            // The blocks of the bins free pages, so the purger starts the steps of the rest again (the visits).
            heap.look_epoch_.store_release(source.told_epoch());
            heap.empty_bins_();
            give_empty_chunks(heap, source);
            // No take waits at the end of a thread, so it leaves no box, and its slice is a large one.
            heap.empty_boxes_();
            heap.run_page_slice_(HeapPace::alone);
        });
    }

    // Frees the holder of a heap that the calling thread emptied (the life of a
    // heap).  A different thread can take the heap from then on, so the cell of
    // the calling thread names its front no more.  A cell that still names it ends
    // the process.  Complexity: O(1).
    static void free_holder(HeapState& heap) noexcept {
        CRUCIBLE_FATAL_INVARIANT(&current_front() != &front_of(heap));
        heap.holder_.release_by_caller();
    }

    // Starts the life of a claimed heap with its thread.
    // It starts the count of the slow paths again, with no active
    // class (the ticks of foundation/alloc/HeapState.h).  An orphan brings the count
    // of its last thread.  The CPU of a claim decides which orphan the thread adopts,
    // so with that count the scheduler would decide the turn of each tick.
    // Then it takes the blocks that waited in the inbox of an adopted orphan, and
    // gives its empty chunks to the source.  The bins of an orphan are empty,
    // so each block goes to its slab.  The detach of the last thread left no
    // waiting envelope and no empty chunk (empty), and a visit moves no block.  So
    // only the mail of the inbox can bring one, and an orphan with no mail is
    // settled.  The purger can visit an orphan, so all of it stands inside of the
    // gate.  Complexity: O(1) with no mail, else linear in the envelopes of the
    // inbox, and the give-back.  When a visit runs, also the rest of it.
    static void start_life(HeapState& heap, ChunkSource& source) noexcept {
        heap.pass_gate_([&heap, &source]() noexcept {
            heap.look_epoch_.store_release(source.told_epoch());
            heap.front_.paths_left_ = std::uint32_t{kIdleBinPeriod};
            heap.front_.event_tick_ = HeapTick{kIdleBinPeriod};
            heap.pace_ = HeapPace::unknown;
            heap.active_classes_.clear();
            heap.last_used_.clear();
            if (!heap.has_mail_()) [[likely]]
                return;
            heap.give_back_all_waiting_();
            give_empty_chunks(heap, source);
        });
    }

    // Names a heap that the claim built as the last one.  A fork in the middle leaves the heap out of the
    // chain of the child, and the child has no thread with that heap.  Complexity: one compare-and-swap, and
    // one more for each claim that comes in between.
    static void name_built(HeapState& heap, core::Atomic<ChunkOwner>& last) noexcept {
        ChunkOwner before = last.load_acquire();
        for (;;) {
            heap.built_before_ = before;
            bool const is_named = last.cas_acq_rel(before, heap.self())
                                      .match([](core::Unit) noexcept { return true; },
                                             [&before](core::CasRefusal<ChunkOwner> refusal) noexcept {
                                                 before = refusal.observed;
                                                 return false;
                                             });
            if (is_named) return;
        }
    }
    [[nodiscard]] static ChunkOwner built_before(HeapState const& heap) noexcept { return heap.built_before_; }

    // The part of an epoch that a heap keeps of its last visit.
    [[nodiscard]] static constexpr std::uint8_t low_byte_of(std::uint32_t epoch) noexcept {
        return core::wrapping_narrow<std::uint8_t>(epoch);
    }

    // The flips since the last look of a heap that wants a visit of this reach in the epoch (the visits).  Zero for a
    // heap that is not at rest, for one whose steps ended, and for one that had its visits in this epoch.  Complexity:
    // two loads for a heap with zero.
    [[nodiscard]] static std::uint32_t rest_to_visit(HeapState& heap, std::uint32_t epoch, VisitReach reach) noexcept {
        std::uint32_t const looked = heap.look_epoch_.load_acquire();
        std::uint32_t const rest = core::wrapping_sub(epoch, looked);
        if (rest < kFlipsToRest) return 0;
        if (heap.rest_epoch_ != looked) {
            heap.rest_epoch_ = looked;
            heap.given_pages_ = 0;
            heap.rest_steps_ = 0;
            heap.visit_cursor_ = PageCursor{};
            heap.has_given_upper_half_ = false;
        }
        // A whole step gave the upper half too.
        bool const has_step_left = reach == VisitReach::whole_heap
                                     ? heap.rest_steps_ < kStepsAtRest
                                     : !heap.has_given_upper_half_ && heap.rest_steps_ == 0;
        return has_step_left && heap.visited_epoch_ != low_byte_of(epoch) ? rest : 0;
    }

    // The pages that the visits of the present rest offered, and zero after a look of the thread, which can have written
    // each of them (the visits).
    [[nodiscard]] static std::uint32_t given_pages(HeapState const& heap) noexcept {
        return heap.look_epoch_.load_acquire() == heap.rest_epoch_ ? heap.given_pages_ : 0;
    }
    static void add_given_pages(HeapState& heap, core::ElementCount pages) noexcept {
        heap.given_pages_ =
            core::saturating_add(heap.given_pages_, core::saturating_narrow<std::uint32_t>(pages.raw()));
    }

    // The closed gate of a heap before the visit of the purger.  It opens at its end, so a heap with no visit stays as it
    // was.
    using ClosedGate = core::RecallGate<>::Closed;
    [[nodiscard]] static core::Option<ClosedGate> try_close_gate(HeapState& heap) noexcept {
        return heap.gate_.try_close();
    }

    // One visit of the purger to a heap at rest, behind the barrier of its gate (the visits).  An owner that is in a slow
    // path keeps its heap, and the visit does not run.  A step of the upper half is no whole step, so the steps for a
    // shortage still come.  Complexity: some loads for a visit that does not run, and else the bound of the visit.
    using SettledGate = core::SettledGate<core::RecallGate<>>;
    [[nodiscard]] static VisitEnd visit(HeapState& heap, std::uint32_t epoch, VisitReach reach,
                                        SettledGate settled) noexcept {
        VisitEnd end = VisitEnd::not_run;
        static_cast<void>(std::move(settled).recall([&heap, &end, epoch, reach]() noexcept {
            // The thread can have looked since the question of rest_to_visit.  Its slow paths then find the word of the
            // look as they left it, and they pass the closed gate (own_unless of foundation/core/RecallGate.h).  The same
            // holds after a whole turn of that word.  A thread that finds another word waits at the gate before it writes
            // the one that it keeps.
            bool const passes_gate = has_seen(LookWord{SeenLook{epoch}}, heap.seen_look_);
            // A flush, the end of a thread and the claim of an orphan raise look_epoch_ and leave that word.  Each of
            // them reads the gate itself, so none runs beside the visit, and the next rest_to_visit starts the steps of
            // the rest again.
            if (!passes_gate) end = heap.visit_at_rest_(epoch, reach);
        }));
        if (end == VisitEnd::not_run || end == VisitEnd::goes_on) return end;
        heap.visited_epoch_ = low_byte_of(epoch);
        if (end != VisitEnd::step_ended) return end;
        if (reach == VisitReach::whole_heap) ++heap.rest_steps_;
        if (reach == VisitReach::upper_half) heap.has_given_upper_half_ = true;
        return end;
    }

    [[nodiscard]] static HeapNode node_of(HeapState const& heap) noexcept { return heap.node_; }

    [[nodiscard]] static ChunkOwner owner_entry(HeapState const& heap) noexcept { return heap.self(); }

    // The inbox of a heap, which each other thread reaches.
    [[nodiscard]] static HeapInbox& inbox_of(HeapState& heap) noexcept { return heap.inbox_; }

    // One box of a heap, which the purger reaches while the box is in the chain or in a call.
    [[nodiscard]] static RunBox& box_of(HeapState& heap, BoxPlace place) noexcept {
        return heap.run_boxes_().at(place);
    }

    // The inbox of the kept heap after a fork (the repair after a fork of
    // foundation/alloc/Root.h), on its owner thread.
    static void reset_inbox_after_fork(HeapState& heap) noexcept { heap.reset_inbox_after_fork_(); }
    // The end of a visit of the parent in the same heap, before a purger of the child can visit it.
    static void forget_visit_after_fork(HeapState& heap) noexcept { heap.forget_visit_after_fork_(); }

private:
    // Gives each chunk of the heap with no live block to the dirty chunks of
    // the node of the heap, the lowest one first (the empty chunks of
    // foundation/alloc/HeapState.h).  Complexity: O(n log n) for n empty
    // slabs, and one push.
    static void give_empty_chunks(HeapState& heap, ChunkSource& source) noexcept {
        SlabHeap kept{kEmptySmallHeap};
        source.release_chunks(os::NumaNodeId{heap.node_},
                              [&heap, &kept] noexcept { return heap.take_empty_chunk_(kept); });
    }

    [[noreturn]] CRUCIBLE_COLD static void die_detach_in_open_scope() noexcept {
        core::fatal("foundation: a thread ended its heap while a HeapScope of the heap was open.  End each scope "
                    "of foundation/heap/HeapScope.h before the end of its thread.");
    }
};

// The voucher of the heap table (HeapSlotTag of foundation/alloc/HeapState.h):
// a claim builds the slot of a heap, and then it writes the owner entry of
// the id of the slot into self_.  So each entry that names a heap is the
// fact of the build of its slot.
struct HeapSlotVoucher {
    [[nodiscard]] static Built<HeapState, HeapSlotTag> built_of(ChunkOwner owner) noexcept {
        HeapId const id = heap_of(owner).expect("an owner entry of a heap names the heap");
        HeapSlot const slot = HeapSlot::check(std::size_t{id.raw()} - kFirstHeapId).expect("a heap id names a slot");
        return Built<HeapState, HeapSlotTag>{
            core::narrow<std::uint32_t>(slot.raw()).expect("a slot of the heap table fits in 32 bits")};
    }
};

namespace {

// The node of the CPU of the calling thread, or node 0 when the kernel gives
// none.
[[nodiscard]] HeapNode node_of_caller() noexcept {
    return os::current_node().match([](os::NumaNodeId found) noexcept { return found.index(); },
                                    [](os::Errno) noexcept { return HeapNode{core::StaticIndex<0>{}}; });
}

// The refusal of a take by the part, with an error of the kernel or of the C
// library.
template <TakePart Part>
struct RefusedBy final {
    [[nodiscard]] TakeRefusal operator()(os::Errno error) const noexcept { return TakeRefusal{Part, error}; }
};

// The bytes of the page of the canary: 4 KiB, which the reservation rounds up
// to a whole page of the host.
constexpr core::ByteCount kCanaryBytes{std::size_t{4} << 10};

// The bytes of the heap table with its two guards.
constexpr core::ByteCount kHeapTableBytes{kHeapTableGuardBytes + kHeapTableSlotsBytes + kHeapTableGuardBytes};

// The parts of the root that the host can refuse, in local owners (the
// refused start of foundation/alloc/Root.h).  The end of an owner unmaps its
// part.
struct RootParts final {
    Window window;
    os::Reservation heap_table;
    SpanRegistry spans;
    os::Reservation envelope_table;
    os::Reservation canary_page;
};

// The parts of the root beside the window, or the first one that the host
// refused.  The parts that the call got before a refusal end with it, the
// window too.
[[nodiscard]] core::Result<RootParts, TakeRefusal> reserve_parts_beside(Window window) noexcept {
    CRUCIBLE_TRY(
        heap_table,
        os::reserve(kHeapTableBytes, os::ReserveAlignment::huge_page).map_err(RefusedBy<TakePart::heap_table>{}));
    CRUCIBLE_TRY(
        spans,
        reserve_span_registry(core::ElementCount{kProcessSpanRecords}).map_err(RefusedBy<TakePart::span_registry>{}));
    CRUCIBLE_TRY(envelope_table,
                 os::reserve_read_write(core::ByteCount{kEnvelopeTableBytes}, os::ReserveAlignment::page)
                     .map_err(RefusedBy<TakePart::envelope_table>{}));
    CRUCIBLE_TRY(
        canary_page,
        os::reserve_read_write(kCanaryBytes, os::ReserveAlignment::page).map_err(RefusedBy<TakePart::fork_canary>{}));
    // With no wipe, a child of a fork could read the heaps of threads that it
    // lacks (the repair after a fork of foundation/alloc/Root.h).
    CRUCIBLE_TRY(advised,
                 canary_page.advise_wipe_on_fork(canary_page.whole()).map_err(RefusedBy<TakePart::fork_canary>{}));
    static_cast<void>(advised);
    return RootParts{std::move(window), std::move(heap_table), std::move(spans), std::move(envelope_table),
                     std::move(canary_page)};
}

// The bytes of the smallest window of the ladder (foundation/alloc/Window.h).
constexpr core::ByteCount kSmallestWindowBytes{std::size_t{1} << 30};

// True when the address space still holds a range of the bytes.  The range ends
// with the call.  Complexity: two system calls.
[[nodiscard]] bool has_room_for(core::ByteCount bytes) noexcept {
    return os::reserve(bytes, os::ReserveAlignment::page).is_ok();
}

// Each part of the root, with the largest window that leaves room for the
// process (the window and its room of foundation/alloc/Root.h), or the refusal
// of the host.  Complexity: at most one try of each size of the ladder.
[[nodiscard]] core::Result<RootParts, TakeRefusal> reserve_root_parts() noexcept {
    os::ReserveCap cap{~std::size_t{0}};
    for (;;) {
        WindowDiagnostic diagnostic{};
        CRUCIBLE_TRY(window, reserve_window(cap, core::to(diagnostic)).map_err([&diagnostic](WindowFull) noexcept {
            return TakeRefusal{TakePart::window, diagnostic.refusal()};
        }));
        core::ByteCount const window_bytes{std::size_t{window.record().chunk_count()} << kChunkShift};
        core::Result<RootParts, TakeRefusal> parts = reserve_parts_beside(std::move(window));
        bool const is_smallest = window_bytes <= kSmallestWindowBytes;
        if (is_smallest || (parts.is_ok() && has_room_for(window_bytes))) return parts;
        // The parts of this size end here, before the next size asks for its
        // own.
        cap = os::ReserveCap{window_bytes.raw() - 1};
    }
}

}  // namespace

// The owner of a heap that looks at rest, beside its closed gate.  pad holds the bytes before the gate, so a list of both
// has no padding.
struct RestingHeap final {
    ChunkOwner owner = ChunkOwner::none;
    core::FixedArray<std::uint8_t, 6> pad{};
};

struct RootDoor {
    // The init of the root, on the thread that moved the state word to
    // starting.  A refusal stores the word as empty again, after each part
    // ended, and changes no other field (the refused start of
    // foundation/alloc/Root.h).
    [[nodiscard]] static core::Result<core::Unit, TakeRefusal> start(AllocRoot& root) noexcept {
        core::Result<RootParts, TakeRefusal> reserved = reserve_root_parts();
        if (reserved.is_err()) {
            root.state_.store_release(RootWord{});
            return core::err(std::move(reserved).err().expect("the test above found a refusal"));
        }
        fill(root, std::move(reserved).expect("the test above found each part"));
        // The span cache registers its own hooks at its first fill, before
        // or after this one, and the order does not matter.  Its prepare hook
        // takes its lock and its child hook gives the lock back, while the
        // child hook of the root takes no lock of the span cache: the repair
        // reaches the heaps, the orphan stacks and an inbox, and no span.
        os::register_fork_hooks(os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = &repair_after_fork_})
            .expect("the start armed the fork epoch before it claimed the root, so the registration asks for nothing");
        root.state_.store_release(RootWord::ready());
        return core::Unit{};
    }

    // The slot of the heap of an owner entry.
    [[nodiscard]] static std::uint32_t slot_of_owner(ChunkOwner owner) noexcept {
        HeapId const id = heap_of(owner).expect("an owner entry of a heap names the heap");
        return core::narrow<std::uint32_t>(std::size_t{id.raw()} - kFirstHeapId)
            .expect("a slot of the heap table fits in 32 bits");
    }

    // Moves the parts into the root and writes the facts of the window.  Each
    // step only writes memory that the process holds, so the host refuses
    // none.
    static void fill(AllocRoot& root, RootParts parts) noexcept {
        // The init publishes the host window through the Ref of its fill.  It
        // runs on the one thread that moved the state word to starting, so it
        // is the one writer of the window table.
        WindowTableWriter<RootDoor> const writer{};
        publish_host_window(root.host_source_.fill(std::move(parts.window))->record(), root.windows_, writer);
        os::Reservation& heap_table = *root.heap_table_.fill(std::move(parts.heap_table));
        static_cast<void>(root.heap_slots_.fill(heap_table, RecordPlace{core::ByteCount{kHeapTableGuardBytes},
                                                                        core::ElementCount{kHeapCount},
                                                                        core::ByteCount{kHeapTableStepBytes}}));
        root.spans_.fill(std::move(parts.spans));
        os::Reservation& envelope_table = *root.envelope_table_.fill(std::move(parts.envelope_table));
        // One step of the table holds each envelope, and the table is mapped
        // for reads and writes, so this one commit issues no call and a claim
        // of an envelope is never refused.
        root.envelope_records_
            .fill(envelope_table, RecordPlace{core::ByteCount{std::size_t{0}}, core::ElementCount{kEnvelopeCount},
                                              core::ByteCount{kEnvelopeTableBytes}})
            ->commit_through(RecordIndex{0U})
            .expect("the commit of a table that is mapped for writes issues no call");
        HeapStateDoor::set_chunk_map(sentinel_heap_, root.windows_.host().chunk_map());
        start_canary(root, *root.canary_page_.fill(std::move(parts.canary_page)));
    }

    // Writes the live word of the canary to its page.
    static void start_canary(AllocRoot& root, os::Reservation const& page) noexcept {
        std::uint64_t const address = page.address_of(page.whole());
        ::new(__builtin_bit_cast(void*, address)) core::Atomic<LookWord>{LookWord{SeenLook{}}};
        root.canary_address_ = address;
    }

    // Tells each heap that a period passed (the look of foundation/alloc/Purge.h).  Only the one
    // purger of the host has the proof.  In a child of a fork that nobody repaired yet, the later
    // repair tells it.  Complexity: one compare-and-swap, and the rest of a repair that another
    // thread of the child makes.
    static void tell_period(AllocRoot& root, ChunkPurgeWriter<HostChunkPurge> const& writer) noexcept {
        std::uint32_t const told = root.host_source_.get()->raise_told_epoch(writer);
        while (!try_tell_flip(root.canary_(), told))
            wait_for_live(root);
    }

    // Tells each heap that the host source flipped, and asks it for its free pages.  Gives the
    // count of the asked flips.  The count comes before the word, so a heap that heard of the flip
    // finds it in the count.
    [[nodiscard]] static std::uint32_t ask_heaps(AllocRoot& root,
                                                 ChunkPurgeWriter<HostChunkPurge> const& writer) noexcept {
        std::uint32_t const asked = root.host_source_.get()->raise_asked_epoch(writer);
        tell_period(root, writer);
        return asked;
    }

    [[nodiscard]] static bool is_live(AllocRoot const& root) noexcept {
        return read_look(root.canary_()).live().is_some();
    }

    // Waits for the end of a repair, which a thread of this process makes.  The wait backs
    // off and counts each sign of a lost core for SpinSite::root_repair (back_off_until of
    // foundation/os/WaitEngine.h).
    static void wait_for_live(AllocRoot const& root) noexcept {
        os::BackOffTurns backoff = os::BackOffTurns::first();
        auto const is_repaired = [&canary = std::as_const(root.canary_())]() noexcept {
            return read_look(canary).live().is_some();
        };
        os::WaitEngine::back_off_until(os::SpinSite::root_repair, backoff, is_repaired);
    }

    // The repair after a fork, when the canary reads other than live (the
    // repair after a fork of foundation/alloc/Root.h).  The thread that moves
    // the word from wiped to repairing seals each taken slot but its own heap,
    // empties the orphan stacks and counts its heap as the one held heap.  A
    // thread that reads repairing waits for live: the repairing thread is in
    // its process.  Complexity: O(kMaxNumaNodes).
    static void repair(AllocRoot& root) noexcept {
        core::Atomic<LookWord>& word = root.canary_();
        if (is_live(root)) [[likely]] {
            return;
        }
        // The purger can swap the wiped word for itself between the read and this swap, and that
        // changes no value, so the swap fails only beside another repair.
        if (!try_begin_repair(word)) return wait_for_live(root);
        HeapState& caller = current_heap();
        ChunkOwner const kept = is_sentinel(caller) ? ChunkOwner::none : caller.self();
        root.kept_heap_.store_release(kept);
        root.sealed_below_.store_release(root.claimed_heaps_.load_acquire());
        root.orphans_.clear_after_fork();
        // The purger of the parent ends no call here, and a purger of the child waits for the live
        // word.  So no thread serves a box of the parent.
        root.box_chain_.clear_after_fork();
        root.box_rest_ = BoxName{};
        root.box_goes_on_ = false;
        root.live_heaps_.store_release(kept == ChunkOwner::none ? std::uint32_t{0} : std::uint32_t{1});
        // The seal holds before the inbox gives its envelopes back, so a
        // return to a sealed origin stays a spare of the kept heap.  The give
        // back reaches no slow path that reads the canary.
        if (kept != ChunkOwner::none) HeapStateDoor::reset_inbox_after_fork(caller);
        static_cast<void>(root.repairs_.fetch_add_acq_rel(std::uint32_t{1}));
        // A purger of the child visits no heap before the live word, so the repair of the boxes has the heap alone.  The
        // boxes of the parent hold an older count of repairs, so this call waits for none of them.
        if (kept != ChunkOwner::none) HeapStateDoor::forget_visit_after_fork(caller);
        root.state_.store_release(RootWord::ready_with_look());
        end_repair(word, root.host_source_.get()->told_epoch());
    }

    // Where a give to the heap of the entry goes.  A heap is sealed when its slot
    // is below the seal of the last repair and it is not the kept heap.  With no
    // kept heap, the thread that forked did not find its seal yet, and each sealed
    // heap can be its own (the sealed heap of a live thread).  Complexity: two loads.
    [[nodiscard]] static GiveRoute route_of_give(AllocRoot const& root, ChunkOwner owner) noexcept {
        std::uint32_t const sealed_below = root.sealed_below_.load_acquire();
        if (sealed_below == 0) [[likely]] {
            return GiveRoute::inbox;
        }
        ChunkOwner const kept = root.kept_heap_.load_acquire();
        if (owner == kept || slot_of_owner(owner) >= sealed_below) return GiveRoute::inbox;
        return kept == ChunkOwner::none ? GiveRoute::returned_blocks : GiveRoute::nowhere;
    }

    // Ends the seal of the heap of the calling thread, when a repair of another
    // thread sealed it (the sealed heap of a live thread).  The inbox starts again
    // before the root keeps the heap, so no push meets the change.  Complexity: one
    // load, and after a seal the drain of the inbox.
    static void keep_sealed_caller(AllocRoot& root) noexcept {
        HeapState& caller = current_heap();
        if (is_sentinel(caller) || route_of_give(root, caller.self()) != GiveRoute::returned_blocks) [[likely]] {
            return;
        }
        HeapStateDoor::reset_inbox_after_fork(caller);
        // No purger visits a sealed heap, so a visit that stands here is the one of the parent.
        HeapStateDoor::forget_visit_after_fork(caller);
        static_cast<void>(root.live_heaps_.fetch_add_acq_rel(1));
        root.kept_heap_.store_release(caller.self());
    }

    // Counts the blocks that a free into a sealed heap dropped.
    static void count_dropped(AllocRoot& root, std::uint64_t blocks) noexcept {
        static_cast<void>(root.dropped_blocks_.fetch_add_acq_rel(blocks));
    }

    // The Built of a fresh envelope of the table, which the record table
    // builds with its link to itself (the envelope table), or none when the
    // heaps hold each envelope (the full table of foundation/alloc/Envelope.h).
    // The swap keeps the count at most kEnvelopeCount.  So no claim builds an
    // envelope outside the records, and a count of the claims that found none
    // cannot pass 2^32 and start with the first envelope again.
    [[nodiscard]] static core::Option<EnvelopeBuilt> claim_envelope(AllocRoot& root) noexcept {
        std::uint32_t seen = root.claimed_envelopes_.load_acquire();
        for (;;) {
            if (seen >= kEnvelopeCount) return core::none;
            bool const is_taken = root.claimed_envelopes_.cas_acq_rel(seen, seen + 1)
                                      .match([](core::Unit) noexcept { return true; },
                                             [&seen](core::CasRefusal<std::uint32_t> refusal) noexcept {
                                                 seen = refusal.observed;
                                                 return false;
                                             });
            if (is_taken) break;
        }
        EnvelopeBuilt const built = root.envelope_records_.get()->build(RecordIndex{seen});
        root.envelope_records_.get()->view().at(built)->self = EnvelopeLink{built};
        return core::Option<EnvelopeBuilt>::some(built);
    }

    // The view of the envelope table: the one door from the Built of an
    // envelope to the envelope (the envelope table).
    [[nodiscard]] static EnvelopeView envelope_view(AllocRoot& root) noexcept {
        return root.envelope_records_.get()->view();
    }

    [[nodiscard]] static SlabView slab_view(AllocRoot& root) noexcept { return root.host_source_.get()->slab_view(); }

    [[nodiscard]] static bool is_window_at_reserve(AllocRoot& root) noexcept {
        if (!root.is_ready()) return false;
        std::uint64_t const chunks = root.window(kHostWindow).chunk_count();
        return root.host_source_.get()->claimed_chunks().raw() >= chunks - chunks / 4;
    }

    // Pushes the envelope to the inbox of the heap of an owner entry (the
    // envelope table): the record of its slot, through the heap slot
    // voucher.  This door and the doors of the boxes reach the HeapState of
    // another thread, and they reach the inbox and the box alone.  It pushes,
    // and gives no Ref of the inbox, because the borrow check reads the Ref of
    // a record as a borrow of a temporary here.
    static void push_to_inbox(AllocRoot& root, ChunkOwner owner, EnvelopeLease envelope) noexcept {
        HeapStateDoor::inbox_of(*root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(owner)))
            .push(static_cast<EnvelopeLease&&>(envelope));
    }
    // The same for one freed block with no envelope.
    static void push_run_to_inbox(AllocRoot& root, ChunkOwner owner, ReturnedBlock newest,
                                  AddressWord oldest) noexcept {
        HeapStateDoor::inbox_of(*root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(owner)))
            .push_run(newest, oldest);
    }

    // Moves the word from empty to a start of the epoch of the process (the
    // init after a fork of foundation/alloc/Root.h).
    [[nodiscard]] static bool claim_start(AllocRoot& root, os::ForkEpoch epoch) noexcept {
        return root.state_.cas_acq_rel(RootWord{}, RootWord::starting_in(epoch)).is_ok();
    }

    // Ends the look that the repair of a child left due.  False when none is due (the look of the first
    // take of foundation/alloc/Root.h).
    [[nodiscard]] static bool take_look_of_child(AllocRoot& root) noexcept {
        return root.state_.cas_acq_rel(RootWord::ready_with_look(), RootWord::ready()).is_ok();
    }

    // The state word of the root, for a wait that reads it with acquire.
    [[nodiscard]] static core::Atomic<RootWord> const& state_word(AllocRoot const& root) noexcept {
        return root.state_;
    }

    // A fresh slot of the heap table, built and started for a heap of the
    // node, or the refusal of a full table or of the memory of the slot (the
    // order of a claim).  The slot commits before the claim, so a refusal
    // takes no slot.  The swap keeps the count of the claimed slots at most
    // kHeapCount.
    [[nodiscard]] static core::Result<Built<HeapState, HeapSlotTag>, TakeRefusal> take_fresh(AllocRoot& root,
                                                                                             HeapNode node) noexcept {
        HeapSlots const& slots = *root.heap_slots_.get();
        std::uint32_t seen = root.claimed_heaps_.load_acquire();
        for (;;) {
            if (seen >= kHeapCount) return core::err(TakeRefusal{TakePart::heap_table_full, os::Errno::enomem});
            CRUCIBLE_TRY(committed,
                         slots.commit_through(RecordIndex{seen}).map_err(RefusedBy<TakePart::heap_memory>{}));
            static_cast<void>(committed);
            bool const is_taken = root.claimed_heaps_.cas_acq_rel(seen, seen + 1)
                                      .match([](core::Unit) noexcept { return true; },
                                             [&seen](core::CasRefusal<std::uint32_t> refusal) noexcept {
                                                 seen = refusal.observed;
                                                 return false;
                                             });
            if (is_taken) break;
        }
        HeapSlot const index = HeapSlot::check(seen).expect("the test above holds the slot below the count");
        // The slot of a heap is the record of its index in the heap table.
        Built<HeapState, HeapSlotTag> const built = slots.build(RecordIndex{seen});
        HeapStateDoor::start(slots.view(), built, heap_id_of(index), *root.host_source_.get(), node, root.live_look_(),
                             root.canary_address_);
        HeapStateDoor::name_built(*slots.view().at(built), root.last_built_);
        return built;
    }

    // The claim of a heap for a thread on the sentinel, on the node of its
    // CPU (the order of a claim), or its refusal.  The cell of the thread
    // names the heap after it.
    [[nodiscard]] static core::Result<core::Unit, TakeRefusal> claim(AllocRoot& root) noexcept {
        // A claim reads the canary first, so a child of a fork with no hook
        // empties the orphan stacks before a claim adopts a heap of a thread
        // that the child lacks.
        repair(root);
        HeapNode const node = node_of_caller();
        HeapSlots const& slots = *root.heap_slots_.get();
        FreshHeaps fresh{.root = root, .node = node};
        core::Option<RecordClaim<HeapState, HeapSlotTag>> claimed =
            claim_record(root.orphans_, slots.view(), fresh, os::NumaNodeId{node});
        if (claimed.is_none()) return core::err(fresh.refusal);
        Built<HeapState, HeapSlotTag> const built =
            static_cast<core::Option<RecordClaim<HeapState, HeapSlotTag>>&&>(claimed)
                .expect("the test above found a claim")
                .built;
        HeapState& heap = *slots.at(built);
        HeapStateDoor::hold(heap);
        static_cast<void>(root.live_heaps_.fetch_add_acq_rel(1));
        // The cell of the thread names the slot of its heap, which the heap
        // table keeps for the life of the process.
        tls_heap_ = &HeapStateDoor::front_of(heap);
        // A fresh heap has no chunk and an empty inbox, so it is settled too.
        HeapStateDoor::start_life(heap, *root.host_source_.get());
        return core::Unit{};
    }

    // The detach of the heap of the calling thread, if it holds one (the
    // life of a heap).  The cell names the sentinel before the thread gives the
    // heap up, so no later access of this thread reaches a heap that a
    // different thread can hold.
    static void detach(AllocRoot& root) noexcept {
        HeapState& heap = current_heap();
        if (is_sentinel(heap)) return;
        // A sealed heap on an orphan stack would give its seal to the next thread.  A
        // repair runs one time in each process, so no seal comes after these two calls.
        repair(root);
        keep_sealed_caller(root);
        HeapStateDoor::empty(heap, *root.host_source_.get());
        tls_heap_ = &sentinel_front_;
        HeapStateDoor::free_holder(heap);
        static_cast<void>(root.live_heaps_.fetch_sub_acq_rel(1));
        root.orphans_.push(root.heap_slots_.get()->view(), os::NumaNodeId{HeapStateDoor::node_of(heap)},
                           HeapSlotVoucher::built_of(HeapStateDoor::owner_entry(heap)));
    }

    // The take of a chunk of the host window for the claimed heap (the doors
    // of the window of foundation/alloc/Root.h), in the order of a
    // claim of foundation/alloc/Orphans.h: a dirty chunk of the node of the
    // heap, else a chunk past the claim index, else a dirty chunk of another
    // node.  A dirty chunk is committed, so it also serves a claim whose
    // commit the kernel refused.  The proof of the claim reads the chunk
    // source with no test of its fill.
    [[nodiscard]] static core::Result<OwnedChunk, TakeRefusal> claim_chunk(AllocRoot& root,
                                                                           ClaimedHeap const& heap) noexcept {
        ChunkOwner const owner = heap.owner();
        ChunkSource& source = *root.host_source_.get(heap);
        os::NumaNodeId const node{
            HeapStateDoor::node_of(*root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(owner)))};
        core::Option<OwnedChunk> dirty = source.take_dirty_chunk(node, owner);
        if (dirty.is_some()) return std::move(dirty).expect("the test above found a dirty chunk");
        return source.claim_chunk().match(
            [&source, owner](ClaimedChunk claim) noexcept -> core::Result<OwnedChunk, TakeRefusal> {
                return source.start_chunk(std::move(claim), owner);
            },
            [&source, node, owner](TakeRefusal refusal) noexcept -> core::Result<OwnedChunk, TakeRefusal> {
                return source.take_dirty_chunk_of_other_node(node, owner)
                    .match(
                        [](OwnedChunk remote) noexcept -> core::Result<OwnedChunk, TakeRefusal> { return remote; },
                        [refusal]() noexcept -> core::Result<OwnedChunk, TakeRefusal> { return core::err(refusal); });
            });
    }

    // The start of the record of a unit of a chunk of a heap (the doors of the
    // window of foundation/alloc/Root.h).
    [[nodiscard]] static SlabBuilt start_slab(AllocRoot& root, ClaimedHeap const& heap, OwnedChunk chunk,
                                              UnitIndex unit) noexcept {
        return root.host_source_.get(heap)->start_slab(chunk, unit);
    }

    // The give-back of runs of free pages of chunks of a heap (the doors of
    // the window of foundation/alloc/Root.h).
    [[nodiscard]] static os::DecommitRangeSet return_pages(AllocRoot& root, ClaimedHeap const& heap,
                                                           FreePages const& pages) noexcept {
        return root.host_source_.get(heap)->return_pages(pages);
    }

    static void tell_due_pages(AllocRoot& root, ClaimedHeap const& heap) noexcept {
        root.due_epoch_.tell(root.asked_epoch(heap));
    }

    [[nodiscard]] static bool has_box_purger(AllocRoot const& root, ClaimedHeap const& /*heap*/) noexcept {
        return root.box_chain_.is_open();
    }

    // The push of a full box of the heap onto the chain, or false when no purger serves it (the
    // chain of foundation/alloc/RunBox.h).
    [[nodiscard]] static bool push_box(AllocRoot& root, ClaimedHeap const& heap, BoxTurns& turns,
                                       BoxPlace place) noexcept {
        return root.box_chain_.try_push(turns, BoxName{heap.owner(), place});
    }

    // The call of the owner of a box that no purger served.
    [[nodiscard]] static RefusedRuns return_box(AllocRoot& root, ClaimedHeap const& heap, RunBox const& box) noexcept {
        BoxBatch batch{};
        static_cast<void>(batch.try_add_(box));
        return root.host_source_.get(heap)->return_pages(batch);
    }

    // The names of the boxes of one call, in the order of their runs.
    using BoxNames = core::FixedList<BoxName, kMaxFreeRuns>;

    // What one call for boxes does: it gives the frames back, or it offers them to the kernel (the visits of
    // foundation/alloc/HeapState.h).
    enum class BoxCall : std::uint8_t {
        decommit,
        offer
    };

    // One call for the boxes at the front of the chain, as many as fit into it (the boxes of
    // foundation/alloc/RunBox.h).  The boxes with no room stay in the rest, for the next call.  The
    // last call of a look tells if a box of the look came from a step that goes on.
    [[nodiscard]] static BoxService serve_boxes(AllocRoot& root,
                                                ChunkPurgeWriter<HostChunkPurge> const& /*writer*/) noexcept {
        if (!is_live(root)) return BoxService::found_none;
        BoxName next = root.box_rest_;
        if (next.is_none()) next = root.box_chain_.take_and_open();
        BoxBatch batch{};
        BoxNames served{};
        while (!next.is_none()) {
            RunBox& box = box_at(root, next);
            // The owner can push a cancelled box again after the start, so the link comes first.
            BoxName const after = box.state().next_in_chain();
            if (box.state().start_read() == BoxStart::started) {
                if (!batch.try_add_(box)) {
                    box.state().put_back();
                    break;
                }
                box.state().start_call();
                root.box_goes_on_ = root.box_goes_on_ || box.step_rest() == StepRest::more_chunks;
                static_cast<void>(served.append(next).expect("each box of a batch has a run"));
            }
            next = after;
        }
        root.box_rest_ = next;
        static_cast<void>(make_call(root, batch, served, BoxCall::decommit));
        if (!next.is_none()) return BoxService::has_rest;
        bool const goes_on = root.box_goes_on_;
        root.box_goes_on_ = false;
        if (goes_on) return BoxService::step_goes_on;
        return served.size() == 0 ? BoxService::found_none : BoxService::served_each;
    }

    // Gives the heap of the entry first and each one that was built before it to body with its owner entry, until body
    // gives false.  The result is the heap after the last one that body got, or none at the end.  It passes over a heap
    // that a repair sealed, and it reads nothing of its visits, because the thread of that heap can be in the middle of
    // their repair (keep_sealed_caller).  Complexity: O(n) for n heaps.
    template <class Body>
    static ChunkOwner for_heaps_from(AllocRoot& root, ChunkOwner first, Body const& body) noexcept {
        for (ChunkOwner next = first; next != ChunkOwner::none;) {
            ChunkOwner const owner = next;
            HeapState& heap = *root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(owner));
            next = HeapStateDoor::built_before(heap);
            if (route_of_give(root, owner) == GiveRoute::inbox && !body(heap, owner)) return next;
        }
        return ChunkOwner::none;
    }
    // The same for each heap of the process, from the last one that was built on.
    template <class Body>
    static void for_each_heap(AllocRoot& root, Body const& body) noexcept {
        static_cast<void>(for_heaps_from(root, root.last_built_.load_acquire(), body));
    }

    // The pages that the heaps at rest gave and that no thread can have written since.  Complexity: O(n) for the n
    // heaps of the process.
    [[nodiscard]] static std::uint64_t count_given_pages(AllocRoot& root) noexcept {
        std::uint64_t given = 0;
        for_each_heap(root, [&given](HeapState& heap, ChunkOwner) noexcept {
            given += HeapStateDoor::given_pages(heap);
            return true;
        });
        return given;
    }

    // The longest rest of less than bound flips among the heaps that want a visit of this reach in the epoch, or zero
    // for none.  Complexity: O(n) for the n heaps of the process.
    [[nodiscard]] static std::uint32_t longest_rest_below(AllocRoot& root, std::uint32_t epoch, VisitReach reach,
                                                          std::uint32_t bound) noexcept {
        std::uint32_t longest = 0;
        for_each_heap(root, [&longest, epoch, reach, bound](HeapState& heap, ChunkOwner) noexcept {
            std::uint32_t const rest = HeapStateDoor::rest_to_visit(heap, epoch, reach);
            if (rest < bound) longest = core::max(longest, rest);
            return true;
        });
        return longest;
    }

    // What the visit of one heap means for the other ones of the step.
    enum class VisitsOfStep : std::uint8_t {
        go_on,
        // The step has no room for the heap, so another step visits it.
        full,
        // The heaps gave each missing page, or the host has no barrier of the process.
        end,
    };

    // The most gates that the purger closes before one barrier of the process.  The barrier interrupts each CPU of the
    // program.  While memory is short, a busy thread can look at rest between two slow paths (the visits of
    // foundation/alloc/HeapState.h).  After the barrier, each such heap costs the purger some loads.
    static constexpr std::size_t kGatesOfBarrier = 64;
    using ClosedHeaps = core::ClosedGates<RestingHeap, kGatesOfBarrier>;

    // Closes the gate of the heap into the list.  A heap whose gate does not close stays out of it.  Complexity: O(1).
    static void close_heap(HeapState& heap, ChunkOwner owner, ClosedHeaps& closed) noexcept {
        CRUCIBLE_LET_ELSE(gate, HeapStateDoor::try_close_gate(heap), );
        closed.append(RestingHeap{.owner = owner}, std::move(gate));
    }

    // Closes the gate of each heap with that rest into the list, from the heap of the entry first on, until the list is
    // full.  The result is the heap after the last one that it asked, or none at the end.  The closure of the walk holds
    // the name of a heap and not the list, because a closure can use up a list that it holds by reference.
    // Complexity: O(n) for n heaps.
    [[nodiscard]] static ChunkOwner close_heaps_at_rest(AllocRoot& root, ChunkOwner first, std::uint32_t epoch,
                                                        VisitReach reach, std::uint32_t rest,
                                                        ClosedHeaps& closed) noexcept {
        ChunkOwner next = first;
        auto const is_other = [epoch, reach, rest](HeapState& heap) noexcept {
            return HeapStateDoor::rest_to_visit(heap, epoch, reach) != rest;
        };
        while (next != ChunkOwner::none && !closed.is_full()) {
            ChunkOwner resting = ChunkOwner::none;
            next = for_heaps_from(root, next, [&resting, &is_other](HeapState& heap, ChunkOwner owner) noexcept {
                if (is_other(heap)) return true;
                resting = owner;
                return false;
            });
            if (resting == ChunkOwner::none) break;
            close_heap(*root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(resting)), resting, closed);
        }
        return next;
    }

    // Runs one barrier on each running thread of the process, and then gives each heap of the list with its settled gate
    // to body.  False with no call of body when the host refuses the barrier, or a filter that came after the first one.
    // Complexity: one system call, and the calls of body.
    template <class Body>
    [[nodiscard]] CRUCIBLE_INLINE static bool has_settled_each(ClosedHeaps&& closed, Body const& body) noexcept {
        CRUCIBLE_LET_ELSE(barrier, os::register_process_barrier(), (std::move(closed).open_each(), false));
        return std::move(closed).try_settle_each(barrier, body);
    }

    // Visits heaps at rest until they gave each missing page, and makes the call for the boxes that a visit filled (the
    // visits of foundation/alloc/HeapState.h).  The census tells the pages that the heaps gave.  A step visits heaps
    // behind one barrier, and at most kVisitsOfStep of them that give pages.  The heap with the longest rest comes first,
    // because its thread wakes least likely soon.  The progress is carried after a visit, because other heaps can wait.
    // The step opens no chain, so no thread that is awake puts a box in front of these calls.  A host or a later
    // filter that refuses the barrier of the process ends the visits.  The purger passes over a heap that a repair
    // sealed, because its thread can be in the middle of a change, and over a heap whose thread is in a slow path.
    // So a step goes down through the rests, and it tries each heap one time at most.
    // Complexity: O(n) for the n heaps of the process and each rest of the step, one barrier for each kGatesOfBarrier
    // heaps that look at rest and are awake, and for each visit its bound and the calls for its boxes.
    [[nodiscard]] static PurgeStep visit_heaps_at_rest(AllocRoot& root,
                                                       ChunkPurgeWriter<HostChunkPurge> const& /*writer*/,
                                                       VisitReach reach, std::uint64_t missing) noexcept {
        PurgeStep step{.progress = PurgeProgress::flipped};
        if (missing == 0 || !is_live(root)) return step;
        // The heaps count the news that they hear of.  An awake thread reads no gate after another flip.
        std::uint32_t const epoch = root.host_source_.get()->told_epoch();
        std::uint32_t visits = 0;
        VisitsOfStep state = VisitsOfStep::go_on;
        auto const visit = [&root, &step, &missing, &visits, epoch,
                            reach](ChunkOwner owner, HeapStateDoor::SettledGate settled) noexcept {
            if (visits == kVisitsOfStep) {
                std::move(settled).open();
                return VisitsOfStep::full;
            }
            HeapState& heap = *root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(owner));
            VisitEnd const end = HeapStateDoor::visit(heap, epoch, reach, std::move(settled));
            // A heap with no visit has no box for a call, and it does not count, so stuck threads hold no flip.
            if (end == VisitEnd::not_run) return VisitsOfStep::go_on;
            step.progress = PurgeProgress::carried;
            core::ElementCount const pages = offer_boxes_of_visit(root, owner);
            // A visit with no page makes no call, so it does not count.
            if (pages.raw() != 0) ++visits;
            HeapStateDoor::add_given_pages(heap, pages);
            step.census.offered_pages = core::ElementCount{step.census.offered_pages.raw() + pages.raw()};
            missing = core::saturating_sub(missing, std::uint64_t{pages.raw()});
            return missing == 0 ? VisitsOfStep::end : VisitsOfStep::go_on;
        };
        // The step ends behind the first barrier with a visit, and the heaps of a later one wait for the next step.
        auto const has_room = [&step, &state]() noexcept {
            return state == VisitsOfStep::go_on && step.progress == PurgeProgress::flipped;
        };
        std::uint32_t rest = ~std::uint32_t{0};
        while (has_room()) {
            rest = longest_rest_below(root, epoch, reach, rest);
            if (rest == 0) break;
            ChunkOwner next = root.last_built_.load_acquire();
            while (has_room() && next != ChunkOwner::none) {
                ClosedHeaps closed{};
                next = close_heaps_at_rest(root, next, epoch, reach, rest, closed);
                if (closed.is_empty()) {
                    std::move(closed).open_each();
                    break;
                }
                bool const has_settled = has_settled_each(
                    std::move(closed), [&state, &visit](RestingHeap heap, HeapStateDoor::SettledGate settled) noexcept {
                        // The gate of a heap with no visit opens here.
                        if (state != VisitsOfStep::go_on) return std::move(settled).open();
                        state = visit(heap.owner, std::move(settled));
                    });
                if (!has_settled) state = VisitsOfStep::end;
            }
        }
        if (state == VisitsOfStep::full) step.progress = PurgeProgress::carried;
        if (state == VisitsOfStep::end) step.progress = PurgeProgress::flipped;
        return step;
    }

    // The visits of one step for the shortage of the process (MemoryShortage of foundation/alloc/Purge.h).  While memory
    // is free, a visit has no use, and it would move the records of the heap to the CPU of the purger.  Complexity: O(n)
    // for the n heaps of the process, and the visits.
    [[nodiscard]] static PurgeStep visit_for_shortage(AllocRoot& root,
                                                      ChunkPurgeWriter<HostChunkPurge> const& writer) noexcept {
        if (process_shortage.is_over() || !is_live(root)) return PurgeStep{.progress = PurgeProgress::flipped};
        std::uint64_t const missing = process_shortage.pages_to_offer(count_given_pages(root));
        PurgeStep const step = visit_heaps_at_rest(root, writer, VisitReach::whole_heap, missing);
        std::uint64_t const offered = step.census.offered_pages.raw();
        process_shortage.note_offered(offered);
        process_shortage.note_left(core::saturating_sub(missing, offered));
        return step;
    }

    // Offers the pages of the boxes that the last visit handed over, one call for both boxes when they fit, and gives
    // the count of the pages that the kernel can take now.  The thread of the heap can be awake again, and it waits
    // for a call only when it needs a page of it.  Complexity: at most one call for each box.
    [[nodiscard]] static core::ElementCount offer_boxes_of_visit(AllocRoot& root, ChunkOwner owner) noexcept {
        std::size_t offered = 0;
        for (bool has_box = true; has_box;) {
            BoxBatch batch{};
            BoxNames served{};
            for (BoxPlace const place : core::IndexRange<kBoxesOfHeap>{}) {
                BoxName const name{owner, place};
                RunBox& box = box_at(root, name);
                if (box.state().is_in_a_call() && batch.try_add_(box))
                    static_cast<void>(served.append(name).expect("a heap has fewer boxes than a batch has runs"));
            }
            has_box = served.size() != 0;
            offered += make_call(root, batch, served, BoxCall::offer).raw();
        }
        return core::ElementCount{offered};
    }

    // The one call for the runs of a batch, which are those of the served boxes in their order, with the count of
    // the pages that the kernel took or can take.  Each box gets its answer, and its owner can have it from then on.
    // Complexity: O(n) for n runs, and the call.
    [[nodiscard]] static core::ElementCount make_call(AllocRoot& root, BoxBatch const& batch, BoxNames const& served,
                                                      BoxCall call) noexcept {
        if (served.size() == 0) return core::ElementCount{std::size_t{0}};
        ChunkSource& source = *root.host_source_.get();
        // The pages of an offer are the ones of the ranges that the kernel got, because no frame tells of them.
        OfferAnswer const offer = call == BoxCall::offer ? source.offer_pages(batch) : OfferAnswer{};
        os::DecommitRangeSet const refused = call == BoxCall::offer ? offer.refused : source.return_pages(batch);
        std::size_t rank = 0;
        std::size_t returned = 0;
        for (BoxName const name : served) {
            RunBox& box = box_at(root, name);
            RefusedRuns of_box{};
            std::size_t place = 0;
            for (BoxedRun const& run : box.runs()) {
                if (refused.test(core::Index<kMaxFreeRuns>::mask(rank))) {
                    of_box.set(core::Index<kMaxFreeRuns>::mask(place));
                } else {
                    returned += run.count();
                }
                ++place;
                ++rank;
            }
            box.set_refused(of_box);
            box.state().end_call();
        }
        return call == BoxCall::offer ? offer.pages : core::ElementCount{returned};
    }

    // Leaves each box of the rest and of the chain to its owner, and closes the chain.
    static void close_boxes(AllocRoot& root, ChunkPurgeWriter<HostChunkPurge> const& /*writer*/) noexcept {
        if (!is_live(root)) return;
        leave_boxes(root, root.box_rest_);
        root.box_rest_ = BoxName{};
        root.box_goes_on_ = false;
        leave_boxes(root, root.box_chain_.take_and_close());
    }

    // The give-back of chunks of a live heap with no live block (the doors of the
    // window of foundation/alloc/Root.h).
    static void give_chunks(AllocRoot& root, ClaimedHeap const& heap, core::View<OwnedChunk const> chunks) noexcept {
        os::NumaNodeId const node{
            HeapStateDoor::node_of(*root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(heap.owner())))};
        std::size_t next = 0;
        root.host_source_.get(heap)->release_chunks(node, [&chunks, &next] noexcept {
            using Next = core::Option<OwnedChunk>;
            if (next == chunks.size()) return Next{core::none};
            return Next::some(*chunks.get(next++).expect("a position below the count holds a chunk"));
        });
    }

    [[nodiscard]] static core::ElementCount claimed_chunks(AllocRoot& root, ClaimedHeap const& heap) noexcept {
        return root.host_source_.get(heap)->claimed_chunks();
    }

    // The span source of the process, after the init.
    [[nodiscard]] static SpanSource& spans(AllocRoot& root) noexcept { return *root.spans_.get(); }

    // One step of the purge of the host, after the init, for the one purger of the
    // host (the purge of the host).  The three sources flip in one call.  A carried step
    // of the large blocks or of the spans takes no step of the next source, and a carried
    // step of the chunks flips none.  The sources before it have nothing old then, so the
    // next step finds nothing in them and goes on with the chunks.  A page is due only in a
    // period that the heaps heard of.
    [[nodiscard]] static PurgeStep purge_host(AllocRoot& root, FlipNews news,
                                              ChunkPurgeWriter<HostChunkPurge> const& chunk_writer,
                                              SpanPurgeWriter<HostChunkPurge> const& span_writer) noexcept {
        PurgeStep const blocks = process_large_blocks.purge_old(span_writer);
        process_shortage.note_returned(blocks.census.returned_bytes);
        if (blocks.progress == PurgeProgress::carried) return blocks;
        PurgeStep spans = root.spans_.get()->purge_older(span_writer);
        process_shortage.note_returned(spans.census.returned_bytes);
        spans.census = add_census(blocks.census, spans.census);
        if (spans.progress == PurgeProgress::carried) return spans;
        // The heaps at rest come before the chunks, because the step of the chunks flips.
        PurgeStep visits = visit_for_shortage(root, chunk_writer);
        visits.census = add_census(spans.census, visits.census);
        if (visits.progress == PurgeProgress::carried) return visits;
        PurgeStep const chunks = root.host_source_.get()->purge_step(chunk_writer);
        process_shortage.note_returned(chunks.census.returned_bytes);
        bool is_due = false;
        if (chunks.progress == PurgeProgress::flipped) {
            process_large_blocks.flip(span_writer);
            root.spans_.get()->flip(span_writer);
            // One thread with a filter can have refused the call for many ranges for each thread.
            os::ask_again_for_ranges();
            if (news == FlipNews::heaps_too) is_due = root.due_epoch_.is_due(ask_heaps(root, chunk_writer));
        }
        return PurgeStep{
            .census = add_census(visits.census, chunks.census), .progress = chunks.progress, .has_due_pages = is_due};
    }

    // One step of the visits for the pages that stand ready before a hit, for the one purger of the host.
    [[nodiscard]] static PurgeStep offer_ready(AllocRoot& root, core::ElementCount pages,
                                               ChunkPurgeWriter<HostChunkPurge> const& writer) noexcept {
        return visit_heaps_at_rest(root, writer, VisitReach::upper_half, pages.raw());
    }

private:
    // The box with a name of the chain.  The slot of a heap stays mapped for the life of the process,
    // also when its thread ended.
    [[nodiscard]] static RunBox& box_at(AllocRoot& root, BoxName name) noexcept {
        return HeapStateDoor::box_of(*root.heap_slots_.get()->view().at(HeapSlotVoucher::built_of(name.heap())),
                                     name.place());
    }

    static void leave_boxes(AllocRoot& root, BoxName next) noexcept {
        while (!next.is_none()) {
            BoxTurns& turns = box_at(root, next).state();
            next = turns.next_in_chain();
            turns.leave_to_owner();
        }
    }

    // The fresh slots of the heap table for a claim on the node (the
    // FreshRecords of foundation/alloc/Orphans.h).  refusal holds why the
    // last take gave none.
    struct FreshHeaps {
        AllocRoot& root;
        HeapNode node;
        TakeRefusal refusal{TakePart::heap_table_full, os::Errno::enomem};

        [[nodiscard]] core::Option<Built<HeapState, HeapSlotTag>> take() noexcept {
            using Slot = core::Option<Built<HeapState, HeapSlotTag>>;
            return take_fresh(root, node)
                .match([](Built<HeapState, HeapSlotTag> built) noexcept { return Slot::some(built); },
                       [this](TakeRefusal refused) noexcept {
                           refusal = refused;
                           return Slot{core::none};
                       });
        }
    };
};

core::Result<OwnedChunk, TakeRefusal> claim_window_chunk_(ClaimedHeap const& claimed) noexcept {
    return RootDoor::claim_chunk(alloc_root_, claimed);
}

SlabBuilt start_window_slab_(ClaimedHeap const& claimed, OwnedChunk chunk, UnitIndex unit) noexcept {
    return RootDoor::start_slab(alloc_root_, claimed, chunk, unit);
}

os::DecommitRangeSet return_window_pages_(ClaimedHeap const& claimed, FreePages const& pages) noexcept {
    return RootDoor::return_pages(alloc_root_, claimed, pages);
}

void give_window_chunks_(ClaimedHeap const& claimed, core::View<OwnedChunk const> chunks) noexcept {
    RootDoor::give_chunks(alloc_root_, claimed, chunks);
}

void tell_due_pages_(ClaimedHeap const& claimed) noexcept { RootDoor::tell_due_pages(alloc_root_, claimed); }

bool has_box_purger_(ClaimedHeap const& claimed) noexcept { return RootDoor::has_box_purger(alloc_root_, claimed); }

bool push_run_box_(ClaimedHeap const& claimed, BoxTurns& turns, BoxPlace place) noexcept {
    return RootDoor::push_box(alloc_root_, claimed, turns, place);
}

RefusedRuns return_boxed_pages_(ClaimedHeap const& claimed, RunBox const& box) noexcept {
    return RootDoor::return_box(alloc_root_, claimed, box);
}

core::ElementCount claimed_window_chunks_(ClaimedHeap const& claimed) noexcept {
    return RootDoor::claimed_chunks(alloc_root_, claimed);
}

core::Option<EnvelopeBuilt> claim_envelope_() noexcept { return RootDoor::claim_envelope(alloc_root_); }

EnvelopeView envelope_view_() noexcept { return RootDoor::envelope_view(alloc_root_); }

SlabView window_slab_view_() noexcept { return RootDoor::slab_view(alloc_root_); }

bool is_window_at_reserve_() noexcept { return RootDoor::is_window_at_reserve(alloc_root_); }

void push_to_inbox_(ChunkOwner owner, EnvelopeLease envelope) noexcept {
    RootDoor::push_to_inbox(alloc_root_, owner, static_cast<EnvelopeLease&&>(envelope));
}

void push_run_to_inbox_(ChunkOwner owner, ReturnedBlock newest, AddressWord oldest) noexcept {
    RootDoor::push_run_to_inbox(alloc_root_, owner, newest, oldest);
}

core::Result<NodeSpan, AllocError> take_process_span_(SpanRequest request) noexcept {
    CRUCIBLE_TRY(started,
                 try_ensure_root().map_err([](TakeRefusal refusal) noexcept { return alloc_error_of(refusal); }));
    static_cast<void>(started);
    return RootDoor::spans(alloc_root_).take(request);
}

// GCC 16 at -O3 suggests the attribute returns_nonnull for this body, but
// the function gives a reference, and GCC refuses that attribute on such a
// function.  So the suggestion is a defect of the compiler and not of the
// code, and it is off for this body.  src/foundation/os/Heap.cpp turns off
// the same suggestion for the same reason: a defect of GCC 16.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsuggest-attribute=returns_nonnull"
SpanSource& process_span_source_() noexcept {
    ensure_root();
    return RootDoor::spans(alloc_root_);
}
#pragma GCC diagnostic pop

void repair_after_fork_() noexcept {
    AllocRoot& root = alloc_root_;
    if (!root.is_ready()) return;
    RootDoor::repair(root);
}

GiveRoute route_of_give_(ChunkOwner owner) noexcept { return RootDoor::route_of_give(alloc_root_, owner); }

void keep_sealed_caller_() noexcept { RootDoor::keep_sealed_caller(alloc_root_); }

void count_dropped_blocks_(EnvelopeWords words) noexcept {
    RootDoor::count_dropped(alloc_root_, std::uint64_t{words.raw()});
}

namespace {

// A start of another fork epoch: its thread is not in this process, so the
// init never ends here (the init after a fork of foundation/alloc/Root.h).
[[noreturn]] CRUCIBLE_COLD void die_start_left_by_fork(os::ForkEpoch start_epoch, os::ForkEpoch epoch) noexcept {
    core::fatal("foundation: this process is a child of a fork that ran while another thread started the root of "
                "the allocator, at the fork epoch {} of the start and {} of this process.  That thread is not in "
                "this process, so the init never ends here.  Start the root before the fork, such as with one "
                "allocation on the thread that forks",
                start_epoch.raw(), epoch.raw());
}

}  // namespace

core::Result<core::Unit, TakeRefusal> start_root_() noexcept {
    AllocRoot& root = alloc_root_;
    if (RootDoor::take_look_of_child(root)) {
        process_held_memory.look_at_limit();
        return core::Unit{};
    }
    // The arm comes before a read of the state word, so a fork after the read
    // raises the epoch of the child (the init after a fork).
    CRUCIBLE_TRY(armed, os::arm_fork_epoch().map_err(RefusedBy<TakePart::fork_handlers>{}));
    static_cast<void>(armed);
    // The epoch of the calling thread stays the same during the call, because
    // a fork of another thread makes a child in which this thread does not
    // run.
    os::ForkEpoch const epoch = os::current_fork_epoch();
    for (;;) {
        if (RootDoor::claim_start(root, epoch)) return RootDoor::start(root);
        // The thread that claimed the start runs in this process, or a fork
        // left its start in the parent.  The wait ends when the word leaves
        // the start of that thread.  It backs off and counts each sign of a
        // lost core for SpinSite::root_start (back_off_until of
        // foundation/os/WaitEngine.h).
        RootWord seen{};
        auto const has_settled = [&word = RootDoor::state_word(root), &seen, epoch]() noexcept {
            seen = word.load_acquire();
            return seen != RootWord::starting_in(epoch);
        };
        os::BackOffTurns backoff = os::BackOffTurns::first();
        os::WaitEngine::back_off_until(os::SpinSite::root_start, backoff, has_settled);
        if (seen.is_ready()) return core::Unit{};
        if (seen.state() == RootState::starting) [[unlikely]] {
            die_start_left_by_fork(seen.epoch(), epoch);
        }
        // The host refused a part to the thread that started the root, so the
        // word is empty again, and this thread starts the root itself.  Each
        // turn of the loop ends the call of one other thread, which returned
        // its own refusal, so the loop ends.
    }
}

void start_root_or_end_() noexcept {
    start_root_().match([](core::Unit) noexcept {}, [](TakeRefusal refusal) noexcept { die_take_refused(refusal); });
}

namespace {

// The exit hook of a thread: it detaches the heap of the thread, and a later claim
// of the thread registers the hook again.  After a body that returned, the duty
// detached the heap already.  A body that ended its thread inside a HeapScope left
// the scope open for ever, so its heap stays held.
void detach_at_thread_exit() noexcept {
    if (current_heap().has_open_scope()) return;
    RootDoor::detach(alloc_root_);
    tls_heap_end_ = ThreadHeapEnd::none;
}

// Registers the exit hook for a claim of a thread.  A thread with a duty goes on
// with no hook when the C library refuses it, because a body that returns ends the
// duty itself.
[[nodiscard]] core::Result<core::Unit, TakeRefusal> register_exit_detach() noexcept {
    if (tls_heap_end_ == ThreadHeapEnd::exit_hook) return core::Unit{};
    core::Result<core::Unit, os::Errno> registered =
        os::run_at_thread_exit(os::ThreadExitPlace::heap, &detach_at_thread_exit);
    if (tls_heap_end_ == ThreadHeapEnd::duty) return core::Unit{};
    CRUCIBLE_TRY(hooked, std::move(registered).map_err(RefusedBy<TakePart::thread_exit_hook>{}));
    static_cast<void>(hooked);
    tls_heap_end_ = ThreadHeapEnd::exit_hook;
    return core::Unit{};
}

}  // namespace

core::Result<core::Unit, TakeRefusal> try_claim_calling_heap_() noexcept {
    if (!is_sentinel(current_heap())) return core::Unit{};
    CRUCIBLE_TRY(started, try_ensure_root());
    static_cast<void>(started);
    // The hook comes before the claim, so no claimed heap lacks its detach.
    CRUCIBLE_TRY(registered, register_exit_detach());
    static_cast<void>(registered);
    return RootDoor::claim(alloc_root_);
}

}  // namespace foundation::alloc::detail

namespace foundation::alloc {

RefusalText refusal_text_of(TakeRefusal refusal) noexcept {
    RefusalText text{};
    core::TextView const error = core::enum_name_text(refusal.error);
    // Each text of a part of the root ends with this remedy.
    constexpr core::TextView limit_remedy{
        "Raise the address-space limit of the process (ulimit -v), and start it again"};
    // Each text of refused memory ends with this one.  A commit changes the
    // access of a part of a map, so the kernel also refuses it at the most maps
    // of a process.
    constexpr core::TextView memory_remedy{"Raise the limit of committed memory of the host (vm.overcommit_memory) or "
                                           "vm.max_map_count, or lower the memory of the process"};
    switch (refusal.part) {
        case TakePart::fork_handlers:
            static_cast<void>(core::format(text,
                                           "the C library refused the fork handlers of the allocator, with {}, so a "
                                           "child of a fork would read the heaps of threads that it lacks",
                                           error));
            return text;
        case TakePart::window:
            static_cast<void>(core::format(text,
                                           "the kernel refused each size of the window of the allocator, down to 1 GiB "
                                           "of address space, the last with {}.  Raise the address-space limit of the "
                                           "process (ulimit -v), the limit of committed memory of the host "
                                           "(vm.overcommit_memory) or vm.max_map_count, and start it again",
                                           error));
            return text;
        case TakePart::heap_table:
            static_cast<void>(core::format(text,
                                           "the kernel gave no address space for the heap table of the allocator of {} "
                                           "bytes, with {}.  {}",
                                           detail::kHeapTableBytes.raw(), error, limit_remedy));
            return text;
        case TakePart::span_registry:
            static_cast<void>(core::format(text,
                                           "the kernel gave no address space for the registry of the spans of the "
                                           "allocator of {} records, with {}.  {}",
                                           kProcessSpanRecords, error, limit_remedy));
            return text;
        case TakePart::envelope_table:
            static_cast<void>(core::format(text,
                                           "the kernel gave no address space for the envelope table of the allocator "
                                           "of {} bytes, with {}.  {}",
                                           kEnvelopeTableBytes, error, limit_remedy));
            return text;
        case TakePart::fork_canary:
            static_cast<void>(core::format(text,
                                           "the kernel refused the page of the fork canary of the allocator or its "
                                           "MADV_WIPEONFORK, with {}.  The allocator needs Linux 4.14 or a later "
                                           "version",
                                           error));
            return text;
        case TakePart::thread_exit_hook:
            static_cast<void>(
                core::format(text,
                             "the C library got no memory for the hook that ends the heap of a thread at "
                             "the end of the thread, with {}, so the heap would stay held for the life "
                             "of the process.  The hook needs memory only when the process made 32 thread "
                             "keys before the base.  {}",
                             error, memory_remedy));
            return text;
        case TakePart::heap_table_full:
            static_cast<void>(core::format(text,
                                           "the heap table of the allocator holds {} heaps, and a live thread holds "
                                           "each one, so the thread gets no heap.  Lower the count of the live threads "
                                           "of the process",
                                           kHeapCount));
            return text;
        case TakePart::heap_memory:
            static_cast<void>(core::format(text,
                                           "the kernel refused the memory of the state of one more heap, with {}.  {}",
                                           error, memory_remedy));
            return text;
        case TakePart::window_full:
            static_cast<void>(core::format(text,
                                           "the window of the allocator holds no free chunk: a claim took each of its "
                                           "{} chunks.  The window is the address-space limit of the allocator.  {}",
                                           alloc_root_.window(kHostWindow).chunk_count(), limit_remedy));
            return text;
        case TakePart::chunk_memory:
            static_cast<void>(core::format(
                text, "the kernel refused the memory of a chunk of the allocator, with {}.  {}", error, memory_remedy));
            return text;
        case TakePart::chunk_records:
            static_cast<void>(core::format(
                text, "the kernel refused the memory of the records of a chunk of the allocator, with {}.  {}", error,
                memory_remedy));
            return text;
        case TakePart::span_memory:
            static_cast<void>(core::format(text,
                                           "the host gave no memory for a block of more than 2 MiB.  Raise the "
                                           "address-space limit of the process (ulimit -v) or the limit of committed "
                                           "memory of the host (vm.overcommit_memory), or lower the memory of the "
                                           "process"));
            return text;
        case TakePart::span_table:
            static_cast<void>(core::format(text,
                                           "the kernel gave no address space for the table of {} bytes that names each "
                                           "block of more than 2 MiB.  {}",
                                           kSpanUnitTableBytes, limit_remedy));
            return text;
        default:
            break;
    }
    core::unreachable();
}

void die_take_refused(TakeRefusal refusal) noexcept {
    RefusalText const text = refusal_text_of(refusal);
    core::fatal("foundation: {}", text.view());
}

SpanCounts process_span_counts() noexcept {
    ensure_root();
    return detail::RootDoor::spans(alloc_root_).counts();
}

HeapState& detail::claim_calling_heap_() noexcept {
    try_claim_calling_heap_().match([](core::Unit) noexcept {},
                                    [](TakeRefusal refusal) noexcept { die_take_refused(refusal); });
    return current_heap();
}

ThreadHeapDuty begin_thread_heap() noexcept {
    CRUCIBLE_FATAL_INVARIANT(tls_heap_end_ == ThreadHeapEnd::none && is_sentinel(current_heap()));
    tls_heap_end_ = ThreadHeapEnd::duty;
    return ThreadHeapDuty{};
}

void ThreadHeapDuty::end() && noexcept {
    CRUCIBLE_FATAL_INVARIANT(tls_heap_end_ == ThreadHeapEnd::duty);
    detail::RootDoor::detach(alloc_root_);
    tls_heap_end_ = ThreadHeapEnd::none;
}

// The exit hook of the heap ends the duty of a body that claimed a heap, so the state is
// none behind the hooks.  A thread with a hook of its own holds no duty.
void restart_heap_duty() noexcept {
    CRUCIBLE_FATAL_INVARIANT(tls_heap_end_ != ThreadHeapEnd::exit_hook);
    detail::RootDoor::detach(alloc_root_);
    tls_heap_end_ = ThreadHeapEnd::duty;
}

PurgeStep HostChunkPurge::step_(FlipNews news) noexcept {
    // A process with no ready root holds no dirty chunk and no span, so each
    // generation is empty, and the step flips as a step over empty generations
    // does.  A carried step would ask for the next one at once.
    if (!alloc_root_.is_ready()) return PurgeStep{.progress = PurgeProgress::flipped};
    // Only the door of the one purger of the host reaches this member, so the
    // proofs name the one purger of the two sources.
    ChunkPurgeWriter<HostChunkPurge> const chunk_writer{};
    SpanPurgeWriter<HostChunkPurge> const span_writer{};
    return detail::RootDoor::purge_host(alloc_root_, news, chunk_writer, span_writer);
}

PurgeStep HostChunkPurge::offer_ready_(core::ElementCount pages) noexcept {
    if (!alloc_root_.is_ready()) return PurgeStep{.progress = PurgeProgress::flipped};
    ChunkPurgeWriter<HostChunkPurge> const writer{};
    return detail::RootDoor::offer_ready(alloc_root_, pages, writer);
}

void HostChunkPurge::tell_period_() noexcept {
    if (!alloc_root_.is_ready()) return;
    ChunkPurgeWriter<HostChunkPurge> const writer{};
    detail::RootDoor::tell_period(alloc_root_, writer);
}

BoxService HostChunkPurge::serve_boxes_() noexcept {
    if (!alloc_root_.is_ready()) return BoxService::found_none;
    ChunkPurgeWriter<HostChunkPurge> const writer{};
    return detail::RootDoor::serve_boxes(alloc_root_, writer);
}

void HostChunkPurge::close_boxes_() noexcept {
    if (!alloc_root_.is_ready()) return;
    ChunkPurgeWriter<HostChunkPurge> const writer{};
    detail::RootDoor::close_boxes(alloc_root_, writer);
}

}  // namespace foundation::alloc
