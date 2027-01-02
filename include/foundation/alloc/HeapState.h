#pragma once

// The state of a heap of the allocator of the base: its slabs, its envelopes
// and its life, behind the front of foundation/alloc/HeapFront.h, which holds
// its bins, its fast paths and the cell of each thread.
//
//   HeapState          the state of one heap: its front, the slab heaps of its
//                      slabs, its outbox and its inbox, on cache lines of its
//                      own
//   heap.release_any(c, b)
//                      the block b of the class c back to the heap of its chunk
//                      (the ambient free), a raw door
//   heap.census()      the counts of the chunks, slabs and blocks of the heap
//                      (the census, a testing door)
//   heap.flush_bins()  gives each block of each bin back to its slab
//   sentinel_heap_     the state of a thread before its claim (the sentinel
//                      heap)
//   current_heap()     the heap of the calling thread, or sentinel_heap_
//   claim_thread_heap(alloc)
//                      the heap of the calling thread after its claim, with
//                      the allocation capability
//   thread_heap(alloc) the same heap, with the claim on a cold branch
//   ClaimedHeap        the proof that a heap is claimed, not the sentinel:
//                      each chunk path and each window door takes it
//
// Bin stacks
//   The bin stacks sit in the slot of the heap in the heap table, after the
//   HeapState (the decision of 2026-11-20): the tail of the record of the
//   slot, whose first byte RecordView::tail_of of foundation/alloc/Records.h
//   gives.  That is the one door of their place.  A claim writes the HeapState
//   and the three addresses of each bin, and no word of a stack: the pages of
//   the stacks stay the zero pages of the kernel until the first refill or
//   release of their class.
//
// Refill and flush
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
//   second release).  These checks run for each block, and they see only an
//   address that reaches a flush.  The types of the typed door forbid each of
//   these releases, and the checked mode finds each one at the release itself
//   (design 12).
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
//   The words of a waiting envelope are taken slots of their slabs.  The flush of
//   all bins and the end of the thread give each waiting envelope back to the slabs,
//   and a post that finds no spare envelope gives one back.  A tick gives each one
//   back in slices (the ticks).  A slow path sorts at most kSlowPathEnvelopes (the
//   budget of a drain of foundation/alloc/Envelope.h).
//
//   A block that came home with no envelope is on the list of the inbox (the full
//   table and the few words of foundation/alloc/Envelope.h).  A refill with no
//   waiting envelope and a flush give at most kSlowPathEnvelopes of these blocks
//   home, and the tick, the flush of all bins and the end of the thread give each
//   one.
//
//   The give-back checks each word, and it ends the process at a second
//   release.  The words that a refill puts into the bin have no check before
//   the flush of that bin.  Two waiting envelopes can hold one block after a
//   second release of a raw word.  When both reach the bin one after the other,
//   two allocations can get the block before a flush finds it.  An owner of the
//   base releases its block one time, because its move and its end leave no
//   second name.  So only a raw release can make such a pair.
//
//   In a build with ASan or TSan, each word passes the bitmap on its way into
//   the bin (kWordsPassTheBitmap).  A refill gives each waiting envelope of its
//   class home first, and then it takes its blocks from the slabs.  So the
//   second word of such a pair ends the process at the refill.  No build finds
//   a second release whose envelope comes after the heap gave the block out
//   again: it looks like the release of the new owner.
//
// Empty chunks
//   A live thread keeps some chunks with no live block, whose next refill takes
//   them: kLeastKeptChunks, or one for each kChunksPerKept chunks of the heap when
//   that is more.  Each tick gives the other ones to the chunk source, the ones
//   with the highest addresses, so the blocks pack toward the low chunks.  The
//   heap counts its chunks and its empty chunks, so a tick with no surplus is one
//   compare.  The count of the slow paths decides, and not a clock, so the same
//   calls give the same chunks back.  A kept chunk loses its pages to the page
//   steps.
//   The end of the thread gives each empty chunk to the source.  Each chunk goes
//   there as a dirty chunk of the node of the heap (the dirty chunks of
//   foundation/alloc/Window.h).  A claim that adopts an orphan drains its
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
//   toward the low chunks, as the slabs do.  One word has a bit for each slab
//   heap that holds a chunk, so the refill reads no empty one.
//   A flush ends the process at each check of a slab flush: an address
//   outside the window, a chunk of another heap, an address that is not the
//   first byte of a unit, a unit that starts no run of the class, and a run
//   that is free already (a second release).  A chunk with each unit free
//   stays with the heap, in the slab heap of the runs of 32 units, until a tick
//   finds a surplus of empty chunks.
//   Complexity: a refill reads one root for each length with a chunk, at most 32.
//   A refill and a flush move one chunk between two slab heaps, O(log n) amortized
//   for n chunks.
//
// Census
//   census() walks the chunks of the window that the heap owns, and the
//   slabs of each, and it counts the live slots, the empty, partial and full
//   slabs, the slabs of each slab heap and the blocks in the bins.  It also
//   counts the chunks of large runs, their live runs, and the chunks whose runs
//   and unit map do not agree.  A test
//   reads it after each step.  It writes nothing, and only the owner thread
//   calls it.  It reads the map entry of each claimed chunk with an acquire
//   load, also an entry that another heap writes at the same time.  So the
//   read is no race, but its counts hold only when no other thread takes a
//   chunk during the call.
//
// Ticks
//   A heap counts its slow paths: each refill, each flush of a full bin and
//   each post of the ambient free.  At each kHeapTickPeriod-th one, the tick
//   posts each open envelope of the outbox, and starts a drain of the waiting
//   envelopes.  So a busy thread that never parks, such as a pool worker that
//   steals, holds an open envelope for at most kHeapTickPeriod slow paths, not for
//   as long as it stays busy.  The count is a HeapTick, a Stamp of 64 bits, which no
//   process passes.
//
//   A drain runs in slices, because many envelopes can wait after a sleep.  A slice
//   sorts at most kSlowPathEnvelopes of the inbox and gives at most kDrainSlice
//   waiting envelopes home, and the next slice comes kDrainSliceGap slow paths later.
//   The drain goes from class to class and takes the whole list of a class when it
//   reaches the class.  An envelope that comes later waits for the next drain, so a
//   drain ends also while other threads free blocks of the heap.  A drain with a
//   rest goes on through a tick, and the next one starts at the tick after its end.
//
//   No tick and no slice of a drain reads a clock or issues a system call, so a
//   replay ticks in the same order (DetSafe).  Each claim starts the count again, so
//   the turn of a tick depends on the calls of the thread alone, and not on the
//   orphan that the thread adopts.  The fast paths do not count.
//
//   The tick also gives back the blocks that a bin held for no use.  A class
//   whose bin had no refill and no flush in the period of the tick is idle:
//   its bin never ran empty or full, so its blocks sat between the two.  The
//   tick gives the older half of each idle bin of a class before kFirstIdleClass back
//   to its slabs, and the half is rounded up.  So a class that a thread stops to use
//   holds half as many blocks after each period, and none after eight.
//   The slow paths record the active classes in active_classes_, and the
//   fast paths record nothing, so they do not change.
//
// Idle bins of large blocks
//   The bins of the classes from kFirstIdleClass on, 160 KiB, can hold 24 MiB of a thread.  So
//   such a bin does not wait for a tick.  It goes home whole when its class had no refill and
//   no flush in a period of kIdleBinPeriod slow paths, and the next page steps give its pages
//   back.  A take that finds its bin ready runs no slow path, so it does not count as a use.
//   A class with such takes alone pays one refill in each second period: the refill is the use of
//   one period, and the bin goes home at the end of the next one.
//   The bins of the classes before that one hold less than 3 MiB together, and a thread with
//   many small sizes comes back to them after more slow paths than one period.
//   Each whole count of kIdleBinPeriod is a turn.  A turn reads the bins only when a class of
//   the period before had no slow path in this one.  So a thread that stays with its classes
//   pays for one compare of two words.  Such a turn gives home each bin with no active class,
//   also one whose blocks came back with no flush.  A block that comes back after the last such
//   turn waits for the tick, which reads the bins too.
//   The count of the slow paths decides, and not a clock, so the same calls give the same
//   addresses (DetSafe).
//   Each turn also gives the kept large block home (the kept block of
//   foundation/alloc/AmbientBlock.h).
//
// Page steps
//   A heap gives its free pages back to the kernel once for each flip of the
//   purge epoch of the chunk source (the free pages of
//   foundation/alloc/FreePages.h).  Each slow path looks at one word of the root,
//   which changes at each flip and in a child of a fork (the look of
//   foundation/alloc/Purge.h).  A task boundary of a pool looks too.  So a thread
//   with few slow paths starts a step at its first one after a flip, and not at its
//   next tick.  A look costs two loads and one compare.
//   A step runs in slices of kPageSlice, and the next slice comes kPageSliceGap slow
//   paths later.  Each slice gives its runs back in one call of the kernel.  A thread that
//   gives a block back and takes one 100 times in a second has about 20 slow paths between
//   two flips, so a slice holds many runs, and few slices end the step.  A slow path that
//   sees a flip is an event, and an event runs one slice.  So a refill makes one call of the
//   kernel for its pages at most, and it waits for one at most, when the kernel takes each run.  When it
//   refuses a run, that run and each later one of the slice take a call of their own.  An event
//   whose tick made a call for a box or waited for one had its call, so it runs no slice, and the
//   take after it offers no box to the purger again.
//   A slow heap leaves the calls to the purger that serves its boxes (foundation/alloc/RunBox.h).
//   Its slice walks until each of its boxes is full, and the purger makes the calls.  A later
//   slice reads the answer for a box first, and then it fills that box again.  When a burst of slow
//   paths comes before an answer, the later slices of it make their own calls, because the thread can
//   sleep after the burst (the bound there).  A take of a page
//   of a box with no answer takes that page out of it first, and it waits only for a call that
//   runs already.  A chunk with such a page leaves the heap after the call, which the heap makes itself when the
//   purger did not start it.  The end of a thread makes its own calls.  A busy heap does so too,
//   because it has many slices between two looks of the purger, and its boxes would keep their
//   pages.  A heap that turns busy takes its boxes back, and it makes the call for one of them at each
//   slice.  When a step has no rest and the purger gives no answer for too long, a slow heap does the
//   same up to its next look, and its slices stay large (HeapPace::alone).
//   A thread can sleep after a task boundary, so the look there runs a slice also when a box has
//   no answer.  A box that came back goes to the purger again then, and no page waits in it for the next
//   slow path of the thread.
//   A page that is free for its first step is due at the next one.  A slice that finds one tells
//   the root, and the purger then looks for a full box soon after the next flip.
//   A busy heap has the turn of a slice many times in that period, so its slices are
//   smaller, kBusyPageSlice, and each wait is shorter.  A heap is busy when it had
//   kBusyHeapPaths or more slow paths between the last two looks that found a flip.  Before
//   the second such look, a thread knows no such count, and its heap counts as busy.  The
//   count is no rate.  A look comes at a repair after a fork and at a second flip of one trim
//   too.  Such a short period makes a busy heap slow, and its slices are large, up to the
//   next flip.
//   A kernel before Linux 6.15 has no call for many runs, and a filter of system calls can
//   refuse it (has_call_for_ranges of foundation/os/PageSource.h).  Each run then costs a
//   call, so a slice of a busy heap is kSingleRunSlice there, and one of a slow heap
//   kSplitPageSlice.  Behind a filter, the first slice of the process learns that, and it
//   alone makes a call for each of up to 64 runs.
//   A step with a rest goes on through a flip, and the next step starts kPageSliceGap
//   slow paths after its end.  A step reads the record of each chunk of the heap, and it
//   walks only the chunks that can have a free page with a frame (the page sets of
//   foundation/alloc/Metadata.h).  So a heap that gives no block back has nothing to walk.
//   The end of a thread runs one slice too, when an epoch is new or a step has a
//   rest.  So a program of many threads that end before their first tick gives its
//   free pages back, one slice for each thread.
//   The purger of the process flips the epoch by its clock, so the turn of a step
//   is not the same in each run.  A step moves no block and changes no slab heap,
//   so each address that a take gives stays the same (DetSafe).  Each act that can
//   change an address stays with the count of the tick.
//
// Visits
//   A heap gives its free pages back in its own slow paths, so a thread that sleeps gives none
//   back.  The purger of the process visits such a heap in its place.  A visit runs one slice of
//   the page step that fills the boxes of the heap, and the purger makes the call for them after
//   it (foundation/alloc/RunBox.h).  So a visit makes no call for its pages.  Its boxes stand in no
//   chain, so the thread of another heap never waits for a visit or for its call.
//   It moves no block and changes no bitmap, so each address that a take gives stays the same.
//
//   The purger visits a whole heap only while the memory of the process runs out, and only until the heaps
//   at rest gave the pages that are missing (MemoryShortage of foundation/alloc/Purge.h).  While memory
//   is free, or full with a use that does not grow, nobody uses a page that a sleeping thread gives, and
//   the thread would pay for it when it wakes.  The heap with the longest rest comes first, because its
//   thread wakes least likely soon.  So a small shortage costs only the threads that slept longest.
//   Of two equal rests, the heap that a claim built last comes first.
//   Some pages stand offered before the memory runs out (the ready pages of fixy/os/MemoryHelper.h).
//   They come from the upper half of the chunks of a heap, and a heap gives them one time in a rest
//   (VisitReach of foundation/alloc/Purge.h).  A refill takes the slab with the lowest address first, so
//   the first takes of a thread that wakes find pages with no offer.  A thread that uses its whole heap
//   again pays 0.17 us for each offered page.  The steps for a shortage still go over the whole heap.
//   The pages that a visit offered count as given until the thread looks at a slow path again.  After
//   that, the thread can have written each of them, and the purger takes the pages of another heap.
//   The call offers the pages to the kernel and takes no frame (the offers of
//   foundation/os/PageSource.h).  A frame costs the thread a page fault of some microseconds, and one
//   that wakes often needs hundreds of its pages at once.  An offered page keeps its frame until the
//   kernel needs it, so its next write often takes no page fault.  That write still costs more than one
//   to a page with no offer, because the processor marks the page again in the page table.  When the
//   host or a cgroup needs memory, the kernel takes offered pages with no write to a swap.  The own slow
//   paths of an awake thread still give the frames of its aged pages back.
//   An offered page is a clean one in the page sets of foundation/alloc/Metadata.h, so no later step
//   looks at it.  The first take of a block on it ends that, and the first write of the program to the
//   page ends the offer.
//   The visits are a part of each step of the purge of the host (foundation/alloc/Purge.h).
//
//   The visits can stop in the middle of a heap, when the missing pages are found or when the thread
//   wakes.  The thread never goes on with their step, because its own slices take the frames: it would
//   wait for a call over many pages, and then for the page faults on them.  So the visits have a cursor of
//   their own, and a step that the thread began waits for the thread.
//
//   The gate of the heap keeps the two apart (foundation/core/RecallGate.h).  Each slow path is a use of
//   the owner, which costs two stores.  A visit is a recall, and the purger pays for the barrier.  One
//   barrier serves the gates of many heaps, so busy threads that look at rest delay no visit.  A visit
//   comes only after flips that the thread did not see.  So a slow path that finds the word of the look as
//   it was meets no visit, and it does not read the gate.  A take from a bin and a release into a bin pass
//   no gate, because a visit reads no bin: the blocks of a bin are taken slots.  So the pages under the
//   blocks of the bins stay, at most one for each block of a small class.
//
//   A heap is at rest when its thread looked at no slow path for the last kFlipsToRest news of the
//   purger: a flip that asks the heaps, or a period that passed (the look of foundation/alloc/Purge.h).
//   The first step offers each of its free pages, also a page that no step saw before.  With one of the
//   news in each period, each such page was free for a whole period.  But a memory helper that did not
//   find enough pages asks the heaps at two flips, one directly after the other (scarce memory of
//   fixy/os/MemoryHelper.h).  Then a thread that works with no slow path between them counts as one at
//   rest too.  It keeps each byte of its blocks, and the next use of a free page pays for the offer.
//   The purger visits the heap until kStepsAtRest whole steps ended, and the
//   last one asks again for the pages that the kernel refused.  Then the heap costs the purger two loads
//   up to the next slow path of the thread.  The heap of an ended thread is at rest too.  The end of a
//   thread and flush_bins free the pages under the blocks of the bins, so each of them counts as a look,
//   and the steps start again.
//
//   A purge of the host flips only after its visits.  A visit that did not run holds no flip, and a heap
//   whose boxes all wait in the chain holds none, because its thread filled them and only a call empties
//   them.  So neither stuck threads nor a slow chain stop the purge.
//
//   An owner that comes to a slow path while the purger waits for its barrier takes the gate back, and
//   that visit does not run.  An owner that comes during the walk waits for its end.  A visit walks at most
//   kVisitSlice.chunks chunks, which takes some microseconds, and longer when the purger loses its CPU
//   there.  A take that needs a page of a call waits for a purger with no CPU in the same way
//   (foundation/alloc/RunBox.h), and the two waits last equally long.  The owner cannot go on with
//   another heap, because the addresses of its blocks would then depend on the moment of the visit.
//
//   A host that refuses the barrier of the process has no visit, and each heap keeps its pages up to
//   the next slow path of its thread.  A filter that the process sets later can refuse it too, and the gate
//   then opens with no visit.  A fork can stop a visit of the parent.  The repair of the child then
//   forgets it: it empties the boxes of the heap that lives on, and the next step looks at each chunk.
//   It ends before a purger of the child can read or visit the heap.
//
// Sentinel heap
//   The cell of a thread before its claim names the sentinel front of
//   foundation/alloc/HeapFront.h, which has no state behind it.  So
//   current_heap() gives such a thread the sentinel heap: one HeapState in the
//   value-initialized form, which is no zero image, because the units of the
//   small chunk read full and the inbox names its stub.  Its front has the entry
//   none and empty bins, so each door of it takes the cold path of the sentinel
//   front.  The init of the root writes the chunk map of the host window into
//   the sentinel heap before it gives out the first block, so a thread with no
//   heap can read the owner of a block through current_heap().
//
//   One thread writes a HeapState: its owner thread, after the claim.  The
//   init of the root writes the map of the sentinel heap one time, before a
//   thread can read it.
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
//   writes the sentinel front into the cell, frees holder_ with release order,
//   and puts the heap on the orphan stack of its node.  The cell comes first.
//   From the free of the holder on, a different thread can take the heap, so no
//   access of the ended thread reaches it through the cell.  The orphan keeps
//   each chunk with a live block, its slabs, its spare envelopes and its inbox.
//   A remote free into it waits in the inbox for the next claim, which drains
//   it.  So the heap table holds at most one heap for each live thread, and
//   65,532 live threads, not 65,532 threads in the life of the process.
//
//   An object of the thread can end after the detach, such as a thread_local
//   object that is older than the claim.  A take or a release of its destructor
//   finds the sentinel front in the cell, so it claims a heap one more time.
//   That claim registers the exit hook again, and the hook detaches the heap.
//
// This header is in the layer F0_primitives of utils/rule-table.txt, and it
// includes nothing above foundation/alloc/SlabHeap.h.  The door layer
// foundation/alloc/Root.h holds the root, and src/foundation/alloc/Root.cpp
// holds the claim and the doors of the window.
// src/foundation/alloc/Refill.cpp, src/foundation/alloc/Flush.cpp and
// src/foundation/alloc/PageStep.cpp hold the cold bodies.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Envelope.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/HeapFront.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/ReturnedBlocks.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/alloc/SlabHeap.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Index.h>
#include <foundation/core/LendCount.h>
#include <foundation/core/NonZeroCount.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/RecallGate.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

namespace detail {

// The voucher of the heap table: it gives the Built of the slot of a heap
// whose claim the root proved, from its HeapId (the vouchers of
// foundation/alloc/Records.h).  src/foundation/alloc/Root.cpp defines it.
struct HeapSlotVoucher;

// The link of the orphan stacks of the root through a heap (the life of a
// heap): the definition after HeapState names its member.
struct HeapOrphanLink;

}  // namespace detail

// The bytes of one slot of the heap table: the HeapState of a heap, its bin
// stacks and its boxes (the heap table of foundation/alloc/Root.h).  The slot
// is 20 KiB (the decision of 2026-11-21), and this constant is its one place.
inline constexpr std::size_t kHeapSlotBytes = std::size_t{20} << 10;

// The tag of the record table of the heap table.  Its stride is the slot, so
// the tail of the HeapState of a slot holds its bin stacks (the tail of
// foundation/alloc/Records.h).  Its voucher gives the slot of a claimed heap.
struct HeapSlotTag final {
    static constexpr std::uint64_t stride = kHeapSlotBytes;
    using voucher = detail::HeapSlotVoucher;
};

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

// The most work of one slice of a page step, and the slow paths from one slice to the next
// (the page steps).  One slice gives back at most 16 MiB in one call of the kernel, for which
// the thread waits.  Scattered free pages make short runs: with a live block on each second
// page, one slice gives back 256 KiB.  The slice reads the bitmaps of at most 128 chunks.  With
// cold caches that takes up to 340 us on the development host, also when no page is due.  A
// chunk that got no block back since the last step costs one read of its entry in the chunk
// map and one of its record, so an idle look costs about 2 ns for each chunk.  A slice for the
// boxes has kRunsOfBox runs and these pages for each box, and the chunks one time for both.
inline constexpr PageSliceBound kPageSlice{
    .map_entries = 8192, .chunks = 128, .runs = kMaxFreeRuns, .pages = std::uint32_t{16} << (20 - kPageShift)};
inline constexpr std::uint64_t kPageSliceGap = 4;

// The most work of one slice of a busy heap, and the slow paths between two looks that make a
// heap busy (the page steps).  A slice reads the bitmaps of one chunk, and it gives back at most
// 2 MiB in 16 runs.  In the shortest such period, the slices of a busy heap give back 2 GiB of
// whole chunks, or 64 MiB of single pages.
inline constexpr PageSliceBound kBusyPageSlice{.map_entries = 512, .chunks = 1, .runs = 16, .pages = kPagesPerChunk};
inline constexpr std::uint32_t kBusyHeapPaths = 4096;

// The most work of one slice in a process with no call for many ranges (the page steps), for a
// slow heap and for a busy one.  Each run costs a call.  With one run in a slice, a slow heap of
// 256 MiB with a live block in each 64 KiB would need more than 600 flips.
inline constexpr PageSliceBound kSplitPageSlice{
    .map_entries = kPageSlice.map_entries, .chunks = kPageSlice.chunks, .runs = 16, .pages = kPageSlice.pages};
inline constexpr PageSliceBound kSingleRunSlice{.map_entries = 512, .chunks = 1, .runs = 1, .pages = kPagesPerChunk};

// The most work of one visit (the visits).  The runs and the pages are the ones of each box.
inline constexpr PageSliceBound kVisitSlice{
    .map_entries = kPageSlice.map_entries, .chunks = 1, .runs = kMaxFreeRuns, .pages = kPagesPerChunk};
// The flips with no slow path that make a heap one at rest, and the whole steps that the purger then
// takes in it (the visits).
inline constexpr std::uint32_t kFlipsToRest = 2;
inline constexpr std::uint8_t kStepsAtRest = 2;
// The most visits of one step of the purge that give pages.  Each one makes at most the calls for the boxes of one heap.
inline constexpr std::uint32_t kVisitsOfStep = 4;

// What a visit left (the visits).
enum class VisitEnd : std::uint8_t {
    // The thread is in a slow path, or it is awake again.
    not_run,
    // The step went over each chunk, and no box waits.
    step_ended,
    // The step has a rest, or a box waits for the call behind this visit.
    goes_on,
    // Each open box waits in the chain of a purger that serves one, so no visit of this period brings the step on.
    waits_for_chain,
};

// The pace of a heap, which chooses its slices (the page steps).
enum class HeapPace : std::uint8_t {
    // No look of the thread found a flip yet, so no count tells the pace.  The heap counts as busy.
    unknown,
    busy,
    // A slow heap whose purger gave no answer for too long, up to its next look.  It has the slices of a slow
    // heap, and it makes each call itself.
    alone,
    slow
};

// Who makes the call of a slice (the page steps).
enum class PageReturn : std::uint8_t {
    // The thread of the heap.  A box of a slow heap can wait for the purger beside this call.
    by_owner,
    // The purger for a slow heap whose boxes it serves, else the thread of the heap.
    by_purger,
};

// The waiting envelopes that one slice of the drain of a tick gives home, the slow
// paths from one slice to the next, and the value of the cursor of a drain when no
// drain has a rest (the ticks).  The gap of the page slices divides this gap, and this
// one divides the period of a tick.
inline constexpr DrainedEnvelopes kDrainSlice{std::uint32_t{16}};
inline constexpr std::uint64_t kDrainSliceGap = 16;
inline constexpr std::uint8_t kNoDrain = 0;

// The first class whose idle bin goes home whole, and the slow paths of the period in which a
// refill or a flush keeps such a bin (the idle bins of large blocks).  The gap of the drain
// divides this period, and it divides the period of a tick.
inline constexpr std::uint32_t kFirstIdleClass = 49;
inline constexpr std::uint64_t kIdleBinPeriod = 64;

// A set of the classes from kFirstIdleClass on, at the place of the class after that one.
inline constexpr std::size_t kIdleClassCount = kSizeClassCount + 1 - kFirstIdleClass;
using IdleClasses = ::foundation::core::BitSet<kIdleClassCount>;

// The empty chunks that a tick leaves with a heap (the empty chunks): at least
// kLeastKeptChunks, and one for each kChunksPerKept chunks that the heap owns.
inline constexpr std::uint32_t kLeastKeptChunks = 2;
inline constexpr std::uint32_t kChunksPerKept = 8;
[[nodiscard]] constexpr std::uint32_t kept_empty_chunks(std::uint32_t owned) noexcept {
    std::uint32_t const share = owned / kChunksPerKept;
    return share < kLeastKeptChunks ? kLeastKeptChunks : share;
}

// The classes of a heap with a refill or a flush in the present period, at the key
// of each class.  The period of a class before kFirstIdleClass is the one of a tick,
// and the period of each other class is kIdleBinPeriod slow paths (the ticks, the idle
// bins of large blocks).
using ActiveClasses = ::foundation::core::BitSet<kSizeClassCount, SizeClassKey>;
// The classes before kFirstIdleClass, whose idle bins a tick shrinks.
inline constexpr ActiveClasses kClassesOfTicks =
    ::foundation::core::mint_bit_set_from_bits<kSizeClassCount, SizeClassKey>(
        ::foundation::core::low_mask<std::uint64_t>(kFirstIdleClass - 1))
        .expect("the word of the set has a bit for each class");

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

    // Pushes a run of freed blocks with no envelope (the full table and the few words
    // of foundation/alloc/Envelope.h), and writes the link of the list into the
    // oldest block.  Each other block of the run links the one before it already.
    // One block is a run whose newest block is its oldest one.  Complexity: as the
    // push of foundation/alloc/ReturnedBlocks.h.
    void push_run(ReturnedBlock newest, AddressWord oldest) noexcept {
        returned_.push(newest, [oldest](BlockLink link) noexcept { *__builtin_bit_cast(BlockLink*, oldest) = link; });
    }

private:
    friend class HeapState;

    ::foundation::core::IntrusiveMpscQueue<Envelope, &Envelope::link, HeapInboxConsumer> queue_{};
    // The blocks that came home with no envelope.  The list has a line of its
    // own, so a push of a block takes no line that a take or a release reads.
    alignas(64) ReturnedBlocks returned_{};
    // The rest of a list that the owner took and did not give home yet, or none
    // (give_back_returned_ of HeapState).  Only the owner reads and writes it.  It
    // is on the line of the list, so the test of a refill reads one line for both.
    ReturnedBlock kept_returned_{};
    // The bytes to the end of the line of the list.
    std::uint8_t returned_padding_[48]{};
};

namespace detail {

// The repair after a fork (the repair after a fork of
// foundation/alloc/Root.h): the child hook of the root runs it at once after
// a fork of the C library, and each slow path runs it before its gate, so a fork
// with no hook repairs at the first slow path of the child.  It reads the
// canary and returns when the canary is live, before the init, and after the
// repair of this process.  src/foundation/alloc/Root.cpp holds the body.
[[gnu::noinline]] void repair_after_fork_() noexcept;

// The one writer of the fields of a new HeapState.  src/foundation/alloc/Root.cpp
// defines it.
struct HeapStateDoor;

// The give-back of a run of the flush: src/foundation/alloc/Flush.cpp defines
// it.
struct GiveBackDoor;

// The cold bodies of the remote free (the remote free):
// src/foundation/alloc/Remote.cpp defines it.
struct RemoteDoor;

// The doors of the root for the remote free (the remote free).
// src/foundation/alloc/Root.cpp holds each body.  No fast path calls one.
//   claim_envelope_()      the Built of a fresh envelope of the envelope
//                          table of the root, built in zero bytes with its
//                          link to itself, or none when the heaps hold each
//                          envelope
//   envelope_view_()       the view of the envelope table: the one door from
//                          the Built of an envelope to the envelope
//   push_to_inbox_(owner, envelope)
//                          pushes the envelope to the HeapInbox of the heap
//                          of the entry, a heap that a claim took, through
//                          the heap slot voucher of the root.  The caller
//                          forms no reference to the HeapState
//   push_run_to_inbox_(owner, newest, oldest)
//                          the same for a run of freed blocks with no envelope
//
// The view and the push of an envelope are not cold.  Each post and each take of a
// waiting envelope calls them, and GCC takes a function that always calls a cold one
// for cold code too.  The post of an envelope would then be code for size.
[[nodiscard, gnu::cold]] ::foundation::core::Option<EnvelopeBuilt> claim_envelope_() noexcept;
[[nodiscard]] EnvelopeView envelope_view_() noexcept;
void push_to_inbox_(ChunkOwner owner, EnvelopeLease envelope) noexcept;
[[gnu::cold]] void push_run_to_inbox_(ChunkOwner owner, ReturnedBlock newest, AddressWord oldest) noexcept;

// The chunks below the claim index of the window of a claimed heap, for the
// census.  src/foundation/alloc/Root.cpp holds the body, which reads the chunk
// source of the host window in the root through the proof read of
// foundation/core/Immortal.h.  No fast path calls it.  The doors of the
// window for the refill and for the page step are in foundation/alloc/Root.h.
[[nodiscard, gnu::cold]] ::foundation::core::ElementCount claimed_window_chunks_(ClaimedHeap const& claimed) noexcept;

// The cold bodies of the refill that a refusal can end (the fast paths):
// src/foundation/alloc/Refill.cpp defines it.  A refusal has the type
// TakeRefusal of the door layer, so this header declares none of them.
struct RefillDoor;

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
    // The words that the heap keeps of its chunks, of its empty chunks and of the
    // lengths of its free runs and that do not agree with the walk of the census: none
    // in a sound heap (the empty chunks, the large runs).
    [[nodiscard]] constexpr ::foundation::core::ElementCount wrong_chunk_counts() const noexcept {
        return wrong_chunk_counts_;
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
    // The units with a page in a box of the heap whose record has no bit of that box: none in a sound
    // heap (the box marks of foundation/alloc/Metadata.h).
    [[nodiscard]] constexpr ::foundation::core::ElementCount boxed_units_with_no_mark() const noexcept {
        return boxed_units_with_no_mark_;
    }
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
    ::foundation::core::ElementCount wrong_chunk_counts_{std::size_t{0}};
    ::foundation::core::ElementCount slabs_with_wrong_bitmap_{std::size_t{0}};
    ::foundation::core::ElementCount large_chunks_{std::size_t{0}};
    ::foundation::core::ElementCount large_runs_{std::size_t{0}};
    ::foundation::core::ElementCount large_chunks_with_free_units_{std::size_t{0}};
    ::foundation::core::ElementCount large_heap_chunks_{std::size_t{0}};
    ::foundation::core::ElementCount large_chunks_with_wrong_map_{std::size_t{0}};
    ::foundation::core::ElementCount boxed_units_with_no_mark_{std::size_t{0}};
    ::foundation::core::ElementCount envelope_refills_{std::size_t{0}};
    ::foundation::core::ElementCount waiting_blocks_{std::size_t{0}};
    ::foundation::core::ElementCount open_envelopes_{std::size_t{0}};
    ::foundation::core::ElementCount keyed_slots_{std::size_t{0}};
    HeapTick ticks_{};
};

// The state of one heap, behind its front (foundation/alloc/HeapFront.h).  The
// front is the first member, so it lies at offset 0 of the slot of the heap, and
// the cell of the thread names it.  A state lives at its place, so it does not
// copy or move.  Only the thread that holds it writes it, apart from the
// HeapInbox, which other threads reach through the root (the life of a heap).
// The class states no thread_bound: the sentinel heap is one HeapState of static
// storage that each thread reads.
class alignas(64) HeapState final {
public:
    constexpr HeapState() noexcept = default;
    HeapState(HeapState const&) = delete("a heap state lives at its place: the cell of a thread names it");
    HeapState& operator=(HeapState const&) = delete("a heap state lives at its place");

    // The state behind the front of a claimed heap.  Such a front is the first
    // member of its HeapState, and the class has a standard layout, so the two
    // have one address and the word of the one names the other.  The sentinel
    // front has no state behind it, so each caller tests it first: by its
    // address, by its entry none, or by its window of zero bytes.  Complexity:
    // O(1), no instruction.
    [[nodiscard, gnu::always_inline]] static HeapState& behind(HeapFront& front) noexcept {
        return *__builtin_bit_cast(HeapState*, &front);
    }

    // The facts of the front (foundation/alloc/HeapFront.h).
    [[nodiscard]] constexpr BiasedChunkMap chunk_map() const noexcept { return front_.chunk_map(); }
    [[nodiscard]] constexpr ChunkOwner self() const noexcept { return front_.self(); }
    [[nodiscard]] constexpr HeapTick ticks() const noexcept { return front_.ticks(); }
    [[nodiscard]] ::foundation::core::ElementCount bin_blocks(SizeClass size_class) const noexcept {
        return front_.bin_blocks(size_class);
    }

    // Posts each open envelope of the outbox to the inbox of its owner, so
    // no remote free stays in this heap (the remote free).  A pipeline stage
    // or a pool worker calls it before it parks, and at a task boundary.
    // Complexity: O(kOutboxSlots), one exchange for each open envelope.
    [[gnu::cold, gnu::noinline]] void flush_outbox() noexcept;

    // The counts of the heap (the census).  Only the owner thread calls it, and
    // no visit of the purger runs beside it: a test with a purger takes the
    // census of a heap that had a slow path since the last flip (the visits).
    // Complexity: linear in the chunks of the window that claims took, and in
    // the slabs of the heap.
    [[nodiscard, gnu::cold, gnu::noinline]] HeapCensus census() const noexcept;

    // Gives each block of each bin back to its slab, with the checks of a
    // flush, and leaves each bin empty and with no mark.  Complexity: linear
    // in the blocks of the bins, and the rest of a visit that runs.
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
    // The cold bodies of the front call the bodies of its state.
    friend class HeapFront;
    friend struct detail::HeapOrphanLink;
    friend struct detail::HeapStateDoor;
    friend class detail::LocalBlockDoor;
    friend class detail::AmbientBlockDoor;
    friend class detail::RawHeapDoor;
    friend struct detail::GiveBackDoor;
    friend struct detail::PageStepDoor;
    friend struct detail::RefillDoor;
    friend struct detail::RemoteDoor;

    // The ambient free, a raw door (the raw doors of
    // foundation/alloc/HeapFront.h): a raw word of the class back to the heap of
    // its chunk, from the thread of the front.  A block of the heap of the front
    // goes to its bin through release.  A block
    // of another heap goes into the open envelope of (owner, class) in the
    // outbox, and never touches the block.  A slot of another key and a full
    // envelope take the cold post, which sends the open envelope to the inbox
    // of its owner with one exchange and opens an envelope of the key.  So no
    // path takes a lock or waits.  The cold post is a slow path, so it can run a
    // slice of a page step (the page steps).  An address outside the
    // window reads no entry of the map: it takes the cold post, which claims
    // a heap for the sentinel and ends the process for each other heap.  So
    // no foreign address reaches a bin, where the next allocation of its
    // class would give it to a new owner.  The free drops the tag byte of the
    // word first, as release does, so the window test, the bins and the
    // envelopes read the address alone.  The sentinel front has a window of zero
    // bytes, so a front that passes the window test has a state behind it.
    // The window test and the owner test send a block of another heap straight to
    // its owner, and they refuse an address of no heap.  In the row alloc-test of
    // bench_alloc_scaling they cost 2 of the 26 cycles of a take and a release of
    // a run-time size: a probe with no test needs 23.8 cycles, and jemalloc, whose
    // sized release makes no such test, needs 24.2.  Only a type that proves that
    // a block never leaves its thread can go without them, as the LocalBlock of
    // foundation/heap/HeapScope.h does.
    // Complexity: O(1); the window test, the owner test, then the push into the
    // bin or the store of one word.
    [[gnu::always_inline]] static void release_any(HeapFront& front, SizeClass size_class, AddressWord block) noexcept {
        if (!try_release_any(front, size_class, block)) [[unlikely]] {
            release_any_cold_(front, size_class, block);
        }
    }

    // The ambient free of a word that needs no cold step: a push into a bin with
    // room, or a store into an open envelope with room.  It gives false for each
    // other word and changes nothing then, and the caller takes release_any, or
    // its own cold path, for the same word.  So a door can leave its hot path with
    // the words that it got.
    [[nodiscard, gnu::always_inline]] static bool try_release_any(HeapFront& front, SizeClass size_class,
                                                                  AddressWord block) noexcept {
        AddressWord const word = strip_tag(block);
        if (static_cast<std::uint64_t>(word) - static_cast<std::uint64_t>(front.window_base_) >= front.window_bytes_)
            [[unlikely]] {
            return false;
        }
        return try_release_inside_(front, size_class, word);
    }

    // The same for a word with no tag that its caller found inside the window.
    [[nodiscard, gnu::always_inline]] static bool try_release_inside_(HeapFront& front, SizeClass size_class,
                                                                      AddressWord word) noexcept {
        ChunkOwner const owner = front.chunk_map_.owner_of(word);
        if (owner == front.self_) [[likely]] {
            if (!front.has_room_(size_class)) [[unlikely]] {
                return false;
            }
            front.push_(size_class, word);
            return true;
        }
        OutboxSlot& slot = behind(front).outbox_[outbox_slot_of(owner, size_class)];
        if (slot.key != envelope_key_of(owner, size_class)) [[unlikely]] {
            return false;
        }
        std::uint64_t const cursor = slot.cursor;
        if (cursor == slot.end) [[unlikely]] {
            return false;
        }
        *__builtin_bit_cast(AddressWord*, cursor) = word;
        slot.cursor = cursor + sizeof(AddressWord);
        return true;
    }

    // The cold step of the ambient free (Remote.cpp): the flush of a full bin for a
    // block of the heap of the front, and the cold post for each other word.
    [[gnu::cold, gnu::noinline]] static void release_any_cold_(HeapFront& front, SizeClass size_class,
                                                               AddressWord block) noexcept;

public:
    // True when the front starts the state, and the outbox starts at a cache line
    // after the partial slab heaps.  The check file of
    // foundation/alloc/HeapFront.h holds the shape of the front.  NamedBytes of
    // foundation/reflect/NamedBytes.h in the check file of this header names each
    // byte of the state.
    [[nodiscard]] static consteval bool has_probe_shape() noexcept {
        return offsetof(HeapState, front_) == 0 && offsetof(HeapState, outbox_) % 64 == 0 && sizeof(OutboxSlot) == 32;
    }

    // True when one cache line holds the words that each slow path reads, from the views of the records to the word of
    // the last look, and when the words that no slow path reads start a line of their own.
    [[nodiscard]] static consteval bool keeps_slow_path_line() noexcept {
        constexpr std::size_t first = offsetof(HeapState, slab_records_);
        constexpr std::size_t behind = offsetof(HeapState, seen_look_) + sizeof(SeenLook);
        return first % 64 == 0 && behind == first + 64 && offsetof(HeapState, holder_) % 64 == 0;
    }

    // True when a pointer to the front of a state and a pointer to the state turn
    // into each other by a cast, which is the fact that behind() reads.  The
    // language gives it to the first member of a class with a standard layout, and
    // an offset of zero alone does not.
    [[nodiscard]] static consteval bool front_names_its_state() noexcept {
        return __builtin_is_pointer_interconvertible_with_class(&HeapState::front_);
    }

private:
    // The post of a block of another heap into this claimed heap (Remote.cpp):
    // the body of post_and_open_ of the front after its test of the sentinel.
    void post_block_(SizeClass size_class, AddressWord block) noexcept;

    // The flush of the full bin of the class of this claimed heap (Flush.cpp):
    // the body of flush_ of the front after its test of the sentinel.  A stream of
    // releases runs it once for each half bin, so it is speed code with no cold
    // mark, and it stays a function of its own: in the cold flush_ it would be code
    // for size, whose copy of the newer half takes two branches for each word.
    [[gnu::noinline]] void flush_bin_(SizeClass size_class, AddressWord word) noexcept;

    // Runs the body of a slow path of this claimed heap inside of its gate, behind the look at the
    // present word of the root for a fork and for a flip (the page steps, the visits).  A visit comes only
    // after a flip that the thread did not see, so that word tells the owner of each visit.  A body starts no
    // other slow path of the heap.  Complexity: two loads, two stores and one compare beside the body.  After
    // a flip, the look, and the rest of a visit that runs.
    template <class Body>
    [[gnu::always_inline]] void run_slow_path_(Body&& body) noexcept {
        while (!gate_.own_unless([this]() noexcept { return has_news_(); }, body)) [[unlikely]] {
            look_at_news_();
        }
    }

    // True when a fork or a flip came since the last look of the thread.  The heap keeps the address of the
    // word of the root, so a slow path reads no line of the root for it.  Complexity: two loads and one
    // compare.
    [[nodiscard, gnu::always_inline]] bool has_news_() const noexcept {
        auto const& word = *__builtin_bit_cast(::foundation::core::Atomic<LookWord> const*, look_address_);
        return !has_seen(read_look(word), seen_look_);
    }

    // The look that finds a different word, inside of the gate (Remote.cpp): the repair of a
    // child of a fork, and the count of the slow paths since the last such look, which decides
    // if the heap is busy.  Then it sets the next event to the count of the next slow path,
    // which is the one that looks.  So that event runs the slice that starts a step after a
    // flip, and no slow path runs two slices.  Complexity: the repair, and the rest of a visit
    // that runs.
    [[gnu::cold, gnu::noinline]] void look_at_news_() noexcept;

    // Runs body while no visit runs (the visits).  Complexity: two stores and one load beside the body, and
    // the rest of a visit that runs.
    template <class Body>
    [[gnu::always_inline]] void pass_gate_(Body&& body) noexcept {
        while (!gate_.own(body)) [[unlikely]] {
            wait_for_visit_();
        }
    }

    // The work of flush_bins for a caller that is inside of the gate (Flush.cpp).
    [[gnu::cold, gnu::noinline]] void empty_bins_() noexcept;

    // Takes the gate back from a visit that did not start its walk, or waits for the end of that walk
    // (PageStep.cpp, the visits).
    [[gnu::cold, gnu::noinline]] void wait_for_visit_() noexcept;

    // Ends a visit of a purger of the parent in the child of a fork, for the heap that lives on
    // (PageStep.cpp, the visits).  Complexity: the entries of the window after such a visit, and else O(1).
    [[gnu::cold, gnu::noinline]] void forget_visit_after_fork_() noexcept;

    // One visit of the purger, inside of the gate (PageStep.cpp, the visits).  The chain of the boxes is
    // open.  Complexity: the bound of kVisitSlice.
    [[nodiscard, gnu::cold, gnu::noinline]] VisitEnd visit_at_rest_(std::uint32_t epoch, VisitReach reach) noexcept;

    // Counts one slow path, and runs the event at its count: the tick at each
    // kHeapTickPeriod-th one, and the slices of a page step (the ticks, the page
    // steps).  Each slow path calls it after the look.  It counts the paths to the
    // next event down, so one word holds the count and its test.  Complexity: O(1)
    // between two events.
    // The class of the slow path, a refill or a flush of its bin, is active up to the
    // end of the period of its class: the period of the tick, or kIdleBinPeriod slow
    // paths from kFirstIdleClass on.  A post has no class.
    [[gnu::always_inline]] void count_slow_path_() noexcept {
        if (--front_.paths_left_ == 0) [[unlikely]] {
            run_event_(::foundation::core::none);
        }
    }
    [[gnu::always_inline]] void count_slow_path_(SizeClass active) noexcept {
        active_classes_.set(active.key());
        if (--front_.paths_left_ == 0) [[unlikely]] {
            run_event_(::foundation::core::Option<SizeClass>::some(active));
        }
    }

    // Makes the slow path of a count the next event.  The count comes after the
    // present one, at most kHeapTickPeriod later.  Complexity: O(1).
    void set_next_event_(HeapTick next) noexcept {
        front_.paths_left_ = ::foundation::core::wrapping_narrow<std::uint32_t>(next.word() - front_.ticks().word());
        front_.event_tick_ = next;
    }

    // The event at the count of the slow paths (Remote.cpp): the turn of the idle bins
    // at each whole count of kIdleBinPeriod, then the tick when its period is over, then
    // the slice of its drain at each whole count of kDrainSliceGap, and then the next
    // slice of the page step.
    [[gnu::cold, gnu::noinline]] void run_event_(::foundation::core::Option<SizeClass> active) noexcept;

    // One slice of the drain of a tick (Remote.cpp, the ticks), or nothing when no
    // drain has a rest.  Complexity: the sort of kSlowPathEnvelopes and the give-back
    // of kDrainSlice envelopes.
    [[gnu::cold, gnu::noinline]] void run_drain_slice_() noexcept;

    // One slice of the page step of the heap (PageStep.cpp, the page steps): the
    // first slice of a step when the epoch of the source is new and no step has a
    // rest, else the next slice of a rest, else nothing.  Then it sets the next
    // event: the next whole count of the smallest gap that has a rest, or the next turn
    // of the idle bins.  A flip in the middle of a step counts as a rest too.  So a flip of the
    // epoch moves no turn of a drain.  Complexity: the bound of the slice for the pace.
    [[gnu::cold, gnu::noinline]] void run_page_slice_(HeapPace pace) noexcept;

    // Puts the class, when there is one, into the active classes of the
    // period, at its key.  Complexity: O(1).
    void note_active_(::foundation::core::Option<SizeClass> active) noexcept {
        for (SizeClass const size_class : active) {
            active_classes_.set(size_class.key());
        }
    }

    // The turn of the idle bins (Flush.cpp, the idle bins of large blocks): at each tick, and when
    // a class from kFirstIdleClass on was active in the period before this one and not in this one,
    // it gives each block of each such bin with no active class back to its chunk.  Then a new period
    // starts for these classes with the active class alone.  Complexity: O(1), and at such a
    // turn one read of each bin and O(m) for m blocks.
    void run_idle_turn_(::foundation::core::Option<SizeClass> active) noexcept;
    // Gives the kept large block home (the kept block of foundation/alloc/AmbientBlock.h).  Complexity: O(1).
    void give_kept_large_() noexcept;
    [[gnu::cold, gnu::noinline]] void give_idle_bins_(IdleClasses const& used) noexcept;

    // The tick (Remote.cpp): posts each open envelope of the outbox, starts a drain
    // when none has a rest, gives half of each idle bin of a class before
    // kFirstIdleClass back to its slabs, gives the surplus of the empty chunks to the
    // source, and starts a new period of these classes with the active class alone.
    // It reads no clock and issues no system call.
    // Complexity: O(kOutboxSlots), O(m) for m blocks of the idle bins, and
    // give_surplus_chunks_ for a surplus.
    [[gnu::cold, gnu::noinline]] void tick_(::foundation::core::Option<SizeClass> active) noexcept;

    // Gives the older half of the blocks of each bin of a class before
    // kFirstIdleClass that had no refill and no flush in the period of the tick
    // back to their slabs (Flush.cpp, the ticks).  An active bin keeps its blocks,
    // so the bin of a refill or of a flush in progress does not change.
    // Complexity: O(m) for m blocks of the idle bins.
    void shrink_idle_bins_() noexcept;

    // Takes each linked envelope out of the inbox (Remote.cpp, the waiting
    // envelopes).  The first envelope of the class wanted, when the caller names
    // one, fills the empty bin of the class, and the result counts its words
    // there.  Each other envelope of a waiting class goes to the front of the
    // list of its class, and the words of each envelope of a larger class go
    // home.  It stops at a missing link of the inbox, and at the end of the
    // budget.  The rest stays in the inbox for the next call.  It also gives as
    // many blocks of the list of the inbox home.  Complexity: O(1) for each
    // envelope of a list, and O(n) for n words of the others, within the budget.
    [[nodiscard, gnu::noinline]] ::foundation::core::ElementCount
    sort_inbox_(::foundation::core::Option<SizeClass> wanted, EnvelopeBudget budget) noexcept;

    // The same for a slow path of a running thread, with the budget
    // kSlowPathEnvelopes, when the inbox has a linked envelope or a block.  Else it
    // gives zero with four loads of two lines and no call.  The flush and a refill
    // with no waiting envelope call it each time.  No take and no release that finds
    // its bin ready looks at either.
    [[nodiscard, gnu::always_inline]] ::foundation::core::ElementCount
    sort_linked_inbox_(::foundation::core::Option<SizeClass> wanted) noexcept {
        if (!has_mail_()) [[likely]]
            return ::foundation::core::ElementCount{std::size_t{0}};
        return sort_inbox_(wanted, EnvelopeBudget{kSlowPathEnvelopes});
    }

    // True when the inbox has a linked envelope or a block for this heap.  Only the
    // holder of the heap calls it.  Complexity: O(1), four loads of two lines.
    [[nodiscard, gnu::always_inline]] bool has_mail_() noexcept {
        HeapInboxConsumer consumer{};
        if (inbox_.queue_.has_linked_node(consumer)) [[unlikely]]
            return true;
        return has_returned_();
    }

    // True when a block that came home with no envelope waits for its give-back: in
    // the rest that the owner keeps, or on the list of the inbox.  Complexity:
    // O(1), two loads of one line.
    [[nodiscard, gnu::always_inline]] bool has_returned_() const noexcept {
        if (!inbox_.kept_returned_.is_none()) return true;
        return inbox_.returned_.has_block();
    }

    // Gives blocks of the list of the inbox back to their slabs, with the checks
    // of each block (Remote.cpp, foundation/alloc/ReturnedBlocks.h).  The owner
    // keeps the rest of a list that it took past the budget in kept_returned_.
    // Complexity: one exchange for each list, and O(n) for n blocks within the
    // budget.
    [[gnu::cold, gnu::noinline]] void give_back_returned_(EnvelopeBudget budget) noexcept;

    // Gives the words of one waiting envelope home, when there is one, so the
    // heap has a spare envelope (Remote.cpp).  Complexity: O(kLastWaitingClass),
    // and O(n) for the n words of one envelope.
    [[gnu::cold]] void give_back_one_waiting_() noexcept;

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
    // five loads and no call.  Each branch has one compare, because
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
        CRUCIBLE_FATAL_INVARIANT(self() != ChunkOwner::none);
        return ClaimedHeap{self()};
    }

    // Gives the count blocks of the class from first back to their slabs or
    // to their chunks of large runs, with the checks of each block (the give-back
    // of a run of Flush.cpp).  The slabs take the blocks through GiveBackDoor, in
    // one walk.  Complexity: O(n) for n blocks.
    void give_back_words_(SizeClass size_class, AddressWord const* first,
                          ::foundation::core::ElementCount count) noexcept;

    // Half of the words of the bin: the words of a refill.
    [[nodiscard]] static std::size_t half_of_(HeapFront::Bin const& bin) noexcept {
        return (bin.empty_end - bin.full_begin) / sizeof(AddressWord) / 2;
    }

    // Puts a slab whose last taken slot came back into the slab heap of the empty
    // slabs of its kind, and counts its chunk when no block of it is live
    // (Refill.cpp, the empty chunks).  Complexity: O(1).
    void file_empty_slab_(DetachedSlab detached, SlabKind kind) noexcept;

    // The count of a slab of the kind that left the slab heap of the empty slabs
    // for a class (Refill.cpp, the empty chunks).  Complexity: O(1).
    void count_started_slab_(SlabBuilt slab, SlabKind kind) noexcept;

    // Takes each slab or the one large run chunk of a chunk with no live block out
    // of its slab heap, so the chunk can go to the chunk source, and counts it out
    // (Refill.cpp, the empty chunks).  Complexity: O(kUnitsPerChunk log n) for n
    // empty slabs.
    void detach_empty_chunk_(ChunkBuilt chunk) noexcept;

    // Gives the empty chunks past kept_empty_chunks to the chunk source, the ones
    // with the highest addresses (Refill.cpp, the empty chunks).  The tick calls it
    // when the count of the empty chunks is past that number.  Complexity: for each
    // batch of 64 chunks, O(n) for n empty slabs, and one push.
    [[gnu::cold, gnu::noinline]] void give_surplus_chunks_(std::uint32_t kept) noexcept;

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

    // One slice of a step over the pages of the heap from the cursor, with at
    // most the work of the bound (PageStep.cpp, the free pages of
    // foundation/alloc/FreePages.h).  Gives the cursor of the rest, or a cursor with
    // no rest when the step looked at each chunk.  It moves no block and no slab, so
    // it changes no address that a later take gives.  Only the owner thread of a
    // claimed heap calls it.  Only a test states a page that is not the one of the
    // host.  Complexity: the bound of the slice, with at most kPagesPerChunk pages for
    // each chunk.
    [[nodiscard, gnu::cold, gnu::noinline]] PageCursor step_pages_(PageCursor from, PageSliceBound bound,
                                                                   HostPage host) noexcept;

    // Writes the bit of a length after a change of its slab heap of large_chunks_ (the large
    // runs).  Complexity: O(1).
    void note_free_length_(std::size_t units) noexcept {
        std::uint32_t const bit = std::uint32_t{1} << (units - 1);
        free_lengths_ = large_chunks_.heaps[units - 1].is_empty() ? free_lengths_ & ~bit : free_lengths_ | bit;
    }

    // The boxes of the heap, in the tail of its slot behind the bin stacks (foundation/alloc/RunBox.h).
    // The zero bytes of a fresh slot are idle boxes with no run, so a heap that never fills a box uses no
    // page for them.  The sentinel heap has no tail, and it runs no page step.
    [[nodiscard]] HeapBoxes& run_boxes_() noexcept;
    [[nodiscard]] HeapBoxes const& run_boxes_() const noexcept;
    // The count of boxed_units_with_no_mark of the census.  Complexity: the units of the runs of the boxes.
    [[nodiscard]] ::foundation::core::ElementCount count_boxed_units_with_no_mark_() const noexcept;

    // The two questions about the boxes of the heap (the late answer of foundation/alloc/RunBox.h).  A box is
    // open while its runs have no answer, so a slice has to look at it.  A filled box is open or holds an
    // answer, so it names pages of chunks of the heap.  Complexity of each: one load.
    [[nodiscard]] bool has_open_box_() const noexcept { return open_boxes_ != BoxMarks{}; }
    [[nodiscard]] bool has_filled_box_() const noexcept { return filled_boxes_ != BoxMarks{}; }
    // True when an open box can hold a page of a record with these marks.  A mark of a box with an answer is
    // old, and it asks for nothing (the box marks of foundation/alloc/Metadata.h).  Complexity: one load.
    [[nodiscard]] bool needs_settled_boxes_(BoxMarks marks) const noexcept {
        return common_marks(marks, open_boxes_) != BoxMarks{};
    }

    // Takes the pages out of the boxes of the heap, before a block on one of them goes out (the page
    // steps).  It gives the marks of the boxes that still hold a page of around, which is the slab or the
    // chunk of these pages.  Complexity: O(n) for the n runs of the boxes, and the rest of one call that
    // runs at most.
    [[nodiscard, gnu::cold, gnu::noinline]] BoxMarks settle_boxes_(PageSpan const& pages,
                                                                   PageSpan const& around) noexcept;

    // Takes each page of the chunk out of the boxes before the chunk leaves the heap.  When the slow path
    // made no call and waited for none, it gives the pages of one box back itself.  So these pages do not
    // wait for the two flips of a dirty chunk.  Complexity: as settle_boxes_, and at most one call of the
    // kernel.
    [[gnu::cold, gnu::noinline]] void clear_boxes_of_chunk_(ChunkIndex chunk) noexcept;

    // Leaves each box with no runs at the end of the thread.  Complexity: the runs of the boxes, the rest
    // of a call that runs, and one call for each box.
    [[gnu::cold, gnu::noinline]] void empty_boxes_() noexcept;

    // The proof of the chunk of a run of a box.  Each page of a chunk leaves the boxes before the chunk
    // leaves the heap, so the heap owns the chunk.  Complexity: one read of the chunk map.
    [[nodiscard]] OwnedChunk owned_chunk_(ChunkIndex chunk) const noexcept;

    // Moves the chunk of the record of its unit 0 from the slab heap of the
    // longest free run of the map before to the one of the map after.  A
    // map with no free unit is in no slab heap (Refill.cpp).
    void file_large_chunk_(SlabBuilt chunk, UnitMap before, UnitMap after) noexcept;

    // Gives the count blocks of a class of the large runs from first back to
    // their chunks, with the checks of a give-back (Flush.cpp).
    void give_back_large_(SizeClass size_class, AddressWord const* first,
                          ::foundation::core::ElementCount count) noexcept;

    // The words of the fast paths.  The first member, so a front and its state
    // have one address (behind).
    HeapFront front_{};
    // The partial slabs of each class with a slab, at the index of the class
    // (the slab heap of foundation/alloc/SlabHeap.h).  The other slab heaps lie
    // after the hot fields.
    SlabHeapRow<kLastMediumClass + 1> partial_ = slab_heap_row<kFirstPartialHeap, kLastMediumClass + 1>();
    // The bytes to the next cache line, where the outbox starts, so two slots of
    // the outbox fill one line.
    std::uint8_t partial_padding_[56]{};
    // The open envelopes of the remote frees of this heap, at the slot of
    // (owner, class) (foundation/alloc/Envelope.h).
    OutboxSlot outbox_[kOutboxSlots.value()]{};
    // The envelopes that other heaps post to this heap.  Only the owner
    // takes, and any thread pushes.
    HeapInbox inbox_{};
    // The views of the slab records and of the chunk records of the window, so a
    // refill and a flush read no root.  They start the cache line of the fields
    // that each slow path reads.
    SlabView slab_records_{};
    ChunkView chunk_records_{};
    // The classes with a refill or a flush of their bin in the present period of
    // the class: the bit of class c is c - 1 (ActiveClasses).
    ActiveClasses active_classes_{};
    // The head of the spare list of this heap: the link to the first spare
    // envelope, or none, and a tag (the envelope table of
    // foundation/alloc/Envelope.h).  Each spare links the next one.
    SpareHead spare_head_{};
    // The envelopes in the spare list.
    SpareEnvelopes spare_count_{std::uint32_t{0}};
    // The fresh envelopes that the heap took from the table since its first claim
    // (few words in an envelope of foundation/alloc/Envelope.h).  A heap keeps the
    // count over an orphan stack, as it keeps its spares.
    ClaimedEnvelopes claimed_count_{std::uint32_t{0}};
    // The address of the present word of the look, which the root keeps at one place for the life of the
    // process.  Zero in the sentinel heap, which has no slow path of its own.
    std::uint64_t look_address_ = 0;
    // The gate between the slow paths of the thread and a visit, and the count of the news of the purger at
    // the last look of the thread, which the purger reads (the visits).
    ::foundation::core::RecallGate<> gate_{};
    ::foundation::core::Atomic<std::uint32_t> look_epoch_{0};
    // The word of the look that the heap saw last (the page steps).  A claim of a fresh
    // slot sets it, and an orphan keeps it, so the next thread looks at once after a flip.
    SeenLook seen_look_{};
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
    // next_listed.  Index 0 names no class.  It holds the list that the drain of a
    // tick took from a class and did not give home yet (the ticks).
    EnvelopeLink waiting_[kLastWaitingClass + 1]{};
    // The epoch of the source at the start of the last page step, and the rest of
    // that step (the page steps).
    std::uint32_t page_epoch_ = 0;
    PageCursor page_cursor_{};
    // The chunks of the heap with no live block and no block in a bin (the empty
    // chunks).
    std::uint32_t empty_chunks_ = 0;
    // The classes from kFirstIdleClass on that were active in the last period of an idle turn
    // (the idle bins of large blocks).
    IdleClasses last_used_{};
    // The class whose waiting envelopes the drain of a tick takes next, or kNoDrain
    // (the ticks).  Past kLastWaitingClass, only the list at the index 0 is left.
    std::uint8_t drain_class_ = kNoDrain;
    // The pace of the heap, and the low 32 bits of the count of the slow paths at the last look
    // of the thread that found a flip, for a pace that is known (the page steps).
    HeapPace pace_ = HeapPace::unknown;
    std::uint32_t look_tick_ = 0;
    // The filled boxes and the open ones, as the boxes keep them.  A take from a slab with an old mark reads
    // the open ones here, and not the boxes themselves.  The bytes behind them go to the next field.
    BoxMarks filled_boxes_{};
    BoxMarks open_boxes_{};
    std::uint8_t boxes_padding_[2]{};
    // The lengths of large_chunks_ with a chunk: bit k is set when its slab heap k holds one (the
    // large runs).
    std::uint32_t free_lengths_ = 0;
    // The last cache line holds the words that no slow path reads.  So the first slow path after a rest, which finds
    // each line cold, reads no line for them.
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
    // The words of the purger (the visits): the value of look_epoch_ in the last rest of the thread that it saw, the
    // pages that it offered in that rest, the rest of its step there, the halves of chunks that this step still passes
    // before its first page, the epoch at the start of the step, the low byte of the one of the last step that it ended
    // here, the whole steps in the rest, and if a step of the upper half ended in it.  The owner reads none of them, so a
    // thread that wakes does not go on with a step of the visits.  The epoch of a visit counts all news, and the one of a
    // page step counts the asked flips alone.  One word for both would start a step that no flip asked for, or hide one
    // that a flip asked for.  256 flips after a step, the byte is the same again, and then one generation passes over the
    // heap.
    std::uint32_t rest_epoch_ = 0;
    std::uint32_t given_pages_ = 0;
    PageCursor visit_cursor_{};
    std::uint32_t passed_halves_ = 0;
    std::uint32_t visit_epoch_ = 0;
    std::uint8_t visited_epoch_ = 0;
    std::uint8_t rest_steps_ = 0;
    bool has_given_upper_half_ = false;
    std::uint8_t purger_padding_ = 0;
    // The heap that a claim built before this one, or none for the first one.  The claim writes it before the
    // root names this heap, and it changes no more, so the purger walks from the last built heap to the first.
    ChunkOwner built_before_{ChunkOwner::none};
    // The bytes to the end of the last cache line.
    std::uint8_t last_padding_[18]{};
};

// The place of the boxes from the first byte of a heap slot: behind the bin stacks (the boxes of a heap).
inline constexpr std::size_t kHeapBoxesPlace = sizeof(HeapState) + kBinStackBytes;

inline HeapBoxes& HeapState::run_boxes_() noexcept {
    return *__builtin_bit_cast(HeapBoxes*, __builtin_bit_cast(std::uint64_t, this) + kHeapBoxesPlace);
}
inline HeapBoxes const& HeapState::run_boxes_() const noexcept {
    return *__builtin_bit_cast(HeapBoxes const*, __builtin_bit_cast(std::uint64_t, this) + kHeapBoxesPlace);
}

namespace detail {

// The member of a HeapState that links it into an orphan stack of the root
// (NodeStacks of foundation/alloc/Orphans.h).  Only the stacks write the
// link, and only while no thread holds the heap.
struct HeapOrphanLink final {
    static constexpr auto member = &HeapState::orphan_link_;
};

}  // namespace detail

// The state of each thread before its claim (the sentinel heap).
CRUCIBLE_PROCESS_WIDE inline constinit HeapState sentinel_heap_{};

// The heap of the calling thread: the sentinel heap before its claim and after
// the end of its heap.  Complexity: O(1), one read of the cell and one compare.
// A door that only takes or releases a block reads current_front() of
// foundation/alloc/HeapFront.h, with no compare.
[[nodiscard, gnu::always_inline]] inline HeapState& current_heap() noexcept {
    HeapFront& front = current_front();
    if (&front == &sentinel_front_) [[unlikely]] {
        return sentinel_heap_;
    }
    return HeapState::behind(front);
}

// True for the sentinel heap, and for each HeapState that no claim started.
[[nodiscard]] inline bool is_sentinel(HeapState const& heap) noexcept { return heap.self() == ChunkOwner::none; }

namespace detail {

// The claim of a door that cannot go on without a heap, such as the open of a
// scope.  A refusal of the root or of the heap ends the process.  An allocation
// that can fail claims through try_claim_calling_heap_ of foundation/alloc/Root.h,
// and a release through release_with_a_claim_ below.  Each door that reaches those
// paths holds the allocation capability at its own call site.
// src/foundation/alloc/Root.cpp holds the body (the life of a heap of
// foundation/alloc/Root.h).
[[nodiscard, gnu::cold, gnu::noinline]] HeapState& claim_calling_heap_() noexcept;

// The release of a block by a thread on the sentinel, from the flush and from the
// post.  It claims the heap of the thread and runs the release again on it.  A
// release has no way to give an error.  So at a refusal of the heap it goes on
// with no heap: the block goes onto the list of the blocks of its owner
// (foundation/alloc/ReturnedBlocks.h), and the next release claims again.
// src/foundation/alloc/Remote.cpp holds the body.
[[gnu::cold, gnu::noinline]] void release_with_a_claim_(SizeClass size_class, AddressWord block) noexcept;

// Where a give to a heap goes (the repair after a fork of foundation/alloc/Root.h).
enum class GiveRoute : std::uint8_t {
    // The thread of the heap drains its inbox.
    inbox,
    // A repair sealed the heap, and its thread can live in this process.  Only the
    // list of the returned blocks takes a give, because a fork leaves it whole.
    returned_blocks,
    // The thread of the heap is not in this process, so no drain takes a give.
    nowhere,
};

// The route of a give to the heap of the entry.  Complexity: two loads.
[[nodiscard]] GiveRoute route_of_give_(ChunkOwner owner) noexcept;

// Ends the seal of the heap of the calling thread, when a repair of another thread
// sealed it (the sealed heap of a live thread of foundation/alloc/Root.h).
// Complexity: one load in a process with no repair.
void keep_sealed_caller_() noexcept;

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
    HeapFront& front = current_front();
    if (&front == &sentinel_front_) [[unlikely]] {
        return detail::claim_calling_heap_();
    }
    return HeapState::behind(front);
}

}  // namespace foundation::alloc
