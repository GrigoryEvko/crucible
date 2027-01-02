#pragma once

// The large blocks of the heap door: the blocks of more than 2 MiB and at most 1 GiB, from spaces of 1 TiB of
// address space (the space of foundation/alloc/LargeSpace.h).
//
//   LargeBlocks             the spaces of the process, whose address space the first large take reserves
//     blocks.take(bytes)    the address of a block whose bytes can be old, or the address 0 when the
//                           spaces do not serve the bytes (the spaces)
//     blocks.take_zeroed(bytes)
//                           the same with a zero in each byte
//     blocks.try_give(first, bytes)
//                           frees the block, or gives false for an address outside of the spaces
//     blocks.run_of_address(first)
//                           the run of the live block that starts at the address, or the empty run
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
//   Each memory node has kSpacesOfNode spaces, and the node of the first take has the first ones of the reservation.  So a
//   process on one node has no closed map in front of its blocks.
//   A take asks for the turn of the first space of its node.  When a different thread has that turn for the whole patience
//   of the take, the take asks the next space.  So a thread that lost its CPU in a turn stops no take, and one thread
//   alone always uses the first space.  With no hole for the block, the take looks into
//   the other spaces of its node that had a block.  Then it looks into the ones of the other nodes, for a hole whose
//   frames cover at least half of the block, or for such a free end that a growth makes long enough.  So a thread that
//   the kernel moves to another node uses the memory that it freed, and the process holds it one time.  The purge takes
//   these frames back when nobody uses them, and later blocks stand in their own node again.
//   At last the block stands past the last block of its space, and when that space is full, past the last one of the
//   next space.
//   A take gives no block, and the address 0, for less than kFewestGranules granules, for more than 1 GiB, on a node past
//   the ones with spaces, in a program that fills each space of its node, and when the kernel refuses the memory.  The
//   caller then asks the span source (foundation/alloc/AmbientBlock.h).
//   A process with a limit of its address space or of its data gets no spaces at its first large take, and with
//   vm.overcommit_memory=2 no process gets them.  Each open granule counts under such a limit, also a free one with no
//   frame, and only a span gives its bytes back with its map.  A process can also set a limit after its first large block.
//   Its free granules count then, and the kernel can refuse to open more of them.
//
// Address space
//   The first large take reserves the address space of the spaces at once, and all of it is closed.  The kernel counts no
//   byte of it, and it gives a page frame at the first write to a page.
//   The first granules of a space hold its table.  The first growth opens the whole table with the first piece, in one call
//   and as one mapping.  One page of the table holds the first 50 records and the words of the first 312 MiB of the space,
//   and no other page of it gets a frame before its first write.
//   A growth of a space opens the granules and binds them to the node.  It opens at least kPieceGranules of them, and at
//   least a part of 1 / kGrowthShare of the space, so the count of the mappings stays small.  Two pieces beside each
//   other have the two forms of the policy of their node (NodePolicyForm of foundation/os/PageSource.h).  So the kernel
//   keeps them apart, and threads that write into different pieces change the lock words of different mappings at their
//   page faults.
//   A program that leaves its blocks empty gets rooms (the slots of foundation/alloc/LargeSpace.h).  A growth then opens
//   kRoomsOfGrowth rooms at once.  A room costs 1 KiB of the table and half a KiB of the page tables for its 128 MiB.
//
// Empty blocks
//   One take in more than a hundred asks the kernel for a page of an earlier block (mincore), with no turn.  The answer
//   tells which part of the blocks the program writes, and the places of the later blocks depend on it.  A give asks
//   nothing.  It calls the kernel only for the pages that a slot does not keep.
//   When such a program begins to fill its blocks, the pages of each dying slot move to the end of the space.  One call of
//   the kernel does it with no copy, and it counts as a move (the frames for a chunk).  When two mappings hold the slot, a
//   first move takes the pages before the border, and a second one takes the pages behind it.
//   A zeroed block in a slot can have old bytes in each of its pages.  The kernel takes the pages from the place on that the
//   habit asked about (foundation/alloc/BlockHabit.h), which is faster than a clear of them.  The pages between the written
//   part and that place stay, because a program that writes them each time would take a page fault for each of them.
//
// Locked memory
//   A program can lock its memory with mlockall, and the kernel then gives each page that the process can write a frame.
//   Such a program thus gets frames for the open granules and for their records alone.  Each page of its blocks is there,
//   so the blocks count as full and get no room.  Only a program that has rooms and locks its memory after that pays for
//   the granules of these rooms.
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
//   (foundation/alloc/HeldMemory.h).
//   A step does not wait for a busy space.  The thread with the turn can stand in a call of the kernel for a long time, such
//   as in a growth at the limit of its cgroup, and the next sources of the purge give their memory meanwhile.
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
//   The kernel moves the pages of one mapping.  Granules in two of them keep no frame: the chunk gets its pages by page
//   faults, and these frames go back to the kernel.
//   Each move can add two mappings to the process, so a process makes at most kMostPageMoves of them.  A refusal ends them
//   for the process, and the chunk then gets its pages by page faults.  The door of the move refuses each one under a limit
//   of the address space or of the data and with vm.overcommit_memory=2, because the kernel could end the map of the chunk
//   there and give no new one (Reservation::move_pages_from).  The start of the spaces reads that mode of the host, and each
//   kMovesOfLook-th move reads it again.
//
// Fork
//   A child has the spaces and their blocks.  A space whose turn a thread of the parent had at the fork serves no take of
//   the child (the fork of foundation/alloc/LargeSpace.h).  When each space of a node is so, the caller asks the span
//   source.  A child of a fork in the middle of the reservation makes one of its own.
//   A take that meets the start of another thread waits for its end, and then it comes from the spaces.  The start takes
//   some hundred microseconds, and a span would take as long.  A signal handler can take a block while its own thread makes
//   the reservation, and a wait for the end of that start would have no end.  So each wait ends after kLooksOfStart looks,
//   and the take then asks the span source.  The later takes come from the spaces.  So no stack keeps such a span, and its
//   give unmaps it.
//   A signal handler can also fork between two turns of its thread, and the child goes on there.  Each wait for a turn asks
//   for the mark of its process again in each round, so the child sees that the space is lost.
//   A child can live from the free granules of its parent, and a take of them maps nothing, so it does not look at the
//   limit of the held memory.  The hook of the child marks the question of the first space of each node
//   (let_next_take_look).  The next take on the node then goes to the questions, and it looks at the limit there.  So the
//   other takes have no test for it.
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
#include <foundation/os/Errno.h>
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
inline constexpr std::int32_t kMostPageMoves = 2048;
inline constexpr std::int32_t kMovesOfLook = 64;

// The most granules that one step of the purge gives back: 32 MiB, as for a step of the spans.
inline constexpr std::uint32_t kLargePurgeGranules = 512;

namespace detail {

// The testing door of foundation/heap/LargeTesting.h.
class LargeTestingDoor;

[[noreturn]] CRUCIBLE_COLD void refuse_block_release_(AddressWord first, ::foundation::core::ByteCount bytes) noexcept;

}  // namespace detail

// The door of the spaces.  It gives and takes raw addresses, so only the ambient blocks call it
// (foundation/alloc/AmbientBlock.h).
class alignas(4096) LargeBlocks final {
public:
    constexpr LargeBlocks() noexcept = default;
    LargeBlocks(LargeBlocks const&) = delete("the blocks of a process have one set of spaces");
    LargeBlocks& operator=(LargeBlocks const&) = delete("the blocks of a process have one set of spaces");

    // The block of a take that meets the start of the reservation (the fork), or the address 0 for none.
    using TakeBesideStart = AddressWord (*)(::foundation::core::ByteCount) noexcept;
    [[nodiscard]] static constexpr AddressWord take_none(::foundation::core::ByteCount /*bytes*/) noexcept {
        return AddressWord{0};
    }

    // Complexity: O(1) for a block at the place of the last one with its count, and else O(n) for n words of the bits.
    // This part stands in place in the functions of the heap door that call it, and the space does the rest.
    [[nodiscard]] CRUCIBLE_INLINE AddressWord take(::foundation::core::ByteCount bytes,
                                                   TakeBesideStart beside_start = &LargeBlocks::take_none) noexcept {
        return take_<NoOldRuns>(bytes, NoOldRuns{}, beside_start);
    }

    // Complexity: the same take, and one write over the old bytes of the block.  The block beside a start reads zero too.
    [[nodiscard, gnu::cold, gnu::noinline]] AddressWord
    take_zeroed(::foundation::core::ByteCount bytes, TakeBesideStart beside_start = &LargeBlocks::take_none) noexcept;

    // The bytes are the ones of the take.  An address in the spaces that begins no block, and a count of another block,
    // end the process.  Complexity: O(1), and one more join for each block that came back during the turn of a different
    // thread.
    [[nodiscard]] CRUCIBLE_INLINE bool try_give(AddressWord first, ::foundation::core::ByteCount bytes) noexcept {
        std::uint64_t const offset = static_cast<std::uint64_t>(first) - first_address_();
        if (offset >= kReservedBytes) return false;
        if (offset % kGranuleBytes != 0) [[unlikely]]
            refuse_give_(first, bytes);
        GranuleRun const run{::foundation::core::wrapping_narrow<std::uint32_t>(offset / kGranuleBytes),
                             granules_of_(bytes)};
        give_(spaces_[run.first / kSpaceGranules], run, own_mark_(), first, bytes);
        return true;
    }

    // The record of the block has the count, so this give asks for none.  Complexity: one load more than the give above.
    [[nodiscard]] bool try_give_address(AddressWord first) noexcept;
    [[nodiscard]] GranuleRun run_of_address(AddressWord first) const noexcept;
    [[nodiscard]] bool holds(AddressWord first) const noexcept {
        return static_cast<std::uint64_t>(first) - first_address_() < kReservedBytes;
    }

    // False when no such move can come: no large block was there yet, or the process made its last move.  Complexity: one
    // load.
    [[nodiscard]] CRUCIBLE_INLINE bool can_move_pages() const noexcept { return moves_left_.load_acquire() > 0; }
    // Moves the pages of free granules into the place, which is a whole count of granules at a whole count of itself, and
    // whose bytes nobody needs.  True when each page of the place has a frame then (the frames for a chunk).  Complexity:
    // O(1), the search of a space and one call of the kernel.
    [[nodiscard, gnu::cold, gnu::noinline]] bool
    move_free_pages(::foundation::os::Reservation& target, ::foundation::os::CommittedRange const& place) noexcept;

    // Lets the next take on each node look at the limit of the held memory, also when it takes only free granules with
    // frames (the fork).  The hook of a child calls it, while the child has one thread.  Complexity: O(1).
    void let_next_take_look() noexcept;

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
    friend class detail::LargeTestingDoor;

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
    static constexpr std::uint32_t kRoomsOfGrowth = 16;
    // The looks at the turn of one space before a take asks the next one.
    static constexpr std::uint32_t kPatience = 100;

    // The table of a space: its words, which end in the middle of the table, and then its records.  Each block has more than
    // kFewestGranules granules, and a hole can lie on each side of it.  The middle lies in a page, behind the words of the
    // first 312 MiB, which are the table and 272 MiB of blocks.  So a page of 4 KiB also holds the first 50 records, and a
    // small program has one page of the table.
    static constexpr std::uint64_t kFirstWordBytes = 2496;
    static constexpr std::uint64_t kMiddleBytes =
        kSpaceGranules / kGranulesOfWord * sizeof(GranuleWord) + kFirstWordBytes;
    static constexpr std::uint64_t kRecordBytes =
        std::uint64_t{2 * (kSpaceGranules / kFewestGranules)} * sizeof(RunRecord);
    static constexpr std::uint64_t kUnitBytes = kFewestGranules * kGranuleBytes;
    static constexpr std::uint32_t kTableGranules = ::foundation::core::wrapping_narrow<std::uint32_t>(
        (kMiddleBytes + kRecordBytes + (kUnitBytes - 1)) / kUnitBytes * kFewestGranules);
    static constexpr std::uint64_t kReservedBytes = std::uint64_t{kSpaceCount} * kSpaceGranules * kGranuleBytes;

    // No block has an offset from this address, so it stands for the reservation before it is there.
    static constexpr std::uint64_t kNoReservation = std::uint64_t{1} << 63;

    // The address of the first granule, or kNoReservation.
    [[nodiscard]] CRUCIBLE_INLINE std::uint64_t first_address_() const noexcept {
        return first_word_.load_acquire() ^ kNoReservation;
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

    // The give of a run of the space.  It is one function that the caller goes on into, so the caller saves no register.
    [[gnu::noinline]] void give_(LargeSpace& space, GranuleRun run, TurnMark own, AddressWord first,
                                 ::foundation::core::ByteCount bytes) noexcept {
        // The next owner can have the bytes right after the give, so the poison comes before it.
        ::foundation::os::poison_bytes(bytes_at_(static_cast<std::uint64_t>(first)), run.count * kGranuleBytes);
        LiveBlock const block = space.find_live(run);
        if (block.is_none()) [[unlikely]]
            refuse_give_(first, bytes);
        if (space.count_give(block)) [[unlikely]]
            look_at_block_(space, run);
        space.give_live(block, own);
    }

    // The fewest bytes of a block (LargeSpace::kFewestGranules).
    static constexpr std::size_t kFewestLargeBytes = (kFewestGranules - 1) * kGranuleBytes + 1;

    // The old runs come as NoOldRuns or as OldRuns&, so a plain take has no object in memory.
    template <class Old>
    [[nodiscard]] CRUCIBLE_INLINE AddressWord take_(::foundation::core::ByteCount bytes, Old old,
                                                    TakeBesideStart beside_start) noexcept {
        if (bytes.raw() - kFewestLargeBytes > kMostLargeBytes - kFewestLargeBytes) [[unlikely]]
            return AddressWord{0};
        if (!is_open()) [[unlikely]] {
            RangeAnswer const answer = open_range_();
            if (answer != RangeAnswer::open)
                return answer == RangeAnswer::beside_start ? beside_start(bytes) : AddressWord{0};
        }
        std::uint32_t const node =
            ::foundation::os::read_cpu_node(::foundation::os::CpuNodeWay{node_way_.load_acquire()});
        if (node >= kNodesWithSpaces) [[unlikely]]
            return AddressWord{0};
        return take_on_<Old>(group_of_(node), granules_of_(bytes), old);
    }
    // The spaces of a node, and the node of such a group of spaces.
    [[nodiscard]] CRUCIBLE_INLINE std::uint32_t group_of_(std::uint32_t node) const noexcept {
        return node ^ first_node_.load_acquire();
    }
    // A block for a thread on the node of the group.
    template <class Old>
    [[nodiscard]] CRUCIBLE_INLINE AddressWord take_on_(std::uint32_t group, std::uint32_t count, Old old) noexcept {
        if (spaces_[group * kSpacesOfNode].has_question(count)) [[unlikely]]
            ask_before_take_(spaces_[group * kSpacesOfNode], count);
        ShortTake const taken = spaces_[group * kSpacesOfNode].take_short(count, own_mark_());
        if (taken.end != ShortEnd::owned) [[unlikely]]
            return take_other_<Old>(group, count, taken, old);
        old.add_run(GranuleRun{taken.first, count});
        return address_of_(GranuleRun{taken.first, count});
    }
    // The address of a run, whose bytes the owner can write from here on.
    [[nodiscard]] CRUCIBLE_INLINE AddressWord address_of_(GranuleRun run) const noexcept {
        std::uint64_t const address = first_address_() + run.first * kGranuleBytes;
        ::foundation::os::unpoison_bytes(bytes_at_(address), run.count * kGranuleBytes);
        return AddressWord{address};
    }
    // Goes on with a short take of the first space of the node that did not end.  It is one function for each of the two
    // forms, with no copy in the callers.
    template <class Old>
    [[nodiscard, gnu::noinline]] AddressWord take_other_(std::uint32_t group, std::uint32_t count, ShortTake begun,
                                                         Old old) noexcept {
        std::uint32_t const first = group * kSpacesOfNode;
        Found found{first, spaces_[first].place_of(begun)};
        if (begun.end == ShortEnd::busy) {
            found.space = wait_for_space_(group);
            if (found.space == kSpaceCount) return AddressWord{0};
        }
        if (found.place.is_empty()) {
            LargeSpace& space = spaces_[found.space];
            if (begun.end != ShortEnd::missed || space.has_full_slots()) {
                space.drain();
                found.place = space.take(count);
            }
            // With no other space, no other hole can serve the block.
            if (found.place.is_empty() && started_.load_acquire() == 1U << found.space)
                found.place = space.take_open(count);
            if (found.place.is_empty()) {
                found = take_elsewhere_(found.space, count, own_mark_());
                if (found.place.is_empty()) return AddressWord{0};
            }
        }
        LargeSpace& space = spaces_[found.space];
        NewBlock const block = space.note_frames(static_cast<FreePlace&&>(found.place), old);
        space.end_turn();
        // The first space asked before the take.  Another space asks here, and its next take follows the answer.
        if (found.space != first && space.has_question(count)) [[unlikely]]
            ask_before_take_(space, count);
        // The next take asks about this block.  Each of its granules had no frame before, so its frames are its own.
        if (block.fresh == count && !space.habit(count).is_known()) [[unlikely]]
            static_cast<void>(space.swap_sample(block.run));
        // Each of the two can start the memory helper, so they come after the turn.  The start for a large map reads the
        // held bytes, so the note comes first.
        if (block.fresh != 0) {
            ::foundation::core::ByteCount const fresh_bytes{block.fresh * kGranuleBytes};
            process_held_memory.note_mapped(fresh_bytes);
            if (process_held_memory.has_start_for_map(fresh_bytes)) [[unlikely]]
                process_held_memory.look_at_large_map();
        }
        return address_of_(block.run);
    }

    // The first space from the given one on that had a block, or kSpaceCount.  The other spaces can have no page, so the
    // purge does not read them.  Complexity: one load.
    [[nodiscard]] std::uint32_t next_started_(std::uint32_t from) const noexcept;
    // The turn of a space of the group, whose first space was busy, or kSpaceCount when a fork cut off each turn.
    // Complexity: O(n) for n looks at the turns, until one is free.
    [[nodiscard, gnu::cold, gnu::noinline]] std::uint32_t wait_for_space_(std::uint32_t group) noexcept;
    // Gives the frames of a block in a slot that its program does not write back to the kernel, and writes zero over the ones
    // before.  False when the kernel refuses, such as for locked memory, and the block is as before then.
    [[nodiscard]] bool clear_slot_(AddressWord block, ::foundation::core::ByteCount bytes, std::uint32_t written,
                                   OldRuns const& old) noexcept;
    // Writes zero over the old granules of a block.
    void clear_old_(AddressWord block, ::foundation::core::ByteCount bytes, OldRuns const& old) const noexcept;

    // A place for a block that the first space has no hole for.  The caller has the turn of that space, and it has the
    // one of the place after this.  For a place with no granule it has no turn.
    [[nodiscard]] Found take_elsewhere_(std::uint32_t first, std::uint32_t count, TurnMark own) noexcept;
    // A place in the space of another node whose frames cover at least half of the block, or no granule (the spaces).  The
    // caller has the turn of the space.
    [[nodiscard]] FreePlace take_warm_(std::uint32_t index, std::uint32_t count) noexcept;
    // Waits for the turn, and gives false when a fork cut it off.  No plain take and no give calls it.
    [[nodiscard]] static bool wait_for_turn_(LargeSpace& space) noexcept;
    // The turn for a step of the purge, or false when it stays busy for some tens of microseconds and when a fork cut it
    // off.
    [[nodiscard]] static bool take_turn_soon_(LargeSpace& space) noexcept;

    // What a take finds that wants the range open: an open one, a refused one, or the start of it in the middle.
    enum class RangeAnswer : std::uint8_t {
        open,
        refused,
        beside_start,
    };
    [[nodiscard, gnu::cold, gnu::noinline]] RangeAnswer open_range_() noexcept;
    // The state after the start of another thread with the mark, or the mark after the last look (the fork).
    [[nodiscard]] std::uint64_t wait_for_start_(std::uint64_t mark) const noexcept;
    // Asks the kernel which part of an earlier block its program wrote, for a thread that takes a block (the slots).
    [[gnu::cold, gnu::noinline]] void ask_habit_(LargeSpace& space, GranuleRun run) noexcept;
    // The look at a block before its give.  It keeps the block for a due question of the next take, and it returns the frames
    // that the slot of the block does not keep.
    [[gnu::noinline]] void look_at_block_(LargeSpace& space, GranuleRun run) noexcept {
        if (space.leaves_its_slot(run)) [[unlikely]]
            take_frames_behind_(space, run);
        GranuleRun const due = space.frames_to_drop(run);
        // A slot that gives its own frames away answers no question, and a kept block gives nothing away before its answer.
        bool const gives_all = !due.is_empty() && due.first == run.first;
        bool const is_kept = !gives_all && space.is_question_due(run.count) && space.tells_its_own_frames(run);
        if (is_kept) space.keep_sample(run);
        bool const is_dropped = !is_kept && !due.is_empty() && drop_frames_(space, run, due);
        space.start_slot(run, is_dropped ? due : GranuleRun{run.first, 0});
    }
    // Gives a dying block the frames that its slot keeps behind it.  With a busy turn, they stay in the room of the slot.
    [[gnu::cold, gnu::noinline]] void take_frames_behind_(LargeSpace& space, GranuleRun run) noexcept;
    // Moves the frames at the start of a slot to the exact places, and gives the other due ones back to the kernel.  False
    // when the kernel refuses that, such as for locked memory.
    [[nodiscard, gnu::cold, gnu::noinline]] bool drop_frames_(LargeSpace& space, GranuleRun run,
                                                              GranuleRun due) noexcept;
    // Moves the pages of the first granules that have one to a new hole behind the last block, and gives the count of these
    // granules, or zero when nothing moved.
    [[nodiscard]] std::uint32_t move_to_end_(LargeSpace& space, GranuleRun due) noexcept;
    // Moves a first part of the framed granules there, and gives the count of it, or zero when nothing moved.  A move takes
    // the pages of one mapping.  Some slots lie in two of them, such as over the end of a piece of the space or over the end
    // of an earlier move, and the part then ends at the border.  Complexity: O(log n) questions for the border.
    [[nodiscard]] std::uint32_t move_part_(LargeSpace& space, GranuleRun framed) noexcept;
    // Moves the pages of one run of the reservation to another one, whose owner is this thread too.
    [[nodiscard]] bool move_pages_(GranuleRun from, GranuleRun to) noexcept;
    // Takes a move from the ones that are left, and all of them for a refusal, which a limit of the process gives.  A move of
    // granules in two mappings tells only of these granules, so it takes none.
    void
    count_move_(::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno> const& moved) noexcept;
    // The mode of the host for the next move, which some moves read again.
    [[nodiscard]] ::foundation::os::HostCommit look_at_host_() const noexcept;
    // Asks about the kept block, and while the habit is unknown, about the last block of the octave.  That block can be free
    // by now, and its pages still tell what the program wrote.  It looks at the limit of the held memory first (the fork), and
    // it has no turn.
    [[gnu::cold, gnu::noinline]] void ask_before_take_(LargeSpace& space, std::uint32_t count) noexcept;
    // Lets no later take begin.  Each block can still go back.
    void close_() noexcept { state_.store_release(kRefused); }
    // The place past the last block of a space, or no granule for a full space and for a refusal of the kernel.
    [[nodiscard]] FreePlace grow_(std::uint32_t index, std::uint32_t count) noexcept;
    // The first growth of a space, for a block of the count, and each later one, up to the end of a block.  Each one is
    // false when the kernel refuses, and the caller has the turn of the space.
    [[nodiscard]] bool start_space_(std::uint32_t index, std::uint32_t count) noexcept;
    [[nodiscard]] bool open_more_(std::uint32_t index, std::uint32_t end) noexcept;
    // Binds the closed granules of a space to its node and opens them.
    [[nodiscard]] bool open_granules_(std::uint32_t index, std::uint32_t from, std::uint32_t end) noexcept;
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
    // The address of the first granule with the bits of kNoReservation changed, so zero names no reservation.  Each word of
    // this object starts at zero, so the object has no page in the file of the program.
    ::foundation::core::Atomic<std::uint64_t> first_word_{0U};
    // How the process reads the node of a CPU.
    ::foundation::core::Atomic<std::uint32_t> node_way_{std::uint32_t{0}};
    // The node of the first take, which has the first spaces.  So a process on one node has no closed map in front of its
    // blocks.
    ::foundation::core::Atomic<std::uint32_t> first_node_{std::uint32_t{0}};
    // The spaces that had a block, one bit for each.
    ::foundation::core::Atomic<std::uint32_t> started_{std::uint32_t{0}};
    // The moves of pages into chunks that can still come (the frames for a chunk).  It is zero before the reservation, and a
    // refused move takes kMostPageMoves from it.  So it goes below zero when some threads move at one time.
    ::foundation::core::Atomic<std::int32_t> moves_left_{std::int32_t{0}};
    // The space of the pass, and the one of the call.  Only the thread inside of a step of the host purge uses them, and
    // the turn of a step orders two such threads (fixy/os/ChunkPurger.h).
    std::uint32_t purge_space_ = 0;
    std::uint32_t call_space_ = 0;
    ::foundation::core::Immortal<::foundation::os::Reservation> reservation_{};
    LargeSpace spaces_[kSpaceCount]{};
};

// The large blocks of the process.
CRUCIBLE_PROCESS_WIDE inline constinit LargeBlocks process_large_blocks{};

}  // namespace foundation::alloc
