#pragma once

// The state of a heap of the allocator of the base, its bins and its fast
// paths, the sentinel heap, and the cell of each thread that names its heap
// (the cell).
//
//   HeapState          the state of one heap: the biased chunk map of its
//                      window, the owner entry of its own chunks, a bin for
//                      each class, and the slab heaps of its slabs, on cache
//                      lines of its own
//   heap.allocate(c)   one block of the class c from its bin (the fast paths),
//                      a raw door (the raw doors)
//   heap.release(c, b) the block b of the class c back into its bin, a raw
//                      door
//   heap.census()      the counts of the chunks, slabs and blocks of the heap
//                      (the census, a testing door)
//   heap.flush_bins()  gives each block of each bin back to its slab
//   sentinel_heap_     the heap of a thread before its claim (the sentinel)
//   tls_heap_          the cell of each thread: the address of its heap
//   current_heap()     the heap of the calling thread: one read of the cell
//   is_sentinel(heap)  true for the sentinel heap
//   claim_thread_heap(alloc)
//                      the heap of the calling thread after its claim, with
//                      the allocation capability
//   thread_heap(alloc) the same heap, with the claim on a cold branch
//   ClaimedHeap        the proof that a heap is claimed, not the sentinel:
//                      each chunk path and each window door takes it
//
// Bins
//   A bin is a stack of the addresses of free blocks of one class: three
//   addresses of the bin stacks of the heap.  The stack of a bin is the run
//   [full_begin, empty_end), and its blocks are the run [head, empty_end).
//   An allocation takes the block at head and moves head up.  A release
//   moves head down and writes the block there.  So the bin is empty when
//   head is empty_end, and full when head is full_begin.  The bin keeps
//   full_begin + 1 (full_limit) and its mark in bit 0 of head (the erased
//   mark below), so the bin is empty when head is at or past empty_end, and
//   full when head is at or below full_limit, with and without the mark.  A
//   bin holds bin_capacity(c) addresses (foundation/alloc/Layout.h): 128 for
//   each class to 128 bytes, then the slots of 16 KiB, and at least two.  The
//   stacks of the classes 1 to 64 hold 1,720 addresses, 13,760 bytes.  The
//   words of a stack are AddressWords: no path reads through one.
//
// Erased mark
//   release() takes a raw word that no type proves: the erased release of a
//   door of a raw pointer, and of the tests of the engine.  The typed door of
//   foundation/heap/HeapScope.h gives back only a LocalBlock through the
//   local release: a block of the bin of its class from the heap of its
//   scope, at the first byte of its slot, released one time.  So each bin
//   holds a mark, true while the bin can hold a word of the erased release:
//   bit 0 of head, which no address of a word has.  The erased release sets
//   it with an or in the store of head that each release makes, so the mark
//   costs no store.  The price is one and on each path that reads or writes
//   a word through head.  A full bin of the erased release sets the mark in
//   the flush, after its test of the sentinel, so no thread writes a byte of
//   the sentinel.  A store of a mark byte on each erased release costs more:
//   the warm release went from 1.75 to 2.45 cycles.  The flush of a bin
//   with no mark skips the two checks of each block, the first byte of a
//   slot and the second release, and it keeps the checks of the window, the
//   chunk and the class of each slab.  A flush keeps the newer half of the
//   bin, which can still hold a word of the erased release, so it keeps the
//   mark.  The refill runs on an empty bin, so it clears the mark, and so
//   does flush_bins.  A bad word of the erased release that an allocation
//   takes out of the bin before a flush escapes each check, as without the
//   mark, and so does its later release through the typed door.
//
//   The bin stacks sit in the slot of the heap in the heap table, after the
//   HeapState (the decision of 2026-11-20): the tail of the record of the
//   slot, whose first byte RecordView::tail_of of foundation/alloc/Records.h
//   gives.  That is the one door of their place.  A claim writes the HeapState
//   and the three addresses of each bin, and no word of a stack: the pages of
//   the stacks stay the zero pages of the kernel until the first refill or
//   release of their class.
//
// Raw doors
//   allocate, release and release_any take and give raw words.  They are
//   private: only the door of a HeapScope (LocalBlockDoor), the door of the
//   ambient blocks (foundation/alloc/AmbientBlock.h), the testing door of
//   foundation/heap/RawHeap.h and the cold bodies of the engine reach them.
//   The scope gives each word as a LocalBlock and takes back only a LocalBlock
//   of its brand.  The ambient door takes back only the block of an owner of
//   the base.  So in code that ships, a bin holds only the words of a refill,
//   of LocalBlocks and of the owners, and no block has the address 0.
//   The release of a LocalBlock keeps its test of a block that a move
//   emptied, because the rule must-consume counts such a use and the
//   compiler takes it.  The tests of the engine put bad raw words into a bin
//   through the testing door, which takes the Test context.
//
// Fast paths
//   Each fast path is inline, with one compare for each branch, because
//   -fharden-compares doubles a compound condition (design 6, PF2):
//     allocate  load head, compare it with empty_end, branch to the cold
//               refill, add 8, store head, clear the mark of head, load the
//               block
//     release   load head, compare it with full_limit, branch to the cold
//               flush, subtract 8, clear the mark, store the block there,
//               store head.  The erased release sets the mark in that head
//   No fast path takes an atomic, a lock or a system call.  The class of a
//   typed door is a constant, so the offset of its bin folds into each load.
//
//   The refill of an empty bin takes half a bin: from the partial slab of
//   the class with the lowest address, by a scan of its summary word and its
//   bitmap words with tzcnt and blsr, then from the next one, then from a
//   fresh slab.  A fresh slab comes from the empty slabs of its slab kind,
//   then from the next unit of the chunk of small slabs of the heap, or from
//   a chunk of the window.  A refusal of a chunk after the first block ends
//   the refill early, and the bin holds the blocks that it got.  A refusal
//   before the first block is the refusal of the allocation
//   (foundation/alloc/TakeRefusal.h).  The flush of a full bin gives back its older
//   half, so the hot top of the stack stays.  It takes the blocks in one walk.
//   While the blocks stay in one slab, it writes each word of a bitmap, the
//   summary and the free count of the slab one time (the give-back of a run of
//   Flush.cpp).  It ends
//   the process when an address is outside the window of the heap, when its
//   chunk has another owner, when its slab holds another class, when it is
//   not the first byte of a slot, and when its slot is free already (a
//   second release).  The last two checks run only for a bin with the erased
//   mark.  These checks see only an address that reaches a flush.  The types
//   of the typed door forbid each of these releases, and the checked mode
//   finds each one at the release itself (design 12).
//
//   The first refill from a slab with each slot free does not give the slot 0
//   out first.  Each slab starts a page, so the first blocks of two classes
//   would both start a page.  A CPU compares only the low 12 bits of a load
//   with the stores before it, so a load of one block would wait for a store
//   at the same offset of the other.  So each class starts at a slot of its
//   own, and the first blocks of the classes to 3,584 bytes start in different
//   cache lines of their pages (kFirstSlots of
//   src/foundation/alloc/Refill.cpp).  The refill takes the same slots as
//   before, and only their order in the bin turns.  A class of 4 KiB or more
//   gains nothing: each slot of such a class starts a page, or its first
//   refill holds the slot 0 alone.
//
//   A slab with no live block goes to the empty slabs of its kind at once,
//   so each slab heap holds only the slabs of its state.
//
// Waiting envelopes
//   A refill and a flush take each linked envelope out of the inbox, and they
//   read only its first line.  The first envelope of the class of the refill
//   fills the empty bin with no bitmap work.  Each other envelope of a class to
//   1 KiB goes to the list of its class, and it waits there for a refill of that
//   class.  So a refill does not pay for the words of another class, whose lines
//   the core of the producer still holds.  Each other envelope of a larger class
//   goes home at once: its words would keep up to 64 KiB from the slabs.
//
//   The words of a waiting envelope are taken slots of their slabs.  The tick,
//   the flush of all bins, the end of the thread and a post that finds no spare
//   envelope give each waiting envelope back to the slabs.  So a block waits
//   for at most kHeapTickPeriod slow paths of its owner.
//
//   The give-back checks each word, and it ends the process at a second
//   release.  The words that a refill puts into the bin have no check before
//   the flush of that bin, which checks each block of a bin with the erased
//   mark.  Two waiting envelopes can hold one block after a second release of a
//   raw word.  When both reach the bin one after the other, two allocations can
//   get the block before a flush finds it.  An owner of the base releases its
//   block one time, because its move and its end leave no second name.  So only
//   a raw release can make such a pair.
//
//   In a build with ASan or TSan, each word passes the bitmap on its way into
//   the bin (kWordsPassTheBitmap).  A refill gives each waiting envelope of its
//   class home first, and then it takes its blocks from the slabs.  So the
//   second word of such a pair ends the process at the refill.  No build finds
//   a second release whose envelope comes after the heap gave the block out
//   again: it looks like the release of the new owner.
//
// Empty chunks
//   A chunk with no live block stays with the heap of a live thread, whose
//   next refill takes it.  The end of the thread gives each such chunk to the
//   chunk source, as a dirty chunk of the node of the heap (the dirty chunks
//   of foundation/alloc/Window.h).  A claim that adopts an orphan drains its
//   inbox and does the same, because another thread can free the last blocks
//   of a chunk after the end of its owner.  So the next heap of the node that
//   needs a chunk takes resident pages, whatever orphan it adopted, and the
//   purge can give the pages back to the kernel.  With no give-back, each
//   orphan would keep the chunks of the largest thread that ever held it.
//   The chunks go in the order of their addresses, and the source gives the
//   lowest one first.  So the same calls get blocks at the same places in the
//   order of the chunks, from a fresh window and from the chunks of an ended
//   thread.
//
// Large runs
//   The classes 53 to 64 have no bitmap: each block is a run of whole units
//   of 64 KiB in a chunk of large runs (the large runs of
//   foundation/alloc/Metadata.h).  The bin of such a class holds two blocks,
//   so a refill takes one run and a flush gives back one.  The heap keeps
//   each chunk of large runs with a free unit in one of 32 slab heaps, by the
//   length of its longest free run.  A run starts at a whole count of its
//   step (run_step of foundation/alloc/Metadata.h), so each block lies at the
//   alignment of its class.  A refill of a run of k units reads the lowest
//   chunk of each slab heap of k units or more, takes the lowest of those
//   chunks that holds k free units at such a start, and takes the lowest such
//   run in its map.  With none, it takes a fresh chunk.  So the blocks pack
//   toward the low chunks, as the slabs do.
//   A flush ends the process at each check of a slab flush: an address
//   outside the window, a chunk of another heap, an address that is not the
//   first byte of a unit, a unit that starts no run of the class, and a run
//   that is free already (a second release).  A chunk with each unit free
//   stays with the heap, in the slab heap of the runs of 32 units.
//   Complexity: a refill and a flush read 32 roots, and
//   move one chunk between two slab heaps, O(log n) amortized for n chunks.
//
// Census
//   census() walks the chunks of the window that the heap owns, and the
//   slabs of each, and it counts the live slots, the empty, partial and full
//   slabs, the slabs of each slab heap and the blocks in the bins.  It also
//   counts the chunks of large runs, their live runs, the chunks whose runs
//   and unit map do not agree, and the bins with the erased mark.  A test
//   reads it after each step.  It writes nothing, and only the owner thread
//   calls it.  It reads the map entry of each claimed chunk with an acquire
//   load, also an entry that another heap writes at the same time.  So the
//   read is no race, but its counts hold only when no other thread takes a
//   chunk during the call.
//
// Ticks
//   A heap counts its slow paths: each refill, each flush of a full bin and
//   each post of the ambient free.  At each kHeapTickPeriod-th one, the tick
//   posts each open envelope of the outbox, and gives each envelope of the inbox
//   and each waiting envelope back.  So a busy
//   thread that never parks, such as a pool worker that steals, holds an
//   envelope of a remote free for at most kHeapTickPeriod slow paths, not
//   for as long as it stays busy.  The count is a HeapTick, a Stamp of 64
//   bits, which no process passes.  No tick reads a clock or issues a system
//   call, so a replay ticks in the same order (DetSafe).  The fast paths do
//   not count.
//
//   The tick also gives back the blocks that a bin held for no use.  A class
//   whose bin had no refill and no flush in the period of the tick is idle:
//   its bin never ran empty or full, so its blocks sat between the two.  The
//   tick gives the older half of each idle bin back to its slabs, so a class
//   that a thread stops to use holds half as many blocks after each period.
//   The slow paths record the active classes in active_classes_, and the
//   fast paths record nothing, so they do not change.
//
// Cell
//   tls_heap_ is a thread_local with the initial-exec model and constinit, so
//   a read is the load of its offset and one load through the thread pointer,
//   with no call of an init function of the TLS.  Its start value is the
//   address of the sentinel.  CRUCIBLE_PROCESS_WIDE makes the cell and the
//   sentinel one object for the process, so each shared library that holds
//   this header reads the same cell and the same sentinel on a thread.
//   test/test_process_wide_across_libraries.cpp holds the start value in two
//   libraries.  The cell adds 8 bytes to the static TLS of each library.
//
// Sentinel
//   The sentinel starts as the value-initialized state, which is no zero
//   image: the units of the small chunk read full and the inbox names its
//   stub.  It has no chunk map, the owner entry none, which no chunk holds,
//   and three zero words in each bin, so each bin is empty and full at once.
//   The first allocation and the first release of a thread thus take a cold
//   path, with no test of null on a fast path,
//   and the cold path claims a heap and runs the call again on it.  The init
//   of the root writes the chunk map of the host window into the sentinel
//   before it gives out the first block, because the free of a block reads
//   the map through the heap of the thread, and the first call of a thread
//   can be a free.
//
//   One thread writes a HeapState: its owner thread, after the claim.  The
//   init of the root writes the map of the sentinel one time, before a thread
//   can read it.
//
// Life of a heap
//   A thread claims a heap at its first allocation or free, or at its start
//   through the thread door of fixy (foundation/alloc/Root.h).  The claim
//   takes an orphan heap of the node of its CPU, else a fresh slot of the
//   heap table, else an orphan of another node (the order of a claim of
//   foundation/alloc/Orphans.h).  It stores the identity of the thread in
//   holder_ with acquire order, so each write of the last holder happens
//   before each access of the new one.  The heap counts the open HeapScopes
//   of foundation/heap/HeapScope.h in scope_lends_.
//
//   At the end of the thread, the detach ends the process while a scope is
//   open, because the scope can still hand out blocks of the heap.  Else it
//   posts the open envelopes, gives each block of each bin back, drains the
//   inbox, gives its empty chunks to the chunk source (the empty chunks),
//   frees holder_ with release order, writes the sentinel into the cell, and
//   puts the heap on the orphan stack of its node.  The orphan keeps each
//   chunk with a live block, its slabs, its spare envelopes and its inbox.  A
//   remote free into it waits in the inbox for the next claim, which drains
//   it.  So the heap table holds at most one heap for each live thread, and
//   65,534 live threads, not 65,534 threads in the life of the process.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, and it
// includes nothing above foundation/alloc/SlabHeap.h, so the allocation door
// of foundation/core/Heap.h can read the cell and the fast paths.  The door
// layer foundation/alloc/Root.h holds the root, and
// src/foundation/alloc/Root.cpp holds the claim and the four doors of the
// window.  src/foundation/alloc/Refill.cpp and src/foundation/alloc/Flush.cpp
// hold the cold bodies.

#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Envelope.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/SlabHeap.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Index.h>
#include <foundation/core/LendCount.h>
#include <foundation/core/MarkedAddress.h>
#include <foundation/core/NonZeroCount.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Stamp.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

class HeapState;

namespace detail {

// The voucher of the heap table: it gives the Built of the slot of a heap
// whose claim the root proved, from its HeapId (the vouchers of
// foundation/alloc/Records.h).  src/foundation/alloc/Root.cpp defines it.
struct HeapSlotVoucher;

// The link of the orphan stacks of the root through a heap (the life of a
// heap): the definition after HeapState names its member.
struct HeapOrphanLink;

}  // namespace detail

// The bytes of one slot of the heap table: the HeapState of a heap and its
// bin stacks (the heap table of foundation/alloc/Root.h).  The slot is 20 KiB
// (the decision of 2026-11-21), and this constant is its one place.
inline constexpr std::size_t kHeapSlotBytes = std::size_t{20} << 10;

// The tag of the record table of the heap table.  Its stride is the slot, so
// the tail of the HeapState of a slot holds its bin stacks (the tail of
// foundation/alloc/Records.h).  Its voucher gives the slot of a claimed heap.
struct HeapSlotTag final {
    static constexpr std::uint64_t stride = kHeapSlotBytes;
    using voucher = detail::HeapSlotVoucher;
};

// The clock of the ticks of a heap: the count of its slow paths (the ticks).
struct HeapTickTag final {};
using HeapTick = ::foundation::core::Stamp<HeapTickTag, std::uint64_t>;

// The last class whose envelopes wait for a refill, the class of 1 KiB (the
// waiting envelopes).
inline constexpr std::uint8_t kLastWaitingClass = 20;

// True for a class whose envelopes wait for a refill (the waiting envelopes).
[[nodiscard]] constexpr bool is_waiting_class(SizeClass size_class) noexcept {
    return size_class.number <= kLastWaitingClass;
}

// True in a build whose refill gives the envelopes of its class home before it
// takes blocks (the waiting envelopes): a build with ASan or TSan.  It costs a
// give-back and a take for each word, so no other build does it.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
inline constexpr bool kWordsPassTheBitmap = true;
#else
inline constexpr bool kWordsPassTheBitmap = false;
#endif

// The slow paths of a heap from one tick to the next (the ticks).
inline constexpr std::uint64_t kHeapTickPeriod = 1024;

// The classes of a heap with a refill or a flush in the period of a tick, at
// the key of each class (the ticks).
using ActiveClasses = ::foundation::core::BitSet<kSizeClassCount, SizeClassKey>;

// The node of a heap: the index of a NUMA node, the index_type of NumaNodeId
// of foundation/os/NumaNode.h, whose count kMaxNumaNodes the check file of
// foundation/alloc/Root.h compares with this count.
inline constexpr std::size_t kHeapNodeCount = 254;
using HeapNode = ::foundation::core::Index<kHeapNodeCount>;

// The ids of the slab heaps of a heap (the heap id of
// foundation/alloc/SlabHeap.h): the partial heaps of the indexes 0 to 52 take
// 1 to 53, the two empty heaps 54 and 55, and the heaps of the large runs 56
// to 87.  So the heap mark of a slab names one heap of its heap.
inline constexpr SlabHeapId kFirstPartialHeap{1};
inline constexpr SlabHeapId kEmptySmallHeap{54};
inline constexpr SlabHeapId kEmptyMediumHeap{55};
inline constexpr SlabHeapId kFirstLargeRunHeap{56};

// The proof that a heap is a claimed heap, not the sentinel (the claimed
// heap).  A claim builds a heap after the init of the root, on a thread that
// read the ready state of the root, so the root is ready while a proof
// lives.  The window doors of the root take the proof, and the chunk paths
// of a heap take it, so the sentinel reaches no chunk path.  Only the test of
// the owner entry of a heap makes one (HeapState::claimed_): the sentinel has
// the entry none, and each claimed heap the entry of its id.  The proof stays
// in the frame of its test: it does not copy, move or cross to another
// thread.
class[[= ::foundation::transfer::not_sendable{}]] ClaimedHeap final {
public:
    ClaimedHeap(ClaimedHeap const&) = delete("a proof of a claim holds in the frame of its test");
    ClaimedHeap& operator=(ClaimedHeap const&) = delete("a proof of a claim holds in the frame of its test");
    // A user-provided destructor, so no bit_cast and no start_lifetime_as
    // builds a proof with no test.
    constexpr ~ClaimedHeap() {}

    // The owner entry of the claimed heap.
    [[nodiscard]] constexpr ChunkOwner owner() const noexcept { return owner_; }

private:
    friend class HeapState;
    constexpr explicit ClaimedHeap(ChunkOwner owner) noexcept : owner_{owner} {}

    ChunkOwner owner_ = ChunkOwner::none;
};

// The token of the one consumer of the inbox of a heap (the remote free).
// Only a HeapState makes one, in the frame of its drain, and only the holder
// of the heap runs the members of its state, so no other thread takes from
// the inbox.  No public constructor builds a token, so a second consumer
// does not compile (neg_heap_inbox_consumer_made_outside_the_heap).
class[[= ::foundation::linear::authority{}]] HeapInboxConsumer final {
public:
    HeapInboxConsumer(HeapInboxConsumer const&) = delete("an inbox has one consumer: the holder of its heap");
    HeapInboxConsumer& operator=(HeapInboxConsumer const&) = delete("an inbox has one consumer");
    // A user-provided destructor and constructor, so no bit_cast and no
    // start_lifetime_as builds a token.
    constexpr ~HeapInboxConsumer() {}

private:
    friend class HeapState;
    constexpr HeapInboxConsumer() noexcept {}
};

// The inbox of a heap (the remote free): the one part of a HeapState that
// another thread reaches.  Any thread pushes an envelope, and only the owner
// of the heap takes, with the token of the consumer of its state.  The root
// pushes to the inbox of a heap from its owner entry (push_to_inbox_), so the
// remote free forms no reference to the HeapState of another thread.  A push
// writes only the atomic back of the queue and the links of nodes, so two
// threads can push at one time.  The class states no synchronized: the queue
// states none (the consumer of foundation/core/IntrusiveMpscQueue.h).
class HeapInbox final {
public:
    constexpr HeapInbox() noexcept = default;
    HeapInbox(HeapInbox const&) = delete("an inbox lives in its heap, where other threads reach it");
    HeapInbox& operator=(HeapInbox const&) = delete("an inbox lives in its heap, where other threads reach it");

    // Takes the lease of the envelope and pushes the envelope.  Complexity:
    // O(1), one exchange.
    void push(EnvelopeLease envelope) noexcept { queue_.push(static_cast<EnvelopeLease&&>(envelope)); }

private:
    friend class HeapState;

    ::foundation::core::IntrusiveMpscQueue<Envelope, &Envelope::link, HeapInboxConsumer> queue_{};
};

namespace detail {

// The one writer of the fields of a new HeapState.  src/foundation/alloc/Root.cpp
// defines it.
struct HeapStateDoor;

// The door of a HeapScope to the fast paths of a HeapState (the raw doors):
// the allocation of a LocalBlock and its local release (the erased mark).
// The typed door of foundation/heap/HeapScope.h defines it.
class LocalBlockDoor;

// The door of the ambient blocks to the allocation and to the ambient free of
// a HeapState (the raw doors).  foundation/alloc/AmbientBlock.h defines it.
class AmbientBlockDoor;

// The testing door of the raw doors of a HeapState (the raw doors):
// foundation/heap/RawHeap.h defines it, for the Test context.
class RawHeapDoor;

// The kind of a release that reaches the flush of a full bin (the erased
// mark): a local release sets no mark, and an erased release sets it.
enum class ReleaseKind : std::uint8_t {
    local,
    erased,
};

// The checks of a give-back of a run (the erased mark): each_slab checks the
// window, the chunk and the class of each slab, and each_block also checks
// the first byte of a slot and the second release of each block.
enum class BlockChecks : std::uint8_t {
    each_slab,
    each_block,
};

// The give-back of a run of the flush, with one instance for each value of
// BlockChecks: src/foundation/alloc/Flush.cpp defines it.
struct GiveBackDoor;

// The mark of the head of a bin (the erased mark): erased while the bin can
// hold a word of the erased release.
enum class BinMark : std::uint8_t {
    none,
    erased,
};

// The domain of the head of a bin.
struct BinHeadTag final {};

// The head of a bin: the address of its next word, with the erased mark in
// bit 0.  The words of a stack are 8 bytes, so no address of a word has the
// bit.
using BinHead = ::foundation::core::MarkedAddress<BinHeadTag, BinMark>;

// The cold bodies of the remote free (the remote free):
// src/foundation/alloc/Remote.cpp defines it.
struct RemoteDoor;

// The doors of the root for the remote free (the remote free).
// src/foundation/alloc/Root.cpp holds each body.  No fast path calls one.
//   claim_envelope_()      the Built of a fresh envelope of the envelope
//                          table of the root, built in zero bytes with its
//                          link to itself.  A full table ends the process
//   envelope_view_()       the view of the envelope table: the one door from
//                          the Built of an envelope to the envelope
//   push_to_inbox_(owner, envelope)
//                          pushes the envelope to the HeapInbox of the heap
//                          of the entry, a heap that a claim took, through
//                          the heap slot voucher of the root.  The caller
//                          forms no reference to the HeapState
[[nodiscard, gnu::cold]] EnvelopeBuilt claim_envelope_() noexcept;
[[nodiscard, gnu::cold]] EnvelopeView envelope_view_() noexcept;
[[gnu::cold]] void push_to_inbox_(ChunkOwner owner, EnvelopeLease envelope) noexcept;

// The chunks below the claim index of the window of a claimed heap, for the
// census.  src/foundation/alloc/Root.cpp holds the body, which reads the chunk
// source of the host window in the root through the proof read of
// foundation/core/Immortal.h.  No fast path calls it.  The two doors of the
// window for the refill are in foundation/alloc/Root.h.
[[nodiscard, gnu::cold]] ::foundation::core::ElementCount claimed_window_chunks_(ClaimedHeap const& claimed) noexcept;

// The cold bodies of the refill that a refusal can end (the fast paths):
// src/foundation/alloc/Refill.cpp defines it.  A refusal has the type
// TakeRefusal of the door layer, so this header declares none of them.
struct RefillDoor;

// What an allocation does when the allocator refuses the block (the fast
// paths): end the process with the text of the refusal, or give the address
// 0, which no block has.
enum class RefusedBlock : std::uint8_t {
    ends_process,
    gives_null,
};

// The first word of the stack of each class in the bin stacks, and the count
// of the words of each stack before it, at the index of the class.  Index 0
// names no class, and kSizeClassCount + 1 holds the words of all stacks.
struct BinStackLayout final {
    std::uint32_t first[kSizeClassCount + 2]{};
};

[[nodiscard]] consteval BinStackLayout build_bin_stacks_() noexcept {
    BinStackLayout layout{};
    for (SizeClassKey const key : ::foundation::core::IndexRange<kSizeClassCount>{}) {
        SizeClass const size_class = SizeClass::of_key(key);
        std::size_t const row = size_class.row().raw();
        layout.first[row + 1] = layout.first[row] + bin_capacity(size_class);
    }
    return layout;
}

inline constexpr BinStackLayout kBinStacks = build_bin_stacks_();

}  // namespace detail

// The bytes of the bin stacks of one heap: 1,720 addresses (the bins).
inline constexpr std::size_t kBinStackBytes = std::size_t{detail::kBinStacks.first[kSizeClassCount + 1]} * 8;

// True for a class with a slab, 1 to 52: the classes that the bitmaps of the
// slabs serve.
[[nodiscard]] constexpr bool is_slab_class(SizeClass size_class) noexcept {
    return size_class.number <= kLastMediumClass;
}

// True for a class of the large runs, 53 to 64 (the large runs).
[[nodiscard]] constexpr bool is_large_class(SizeClass size_class) noexcept {
    return size_class.number > kLastMediumClass;
}

// The counts of one heap (the census).
class HeapCensus final {
public:
    constexpr HeapCensus() noexcept = default;

    // The chunks that the heap owns, and the slabs of those chunks.
    [[nodiscard]] constexpr ::foundation::core::ElementCount chunks() const noexcept { return chunks_; }
    [[nodiscard]] constexpr ::foundation::core::ElementCount slabs() const noexcept { return slabs_; }
    // The slots of the slabs that are not free in their bitmaps: the live
    // blocks and the blocks in the bins.
    [[nodiscard]] constexpr ::foundation::core::ElementCount taken_slots() const noexcept { return taken_slots_; }
    // The blocks in the bins.
    [[nodiscard]] constexpr ::foundation::core::ElementCount binned_blocks() const noexcept { return binned_blocks_; }
    // The slabs with each slot free, with some slots free, and with none.
    [[nodiscard]] constexpr ::foundation::core::ElementCount empty_slabs() const noexcept { return empty_slabs_; }
    [[nodiscard]] constexpr ::foundation::core::ElementCount partial_slabs() const noexcept { return partial_slabs_; }
    [[nodiscard]] constexpr ::foundation::core::ElementCount full_slabs() const noexcept { return full_slabs_; }
    // The slabs in the empty slab heaps, and in the partial slab heaps.
    [[nodiscard]] constexpr ::foundation::core::ElementCount empty_heap_slabs() const noexcept {
        return empty_heap_slabs_;
    }
    [[nodiscard]] constexpr ::foundation::core::ElementCount partial_heap_slabs() const noexcept {
        return partial_heap_slabs_;
    }
    // The chunks with a slot that is not free.
    [[nodiscard]] constexpr ::foundation::core::ElementCount chunks_with_taken_slots() const noexcept {
        return chunks_with_taken_slots_;
    }
    // The slabs whose bitmap does not agree with their free count or their
    // summary word, or holds a set bit past the slots of their class.
    [[nodiscard]] constexpr ::foundation::core::ElementCount slabs_with_wrong_bitmap() const noexcept {
        return slabs_with_wrong_bitmap_;
    }
    // The chunks of large runs, and the live runs in them: the live large
    // blocks and the large blocks in the bins.  taken_slots() counts each run
    // too.
    [[nodiscard]] constexpr ::foundation::core::ElementCount large_chunks() const noexcept { return large_chunks_; }
    [[nodiscard]] constexpr ::foundation::core::ElementCount large_runs() const noexcept { return large_runs_; }
    // The chunks of large runs with a free unit, and the chunks in the slab
    // heaps of the large runs.  The two agree in a sound heap.
    [[nodiscard]] constexpr ::foundation::core::ElementCount large_chunks_with_free_units() const noexcept {
        return large_chunks_with_free_units_;
    }
    [[nodiscard]] constexpr ::foundation::core::ElementCount large_heap_chunks() const noexcept {
        return large_heap_chunks_;
    }
    // The chunks of large runs whose live runs overlap, pass the end of the
    // chunk, or do not cover each unit that the unit map does not hold free.
    [[nodiscard]] constexpr ::foundation::core::ElementCount large_chunks_with_wrong_map() const noexcept {
        return large_chunks_with_wrong_map_;
    }
    // The bins with the erased mark (the erased mark).
    [[nodiscard]] constexpr ::foundation::core::ElementCount erased_bins() const noexcept { return erased_bins_; }
    // The refills that an envelope of the inbox served with no bitmap work,
    // since the claim of the heap (the remote free).
    [[nodiscard]] constexpr ::foundation::core::ElementCount envelope_refills() const noexcept {
        return envelope_refills_;
    }
    // The blocks of the waiting envelopes, whose slots taken_slots() counts too
    // (the waiting envelopes).
    [[nodiscard]] constexpr ::foundation::core::ElementCount waiting_blocks() const noexcept { return waiting_blocks_; }
    // The slots of the outbox with an open envelope, and the slots whose key
    // is not none: the two counts agree in a sound heap (the remote free).
    [[nodiscard]] constexpr ::foundation::core::ElementCount open_envelopes() const noexcept { return open_envelopes_; }
    [[nodiscard]] constexpr ::foundation::core::ElementCount keyed_slots() const noexcept { return keyed_slots_; }
    // The slow paths of the heap since its claim (the ticks).
    [[nodiscard]] constexpr HeapTick ticks() const noexcept { return ticks_; }

private:
    friend class HeapState;

    ::foundation::core::ElementCount chunks_{std::size_t{0}};
    ::foundation::core::ElementCount slabs_{std::size_t{0}};
    ::foundation::core::ElementCount taken_slots_{std::size_t{0}};
    ::foundation::core::ElementCount binned_blocks_{std::size_t{0}};
    ::foundation::core::ElementCount empty_slabs_{std::size_t{0}};
    ::foundation::core::ElementCount partial_slabs_{std::size_t{0}};
    ::foundation::core::ElementCount full_slabs_{std::size_t{0}};
    ::foundation::core::ElementCount empty_heap_slabs_{std::size_t{0}};
    ::foundation::core::ElementCount partial_heap_slabs_{std::size_t{0}};
    ::foundation::core::ElementCount chunks_with_taken_slots_{std::size_t{0}};
    ::foundation::core::ElementCount slabs_with_wrong_bitmap_{std::size_t{0}};
    ::foundation::core::ElementCount large_chunks_{std::size_t{0}};
    ::foundation::core::ElementCount large_runs_{std::size_t{0}};
    ::foundation::core::ElementCount large_chunks_with_free_units_{std::size_t{0}};
    ::foundation::core::ElementCount large_heap_chunks_{std::size_t{0}};
    ::foundation::core::ElementCount large_chunks_with_wrong_map_{std::size_t{0}};
    ::foundation::core::ElementCount erased_bins_{std::size_t{0}};
    ::foundation::core::ElementCount envelope_refills_{std::size_t{0}};
    ::foundation::core::ElementCount waiting_blocks_{std::size_t{0}};
    ::foundation::core::ElementCount open_envelopes_{std::size_t{0}};
    ::foundation::core::ElementCount keyed_slots_{std::size_t{0}};
    HeapTick ticks_{};
};

// The state of one heap (the cell).  The map word is at offset 0 and the own
// entry at offset 8, the shape of the free test of the design probe.  A state
// lives at its place, so it does not copy or move.  Only the thread that
// holds it writes it, apart from the HeapInbox, which other threads reach
// through the root (the life of a heap).  The class states no thread_bound:
// the sentinel is one HeapState of static storage that each thread reads.
class alignas(64) HeapState final {
public:
    constexpr HeapState() noexcept = default;
    HeapState(HeapState const&) = delete("a heap state lives at its place: the cell of a thread names it");
    HeapState& operator=(HeapState const&) = delete("a heap state lives at its place");

    // The biased chunk map of the window of the heap: a copy of the map of
    // the window record, so a free reads no root.
    [[nodiscard]] constexpr BiasedChunkMap chunk_map() const noexcept { return chunk_map_; }

    // The owner entry of the chunks of this heap, or none for the sentinel.
    [[nodiscard]] constexpr ChunkOwner self() const noexcept { return self_; }

    // The slow paths of the heap since its first claim (the ticks).  Only the
    // owner thread reads it.  Complexity: one load.
    [[nodiscard]] constexpr HeapTick ticks() const noexcept { return ticks_; }

    // The blocks in the bin of the class (the bins).  Only the owner thread
    // reads it.  Complexity: two loads and one subtraction.
    [[nodiscard]] ::foundation::core::ElementCount bin_blocks(SizeClass size_class) const noexcept {
        Bin const& bin = bins_[size_class.row().raw()];
        return ::foundation::core::ElementCount{(bin.empty_end - bin.head.address()) / sizeof(AddressWord)};
    }

    // Posts each open envelope of the outbox to the inbox of its owner, so
    // no remote free stays in this heap (the remote free).  A pipeline stage
    // or a pool worker calls it before it parks, and at a task boundary.
    // Complexity: O(kOutboxSlots), one exchange for each open envelope.
    [[gnu::cold, gnu::noinline]] void flush_outbox() noexcept;

    // The counts of the heap (the census).  Only the owner thread calls it.
    // Complexity: linear in the chunks of the window that claims took, and in
    // the slabs of the heap.
    [[nodiscard, gnu::cold, gnu::noinline]] HeapCensus census() const noexcept;

    // Gives each block of each bin back to its slab, with the checks of a
    // flush, and leaves each bin empty and with no mark.  Complexity: linear
    // in the blocks of the bins.
    [[gnu::cold, gnu::noinline]] void flush_bins() noexcept;

    // Opens one lend of the count of the open HeapScopes of the heap, for the
    // time of the body of one scope (the life of a heap).  A detach while a
    // lend is open ends the process.
    [[nodiscard]] ::foundation::core::LendCount<std::uint32_t>::Lend lend_to_scope() & noexcept {
        return scope_lends_.lend();
    }

    // True while a HeapScope of the heap is open.  Only the owner thread asks.
    [[nodiscard]] constexpr bool has_open_scope() const noexcept { return scope_lends_.is_lent(); }

private:
    friend struct detail::HeapOrphanLink;
    friend struct detail::HeapStateDoor;
    friend class detail::LocalBlockDoor;
    friend class detail::AmbientBlockDoor;
    friend class detail::RawHeapDoor;
    friend struct detail::GiveBackDoor;
    friend struct detail::RefillDoor;
    friend struct detail::RemoteDoor;

    // The raw doors (the raw doors): the allocation of a raw word, its erased
    // release, and the ambient free.  Only the door of a HeapScope
    // (LocalBlockDoor), the door of the ambient blocks (AmbientBlockDoor) and
    // the testing door of foundation/heap/RawHeap.h reach them, and the cold
    // bodies of the engine.  So in code that ships, a bin holds only the words
    // of a refill, of the LocalBlocks of a scope and of the owners of the
    // base, and no block has the address 0.

    // One block of a class with a slab, from the bin of the class (the fast
    // paths).  Complexity: O(1), seven instructions with a constant class.  An
    // empty bin takes the cold refill.  The type of the class proves its row,
    // so the subscript needs no check.  Refused names what a refusal of the
    // refill does.  It chooses the refill that the cold branch calls, and it
    // changes no other instruction.
    template <detail::RefusedBlock Refused = detail::RefusedBlock::ends_process>
    [[nodiscard, gnu::always_inline]] AddressWord allocate(SizeClass size_class) noexcept {
        Bin& bin = bins_[size_class.row().raw()];
        detail::BinHead const head = bin.head;
        if (head.word() >= bin.empty_end) [[unlikely]] {
            if constexpr (Refused == detail::RefusedBlock::ends_process) {
                return refill_(size_class);
            } else {
                return try_refill_(size_class);
            }
        }
        bin.head = head.advanced(sizeof(AddressWord));
        return *__builtin_bit_cast(AddressWord*, head.address());
    }

    // A raw word of the class back into the bin of the class (the fast paths,
    // the erased release).  The word came from allocate of this heap with the
    // same class, and only a flush checks that.  The release sets the erased
    // mark of the bin in the store of head, so the flush checks each block of
    // the bin (the erased mark).  The release drops the tag byte of the word
    // first (the tag byte of foundation/alloc/ChunkMap.h), so each bin holds
    // words with no tag, and the window test of a flush reads the address
    // alone.  Complexity: O(1), eight instructions with a constant class, and
    // one more on aarch64 for the tag.  A full bin takes the flush, which sets
    // the mark after its sentinel test.
    [[gnu::always_inline]] void release(SizeClass size_class, AddressWord block) noexcept {
        AddressWord const word = strip_tag(block);
        Bin& bin = bins_[size_class.row().raw()];
        detail::BinHead const head = bin.head;
        if (head.word() <= bin.full_limit) [[unlikely]] {
            flush_(size_class, word, detail::ReleaseKind::erased);
            return;
        }
        detail::BinHead const next = head.retreated(sizeof(AddressWord));
        *__builtin_bit_cast(AddressWord*, next.address()) = word;
        bin.head = next.with_mark(detail::BinMark::erased);
    }

    // A raw word of the class back to the heap of its chunk (the ambient
    // free).  A block of this heap goes to the bin through release.  A block
    // of another heap goes into the open envelope of (owner, class) in the
    // outbox, and never touches the block.  A slot of another key and a full
    // envelope take the cold post, which sends the open envelope to the inbox
    // of its owner with one exchange and opens an envelope of the key.  So no
    // path takes a lock, waits or calls the kernel.  An address outside the
    // window reads no entry of the map: it takes the cold post, which claims
    // a heap for the sentinel and ends the process for each other heap.  So
    // no foreign address reaches a bin, where the next allocation of its
    // class would give it to a new owner.  The free drops the tag byte of the
    // word first, as release does, so the window test, the bins and the
    // envelopes read the address alone.  Complexity: O(1); the window test,
    // the owner test, then the release or the store of one word.
    [[gnu::always_inline]] void release_any(SizeClass size_class, AddressWord block) noexcept {
        AddressWord const word = strip_tag(block);
        if (static_cast<std::uint64_t>(word) - static_cast<std::uint64_t>(window_base_) >= window_bytes_) [[unlikely]] {
            post_and_open_(size_class, word);
            return;
        }
        ChunkOwner const owner = chunk_map_.owner_of(word);
        if (owner == self_) [[likely]] {
            release(size_class, word);
            return;
        }
        OutboxSlot& slot = outbox_[outbox_slot_of(owner, size_class)];
        if (slot.key != envelope_key_of(owner, size_class)) [[unlikely]] {
            post_and_open_(size_class, word);
            return;
        }
        std::uint64_t const cursor = slot.cursor;
        if (cursor == slot.end) [[unlikely]] {
            post_and_open_(size_class, word);
            return;
        }
        *__builtin_bit_cast(AddressWord*, cursor) = word;
        slot.cursor = cursor + sizeof(AddressWord);
    }

public:
    // True when the own entry is at offset 8, after the map word, the bins
    // start at the second line and the outbox starts a line: the places of
    // the design probe.  NamedBytes of foundation/reflect/NamedBytes.h in the
    // check file of this header names each byte of the state.
    [[nodiscard]] static consteval bool has_probe_shape() noexcept {
        return offsetof(HeapState, self_) == 8 && offsetof(HeapState, bins_) == 64 && sizeof(Bin) == 24
            && offsetof(HeapState, outbox_) % 64 == 0 && sizeof(OutboxSlot) == 32;
    }

private:
    // The cold post of the ambient free (Remote.cpp): claims a heap for the
    // sentinel, else posts the open envelope of the slot of (owner, class),
    // opens an envelope of the key and writes the block into it.  An envelope
    // of a class with one word (envelope_words_of) posts at once.
    [[gnu::cold, gnu::noinline]] void post_and_open_(SizeClass size_class, AddressWord block) noexcept;

    // Counts one slow path, and runs the tick at each kHeapTickPeriod-th one
    // (the ticks).  Each slow path of a claimed heap calls it first.
    // Complexity: O(1) between two ticks.
    // The class of the slow path, a refill or a flush of its bin, is active
    // in the period of the tick.  A post names no class.
    void count_slow_path_(::foundation::core::Option<SizeClass> active) noexcept {
        note_active_(active);
        ticks_ = ticks_.advanced(std::uint64_t{1});
        if (ticks_.word() % kHeapTickPeriod == 0) [[unlikely]] {
            tick_(active);
        }
    }

    // Puts the class, when there is one, into the active classes of the
    // period, at its key.  Complexity: O(1).
    void note_active_(::foundation::core::Option<SizeClass> active) noexcept {
        for (SizeClass const size_class : active) {
            active_classes_.set(size_class.key());
        }
    }

    // The tick (Remote.cpp): posts each open envelope of the outbox, gives each
    // envelope of the inbox and each waiting envelope back, gives half of each
    // idle bin back to its slabs, and starts a new period with the active class
    // alone.  It reads no clock and issues no system call.  Complexity:
    // O(kOutboxSlots), O(n) for n words of the envelopes, and O(m) for m blocks
    // of the idle bins.
    [[gnu::cold, gnu::noinline]] void tick_(::foundation::core::Option<SizeClass> active) noexcept;

    // Gives the older half of the blocks of each bin whose class had no
    // refill and no flush in the period back to their slabs (Flush.cpp, the
    // ticks).  An active bin keeps its blocks, so the bin of a refill or of a
    // flush in progress does not change.  Complexity: O(m) for m blocks of
    // the idle bins.
    void shrink_idle_bins_() noexcept;

    // Takes each linked envelope out of the inbox (Remote.cpp, the waiting
    // envelopes).  The first envelope of the class wanted, when the caller names
    // one, fills the empty bin of the class, and the result counts its words
    // there.  Each other envelope of a waiting class goes to the front of the
    // list of its class, and the words of each envelope of a larger class go
    // home.  It stops at a missing link of the inbox and returns.  Complexity:
    // O(1) for each envelope of a list, and O(n) for n words of the others.
    [[nodiscard, gnu::noinline]] ::foundation::core::ElementCount
    sort_inbox_(::foundation::core::Option<SizeClass> wanted) noexcept;

    // The same when the inbox has a linked envelope, else zero with two loads
    // and no call.  The flush and a refill with no waiting envelope call it
    // each time.
    [[nodiscard, gnu::always_inline]] ::foundation::core::ElementCount
    sort_linked_inbox_(::foundation::core::Option<SizeClass> wanted) noexcept {
        HeapInboxConsumer consumer{};
        if (!inbox_.queue_.has_linked_node(consumer)) [[likely]] {
            return ::foundation::core::ElementCount{std::size_t{0}};
        }
        return sort_inbox_(wanted);
    }

    // Sorts one taken envelope (the sort).  FILLED counts the words in the bin
    // of the class wanted.
    void sort_envelope_(EnvelopeLease lease, ::foundation::core::Option<SizeClass> wanted,
                        std::size_t& filled) noexcept;

    // Puts the words of the taken envelope of the class into the bin of the
    // class from FILLED on, to half of the bin, and FILLED counts them.  The
    // other words go home.  Complexity: O(n) for n words.
    void fill_from_envelope_(EnvelopeLease lease, SizeClass size_class, std::size_t& filled) noexcept;

    // Fills the empty bin of a waiting class from the list of the class, and
    // gives the count of the words that it put there.  The first envelope gives
    // at most half a bin, and its other words go home.  Each next one comes only
    // when it fits whole into the rest of the half.  Complexity: O(n) for n
    // words.
    [[nodiscard, gnu::noinline]] ::foundation::core::ElementCount fill_from_waiting_(SizeClass size_class) noexcept;

    // The words that the envelopes give to the empty bin of the class at a
    // refill: from the list of the class, else from the inbox, else zero with
    // three loads and no call.  Each branch has one compare, because
    // -fharden-compares doubles a compound condition.  With kWordsPassTheBitmap,
    // the words go home, and the result is zero.
    [[nodiscard, gnu::always_inline]] ::foundation::core::ElementCount
    take_from_envelopes_(SizeClass size_class) noexcept {
        if constexpr (kWordsPassTheBitmap) {
            static_cast<void>(sort_linked_inbox_(::foundation::core::none));
            if (is_waiting_class(size_class)) give_back_list_(waiting_[size_class.row().raw()]);
            return ::foundation::core::ElementCount{std::size_t{0}};
        } else {
            if (is_waiting_class(size_class)) {
                if (!waiting_[size_class.row().raw()].is_none()) return fill_from_waiting_(size_class);
            }
            return sort_linked_inbox_(::foundation::core::Option<SizeClass>::some(size_class));
        }
    }

    // Gives the words of a taken envelope back to their slabs with the checks
    // of each block (Remote.cpp).  The empty envelope stays as a spare of this
    // heap, or goes back to its origin when this heap holds kKeptEnvelopes
    // spares (the return).  Complexity: O(n) for n words.
    void give_back_envelope_(EnvelopeLease lease) noexcept;

    // Gives each envelope of the list of a waiting class back, and leaves the
    // list empty.  Complexity: O(n) for n words.
    void give_back_list_(EnvelopeLink& front) noexcept;

    // Gives each envelope of the inbox and each waiting envelope back
    // (Remote.cpp, the waiting envelopes).  After it, only an envelope behind a
    // missing link of the inbox still holds words.  It reads no heap but this
    // one.  Complexity: O(n) for n words.
    [[gnu::cold, gnu::noinline]] void give_back_all_waiting_() noexcept;

    // The inbox after a fork (the repair after a fork of
    // foundation/alloc/Root.h): drains the inbox, and when the drain ends at
    // a missing link, which no producer of the child stores, gives the front
    // and the back envelope back and leaves the inbox empty.  The envelopes
    // between the missing link and the back have no name in the child, and
    // their blocks stay taken: at most one envelope for each push after the
    // stopped one.  Only the repair calls it, on the owner thread of the
    // heap.  Complexity: O(n) for n words of the inbox.
    void reset_inbox_after_fork_() noexcept;

    // One bin (the bins): three addresses of the bin stacks.  head is a
    // BinHead: the address of the next word, with the erased mark in its bit
    // 0, which no address of a word holds.  full_limit is full_begin plus the
    // mark mask of a BinHead, so the test of a full bin holds with and
    // without the mark.  The three words of a new bin are zero, so it is
    // empty and full at once, and it has no mark.
    struct Bin final {
        detail::BinHead head{};
        std::uint64_t empty_end = 0;
        std::uint64_t full_limit = 0;
    };

    // A block of a LocalBlock back into the bin of its class (the fast paths,
    // the local release).  The type of the block proves each check of a
    // flush that the erased mark names, so the release keeps the mark as it
    // is.  Only LocalBlockDoor calls it.  Complexity: O(1), seven
    // instructions with a constant class.
    [[gnu::always_inline]] void release_local_(SizeClass size_class, AddressWord block) noexcept {
        Bin& bin = bins_[size_class.row().raw()];
        detail::BinHead const head = bin.head;
        if (head.word() <= bin.full_limit) [[unlikely]] {
            flush_(size_class, block, detail::ReleaseKind::local);
            return;
        }
        detail::BinHead const next = head.retreated(sizeof(AddressWord));
        *__builtin_bit_cast(AddressWord*, next.address()) = block;
        bin.head = next;
    }

    // The cold body of an empty bin: claims a heap for the sentinel, or
    // takes half a bin from the slabs of the class (Refill.cpp).  The bin is
    // empty, so the refill clears its mark.  A refusal of the root, of the
    // heap table or of a chunk ends the process in refill_, and gives the
    // address 0 in try_refill_.
    [[nodiscard, gnu::cold, gnu::noinline]] AddressWord refill_(SizeClass size_class) noexcept;
    [[nodiscard, gnu::cold, gnu::noinline]] AddressWord try_refill_(SizeClass size_class) noexcept;

    // The body of a full bin: claims a heap for the sentinel, or gives back
    // the older half of the bin and pushes the block (Flush.cpp).  The mark
    // of the bin chooses the checks of the give-back, and an erased release
    // sets the mark after it.  A stream of releases runs it once for each
    // half bin, so it is speed code with no cold mark: a cold body is code for
    // size, and its copy of the newer half takes two branches for each word.
    // The fast path calls it on an unlikely branch.
    [[gnu::noinline]] void flush_(SizeClass size_class, AddressWord block, detail::ReleaseKind kind) noexcept;

    // Takes up to wanted free slots of the partial slab of the class,
    // lowest first, into the words from first, and gives the count.  The
    // type of wanted proves at least one, so each turn of its loops takes one
    // block before its tests.  A slab that has no free slot after it leaves
    // the partial heap (Refill.cpp).
    [[nodiscard]] ::foundation::core::ElementCount take_slots_(SizeClass size_class, SlabBuilt slab, AddressWord* first,
                                                               ::foundation::core::NonZeroCount wanted) noexcept;

    // The proof that this heap is claimed (the claimed heap): the test of the
    // owner entry, which the sentinel does not pass.  Each caller tests the
    // sentinel first, so the check never fails in correct code.
    [[nodiscard]] ClaimedHeap claimed_() const noexcept {
        CRUCIBLE_FATAL_INVARIANT(self_ != ChunkOwner::none);
        return ClaimedHeap{self_};
    }

    // Gives the count blocks of the class from first back to their slabs or
    // to their chunks of large runs, with the checks that the erased mark of
    // the bin names (the give-back of a run of Flush.cpp, and the erased mark).
    // The slabs take the blocks through GiveBackDoor, in one walk.  Complexity:
    // O(n) for n blocks.
    void give_back_marked_(detail::BlockChecks checks, SizeClass size_class, AddressWord const* first,
                           ::foundation::core::ElementCount count) noexcept;

    // The checks of a give-back of the bin: each_block while it has the
    // erased mark.
    [[nodiscard]] static detail::BlockChecks checks_of_(Bin const& bin) noexcept {
        return bin.head.mark() == detail::BinMark::erased ? detail::BlockChecks::each_block
                                                          : detail::BlockChecks::each_slab;
    }

    // Half of the words of the bin: the words of a refill.
    [[nodiscard]] static std::size_t half_of_(Bin const& bin) noexcept {
        return (bin.empty_end - (bin.full_limit - detail::BinHead::mark_mask)) / sizeof(AddressWord) / 2;
    }

    // Takes the chunk with the lowest address of the chunks with no live block
    // out of the heap, for the chunk source, or gives none (Refill.cpp, the
    // empty chunks).  kept is an empty slab heap of the id kEmptySmallHeap at
    // the first call, and the caller calls until the call gives none.  Between
    // two calls it holds the empty small slabs of the chunks with a live block
    // that the calls passed, and the last call puts them back.  Only the owner
    // thread calls it.  Complexity: for all calls, O(n log n) for n empty
    // slabs, and O(kUnitsPerChunk) for each chunk of them.
    [[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Option<OwnedChunk>
    take_empty_chunk_(SlabHeap& kept) noexcept;

    // Moves the chunk of the record of its unit 0 from the slab heap of the
    // longest free run of the map before to the one of the map after.  A
    // map with no free unit is in no slab heap (Refill.cpp).
    void file_large_chunk_(SlabBuilt chunk, UnitMap before, UnitMap after) noexcept;

    // Gives the count blocks of a class of the large runs from first back to
    // their chunks, with the checks of a give-back (Flush.cpp).
    void give_back_large_(SizeClass size_class, AddressWord const* first,
                          ::foundation::core::ElementCount count) noexcept;

    BiasedChunkMap chunk_map_{};
    ChunkOwner self_{ChunkOwner::none};
    std::uint16_t self_padding_{0};
    // The units of the chunk of small slabs that a slab took.  A new heap
    // has no such chunk, so its count is full.
    std::uint32_t small_units_{kUnitsPerChunk};
    ChunkIndex small_chunk_{0};
    std::uint32_t chunks_taken_{0};
    // A copy of the base and of the bytes of the window, and the views of
    // its slab records and of its chunk records, so a flush reads no root.
    AddressWord window_base_{};
    std::uint64_t window_bytes_{0};
    SlabView slab_records_{};
    ChunkView chunk_records_{};
    // The classes with a refill or a flush of their bin in the period of the
    // tick: the bit of class c is c - 1 (the ticks).
    ActiveClasses active_classes_{};
    // The bin of each class, at the index of the class.  Index 0 names no
    // class.
    Bin bins_[kSizeClassCount + 1]{};
    // The partial slabs of each class with a slab, at the index of the class
    // (the slab heap of foundation/alloc/SlabHeap.h).  The row fills the
    // bytes from the end of the bins to the outbox, so the outbox starts at
    // offset 2048.  The other slab heaps lie after the hot fields.
    SlabHeapRow<kLastMediumClass + 1> partial_ = slab_heap_row<kFirstPartialHeap, kLastMediumClass + 1>();
    // The open envelopes of the remote frees of this heap, at the slot of
    // (owner, class) (foundation/alloc/Envelope.h).
    OutboxSlot outbox_[kOutboxSlots.value()]{};
    // The envelopes that other heaps post to this heap.  Only the owner
    // takes, and any thread pushes.
    HeapInbox inbox_{};
    // The head of the spare list of this heap: the link to the first spare
    // envelope, or none, and a tag (the envelope table of
    // foundation/alloc/Envelope.h).  Each spare links the next one.
    SpareHead spare_head_{};
    // The refills that an envelope of the inbox served with no bitmap work
    // (the census).
    std::uint64_t envelope_refills_ = 0;
    // The envelopes in the spare list.
    SpareEnvelopes spare_count_{std::uint32_t{0}};
    std::uint32_t spare_count_padding_ = 0;
    // The slots of the outbox that hold an open envelope, so a flush of an
    // outbox with none open is one load (foundation/alloc/Outbox.h).
    std::uint32_t open_envelopes_ = 0;
    std::uint32_t open_envelopes_padding_ = 0;
    // The thread that holds the heap, or no thread for the sentinel and for
    // an orphan (the life of a heap).  Only the holder stores, and it stores
    // only its own identity.
    ::foundation::core::Atomic<::foundation::core::ThreadIdentity, ::foundation::core::ThreadClaim> holder_{};
    // The link of the orphan stack of the node of the heap, which the stacks
    // of the root write (foundation/alloc/Orphans.h).
    ::foundation::core::Atomic<RecordLink<HeapState, HeapSlotTag>> orphan_link_{};
    // The node of the heap: the slot of the NUMA node of its first claim, on
    // whose orphan stack a detach puts it.
    HeapNode node_{::foundation::core::StaticIndex<0>{}};
    // The open HeapScopes of the heap (lend_to_scope).
    ::foundation::core::LendCount<std::uint32_t> scope_lends_{};
    std::uint32_t life_padding_ = 0;
    // The slow paths of the heap since its claim (the ticks).
    HeapTick ticks_{};
    // The empty slabs of each slab kind (the slab heap of
    // foundation/alloc/SlabHeap.h).
    SlabHeap empty_small_{kEmptySmallHeap};
    SlabHeap empty_medium_{kEmptyMediumHeap};
    // The chunks of large runs with a free unit, by the length of their
    // longest free run: index k holds the chunks whose longest run is k + 1
    // units (the large runs).  Each chunk is in one slab heap as the link of
    // its unit 0, keyed by its address.
    SlabHeapRow<kUnitsPerChunk> large_chunks_ = slab_heap_row<kFirstLargeRunHeap, kUnitsPerChunk>();
    // The waiting envelopes of each waiting class, at the index of the class:
    // the link of the first one, and each one links the next through
    // next_listed.  Index 0 names no class.
    EnvelopeLink waiting_[kLastWaitingClass + 1]{};
    // The bytes to the end of the last cache line.
    std::uint8_t tail_spare_[28]{};
};

namespace detail {

// The member of a HeapState that links it into an orphan stack of the root
// (NodeStacks of foundation/alloc/Orphans.h).  Only the stacks write the
// link, and only while no thread holds the heap.
struct HeapOrphanLink final {
    static constexpr auto member = &HeapState::orphan_link_;
};

}  // namespace detail

// The heap of each thread before its claim (the sentinel).
CRUCIBLE_PROCESS_WIDE inline constinit HeapState sentinel_heap_{};

// The cell of each thread (the cell).
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local HeapState* tls_heap_ = &sentinel_heap_;

// The heap of the calling thread: the sentinel before its claim.
// Complexity: O(1), one read of the cell.
[[nodiscard, gnu::always_inline]] inline HeapState& current_heap() noexcept { return *tls_heap_; }

[[nodiscard]] inline bool is_sentinel(HeapState const& heap) noexcept { return &heap == &sentinel_heap_; }

namespace detail {

// The claim of the cold paths of the engine: the refill, the flush and the
// post of a thread on the sentinel claim its heap and run the call again on
// it.  Each door that reaches those paths holds the allocation capability at
// its own call site.  A refusal of the root or of the heap ends the process:
// a release has no way to give an error.  An allocation that can fail claims
// through try_claim_calling_heap_ of foundation/alloc/Root.h.
// src/foundation/alloc/Root.cpp holds the body (the life of a heap of
// foundation/alloc/Root.h).
[[nodiscard, gnu::cold, gnu::noinline]] HeapState& claim_calling_heap_() noexcept;

// The repair after a fork (the repair after a fork of
// foundation/alloc/Root.h): the child hook of the root runs it at once after
// a fork of the C library, and each slow path of a heap runs it, so a fork
// with no hook repairs at the first slow path of the child.  It reads the
// canary and returns when the canary is live, before the init, and after the
// repair of this process.  src/foundation/alloc/Root.cpp holds the body.
[[gnu::cold, gnu::noinline]] void repair_after_fork_() noexcept;

// True when a repair after a fork sealed the heap of the entry: its thread is
// not in this process, so no drain takes an envelope from its inbox (the
// repair after a fork of foundation/alloc/Root.h).  Complexity: two loads.
[[nodiscard]] bool is_sealed_heap_(ChunkOwner owner) noexcept;

// Counts the blocks of an envelope that a post into a sealed heap dropped.
void count_dropped_blocks_(EnvelopeWords words) noexcept;

}  // namespace detail

// The heap of the calling thread after its claim: a thread on the sentinel
// takes an orphan heap or a fresh slot of the heap table of the root and
// writes the cell, and a thread that holds a heap gets it back.  The claim
// takes the allocation capability, so each claim shows the word Alloc at its
// call site.  The door is inline and reads nothing of the tag, so no caller
// takes the address of the tag: the copy of the tag is user-provided, so a
// call that passed it would pass its address, and the frame of a loop of a
// scope would get a stack canary.
[[nodiscard, gnu::always_inline]] inline HeapState&
claim_thread_heap(::foundation::core::Alloc const& capability) noexcept {
    static_cast<void>(capability);
    return detail::claim_calling_heap_();
}

// The heap of the calling thread after its claim: one read of the cell, and
// the cold claim only for a thread on the sentinel.  GCC compiles a function
// that calls a cold function on each path as cold code, and each body that
// it calls too, so a door that opens a scope reads its heap here.
// Complexity: O(1).
[[nodiscard, gnu::always_inline]] inline HeapState& thread_heap(::foundation::core::Alloc const& capability) noexcept {
    static_cast<void>(capability);
    HeapState& heap = current_heap();
    if (is_sentinel(heap)) [[unlikely]] {
        return detail::claim_calling_heap_();
    }
    return heap;
}

}  // namespace foundation::alloc
