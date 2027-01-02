#pragma once

// The window door of the allocator of the base: the reservation of a window
// and of its metadata region, the ladder of sizes, and the commits of an
// extent and of the records (foundation/alloc/ChunkMap.h, the window).
//
//   reserve_window(diagnostic)       the window of the first size of the
//                                    ladder that the kernel gives, or
//                                    WindowFull with the remedy in the
//                                    diagnostic (the full window)
//   reserve_window(cap, diagnostic)  the same, with each reserve above cap
//                                    refused with no call (the test door of
//                                    the ladder)
//   window.record()                  the WindowRecord of the window
//   window.layout()                  the MetadataLayout of its region
//   ChunkSource                      a window, the record tables of its
//                                    chunk records and slab records, and the
//                                    words of its commits that many threads
//                                    change: the bit of each committed extent
//                                    and the claim index of chunks (the chunk
//                                    source)
//   source.record(), source.layout() the same of the window of the source
//   source.chunk_view(), source.slab_view()
//                                    the views of the two record tables
//   source.claim_chunk()             the next chunk that no thread claimed,
//                                    committed with its records, as a linear
//                                    ClaimedChunk, or the TakeRefusal of a
//                                    full window or of a refused commit
//   source.claimed_chunks()          the chunks below the claim index
//   source.commit_extent_of(chunk)   commits the extent of the chunk, one
//                                    time (the commits)
//   source.start_chunk(claim, owner) takes the claim, builds the record of
//                                    its chunk, writes the owner into the
//                                    record and the map, starts the first
//                                    life of the chunk in the state owned,
//                                    and gives the OwnedChunk
//   source.start_slab(owned, unit)   builds the record of a unit of an owned
//                                    chunk, marks it built, and gives its
//                                    SlabBuilt
//   source.set_owner(owned, owner)   gives an owned chunk to another heap:
//                                    ends the life of the giver, writes the
//                                    owner into its record and the map, and
//                                    starts a life of the taker (the writers
//                                    of an entry)
//   source.release_chunk(owned, node)
//                                    gives an owned chunk with no live slot
//                                    to the stack of the node as a dirty one,
//                                    or live_slots (the dirty chunks)
//   source.release_chunks(node, next)
//                                    the same for each chunk of next(), with
//                                    one push that keeps their order
//   source.take_dirty_chunk(node, owner)
//   source.take_dirty_chunk_of_other_node(node, owner)
//                                    a dirty or purged chunk of the node, or
//                                    of the first other node that holds one,
//                                    as an OwnedChunk of a new life, or none
//   ChunkPurgeWriter<Owner>          the proof of the one purger of a source
//                                    that Owner holds (the purge)
//   source.purge_step(writer)        gives the pages of at most
//                                    kChunkPurgeBytesPerStep of aged chunks
//                                    back to the kernel, and flips the epoch
//                                    at the end of its pass (the purge)
//   WindowTableWriter<Owner>         the proof of the one writer of a window
//                                    table that Owner holds (the writers of a
//                                    table)
//   publish_host_window(record, table, writer)
//                                    writes the record of the host window into
//                                    the host slot of the table
//   publish_device_window(record, table, writer)
//                                    writes the record of the window of a
//                                    device into the first empty slot of a
//                                    device, or gives table_full
//
// Writers of a table
//   The window table holds the record of each window, and each reader of a
//   slot reads it with a plain load (foundation/alloc/ChunkMap.h).  So each
//   write needs the one writer of the table, before any heap of its window
//   reads it.  Each publisher takes a WindowTableWriter, the proof of the
//   one writer that only the owner of the table makes.
//
// Ladder
//   The sizes are 1 TiB, 256 GiB, 64 GiB, 16 GiB, 4 GiB and 1 GiB.  A build
//   with ThreadSanitizer starts at 64 GiB.  For each size, the door reserves
//   the window at the alignment of a chunk, and then its region.  When the
//   kernel refuses one of the two, the door unmaps the other and takes the
//   next size.  When the kernel refuses each size, the door gives
//   WindowFull (the full window).
//
// Full window
//   The window is the address-space limit of the allocator, as the memory of
//   the host is the limit of its heap.  When the kernel refuses each size of
//   the ladder, the door gives WindowFull::no_address_space, and it writes
//   the remedy into the WindowDiagnostic of the caller: the sizes that the
//   page source refused, the name of the error of the last refusal, and the
//   limits of the process to raise.  The diagnostic also gives that error as
//   refusal(), for a caller that writes its own text, such as the root.  The
//   Result holds only the small kind,
//   so the error never allocates, and the caller keeps expect and
//   CRUCIBLE_TRY.  Each call empties the diagnostic first, so a call that
//   succeeds leaves it empty, and no text stays in a state of the thread.
//
// Commits
//   Each commit is one mprotect of a range that is next to a range with the
//   same access, so the count of mappings of the process grows with the
//   count of extents and sections, and not with the count of chunks.  The
//   kernel refuses a new mapping past vm.max_map_count, also with memory
//   free.
//     The chunk map   committed whole at the reserve, so each read of the
//                     map reads a page, and each entry reads zero
//     An extent       committed whole, less its guard chunk, at the first
//                     commit of one of its chunks.  Its pages then commit at
//                     their first touch
//     A record        its section commits from its first byte up to the
//                     record, in whole steps of kMetadataStepBytes, adjacent
//                     to the last commit of the section (the commit of
//                     foundation/alloc/RecordTable.h)
//   claim_chunk commits the extent of a chunk, its record and the records of
//   its units, and only then moves the claim index past the chunk.  So a
//   refused commit takes no chunk: the chunk stays the next one of the
//   window, and the next claim commits it again.  No later step of the chunk
//   can be refused, so start_chunk and start_slab give no error.
//
//   A record starts in zero bytes: start_chunk builds the record of a chunk
//   and start_slab the record of a unit over those bytes, and the views read
//   them through their Builts.  start_chunk takes the linear claim of its
//   chunk, which only the claim index gives, one time for each chunk, and
//   start_slab ends the process for a unit whose record is built.  So each
//   record is built one time, and the voucher of foundation/alloc/Metadata.h
//   rests on that fact.
//
// Chunk source
//   Many heaps take chunks of one window at the same time, so each word that
//   a commit changes is an atomic word of the ChunkSource, and no step takes a
//   lock.  A claim moves the claim index past the next chunk that is not a
//   guard with one compare-and-swap, so each chunk has one claim, and a claim
//   past the last chunk gives window_full.  Two threads can commit one chunk
//   at the same time, and the one that loses the compare-and-swap goes on to
//   the next chunk.  An extent commits with one mprotect.
//   The word of the extent names its state (the claim of an extent below):
//   the one thread whose compare-and-swap claims the word commits, keeps the
//   CommittedRange of that commit in the slot of the extent, and then stores
//   committed, so the word says that the slot holds the range.  A later door
//   of the source makes a part of the range of a committed extent with
//   Reservation::part_of, which issues no call.  A record table commits its
//   section from the front that it reads up to the end of a step, and then
//   raises the front with fetch_max.  Two threads can commit one range of a
//   section at the same time: the kernel gives it the same access two times,
//   and the mappings stay merged.  Each word and each front rises only after
//   its commit, with release, and a reader reads it with acquire, so each
//   byte below a front that a thread reads is committed.  The stacks of the
//   chunks at rest give a chunk back to a node, and a later claim takes it
//   before the claim index (the dirty chunks).
//
//   An atomic word does not move, and a Window moves out of the door that
//   reserves it.  So a ChunkSource takes the Window by move and stays in its
//   place: the root of the allocator for the host window, and the test for a
//   window of a test.  Each door that changes a commit is a member of the
//   source, and no door gives the window out, so one window has one set of
//   words.  A second set of words would give one chunk two claims, and two
//   heaps would write it.
//
// Claim of an extent
//   The word of an extent holds kExtentFree, kExtentCommitted, or the claim
//   mark of the process of its winner: the fork epoch of the process,
//   folded to 31 bits, plus one (foundation/os/Fork.h).  A thread that finds
//   the word free claims it with a compare-and-swap and commits.  A loser
//   finds the mark of its own process: it commits nothing, and it waits
//   through WaitEngine::spin_then_park of foundation/os/WaitEngine.h until
//   the word leaves the mark.  Its park is wait_word_while of
//   foundation/os/WordWait.h on the word.  The base holds no measured budget
//   of the process yet, so the loser takes WaitBudget::zero(), the budget of
//   a waiter that knows no fact, and parks at once.  So a winner that the
//   scheduler holds costs the losers a wait, and not a second mprotect of
//   1 GiB each.  The winner stores committed, or
//   gives the claim back as free when the kernel refuses the commit, and
//   wakes each loser.  A loser that finds the word free claims it again.
//     A fork in the middle of a claim leaves the mark of the parent in the
//   child, where no thread ends it.  The child reads a mark of another epoch,
//   so its first commit of the extent claims the word over that mark.  The
//   source arms the fork epoch before its first claim, so each fork raises
//   the epoch of its child.  Two processes 2^31 forks apart share a mark.
//
// Writers of an entry
//   One thread writes the entry of a chunk in the chunk map (the map read of
//   foundation/alloc/OwnerMap.h), and the types hold that rule.  The write
//   door of a Window is private, and its one caller is the chunk source.
//   start_chunk takes the linear claim of the chunk, which one thread holds,
//   and set_owner and release_chunk take the OwnedChunk, which only the start
//   and the owner check of the owner heap give.  The take of a dirty chunk
//   pops the chunk off a stack, and one pop gives each pushed record.  So
//   only the thread that starts or takes a chunk, or the owner heap of the
//   chunk, writes its entry.  The purge can swap a dirty entry too, and a take
//   swaps it for that reason (the chunks at rest).
//
// Dirty chunks
//   A heap gives a chunk with no live slot back with release_chunk.  The
//   census reads the records of the chunk on the thread of the owner, which
//   is the one writer of the slab records of its chunks, so no block of the
//   chunk goes live between the census and the edge.  The entry of a dirty
//   chunk names no heap, so a release of a block of the chunk finds no owner
//   and reports the bad release.  The record changes before the push, and the
//   push stores with release, so a taker that pops with acquire reads it.  The
//   dirty chunk keeps its committed pages, and its records stay built.  The
//   take ends the dirty life and clears the built units, so the new owner
//   builds the record of each unit again at the start of its slab.  A dirty
//   chunk is poisoned for AddressSanitizer (foundation/os/Poison.h), as a span
//   on a stack is, so a read of a block of it after the release dies with a
//   report, and the take unpoisons it.
//
// Chunks at rest
//   Each node has one stack of the chunks that no heap owns, dirty or purged.
//   The purge changes a chunk at its place on the stack.  The table of its
//   states, and who moves it from one state to the next one, are in
//   foundation/alloc/Purge.h.  Each such move of the source is a function of
//   that header.
//
//   A take that pops a chunk in the state purging does not wait.  It keeps the
//   chunk, pops the next one, and then puts the first one back on top.  A step
//   has at most kPurgeBatch chunks.  A take that passed over one more met the
//   chunks of two steps, so it puts them back and starts again.  With no other
//   chunk on the stack, the take gives none, and its caller claims a fresh one.
//
//   Only one take has a chunk of a step in its hand, whatever the count of the
//   threads is.  So a source claims at most kPurgeBatch chunks more than it
//   claims with no purge, while no take is in its call when a step ends.  Each
//   such take keeps the chunks that it passed over until it returns, at most
//   kPurgeBatch + 1.  They add to that number for each such take, so many
//   threads that the scheduler stops there can add many chunks.
//
//   A fork keeps the stacks: each push and each pop is one compare-and-swap,
//   so a child sees each record on a stack or off it, and a pop of a thread
//   that the fork left gives a chunk to no heap of the child.  A step that the
//   fork stopped leaves its word set in the child, with the fork epoch of the
//   parent (foundation/os/Fork.h), so the first step of the child takes its
//   place.  A take of the child that pops a chunk of that step finds no step of
//   its own process, and it takes the chunk as a dirty one.
//
// Purge
//   The decay reads no clock.  The steps of purge_step pass over the entries of
//   the claimed chunks in the order of their index, and they give the pages of
//   each aged chunk back.  The step that reaches the last claimed chunk raises
//   the epoch, so each dirty chunk is then an aged one, and the next pass starts
//   at the first chunk.  So each chunk that a purge gives back went dirty before
//   the last flip.  When the caller flips once each decay time D, a purged chunk
//   was dirty at least D and at most 2D.  A release that read the epoch before a
//   flip and stores its entry after it stores an aged one.  So that chunk can go
//   back before D passed, which costs only its pages.
//
//   One step gives back at most kChunkPurgeBytesPerStep, and it reads at most
//   kPurgeScanPerStep entries.  So a caller such as the publish stage of the
//   background thread spends a bounded time in one call.  The next step goes on
//   at the entry where this one stopped.  A chunk that goes dirty in the middle
//   of a pass has the parity of the epoch, so the pass leaves it for the next
//   one.  A chunk that a claim takes in that time is at the end of the entries,
//   and the pass reads it too.
//
//   The chunks of a step go back with one call of the kernel (decommit_all of
//   foundation/os/PageSource.h), and each run of adjacent ones is one range of it.
//   The guard chunk of each extent is never dirty, so a run lies inside one extent,
//   and the part of the range of that extent costs no call.  A purged chunk stays
//   poisoned for AddressSanitizer until its take.  Each purge takes a
//   ChunkPurgeWriter, the proof of the one purger of the source that only its
//   owner makes.
//
//   A purge keeps the order of the takes of a node.  Only a take that passes over
//   a chunk of a running step gives a different chunk, and takes_beside_a_step
//   counts it.  The later blocks of a heap then have other addresses, and no
//   other result changes.
//
// The thread that reserves a Window owns the reservations: the init of the
// root, or a test.  The door issues each call through the page source of
// foundation/os/PageSource.h.  This header is in the layer F0_doors of
// utils/rule-table.txt, and src/foundation/alloc/Window.cpp holds the
// bodies.

#include <foundation/Linear.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/Orphans.h>
#include <foundation/alloc/Purge.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Records.h>
#include <foundation/alloc/RunBox.h>
#include <foundation/alloc/TakeRefusal.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/List.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/NumaNode.h>
#include <foundation/os/PageSource.h>

#include <concepts>
#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The extents of a window of 1 TiB, the largest window of the ladder.
inline constexpr std::size_t kMostExtents = (std::size_t{1} << 40) >> kExtentShift;

// The states of the word of an extent (the claim of an extent): free, or
// committed.  Each other value is the claim of a thread, the claim mark of
// its process.
inline constexpr std::uint32_t kExtentFree = 0;
inline constexpr std::uint32_t kExtentCommitted = 0xFFFFFFFFU;

// The number of an extent of a window, below kMostExtents.
using ExtentIndex = ::foundation::core::Index<kMostExtents>;

// The reason that the window door gives no room (the full window).
enum class WindowFull : std::uint8_t {
    // The page source refused each size of the ladder: the process has no
    // free range of address space for the smallest window and its region.
    no_address_space,
};

// The reason that the release of a chunk keeps the chunk owned (the dirty
// chunks).
enum class ChunkRelease : std::uint8_t {
    // A slot of the chunk holds a live block, or a block that a bin or an
    // envelope of a heap still holds.
    live_slots,
};

// The most bytes of chunks that one step of a purge gives back (the purge).  The time of a
// decommit grows with the bytes, and the thread of the purger does nothing else in that time:
// about 4 ms for this bound.  A step costs one system call, so a smaller bound makes more calls
// and gives no byte back sooner.
inline constexpr ::foundation::core::ByteCount kChunkPurgeBytesPerStep{std::size_t{32} << 20};

// The most chunks that one step of a purge has in the state purging (the chunks at rest).
inline constexpr std::size_t kPurgeBatch = kChunkPurgeBytesPerStep.raw() / kChunkBytes;

// The most entries of the chunk map that one step of a purge reads: the chunks of 16 GiB.
inline constexpr std::uint32_t kPurgeScanPerStep = std::uint32_t{1} << 13;

// The answer to the offer of a batch (offer_pages): the runs that the kernel refused, by their places in the batch, and
// the pages in the ranges of the call that it did not refuse.
struct OfferAnswer final {
    ::foundation::os::DecommitRangeSet refused{};
    ::foundation::core::ElementCount pages{std::size_t{0}};
};

// The largest count of the characters of the text of a WindowDiagnostic.
inline constexpr std::size_t kWindowDiagnosticBytes = 384;

// The remedy of the last refusal of the window door (the full window).
class WindowDiagnostic final {
public:
    // The empty diagnostic.
    WindowDiagnostic() noexcept = default;

    // The text of the last refusal, or the empty text after a call that
    // succeeded.
    [[nodiscard]] ::foundation::core::TextView text() const& noexcept { return text_.view(); }
    ::foundation::core::TextView
    text() const&& = delete("the text of a temporary diagnostic points into an object that the full expression ends");

    // The error of the last refusal of the page source: enomem before the
    // first refusal.
    [[nodiscard]] ::foundation::os::Errno refusal() const noexcept { return refusal_; }

private:
    friend struct detail::WindowRecordDoor;

    ::foundation::core::FixedText<kWindowDiagnosticBytes> text_{};
    ::foundation::os::Errno refusal_ = ::foundation::os::Errno::enomem;
};

class ChunkSource;

// The test door of a chunk source (the purge).  Its one definition is in
// fixy/os/ChunkSourceTesting.h, which the home row of utils/rule-table.txt
// names.  It lends the reservation of the window and the bytes of an owned
// chunk only to the doors of a test that take a context that owns Test.
class ChunkSourceTestingDoor;

// One window and its metadata region (the window).  The window owns the two
// reservations, and its end unmaps them.  A ChunkSource takes it to give its
// chunks out.
//
// A move gives the two reservations to the target and leaves the source with
// none, and with the empty record.  So a second name of a moved window, such as
// a second reference parameter that names one object, names no chunk: a
// source that takes it claims none, and a write of its map ends the process.
// The rule use-after-move does not see each such name.
class [[nodiscard]] Window final {
public:
    Window(Window&& other) noexcept
        : window_{static_cast<::foundation::os::Reservation&&>(other.window_)},
          region_{static_cast<::foundation::os::Reservation&&>(other.region_)},
          layout_{other.layout_},
          record_{other.record_} {
        other.record_ = WindowRecord{};
    }
    Window(Window const&) = delete("a window owns its reservations, and two owners would unmap them two times");
    Window& operator=(Window const&) = delete("a window owns its reservations for its life");
    Window& operator=(Window&&) = delete("a window owns its reservations for its life");
    ~Window() = default;

    [[nodiscard]] WindowRecord record() const noexcept { return record_; }
    [[nodiscard]] MetadataLayout layout() const noexcept { return layout_; }

private:
    friend struct detail::WindowRecordDoor;
    friend class ChunkSource;

    Window(::foundation::os::Reservation&& window, ::foundation::os::Reservation&& region, MetadataLayout layout,
           WindowRecord record) noexcept;

    // Writes the entry of a chunk in the chunk map, with a release store (the
    // writers of an entry).  The chunk source is its one caller.  A chunk
    // past the window, such as each chunk of a moved window, ends the
    // process.  Complexity: O(1), one store.
    void write_owner_(ChunkIndex chunk, ChunkOwner owner) noexcept;

    // The entry of a chunk, for the chunks at rest.  The chunk source is its one
    // caller.  A chunk past the window ends the process.  Complexity: O(1).
    [[nodiscard]] ::foundation::core::Atomic<ChunkOwner>& entry_of_(ChunkIndex chunk) noexcept;

    ::foundation::os::Reservation window_;
    ::foundation::os::Reservation region_;
    MetadataLayout layout_;
    WindowRecord record_;
};

// One window, the record tables of its region, and the words of its commits
// that many threads change (the chunk source).  It takes the window that the
// reserve door gave, and no door gives the window out again, so one window
// has one set of words.  The words start at zero: no chunk claimed, no extent
// committed, and each section of records at its first byte.  The end of the
// source ends the window.  The two tables point into the region of the
// window of the source, and the source does not move.
//
// The source states owns_its_storage{} of foundation/core/Owner.h.  It takes
// no pointer and no borrow of a caller, and each member keeps each page of
// the window and each record until the end of the source:
//   claim_chunk              gives pages read and write access, and moves
//                            the claim index, one word
//   commit_extent_of         gives pages read and write access, and keeps
//                            the range of one extent in its slot
//   start_chunk              builds the record of one chunk, and writes one
//                            entry of the chunk map.  It moves and ends
//                            nothing, so a read of the map can see a
//                            different entry and never ended memory
//   start_slab               builds the record of one unit
//   set_owner                writes the owner of one built record and one
//                            entry of the chunk map
//   release_chunk, release_chunks, take_dirty_chunk
//                            write the owner of one built record and one
//                            entry of the chunk map, and link one record
//                            on a stack of the source, or off it
//   return_pages             gives the frames of free pages of owned chunks
//                            back in one call.  Each page stays mapped
//                            with its access and reads zero, and its proof
//                            holds that no live block uses one of them
//   offer_pages              lets the kernel take such pages when it needs
//                            memory, with the same proof
//   purge_step               gives the frames of dirty chunks back with
//                            MADV_DONTNEED.  Each page stays mapped with
//                            its access and reads zero, and no borrow of a
//                            caller names a byte of a dirty chunk: no door
//                            of the source gives the window out, and a
//                            dirty chunk holds no live block
// No member grows, moves or unmaps a page, and only the purge decommits one.
class[[= ::foundation::core::owns_its_storage{}]] ChunkSource final : private detail::OwnedChunkMint,
                                                                      private detail::BuiltUnitsMint,
                                                                      private detail::DirtyChunkDoor {
public:
    explicit ChunkSource(Window&& window) noexcept;
    explicit ChunkSource(Window const&) = delete("a source takes its window by move, so one window has one set of "
                                                 "commit words: give the window that the reserve door gave");

    ChunkSource(ChunkSource const&) = delete("a source holds the one set of the commit words of its window");
    ChunkSource(ChunkSource&&) = delete("a source holds atomic words, which other threads reach at their address");
    ChunkSource& operator=(ChunkSource const&) = delete("a source holds one window for its life");
    ChunkSource& operator=(ChunkSource&&) = delete("a source holds one window for its life");
    ~ChunkSource() = default;

    // The record and the layout of the window.
    [[nodiscard]] WindowRecord record() const noexcept { return window_.record(); }
    [[nodiscard]] MetadataLayout layout() const noexcept { return window_.layout(); }

    // The views of the chunk records and of the slab records, which read a
    // record of a Built (the voucher of foundation/alloc/Metadata.h).  A heap
    // keeps a copy of each.  A source of a window that moved has the empty
    // views.
    [[nodiscard]] ChunkView chunk_view() const noexcept { return chunk_records_.view(); }
    [[nodiscard]] SlabView slab_view() const noexcept { return slab_records_.view(); }

    // The next chunk that no claim took, past each guard chunk, as a linear
    // ClaimedChunk for its start (the chunk source).  The door commits the
    // extent of the chunk, the record of the chunk and the records of its
    // units, and then claims the chunk (the commits).  The refusal is
    // window_full when each chunk of the window has a claim, and chunk_memory
    // or chunk_records with the error of the kernel when it refused a commit.
    // A refusal claims nothing.  Complexity: O(1) compare-and-swap steps for
    // each thread that claims at the same time, and the commits.
    [[nodiscard]] ::foundation::core::Result<ClaimedChunk, TakeRefusal> claim_chunk() noexcept;

    // The count of the chunks below the claim index: each chunk that a claim
    // took is below it, with the guard chunks between them.  One acquire
    // load.
    [[nodiscard]] ::foundation::core::ElementCount claimed_chunks() const noexcept {
        return ::foundation::core::ElementCount{std::size_t{next_chunk_.load_acquire()}};
    }

    // True when the extent of the chunk is committed and its slot holds its
    // range.  One acquire load.
    [[nodiscard]] bool is_extent_committed(ChunkIndex chunk) const noexcept;

    // Commits the extent of the chunk, less its guard chunk, when it is not
    // committed (the commits and the claim of an extent).  One thread claims
    // the word of the extent and commits.  It keeps the range in the slot of
    // the extent, stores committed into the word, and wakes each loser.  A
    // loser of the claim commits nothing: it waits through the wait engine
    // of foundation/os/WaitEngine.h, with a park on the word, until the
    // winner ends its claim.  A winner whose commit the kernel refuses gives
    // the claim back and wakes each loser, and one of them claims the extent
    // again.  The chunk is not a guard chunk.  The error is the refusal of
    // the kernel, such as enomem under strict overcommit.  Complexity: one
    // acquire load for a committed extent, else one mprotect of the extent
    // for the winner, and a futex wait for a loser.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    commit_extent_of(ChunkIndex chunk) noexcept;

    // Takes the claim of a chunk and builds the record of the chunk in zero
    // bytes, which the claim committed.  Then it writes the owner and the
    // state owned into the record, writes the owner into the entry of the
    // chunk in the map, and gives the OwnedChunk (the commits).  The owner
    // names a heap.  The claim is linear and the door ends it, so each chunk
    // has one start.  Complexity: one record.
    [[nodiscard]] OwnedChunk start_chunk(ClaimedChunk claimed, ChunkOwner owner) noexcept;

    // Builds the record of a unit of an owned chunk in zero bytes, which the
    // claim of the chunk committed, sets the bit of the unit in the built
    // units of the record of the chunk, and gives its Built (the voucher of
    // foundation/alloc/Metadata.h).  The owner heap of the chunk calls it
    // one time for a unit, at the start of its slab: a unit whose bit is set
    // already ends the process.  Complexity: one record.
    [[nodiscard]] SlabBuilt start_slab(OwnedChunk chunk, UnitIndex unit) noexcept;

    // Gives the frames of runs of free pages of owned chunks back to the kernel,
    // with one call for all of them (decommit_all of foundation/os/PageSource.h, the
    // free pages of foundation/alloc/FreePages.h).  The proof names pages that no
    // live block uses, and only the page step of the owner heap makes one, on the
    // thread of the heap.  Each chunk stays owned, and each page stays mapped with
    // its access and reads zero.  Gives the set of the runs that the kernel refused,
    // by their places in the proof.  Each page of such a run keeps its frame.  Heaps on
    // different threads call it at the same time, each for its own chunks, because
    // the call writes no word of the source.  Complexity: one call of the kernel, or
    // at most two for each run.
    [[nodiscard]] ::foundation::os::DecommitRangeSet return_pages(FreePages const& pages) noexcept;
    // The same for the runs of some boxes.  The heap of each box owns its chunks until the call ends
    // (foundation/alloc/RunBox.h).
    [[nodiscard]] ::foundation::os::DecommitRangeSet return_pages(BoxBatch const& batch) noexcept;

    // Offers the frames of the runs of some boxes to the kernel (the offers of foundation/os/PageSource.h).  Each
    // page keeps its frame until the kernel needs memory, so it holds its old bytes or zeros, and nobody knows
    // which.  Complexity: one call, or at most one for each run.
    [[nodiscard]] OfferAnswer offer_pages(BoxBatch const& batch) noexcept;

    // Gives an owned chunk to another heap: writes the owner into the record
    // of the chunk and into its entry in the map (the writers of an entry).
    // The owner names a heap.  Only the owner heap of the chunk holds its
    // OwnedChunk, so only that heap calls it, on its own thread.  One life of
    // a chunk is one owner, so the OwnedChunk ends the life of the giver, the
    // generation of the record steps, and a life of the taker starts (the
    // chunk states of foundation/alloc/Metadata.h).  The source knows no box
    // of a heap, so the giver first leaves no page of the chunk in its boxes
    // (clear_boxes_of_chunk_ of foundation/alloc/HeapState.h).  Complexity:
    // O(1), two compare-and-swaps of the state word, one plain store into the
    // record and one release store into the map.
    void set_owner(OwnedChunk chunk, ChunkOwner owner) noexcept;

    // Gives an owned chunk with no live slot back to the stack of the node as a
    // dirty one (the dirty chunks).  The census reads the records of the
    // chunk: each built slab holds each of its slots free, or each unit of a
    // chunk of large runs is free.  Then the owner of its record names no
    // heap, the record takes the epoch as its decay stamp, the life of the
    // chunk goes from owned to dirty with the proof of the census, the entry
    // in the map takes the parity of the epoch, and the dirty lease parks on
    // the stack.  A chunk with a live slot stays owned, and the door gives
    // live_slots.  Only the owner heap holds the OwnedChunk, so only that heap
    // calls it, on its own thread, after it took each slab of the chunk out
    // of its slab heaps.  Complexity: O(kUnitsPerChunk) reads of the slab
    // records, one compare-and-swap of the state word, two stores, and one
    // compare-and-swap of the head of the stack with no contention.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ChunkRelease>
    release_chunk(OwnedChunk chunk, ::foundation::os::NumaNodeId node) noexcept;

    // The same for each chunk that next() gives until it gives none, with one
    // push of all of them.  The takes of the node then give these chunks in
    // the order of next().  A heap gives its chunks in the order of their
    // addresses, so the next heap takes the lowest one first, as it does from
    // a fresh window, and the same calls get the same places in it.  A chunk
    // with a live slot ends the process.  Complexity: O(kUnitsPerChunk) reads
    // for each chunk, and one compare-and-swap of the head of the stack with
    // no contention.
    template <class Next>
        requires requires(Next& next) {
            { next() } noexcept -> std::same_as<::foundation::core::Option<OwnedChunk>>;
        }
    void release_chunks(::foundation::os::NumaNodeId node, Next next) noexcept {
        std::uint32_t const epoch = rest_words_.epoch();
        ::foundation::core::Option<ChunkBuilt> first = ::foundation::core::none;
        ::foundation::core::Option<ChunkBuilt> last = ::foundation::core::none;
        for (;;) {
            ::foundation::core::Option<OwnedChunk> chunk = ::foundation::linear::call_lent(next);
            if (chunk.is_none()) break;
            ChunkBuilt const built =
                end_owned_life_(static_cast<::foundation::core::Option<OwnedChunk>&&>(chunk).expect("a chunk"), epoch)
                    .expect("a chunk that a heap gives back holds no live block");
            for (ChunkBuilt const before : last)
                NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()>::link_next(chunk_records_.view(), before, built);
            if (first.is_none()) first = ::foundation::core::Option<ChunkBuilt>::some(built);
            last = ::foundation::core::Option<ChunkBuilt>::some(built);
        }
        if (first.is_none()) return;
        chunks_at_rest_.push_chain(
            chunk_records_.view(), node,
            static_cast<::foundation::core::Option<ChunkBuilt>&&>(first).expect("the test above found a chunk"),
            static_cast<::foundation::core::Option<ChunkBuilt>&&>(last).expect("the first chunk of a chain set both"));
    }

    // A dirty or purged chunk of the node, as a chunk of a new life that the
    // owner owns, or none when the node holds none but the chunks of a running
    // step of the purge (the chunks at rest).  The last released chunk goes
    // first, so a warm chunk goes before a purged one.  The take ends the life
    // of the chunk, which steps the generation of the record, clears the built
    // units, the role and the unit map of the record, starts the owned life
    // of the owner, and writes the owner into the record and the map.  The
    // pages of a dirty chunk hold what the last owner wrote, and the pages of
    // a purged chunk read zero.  The owner names a heap.  Complexity: one pop,
    // the swap of the entry of a dirty chunk, two compare-and-swaps of the state
    // word, and three stores, and one pop and one push for each chunk of a step.
    [[nodiscard]] ::foundation::core::Option<OwnedChunk> take_dirty_chunk(::foundation::os::NumaNodeId node,
                                                                          ChunkOwner owner) noexcept;

    // The same from the first other node that holds one, in the order of the
    // nodes.  Complexity: O(kMaxNumaNodes) pops.
    [[nodiscard]] ::foundation::core::Option<OwnedChunk>
    take_dirty_chunk_of_other_node(::foundation::os::NumaNodeId node, ChunkOwner owner) noexcept;

    // One step of the purge of the aged chunks (the purge).  The step swaps the
    // entries of at most kPurgeBatch aged chunks.  Each run of adjacent ones is
    // one range of the one call that gives them back (decommit_all of
    // foundation/os/PageSource.h).  Reservation::part_of makes the range from the
    // one of its extent with no call.  Each chunk of a run that the kernel took
    // goes from dirty to purged with the proof of the decommit.  A refused run
    // keeps each chunk dirty in the epoch, and the census counts it.  Each chunk
    // of a refused run takes the epoch as its stamp and one more refusal
    // (PurgeRefusals of foundation/alloc/Metadata.h), and the source counts
    // the run in refused_decommits.  A later step leaves a chunk with r
    // refusals dirty in its epoch, with no call, until 2^(r - 1) flips passed
    // since its stamp, and the census counts it as deferred.  So a kernel that
    // refuses each decommit costs at most two calls for each run in a doubling
    // period, up to 32 periods.  A take and a purged chunk start with no
    // refusal.
    //   A step that stops before the last claimed chunk gives carried, and the
    // epoch stays.  The step that reaches it flips the epoch and gives flipped.
    //   A purge changes which pages are resident, and it changes no value that a
    // caller reads: a dirty chunk holds no live block, and its take gives a new
    // life in each case.
    // One step runs at a time: the writer proves the one purger of the
    // source.  A second step at the same time still ends the process, as a
    // check of the owner that made the proof.  Complexity: one call of the kernel,
    // or at most two for each run, and kPurgeScanPerStep loads.
    template <class Owner>
    [[nodiscard]] PurgeStep purge_step(ChunkPurgeWriter<Owner> const& /*writer*/) noexcept {
        return purge_step_();
    }

    // The count of the flips of the purge, modulo 2^32 (the purge).  Two reads that
    // differ have a flip between them.  One acquire load.
    [[nodiscard]] std::uint32_t purge_epoch() const noexcept { return rest_words_.epoch(); }

    // The count of the news that the heaps hear of, and the one of the flips that ask them for their free pages
    // (the look of foundation/alloc/Purge.h).  One acquire load each.
    [[nodiscard]] std::uint32_t told_epoch() const noexcept { return rest_words_.told_epoch(); }
    [[nodiscard]] std::uint32_t asked_epoch() const noexcept { return rest_words_.asked_epoch(); }

    // Counts one more of the news that the one purger of the source tells the heaps next, and gives the count.
    // The purger counts an asked flip first.
    template <class Owner>
    [[nodiscard]] std::uint32_t raise_told_epoch(ChunkPurgeWriter<Owner> const& /*writer*/) noexcept {
        return rest_words_.raise_told_epoch();
    }
    template <class Owner>
    [[nodiscard]] std::uint32_t raise_asked_epoch(ChunkPurgeWriter<Owner> const& /*writer*/) noexcept {
        return rest_words_.raise_asked_epoch();
    }

    // The decommits of runs that the kernel refused in the life of the source
    // (the back-off of the purge).  One acquire load.
    [[nodiscard]] ::foundation::core::ElementCount refused_decommits() const noexcept {
        return ::foundation::core::ElementCount{std::size_t{refused_decommits_.load_acquire()}};
    }

    // The steps of the purge that stopped before the last claimed chunk, in the life
    // of the source (the purge).  One acquire load.
    [[nodiscard]] ::foundation::core::ElementCount carried_steps() const noexcept {
        return ::foundation::core::ElementCount{std::size_t{carried_steps_.load_acquire()}};
    }

    // The takes that passed over a chunk of a running step of the purge, in the life of
    // the source (the chunks at rest).  One acquire load.
    [[nodiscard]] ::foundation::core::ElementCount takes_beside_a_step() const noexcept {
        return ::foundation::core::ElementCount{std::size_t{takes_beside_a_step_.load_acquire()}};
    }

private:
    friend class ChunkSourceTestingDoor;

    // The record of one chunk of the source for the functions of the chunks at rest
    // of foundation/alloc/Purge.h, for the time of one call.  The object names a
    // chunk that no heap started too, because the purge reads the entry of each
    // chunk first.  A function reads the record, so its caller has the chunk.
    // src/foundation/alloc/Window.cpp holds the bodies, and only that file calls
    // them.
    class ChunkAtRest final {
    public:
        ChunkAtRest(ChunkSource& source, ChunkIndex chunk) noexcept;
        [[nodiscard]] bool is_dirty() const noexcept;
        [[nodiscard]] bool is_purged() const noexcept;
        void become_dirty(std::uint32_t epoch) const noexcept;
        void become_purged() const noexcept;
        void note_refusal(std::uint32_t epoch) const noexcept;
        [[nodiscard]] bool is_backing_off(std::uint32_t epoch) const noexcept;

    private:
        [[nodiscard]] ChunkBuilt built_() const noexcept { return record_at_rest_(chunk_); }

        ChunkSource& source_;
        ChunkView view_;
        ChunkIndex chunk_;
    };

    // The reservation of the window, for the test door of a refused decommit
    // (ChunkSourceTestingDoor).  No other door gives the window out.
    [[nodiscard]] ::foundation::os::Reservation& window_reservation_() noexcept { return window_.window_; }

    // The committed bytes of an owned chunk, for the test door that reads what
    // a purge left (ChunkSourceTestingDoor), or none when its extent holds no
    // range yet.
    [[nodiscard]] ::foundation::core::Option<::foundation::core::View<std::uint8_t>>
    bytes_of_chunk_(OwnedChunk chunk) noexcept;

    // The word of a step of this process: its fork epoch plus one (the fork
    // rule of the dirty chunks).
    [[nodiscard]] static std::uint64_t purge_mark_() noexcept;

    // Stores the word of a step of this process, as a step that runs, for the
    // test door of a purge that a fork stopped (ChunkSourceTestingDoor).
    void mark_purge_running_() noexcept { static_cast<void>(rest_words_.try_begin_step(purge_mark_())); }

    // Counts as many told flips as the word of the look has epochs, for the test door of a rest that lasts so
    // long (ChunkSourceTestingDoor).
    void pass_told_turn_() noexcept { rest_words_.pass_told_turn(); }

    // Commits the extent of the chunk, the record of the chunk and the records
    // of its units, or gives the part that the kernel refused (the commits).
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, TakeRefusal>
    commit_chunk_(ChunkIndex chunk) noexcept;

    // The claim of a committed extent (the claim of an extent): the commit of
    // the winner, the store of committed or free, and the wake of the losers.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    commit_claimed_extent_(ExtentIndex extent) noexcept;

    // The wait of a loser while the word of the extent holds the mark,
    // through the wait engine with a park on the word.
    void wait_for_extent_(ExtentIndex extent, std::uint32_t mark) noexcept;

    // Stores the state into the word of the extent with release, and wakes
    // each thread that waits on the word.
    void end_extent_claim_(ExtentIndex extent, std::uint32_t state) noexcept;

    // Stores the claim mark of this process into the word of the extent of
    // the chunk, as a winner that commits, or stores free and wakes each
    // waiter, for the test doors of the claim of an extent
    // (ChunkSourceTestingDoor).
    void mark_extent_claimed_(ChunkIndex chunk) noexcept;
    void free_extent_claim_(ChunkIndex chunk) noexcept;

    // The body of purge_step (the purge).
    [[nodiscard]] PurgeStep purge_step_() noexcept;

    // The chunks of one step in the state purging, in the order of their index.
    using PurgeBatch = ::foundation::core::FixedList<ChunkIndex, kPurgeBatch>;

    // Gives the pages of the batch back in one call, and then ends the state purging of
    // each chunk (the purge).
    void purge_batch_(PurgeBatch const& batch, std::uint32_t epoch, PurgeCensus& census) noexcept;

    // Puts the range of each run of the batch into the list, in the order of the runs (return_pages, offer_pages).
    void add_ranges_(BoxBatch const& batch, ::foundation::os::DecommitRanges& ranges) const noexcept;

    // The range of the window that starts at the offset from the first byte of the
    // chunk and stays in its extent, or none when the extent holds no committed range
    // yet (the purge, return_pages).
    [[nodiscard]] ::foundation::core::Option<::foundation::os::CommittedRange>
    committed_part_of_(ChunkIndex chunk, ::foundation::core::ByteCount offset,
                       ::foundation::core::ByteCount bytes) const noexcept;

    // try_take_rest of foundation/alloc/Purge.h for a chunk that the caller popped.
    [[nodiscard]] ::foundation::core::Option<RestKind> try_take_popped_(ChunkBuilt chunk) noexcept;

    // The take of a chunk of the node after the first pop met a chunk of a running step
    // (the chunks at rest).  Each chunk that the take passed over goes back onto the
    // stack.  Gives none only when a pop found the stack empty.  Complexity: at most
    // kPurgeBatch + 1 pops and pushes, and as many again for each step that ends
    // during the take.  A child of a fork that meets a chunk of a step of its parent
    // can go on until its own running step ends.
    using PassedChunks = ::foundation::core::FixedList<ChunkBuilt, kPurgeBatch + 1>;
    [[nodiscard, gnu::cold, gnu::noinline]] ::foundation::core::Option<OwnedChunk>
    take_past_a_step_(ChunkBuilt first, ::foundation::os::NumaNodeId node, ChunkOwner owner) noexcept;

    // True when no slot of the chunk holds a live block (the census of
    // release_chunk).  Complexity: O(kUnitsPerChunk) reads.
    [[nodiscard]] bool holds_no_live_slot_(ChunkMeta const& meta, ChunkBuilt chunk) const noexcept;

    // The steps of a release before the push: the census, the owner none in
    // the record, the decay stamp of the epoch, the edge from owned to dirty,
    // and the dirty entry of the epoch.  Gives the record, which is on no
    // stack, or live_slots for a chunk that stays owned (the dirty chunks).
    [[nodiscard]] ::foundation::core::Result<ChunkBuilt, ChunkRelease> end_owned_life_(OwnedChunk chunk,
                                                                                       std::uint32_t epoch) noexcept;

    // The new life of a chunk that a take got, for the owner.
    [[nodiscard]] OwnedChunk restart_chunk_(ChunkBuilt chunk, RestKind kind, ChunkOwner owner) noexcept;
    // Gives a chunk with no page, which no other thread knows, the pages of free large granules (the frames for a chunk of
    // foundation/alloc/LargeBlocks.h).  Its record tells then that each page has a frame.  With no such granules, it
    // changes nothing.
    [[gnu::cold, gnu::noinline]] void move_free_pages_into_(ChunkBuilt chunk) noexcept;

    // The committed range of the extent of the chunk, when the committed bit
    // of the extent is set, or none (the chunk source).  Complexity: one
    // acquire load.
    [[nodiscard]] ::foundation::core::Option<::foundation::os::CommittedRange>
    committed_extent_of_(ChunkIndex chunk) const noexcept;

    Window window_;
    // The word of each extent of a window of 1 TiB (the claim of an extent):
    // kExtentFree, the claim mark of the process of the thread that commits
    // the extent, or kExtentCommitted once its slot holds its range.  4 KiB.
    ::foundation::core::FixedArray<::foundation::core::Atomic<std::uint32_t>, kMostExtents> extent_states_{};
    // The CommittedRange of each extent, which the commit of the extent gave.
    // One writer: the thread whose claim took the word of the extent.  It
    // fills the slot before its release store of committed, and a reader
    // reads the slot only after it read committed with acquire.  So no read
    // meets the write, and each read sees the whole range.  The threads of
    // many heaps read one slot at one time, so the slot is an Immortal, whose
    // read writes nothing.  The match of an Option counts its lend for one
    // thread.  About 40 KiB for the 1024 extents of a window of 1 TiB.
    ::foundation::core::Immortal<::foundation::os::CommittedRange> extent_ranges_[kMostExtents]{};
    // The chunk records and the slab records of the region of the window.
    RecordTable<ChunkMeta, ChunkRecordTag> const chunk_records_;
    RecordTable<SlabMeta, SlabRecordTag> const slab_records_;
    // The index of the first chunk that no claim took.
    ::foundation::core::Atomic<std::uint32_t> next_chunk_{0};
    // The chunks at rest of each node, linked through the dirty link of their
    // records (the chunks at rest).
    NodeStacks<ChunkMeta, ChunkRecordTag, dirty_link_()> chunks_at_rest_{};
    // The epoch of the purge and the word of its running step: the fork epoch of the
    // process of the step plus one, or zero (the chunks at rest).
    RestWords rest_words_{};
    // The chunk whose entry the next step reads first.  Only the purger reads and
    // writes it.
    std::uint32_t purge_cursor_ = 0;
    // The decommits of runs that the kernel refused in the life of the
    // source.  The purger is the one writer.
    ::foundation::core::Atomic<std::uint64_t> refused_decommits_{0};
    // The steps that stopped in the middle of a pass, whose one writer is the purger,
    // and the takes that passed over a chunk of a step, which each taker counts.
    ::foundation::core::Atomic<std::uint64_t> carried_steps_{0};
    ::foundation::core::Atomic<std::uint64_t> takes_beside_a_step_{0};
};

namespace detail {

// The cold body of the two doors below: the climb of the ladder.  On a
// refusal it writes the remedy into the diagnostic.
[[nodiscard]] ::foundation::core::Result<Window, WindowFull> reserve_window_(::foundation::os::ReserveCap cap,
                                                                             WindowDiagnostic& diagnostic) noexcept;

}  // namespace detail

// The window of the first size of the ladder that the kernel gives, or
// WindowFull with the remedy in the diagnostic (the full window).
template <class Brand>
[[nodiscard]] ::foundation::core::Result<Window, WindowFull>
reserve_window(::foundation::core::Ref<WindowDiagnostic, Brand> diagnostic) noexcept {
    return detail::reserve_window_(::foundation::os::ReserveCap{~std::size_t{0}}, *diagnostic);
}

// The same, with each reserve above the cap refused with enomem and with no
// call: the test door of the ladder.
template <class Brand>
[[nodiscard]] ::foundation::core::Result<Window, WindowFull>
reserve_window(::foundation::os::ReserveCap cap, ::foundation::core::Ref<WindowDiagnostic, Brand> diagnostic) noexcept {
    return detail::reserve_window_(cap, *diagnostic);
}

// The proof of the one writer of a window table that Owner holds (the
// writers of a table).  Only Owner makes one, and its own types keep one
// writer of the table: the init of the root makes it on the thread that
// moved the state word of the root, and a test makes it for a table of its
// own.  A proof does not copy or move, so no holder keeps it past the call
// that the owner made it for (foundation/SoleWriterProof.h).
template <class Owner>
using WindowTableWriter = ::foundation::SoleWriterProof<Owner, WindowTable>;

namespace detail {

// The bodies of the two publishers (src/foundation/alloc/Window.cpp).
void publish_host_window_(WindowRecord record, WindowTable& table) noexcept;
[[nodiscard]] ::foundation::core::Result<WindowSlot, WindowTableError>
publish_device_window_(WindowRecord record, WindowTable& table) noexcept;

}  // namespace detail

// Writes the record of the host window into the host slot of the table.  The
// record is not empty, and the host slot is empty.  Only the init of the
// root calls it, one time, before it gives a block of the window.  The
// writer proves the one writer of the table.
template <class Owner>
void publish_host_window(WindowRecord record, WindowTable& table, WindowTableWriter<Owner> const& /*writer*/) noexcept {
    detail::publish_host_window_(record, table);
}

// Writes the record of the window of a device into the first empty slot after
// the host slot, and gives that slot.  When each of the kWindowSlots - 1
// slots of a device holds a record, the door writes nothing and gives
// table_full.  The record is not empty.  Only the init of the window of a
// device calls it, one time for each device, and the writer proves the one
// writer of the table.  Complexity: O(kWindowSlots).
template <class Owner>
[[nodiscard]] ::foundation::core::Result<WindowSlot, WindowTableError>
publish_device_window(WindowRecord record, WindowTable& table, WindowTableWriter<Owner> const& /*writer*/) noexcept {
    return detail::publish_device_window_(record, table);
}

}  // namespace foundation::alloc
