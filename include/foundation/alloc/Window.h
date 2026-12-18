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
//                                    as a linear ClaimedChunk, or none past
//                                    the last chunk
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
//   publish_host_window(record, table)
//                                    writes the record of the host window into
//                                    the host slot of the table
//   publish_device_window(record, table)
//                                    writes the record of the window of a
//                                    device into the first empty slot of a
//                                    device, or gives table_full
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
//   limits of the process to raise.  The Result holds only the small kind,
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
//   past the last chunk gives none.  An extent commits with one mprotect and
//   then sets its bit with fetch_or.  A record table commits its section
//   from the front that it reads up to the end of a step, and then raises the
//   front with fetch_max.  Two threads can commit one range at the same
//   time: the kernel gives it the same access two times, and the mappings
//   stay merged.  Each bit and each front rises only after its commit, with
//   release, and a reader reads it with acquire, so each byte below a front
//   that a thread reads is committed.  The node lists of the NUMA extents and of the purge
//   replace the claim index: they give a chunk back to its node, and a later
//   claim takes it again.
//
//   An atomic word does not move, and a Window moves out of the door that
//   reserves it.  So a ChunkSource takes the Window by move and stays in its
//   place: the root of the allocator for the host window, and the test for a
//   window of a test.  Each door that changes a commit is a member of the
//   source, and no door gives the window out, so one window has one set of
//   words.  A second set of words would give one chunk two claims, and two
//   heaps would write it.
//
// Writers of an entry
//   One thread writes the entry of a chunk in the chunk map (the map read of
//   foundation/alloc/ChunkMap.h), and the types hold that rule.  The write
//   door of a Window is private, and its one caller is the chunk source.
//   start_chunk takes the linear claim of the chunk, which one thread holds,
//   and set_owner takes the OwnedChunk, which only the start and the owner
//   check of the owner heap give.  So only the thread that starts a chunk or
//   the owner heap of the chunk writes its entry.
//
// The thread that reserves a Window owns the reservations: the init of the
// root, or a test.  The door issues each call through the page source of
// foundation/os/PageSource.h.  This header is in the layer F0_doors of
// utils/rule-table.txt, and src/foundation/alloc/Window.cpp holds the
// bodies.

#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/RecordTable.h>
#include <foundation/alloc/Records.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Text.h>
#include <foundation/os/Errno.h>
#include <foundation/os/PageSource.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The extents of a window of 1 TiB, the largest window of the ladder.
inline constexpr std::size_t kMostExtents = (std::size_t{1} << 40) >> kExtentShift;

// The words of the map of the committed extents of a window: one bit for
// each extent of a window of 1 TiB.
inline constexpr std::size_t kExtentMapWords = kMostExtents / 64;

// The number of an extent of a window, below kMostExtents.
using ExtentIndex = ::foundation::core::Index<kMostExtents>;

// The reason that the window door gives no room (the full window).
enum class WindowFull : std::uint8_t {
    // The page source refused each size of the ladder: the process has no
    // free range of address space for the smallest window and its region.
    no_address_space,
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

private:
    friend struct detail::WindowRecordDoor;

    ::foundation::core::FixedText<kWindowDiagnosticBytes> text_{};
};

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
//   claim_chunk              moves the claim index, one word
//   commit_extent_of         gives pages read and write access
//   start_chunk              gives pages read and write access, builds the
//                            record of one chunk, and writes one entry of
//                            the chunk map.  It moves and ends nothing, so a
//                            read of the map can see a different entry and
//                            never ended memory
//   start_slab               gives pages read and write access and builds
//                            the record of one unit
//   set_owner                writes the owner of one built record and one
//                            entry of the chunk map
// No member decommits, grows, moves or unmaps a page.
class[[= ::foundation::core::owns_its_storage{}]] ChunkSource final : private detail::OwnedChunkMint,
                                                                      private detail::BuiltUnitsMint {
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
    // ClaimedChunk for its start, or none when each chunk of the window has a
    // claim (the chunk source).  Complexity: O(1) compare-and-swap steps for
    // each thread that claims at the same time.
    [[nodiscard]] ::foundation::core::Option<ClaimedChunk> claim_chunk() noexcept;

    // The count of the chunks below the claim index: each chunk that a claim
    // took is below it, with the guard chunks between them.  One acquire
    // load.
    [[nodiscard]] ::foundation::core::ElementCount claimed_chunks() const noexcept {
        return ::foundation::core::ElementCount{std::size_t{next_chunk_.load_acquire()}};
    }

    // True when the extent of the chunk is committed.  One acquire load.
    [[nodiscard]] bool is_extent_committed(ChunkIndex chunk) const noexcept;

    // Commits the extent of the chunk, less its guard chunk, when it is not
    // committed (the commits).  The chunk is not a guard chunk.  The error is
    // the refusal of the kernel, such as enomem under strict overcommit.
    [[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
    commit_extent_of(ChunkIndex chunk) noexcept;

    // Takes the claim of a chunk and builds the record of the chunk in zero
    // bytes, after the commit of its step.  Then it writes the owner and the
    // state owned into the record, writes the owner into the entry of the
    // chunk in the map, and gives the OwnedChunk (the commits).  The owner
    // names a heap.  The claim is linear and the door ends it, so each chunk
    // has one start, also on a refused commit.  The error is the refusal of a
    // commit, such as enomem under strict overcommit.  Complexity: one record
    // and one mprotect for each step that the commit adds.
    [[nodiscard]] ::foundation::core::Result<OwnedChunk, ::foundation::os::Errno>
    start_chunk(ClaimedChunk claimed, ChunkOwner owner) noexcept;

    // Builds the record of a unit of an owned chunk in zero bytes, after the
    // commit of its step, sets the bit of the unit in the built units of the
    // record of the chunk, and gives its Built (the voucher of
    // foundation/alloc/Metadata.h).  The owner heap of the chunk calls it
    // one time for a unit, at the start of its slab: a unit whose bit is set
    // already ends the process.  The error is the refusal of the commit.
    // Complexity: one record and one mprotect for each step that the commit
    // adds.
    [[nodiscard]] ::foundation::core::Result<SlabBuilt, ::foundation::os::Errno> start_slab(OwnedChunk chunk,
                                                                                            UnitIndex unit) noexcept;

    // Gives an owned chunk to another heap: writes the owner into the record
    // of the chunk and into its entry in the map (the writers of an entry).
    // The owner names a heap.  Only the owner heap of the chunk holds its
    // OwnedChunk, so only that heap calls it, on its own thread.  One life of
    // a chunk is one owner, so the OwnedChunk ends the life of the giver, the
    // generation of the record steps, and a life of the taker starts (the
    // chunk states of foundation/alloc/Metadata.h).  Complexity: O(1), two
    // compare-and-swaps of the state word, one plain store into the record
    // and one release store into the map.
    void set_owner(OwnedChunk chunk, ChunkOwner owner) noexcept;

private:
    Window window_;
    // One bit for each extent of a window of 1 TiB.
    ::foundation::core::FixedArray<::foundation::core::Atomic<std::uint64_t>, kExtentMapWords> committed_extents_{};
    // The chunk records and the slab records of the region of the window.
    RecordTable<ChunkMeta, ChunkRecordTag> const chunk_records_;
    RecordTable<SlabMeta, SlabRecordTag> const slab_records_;
    // The index of the first chunk that no claim took.
    ::foundation::core::Atomic<std::uint32_t> next_chunk_{0};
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

// Writes the record of the host window into the host slot of the table.  The
// record is not empty.  Only the init of the root calls it, one time, before
// it gives a block of the window.
void publish_host_window(WindowRecord record, WindowTable& table) noexcept;

// Writes the record of the window of a device into the first empty slot after
// the host slot, and gives that slot.  When each of the kWindowSlots - 1
// slots of a device holds a record, the door writes nothing and gives
// table_full.  The record is not empty.  Only the init of the window of a
// device calls it, one time for each device, and the caller holds the table
// alone.  Complexity: O(kWindowSlots).
[[nodiscard]] ::foundation::core::Result<WindowSlot, WindowTableError>
publish_device_window(WindowRecord record, WindowTable& table) noexcept;

}  // namespace foundation::alloc
