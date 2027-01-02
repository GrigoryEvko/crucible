#pragma once

// The large blocks of the heap door: the blocks of more than 128 KiB and at most 1 GiB, from spaces of 1 TiB of
// address space (the space of foundation/alloc/LargeSpace.h).
//
//   LargeBlocks             the spaces of the process, whose address space the first large take reserves
//     blocks.take(bytes)    the address of a block whose bytes can be old, or the address 0 when the
//                           spaces do not serve the bytes (the spaces)
//     blocks.take_zeroed(bytes)
//                           the same with a zero in each byte
//     blocks.try_give(first, bytes)
//                           frees the block, or gives false for an address outside of the spaces
//     blocks.run_to_give(first, bytes), blocks.give(run)
//                           the two parts of try_give: the run of the block, or the empty run for an address
//                           outside of the spaces, and the block back to its space
//     blocks.run_of_address(first)
//                           the run of the live block that starts at the address, or the empty run
//     blocks.keep(run), blocks.take_kept(run), blocks.take_kept_zeroed(run, bytes)
//                           a block that a thread keeps for its next take, and its address at that take (the kept
//                           block of foundation/alloc/AmbientBlock.h)
//     blocks.try_give_address(first), blocks.holds(first)
//                           the same for a caller that knows only the address: false when no block starts there.
//                           And true for an address inside of the spaces
//     blocks.move_free_pages(target, place)
//                           moves the pages of free granules into a chunk with no page (the frames for a chunk)
//     blocks.purge_old(writer), blocks.flip(writer)
//                           one bounded step of the purge, and the end of its period
//     blocks.census(), blocks.is_open()
//                           the facts of the spaces, for a test
//   process_large_blocks    the one of the process
//   refuse_block_release_(first, bytes)
//                           ends the process for a release of an address or of a count that names no block
//
// Spaces
//   Each memory node has kSpacesOfNode spaces.  A take asks for the turn of the first one.  When a different thread has
//   that turn for the whole patience of the take, the take asks the next space.  So a thread that lost its CPU in a turn
//   stops no take, and one thread alone always uses the first space.  With no hole for the block, the take looks into
//   the other spaces of its node that had a block.  Then it looks into the ones of the other nodes, for a hole whose
//   frames cover at least half of the block, or for such a free end that a growth makes long enough.  So a thread that
//   the kernel moves to another node uses the memory that it freed, and the process holds it one time.  The purge takes
//   these frames back when nobody uses them, and later blocks stand in their own node again.
//   At last the block stands past the last block of its space, and when that space is full, past the last one of the
//   next space.
//   A take gives no block, and the address 0, for more than 1 GiB, on a node past the ones with spaces, in a program that
//   fills each space of its node, and when the kernel refuses the memory.  A process that starts with a limit of its
//   address space gets no reservation.  With vm.overcommit_memory=2, it gets the reservation, whose closed bytes count as
//   no commit, and the kernel can refuse to open a piece of it.  The caller then asks the slabs and the span source
//   (foundation/alloc/AmbientBlock.h).
//
// Address space
//   The first large take reserves the address space of the spaces and of their tables at once, and all of it is closed.
//   The kernel counts no byte of it, and it gives a page frame at the first write to a page.
//   A growth of a space opens the granules and binds them to the node.  It opens at least kPieceGranules of them, and at
//   least a part of 1 / kGrowthShare of the space, so the count of the mappings stays small.  Two pieces beside each
//   other have two forms of the same memory policy.  So the kernel keeps them apart, and threads that write into
//   different pieces change the lock words of different mappings at their page faults.
//   A growth also gives some of the next records a frame, so no later take waits for the page of its record.
//
// Locked memory
//   A program can lock its memory with mlockall, and the kernel then gives each page that the process can write a frame.
//   Such a program thus gets frames for the open granules and for their records alone.
//
// Refusals
//   The kernel can have no frame for a page at its first write, as for each block of the C library, and it then ends a
//   process.
//
// Purge
//   A free block keeps its page frames, so the next block at its place meets no page fault.  The purge gives back the
//   frames of each granule that was free at two passes (the purge of foundation/alloc/LargeSpace.h).  The periods last
//   kHostChunkDecay each, so the frames of a free block go back after at most two of them.  The purger of the free slabs
//   and spans does it too.  One step gives back at most kLargePurgeGranules granules with one call of the kernel.
//   Each granule counts as held memory from the take that can write it to the call that gives its frame back
//   (foundation/alloc/HeldMemory.h).  A take of granules that count already looks at the limit of the helper, because a
//   child of a fork has no helper and can live from the free granules of its parent.
//
// Frames for a chunk
//   A program can free its large blocks and then take many small ones.  The purge returns the frames of the free granules
//   after some seconds, and until then the process would hold them beside the new frames of the small blocks.  So a chunk
//   of the small blocks that has no page asks for the pages of 2 MiB of free granules first.  One call of the kernel
//   moves them, and it copies no byte.  The chunk then needs no page fault, so the small blocks also get their memory
//   faster than from the kernel.
//   The take of the small block asks only the spaces of its node, and it waits for no turn there.  A space answers only
//   while more than half of it is free (the frames for a chunk of foundation/alloc/LargeSpace.h).  With no free place of
//   2 MiB, the chunk gets its pages from the kernel as before.
//   No other thread reaches the two ranges during the call.  The granules are a live block of the calling thread, so no
//   take, no join and no step of the purge uses them, and the chunk has no slab yet.  The kernel does the move under its
//   lock of the address space, so a fork sees it whole or not at all.  In a child of a fork before the granules come back,
//   they stay a block that nobody gives.
//   The next large block on these granules meets the page faults that the chunk did not have, so a move adds no page fault
//   to a program but the one of its mark (foundation/os/PlaceMark.h).
//   Each move can add two mappings to the process, so a process makes at most kMostPageMoves of them.  A refusal ends them
//   for the process, and the chunk then gets its pages by page faults.  The door of the move refuses each one under a limit
//   of the address space and with vm.overcommit_memory=2, because the kernel could end the map of the chunk there and give
//   no new one (Reservation::move_pages_from).
//
// Fork
//   A child has the spaces and their blocks.  A space whose turn a thread of the parent had at the fork serves no take of
//   the child (the fork of foundation/alloc/LargeSpace.h).  When each space of a node is so, the caller asks the slabs
//   and the span source.  A child of a fork in the middle of the reservation makes one of its own.
//
// The spaces live for the process, so their reservation never ends.  This header is in the layer F0_doors of
// utils/rule-table.txt, and src/foundation/alloc/LargeBlocks.cpp holds the bodies.

#include <foundation/Platform.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/LargeSpace.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/alloc/Purge.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Immortal.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/os/CpuNode.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/Poison.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The bytes of the largest block.
inline constexpr std::size_t kMostLargeBytes = std::size_t{1} << 30;

// The spaces of a node, and the nodes with spaces.
inline constexpr std::uint32_t kSpacesOfNode = 4;
inline constexpr std::uint32_t kNodesWithSpaces = 8;
inline constexpr std::uint32_t kSpaceCount = kSpacesOfNode * kNodesWithSpaces;

// The most moves of pages into a chunk in the life of a process (the frames for a chunk).
// Its 4,096 mappings are a sixteenth of the usual limit of a process.
inline constexpr std::uint32_t kMostPageMoves = 2048;

// The most granules that one step of the purge gives back: 32 MiB, as for a step of the spans.
inline constexpr std::uint32_t kLargePurgeGranules = 512;

namespace detail {

[[noreturn]] CRUCIBLE_COLD void refuse_block_release_(AddressWord first, ::foundation::core::ByteCount bytes) noexcept;

}  // namespace detail

// The door of the spaces.  It gives and takes raw addresses, so only the ambient blocks call it
// (foundation/alloc/AmbientBlock.h).
class LargeBlocks final {
public:
    constexpr LargeBlocks() noexcept = default;
    LargeBlocks(LargeBlocks const&) = delete("the blocks of a process have one set of spaces");
    LargeBlocks& operator=(LargeBlocks const&) = delete("the blocks of a process have one set of spaces");

    // Complexity: O(1) for a block at the place of the last one with its count, and else O(n) for n words of the bits.
    // This part stands in place in the functions of the heap door that call it, and the space does the rest.
    [[nodiscard]] CRUCIBLE_INLINE AddressWord take(::foundation::core::ByteCount bytes) noexcept {
        return take_<NoOldRuns>(bytes, NoOldRuns{});
    }

    // Complexity: the same take, and one write over the old bytes of the block.
    [[nodiscard, gnu::cold, gnu::noinline]] AddressWord take_zeroed(::foundation::core::ByteCount bytes) noexcept;

    // The bytes are the ones of the take.  An address in the spaces that begins no block, and a count of another block,
    // end the process.  Complexity: O(1), and one more join for each block that came back during the turn of a different
    // thread.
    [[nodiscard]] CRUCIBLE_INLINE bool try_give(AddressWord first, ::foundation::core::ByteCount bytes) noexcept {
        GranuleRun const run = run_to_give(first, bytes);
        if (run.is_empty()) return false;
        give(run);
        return true;
    }
    // The checks of the give above.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE GranuleRun run_to_give(AddressWord first,
                                                         ::foundation::core::ByteCount bytes) const noexcept {
        std::uint64_t const offset = static_cast<std::uint64_t>(first) - first_address_.load_acquire();
        if (offset >= open_bytes_.load_acquire()) return GranuleRun{};
        GranuleRun const run{::foundation::core::wrapping_narrow<std::uint32_t>(offset / kGranuleBytes),
                             granules_of_(bytes)};
        if (offset % kGranuleBytes != 0 || !spaces_[run.first / kSpaceGranules].holds_block(run)) [[unlikely]]
            refuse_give_(first, bytes);
        return run;
    }
    // The block back to its space.  Complexity: that of try_give.
    CRUCIBLE_INLINE void give(GranuleRun run) noexcept {
        // The next owner can have the bytes right after the give, so the poison comes before it.
        poison_run_(run);
        spaces_[run.first / kSpaceGranules].give_whole(run, own_mark_());
    }
    // The granules that hold the bytes of a block.
    [[nodiscard]] CRUCIBLE_INLINE static std::uint32_t granules_of(::foundation::core::ByteCount bytes) noexcept {
        return granules_of_(bytes);
    }
    // The two steps of a kept block.  Complexity: O(1), one store.
    CRUCIBLE_INLINE void keep(GranuleRun run) noexcept {
        poison_run_(run);
        spaces_[run.first / kSpaceGranules].keep(run);
    }
    [[nodiscard]] CRUCIBLE_INLINE AddressWord take_kept(GranuleRun run) noexcept {
        spaces_[run.first / kSpaceGranules].take_kept(run);
        return address_of_(run);
    }
    // The same with a zero in each byte.  Complexity: one write over the bytes.
    [[nodiscard, gnu::cold, gnu::noinline]] AddressWord take_kept_zeroed(GranuleRun run,
                                                                         ::foundation::core::ByteCount bytes) noexcept;

    // The record of the block has the count, so this give asks for none.  Complexity: one load more than the give above.
    [[nodiscard]] bool try_give_address(AddressWord first) noexcept;
    [[nodiscard]] GranuleRun run_of_address(AddressWord first) const noexcept;
    [[nodiscard]] bool holds(AddressWord first) const noexcept {
        return static_cast<std::uint64_t>(first) - first_address_.load_acquire() < open_bytes_.load_acquire();
    }

    // False when no such move can come: no large block was there yet, or the process made its last move.  Complexity: two
    // loads.
    [[nodiscard]] CRUCIBLE_INLINE bool can_move_pages() const noexcept {
        return is_open() && page_moves_.load_acquire() < kMostPageMoves;
    }
    // Moves the pages of free granules into the place, which is a whole count of granules at a whole count of itself, and
    // whose bytes nobody needs.  True when each page of the place has a frame then (the frames for a chunk).  Complexity:
    // O(1), the search of a space and one call of the kernel.
    [[nodiscard, gnu::cold, gnu::noinline]] bool
    move_free_pages(::foundation::os::Reservation& target, ::foundation::os::CommittedRange const& place) noexcept;

    // Its progress is carried when an old granule can be left, and else flipped: the caller can end the period.  The
    // writer proves the one purger of the spaces.  Complexity: linear in the runs that the step passes over, and one
    // call of the kernel.
    template <class Owner>
    [[nodiscard]] PurgeStep purge_old(SpanPurgeWriter<Owner> const& /*writer*/) noexcept {
        return purge_old_();
    }
    template <class Owner>
    void flip(SpanPurgeWriter<Owner> const& /*writer*/) noexcept {
        flip_();
    }

    [[nodiscard]] bool is_open() const noexcept { return state_.load_acquire() == kOpen; }
    // The sums of the spaces.  No other thread uses them during the call.
    [[nodiscard]] LargeSpace::Census census() const noexcept;

private:
    // The testing door that closes the spaces, that starts the reservation and that stops a purge step
    // (foundation/heap/RootTesting.h).
    friend class detail::RootTestingDoor;

    // The states of the reservation.  Each other word is the mark of the process whose thread makes it.
    static constexpr std::uint64_t kClosed = 0;
    static constexpr std::uint64_t kOpen = 1;
    static constexpr std::uint64_t kRefused = 2;
    [[nodiscard]] static constexpr std::uint64_t mark_of_(::foundation::os::ForkEpoch epoch) noexcept {
        return epoch.raw() << 2U | 3U;
    }

    // The fewest granules of a growth: 32 MiB (the address space).
    static constexpr std::uint32_t kPieceGranules = 512;
    static constexpr std::uint32_t kGrowthShare = 256;
    // The granules whose records and bits open at one time.  Their bytes are a whole count of the pages of each host.
    static constexpr std::uint32_t kTableGranules = ::foundation::core::min(std::uint32_t{1} << 19, kSpaceGranules);
    static constexpr std::uint64_t kRecordsOfPart = std::uint64_t{kTableGranules} * sizeof(GranuleRecord);
    static constexpr std::uint64_t kBitsOfPart = kTableGranules / kGranulesOfWord * sizeof(GranuleBits);
    // The looks at the turn of one space before a take asks the next one.
    static constexpr std::uint32_t kPatience = 100;

    // The reservation: the granules of each space, and then the table of each space.  The middle of a table lies in one of
    // its pages (table_page_), behind the bits of the first 256 MiB.  So a page of 4 KiB also holds the records of the
    // first 12 MiB, and a small program has one page of the table.
    static constexpr std::uint64_t kMostHostPageBytes = std::uint64_t{64} << 10;
    static constexpr std::uint32_t kFirstBitBytes = 1024;
    static constexpr std::uint64_t kBitBytes = kSpaceGranules / kGranulesOfWord * sizeof(GranuleBits);
    static constexpr std::uint64_t kTableBytes =
        kBitBytes + std::uint64_t{kSpaceGranules} * sizeof(GranuleRecord) + kMostHostPageBytes;
    static constexpr std::uint64_t kTablesOffset = std::uint64_t{kSpaceCount} * kSpaceGranules * kGranuleBytes;
    static constexpr std::uint64_t kReservedBytes = kTablesOffset + kSpaceCount * kTableBytes;
    [[nodiscard]] static constexpr std::uint64_t table_page_(std::uint32_t index) noexcept {
        return kTablesOffset + index * kTableBytes + kBitBytes;
    }

    // A place of a space.  A take that finds none gives the place with no granule.
    struct Found final {
        std::uint32_t space = 0;
        FreePlace place{};
    };

    [[nodiscard]] CRUCIBLE_INLINE static std::uint32_t granules_of_(::foundation::core::ByteCount bytes) noexcept {
        return ::foundation::core::wrapping_narrow<std::uint32_t>((bytes.raw() + (kGranuleBytes - 1)) / kGranuleBytes);
    }
    [[nodiscard]] CRUCIBLE_INLINE static std::uint8_t* bytes_at_(std::uint64_t address) noexcept {
        return __builtin_bit_cast(std::uint8_t*, address);
    }
    [[nodiscard]] CRUCIBLE_INLINE static TurnMark own_mark_() noexcept {
        return mark_of_process(::foundation::os::current_fork_epoch().raw());
    }

    // The old runs come as NoOldRuns or as OldRuns&, so a plain take has no object in memory.
    template <class Old>
    [[nodiscard]] CRUCIBLE_INLINE AddressWord take_(::foundation::core::ByteCount bytes, Old old) noexcept {
        if (bytes.raw() - 1 >= kMostLargeBytes) [[unlikely]]
            return AddressWord{0};
        if (!is_open()) [[unlikely]] {
            if (!open_range_()) return AddressWord{0};
        }
        std::uint32_t const node =
            ::foundation::os::read_cpu_node(::foundation::os::CpuNodeWay{node_way_.load_acquire()});
        if (node >= kNodesWithSpaces) [[unlikely]]
            return AddressWord{0};
        return take_on_<Old>(node, granules_of_(bytes), old);
    }
    // A block for a thread on the node.
    template <class Old>
    [[nodiscard]] CRUCIBLE_INLINE AddressWord take_on_(std::uint32_t node, std::uint32_t count, Old old) noexcept {
        ShortTake const taken = spaces_[node * kSpacesOfNode].take_short(count, own_mark_());
        if (taken.end != ShortEnd::owned) [[unlikely]]
            return take_other_<Old>(node, count, taken, old);
        old.add_run(GranuleRun{taken.first, count});
        return address_of_(GranuleRun{taken.first, count});
    }
    CRUCIBLE_INLINE void poison_run_(GranuleRun run) const noexcept {
        ::foundation::os::poison_bytes(bytes_at_(first_address_.load_acquire() + run.first * kGranuleBytes),
                                       run.count * kGranuleBytes);
    }
    // The address of a run, whose bytes the owner can write from here on.
    [[nodiscard]] CRUCIBLE_INLINE AddressWord address_of_(GranuleRun run) const noexcept {
        std::uint64_t const address = first_address_.load_acquire() + run.first * kGranuleBytes;
        ::foundation::os::unpoison_bytes(bytes_at_(address), run.count * kGranuleBytes);
        return AddressWord{address};
    }
    // Goes on with a short take of the first space of the node that did not end.  It is one function for each of the two
    // forms, with no copy in the callers.
    template <class Old>
    [[nodiscard, gnu::noinline]] AddressWord take_other_(std::uint32_t node, std::uint32_t count, ShortTake begun,
                                                         Old old) noexcept {
        TurnMark const own = own_mark_();
        Found found{node * kSpacesOfNode, LargeSpace::place_of(begun, count)};
        if (begun.end == ShortEnd::busy) {
            found.space = wait_for_space_(node, own);
            if (found.space == kSpaceCount) return AddressWord{0};
        }
        if (found.place.is_empty()) {
            LargeSpace& space = spaces_[found.space];
            if (begun.end != ShortEnd::missed) {
                space.drain();
                found.place = space.take(count);
            }
            // With no other space, no other hole can serve the block.
            if (found.place.is_empty() && started_.load_acquire() == 1U << found.space)
                found.place = space.take_open(count);
            if (found.place.is_empty()) {
                found = take_elsewhere_(found.space, count, own);
                if (found.place.is_empty()) return AddressWord{0};
            }
        }
        LargeSpace& space = spaces_[found.space];
        NewBlock const block = space.note_frames(static_cast<FreePlace&&>(found.place), old);
        space.end_turn();
        // The note can start the memory helper, so it comes after the turn.
        if (block.fresh != 0)
            process_held_memory.note_mapped(::foundation::core::ByteCount{block.fresh * kGranuleBytes});
        return address_of_(block.run);
    }

    // The turn of a space of the node, whose first space was busy, or kSpaceCount when a fork cut off each turn.
    // Complexity: O(n) for n looks at the turns, until one is free.
    [[nodiscard, gnu::cold, gnu::noinline]] std::uint32_t wait_for_space_(std::uint32_t node, TurnMark own) noexcept;
    // Writes zero over the old granules of a block.
    void clear_old_(AddressWord block, ::foundation::core::ByteCount bytes, OldRuns const& old) const noexcept;

    // A place for a block that the first space has no hole for.  The caller has the turn of that space, and it has the
    // one of the place after this.  For a place with no granule it has no turn.
    [[nodiscard]] Found take_elsewhere_(std::uint32_t first, std::uint32_t count, TurnMark own) noexcept;
    // A place in the space of another node whose frames cover at least half of the block, or no granule (the spaces).  The
    // caller has the turn of the space.
    [[nodiscard]] FreePlace take_warm_(std::uint32_t index, std::uint32_t count) noexcept;
    // Waits for the turn, and gives false when a fork cut it off.  No plain take and no give calls it.
    [[nodiscard]] static bool wait_for_turn_(LargeSpace& space, TurnMark own) noexcept;

    [[nodiscard, gnu::cold, gnu::noinline]] bool open_range_() noexcept;
    // Lets no later take begin.  Each block can still go back.
    void close_() noexcept { state_.store_release(kRefused); }
    // The place past the last block of a space, or no granule for a full space and for a refusal of the kernel.
    [[nodiscard]] FreePlace grow_(std::uint32_t index, std::uint32_t count) noexcept;
    // The steps of a growth.  Each one is false when the kernel refuses, and the caller has the turn of the space.
    [[nodiscard]] bool start_space_(std::uint32_t index) noexcept;
    [[nodiscard]] bool open_more_(std::uint32_t index, std::uint32_t end) noexcept;
    [[nodiscard]] bool open_table_(std::uint32_t index) noexcept;
    [[nodiscard]] bool open_part_(std::uint64_t offset, std::uint64_t bytes) noexcept;
    void fill_ahead_(std::uint32_t index) noexcept;
    // Ends the process for an address that begins no block of the bytes.
    [[noreturn, gnu::cold, gnu::noinline]] void refuse_give_(AddressWord first,
                                                             ::foundation::core::ByteCount bytes) const noexcept;

    // A step of the purge, and its two parts.  hold_step_ puts the due granules of one space into its call, and it gives
    // their count.  return_step_ makes the call and ends it.
    [[nodiscard]] PurgeStep purge_old_() noexcept;
    void flip_() noexcept;
    [[nodiscard]] std::uint32_t hold_step_() noexcept;
    void return_step_(PurgeCensus& census) noexcept;

    alignas(128)::foundation::core::Atomic<std::uint64_t> state_{kClosed};
    // The address of the first granule, and the bytes of the granules, or zero before the reservation.
    ::foundation::core::Atomic<std::uint64_t> first_address_{0U};
    ::foundation::core::Atomic<std::uint64_t> open_bytes_{0U};
    // How the process reads the node of a CPU.
    ::foundation::core::Atomic<std::uint32_t> node_way_{std::uint32_t{0}};
    // The spaces that had a block, one bit for each.
    ::foundation::core::Atomic<std::uint32_t> started_{std::uint32_t{0}};
    // The moves of pages into chunks, and kMostPageMoves more for each refused one (the frames for a chunk).
    ::foundation::core::Atomic<std::uint32_t> page_moves_{std::uint32_t{0}};
    // The space of the pass, and the one of the call.  Only the purger uses them.
    std::uint32_t purge_space_ = 0;
    std::uint32_t call_space_ = 0;
    ::foundation::core::Immortal<::foundation::os::Reservation> reservation_{};
    LargeSpace spaces_[kSpaceCount]{};
};

// The large blocks of the process.
CRUCIBLE_PROCESS_WIDE inline constinit LargeBlocks process_large_blocks{};

}  // namespace foundation::alloc
