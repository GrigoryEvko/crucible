#pragma once

// The one state of the allocator of the base for the process: the root
// (the root).
//
//   AllocRoot        the state word, the table of the windows, the host
//                    window, the heap table (the heap table) and the span
//                    source of the process
//   alloc_root_      the root of the process
//   try_ensure_root()
//                    initializes the root at its first use, or gives the part
//                    that the host refused, and reads one state word after it
//   ensure_root()    the same, and a refusal ends the process
//   begin_thread_heap()
//                    the duty of a thread of the thread door of fixy to end
//                    its heap, with the claim of the heap
//   std::move(duty).end()
//                    detaches the heap of the thread, whole, onto the orphan
//                    stack of its node (the life of a heap)
//   tls_heap_end_    the door that ends the heap of each thread: the duty,
//                    the exit hook of a foreign thread, or none yet
//   HostChunkPurge::step_()
//                    one step of the purge of the free spans and of the older
//                    dirty generation of the host source, for the one purger of the
//                    host (the purge of the host).  foundation/alloc/Purge.h declares
//                    it, so a purger reads no header of the heap
//
// Root
//   libfoundation.a links into each shared library of the product, and the
//   tree hides each symbol, so a variable of a source file would exist one
//   time in each library.  So the allocator keeps no state in a source file.
//   Each mutable word is reachable from four objects, each inline, constinit
//   and CRUCIBLE_PROCESS_WIDE: alloc_root_ and tls_heap_end_ of this header,
//   sentinel_heap_ of foundation/alloc/HeapState.h, and tls_heap_ of
//   foundation/alloc/HeapFront.h.  sentinel_front_, beside the cell, has the
//   same three marks, and no thread writes it.
//
//   The root starts as zero bytes.  Its first use initializes it behind one
//   state word: the first thread moves the word from empty to starting, and
//   reserves each part into a local owner: the host window through the
//   window door, the heap table, the registry of the span source
//   (foundation/alloc/Spans.h), the envelope table and the page of the
//   canary.  Then it moves the parts into the root, writes the record of the
//   window into the host slot of the table and the chunk map into the
//   sentinel, and publishes the word as ready with release.  Each other
//   thread backs off until it reads ready with acquire, and it
//   counts each sign of a lost core for SpinSite::root_start (back_off_until
//   of foundation/os/WaitEngine.h).  The process holds
//   the host window to its end: it is in an Immortal of foundation/core, so
//   no destructor unmaps it while code at the end of the process still frees
//   blocks.
//
//   No fast path reads the window through the root.  A heap holds a copy of
//   the chunk map, the base and the views of the records in its HeapState,
//   and the root is read only at the init, at a claim, and in the four doors
//   of the window: the take of a chunk, its give-back, the start of a slab
//   record, and the claim index for the census.
//
// Window and its room
//   The window door gives the largest size of its ladder that the address
//   space holds.  Under a limit of the address space (ulimit -v), that size
//   can leave no room for the tables of the root, or for the spans and the
//   mappings of the process, such as the storages of a tensor library.  So the
//   start keeps a window only when each table has its place and the address
//   space still holds a second range of the size of the window.  Else it
//   unmaps the parts and takes the next smaller size.  The window then takes
//   at most half of the room that the start found.  The smallest size, 1 GiB,
//   needs no second range: a process with so little room takes what is there.
//
// Refused start
//   The host can refuse a part of the root at the smallest window, for example
//   under a limit of the address space.  The start then unmaps each part that
//   it got, stores the word as empty, and gives the refusal
//   (foundation/alloc/TakeRefusal.h).
//   No field of the root changed, so the next use starts the root again.  A
//   thread that waited for that start reads empty and starts the root
//   itself, and it gives its own refusal.  A plain take ends the process with
//   the text of the refusal, and a take that can fail gives its error.  The
//   start registers its fork hooks as its last step, after each part, so the
//   process holds one row of them.
//
// Heap table
//   The root owns one reservation for the HeapState of each heap, apart from
//   the metadata region of each window (the decision of 2026-11-20): one
//   table and one id space hold the host heaps and the device heaps, with no
//   change to the layout of a window.  Slot S holds the heap of the id S + 1,
//   kHeapSlotBytes after slot S - 1, so the ids are 1 to 65,532, and the
//   three values after them stay the entries of a dirty chunk and of a chunk
//   of a span.  A guard of
//   kHeapTableGuardBytes with no access lies before the first slot and after
//   the last.  The init of the root reserves the table, and it commits
//   nothing.
//
//   A slot holds the HeapState and then, in the tail of the record, the bin
//   stacks of its heap (the tail of foundation/alloc/Records.h).  The slots
//   are the records of a RecordTable whose tag names the slot as its stride,
//   so the table holds the one placement new of a HeapState, and the claim
//   casts no address.  A slot is 20 KiB, five pages (the decision
//   of 2026-11-21): the stacks take 13,760 bytes, the HeapState with the
//   outbox and the inbox of the remote free and the ids of its slab heaps
//   takes 5,824 bytes, and the two boxes of the heap take 832 of the last 896
//   bytes (foundation/alloc/RunBox.h).  So the
//   slots of the table take 1.25 GiB of address space, and a step of 2 MiB
//   holds 102 slots.  A slot is a whole count of pages, so no two heaps share
//   a page, and the first touch of the owner thread puts each page of its
//   heap on its node.  Under AddressSanitizer the page source maps the table
//   through the C library (the sanitizers of foundation/os/PageSource.h), and
//   the table lives in an Immortal, so no end of the process unmaps it.
//
//   A claim takes an orphan heap of the node of its CPU first, then a fresh
//   slot, and an orphan of another node only when no fresh slot remains (the
//   order of a claim of foundation/alloc/Orphans.h).  A fresh claim commits
//   the next slot: the table commits its slots from its front in steps of
//   kHeapTableStepBytes, up to the end of the step of the slot (the commit of
//   foundation/alloc/RecordTable.h).  Then it takes the slot with a
//   compare-and-swap below the count of the table, and builds the HeapState
//   in the slot.
//   The claim then writes the chunk map, the base, the bytes and the views
//   of the records of the host window, the entry of its id, its node, and
//   the three addresses of each bin.  It writes no word of the bin stacks.
//   Each claim then takes the holder of the heap for the thread, and writes
//   the cell of the thread.  A commit that the kernel refuses, such as enomem
//   under strict overcommit, takes no slot, and the claim then takes an
//   orphan of another node.  With no such orphan, the claim gives the
//   refusal: heap_memory with the error, or heap_table_full when a claim took
//   each slot.
//
// Life of a heap
//   A thread of the thread door of fixy holds a ThreadHeapDuty for the time
//   of its body, and the end of the duty detaches its heap.  Each thread, also a
//   thread of the host of the vessel, registers the exit hook of
//   foundation/os/ThreadExit.h at its first claim, and the hook detaches the
//   heap that the thread still holds at its end.  So a body that ends its thread
//   itself, through pthread_exit or a cancel, gives its heap back too.  Only a
//   thread that ends inside a HeapScope keeps its heap held, because the scope of
//   its lost frame never ends.
//   The hook comes before the claim.  For a thread with no duty, a refusal of the
//   hook is the refusal of the claim, because a heap that no detach frees is lost
//   for the life of the process.  A thread with a duty goes on.  A claim that gets
//   the hook and no heap keeps the hook for its next claim, and the hook of a
//   thread with no heap does nothing.  A refused take gives its error or ends the
//   process, and a refused release goes on with no heap (release_with_a_claim_
//   of foundation/alloc/HeapState.h).
//   A destructor of a different thread key can claim a heap after the hook ran,
//   and the hook then runs again.  The C library goes through the keys at most
//   kThreadExitRounds times, which is 4 for glibc.  So a heap of a claim after the
//   hook of the last round is lost for the life of the process (the uses after the
//   hooks of foundation/os/ThreadExit.h).
//   The detach gives each chunk with no live block to the chunk source (the
//   empty chunks of foundation/alloc/HeapState.h), and puts the heap on the
//   orphan stack of the node of its first claim.  The next claim of that node
//   takes the heap, drains its inbox, and gives the chunks that this emptied
//   to the source too.  live_heaps()
//   counts the held heaps.  The heap table thus bounds the live threads, not
//   the threads in the life of the process.
//
//   The heap slot voucher of src/foundation/alloc/Root.cpp gives the Built of
//   the slot of a heap from its owner entry: a claim built the slot before
//   it wrote the entry, so the entry is the fact of the build.
//
// Purge of the host
//   The dirty chunks of the host source have two generations, and a claim of a
//   chunk takes a chunk at rest first (the chunks at rest of
//   foundation/alloc/Window.h).  Each step of HostChunkPurge gives the pages
//   of the older generation back to the kernel, in a bounded step.  The same steps
//   purge the free granules of the large blocks and the free spans, which have two
//   generations of their own (the purge of foundation/alloc/LargeBlocks.h and of
//   foundation/alloc/Spans.h), and the three flip together.  Then the step
//   tells the epoch to the heaps, with one write to the word of the look.  The step
//   is a private member, and its one friend is the door of the purger of
//   fixy/os/ChunkPurger.h.  That purger holds the singleton claim of its tag,
//   so the process has one purger of the host at a time.  A step reads the
//   state word and makes no root.  So a process that takes no block of the
//   allocator reserves no window, also when a purger runs in it.
//
//   A purger that serves the boxes also gives the free pages of the slow heaps back,
//   and the call of the kernel is then no wait of a take (foundation/alloc/RunBox.h).
//
//   No thread of the allocator purges.  The publish stage of the background
//   thread holds the purger of the process.  A process with no pipeline has no
//   purger, unless it mints the one of fixy/os/ChunkPurger.h.  With no purger the
//   epoch never flips, so no chunk and no page goes back to the kernel.
//
//   With a purger, a chunk that a heap gave up and a free span go back after one to two
//   decay times.  A free page of a heap can go from the second flip after its last use
//   on.  When its heap gives its chunk up between the two flips, the page goes at the
//   third one, because the source keeps one age for a whole chunk.  The slices of a
//   page step come with the slow paths of the heap, so the last page of a large heap
//   goes later.  This memory stays:
//     - Each free span of huge pages that a broker booked (the huge stacks of
//       foundation/alloc/Spans.h).
//     - The blocks in the bins of a thread that sleeps, also in foreign code.  It
//       runs no tick and no page step, and the purger gives its free pages back in
//       its place (the visits of foundation/alloc/HeapState.h).  A thread that
//       computes with no slow path and no task boundary counts as one that sleeps.
//     - The free pages of such threads on a host that refuses the barrier of the
//       process.
//     - The blocks that other threads freed into an orphan, until a claim
//       adopts it.
//     - Each page of the envelope table that a claim wrote.  An empty envelope
//       stays a spare of a heap.  The bound for each heap is in the few words of
//       foundation/alloc/Envelope.h: 256 KiB, and 32 bytes for each block that
//       waited for its owner.
//
// Init after a fork
//   A child of a fork holds only the thread that called fork.  A fork while
//   a thread of another process started the root leaves a child whose word
//   reads starting, with no thread that publishes ready.  So each thread arms
//   the fork epoch of foundation/os/Fork.h before it reads the word, and the
//   start stores the epoch of its process in the word.  A thread that reads
//   a start of another epoch ends the process with a report, and never
//   spins.  The vessel and the child door start the root under Init, before
//   a second thread exists, so only a test that takes the lazy init and
//   forks reaches the report.  A refused arm is a refused start, because a
//   fork could then leave a child that spins.
//
// Repair after a fork
//   A heap of a thread that the child lacks can be in the middle of a change
//   of its owner, so the child never reads it.  The init maps one page with
//   MADV_WIPEONFORK and writes the live word to it, and a child reads zero
//   there.  The live word also holds the epoch of the purge, so one read tells a
//   heap of a fork and of a flip (the look of foundation/alloc/Purge.h).  The
//   repair runs at the first read of zero: the child hook of the
//   root runs it at once after a fork of the C library, and each slow path
//   of a heap reads the canary for a fork with no hook.  The fast paths read
//   no canary: they touch only the heap of the calling thread.  One thread
//   takes the repair with a compare-and-swap of the word, and a thread that
//   reads the repair in progress waits for the live word, because the
//   repairing thread is in its process.  A purger of the child makes no
//   repair, because it can hold no heap, and the repair would then seal the
//   heap of the thread that forked.
//
//   The repair seals each slot that a claim took, but the heap of the
//   calling thread: the root keeps the count of the taken slots and the
//   kept heap, one word each, so the seal writes no slot.  It empties the
//   orphan stacks, so no claim adopts a sealed heap, and a fresh claim takes
//   a slot past the seal.  The held heaps are then the kept heap alone.  A
//   free into a sealed heap drops its blocks and counts them in
//   dropped_blocks(), and a return to a sealed origin stays a spare.  The
//   memory of a sealed heap stays mapped until the child ends or calls
//   exec.
//
//   It also empties the chain of the boxes and closes it, because the purger of the
//   parent ends no call here.  The count of the repairs tells each heap that its box
//   is one of the parent (the fork of foundation/alloc/RunBox.h).
//
//   Look of the first take
//     A child can start with more free memory than the limit of the memory helper, and
//     it can live from that memory and map none.  Only a take that maps looks at the
//     limit (foundation/alloc/HeldMemory.h).  So the repair leaves the state word ready
//     with a look due.  The first take of a span in the child finds that word on its
//     test of the init, and it goes to start_root_, which sets the plain word back and
//     looks at the limit.  No take of another process makes a test for it.
//
//   Sealed heap of a live thread
//     After a fork with no hook, a thread that the child started can make the
//     first slow path of the child.  It holds no heap, so the repair keeps none,
//     and it seals the heap of the thread that forked, although that thread lives.
//     A child has no other thread of its parent.  So a thread that finds its own
//     heap sealed is the one that forked, and it ends the seal: it resets its
//     inbox, and then the root keeps the heap (keep_sealed_caller of
//     src/foundation/alloc/Root.cpp).  The heap reads its seal at each tick and at
//     its detach.  The detach repairs first, and a repair runs one time in each
//     process, so no seal comes between that read and the push of the orphan.
//     While the root keeps no heap, a free into a sealed heap goes onto the list of
//     the returned blocks of the heap, which a fork leaves whole
//     (foundation/alloc/ReturnedBlocks.h).  So no free of a block of the live
//     thread is lost.  A free into the heap of a thread that the child lacks then
//     writes 8 bytes into the block, which can copy its page, and dropped_blocks()
//     does not count it.
//     The look word tells such a heap nothing, because the live word after the
//     repair can be the one that the heap saw before the fork.
//
//   The repair then drains the inbox of the kept heap.  A producer that the
//   fork stopped between its exchange and its link leaves a link that no
//   thread of the child stores, so the drain ends there for good.  The
//   repair then gives the front and the back envelope back and empties the
//   inbox (abandon_after_fork of foundation/core/IntrusiveMpscQueue.h).  The
//   envelopes between the missing link and the back have no name in the
//   child, and their blocks stay taken: at most one envelope for each push
//   that followed the stopped one before the fork.
//
// Envelope table
//   The root owns one reservation for the envelopes of the remote free
//   (foundation/alloc/Envelope.h), apart from each block of a heap, so a
//   write after a free cannot change an envelope.  The init reserves it for
//   reads and writes.  A claim takes the next envelope with one swap, and builds
//   it in its zero bytes, so the cold post of a remote free issues no system
//   call.  A claim past the last envelope gives none, and the freed block goes
//   home with no envelope (the full table of foundation/alloc/Envelope.h).  No
//   page of the table goes back to the kernel, so its resident bytes are those of
//   the most envelopes at one time.  The root also gives the address of the
//   HeapState of an owner entry, so a post finds the inbox of the owner.
//
// This header is in the layer F0_doors of utils/rule-table.txt, beside the
// window door.  src/foundation/alloc/Root.cpp holds the cold init.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Orphans.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/alloc/Spans.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/alloc/Window.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The guard on each side of the slots of the heap table, and the step of a
// commit of its slots (the heap table).  kHeapSlotBytes, the bytes of one
// slot, is in foundation/alloc/HeapState.h, beside the tag of the table.
inline constexpr std::size_t kHeapTableGuardBytes = std::size_t{2} << 20;
inline constexpr std::size_t kHeapTableStepBytes = std::size_t{2} << 20;

// The bytes of the slots of the table, a whole count of steps.
inline constexpr std::size_t kHeapTableSlotsBytes =
    (kHeapCount * kHeapSlotBytes + (kHeapTableStepBytes - 1)) & ~(kHeapTableStepBytes - 1);

// The envelopes of the envelope table (the envelope table): 2 Mi envelopes of
// 512 bytes, 1 GiB of address space.  The init of the root reserves the
// table for reads and writes, so a claim of an envelope issues no system
// call, and each page commits at its first write.  A heap claims a fresh
// envelope only when it holds no spare one, so the claimed envelopes are the
// most that the heaps of the process held at one time.
inline constexpr std::uint32_t kEnvelopeCount = std::uint32_t{1} << 21;
inline constexpr std::size_t kEnvelopeTableBytes = std::size_t{kEnvelopeCount} * sizeof(Envelope);

// The record table of the heap table, of the tag HeapSlotTag of
// foundation/alloc/HeapState.h (the heap table).
using HeapSlots = RecordTable<HeapState, HeapSlotTag>;

// The phase of the init of the root (the root).
enum class RootState : std::uint64_t {
    empty = 0,
    starting = 1,
    ready = 2,
};

// The state word of the root (the init after a fork): the phase in the low
// two bits, and, for a start, the fork epoch of the process of the thread
// that took it in the other bits.  A thread that reads a start of another
// epoch reads a start whose thread a fork left out of its process.  The
// word of ready holds the epoch 0, so the test of ready compares one word.
// In a child of a fork, the repair leaves the word ready with a look due: the
// phase ready and one more bit, until the first take (the repair after a fork).
class RootWord final {
public:
    // The word of the empty root.
    constexpr RootWord() noexcept = default;

    // The word of a start by a thread of the process of the epoch.
    [[nodiscard]] static constexpr RootWord starting_in(::foundation::os::ForkEpoch epoch) noexcept {
        CRUCIBLE_FATAL_INVARIANT(epoch.raw() < kEpochLimit);
        return RootWord{(epoch.raw() << 2) | std::uint64_t{1}};
    }

    // The word of the ready root.
    [[nodiscard]] static constexpr RootWord ready() noexcept { return RootWord{std::uint64_t{2}}; }

    // The word of the ready root in a child of a fork, before its first take.
    [[nodiscard]] static constexpr RootWord ready_with_look() noexcept { return RootWord{std::uint64_t{6}}; }

    // True for the two words of the ready root.
    [[nodiscard]] constexpr bool is_ready() const noexcept { return (word_ & std::uint64_t{2}) != 0; }

    [[nodiscard]] constexpr RootState state() const noexcept {
        std::uint64_t const phase = word_ & std::uint64_t{3};
        CRUCIBLE_FATAL_INVARIANT(phase != std::uint64_t{3});
        if (phase == std::uint64_t{0}) return RootState::empty;
        if (phase == std::uint64_t{1}) return RootState::starting;
        return RootState::ready;
    }

    // The fork epoch of the process of the start, or 0 for another phase.
    [[nodiscard]] constexpr ::foundation::os::ForkEpoch epoch() const noexcept {
        return ::foundation::os::ForkEpoch{word_ >> 2};
    }

    [[nodiscard]] friend constexpr bool operator==(RootWord left, RootWord right) noexcept {
        return left.word_ == right.word_;
    }

private:
    // The epochs that the word holds: each count of forks of a process.
    static constexpr std::uint64_t kEpochLimit = std::uint64_t{1} << 62;

    constexpr explicit RootWord(std::uint64_t word) noexcept : word_{word} {}

    std::uint64_t word_ = 0;
};

namespace detail {

// The one writer of the root.  src/foundation/alloc/Root.cpp defines it.
struct RootDoor;

// The testing door of the init of the root (the init after a fork):
// foundation/heap/RootTesting.h defines it, for the Test context.
class RootTestingDoor;

// The init of the root at its first use, or the part that the host refused
// (the refused start), on the cold path of try_ensure_root.
[[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<::foundation::core::Unit, TakeRefusal>
start_root_() noexcept;

// The same, on the cold path of ensure_root: a refusal ends the process.
[[gnu::cold, gnu::noinline]] void start_root_or_end_() noexcept;

// The heap of the calling thread for a take that can fail: the claim of
// claim_calling_heap_ of foundation/alloc/HeapState.h, or its refusal.  After
// a claim, current_heap() is the heap.  A thread that holds a heap keeps it.
[[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Result<::foundation::core::Unit, TakeRefusal>
try_claim_calling_heap_() noexcept;

// The view of the slab records of the host window, for the release of a block by its address on a thread that can have
// no heap (src/foundation/alloc/AddressBlock.cpp).  The root is ready.
[[nodiscard, gnu::cold]] SlabView window_slab_view_() noexcept;

// True when the claims of fresh chunks of the host window reached its last quarter, which stays for the program itself (the
// blocks of an address of foundation/alloc/AmbientBlock.h).  It stays true from then on.  Complexity: O(1), two loads.
[[nodiscard, gnu::cold]] bool is_window_at_reserve_() noexcept;

// The four doors of the window of a claimed heap for the refill
// (src/foundation/alloc/Refill.cpp) and for the page step
// (src/foundation/alloc/PageStep.cpp).  Each body reads the chunk source of the
// host window through the proof read of foundation/core/Immortal.h.  No fast
// path calls one.
//   claim_window_chunk_(claimed)     a chunk of the window for the claimed
//                                    heap, committed with its records and
//                                    started, so its record and its entry
//                                    name the owner of the heap, or the
//                                    refusal of a full window or of a commit
//   start_window_slab_(claimed, chunk, unit)
//                                    the record of a unit of a chunk of the
//                                    heap, built in zero bytes and marked
//                                    built
//   return_window_pages_(claimed, pages)
//                                    the frames of runs of free pages of chunks
//                                    of the heap back to the kernel, and the
//                                    set of the runs that the kernel refused (the
//                                    free pages of foundation/alloc/FreePages.h)
//   give_window_chunks_(claimed, chunks)
//                                    chunks of the heap with no live block to
//                                    the dirty chunks of the node of the heap,
//                                    with one push that keeps their order.  A
//                                    chunk with a live block ends the process
[[nodiscard, gnu::cold]] ::foundation::core::Result<OwnedChunk, TakeRefusal>
claim_window_chunk_(ClaimedHeap const& claimed) noexcept;
[[nodiscard, gnu::cold]] SlabBuilt start_window_slab_(ClaimedHeap const& claimed, OwnedChunk chunk,
                                                      UnitIndex unit) noexcept;
[[nodiscard, gnu::cold]] ::foundation::os::DecommitRangeSet return_window_pages_(ClaimedHeap const& claimed,
                                                                                 FreePages const& pages) noexcept;
[[gnu::cold]] void give_window_chunks_(ClaimedHeap const& claimed,
                                       ::foundation::core::View<OwnedChunk const> chunks) noexcept;

// The four doors of the boxes of a claimed heap for the page step (foundation/alloc/RunBox.h).
//   tell_due_pages_(claimed)         a slice found a free page that is due at the next step,
//                                    so a box can be full soon after the next flip
//   has_box_purger_(claimed)         true while a purger serves the boxes
//   push_run_box_(claimed, turns, place)
//                                    the full box of the heap at the place onto the
//                                    chain of the boxes, or false when no purger
//                                    serves it
//   return_boxed_pages_(claimed, box)
//                                    the pages of a box that its owner took
//                                    back, to the kernel, and the set of the
//                                    runs that the kernel refused
[[gnu::cold]] void tell_due_pages_(ClaimedHeap const& claimed) noexcept;
[[nodiscard, gnu::cold]] bool has_box_purger_(ClaimedHeap const& claimed) noexcept;
[[nodiscard, gnu::cold]] bool push_run_box_(ClaimedHeap const& claimed, BoxTurns& turns, BoxPlace place) noexcept;
[[nodiscard, gnu::cold]] RefusedRuns return_boxed_pages_(ClaimedHeap const& claimed, RunBox const& box) noexcept;

}  // namespace detail

// The root of the allocator (the root).
class AllocRoot final {
public:
    constexpr AllocRoot() noexcept = default;
    AllocRoot(AllocRoot const&) = delete("the root is one object for the process");
    AllocRoot& operator=(AllocRoot const&) = delete("the root is one object for the process");

    // True after the init.  One acquire load, which is a plain load on x86-64,
    // and one test.
    [[nodiscard]] bool is_ready() const noexcept { return state_.load_acquire().is_ready(); }

    // True after the init, when no look of a child is due (the repair after a fork).  Each take makes this
    // test: one acquire load and one compare.
    [[nodiscard]] bool is_ready_for_a_take() const noexcept { return state_.load_acquire() == RootWord::ready(); }

    // The record of the window of a slot, by value.  A slot that a window
    // fills is read after the init or after the publish of that window.
    [[nodiscard]] constexpr WindowRecord window(WindowSlot slot) const noexcept { return windows_.record(slot); }

    // The count of the news that the heaps hear of, for the look of a claimed heap, and the count of the
    // asked flips, for its page steps (foundation/alloc/HeapState.h).  The proof of the claim reads the
    // source with no test of its fill, and it lends the source to no const root.  One acquire load each.
    [[nodiscard]] std::uint32_t told_epoch(ClaimedHeap const& heap) noexcept {
        return host_source_.get(heap)->told_epoch();
    }
    [[nodiscard]] std::uint32_t asked_epoch(ClaimedHeap const& heap) noexcept {
        return host_source_.get(heap)->asked_epoch();
    }

    // The live word of the look, for a heap whose process made its repair already.
    [[nodiscard]] SeenLook live_look(ClaimedHeap const& /*heap*/) const noexcept { return live_look_(); }

    // The count of the slots of the heap table that claims took (the heap
    // table).
    [[nodiscard]] std::uint32_t claimed_heaps() const noexcept { return claimed_heaps_.load_acquire(); }

    // The count of the envelopes of the envelope table that claims took (the
    // envelope table).
    [[nodiscard]] std::uint32_t claimed_envelopes() const noexcept { return claimed_envelopes_.load_acquire(); }

    // The count of the heaps that a thread holds: each claim adds one, and
    // each detach takes one (the life of a heap).
    [[nodiscard]] std::uint32_t live_heaps() const noexcept { return live_heaps_.load_acquire(); }

    // The committed bytes of the slots of the heap table, from the first
    // slot (the heap table).
    [[nodiscard]] ::foundation::core::ByteCount committed_heap_bytes() const noexcept {
        return heap_slots_.get()->committed_bytes();
    }

    // The count of the repairs after a fork in this process (the repair
    // after a fork).
    [[nodiscard]] std::uint32_t repairs() const noexcept { return repairs_.load_acquire(); }

    // The blocks that a free into a sealed heap dropped in this process (the
    // repair after a fork).
    [[nodiscard]] std::uint64_t dropped_blocks() const noexcept { return dropped_blocks_.load_acquire(); }

private:
    friend struct detail::RootDoor;
    friend class detail::RootTestingDoor;

    // The word of the look on the page of the canary.  The init wrote its address before
    // ready.
    [[nodiscard]] ::foundation::core::Atomic<LookWord>& canary_() const noexcept {
        return *__builtin_bit_cast(::foundation::core::Atomic<LookWord>*, canary_address_);
    }
    [[nodiscard]] SeenLook live_look_() const noexcept {
        return read_look(canary_()).live().expect("a process that made its repair has a live word");
    }

    ::foundation::core::Atomic<RootWord> state_{RootWord{}};
    // The host window with the words of its commits, which each heap changes
    // when it takes a chunk (the chunk source of foundation/alloc/Window.h).
    // Each thread reads the state, so these words have another cache line.
    alignas(64)::foundation::core::Immortal<ChunkSource, ClaimedHeap> host_source_{};
    ::foundation::core::Atomic<std::uint32_t> claimed_heaps_{0};
    // The reservation of the heap table, and the record table of its slots.
    ::foundation::core::Immortal<::foundation::os::Reservation> heap_table_{};
    ::foundation::core::Immortal<HeapSlots> heap_slots_{};
    // The span source of the process: its registry and its node stacks
    // (foundation/alloc/Spans.h).
    ::foundation::core::Immortal<SpanSource> spans_{};
    // The envelope table and the count of its claimed envelopes (the
    // envelope table).
    ::foundation::core::Atomic<std::uint32_t> claimed_envelopes_{0};
    ::foundation::core::Immortal<::foundation::os::Reservation> envelope_table_{};
    ::foundation::core::Immortal<RecordTable<Envelope, EnvelopeTableTag>> envelope_records_{};
    // The orphan heaps of each node, and the count of the held heaps (the
    // life of a heap).
    NodeStacks<HeapState, HeapSlotTag, detail::HeapOrphanLink::member> orphans_{};
    ::foundation::core::Atomic<std::uint32_t> live_heaps_{0};
    // The canary of a fork: the page that a child reads as zeros, and the
    // address of its word, which the init writes before ready (the repair
    // after a fork).
    ::foundation::core::Immortal<::foundation::os::Reservation> canary_page_{};
    std::uint64_t canary_address_ = 0;
    // The seal of the last repair: each slot below the count is sealed, but
    // the kept heap.  The count stays 0 until a repair.
    ::foundation::core::Atomic<std::uint32_t> sealed_below_{0};
    ::foundation::core::Atomic<ChunkOwner> kept_heap_{ChunkOwner::none};
    ::foundation::core::Atomic<std::uint32_t> repairs_{0};
    ::foundation::core::Atomic<std::uint64_t> dropped_blocks_{0};
    // The full boxes of the heaps, and the first one of the boxes that the purger took off the
    // chain and did not serve yet (foundation/alloc/RunBox.h).  box_goes_on_ is true when a box of
    // the look of the purger came from a page step that goes on.  Only the purger and the repair
    // write the two, and the purger reads them after the live word of the repair.
    BoxChain box_chain_{};
    BoxName box_rest_{};
    bool box_goes_on_ = false;
    // Each heap raises it, and the step of the purger reads it after a flip.
    DueEpoch due_epoch_{};
    // The last heap that a claim built, which names the one before it.  A claim writes it after the last write
    // of the build, so a purger that reads a name sees the heap (the visits of foundation/alloc/HeapState.h).
    ::foundation::core::Atomic<ChunkOwner> last_built_{ChunkOwner::none};
    // The table has 64 KiB, and a program writes its first words alone.  So it comes last, and the other members and these
    // words need one page together.
    WindowTable windows_{};
};

// The root of the process (the root).
CRUCIBLE_PROCESS_WIDE inline constinit AllocRoot alloc_root_{};

// Initializes the root at its first use, or gives the part that the host
// refused (the refused start).  After the init, one acquire load of the state
// word and its test.
[[nodiscard, gnu::always_inline]] inline ::foundation::core::Result<::foundation::core::Unit, TakeRefusal>
try_ensure_root() noexcept {
    if (!alloc_root_.is_ready_for_a_take()) [[unlikely]] {
        return detail::start_root_();
    }
    return ::foundation::core::Unit{};
}

// Initializes the root at its first use, and ends the process at a refusal.
// After the init, one acquire load of the state word and its test.
[[gnu::always_inline]] inline void ensure_root() noexcept {
    if (!alloc_root_.is_ready_for_a_take()) [[unlikely]] {
        detail::start_root_or_end_();
    }
}

// Who ends the heap of a thread (the life of a heap).
enum class ThreadHeapEnd : std::uint8_t {
    // No door ends it yet: the next claim registers the exit hook.
    none,
    // The holder of a ThreadHeapDuty: the thread door of fixy.  The exit hook ends
    // the heap of a body that ended its thread itself.
    duty,
    // The hook that the lazy claim of a foreign thread registered through
    // foundation/os/ThreadExit.h.  The hook detaches the heap and moves the
    // thread back to none.
    exit_hook,
};

// The end of the heap of each thread (the life of a heap).
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local ThreadHeapEnd tls_heap_end_ =
    ThreadHeapEnd::none;

class ThreadHeapDuty;

// The duty of the calling thread to end its heap: the thread door of fixy
// begins it before the body of a thread, and ends it after the body.  The
// begin claims no heap.  The first allocation or free of the thread claims
// it on the node of its CPU at that time, as for each thread, and it then
// registers no exit hook, because the duty ends the heap.  So a thread that
// never allocates takes no slot.  A begin on a thread that holds a heap or a
// duty ends the process.  Complexity: O(1).
[[nodiscard]] ThreadHeapDuty begin_thread_heap() noexcept;

// The duty of a thread to end its heap (begin_thread_heap).  It is linear
// and owes its consume: only end() ends it, so no path of the thread door
// leaves a heap held after the body.  It stays on its thread, and it does
// not copy and does not move.
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::transfer::not_sendable{}]] ThreadHeapDuty final {
public:
    ThreadHeapDuty(ThreadHeapDuty const&) = delete("a thread has one duty to end its heap");
    ThreadHeapDuty& operator=(ThreadHeapDuty const&) = delete("a thread has one duty to end its heap");
    // A user-provided destructor and constructor, so no bit_cast and no
    // start_lifetime_as builds a duty with no begin.
    constexpr ~ThreadHeapDuty() {}

    // Ends the duty: the calling thread detaches its heap, if it holds one.
    // The detach ends the process while a HeapScope of the heap is open.
    // Else it posts the open envelopes, gives the blocks of the bins back to
    // their slabs, drains the inbox, frees the claim, and puts the heap on
    // the orphan stack of its node, whole, for the next claim of that node
    // (foundation/alloc/Orphans.h).  Complexity: linear in the blocks of the
    // bins and the envelopes of the inbox.
    void end() && noexcept;

private:
    friend ThreadHeapDuty begin_thread_heap() noexcept;
    constexpr ThreadHeapDuty() noexcept {}
};

// Detaches the heap that the calling thread still holds, and starts its duty again.  A
// thread that runs the bodies of more than one call takes it after each body, behind the
// hooks (run_hooks_between_bodies of foundation/os/ThreadExit.h), so a parked thread holds
// no heap (fixy/os/ParkedThreads.h).  The next allocation of the thread claims a heap
// again.  Only a thread of the thread door calls it, inside of its duty.  An open HeapScope
// ends the process, as at the end of the duty.  Complexity: that of the end of the duty,
// and O(1) for a thread with no heap.
void restart_heap_duty() noexcept;

}  // namespace foundation::alloc
