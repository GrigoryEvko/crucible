#pragma once

// A space of the large blocks: its free and its live blocks in granules of 64 KiB, and the turn of one thread at them.
//
//   GranuleRun           some granules that lie beside each other, and no granule with the count 0
//   RunRecord, RunSlot   the record of one block or of one hole, and its number in the table of the space
//   GranuleWord          the bits and the block entries of 64 granules
//   SpaceTable           the place of the records and of the words of a space
//   OldRuns              the granules of a block that can hold bytes of an earlier owner
//   SpaceTurn            the turn of one thread, and the stack of the blocks that came back meanwhile
//     turn.try_take(own), turn.end()
//                        the begin and the end of the turn
//     turn.is_lost(own)  true when a thread of a parent process had the turn at the fork
//   LargeSpace           one space
//     space.take_short(count, own)
//                        the whole take of a block whose place has each frame, with its turn
//     space.take(count)  a hole of the space for a block, or no granule (the places).  This and each other place that no
//                        block used is a FreePlace
//     space.find_top(count), space.take_top(place)
//                        the place past the last block, for a block that no hole takes (TopPlace)
//     space.take_open(count)
//                        the same two steps for a place that needs no call of the kernel, or no granule
//     space.find_end(run)
//                        such a place that gets the pages of the run
//     space.note_frames(place, old)
//                        makes a block of the place, whose owner can write it, and counts the granules with no frame before
//     space.put_back(place)
//                        the place back into the holes, for a thread that does not use it
//     space.holds_block(run)
//                        true when the run is a live block, for the thread that gives it
//     space.find_live(run), space.give_live(block, own)
//                        the live block of a run or none (LiveBlock), and the whole give of it, with its turn
//     space.try_give(run, own)
//                        the two in one call, or false for a run that is no live block
//     space.give(run)    the block back into the holes
//     space.push(run)    the block onto the stack of the turn, for a thread that has no turn
//     space.drain()      gives each block of that stack
//     space.take_framed(count), space.give_unframed(place)
//                        free granules whose frames another part of the allocator gets, and these granules back with no
//                        frame (the frames for a chunk)
//     space.start_pass(), space.step_pass(most), space.end_call(refused)
//                        the parts of the purge (the purge)
//     space.count_give(block), space.tells_its_own_frames(run), space.note_answer(count, answer)
//                        the parts of a question about a block (the slots)
//     space.frames_to_drop(run), space.start_slot(run, dropped)
//                        the frames that a slot does not keep, and the slot of a block with an exact place
//     space.end_rooms()  makes holes of the slots, when the kernel opens no more granules
//
// Records
//   A block and a hole have one record each, in a table beside the space.  So no word of a free block lies in its bytes,
//   and a purge can give all of them back.  The records stand close together, whatever the bytes of the blocks: a space
//   with a thousand blocks has 64 KiB of them.  A record that goes away is the first one that a new run takes, so the
//   table is as long as the most runs of the space at one time.
//   Each record names the two runs beside its own run, so a give joins its hole with them and reads no table by address.
//   The record `bottom` holds the granules before the first block, and the record `end` starts past the last one.  So each
//   run has two neighbors.  The runs from bottom to end cover each granule one time, after each function of the space.
//   The granules of bottom hold the table, and no block has one of them.  Their count is a whole count of
//   kFewestGranules.  So blocks of whole counts of 2 MiB have whole entries of the page tables, which the kernel moves with
//   one step each (the frames for a chunk).
//   A give knows only an address.  Each block has at least kFewestGranules granules, so it holds a granule whose number is
//   a whole count of them.  The first such granule has an entry, which names the record of the block.  No other block can
//   hold the same granule, so the owner of the block alone reads the entry, and it needs no turn.
//   The records grow up from one address, and the words with the entries and the bits of the purge grow down from it.  So
//   the first ones can share a page, and one call opens both.
//
// Places
//   A take looks at the notes first: the places of the last kKeptNotes free blocks.  A block of the same count stands at
//   the same place again, and its bytes can still be in a cache.  A note goes at its first use, also when a different
//   block has a part of the place now.  One word holds a mark of seven bits of the count of each note, so one compare
//   asks all the notes.
//   A note also names the hole that got its block.  The hole can join another one since, or a block can have its first
//   part.  A record that went away names the run that got its granules, until a new run takes the record.  So the take walks
//   from there over the runs, at most kStepsToHole of them, up to the hole that holds the place.
//   Then the take looks at the list of its count.  The lists hold the holes by their counts, eight lists for each power
//   of two, and a hole that changes its list comes first.  The first hole of the own list can be too short, and each hole
//   of a later list is long enough.  The block stands at the start of the hole.
//   A give and a take change the count of a hole more often than a take reads the lists, because most takes find a note.  So
//   the last hole with a new count stays in its earlier list (loose_), and it goes into its own one when another hole
//   changes or a take reads the lists.  Thus some gives beside each other, and the takes behind them, change no list.  One
//   bit for each list names the ones with a hole.  A list that loses its last hole keeps its bit, and the next take that
//   reads the bit clears it.
//   The lists can hide one hole that is long enough: the own list shows only its first hole, and that one can be too
//   short, or have a granule of a call.  So the take also asks the hole that ends at the last block of the space.
//   With no such hole, the block stands past the last one, and it takes the shorter hole that ends there.  Only this take
//   changes the end of the space, and the end only grows (TopPlace).
//   So the places of one thread alone depend only on the order of its takes and gives, on the pages that it wrote, and on
//   the calls of the purge.
//
// Slots
//   A place at the start of a hole is exact: the blocks stand close together.  That is right for a program that writes each
//   page, because it needs the fewest frames.  For a program that writes only the start of a block, it is wrong.  Each new
//   start is a page with no frame, so nearly each take costs a page fault, and the old starts keep their frames.
//   So the space learns for each power of two of the count which part of a block the program writes
//   (foundation/alloc/BlockHabit.h).  While that part is at most three quarters, a free block becomes a slot.  A slot keeps
//   its start, joins no hole, and has a room: free granules behind the block, so that also a longer block fits.  These
//   granules have no frame, so they cost addresses alone.
//   A take gets the slot whose frames fit the written part best (pick_slot_).  With no slot, it takes the exact place of a
//   noted block with the same count, whose frames are still there, and that block becomes a slot at its give.  Else it opens
//   a new room past the last block.  A room of the longest block so far is a power of two, and has at least 128 MiB.  The
//   last quarter of a space has no long rooms, so the exact places do not run out of addresses.
//   A question asks the kernel for one page of an earlier block, and the next take asks it.  The purge can return the pages
//   of a given block, and then no question is about it (forget_samples_).  The frames of earlier blocks in the same slot
//   would look like writes of this one, so the space asks only about a block whose slot had no more than the written part
//   (tells_its_own_frames).  For the same reason, a block with an exact place gives the frames behind its written part back
//   when it becomes a slot (start_slot).
//   A program can change.  When its blocks turn full, the next ones get exact places, and the blocks of the time before
//   die in their slots.  Their frames lie in separate rooms, where the exact places cannot join them.  So such a slot keeps
//   no frame.  The kernel moves its pages to a new hole behind the last block (LargeBlocks::move_to_end_), and the next
//   exact places use them with no page fault.  With no move, the frames go back to the kernel.  The last block of the slot
//   can be a short one, and then it takes the frames behind it first (take_frames_behind).
//   The new hole has the offset of the slot in 2 MiB.  Then the kernel moves a whole table of 2 MiB in one step and not page
//   by page, so a give with such a move of 1 GiB is some ten times shorter.
//   A record of a slot tells its frames: the granules from its start that some block had (list), and the part that the
//   program wrote (written).  So a granule of a slot has no bit.
//   A pass of the purge marks each free slot that had a block.  A slot that is free at the next pass too becomes a hole with
//   its whole room, and its frames go away as the ones of each hole.  A slot with no frame costs addresses alone, so it
//   stays a slot.
//   A short block can live in the slot of a longer one.  The frames behind it serve no other block then.  The second pass
//   that sees the block makes a run of its own (rest) of the granules behind it, and gives their frames back.  Then that run
//   joins the room again, so the slot keeps its length.
//   When the kernel opens no more granules, the rooms end: each free slot becomes a hole, and each later block has an exact
//   place (end_rooms).  A limit that the process sets after its first large block counts the granules of the rooms too, and
//   this gives them back to the blocks.
//
// Starts
//   The first cache of AMD finds the way of a line by a tag that it folds from the bits 12 to 27 of the address (the places
//   of spans of foundation/os/PageSource.h).  Two arrays whose starts are equal modulo 256 MiB then have one tag at each
//   offset, and a loop over both of them loses each line before its next use.  On Zen 4, a loop over two arrays of 256 MiB
//   ran at 14 GB/s, and at 32 GB/s with other starts.
//   So a block of 32 MiB or more, and each room, looks at the long blocks below it.  When one of them has the same start
//   modulo a period, the block starts at the next unit of 2 MiB that none of them has.
//   Past the last block, the granules before it never had a frame, so they cost addresses alone.  The period is 32 MiB
//   there, because starts that are equal modulo 32 MiB still cost such a loop 5 to 8 % on Zen 4.
//   In a hole, these granules would keep their frames.  So the period is 256 MiB there, and the block passes them only when
//   the hole serves as many blocks of the count as before.  A noted place stays where it is.
//
// Frames
//   Two sets of bits tell the granules with a frame (framed) and the ones that were free at the last pass of the purge
//   (aged).  Each granule of a block has a frame and is not aged, so a take asks the bits of its place.
//   A run is warm when each of its granules is so.  A give makes a warm hole, and two warm holes make one.  Only a step of
//   the purge and a chunk take that from a hole.  A take in a warm hole reads no bit, so a block of 1 GiB costs as much as
//   one of 4 MiB.  A place of a note is warm too while no such step came after its give, also in a hole that is not.
//   The bits are for the runs that are not warm.  So a long block of granules that no block had before writes none.  Such a
//   run writes its bits when another run joins it, when a step of the purge finds it, or when a chunk asks for its granules
//   (write_frames_).  A block has at most 1 GiB, so that write has at most 256 words.  A short block writes its few words at
//   the take, and its give then has nothing to write.
//   Only the give of a block writes a note.  A place that a take found and that no block used can have no frame, so it goes
//   back with no note (FreePlace).
//
// Purge
//   One pass in each period walks over the runs by their addresses.  In each hole, it finds the granules with both bits,
//   and it sets the second bit of the other ones.  So a granule goes back at the second pass after its give.  The periods
//   last kHostChunkDecay each (fixy/os/ChunkPurger.h), so a granule waits for at most two of them and the time of the pass.
//   A take clears the second bit, and a give changes no bit.
//   Between two steps, the pass stands at a record.  When that run goes into another one, the pass stands at the record of
//   the longer run (drop_run_).  A step goes from each record to the one above it, so the pass ends at the record `end`.
//   The turn covers the walk of some runs, and never the call of the kernel.  The space keeps the granules of the call in
//   a list, and their hole keeps its place in the lists of the holes.  A take whose place has a granule of the call takes
//   another place, so no take waits for the kernel.  This is the one place that depends on the time.
//
// Frames for a chunk
//   A chunk of the small blocks with no page can get the frames of free granules, so the memory of the process does not
//   grow while such granules are there (LargeBlocks::move_free_pages).  The granules leave their hole as a block, the
//   kernel moves their pages with no turn, and they come back into the hole with no frame.
//   The chunk gets a frame for each page, also for the ones that its slabs do not use for a long time.  So a space gives
//   frames only while more than half of its granules are free.  Then its program freed most of its large blocks, and the
//   next ones do not need these granules soon.
//
// Threads
//   One thread at a time has the turn, and it alone changes the records, the lists, the notes and the bits.  A give never
//   waits for the turn: it puts the block onto the stack of the turn, and the next thread with the turn joins it.  The give
//   of a block asks its record with no turn.  The other threads change only the links of that record then, so the two use
//   different words.  The state is an atomic word, because a neighbor reads it while the owner puts the block onto the
//   stack.
//
// Fork
//   The word of the turn holds the process of its thread.  A child of a fork in the middle of a turn finds the word of its
//   parent, and no thread of the child can end that turn.  The space can be in the middle of a change, so the child does
//   not use it again (is_lost).  Its blocks stay readable and writable.
//
// This header is in the layer F0_primitives of utils/rule-table.txt.

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/alloc/BlockHabit.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Ref.h>

#include <cstddef>
#include <cstdint>

namespace foundation::alloc {

// The granules of a space: 1 TiB of address space.  ThreadSanitizer has less address space for a program, so a space has
// 16 GiB there.
inline constexpr std::size_t kGranuleBytes = std::size_t{64} << 10;
#if defined(__SANITIZE_THREAD__)
inline constexpr std::uint32_t kSpaceGranules = std::uint32_t{1} << 18;
#else
inline constexpr std::uint32_t kSpaceGranules = std::uint32_t{1} << 24;
#endif

// The granules of one word of the bits.
inline constexpr std::uint32_t kGranulesOfWord = 64;

// The fewest granules of a block: 2 MiB, a chunk of the small blocks.  A bin of a thread serves each smaller block.
inline constexpr std::uint32_t kFewestGranules = 32;

// The free blocks whose places a space notes (the places).
inline constexpr std::uint32_t kKeptNotes = 8;

// The most runs of one call of the purge.
inline constexpr std::size_t kRunsOfCall = 16;

// The number 0 names no granule, because the first granules of each space hold its table.
inline constexpr std::uint32_t kNoGranule = 0;

struct GranuleRun final {
    std::uint32_t first = kNoGranule;
    std::uint32_t count = 0;

    [[nodiscard]] constexpr bool is_empty() const noexcept { return count == 0; }
    [[nodiscard]] constexpr std::uint32_t end() const noexcept { return first + count; }
    [[nodiscard]] constexpr bool overlaps(GranuleRun other) const noexcept {
        return first < other.end() && other.first < end();
    }

    friend constexpr bool operator==(GranuleRun const&, GranuleRun const&) noexcept = default;
};

// The number of a record in the table of a space.  A free run and a live one keep theirs until they end.
enum class RunSlot : std::uint32_t {
    none = 0,
    // The granules of the table, and the ones past the last block (the records).
    bottom = 1,
    end = 2,
    // The first record of a block.
    first = 3,
};

enum class RunState : std::uint16_t {
    // A record that no run uses, and the two ends of the space.
    none = 0,
    hole = 1,
    live = 2,
    // A block on the stack of the turn.
    returned = 3,
    // A free place that keeps its start (the slots).
    slot = 4,
    // The room of a slot behind its live block, while a pass of the purge gives its frames back.
    rest = 5,
};

// What a run tells about the frames of its granules (the frames).  Two joined runs have the facts that both of them have.
struct RunFrames final {
    // Each granule has a frame and is not aged.
    static constexpr std::uint32_t kWarm = 1;
    // The bits of the granules tell their state.
    static constexpr std::uint32_t kWritten = 2;
    // No granule had a frame before.
    static constexpr std::uint32_t kUnused = 4;
    // The block stands in a slot, and the slot was free at the last pass (the slots).
    static constexpr std::uint32_t kInSlot = 8;
    static constexpr std::uint32_t kAgedSlot = 16;
    // The block has an exact place and becomes a slot, and its record tells the frames of the slot already.
    static constexpr std::uint32_t kStartsSlot = 32;
};

// The table reads zero before the first write, which is a record that no run uses.  Half a cache line.
struct RunRecord final {
    GranuleRun run{};
    ::foundation::core::Atomic<RunState> state{RunState::none};
    // The granules of a slot that have frames, as the habit of the program tells it (the slots).
    std::uint16_t written = 0;
    // The hole after this one in its list, the block below this one on the stack, or the next record that no run uses.
    ::foundation::core::Atomic<RunSlot> next{RunSlot::none};
    // The hole before this one in its list.  For a block in a slot, the room of the slot (RoomOfBlock).
    RunSlot before = RunSlot::none;
    // The runs that lie beside this one, at the lower and at the higher address.  In a record that no run uses any more,
    // the lower one is the run that got its granules.
    RunSlot below = RunSlot::none;
    RunSlot above = RunSlot::none;
    // The list of a hole (the places).  For a slot, the granules of its longest block.  For a block in a slot, the ones of
    // them that lie in the block.
    std::uint16_t list = 0;
    // The facts of RunFrames.
    std::uint16_t frames = 0;
};

// The room of a live block in a slot, as the word RunRecord::before holds it.  Only the thread with the turn uses it.  The
// owner of the block changes `list` and `written` with no turn, so the frames behind the block have their place here.
struct RoomOfBlock final {
    static constexpr std::uint32_t kMostGranules = std::uint32_t{1} << 14;

    std::uint32_t count = 0;
    // The granules of the longest block of the slot when this block is shorter, and else 0.
    std::uint32_t framed = 0;
    // True after a pass of the purge saw the shorter block there.
    bool is_old = false;

    // Each other word of a live block is less than kFewestGranules, so it gives no room and no frames.
    [[nodiscard]] static constexpr RoomOfBlock of(RunSlot word) noexcept {
        auto const bits = static_cast<std::uint32_t>(word);
        return RoomOfBlock{.count = bits & kMask, .framed = bits >> kBits & kMask, .is_old = bits >> 2 * kBits != 0};
    }
    [[nodiscard]] constexpr RunSlot word() const noexcept {
        return RunSlot{count | framed << kBits | (is_old ? std::uint32_t{1} << 2 * kBits : 0U)};
    }
    [[nodiscard]] constexpr bool is_room() const noexcept { return count >= kFewestGranules; }

private:
    static constexpr int kBits = 15;
    static constexpr std::uint32_t kMask = (std::uint32_t{1} << kBits) - 1;
};

// The granules of a word that have a frame, and the ones of them that were free at the last pass (the purge).  And the
// entry of each granule whose number is a whole count of kFewestGranules (the records).  A word reads zero before the
// first write.
struct GranuleWord final {
    static constexpr std::uint32_t kEntries = kGranulesOfWord / kFewestGranules;

    std::uint64_t framed = 0;
    std::uint64_t aged = 0;
    ::foundation::core::Atomic<RunSlot> entries[kEntries]{};
    // A word is a power of two of bytes, so its place needs no multiply.
    std::uint64_t padding = 0;
};

// The address of the first record of a space.  The word of its first granules ends there, and each later word lies before
// the one ahead of it.
struct SpaceTable final {
    std::uint64_t middle = 0;

    // The table of a caller that has the words right before this first record.
    [[nodiscard]] static SpaceTable around(RunRecord const& first) noexcept {
        return SpaceTable{.middle = __builtin_bit_cast(std::uint64_t, __builtin_addressof(first))};
    }
};

// The runs of a taken block that had a frame, in the order of their addresses.  With no room for one more, the last run
// also covers the granules up to it.
class OldRuns final {
public:
    constexpr OldRuns() noexcept = default;

    // Adds each granule of a word whose bit is set.  Complexity: O(n) for n runs of bits.
    void add(std::uint32_t word, std::uint64_t bits) noexcept {
        while (bits != 0) {
            auto const start =
                ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(bits));
            auto const count =
                ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_one(bits >> start));
            add_run(GranuleRun{word * kGranulesOfWord + start, count});
            if (start + count == kGranulesOfWord) return;
            bits &= ~std::uint64_t{0} << (start + count);
        }
    }
    void add_run(GranuleRun run) noexcept {
        if (last_.is_empty()) {
            last_ = run;
        } else if (last_.end() == run.first || full_.size() == kMostFull) {
            last_.count = run.end() - last_.first;
        } else {
            static_cast<void>(full_.append(last_).expect("the test above found the room"));
            last_ = run;
        }
    }

    // Calls the body for each run.  Complexity: O(n) for n runs.
    template <class Body>
    void each(Body&& body) const noexcept {
        for (GranuleRun const& run : full_)
            ::foundation::linear::call_lent(body, run);
        if (!last_.is_empty()) ::foundation::linear::call_lent(body, last_);
    }

private:
    static constexpr std::size_t kMostFull = 15;

    ::foundation::core::FixedList<GranuleRun, kMostFull> full_{};
    GranuleRun last_{};
};

// A thread whose block does not count its old granules.
struct NoOldRuns final {
    CRUCIBLE_INLINE void add(std::uint32_t /*word*/, std::uint64_t /*bits*/) const noexcept {}
    CRUCIBLE_INLINE void add_run(GranuleRun /*run*/) const noexcept {}
};

// The process of the thread that has the turn, or free.
enum class TurnMark : std::uint64_t {
    free = 0,
};
// The mark of a process that came from so many forks (ForkEpoch of foundation/os/Fork.h).
[[nodiscard]] CRUCIBLE_INLINE constexpr TurnMark mark_of_process(std::uint64_t forks) noexcept {
    return TurnMark{forks + 1};
}

class alignas(64) SpaceTurn final {
public:
    constexpr SpaceTurn() noexcept = default;
    SpaceTurn(SpaceTurn const&) = delete("a space has one turn");
    SpaceTurn& operator=(SpaceTurn const&) = delete("a space has one turn");

    // Complexity: O(1), one compare-and-swap for a free turn, and one load for another one.
    [[nodiscard]] CRUCIBLE_INLINE bool try_take(TurnMark own) noexcept {
        return is_free() && holder_.cas_acq_rel(TurnMark::free, own).is_ok();
    }
    // The same with no load before it, for a give, which finds the turn free nearly always.  A give that fails puts its
    // block onto the stack, and it asks for no value of the word.
    [[nodiscard]] CRUCIBLE_INLINE bool try_take_now(TurnMark own) noexcept {
        return holder_.cas_seq_cst(TurnMark::free, own).is_ok();
    }
    CRUCIBLE_INLINE void end() noexcept { holder_.store_release(TurnMark::free); }

    [[nodiscard]] bool is_free() const noexcept { return holder_.load_acquire() == TurnMark::free; }
    [[nodiscard]] bool is_lost(TurnMark own) const noexcept {
        TurnMark const holder = holder_.load_acquire();
        return holder != TurnMark::free && holder != own;
    }

    // Puts a block onto the stack.  The link is the one of the record of the block.  Complexity: one compare-and-swap,
    // and one more for each push that comes in between.
    void push(::foundation::core::Atomic<RunSlot>& link, RunSlot block) noexcept {
        RunSlot seen = returned_.load_acquire();
        for (;;) {
            link.store_release(seen);
            bool const is_pushed = returned_.cas_acq_rel(seen, block)
                                       .match([](::foundation::core::Unit) noexcept { return true; },
                                              [&seen](::foundation::core::CasRefusal<RunSlot> refusal) noexcept {
                                                  seen = refusal.observed;
                                                  return false;
                                              });
            if (is_pushed) return;
        }
    }
    // True when the stack holds a block.
    [[nodiscard]] CRUCIBLE_INLINE bool has_returned() const noexcept {
        return returned_.load_acquire() != RunSlot::none;
    }
    // The first block of the stack, which is empty after this, or none.  The caller has the turn.
    [[nodiscard]] RunSlot take_returned() noexcept { return returned_.exchange_acq_rel(RunSlot::none); }

private:
    ::foundation::core::Atomic<TurnMark> holder_{TurnMark::free};
    // Threads with no turn write it, so it stands on a line of its own.
    alignas(64)::foundation::core::Atomic<RunSlot> returned_{RunSlot::none};
};

// What a step of the pass leaves for the next one.
enum class PassEnd : std::uint8_t {
    goes_on,
    through,
};

// A live block of a space that its owner looked up, or none.  Only the space makes it, so no wrong run has a habit or a give.
class LiveBlock final {
public:
    [[nodiscard]] CRUCIBLE_INLINE bool is_none() const noexcept { return slot_ == RunSlot::none; }

private:
    friend class LargeSpace;
    CRUCIBLE_INLINE LiveBlock(RunSlot slot, GranuleRun run) noexcept : slot_{slot}, run_{run} {}

    RunSlot slot_;
    GranuleRun run_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// What a short take found (LargeSpace::take_short).
enum class ShortEnd : std::uint32_t {
    // The block belongs to the caller, and the turn ended.
    owned,
    // A different thread has the turn.
    busy,
    // The caller has the turn, and the stack holds blocks.  So the take did not look for a place.
    returned,
    // The caller has the turn, and no hole serves the block.
    missed,
    // The caller has the turn and the place, and the granules of the place can have no frame.
    placed,
};
// Its place, which is kNoGranule with no place, and its end.  The two fit into one register.
struct ShortTake final {
    std::uint32_t first = kNoGranule;
    ShortEnd end = ShortEnd::busy;
};

// Some granules that left the holes and that no block used since, so they can have no frame.  Its holder makes a block of
// them (LargeSpace::note_frames) or gives them back (LargeSpace::put_back).  The give of a block does not take this type,
// so no note names such a place as one with frames.
class FreePlace final {
public:
    constexpr FreePlace() noexcept = default;
    constexpr FreePlace(FreePlace&&) noexcept = default;
    constexpr FreePlace& operator=(FreePlace&&) noexcept = default;
    FreePlace(FreePlace const&) = delete("the granules of a place have one holder");
    FreePlace& operator=(FreePlace const&) = delete("the granules of a place have one holder");

    [[nodiscard]] constexpr bool is_empty() const noexcept { return slot_ == RunSlot::none; }
    [[nodiscard]] constexpr std::uint32_t first() const noexcept { return first_; }

private:
    friend class LargeSpace;
    constexpr explicit FreePlace(RunSlot slot, std::uint32_t first) noexcept : slot_{slot}, first_{first} {}

    RunSlot slot_ = RunSlot::none;
    std::uint32_t first_ = kNoGranule;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The block of a place, and the count of its granules that had no frame.
struct NewBlock final {
    GranuleRun run{};
    std::uint32_t fresh = 0;
};

// A place that ends past the last block of a space, for a block that no hole serves (LargeSpace::find_top).  Its take
// raises the end of the space, and no other function takes such a place or changes that end.  A place inside of a hole has
// a different type, so no take can lower the end and cut off a block or a hole behind it.
class TopPlace final {
public:
    constexpr TopPlace() noexcept = default;

    [[nodiscard]] constexpr bool is_empty() const noexcept { return run_.is_empty(); }
    [[nodiscard]] constexpr std::uint32_t first() const noexcept { return run_.first; }
    [[nodiscard]] constexpr std::uint32_t end() const noexcept { return run_.end(); }

    friend constexpr bool operator==(TopPlace const& place, GranuleRun run) noexcept { return place.run_ == run; }

private:
    friend class LargeSpace;
    constexpr explicit TopPlace(GranuleRun run, std::uint32_t slot_count = 0) noexcept
        : run_{run}, slot_count_{slot_count} {}

    GranuleRun run_{};
    // The granules of a block that gets the whole run as its slot, or zero.
    std::uint32_t slot_count_ = 0;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Each function that names no exception is for the thread with the turn.  The size of a space is a power of two, so the place
// of a space in the list of them is one shift, and no space lies in two pages.
class alignas(2048) LargeSpace final {
public:
    constexpr LargeSpace() noexcept = default;
    LargeSpace(LargeSpace const&) = delete("the blocks of a space have one set of lists");
    LargeSpace& operator=(LargeSpace const&) = delete("the blocks of a space have one set of lists");

    // The turn of the space (SpaceTurn).  Any thread calls these, and only the thread with the turn ends it.
    [[nodiscard]] CRUCIBLE_INLINE bool try_take_turn(TurnMark own) noexcept { return turn_.try_take(own); }
    CRUCIBLE_INLINE void end_turn() noexcept { turn_.end(); }
    // Writes the free turn of a space that no thread knows yet.  Its page gets a frame with one page fault then.  A read
    // first would cost one fault, and the first write behind it a second one.
    void touch() noexcept { turn_.end(); }
    [[nodiscard]] bool has_free_turn() const noexcept { return turn_.is_free(); }
    [[nodiscard]] bool has_lost_turn(TurnMark own) const noexcept { return turn_.is_lost(own); }

    // True for a space that had a block.  Any thread calls it.
    [[nodiscard]] bool is_started() const noexcept { return top_.load_acquire() != 0; }
    // The first granule past the last block.  Any thread calls it.
    [[nodiscard]] CRUCIBLE_INLINE std::uint32_t top() const noexcept { return top_.load_acquire(); }
    // The first granule that a block can have.
    [[nodiscard]] std::uint32_t first() const noexcept { return first_; }

    // Starts the space, whose first granules hold no block.  The run begins and ends at a whole count of kFewestGranules,
    // and the caller opened the table.
    void start(GranuleRun bottom, SpaceTable table) noexcept {
        first_ = bottom.end();
        limit_ = bottom.first + kSpaceGranules;
        records_ = Records{table.middle};
        words_ = table.middle + (std::uint64_t{bottom.first} / kGranulesOfWord - 1) * sizeof(GranuleWord);
        run_(RunSlot::bottom).run = bottom;
        run_(RunSlot::bottom).above = RunSlot::end;
        run_(RunSlot::end).below = RunSlot::bottom;
        unused_ = RunSlot::first;
        open_end_ = first_;
        raise_top_(first_);
        start_pass();
    }

    // The end of the granules that the process can write, and the count of the growths (LargeBlocks::open_more_).
    [[nodiscard]] CRUCIBLE_INLINE std::uint32_t open_end() const noexcept { return open_end_; }
    [[nodiscard]] std::uint32_t count_growths() const noexcept { return growths_; }
    void raise_open_end(std::uint32_t end) noexcept {
        open_end_ = end;
        ++growths_;
    }

    // The whole take of a block whose place has each frame.  Any thread calls it, and each other end leaves the rest to the
    // caller (ShortEnd).  It is one function with no copy in its callers, so the address of the space stays in one
    // register.  Complexity: O(1) for a warm place, and else O(n) for n words of the bits.
    [[nodiscard, gnu::noinline]] ShortTake take_short(std::uint32_t count, TurnMark own) noexcept {
        if (!turn_.try_take(own)) [[unlikely]]
            return ShortTake{};
        if (turn_.has_returned()) [[unlikely]]
            return ShortTake{kNoGranule, ShortEnd::returned};
        if (!fills_its_blocks_(count)) [[unlikely]]
            return take_slot_short_(count);
        std::uint32_t is_warm = 0;
        Spot const spot = find_spot_(count, is_warm);
        if (spot.hole == RunSlot::none) return ShortTake{kNoGranule, ShortEnd::missed};
        GranuleRun const place{spot.first, count};
        static_cast<void>(cut_(spot.hole, place));
        if (is_warm == 0) [[unlikely]] {
            if (!is_warm_(place)) return ShortTake{spot.first, ShortEnd::placed};
        }
        turn_.end();
        return ShortTake{spot.first, ShortEnd::owned};
    }
    // Complexity: O(1), at most kStepsToHole records for a note, and four words for the lists.
    [[nodiscard]] FreePlace take(std::uint32_t count) noexcept {
        if (!fills_its_blocks_(count)) {
            note_room_(count);
            RunSlot const slot = pick_slot_(written_part_(count), count);
            if (slot == RunSlot::none) {
                std::uint32_t const first = cut_noted_(count);
                return first == kNoGranule ? FreePlace{} : FreePlace{entry_of_(first).load_acquire(), first};
            }
            start_in_slot_(slot, count);
            return FreePlace{slot, run_(slot).run.first};
        }
        std::uint32_t is_warm = 0;
        Spot spot = find_spot_(count, is_warm);
        if (spot.hole == RunSlot::none && end_full_slots_()) spot = find_spot_(count, is_warm);
        if (spot.hole == RunSlot::none) return FreePlace{};
        return FreePlace{cut_(spot.hole, GranuleRun{spot.first, count}), spot.first};
    }
    // The place of a short take that ended as placed, and else no granule.
    [[nodiscard]] CRUCIBLE_INLINE FreePlace place_of(ShortTake begun) const noexcept {
        if (begun.end != ShortEnd::placed) return FreePlace{};
        return FreePlace{entry_of_(begun.first).load_acquire(), begun.first};
    }
    // Complexity: O(1).
    void put_back(FreePlace place) noexcept { put_back_(place.slot_); }

    // The place past the last block, or no granule when the space ends.  It starts at the last hole when that one is too
    // short alone and has no granule of a call.  A long block can start some units later (the starts).  So it ends past the
    // top in each case.  Complexity: O(1), and kRunsBelowAStart records for a long block.
    [[nodiscard]] TopPlace find_top(std::uint32_t count) const noexcept {
        RunSlot const below = run_(RunSlot::end).below;
        if (!fills_its_blocks_(count)) {
            std::uint32_t const left = limit_ - top();
            if (count > left) return TopPlace{};
            // The first three quarters of the space are for whole rooms.
            bool const has_room = left > kSpaceGranules / 4 && left > room_;
            std::uint32_t const length = has_room ? ::foundation::core::max(count, room_) : count;
            std::uint32_t const lead = lead_of_(below, GranuleRun{top(), left}, length, StartPeriod::of_the_end);
            return TopPlace{GranuleRun{top() + lead, length}, count};
        }
        RunRecord const& last = run_(below);
        bool const is_joined =
            last.state.load_acquire() == RunState::hole && last.run.count < count && !is_in_a_call_(last.run);
        std::uint32_t const start = is_joined ? last.run.first : top();
        if (count > limit_ - start) return TopPlace{};
        GranuleRun const free{start, limit_ - start};
        std::uint32_t const lead = is_joined ? lead_of_(last.below, free, count, StartPeriod::of_a_hole)
                                             : lead_of_(below, free, count, StartPeriod::of_the_end);
        return TopPlace{GranuleRun{start + lead, count}};
    }
    // An exact place for the pages of the run behind the last block, or no granule when the space ends.  It takes no hole, so
    // none of its granules had a frame.  It has the offset of the run in kFewestGranules, which is 2 MiB.  So the kernel moves
    // each whole table of 2 MiB in one step.  Complexity: O(1).
    [[nodiscard]] TopPlace find_end(GranuleRun run) const noexcept {
        std::uint32_t const lead = (run.first + kFewestGranules - top() % kFewestGranules) % kFewestGranules;
        return lead + run.count > limit_ - top() ? TopPlace{} : TopPlace{GranuleRun{top() + lead, run.count}};
    }
    // The place of find_top or of find_end, which the caller opened.  The granules before it stay a hole or become one.
    // Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE FreePlace take_top(TopPlace place) noexcept {
        if (place.first() > top()) [[unlikely]]
            open_lead_(place.first());
        RunRecord& end = run_(RunSlot::end);
        RunSlot slot = end.below;
        if (place.slot_count_ != 0) {
            slot = take_record_();
            put_beside_(records_, slot, end.below, RunSlot::end);
            start_block_(records_, slot, GranuleRun{place.first(), place.slot_count_}, RunFrames::kInSlot);
            RunRecord& block = run_(slot);
            block.before = RoomOfBlock{.count = place.run_.count}.word();
            block.list = 0;
            block.written = written_part_(place.slot_count_);
            raise_top_(place.end());
            return FreePlace{slot, place.first()};
        }
        std::uint32_t frames = RunFrames::kWritten | RunFrames::kUnused;
        bool needs_record = true;
        if (place.first() != top()) {
            GranuleRun const hole = run_(slot).run;
            free_ -= top() - place.first();
            write_frames_(slot);
            frames &= run_(slot).frames;
            needs_record = place.first() != hole.first;
            if (needs_record) {
                resize_(records_, slot, GranuleRun{hole.first, place.first() - hole.first});
            } else {
                unlink_(records_, slot);
            }
        }
        if (needs_record) {
            slot = take_record_();
            put_beside_(records_, slot, end.below, RunSlot::end);
        }
        start_block_(records_, slot, place.run_, frames);
        raise_top_(place.end());
        return FreePlace{slot, place.first()};
    }
    // The place past the last block, when its granules are open, or no granule.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE FreePlace take_open(std::uint32_t count) noexcept {
        TopPlace const place = find_top(count);
        if (place.is_empty() || place.end() > open_end_) return FreePlace{};
        return take_top(place);
    }

    // The granules of the run that have a frame.  Complexity: O(n) for n words of the bits.
    [[nodiscard]] std::uint32_t count_frames(GranuleRun run) const noexcept {
        std::uint32_t frames = 0;
        each_word_(run, [this, &frames](std::uint32_t word, std::uint64_t mask) noexcept {
            frames += ::foundation::core::wrapping_narrow<std::uint32_t>(
                ::foundation::core::popcount(word_at_(word).framed & mask));
        });
        return frames;
    }
    // Complexity: O(1) for a warm place, and else as above.
    [[nodiscard]] std::uint32_t count_frames(FreePlace const& place) const noexcept {
        return count_run_frames_(place.slot_);
    }
    // True when the frames of the place cover at least half of what the program writes into a block.
    [[nodiscard]] bool has_most_frames(FreePlace const& place) const noexcept {
        RunRecord const& block = run_(place.slot_);
        if ((block.frames & RunFrames::kInSlot) != 0)
            return block.list >= ::foundation::core::min(std::uint32_t{block.written}, block.run.count);
        return 2 * count_run_frames_(place.slot_) >= block.run.count;
    }
    // The frames of the hole that a place past the last block begins with.
    [[nodiscard]] std::uint32_t count_frames(TopPlace const& place) const noexcept {
        return place.first() >= top() ? 0 : count_run_frames_(run_(RunSlot::end).below);
    }

    // Complexity: O(1) for a warm place and for one that no block had before, and else O(n) for n words of the bits.
    template <class Old>
    [[nodiscard]] CRUCIBLE_INLINE NewBlock note_frames(FreePlace place, Old& old) noexcept {
        RunRecord& block = run_(place.slot_);
        if ((block.frames & RunFrames::kInSlot) != 0) {
            std::uint32_t const used = block.list;
            if (used != 0) old.add_run(GranuleRun{block.run.first, used});
            if (block.run.count == used) return NewBlock{block.run, 0};
            block.list = ::foundation::core::wrapping_narrow<std::uint16_t>(block.run.count);
            return NewBlock{block.run, block.run.count - used};
        }
        if ((block.frames & RunFrames::kUnused) != 0 && block.run.count >= kGranulesOfLongBlock) {
            block.frames = RunFrames::kWarm;
            block.before = kFreshBlock;
            return NewBlock{block.run, block.run.count};
        }
        if ((block.frames & RunFrames::kWarm) == 0) {
            block.frames = RunFrames::kWritten;
            std::uint32_t const fresh = set_frames_(block.run, old);
            if (fresh == block.run.count) block.before = kFreshBlock;
            return NewBlock{block.run, fresh};
        }
        old.add_run(block.run);
        return NewBlock{block.run, 0};
    }

    // The live block that starts at the granule, or the empty run.  Its owner calls it with no turn, and the granule can be
    // a wrong one.  Complexity: O(1).
    [[nodiscard]] GranuleRun block_at(std::uint32_t granule) const noexcept {
        if (entry_granule_(granule) >= top()) return GranuleRun{};
        RunRecord const& block = run_(entry_of_(granule).load_acquire());
        bool const is_block = block.state.load_acquire() == RunState::live && block.run.first == granule;
        return is_block ? block.run : GranuleRun{};
    }
    // True when the run is a live block of the space.  The caller has no turn, and the run can be a wrong one.
    // Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE bool holds_block(GranuleRun run) const noexcept { return !find_live(run).is_none(); }
    // The live block of a run, or none for a wrong one.  Its owner calls it with no turn.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE LiveBlock find_live(GranuleRun run) const noexcept {
        return LiveBlock{find_block_(run), run};
    }
    // The whole give of a live block.  Its owner calls it with no turn.  Complexity: O(1), and one more join for each block
    // of the stack.
    CRUCIBLE_INLINE void give_live(LiveBlock block, TurnMark own) noexcept {
        if (turn_.try_take_now(own)) {
            drain();
            give_(block.slot_, block.run_);
            turn_.end();
        } else {
            push_(block.slot_);
        }
    }
    // The two steps in one call, or false for a run that is no live block.
    [[nodiscard]] CRUCIBLE_INLINE bool try_give(GranuleRun run, TurnMark own) noexcept {
        LiveBlock const block = find_live(run);
        if (block.is_none()) [[unlikely]]
            return false;
        give_live(block, own);
        return true;
    }
    // The run is a live block.  Complexity: O(1).
    void give(GranuleRun run) noexcept {
        RunSlot const slot = find_block_(run);
        CRUCIBLE_FATAL_INVARIANT(slot != RunSlot::none);
        give_(slot, run);
    }
    // The owner of the live block calls it with no turn.
    void push(GranuleRun run) noexcept {
        RunSlot const slot = find_block_(run);
        CRUCIBLE_FATAL_INVARIANT(slot != RunSlot::none);
        push_(slot);
    }
    // Complexity: one load for an empty stack, and O(n) for n blocks of the stack.
    CRUCIBLE_INLINE void drain() noexcept {
        if (turn_.has_returned()) [[unlikely]]
            drain_stack_();
    }

    // A place of count granules out of a hole, at a whole count of itself, whose granules each have a frame, or no granule
    // (the frames for a chunk).  The caller can end the turn, because the record names the place as a block.  The count is
    // a power of two from kFewestGranules to kGranulesOfWord.  Complexity: O(1), the first hole of each list from the
    // longest holes on, with at most kPlacesOfSearch places in all.
    [[nodiscard]] FreePlace take_framed(std::uint32_t count) noexcept {
        if (free_ <= (top() - first_) / 2) return FreePlace{};
        settle_loose_(records_);
        std::uint32_t places = kPlacesOfSearch;
        for (std::uint32_t word = kListWords; word-- > 0;) {
            for (std::uint64_t rest = filled_.at(ListWord::mask(word)); rest != 0;) {
                std::uint32_t const bit =
                    63 - ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countl_zero(rest));
                rest &= ~(std::uint64_t{1} << bit);
                RunSlot const slot = heads_.at(ListIndex::mask(word * 64 + bit));
                if (slot == RunSlot::none) continue;
                GranuleRun const hole = run_(slot).run;
                // Each later list has shorter holes.
                if (hole.count < count) return FreePlace{};
                write_frames_(slot);
                for (std::uint32_t at = (hole.first + count - 1) / count * count; at + count <= hole.end();
                     at += count) {
                    if (places-- == 0) return FreePlace{};
                    GranuleRun const run{at, count};
                    GranuleWord& bits = word_at_(at / kGranulesOfWord);
                    std::uint64_t const mask = bits_of_(at % kGranulesOfWord, count);
                    if ((bits.framed & mask) != mask || is_in_a_call_(run)) continue;
                    RunSlot const block = cut_(slot, run);
                    bits.aged &= ~mask;
                    // The place of a note can lose its frames now.
                    first_warm_ = noted_;
                    return FreePlace{block, at};
                }
            }
        }
        return FreePlace{};
    }
    // The granules of take_framed back into the holes, after their frames went away.  Complexity: O(1).
    void give_unframed(FreePlace place) noexcept {
        RunRecord& block = run_(place.slot_);
        drop_bits_(block.run);
        forget_samples_();
        block.frames = RunFrames::kWritten;
        put_back_(place.slot_);
    }

    // Starts the pass of a period in front of the first block.  So the pass also sees each block that comes before its first
    // step.
    void start_pass() noexcept {
        pass_ = RunSlot::bottom;
        pass_at_ = first_;
    }
    // Walks over some runs, and puts at most the given count of granules into the call.  Complexity: O(n) for n runs and
    // words, with the bounds kRunsOfStep and kWordsOfStep.
    [[nodiscard]] PassEnd step_pass(std::uint32_t most) noexcept {
        // The step can age a granule of each noted place.  The end of its call needs no such line, because a place of a
        // later note belonged to a block during the step, so it has no granule of the call.
        first_warm_ = noted_;
        std::uint32_t words = kWordsOfStep;
        for (std::uint32_t runs = 0; runs < kRunsOfStep; ++runs) {
            if (pass_ == RunSlot::end) return PassEnd::through;
            RunRecord& run = run_(pass_);
            // A record with no run names no neighbor, so the pass would not end behind it.
            CRUCIBLE_FATAL_INVARIANT(run.state.load_acquire() != RunState::none || pass_ == RunSlot::bottom);
            if (run.state.load_acquire() == RunState::slot) {
                if (run.list == 0) {
                    pass_ = run.above;
                    continue;
                }
                if ((run.frames & RunFrames::kAgedSlot) != 0) {
                    words -= ::foundation::core::min(words, std::uint32_t{run.list} / kGranulesOfWord);
                    end_slot_(pass_);
                    continue;
                }
                run.frames |= RunFrames::kAgedSlot;
                pass_ = run.above;
                continue;
            }
            if (run.state.load_acquire() == RunState::live) {
                look_behind_(pass_);
                pass_ = run.above;
                continue;
            }
            std::uint32_t const end = run.run.end();
            pass_at_ = ::foundation::core::max(pass_at_, run.run.first);
            bool const is_rest = run.state.load_acquire() == RunState::rest;
            if (is_rest || run.state.load_acquire() == RunState::hole) {
                if ((run.frames & RunFrames::kWritten) == 0) {
                    write_frames_(pass_);
                    words -= ::foundation::core::min(words, run.run.count / kGranulesOfWord);
                }
                run.frames = RunFrames::kWritten;
                while (pass_at_ < end) {
                    if (most == 0 || words == 0 || in_call_.size() == kRunsOfCall) return PassEnd::goes_on;
                    GranuleRun const due = find_due_(GranuleRun{pass_at_, end - pass_at_}, most, words);
                    pass_at_ = due.end();
                    if (due.is_empty()) continue;
                    most -= due.count;
                    static_cast<void>(in_call_.append(due).expect("the test above found the room"));
                }
            }
            if (is_rest) {
                // The call takes frames of the rest, so its granules stay out of each list until the next step.
                if (in_call_.size() != 0) return PassEnd::goes_on;
                join_rest_(pass_);
                continue;
            }
            pass_ = run.above;
        }
        return PassEnd::goes_on;
    }
    // The runs of the call.  Only the thread inside of a step of the purge changes them, so it reads them with no turn.
    [[nodiscard]] ::foundation::core::View<GranuleRun const> runs_in_call() const& noexcept { return in_call_.view(); }
    void runs_in_call() const&& = delete("a View of a temporary space points into an ended list");
    // Ends the call.  The predicate tells for the rank of a run if the kernel refused it, and its granules keep their
    // frames then.  Complexity: O(n) for n words of the bits.
    template <class IsRefused>
    void end_call(IsRefused&& is_refused) noexcept {
        std::size_t rank = 0;
        for (GranuleRun const& run : in_call_) {
            if (!::foundation::linear::call_lent(is_refused, rank)) {
                drop_bits_(run);
            }
            ++rank;
        }
        if (in_call_.size() != 0) forget_samples_();
        in_call_.clear();
    }

    // The counts of the space for a test.  Complexity: O(n) for n runs and words.
    struct Census final {
        std::uint32_t blocks = 0;
        // The blocks that came back during the turn of a different thread and wait on its stack.  The count of the blocks
        // leaves them out.
        std::uint32_t returned = 0;
        std::uint32_t holes = 0;
        std::uint32_t slots = 0;
        std::uint32_t free_granules = 0;
        std::uint32_t framed_granules = 0;
        // Each record, each list, each entry and each bit of the space agrees with the runs.
        bool is_whole = true;
    };
    [[nodiscard]] Census census() const noexcept;

    // The habit of the program for the blocks of one power of two (the slots, foundation/alloc/BlockHabit.h).  Any thread
    // calls these.
    [[nodiscard]] CRUCIBLE_INLINE static std::uint32_t octave_of(std::uint32_t count) noexcept {
        return ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::bit_width(count)) - 6;
    }
    [[nodiscard]] CRUCIBLE_INLINE BlockHabit habit(std::uint32_t count) const noexcept {
        return habits_[octave_of(count)].load_acquire();
    }
    // True when the frames behind the written part of the block can only come from this block.  A slot keeps the frames of
    // its earlier blocks, and they would look like writes of a shorter one.  An exact place has them too, so its block only
    // tells of an unknown habit and of one that fills its blocks.  The owner of the live block calls it.
    [[nodiscard]] bool tells_its_own_frames(GranuleRun run) const noexcept {
        RunRecord const& block = run_(entry_of_(run.first).load_acquire());
        BlockHabit const own = habit(run.count);
        if ((block.frames & RunFrames::kInSlot) != 0) return block.written <= own.written_part(run.count);
        return block.before == kFreshBlock || own.fills_blocks() || !own.is_known();
    }
    // The granules of a slot that have frames, by the habit of the program, or zero for a block with an exact place.  The
    // owner of the live block calls it.
    [[nodiscard]] std::uint32_t written_in_slot(std::uint32_t first) const noexcept {
        RunRecord const& block = run_(entry_of_(first).load_acquire());
        return (block.frames & RunFrames::kInSlot) != 0 ? block.written : 0;
    }
    // True for a block in a slot after the habit turned full.  The owner of the live block calls it.
    [[nodiscard]] bool leaves_its_slot(GranuleRun run) const noexcept {
        RunRecord const& block = run_(entry_of_(run.first).load_acquire());
        return (block.frames & RunFrames::kInSlot) != 0 && habit(run.count).has_turned_full();
    }
    // Gives the frames behind a block to the block itself, so its owner takes all frames of the slot away in one call.  A
    // pass of the purge cuts the same frames off, so the caller has the turn.
    void take_frames_behind(GranuleRun run) noexcept {
        RunRecord& block = run_(entry_of_(run.first).load_acquire());
        RoomOfBlock const room = RoomOfBlock::of(block.before);
        if (room.framed == 0) return;
        block.list = ::foundation::core::wrapping_narrow<std::uint16_t>(room.framed);
        block.before = RoomOfBlock{.count = room.count}.word();
    }
    // The granules of a live block whose frames its slot does not keep, or none.  The caller gives these frames back to the
    // kernel, and then it calls start_slot.  There are two cases:
    //   - The habit turned full.  The blocks of the time before stand in slots, and the exact cut cannot join their granules.
    //   - A block with an exact place becomes a slot.  Behind its written part, it can have the frames of earlier blocks, and
    //     a later question would read them.  A fresh block has none.
    // The owner of the live block calls both functions.
    [[nodiscard]] GranuleRun frames_to_drop(GranuleRun run) const noexcept {
        RunRecord const& block = run_(entry_of_(run.first).load_acquire());
        BlockHabit const own = habit(run.count);
        if ((block.frames & RunFrames::kInSlot) != 0)
            return GranuleRun{run.first, leaves_its_slot(run) ? block.list : 0U};
        if (own.fills_blocks() || block.before == kFreshBlock) return GranuleRun{run.first, 0};
        std::uint32_t const part = own.written_part(run.count);
        return GranuleRun{run.first + part, run.count - part};
    }
    // Tells the record which frames went away, and lets a block with an exact place become a slot when its program leaves the
    // blocks empty.  The run of the dropped granules has none when the kernel refused.  Another thread can turn the habit full
    // between the two functions, and the record follows the dropped frames then too.
    void start_slot(GranuleRun run, GranuleRun dropped) noexcept {
        RunRecord& block = run_(entry_of_(run.first).load_acquire());
        BlockHabit const own = habit(run.count);
        bool const is_in_slot = (block.frames & RunFrames::kInSlot) != 0;
        if (dropped.is_empty() && (is_in_slot || own.fills_blocks())) return;
        std::uint32_t const kept = dropped.is_empty() ? run.count : dropped.first - run.first;
        block.list = ::foundation::core::wrapping_narrow<std::uint16_t>(kept);
        block.written = ::foundation::core::wrapping_narrow<std::uint16_t>(
            ::foundation::core::min(kept, own.written_part(run.count)));
        if (!is_in_slot) block.frames |= RunFrames::kStartsSlot;
    }
    // True after a take asked for a slot, until the rooms end.  For the thread with the turn.
    [[nodiscard]] bool has_rooms() const noexcept { return room_ != 0 && !are_rooms_ended_.load_acquire(); }
    // Makes a hole of each free slot with its whole room, and gives each later block an exact place.  A limit of all commits
    // counts the open granules of a room, so a refused growth calls it.  False when there is no room to end.  Complexity:
    // O(n) for n free slots.
    [[nodiscard, gnu::cold, gnu::noinline]] bool end_rooms() noexcept {
        if (!has_rooms()) return false;
        are_rooms_ended_.store_release(true);
        for (::foundation::core::Atomic<BlockHabit>& habit : habits_)
            habit.store_release(BlockHabit::of_full_blocks());
        for (std::uint32_t list = 0; list < kSlotListCount; ++list)
            while (slot_heads_.at(SlotListIndex::mask(list)) != RunSlot::none)
                end_slot_(slot_heads_.at(SlotListIndex::mask(list)));
        return true;
    }
    // True when a free slot can have frames for the exact cut.  Any thread calls it.
    [[nodiscard]] bool has_full_slots() const noexcept { return has_full_slots_.load_acquire(); }
    // Keeps the block of a take for the question of the next one, and gives the block of the take before it, or none.  Only
    // for an unknown habit.
    [[nodiscard]] GranuleRun swap_sample(GranuleRun run) noexcept {
        ::foundation::core::Atomic<std::uint64_t>& sample = samples_[octave_of(run.count)];
        return __builtin_bit_cast(GranuleRun, sample.exchange_acq_rel(__builtin_bit_cast(std::uint64_t, run)));
    }
    // True when the give of a block of the count is one to ask about.
    [[nodiscard]] bool is_question_due(std::uint32_t count) const noexcept {
        return question_.load_acquire().is_due(habit(count));
    }
    // Keeps the block of a due give for the question of the next take.  The owner of the live block calls it.
    void keep_sample(GranuleRun run) noexcept {
        sample_.store_release(__builtin_bit_cast(std::uint64_t, run));
        question_.store_release(question_.load_acquire().after_sample(habit(run.count)));
    }
    // Gives the next take a question with no block, so that take looks at the facts of its process.  No other thread uses
    // the space, such as in the hook of a child of a fork.
    void mark_question() noexcept { question_.store_release(question_.load_acquire().after_mark()); }
    // True when the take of a block of the count has a question to ask.
    [[nodiscard]] CRUCIBLE_INLINE bool has_question(std::uint32_t count) const noexcept {
        return question_.load_acquire().has_sample() || !habit(count).is_known();
    }
    // The kept block, or the empty run when another thread asks about it or the purge returned frames since its give.
    [[nodiscard]] GranuleRun take_sample() noexcept {
        auto const kept = __builtin_bit_cast(GranuleRun, sample_.exchange_acq_rel(std::uint64_t{0}));
        if (QuestionWait const wait = question_.load_acquire(); kept.is_empty() && wait.has_sample())
            question_.store_release(wait.after_loss());
        return kept;
    }
    // Counts the give of a block, and true when the owner has to look at the block before it (frames_to_drop, start_slot).
    // Two threads can count one give for both, so a question comes a give later then.
    [[nodiscard]] CRUCIBLE_INLINE bool count_give(LiveBlock block) noexcept {
        QuestionWait const wait = question_.load_acquire();
        question_.store_release(wait.after_give());
        BlockHabit const own = habit(block.run_.count);
        if (wait.is_running() && !own.needs_look()) [[likely]]
            return false;
        if (!wait.is_running() || !own.is_settled() || own.has_turned_full()) return true;
        // A block in a slot goes back to it as it is.
        return (run_(block.slot_).frames & RunFrames::kInSlot) == 0;
    }
    // Keeps the habit of an answer about a block of the count, and sets the wait for the next question.
    void note_answer(std::uint32_t count, HabitAnswer answer) noexcept {
        ::foundation::core::Atomic<BlockHabit>& own = habits_[octave_of(count)];
        BlockHabit const before = own.exchange_acq_rel(answer.habit);
        if (answer.habit.fills_blocks() && !before.fills_blocks()) has_full_slots_.store_release(true);
        // The exchange reads the habit of end_rooms on another thread, so this load sees the end of the rooms too.
        if (are_rooms_ended_.load_acquire()) [[unlikely]]
            own.store_release(BlockHabit::of_full_blocks());
        bool is_full = true;
        for (::foundation::core::Atomic<BlockHabit> const& habit : habits_)
            is_full = is_full && habit.load_acquire().fills_blocks();
        std::uint32_t const most = is_full ? QuestionWait::kMostWaitOfFull : QuestionWait::kMostWait;
        question_.store_release(question_.load_acquire().after_answer(before, answer.change, most));
    }

private:
    // The word RunRecord::before of a live block with an exact place whose granules had no frame before it.
    static constexpr RunSlot kFreshBlock = RunSlot::end;
    static constexpr std::uint32_t kListCount = 256;
    // The slots: the lists by their written granules, and the slots that a take looks at.
    static constexpr std::uint32_t kSlotListCount = 64;
    static constexpr std::uint32_t kLooksForSlot = 8;
    static constexpr int kLeastRoomBits = 11;
    static constexpr std::uint32_t kOctaves = 10;
    using SlotListIndex = ::foundation::core::Index<kSlotListCount>;
    static constexpr std::uint32_t kListWords = kListCount / 64;
    static constexpr std::uint32_t kStepsToHole = 16;
    // 64 MiB, which has 16 words of the bits.
    static constexpr std::uint32_t kGranulesOfLongBlock = 1024;
    // The starts: the blocks of 32 MiB and more, and the runs below that one of them looks at.
    static constexpr std::uint32_t kGranulesOfStart = 512;
    static constexpr std::uint32_t kRunsBelowAStart = 12;
    // The granules after which a start counts as the same one: 32 MiB past the last block, and 256 MiB in a hole.
    enum class StartPeriod : std::uint32_t {
        of_the_end = 512,
        of_a_hole = 4096
    };
    static constexpr std::uint32_t kRunsOfStep = 64;
    static constexpr std::uint32_t kWordsOfStep = 512;
    static constexpr std::uint32_t kPlacesOfSearch = 256;
    using ListIndex = ::foundation::core::Index<kListCount>;
    using ListWord = ::foundation::core::Index<kListWords>;
    using NoteIndex = ::foundation::core::Index<kKeptNotes>;

    // The address of the first record.  A function hands it on by value, so it reads the member one time and not again
    // behind each atomic store.
    enum class Records : std::uint64_t {
    };

    // A place for a block: the hole that has it, and its first granule.  With no such place, the hole is none.  The two fit
    // into one register.
    struct Spot final {
        RunSlot hole = RunSlot::none;
        std::uint32_t first = kNoGranule;
    };

    // The bits of the mark of a note, and a word with a one in each mark.
    static constexpr std::uint32_t kMarkBits = 64 / kKeptNotes;
    static constexpr std::uint64_t kEachMark = ~std::uint64_t{0} / ((std::uint64_t{1} << kMarkBits) - 1);
    // The mark of a count: the highest bits of its product with an odd number, so two powers of two have two marks.  The mark
    // of no note is 0, so the highest bit is always set.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr std::uint64_t mark_of_count_(std::uint32_t count) noexcept {
        constexpr std::uint32_t kHighest = std::uint32_t{1} << (kMarkBits - 1);
        constexpr std::uint32_t kOdd = 0x9E3779B1U;
        return ::foundation::core::wrapping_mul(count, kOdd) >> (33 - kMarkBits) | kHighest;
    }

    // The list of a count: one for each count up to seven, and then eight for each power of two.  The bit of 8 leaves the
    // small counts without a shift.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr std::uint32_t list_of_(std::uint32_t count) noexcept {
        constexpr std::uint32_t kBits = 3;
        std::uint32_t const high = ::foundation::core::wrapping_narrow<std::uint32_t>(
                                       ::foundation::core::bit_width(count | std::uint32_t{1} << kBits))
                                 - 1 - kBits;
        return (high << kBits) + (count >> high);
    }

    [[nodiscard]] CRUCIBLE_INLINE static RunRecord& record_(Records records, RunSlot slot) noexcept {
        return *__builtin_bit_cast(RunRecord*,
                                   static_cast<std::uint64_t>(records)
                                       + std::uint64_t{static_cast<std::uint32_t>(slot)} * sizeof(RunRecord));
    }
    [[nodiscard]] CRUCIBLE_INLINE RunRecord& run_(RunSlot slot) const noexcept { return record_(records_, slot); }
    [[nodiscard]] CRUCIBLE_INLINE GranuleWord& word_at_(std::uint64_t word) const noexcept {
        return *__builtin_bit_cast(GranuleWord*, words_ - word * sizeof(GranuleWord));
    }
    // The granule of a block that has its entry, and the entry (the records).
    [[nodiscard]] CRUCIBLE_INLINE static std::uint32_t entry_granule_(std::uint32_t first) noexcept {
        return (first + (kFewestGranules - 1)) / kFewestGranules * kFewestGranules;
    }
    [[nodiscard]] CRUCIBLE_INLINE ::foundation::core::Atomic<RunSlot>& entry_of_(std::uint32_t first) const noexcept {
        std::uint32_t const entry = (first + (kFewestGranules - 1)) / kFewestGranules;
        return word_at_(entry / GranuleWord::kEntries).entries[entry % GranuleWord::kEntries];
    }
    // The record of a live block, or none.  The caller has no turn, and the run can be a wrong one.
    [[nodiscard]] CRUCIBLE_INLINE RunSlot find_block_(GranuleRun run) const noexcept {
        if (entry_granule_(run.first) >= top()) [[unlikely]]
            return RunSlot::none;
        RunSlot const slot = entry_of_(run.first).load_acquire();
        return is_block_(slot, run) ? slot : RunSlot::none;
    }
    // True when the record is the one of a live block with these granules.  The record none has no state.
    [[nodiscard]] CRUCIBLE_INLINE bool is_block_(RunSlot slot, GranuleRun run) const noexcept {
        RunRecord const& block = run_(slot);
        if (block.state.load_acquire() != RunState::live) [[unlikely]]
            return false;
        // One compare for the two words of the run.
        return __builtin_bit_cast(std::uint64_t, block.run) == __builtin_bit_cast(std::uint64_t, run);
    }

    // Calls the body for each word of the bits with a granule of the run, with the bits of these granules.  The loop has only
    // whole words, so a long run costs some instructions for each 4 MiB.
    template <class Body>
    CRUCIBLE_INLINE static void each_word_(GranuleRun run, Body&& body) noexcept {
        if (run.is_empty()) return;
        std::uint32_t at = run.first;
        if (std::uint32_t const bit = at % kGranulesOfWord; bit != 0) {
            std::uint32_t const part = ::foundation::core::min(kGranulesOfWord - bit, run.count);
            ::foundation::linear::call_lent(body, at / kGranulesOfWord, bits_of_(bit, part));
            at += part;
        }
        std::uint32_t const last = run.end() / kGranulesOfWord;
        for (std::uint32_t word = at / kGranulesOfWord; word < last; ++word)
            ::foundation::linear::call_lent(body, word, ~std::uint64_t{0});
        at = ::foundation::core::max(at, last * kGranulesOfWord);
        if (at != run.end()) ::foundation::linear::call_lent(body, at / kGranulesOfWord, bits_of_(0, run.end() - at));
    }
    // Marks each granule of the run as one with a frame that is not aged, and counts the ones with no frame before.
    // Complexity: O(n) for n words.
    template <class Old>
    [[nodiscard, gnu::noinline]] std::uint32_t set_frames_(GranuleRun run, Old& old) noexcept {
        std::uint32_t fresh = 0;
        each_word_(run, [this, &fresh, &old](std::uint32_t word, std::uint64_t mask) noexcept {
            GranuleWord& bits = word_at_(word);
            old.add(word, bits.framed & mask);
            fresh +=
                ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::popcount(mask & ~bits.framed));
            bits.framed |= mask;
            bits.aged &= ~mask;
        });
        return fresh;
    }
    // Marks each granule of the run as one with no frame.  Complexity: O(n) for n words.
    void drop_bits_(GranuleRun run) noexcept {
        each_word_(run, [this](std::uint32_t word, std::uint64_t mask) noexcept {
            GranuleWord& bits = word_at_(word);
            bits.framed &= ~mask;
            bits.aged &= ~mask;
        });
    }
    // Marks each granule of the run as one whose frame is due.  Complexity: O(n) for n words.
    void set_due_(GranuleRun run) noexcept {
        each_word_(run, [this](std::uint32_t word, std::uint64_t mask) noexcept {
            GranuleWord& bits = word_at_(word);
            bits.framed |= mask;
            bits.aged |= mask;
        });
    }
    // Writes the bits of a warm run that has none.  The run stays warm.  Complexity: O(n) for n words, and O(1) for a run with
    // its bits.
    [[gnu::noinline]] void write_frames_(RunSlot slot) noexcept {
        RunRecord& run = run_(slot);
        if ((run.frames & RunFrames::kWritten) != 0) return;
        NoOldRuns old{};
        static_cast<void>(set_frames_(run.run, old));
        run.frames |= RunFrames::kWritten;
    }
    [[nodiscard]] std::uint32_t count_run_frames_(RunSlot slot) const noexcept {
        RunRecord const& run = run_(slot);
        return (run.frames & RunFrames::kWarm) != 0 ? run.run.count : count_frames(run.run);
    }
    // The granules of a word with no frame, and the aged ones.
    [[nodiscard]] CRUCIBLE_INLINE std::uint64_t cold_bits_(std::uint64_t word) const noexcept {
        GranuleWord const& bits = word_at_(word);
        return ~bits.framed | bits.aged;
    }
    // True when each granule of the run has a frame and none is aged.  A take of such a block writes no line of the bits.
    // Complexity: O(n) for n words, some of them with one instruction.
    [[nodiscard]] CRUCIBLE_INLINE bool is_warm_(GranuleRun run) const noexcept {
        std::uint64_t const first = run.first / kGranulesOfWord;
        std::uint64_t const last = (run.end() - 1) / kGranulesOfWord;
        std::uint64_t const from = ~std::uint64_t{0} << run.first % kGranulesOfWord;
        std::uint64_t const to = ~std::uint64_t{0} >> (kGranulesOfWord - 1 - (run.end() - 1) % kGranulesOfWord);
        if (first == last) return (cold_bits_(first) & from & to) == 0;
        std::uint64_t cold = (cold_bits_(first) & from) | (cold_bits_(last) & to);
        // The words lie in memory from the last one to the first one.
        for (std::uint64_t word = last - 1; word != first; --word)
            cold |= cold_bits_(word);
        return cold == 0;
    }
    [[nodiscard]] CRUCIBLE_INLINE static std::uint64_t bits_of_(std::uint32_t bit, std::uint32_t count) noexcept {
        return ~std::uint64_t{0} >> (kGranulesOfWord - count) << bit;
    }

    // A record for a new run.  The caller of the space opened one for each run that the open granules can have.
    [[nodiscard]] CRUCIBLE_INLINE RunSlot take_record_() noexcept {
        RunSlot const slot = freed_;
        if (slot != RunSlot::none) [[likely]] {
            freed_ = run_(slot).next.load_acquire();
            return slot;
        }
        RunSlot const fresh = unused_;
        unused_ = RunSlot{static_cast<std::uint32_t>(fresh) + 1};
        return fresh;
    }
    // Ends the record of a run that went into the run of the heir.  The pass goes on there, and the first granule that it
    // did not look at stays the same.
    CRUCIBLE_INLINE void drop_run_(Records records, RunSlot slot, RunSlot heir) noexcept {
        RunRecord& gone = record_(records, slot);
        gone.state.store_release(RunState::none);
        gone.next.store_release(freed_);
        gone.below = heir;
        freed_ = slot;
        if (pass_ == slot) pass_ = heir;
    }
    // Puts a new record between two neighbors.
    CRUCIBLE_INLINE static void put_beside_(Records records, RunSlot slot, RunSlot below, RunSlot above) noexcept {
        record_(records, slot).below = below;
        record_(records, slot).above = above;
        record_(records, below).above = slot;
        record_(records, above).below = slot;
    }
    // Makes a block of the granules in the record, which has its place between its neighbors.
    CRUCIBLE_INLINE void start_block_(Records records, RunSlot slot, GranuleRun run, std::uint32_t frames) noexcept {
        RunRecord& block = record_(records, slot);
        block.run = run;
        block.frames = ::foundation::core::wrapping_narrow<std::uint16_t>(frames);
        block.before = RunSlot::none;
        block.state.store_release(RunState::live);
        entry_of_(run.first).store_release(slot);
    }

    // A block whose pages went back to the kernel looks like one that nobody wrote, so no question is about it.
    void forget_samples_() noexcept {
        sample_.store_release(std::uint64_t{0});
        for (::foundation::core::Atomic<std::uint64_t>& sample : samples_)
            sample.store_release(std::uint64_t{0});
    }
    // True for the exact cut.  A block gets an exact place before the first answer too.  After an emptier first answer, it
    // gets a slot, although the habit is not known then.
    [[nodiscard]] CRUCIBLE_INLINE bool fills_its_blocks_(std::uint32_t count) const noexcept {
        return habit(count).fills_blocks();
    }
    // The granules that the program writes into a block of the count, by its habit.
    [[nodiscard]] std::uint16_t written_part_(std::uint32_t count) const noexcept {
        return ::foundation::core::wrapping_narrow<std::uint16_t>(habit(count).written_part(count));
    }
    // The room of a slot is a power of two that holds the longest block of these octaves, and at least 128 MiB.  So nearly
    // each slot has the room for each block.  A room costs parts of pages: 16 bytes of the table of the space for 2 MiB, and
    // a page of the page tables for 1 GiB.  So it is not longer than that.
    CRUCIBLE_INLINE void note_room_(std::uint32_t count) noexcept {
        if (count > room_) [[unlikely]]
            room_ =
                std::uint32_t{1} << ::foundation::core::max(::foundation::core::bit_width(count - 1), kLeastRoomBits);
    }
    [[nodiscard, gnu::noinline]] ShortTake take_slot_short_(std::uint32_t count) noexcept {
        note_room_(count);
        RunSlot const slot = pick_slot_(written_part_(count), count);
        if (slot == RunSlot::none) {
            std::uint32_t const noted = cut_noted_(count);
            return ShortTake{noted, noted == kNoGranule ? ShortEnd::missed : ShortEnd::placed};
        }
        start_in_slot_(slot, count);
        std::uint32_t const first = run_(slot).run.first;
        if (count > run_(slot).list) return ShortTake{first, ShortEnd::placed};
        turn_.end();
        return ShortTake{first, ShortEnd::owned};
    }
    // Makes a block of the place of an earlier one of the same count, whose frames are still there, and gives its first
    // granule or none.  Before the first slot of a size, the program had that place, so a new room would take the frames of
    // its written part a second time.  The block becomes a slot at its give (start_slot).  Complexity: as find_noted_.
    [[nodiscard, gnu::noinline]] std::uint32_t cut_noted_(std::uint32_t count) noexcept {
        std::uint32_t is_warm = 0;
        Spot const spot = find_noted_(count, is_warm);
        if (spot.hole == RunSlot::none || is_warm == 0) return kNoGranule;
        static_cast<void>(cut_(spot.hole, GranuleRun{spot.first, count}));
        return spot.first;
    }
    // The list of a slot by its written granules: four lists for each power of two, and the list 0 for a slot with no frame.
    [[nodiscard]] CRUCIBLE_INLINE static std::uint32_t slot_list_of_(std::uint32_t written) noexcept {
        return (list_of_(written) + 1) / 2;
    }
    // The free slot with the room for the count whose frames fit the written part best: the fewest frames that cover it, at
    // most two times as many, and else the most frames.  Complexity: O(1), at most kLooksForSlot slots on each side.
    [[nodiscard]] RunSlot pick_slot_(std::uint32_t part, std::uint32_t count) const noexcept {
        std::uint32_t const own = slot_list_of_(part);
        std::uint32_t const last = slot_list_of_(2 * part);
        std::uint32_t looks = kLooksForSlot;
        for (std::uint32_t list = own; list <= last; ++list) {
            for (RunSlot slot = slot_heads_.at(SlotListIndex::mask(list)); slot != RunSlot::none && looks != 0;
                 --looks) {
                RunRecord const& one = run_(slot);
                if (one.run.count >= count && one.written >= part) return slot;
                slot = one.next.load_acquire();
            }
        }
        looks = kLooksForSlot;
        for (std::uint32_t list = own + 1; list-- > 0 && looks != 0;) {
            for (RunSlot slot = slot_heads_.at(SlotListIndex::mask(list)); slot != RunSlot::none && looks != 0;
                 --looks) {
                RunRecord const& one = run_(slot);
                if (one.run.count >= count) return slot;
                slot = one.next.load_acquire();
            }
        }
        return RunSlot::none;
    }
    void start_in_slot_(RunSlot slot, std::uint32_t count) noexcept {
        leave_slot_list_(slot);
        RunRecord& block = run_(slot);
        std::uint32_t const framed = block.list;
        block.before = RoomOfBlock{.count = block.run.count, .framed = framed > count ? framed : 0U}.word();
        block.list = ::foundation::core::wrapping_narrow<std::uint16_t>(::foundation::core::min(framed, count));
        block.run.count = count;
        block.written = ::foundation::core::max(block.written, written_part_(count));
        block.frames = RunFrames::kInSlot;
        block.state.store_release(RunState::live);
        entry_of_(block.run.first).store_release(slot);
    }
    // Makes a slot of a given block.  It joins no hole, so the next block starts at the same page.  The take of a block in a
    // slot wrote its facts already (start_in_slot_, note_frames).
    CRUCIBLE_INLINE void give_slot_(RunSlot slot, GranuleRun run) noexcept {
        RunRecord& block = run_(slot);
        if ((block.frames & RunFrames::kInSlot) != 0) [[likely]] {
            RoomOfBlock const room = RoomOfBlock::of(block.before);
            block.run.count = room.count;
            if (room.framed != 0) [[unlikely]] {
                // The owner gave the frames of its own granules back, and the ones behind them are still there.
                if (block.list != run.count) return end_room_(slot, GranuleRun{run.end(), room.framed - run.count});
                block.list = ::foundation::core::wrapping_narrow<std::uint16_t>(room.framed);
            }
        } else {
            // The record of a slot tells its frames, so no granule of it has a bit.
            drop_bits_(run);
        }
        if (fills_its_blocks_(run.count) && block.list != 0) [[unlikely]]
            return split_slot_(slot);
        link_slot_(slot);
    }
    void leave_slot_list_(RunSlot slot) noexcept {
        RunRecord const& one = run_(slot);
        RunSlot const after = one.next.load_acquire();
        if (after != RunSlot::none) run_(after).before = one.before;
        if (one.before != RunSlot::none) {
            run_(one.before).next.store_release(after);
            return;
        }
        slot_heads_.set(SlotListIndex::mask(slot_list_of_(one.written)), after);
    }
    [[nodiscard]] CRUCIBLE_INLINE bool has_frames_of_full_blocks_(RunSlot slot) const noexcept {
        std::uint32_t const longest = run_(slot).list;
        return longest >= kFewestGranules && fills_its_blocks_(longest);
    }
    // Makes holes of the frames of each free slot whose octave fills its blocks now, and true when there was one.
    // Complexity: O(n) for n free slots.
    [[nodiscard, gnu::noinline]] bool end_full_slots_() noexcept {
        if (!has_full_slots_.exchange_acq_rel(false)) return false;
        bool is_any = false;
        for (std::uint32_t list = 1; list < kSlotListCount; ++list) {
            for (RunSlot slot = slot_heads_.at(SlotListIndex::mask(list)); slot != RunSlot::none;) {
                RunSlot const after = run_(slot).next.load_acquire();
                if (has_frames_of_full_blocks_(slot)) {
                    leave_slot_list_(slot);
                    split_slot_(slot);
                    is_any = true;
                }
                slot = after;
            }
        }
        return is_any;
    }
    // Makes a hole of the granules of a slot that had a block.  The rest of its addresses stays a slot with no frame, so
    // the exact cut puts no block there.  Complexity: O(n) for n words of the bits.
    [[gnu::noinline]] void split_slot_(RunSlot slot) noexcept {
        RunRecord& one = run_(slot);
        GranuleRun const used{one.run.first, one.list};
        std::uint32_t const rest = one.run.count - used.count;
        if (rest != 0 && are_rooms_ended_.load_acquire()) return end_room_(slot, used);
        NoOldRuns old{};
        if (rest != 0) {
            RunSlot const gap = take_record_();
            put_beside_(records_, gap, slot, one.above);
            RunRecord& behind = run_(gap);
            behind.run = GranuleRun{used.end(), rest};
            behind.list = 0;
            behind.written = 0;
            link_slot_(gap);
            one.run = used;
        }
        static_cast<void>(set_frames_(used, old));
        one.before = RunSlot::none;
        static_cast<void>(free_run_(slot, used, RunFrames::kWarm | RunFrames::kWritten));
    }
    // Makes a hole of the whole room of a slot.  Only the framed granules of it have a frame.  A note of the time before the
    // slot can name granules there that lost their frames, so no earlier note tells of a warm place.  Complexity: O(n) for n
    // words of the bits.
    [[gnu::noinline]] void end_room_(RunSlot slot, GranuleRun framed) noexcept {
        RunRecord& one = run_(slot);
        NoOldRuns old{};
        first_warm_ = noted_;
        static_cast<void>(set_frames_(framed, old));
        one.frames = RunFrames::kWritten;
        one.before = RunSlot::none;
        static_cast<void>(free_run_(slot, one.run, RunFrames::kWritten));
    }
    // The look of a pass at a live block.  A short block can stand in the slot of a long one for a long time, and no free
    // slot tells of the frames behind it.  The first pass marks the block.  The next one cuts the rest of the room off, and
    // its frames are due at once.  Complexity: O(1), and O(n) for n words of the bits for a cut.
    void look_behind_(RunSlot slot) noexcept {
        RunRecord& block = run_(slot);
        RoomOfBlock const room = RoomOfBlock::of(block.before);
        if (room.framed == 0) return;
        if (!room.is_old) {
            block.before = RoomOfBlock{.count = room.count, .framed = room.framed, .is_old = true}.word();
            return;
        }
        std::uint32_t const own = block.run.count;
        RunSlot const behind = take_record_();
        put_beside_(records_, behind, slot, block.above);
        RunRecord& rest = run_(behind);
        rest.run = GranuleRun{block.run.end(), room.count - own};
        rest.frames = RunFrames::kWritten;
        rest.before = RunSlot::none;
        rest.state.store_release(RunState::rest);
        set_due_(GranuleRun{block.run.end(), room.framed - own});
        block.before = RoomOfBlock{.count = own}.word();
    }
    // Gives the rest of a room back to the slot in front of it, whose block can be a different one by now.  With a frame that
    // the kernel did not take, and with no such slot, the rest becomes a hole.  The pass goes on behind it.  Complexity: O(n)
    // for n words of the bits.
    void join_rest_(RunSlot slot) noexcept {
        RunRecord const& rest = run_(slot);
        RunSlot const below = rest.below;
        RunRecord& lower = run_(below);
        RunState const state = lower.state.load_acquire();
        bool const is_slot = state == RunState::slot;
        bool const is_block = state == RunState::live || state == RunState::returned;
        RoomOfBlock room = is_slot  ? RoomOfBlock{.count = lower.run.count}
                         : is_block ? RoomOfBlock::of(lower.before)
                                    : RoomOfBlock{};
        bool const has_slot = room.is_room() && room.count + rest.run.count <= RoomOfBlock::kMostGranules;
        if (!has_slot || count_frames(rest.run) != 0) {
            static_cast<void>(free_run_(slot, rest.run, RunFrames::kWritten));
            return;
        }
        room.count += rest.run.count;
        if (is_slot) {
            lower.run.count = room.count;
        } else {
            lower.before = room.word();
        }
        RunSlot const above = rest.above;
        lower.above = above;
        run_(above).below = below;
        drop_run_(records_, slot, below);
        pass_ = above;
    }
    CRUCIBLE_INLINE void link_slot_(RunSlot slot) noexcept {
        RunRecord& one = run_(slot);
        one.frames = 0;
        one.state.store_release(RunState::slot);
        std::uint32_t const list = slot_list_of_(one.written);
        RunSlot const after = slot_heads_.at(SlotListIndex::mask(list));
        one.next.store_release(after);
        one.before = RunSlot::none;
        if (after != RunSlot::none) run_(after).before = slot;
        slot_heads_.set(SlotListIndex::mask(list), slot);
    }
    // Makes a hole of a slot that no block used for a whole period, and joins it with the holes beside it.  The granules of
    // its blocks can have frames, and they are due at once.  A note of the time before the slot can name granules there that
    // lost their frames, so no earlier note tells of a warm place.  Complexity: O(n) for n words of the bits.
    [[gnu::noinline]] void end_slot_(RunSlot slot) noexcept {
        first_warm_ = noted_;
        leave_slot_list_(slot);
        RunRecord& one = run_(slot);
        set_due_(GranuleRun{one.run.first, one.list});
        one.frames = RunFrames::kWritten;
        one.before = RunSlot::none;
        static_cast<void>(free_run_(slot, one.run, RunFrames::kWritten));
    }

    // Puts a hole in front of a list, which is the one of its count.
    CRUCIBLE_INLINE void link_(Records records, RunSlot slot, std::uint32_t list) noexcept {
        RunRecord& hole = record_(records, slot);
        RunSlot const after = heads_.at(ListIndex::mask(list));
        hole.next.store_release(after);
        hole.before = RunSlot::none;
        hole.list = ::foundation::core::wrapping_narrow<std::uint16_t>(list);
        heads_.set(ListIndex::mask(list), slot);
        if (after != RunSlot::none) {
            record_(records, after).before = slot;
            return;
        }
        ListWord const word = ListWord::mask(list / 64);
        filled_.set(word, filled_.at(word) | std::uint64_t{1} << list % 64);
    }
    CRUCIBLE_INLINE void unlink_(Records records, RunSlot slot) noexcept {
        if (loose_ == slot) loose_ = RunSlot::none;
        leave_list_(records, slot);
    }
    CRUCIBLE_INLINE void leave_list_(Records records, RunSlot slot) noexcept {
        RunRecord const& hole = record_(records, slot);
        RunSlot const after = hole.next.load_acquire();
        RunSlot const before = hole.before;
        if (after != RunSlot::none) record_(records, after).before = before;
        if (before != RunSlot::none) {
            record_(records, before).next.store_release(after);
            return;
        }
        heads_.set(ListIndex::mask(hole.list), after);
    }
    // Gives a hole other granules.  It is the loose hole then (the places).
    CRUCIBLE_INLINE void resize_(Records records, RunSlot slot, GranuleRun run) noexcept {
        record_(records, slot).run = run;
        if (loose_ == slot) return;
        settle_loose_(records);
        loose_ = slot;
    }
    // Puts the loose hole into the list of its count.
    CRUCIBLE_INLINE void settle_loose_(Records records) noexcept {
        RunSlot const slot = loose_;
        if (slot == RunSlot::none) return;
        loose_ = RunSlot::none;
        std::uint32_t const list = list_of_(record_(records, slot).run.count);
        if (record_(records, slot).list == list) return;
        leave_list_(records, slot);
        link_(records, slot, list);
    }

    // The first hole of the lists that is long enough, or none (the places).
    [[nodiscard]] CRUCIBLE_INLINE RunSlot find_listed_(std::uint32_t count) noexcept {
        settle_loose_(records_);
        std::uint32_t const own = list_of_(count);
        RunSlot const head = heads_.at(ListIndex::mask(own));
        if (head != RunSlot::none && run_(head).run.count >= count) return head;
        std::uint32_t word = (own + 1) / 64;
        std::uint64_t rest = filled_.at(ListWord::mask(word)) & (~std::uint64_t{0} << (own + 1) % 64);
        for (;;) {
            while (rest == 0) {
                if (++word == kListWords) return RunSlot::none;
                rest = filled_.at(ListWord::mask(word));
            }
            RunSlot const first = heads_.at(ListIndex::mask(
                word * 64 + ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(rest))));
            if (first != RunSlot::none) [[likely]]
                return first;
            // The list lost its last hole after its bit came.
            filled_.set(ListWord::mask(word), filled_.at(ListWord::mask(word)) & ~(rest & -rest));
            rest &= rest - 1;
        }
    }
    // A place for a block of the count: the one of a note, and else the start of a hole.  It writes 1 into is_warm when each
    // granule of the place has a frame and is not aged, and it leaves a 0 for a place whose bits tell.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE Spot find_spot_(std::uint32_t count, std::uint32_t& is_warm) noexcept {
        Spot const noted = find_noted_(count, is_warm);
        if (noted.hole != RunSlot::none) return noted;
        return find_free_(count, is_warm);
    }
    // The start of the first hole that is long enough.  Complexity: O(1), four words for the lists.
    [[nodiscard]] CRUCIBLE_INLINE Spot find_free_(std::uint32_t count, std::uint32_t& is_warm) noexcept {
        RunSlot slot = find_listed_(count);
        if (slot == RunSlot::none || is_in_a_call_(GranuleRun{run_(slot).run.first, count})) {
            // A space with no start has no free granule, and no records.
            if (free_ < count) return Spot{};
            slot = run_(RunSlot::end).below;
            RunRecord const& last = run_(slot);
            if (last.state.load_acquire() != RunState::hole || last.run.count < count
                || is_in_a_call_(GranuleRun{last.run.first, count}))
                return Spot{};
        }
        is_warm = run_(slot).frames & RunFrames::kWarm;
        std::uint32_t first = run_(slot).run.first;
        if (count >= kGranulesOfStart) [[unlikely]]
            first += lead_in_hole_(slot, count);
        return Spot{slot, first};
    }
    // The granules between the start of a hole and a long block in it (the starts).  They keep frames that the block could
    // use, so there are none when the hole would then serve one block of the count less.
    [[nodiscard, gnu::noinline]] std::uint32_t lead_in_hole_(RunSlot slot, std::uint32_t count) const noexcept {
        RunRecord const& hole = run_(slot);
        std::uint32_t const lead = lead_of_(hole.below, hole.run, count, StartPeriod::of_a_hole);
        if (lead == 0 || (hole.run.count - lead) / count != hole.run.count / count) return 0;
        return is_in_a_call_(GranuleRun{hole.run.first + lead, count}) ? 0 : lead;
    }
    // True for a long block, and for a slot with and with no block.  Programs read these together (the starts).
    [[nodiscard]] static bool has_long_reads_(RunRecord const& run) noexcept {
        RunState const state = run.state.load_acquire();
        bool const is_block = state == RunState::live || state == RunState::returned;
        if (is_block && RoomOfBlock::of(run.before).is_room()) return true;
        return (is_block || state == RunState::slot) && run.run.count >= kGranulesOfStart;
    }
    // The granules that a block of the count leaves free at the start of the run, so that it starts at no place of a long
    // block below it (the starts), or none for a shorter block and for a run with no room.  Complexity: O(1), at most
    // kRunsBelowAStart records.
    [[nodiscard]] std::uint32_t lead_of_(RunSlot below, GranuleRun free, std::uint32_t count,
                                         StartPeriod period) const noexcept {
        if (count < kGranulesOfStart) return 0;
        // One bit for each unit behind the start that is a place of a block below.
        std::uint32_t taken = 0;
        for (std::uint32_t step = 0; step < kRunsBelowAStart && below != RunSlot::bottom; ++step) {
            RunRecord const& run = run_(below);
            std::uint32_t const behind = (run.run.first - free.first) % static_cast<std::uint32_t>(period);
            if (behind % kFewestGranules == 0 && behind < 32 * kFewestGranules && has_long_reads_(run))
                taken |= std::uint32_t{1} << behind / kFewestGranules;
            below = run.below;
        }
        std::uint32_t const lead =
            kFewestGranules
            * ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(~taken));
        return lead + count > free.count ? 0 : lead;
    }
    // Makes a hole of the granules from the top up to the start of a place.  None of them had a frame.
    [[gnu::noinline]] void open_lead_(std::uint32_t start) noexcept {
        RunSlot const slot = take_record_();
        put_beside_(records_, slot, run_(RunSlot::end).below, RunSlot::end);
        GranuleRun const lead{top(), start - top()};
        constexpr std::uint32_t kNoFrame = RunFrames::kWritten | RunFrames::kUnused;
        run_(slot).run = lead;
        run_(slot).frames = kNoFrame;
        run_(slot).before = RunSlot::none;
        raise_top_(lead.end());
        static_cast<void>(free_run_(slot, lead, kNoFrame));
    }
    // Takes the place out of the hole and makes a block of it.  The parts of the hole beside it stay holes, and the first
    // one of them keeps the record of the hole.  So a note of another place there finds its hole at once.  Each part has the
    // facts of the hole about its frames.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE RunSlot cut_(RunSlot slot, GranuleRun place) noexcept {
        Records const records = records_;
        RunRecord& hole = record_(records, slot);
        GranuleRun const whole = hole.run;
        std::uint16_t const frames = hole.frames;
        free_ -= place.count;
        if (whole == place) {
            unlink_(records, slot);
            start_block_(records, slot, place, frames);
            return slot;
        }
        RunSlot const block = take_record_();
        if (whole.first == place.first) {
            put_beside_(records, block, hole.below, slot);
            resize_(records, slot, GranuleRun{place.end(), whole.count - place.count});
        } else {
            put_beside_(records, block, slot, hole.above);
            resize_(records, slot, GranuleRun{whole.first, place.first - whole.first});
            if (whole.end() != place.end()) {
                RunSlot const rest = take_record_();
                put_beside_(records, rest, block, record_(records, block).above);
                RunRecord& behind = record_(records, rest);
                behind.run = GranuleRun{place.end(), whole.end() - place.end()};
                behind.frames = frames;
                behind.state.store_release(RunState::hole);
                link_(records, rest, list_of_(behind.run.count));
            }
        }
        start_block_(records, block, place, frames);
        return block;
    }

    // Makes one hole of a block and of the holes beside it, and gives the record of that hole.  The hole has the facts of
    // RunFrames that the block and each of these holes have.  The record of the block tells if its bits are written, because
    // a join with a hole that has none writes the bits of each of them (write_each_).  Complexity: O(1), and one write of the
    // bits for a run that has none.
    CRUCIBLE_INLINE RunSlot free_run_(RunSlot slot, GranuleRun run, std::uint32_t frames) noexcept {
        Records const records = records_;
        RunRecord& own = record_(records, slot);
        free_ += run.count;
        RunSlot const below = own.below;
        RunSlot const above = own.above;
        RunRecord& lower = record_(records, below);
        RunRecord& upper = record_(records, above);
        if (lower.state.load_acquire() == RunState::hole) {
            std::uint32_t count = lower.run.count + run.count;
            RunSlot behind = above;
            frames &= lower.frames;
            if (upper.state.load_acquire() == RunState::hole) {
                count += upper.run.count;
                behind = upper.above;
                frames &= upper.frames;
                unlink_(records, above);
                drop_run_(records, above, below);
            }
            if ((frames & RunFrames::kWritten) == 0) [[unlikely]]
                frames |= write_each_(slot, below, behind == above ? RunSlot::none : above);
            lower.frames = ::foundation::core::wrapping_narrow<std::uint16_t>(frames);
            lower.above = behind;
            record_(records, behind).below = below;
            drop_run_(records, slot, below);
            resize_(records, below, GranuleRun{lower.run.first, count});
            return below;
        }
        if (upper.state.load_acquire() == RunState::hole) {
            frames &= upper.frames;
            if ((frames & RunFrames::kWritten) == 0) [[unlikely]]
                frames |= write_each_(slot, above, RunSlot::none);
            upper.frames = ::foundation::core::wrapping_narrow<std::uint16_t>(frames);
            upper.below = below;
            lower.above = above;
            drop_run_(records, slot, above);
            resize_(records, above, GranuleRun{run.first, run.count + upper.run.count});
            return above;
        }
        own.frames = ::foundation::core::wrapping_narrow<std::uint16_t>(frames);
        own.state.store_release(RunState::hole);
        link_(records, slot, list_of_(run.count));
        return slot;
    }
    // Writes the bits of each of the runs that has none, and gives the fact that they are there.  The record none has no run.
    [[nodiscard, gnu::noinline]] std::uint32_t write_each_(RunSlot block, RunSlot beside, RunSlot other) noexcept {
        write_frames_(block);
        write_frames_(beside);
        write_frames_(other);
        return RunFrames::kWritten;
    }
    // Each granule of a block has a frame and is not aged, so its hole starts warm.
    CRUCIBLE_INLINE void give_(RunSlot slot, GranuleRun run) noexcept {
        std::uint32_t const frames = run_(slot).frames;
        if ((frames & (RunFrames::kInSlot | RunFrames::kStartsSlot)) != 0) [[unlikely]]
            return give_slot_(slot, run);
        note_(run, free_run_(slot, run, frames | RunFrames::kWarm));
    }
    void put_back_(RunSlot slot) noexcept {
        RunRecord const& place = run_(slot);
        if ((place.frames & RunFrames::kInSlot) != 0) return give_slot_(slot, place.run);
        static_cast<void>(free_run_(slot, place.run, place.frames));
    }
    [[gnu::noinline]] void push_(RunSlot slot) noexcept {
        RunRecord& block = run_(slot);
        block.state.store_release(RunState::returned);
        turn_.push(block.next, slot);
    }
    // Gives each block of the stack.
    [[gnu::noinline]] void drain_stack_() noexcept {
        for (RunSlot at = turn_.take_returned(); at != RunSlot::none;) {
            RunSlot const below = run_(at).next.load_acquire();
            give_(at, run_(at).run);
            at = below;
        }
    }

    CRUCIBLE_INLINE void note_(GranuleRun run, RunSlot hole) noexcept {
        NoteIndex const at = NoteIndex::mask(noted_);
        notes_.set(at, run);
        note_holes_.set(at, hole);
        ++noted_;
        marks_ = marks_ << kMarkBits | mark_of_count_(run.count);
    }
    // The place of the last noted block with the count, with the hole that holds it now.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE Spot find_noted_(std::uint32_t count, std::uint32_t& is_warm) noexcept {
        // The lowest mark belongs to the last note.  A mark that is equal gives its highest bit here.  Two counts can have
        // one mark, and a mark above an equal one can give its bit too, so the count of the note decides.
        std::uint64_t const differences = marks_ ^ mark_of_count_(count) * kEachMark;
        std::uint64_t equal = (differences - kEachMark) & ~differences & kEachMark << (kMarkBits - 1);
        for (; equal != 0; equal &= equal - 1) {
            auto const bit = ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(equal));
            std::uint32_t const age = bit / kMarkBits;
            NoteIndex const at = NoteIndex::mask(noted_ - 1 - age);
            GranuleRun const place = notes_.at(at);
            if (place.count != count) [[unlikely]]
                continue;
            marks_ &= ~(((std::uint64_t{1} << kMarkBits) - 1) << age * kMarkBits);
            RunSlot const hole = find_hole_of_(note_holes_.at(at), place);
            if (hole == RunSlot::none || is_in_a_call_(place)) break;
            is_warm = run_(hole).frames & RunFrames::kWarm;
            if (age < noted_ - first_warm_) is_warm = 1;
            return Spot{hole, place.first};
        }
        return Spot{};
    }
    // The hole that holds the whole place, or none.  The walk starts at a record that had it.  That run can be a part of
    // another one since (drop_run_), and a new run can use the record.  Each run names its neighbors, so the walk goes on
    // from each record.
    [[nodiscard]] CRUCIBLE_INLINE RunSlot find_hole_of_(RunSlot slot, GranuleRun place) const noexcept {
        for (std::uint32_t step = 0; step < kStepsToHole && slot != RunSlot::none; ++step) {
            RunRecord const& run = run_(slot);
            RunState const state = run.state.load_acquire();
            if (state == RunState::none || place.first < run.run.first) {
                slot = run.below;
            } else if (place.first >= run.run.end()) {
                slot = run.above;
            } else {
                bool const is_free = state == RunState::hole && place.end() <= run.run.end();
                return is_free ? slot : RunSlot::none;
            }
        }
        return RunSlot::none;
    }

    // The one writer of the top.  Each block and each hole ends at the top or before it, so a lower one would leave some of
    // them behind it, where no function of the space finds them.
    CRUCIBLE_INLINE void raise_top_(std::uint32_t end) noexcept {
        CRUCIBLE_FATAL_INVARIANT(end > top());
        run_(RunSlot::end).run.first = end;
        top_.store_release(end);
    }

    [[nodiscard]] CRUCIBLE_INLINE bool is_in_a_call_(GranuleRun run) const noexcept {
        if (in_call_.size() == 0) [[likely]]
            return false;
        return meets_call_(run);
    }
    [[nodiscard, gnu::cold, gnu::noinline]] bool meets_call_(GranuleRun run) const noexcept {
        for (GranuleRun const& held : in_call_)
            if (held.overlaps(run)) return true;
        return false;
    }

    // The first due granules of a part of a hole, at most the given count, or an empty run at the place where the search
    // stopped.  It ages each granule before that place.  Complexity: O(n) for n words, which it takes from words.
    [[nodiscard]] GranuleRun find_due_(GranuleRun part, std::uint32_t most, std::uint32_t& words) noexcept {
        for (std::uint32_t at = part.first; at != part.end();) {
            if (words == 0) return GranuleRun{at, 0};
            --words;
            std::uint32_t const bit = at % kGranulesOfWord;
            std::uint32_t const count = ::foundation::core::min(kGranulesOfWord - bit, part.end() - at);
            GranuleWord& bits = word_at_(at / kGranulesOfWord);
            std::uint64_t const mask = bits_of_(bit, count);
            std::uint64_t const due = bits.framed & bits.aged & mask;
            if (due == 0) {
                if (std::uint64_t const young = bits.framed & mask; young != 0) bits.aged |= young;
                at += count;
                continue;
            }
            auto const start = ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(due));
            bits.aged |= bits.framed & mask & ~(~std::uint64_t{0} << start);
            std::uint32_t const first = at - bit + start;
            GranuleRun const rest{first, part.end() - first};
            return GranuleRun{rest.first, count_due_(rest, most)};
        }
        return GranuleRun{part.end(), 0};
    }
    // The due granules at the start of a run, at most the given count.  Complexity: O(n) for n words.
    [[nodiscard]] std::uint32_t count_due_(GranuleRun run, std::uint32_t most) const noexcept {
        std::uint32_t const limit = ::foundation::core::min(run.count, most);
        std::uint32_t count = 0;
        while (count < limit) {
            std::uint32_t const at = run.first + count;
            std::uint32_t const bit = at % kGranulesOfWord;
            GranuleWord const& bits = word_at_(at / kGranulesOfWord);
            std::uint64_t const due = (bits.framed & bits.aged) >> bit;
            auto const more = ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_one(due));
            count += more;
            if (more != kGranulesOfWord - bit) break;
        }
        return ::foundation::core::min(count, limit);
    }

    SpaceTurn turn_{};
    ::foundation::core::Atomic<std::uint32_t> top_{std::uint32_t{0}};
    std::uint32_t first_ = 0;
    // The first granule past the space.
    std::uint32_t limit_ = 0;
    std::uint32_t open_end_ = 0;
    std::uint32_t growths_ = 0;
    // The granules of all holes.
    std::uint32_t free_ = 0;
    // The records that no run uses: the last one that a run left, and the first one that no run ever had.
    RunSlot freed_ = RunSlot::none;
    RunSlot unused_ = RunSlot::none;
    // The records, and the address that the word 0 would have in this table.  Another space has the granules of that word, so
    // the address can lie outside of the table.
    Records records_{};
    std::uint64_t words_ = 0;
    // The pass: its record, and the first granule that it did not look at, which lies in that run or behind it.
    RunSlot pass_ = RunSlot::none;
    std::uint32_t pass_at_ = 0;
    // The count of the notes, and the count of them at the last step of the purge: the places of the earlier ones can have
    // aged granules.  When the count of the notes wraps, a warm place can pass for another one, and no other place for a
    // warm one.
    std::uint32_t noted_ = 0;
    std::uint32_t first_warm_ = 0;
    // The marks of the last kKeptNotes notes, the last one in the lowest bits, the notes, and the holes that got them.
    std::uint64_t marks_ = 0;
    ::foundation::core::FixedArray<GranuleRun, kKeptNotes> notes_{};
    ::foundation::core::FixedArray<RunSlot, kKeptNotes> note_holes_{};
    // The hole whose list can be the one of an earlier count, or none (the places).
    RunSlot loose_ = RunSlot::none;
    ::foundation::core::FixedArray<std::uint64_t, kListWords> filled_{};
    ::foundation::core::FixedArray<RunSlot, kListCount> heads_{};
    ::foundation::core::FixedList<GranuleRun, kRunsOfCall> in_call_{};
    // The habits of the program, one for each power of two (the slots).
    ::foundation::core::Atomic<QuestionWait> question_{};
    ::foundation::core::Atomic<BlockHabit> habits_[kOctaves]{};
    // The block of the next question, or the empty run.
    ::foundation::core::Atomic<std::uint64_t> sample_{std::uint64_t{0}};
    // The last block of each octave while its habit is unknown.
    ::foundation::core::Atomic<std::uint64_t> samples_[kOctaves]{};
    ::foundation::core::FixedArray<RunSlot, kSlotListCount> slot_heads_{};
    // True after an octave turned full, until the exact cut looked at all free slots.  A live slot of that time gives its
    // frames to its later blocks, or a pass takes them.
    ::foundation::core::Atomic<bool> has_full_slots_{false};
    // The granules of the room of the next slot, and true after the kernel refused to open one.
    std::uint32_t room_ = 0;
    ::foundation::core::Atomic<bool> are_rooms_ended_{false};
};

}  // namespace foundation::alloc
