#pragma once

// The box between a heap and the purger of the process.
//
//   RunBox      some runs of free pages of one heap that the purger gives back
//   HeapBoxes   the two boxes of one heap
//   BoxedRun    one run of a box
//   BoxTurns    the words of a box that tell whose turn it is
//   BoxName     the heap of a box, and the place of the box in the heap
//   BoxChain    the full boxes that wait for the purger
//   DueEpoch    the epoch in which a free page of a heap is due
//   BoxBatch    the runs of some boxes, for one call of the kernel
//
// Box
//   A slice of a page step finds runs of free pages (foundation/alloc/FreePages.h).  The call
//   that gives them back takes a millisecond and more, and a take of a slow heap would wait for
//   it.  So such a heap puts its runs into its boxes, and the purger makes the calls.  The heap
//   reads the answer for a box at a later slow path, and only then it fills that box again.
//
//   The pages of a box stay free in the bitmaps.  So each take gets the block that it would get
//   with no box, and no address depends on the clock of the purger.  A take that gets a block on
//   a page of a box with no answer settles the box before it gives the block out: it takes the page
//   back, or it waits for the end of the call.  Before a chunk with such a page leaves the heap, and at the end
//   of a thread, the heap takes its boxes back.  When no call ran, it makes a call itself, so few
//   pages of a box wait for the purge of a dirty chunk.
//
// Boxes of a heap
//   A heap that makes its own calls gives the runs of one slice back at each slice.  A heap with one
//   box waits for the purger in between, so its pages stay longer.  With two boxes, one slice finds
//   the runs for both.  So a heap whose slow paths are spread out gives its pages back in less time than
//   with own calls, and the bound holds for one whose slow paths come in a burst.
//   The boxes lie in the tail of the slot of their heap (HeapBoxes), in a page that also holds the
//   last bin stacks.  So they use no page more.  The zero bytes of a fresh slot are idle boxes with no
//   run, so nothing writes a box before its first run.
//
// Bound
//   A box holds at most the pages of one call, kBoxCallPages.  So 32 MiB of free pages at most wait
//   in the boxes of one heap, and for a process so much for each thread with a slow heap.  They are
//   pages that the heap would keep up to its next slices.  Nothing bounds the sum for the process.
//   A thread can have many slow paths between two looks of the purger and then sleep, and no other
//   thread can walk its heap.  With own calls, the heap gives the runs of one slice back in each
//   kPageSliceGap slow paths.  So each box that a slice fills stands for one slice with own calls.  When
//   the slow paths of these slices went by and each box is still full, the heap gives the runs of its next
//   slice back itself, and the boxes wait for the purger beside that call (HeapBoxes::is_slice_due).
//   Thus a heap that sleeps after a burst keeps about what it would keep with own calls, and the pages of
//   its boxes up to the next look of the purger.  A box has room for fewer runs than an own call, so a
//   heap of many short runs keeps some of them longer.
//   A purger can have no CPU.  So when a step has no rest and the purger gives no answer in
//   kPathsToAnAnswer slow paths, the heap goes on alone up to its next look: it takes its boxes back,
//   and it makes each call itself.
//
// Wait
//   A take that needs a page of a box in a call waits for the rest of that call, of at most
//   kBoxCallPages.  It cannot take a different free block in its place, because its address would
//   then depend on the moment of the call.  A take of a page of a box that no call holds takes the
//   page back.  While the purger reads the runs of that box, the take waits for the end of the read,
//   which is some instructions, and longer when the purger loses its CPU there.
//   A slow path makes at most one call for the pages of its heap, and it waits for at most one.  One
//   purger makes one call at a time.  The heap first cancels each box that no call holds, and then it
//   waits for the others.  The ones that are still busy are all in the call that runs, because the purger
//   marks a box busy only when its next call has room for it.  After its call or its wait, the slow
//   path offers no box again (HeapBoxes::is_call_spent), so no later call can hold a page that it
//   needs.  Only the call of a slice beside full boxes and a wait can come in one slow path, when the take
//   behind the slice needs a page of the call that runs.  Each other slow path has one of the two, because
//   a heap that took its boxes back makes no call while a call of the purger holds one of them.
//   Nothing bounds the time of the wait.  The call takes about 2 ms on a quiet host.  While the
//   kernel compacts the memory of the host, one call can take more than 100 ms.  The purger can also
//   lose its CPU in the middle of the call, and the take waits for that time too.  With eight
//   threads on the CPU of the purger, one take of 31.9 ms held 25.5 ms of it.  So a purger needs a
//   CPU that it does not share.
//
// Turns
//   One word holds the turn, and each edge belongs to one side.
//     idle       no chain holds the box
//     full       a chain holds it, and the purger can take its runs
//     cancelled  a chain holds it, and the owner took the runs back
//     read       the purger reads the runs, to find if its call has room for them
//     busy       the purger gives the runs back, and no chain holds the box
//     done       the call ended, and the owner did not see the answer
//   The owner moves idle and cancelled to full, full to cancelled, and done to idle.  The purger
//   moves full to read, read to busy, busy to done, and cancelled to idle.  A purger that has no
//   room for a box moves it from read to full again, before its call, and one that ends moves full
//   to idle.  So an idle or a cancelled box that still has runs belongs to its owner, which offers it
//   again.  The turn read lasts for some instructions, and the owner waits for its end.
//   Only the owner writes the runs, and only while the box is idle, cancelled or done.
//   In a visit, the purger stands for the owner of a heap at rest (the visits of
//   foundation/alloc/HeapState.h).  It fills an idle box and moves it from idle to busy, with no chain.  So
//   a purger that serves no chain gives the pages of a heap at rest back too, and no other heap puts a
//   box in front of it.
//
// Late answer
//   The read of an answer writes the page sets of each slab with a run, which are lines that no take
//   needs.  So the owner takes a served box back and leaves its runs and its answer in it
//   (HeapBoxes::note_answer_of).  It reads the answer before the next walk of a slice.  The frames went at
//   the call, so an answer that waits holds no memory.
//   No later call has these pages, so a take of one of them asks nothing and leaves the runs as they are.
//   The answer can then be old: the take gave the page a new frame.  The aged set tells it
//   (foundation/alloc/Metadata.h).  Each page of a run is aged.  A take removes its pages from that set, and
//   only a walk adds a page to it.  So the read makes only the pages clean that are still aged.  The sets of a
//   full slab have no meaning, and the give-back that frees its first slot empties them.
//   A box with no answer is open.  Only an open box waits for a purger, brings an event of its heap or a look
//   at the end of a task, and has a bit in the records of its slabs that a take needs.  A chunk that leaves
//   the heap and the end of a thread ask for each box with runs, because a late read writes into the records
//   of their chunks.  A take meets an old bit of a box that is not open, compares it with the open boxes in
//   the line of its heap, and clears it.
//
// Chain
//   A heap pushes each full box onto one chain of the process, and a purger takes the whole
//   chain with one exchange.  The word of the chain also tells if a purger serves it.  A push
//   onto a closed chain fails, and the heap makes the call itself.  The purger that ends closes
//   the chain with the exchange that takes its boxes.  So a box is never in a chain that nobody
//   serves.
//
// Due pages
//   A page that is free in two page steps goes back, and a flip of the purge epoch starts the next
//   step of each heap (foundation/alloc/Purge.h).  A slice that finds a page which is free for the
//   first time tells the epoch after the present one.  A step can go on after a flip, so this is not
//   always the epoch after the one of the step.  The purger reads that word after a flip.  When a
//   page is due, it looks at the boxes soon after the flip, and else it sleeps up to its next step.
//   The heaps raise the word and the purger only reads it.  So a step that starts beside a flip
//   loses no word, and no clear loses its own.
//   A flip can come between the load of the epoch and the tell of a slice, which are some
//   instructions apart.  The purger read the word before that tell, so it does not look early after
//   this flip.  A box with the page then waits up to the look of the next step, which is one decay
//   time at most (2 s, kHostChunkDecay of fixy/os/ChunkPurger.h).
//
// Fork
//   A child of a fork has no purger of its parent, so no busy box of it ends.  A box keeps the
//   count of the repairs of its process from its last offer (the repair after a fork of
//   foundation/alloc/Root.h).  A box with a different count is one of the parent.  Its owner
//   takes the runs back with no look at the turn, and the repair leaves the chain empty and
//   closed.  A purger of the child touches no box before that repair.
//
// Users
//   The page step of a heap (src/foundation/alloc/PageStep.cpp) is the owner, and the root
//   (src/foundation/alloc/Root.cpp) is the side of the purger.
//
// The programs of test/model/test_model_run_box.cpp run the turns and the chain in each order of
// their steps, beside a purger that ends and in a child of a fork.
//
// This header is in the layer F0_primitives of utils/rule-table.txt.  It makes no call of the
// kernel.

#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/alloc/ChunkMap.h>
#include <foundation/alloc/FreePages.h>
#include <foundation/alloc/Metadata.h>
#include <foundation/alloc/OwnerMap.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Arithmetic.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/BitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Id.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>

#include <cstdint>

namespace foundation::alloc {

namespace detail {

// The doors of the root, the one maker of a BoxBatch.  src/foundation/alloc/Root.cpp defines it.
struct RootDoor;

}  // namespace detail

// The most pages of one call for some boxes: 16 MiB.  The pages of one box fit in it.  A larger call keeps a
// take waiting longer and gives no page back sooner (the wait).  A smaller one needs more slow paths for a
// step, so a program of mixed sizes holds more memory after a flip.
inline constexpr std::uint32_t kBoxCallPages = std::uint32_t{16} << (20 - kPageShift);

// The boxes of one heap, and the place of one of them (the boxes of a heap).
inline constexpr std::size_t kBoxesOfHeap = 2;
using BoxPlace = ::foundation::core::Index<kBoxesOfHeap>;

// The bit of a box in the records of the slabs (the box marks of foundation/alloc/Metadata.h).
[[nodiscard]] constexpr BoxMarks mark_of(BoxPlace place) noexcept {
    return BoxMarks{::foundation::core::wrapping_narrow<std::uint8_t>(std::uint32_t{1} << place.raw())};
}

// The most runs of one box.  With so many, the boxes of a heap fit behind its bin stacks in the slot of
// 20 KiB (the check of foundation/alloc/HeapState.h).
inline constexpr std::uint32_t kRunsOfBox = 48;

// The slow paths in which a slow heap waits for an answer of the purger when its step has no rest (the bound).
// A slow heap has fewer in 30 ms, and the purger looks many times in that time.
inline constexpr std::uint32_t kPathsToAnAnswer = 64;

// One box of the process in 32 bits: the owner entry of its heap, and its place in the heap.
class BoxName final {
public:
    // No box.
    constexpr BoxName() noexcept = default;
    constexpr BoxName(ChunkOwner heap, BoxPlace place) noexcept
        : heap_{heap}, place_{::foundation::core::wrapping_narrow<std::uint16_t>(place.raw())} {}

    [[nodiscard]] constexpr bool is_none() const noexcept { return heap_ == ChunkOwner::none; }
    [[nodiscard]] constexpr ChunkOwner heap() const noexcept { return heap_; }
    [[nodiscard]] constexpr BoxPlace place() const noexcept { return BoxPlace::mask(place_); }

private:
    ChunkOwner heap_ = ChunkOwner::none;
    std::uint16_t place_ = 0;
};

// The count of the repairs after a fork in a process (the fork).
struct RepairCountTag final {};
using RepairCount = ::foundation::core::Id<RepairCountTag, std::uint32_t>;

// One slow path of a heap: the low 32 bits of its count (the wait).
struct SlowPathTag final {};
using SlowPath = ::foundation::core::Id<SlowPathTag, std::uint32_t>;

// Whose turn it is with a box (the turns).
enum class BoxTurn : std::uint16_t {
    idle,
    full,
    cancelled,
    read,
    busy,
    done,
};

// What the owner has to do after its offer.
enum class BoxOffer : std::uint8_t {
    // A chain holds the box already.
    is_in_a_chain,
    // The owner pushes the box, or it withdraws the offer.
    needs_a_push,
};

// How a box came back to its owner, which can write the runs then.
enum class BoxReturn : std::uint8_t {
    // No call gave a page of the runs back.
    unserved,
    // The call ended, and the box holds its answer.
    served,
};

// What a purger found in a box that it took off the chain.
enum class BoxStart : std::uint8_t {
    // The purger reads the runs.  Then it starts the call or puts the box back.
    started,
    // The owner took the runs back.
    cancelled,
};

// The words of a box that tell whose turn it is (the turns).
class BoxTurns final {
public:
    constexpr BoxTurns() noexcept = default;
    BoxTurns(BoxTurns const&) = delete("the words of a box are at one address, where two threads reach them");
    BoxTurns& operator=(BoxTurns const&) = delete("the words of a box are at one address");

    // The doors of the owner.  Only the thread that holds the heap calls them.

    // Shows the runs to the purger, in the process of the count.  Complexity: O(1).
    [[nodiscard]] BoxOffer offer(RepairCount now) noexcept {
        // A box of the parent of a fork is in no chain of this process.
        if (process_ != now) turn_.store_release(BoxTurn::idle);
        process_ = now;
        BoxTurn const before = turn_.exchange_acq_rel(BoxTurn::full);
        CRUCIBLE_FATAL_INVARIANT(before == BoxTurn::idle || before == BoxTurn::cancelled);
        return before == BoxTurn::idle ? BoxOffer::needs_a_push : BoxOffer::is_in_a_chain;
    }
    // Ends an offer whose push failed, so no purger saw the box.
    void withdraw() noexcept { turn_.store_release(BoxTurn::idle); }

    // Gives the box to a call that the caller makes next, with no chain, or is false for a box that a chain
    // still holds.  Only the purger calls it, in a visit, while the owner is out of the gate of its heap (the
    // visits of foundation/alloc/HeapState.h).  Complexity: O(1).
    [[nodiscard]] bool try_hand_to_call(RepairCount now) noexcept {
        // A box of the parent of a fork is in no chain of this process.
        if (process_ != now) turn_.store_release(BoxTurn::idle);
        process_ = now;
        return turn_.cas_acq_rel(BoxTurn::idle, BoxTurn::busy).is_ok();
    }

    // True while the purger can start the call or runs it, after an offer in the process of the
    // count.  Complexity: one acquire load.
    [[nodiscard]] bool waits_for_purger(RepairCount now) const noexcept {
        if (process_ != now) return false;
        BoxTurn const turn = turn_.load_acquire();
        return turn == BoxTurn::full || turn == BoxTurn::read || turn == BoxTurn::busy;
    }

    // Takes a full box back, and is true when a call holds the box, which take_back then waits for.
    // While the purger reads the runs, it calls wait_one_step, as take_back does.  Complexity: O(1),
    // and the rest of that read.
    template <class Wait>
        requires ::foundation::linear::LentNothrowCallTo<RepairCount, Wait&>
    [[nodiscard]] bool cancel_or_find_busy(RepairCount now, Wait& wait_one_step) noexcept {
        while (process_ == now) {
            BoxTurn const turn = turn_.load_acquire();
            if (turn == BoxTurn::read) {
                now = ::foundation::linear::call_lent(wait_one_step);
            } else if (turn != BoxTurn::full) {
                return turn == BoxTurn::busy;
            } else if (turn_.cas_acq_rel(BoxTurn::full, BoxTurn::cancelled).is_ok()) {
                return false;
            }
        }
        // No purger of this process saw the box of the parent of a fork.
        turn_.store_release(BoxTurn::idle);
        process_ = now;
        return false;
    }

    // Takes a box back after an offer, and tells if a call gave its pages back.  A box that the
    // owner has already is unserved.  While the purger holds the box, it calls wait_one_step, which
    // gives the count of the repairs after its wait.  Complexity: O(1), and the rest of a call that runs.
    template <class Wait>
        requires ::foundation::linear::LentNothrowCallTo<RepairCount, Wait&>
    [[nodiscard]] BoxReturn take_back(RepairCount now, Wait& wait_one_step) noexcept {
        while (cancel_or_find_busy(now, wait_one_step))
            now = ::foundation::linear::call_lent(wait_one_step);
        if (turn_.load_acquire() != BoxTurn::done) return BoxReturn::unserved;
        turn_.store_release(BoxTurn::idle);
        return BoxReturn::served;
    }

    // The doors of the purger.  Only the holder of the chain that the box came from calls them.

    // The next box of the chain, or none.  The purger reads it before start_read, because the owner
    // of a cancelled box can push the box again after that call.
    [[nodiscard]] BoxName next_in_chain() const noexcept { return next_.load_acquire(); }

    // Starts the read of a full box, or leaves a cancelled one to its owner.  A box with a different
    // turn is in no chain.  Complexity: O(1), and one more turn for each change that the owner makes
    // in between.
    [[nodiscard]] BoxStart start_read() noexcept {
        for (;;) {
            BoxTurn const seen = turn_.load_acquire();
            CRUCIBLE_FATAL_INVARIANT(seen == BoxTurn::full || seen == BoxTurn::cancelled);
            bool const is_full = seen == BoxTurn::full;
            if (turn_.cas_acq_rel(seen, is_full ? BoxTurn::read : BoxTurn::idle).is_ok())
                return is_full ? BoxStart::started : BoxStart::cancelled;
        }
    }
    // True for a box of a call that did not end.  The one purger of the process makes each call, so for this
    // thread such a box is one of its own visit.  Complexity: one acquire load.
    [[nodiscard]] bool is_in_a_call() const noexcept { return turn_.load_acquire() == BoxTurn::busy; }
    // Leaves a box that the next call has no room for at its place in the chain.
    void put_back() noexcept { turn_.store_release(BoxTurn::full); }
    // Ends the read of a box that goes into the next call.
    void start_call() noexcept { turn_.store_release(BoxTurn::busy); }
    // Ends the call of a busy box.  It is the last access of the purger to the box.
    void end_call() noexcept {
        BoxTurn const before = turn_.exchange_acq_rel(BoxTurn::done);
        CRUCIBLE_FATAL_INVARIANT(before == BoxTurn::busy);
    }
    // Gives a box of a chain that no purger serves any more back to its owner.
    void leave_to_owner() noexcept { static_cast<void>(turn_.exchange_acq_rel(BoxTurn::idle)); }

private:
    friend class BoxChain;

    ::foundation::core::Atomic<BoxTurn> turn_{BoxTurn::idle};
    // The bytes to the next field.
    std::uint8_t spare_[2]{};
    // Only the owner writes the link, before its push.
    ::foundation::core::Atomic<BoxName> next_{BoxName{}};
    // The count of the repairs at the last offer (the fork).  Only the owner reaches it.
    RepairCount process_{0};
};

// The chain of the full boxes (the chain).  A link is the name of a box.
class BoxChain final {
public:
    constexpr BoxChain() noexcept = default;
    BoxChain(BoxChain const&) = delete("the chain is one word of the root, which each heap reaches");
    BoxChain& operator=(BoxChain const&) = delete("the chain is one word of the root");

    // True while a purger serves the chain.  The answer can be old at once, so a push can fail after it.
    // Complexity: one load.
    [[nodiscard]] bool is_open() const noexcept { return head_.load_acquire().door == Door::open; }

    // Pushes the full box with the name, or is false for a closed chain.  Complexity: O(1), one
    // compare-and-swap with no contention.
    [[nodiscard]] bool try_push(BoxTurns& box, BoxName name) noexcept {
        Head seen = head_.load_acquire();
        while (seen.door == Door::open) {
            box.next_.store_release(seen.first);
            bool const is_pushed = head_.cas_acq_rel(seen, Head{.first = name, .door = Door::open})
                                       .match([](::foundation::core::Unit) noexcept { return true; },
                                              [&seen](::foundation::core::CasRefusal<Head> refusal) noexcept {
                                                  seen = refusal.observed;
                                                  return false;
                                              });
            if (is_pushed) return true;
        }
        return false;
    }

    // Takes each box of the chain, and leaves an open one.  The result is the first box, or none.
    [[nodiscard]] BoxName take_and_open() noexcept {
        return head_.exchange_acq_rel(Head{.first = BoxName{}, .door = Door::open}).first;
    }
    // The same for the last call of a purger, which leaves a closed chain.
    [[nodiscard]] BoxName take_and_close() noexcept { return head_.exchange_acq_rel(Head{}).first; }

    // Leaves a closed chain with no box, in the repair after a fork.  Only the thread of the repair
    // calls it, before the process has a live word of the look (foundation/alloc/Purge.h).
    void clear_after_fork() noexcept { head_.store_release(Head{}); }

private:
    enum class Door : std::uint16_t {
        closed,
        open,
    };
    struct Head final {
        BoxName first{};
        Door door = Door::closed;
        // The bytes to the end of the word.
        std::uint8_t spare[2]{};
    };

    ::foundation::core::Atomic<Head> head_{Head{}};
};

// The word that tells the purger to look at the boxes soon after a flip (the due pages).
class DueEpoch final {
public:
    constexpr DueEpoch() noexcept = default;
    DueEpoch(DueEpoch const&) = delete("the word of the due pages is one word of the root, which each heap reaches");
    DueEpoch& operator=(DueEpoch const&) = delete("the word of the due pages is one word of the root");

    // Tells in the epoch that a slice found a page which is due after the next flip.  A thread that read
    // the epoch before a flip leaves the word of a later one.  Complexity: O(1), one load after the first
    // heap of an epoch.
    void tell(std::uint32_t epoch) noexcept {
        std::uint32_t const due = ::foundation::core::wrapping_add(epoch, std::uint32_t{1});
        std::uint32_t seen = due_.load_acquire();
        // The epochs wrap, so the later one of two is less than half of the count of all ahead.
        while (due != seen && ::foundation::core::wrapping_sub(due, seen) < std::uint32_t{1} << 31) {
            bool const is_raised = due_.cas_acq_rel(seen, due).match(
                [](::foundation::core::Unit) noexcept { return true; },
                [&seen](::foundation::core::CasRefusal<std::uint32_t> refusal) noexcept {
                    seen = refusal.observed;
                    return false;
                });
            if (is_raised) return;
        }
    }

    // True when a page is due in the epoch that a flip started just now.  A heap that is in this epoch
    // already can hide the word of a different heap with the next epoch, so that one counts too.
    [[nodiscard]] bool is_due(std::uint32_t epoch) const noexcept {
        return ::foundation::core::wrapping_sub(due_.load_acquire(), epoch) <= 1;
    }

private:
    // The last epoch in which a page is due.  The first flip starts the epoch 1, so zero names no page.
    ::foundation::core::Atomic<std::uint32_t> due_{0};
};

// Some pages of one chunk, from the first one to the last one.
struct PageSpan final {
    ChunkIndex chunk{0};
    ChunkPageIndex first{::foundation::core::StaticIndex<0>{}};
    ChunkPageIndex last{::foundation::core::StaticIndex<0>{}};

    // The span of the whole pages of the host that hold these pages.
    [[nodiscard]] constexpr PageSpan widened(HostPage host) const noexcept {
        std::size_t const in_page = host.count() - 1;
        return PageSpan{.chunk = chunk,
                        .first = ChunkPageIndex::mask(first.raw() & ~in_page),
                        .last = ChunkPageIndex::mask(last.raw() | in_page)};
    }
};

// Each page of a chunk.
[[nodiscard]] constexpr PageSpan whole_chunk(ChunkIndex chunk) noexcept {
    return PageSpan{.chunk = chunk, .last = ChunkPageIndex{::foundation::core::StaticIndex<kPagesPerChunk - 1>{}}};
}
// Each page of one unit of a chunk.
[[nodiscard]] constexpr PageSpan whole_unit(ChunkIndex chunk, UnitIndex unit) noexcept {
    std::size_t const first = unit.raw() * kPagesPerUnit;
    std::size_t const last = first + kPagesPerUnit - 1;
    return PageSpan{.chunk = chunk, .first = ChunkPageIndex::mask(first), .last = ChunkPageIndex::mask(last)};
}

// One run of pages of a box, in 8 bytes.  A run comes only from a FreeRun.
class BoxedRun final {
public:
    constexpr BoxedRun() noexcept = default;
    constexpr explicit BoxedRun(FreeRun const& run) noexcept
        : chunk_{run.chunk.chunk().raw()},
          first_{::foundation::core::wrapping_narrow<std::uint16_t>(run.first.raw())},
          count_{::foundation::core::wrapping_narrow<std::uint16_t>(run.count)} {}

    [[nodiscard]] constexpr ChunkIndex chunk() const noexcept { return ChunkIndex{chunk_}; }
    [[nodiscard]] constexpr ChunkPageIndex first() const noexcept { return ChunkPageIndex::mask(first_); }
    [[nodiscard]] constexpr std::uint32_t count() const noexcept { return count_; }

    // True when a page of the span is in the run.
    [[nodiscard]] constexpr bool meets(PageSpan const& span) const noexcept {
        if (chunk_ != span.chunk.raw()) return false;
        if (span.last.raw() < first_) return false;
        return span.first.raw() < std::uint32_t{first_} + count_;
    }

    // The pages of the run before the span and behind it, for a run that meets the span.  A part with
    // no page has the count zero.
    [[nodiscard]] constexpr BoxedRun part_before(PageSpan const& span) const noexcept {
        std::size_t const end = span.first.raw();
        return BoxedRun{chunk_, first_, end > first_ ? end - first_ : 0};
    }
    [[nodiscard]] constexpr BoxedRun part_behind(PageSpan const& span) const noexcept {
        std::size_t const start = span.last.raw() + 1;
        std::size_t const end = std::size_t{first_} + count_;
        return BoxedRun{chunk_, start, end > start ? end - start : 0};
    }

private:
    constexpr BoxedRun(std::uint32_t chunk, std::size_t first, std::size_t count) noexcept
        : chunk_{chunk},
          first_{::foundation::core::wrapping_narrow<std::uint16_t>(first)},
          count_{::foundation::core::wrapping_narrow<std::uint16_t>(count)} {}

    std::uint32_t chunk_ = 0;
    std::uint16_t first_ = 0;
    std::uint16_t count_ = 0;
};

// What the page step of a heap still has to walk after a slice.
enum class StepRest : std::uint8_t {
    // The slice ended the step.
    none,
    // The slice met a bound, so more runs of this step can come.
    more_chunks,
};

// The runs of a call that the kernel refused, by their places in the box.
using RefusedRuns = ::foundation::core::BitSet<kMaxFreeRuns>;

// One box of a heap (the box).
class RunBox final {
public:
    constexpr RunBox() noexcept = default;
    RunBox(RunBox const&) = delete("a box lives in its heap, where the purger reaches it");
    RunBox& operator=(RunBox const&) = delete("a box lives in its heap, where the purger reaches it");

    // The words that tell whose turn it is.
    [[nodiscard]] constexpr BoxTurns& state() noexcept { return turns_; }

    // True while the box has runs, at each turn.  The owner asks it.  Complexity: one load of a
    // plain word.
    [[nodiscard]] constexpr bool has_runs() const noexcept { return run_count_ != 0; }
    // The runs, for the owner at each turn and for the purger from start_read to put_back or end_call.
    [[nodiscard]] constexpr ::foundation::core::View<BoxedRun const> runs() const& noexcept {
        return ::foundation::core::detail::view_of_array_(runs_).prefix_up_to(run_count_);
    }
    void runs() const&& = delete("a View of the runs of a temporary box points into an ended box");

    // True when a page of the span is in a run.  The owner asks it.  Complexity: O(n) for n runs.
    [[nodiscard]] constexpr bool holds(PageSpan const& span) const noexcept {
        for (std::uint32_t rank = 0; rank < run_count_; ++rank) {
            if (runs_[rank].meets(span)) return true;
        }
        return false;
    }

    // Tells if the step goes on after the slice of these runs.  The purger reads it while the box is busy.
    [[nodiscard]] constexpr StepRest step_rest() const noexcept { return rest_; }

    // The writes of the owner, which has the box back or did not offer it.

    // Puts the runs of one walk into a box with none.
    constexpr void fill(FreePages const& pages) noexcept {
        CRUCIBLE_FATAL_INVARIANT(run_count_ == 0);
        for (FreeRun const& run : pages.runs())
            runs_[run_count_++] = BoxedRun{run};
    }
    // Keeps what the step still has to walk after the slice that filled the box.
    constexpr void note_step_rest(StepRest rest) noexcept { rest_ = rest; }
    // Removes each page of the span from a box with no answer.  The other pages of its runs stay.  At most
    // one run has pages on the two sides of the span, and a full box has no room for its second part, which
    // leaves the box too.  Complexity: O(n) for n runs.
    constexpr void remove_pages(PageSpan const& span) noexcept {
        std::uint32_t kept = 0;
        BoxedRun second{};
        for (std::uint32_t rank = 0; rank < run_count_; ++rank) {
            BoxedRun const run = runs_[rank];
            if (!run.meets(span)) {
                runs_[kept++] = run;
                continue;
            }
            BoxedRun const before = run.part_before(span);
            BoxedRun const behind = run.part_behind(span);
            if (before.count() != 0) runs_[kept++] = before;
            if (behind.count() == 0) continue;
            if (before.count() != 0) {
                second = behind;
            } else {
                runs_[kept++] = behind;
            }
        }
        if (second.count() != 0 && kept < kRunsOfBox) runs_[kept++] = second;
        run_count_ = ::foundation::core::wrapping_narrow<std::uint16_t>(kept);
    }
    constexpr void remove_each_run() noexcept { run_count_ = 0; }

    // The answer of the call, which the purger writes before end_call and the owner reads after
    // BoxReturn::served.  The box keeps the word of the set and not the set, because the memory of a
    // box starts as zero bytes with no object, and only a door makes a set.
    constexpr void set_refused(RefusedRuns refused) noexcept { refused_ = refused.bits(); }
    [[nodiscard]] constexpr RefusedRuns refused() const noexcept {
        return ::foundation::core::mint_bit_set_from_bits<kMaxFreeRuns>(refused_).expect(
            "each bit of the word names a run of the box");
    }

private:
    BoxTurns turns_{};
    std::uint16_t run_count_ = 0;
    StepRest rest_ = StepRest::none;
    // The byte to the next field.
    std::uint8_t spare_ = 0;
    std::uint64_t refused_ = 0;
    BoxedRun runs_[kRunsOfBox]{};
};

// The boxes of one heap, in the tail of its slot (the boxes of a heap).  The purger reaches one box by its
// place.  The other words belong to the thread of the heap.
class HeapBoxes final {
public:
    constexpr HeapBoxes() noexcept = default;
    HeapBoxes(HeapBoxes const&) = delete("the boxes live in their heap, where the purger reaches them");
    HeapBoxes& operator=(HeapBoxes const&) = delete("the boxes live in their heap, where the purger reaches them");

    [[nodiscard]] constexpr RunBox& at(BoxPlace place) & noexcept { return boxes_[place.raw()]; }
    [[nodiscard]] constexpr RunBox const& at(BoxPlace place) const& noexcept { return boxes_[place.raw()]; }

    // A filled box has runs.  It is open up to the moment when its owner sees the answer of the purger, and
    // then it holds that answer until the owner reads it (the late answer).  Two questions exist, and a caller
    // chooses one: the open boxes are the ones that need a call, and the filled ones are all that hold pages
    // of a chunk.  Complexity of each: one load.
    [[nodiscard]] constexpr BoxMarks open_boxes() const noexcept { return open_; }
    [[nodiscard]] constexpr BoxMarks filled_boxes() const noexcept { return with_marks(open_, answered_); }
    [[nodiscard]] constexpr bool is_open_at(BoxPlace place) const noexcept {
        return common_marks(open_, mark_of(place)) != BoxMarks{};
    }
    [[nodiscard]] constexpr bool has_answer_at(BoxPlace place) const noexcept {
        return common_marks(answered_, mark_of(place)) != BoxMarks{};
    }

    // Keeps the state of a box after a change of the runs that no call served: it is open while it has runs.
    constexpr void note_open_runs_of(BoxPlace place) noexcept {
        open_ = at(place).has_runs() ? with_marks(open_, mark_of(place)) : without_marks(open_, mark_of(place));
    }
    // The owner saw the answer for an open box, and later it read the answer.
    constexpr void note_answer_of(BoxPlace place) noexcept {
        CRUCIBLE_FATAL_INVARIANT(is_open_at(place));
        open_ = without_marks(open_, mark_of(place));
        answered_ = with_marks(answered_, mark_of(place));
    }
    constexpr void note_read_of(BoxPlace place) noexcept {
        open_ = without_marks(open_, mark_of(place));
        answered_ = without_marks(answered_, mark_of(place));
    }

    // The one call of a slow path: the thread made a call of the kernel for a box, or it waited for
    // the call of the purger.  The boxes keep the slow path of the last such call, so the next one
    // starts with none.  The path 0, which no heap runs, stands for no call.  A heap that starts in the
    // slot of an ended one counts from 1 again, so the first runs in empty boxes end the word.
    constexpr void spend_call(SlowPath path) noexcept { call_path_ = path; }
    constexpr void forget_call() noexcept { call_path_ = SlowPath{0}; }
    [[nodiscard]] constexpr bool is_call_spent(SlowPath path) const noexcept { return call_path_ == path; }

    // The wait for an answer of the purger starts with the first runs in empty boxes, and again with
    // each answer.  It is too long after kPathsToAnAnswer slow paths (the bound).
    constexpr void start_wait(SlowPath path) noexcept { wait_path_ = path; }
    [[nodiscard]] constexpr bool waits_too_long(SlowPath path) const noexcept {
        return ::foundation::core::wrapping_sub(path.raw(), wait_path_.raw()) >= kPathsToAnAnswer;
    }

    // The slow path in which a heap that makes its own calls would have its next slice (the bound).  The heap
    // sets it when it puts runs into its boxes and when it gives runs back beside them.
    constexpr void set_next_slice(SlowPath path) noexcept { slice_path_ = path; }
    [[nodiscard]] constexpr bool is_slice_due(SlowPath path) const noexcept {
        // The counts wrap, so a slow path that is behind the other one is less than half of the count of all behind.
        return ::foundation::core::wrapping_sub(path.raw(), slice_path_.raw()) < std::uint32_t{1} << 31;
    }

private:
    // The open boxes and the ones with an answer.  No box is in both.
    BoxMarks open_{};
    BoxMarks answered_{};
    std::uint8_t marks_padding_[2]{};
    SlowPath slice_path_{0};
    SlowPath call_path_{0};
    SlowPath wait_path_{0};
    RunBox boxes_[kBoxesOfHeap]{};
};

// The runs of some boxes that one call of the kernel gives back.  Only the door of the root makes
// one, from boxes whose call it started and from the box of the calling thread.
class BoxBatch final {
public:
    BoxBatch(BoxBatch const&) = delete("a batch is the proof of one call");
    BoxBatch& operator=(BoxBatch const&) = delete("a batch is the proof of one call");
    // A user-provided destructor, so no bit_cast builds a run that no box held.
    constexpr ~BoxBatch() {}

    [[nodiscard]] constexpr ::foundation::core::View<BoxedRun const> runs() const& noexcept { return runs_.view(); }
    void runs() const&& = delete("a View of a temporary batch points into an ended list");

private:
    friend struct detail::RootDoor;

    constexpr BoxBatch() noexcept = default;

    // Adds each run of the box, or none when the batch has no room for all of them.  An empty batch
    // has room for each box.  Complexity: O(n) for n runs.
    [[nodiscard]] constexpr bool try_add_(RunBox const& box) noexcept {
        std::uint32_t pages = pages_;
        for (BoxedRun const& run : box.runs())
            pages += run.count();
        bool const has_room = pages <= kBoxCallPages && runs_.size() + box.runs().size() <= kMaxFreeRuns;
        if (runs_.size() != 0 && !has_room) return false;
        for (BoxedRun const& run : box.runs())
            static_cast<void>(runs_.append(run).expect("the test above found the room"));
        pages_ = pages;
        return true;
    }

    ::foundation::core::FixedList<BoxedRun, kMaxFreeRuns> runs_{};
    std::uint32_t pages_ = 0;
};

}  // namespace foundation::alloc
