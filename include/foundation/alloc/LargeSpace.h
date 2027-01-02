#pragma once

// A space of the large blocks: its free and its live blocks in granules of 64 KiB, and the turn of one thread at them.
//
//   GranuleRun           some granules that lie beside each other, and no granule with the count 0
//   GranuleRecord        one entry of the table of a space
//   GranuleBits          the two bits of each granule of a word
//   SpaceTable           the place of the records and of the bits of a space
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
//     space.note_frames(place, old)
//                        makes a block of the place, whose owner can write it, and counts the granules with no frame before
//     space.put_back(place)
//                        the place back into the holes, for a thread that does not use it
//     space.holds_block(run)
//                        true when the run is a live block, for the thread that gives it
//     space.give_whole(run, own)
//                        the whole give of a block, with its turn
//     space.keep(run), space.take_kept(run)
//                        the two steps of a block that a thread keeps for its next take, with no turn
//     space.give(run)    the block back into the holes
//     space.push(run)    the block onto the stack of the turn, for a thread that has no turn
//     space.drain()      gives each block of that stack
//     space.take_framed(count), space.give_unframed(place)
//                        free granules whose frames another part of the allocator gets, and these granules back with no
//                        frame (the frames for a chunk)
//     space.start_pass(), space.step_pass(most), space.end_call(refused)
//                        the parts of the purge (the purge)
//
// Records
//   Each granule has a record in a table beside the space.  So no word of a free block lies in its bytes, and a purge can
//   give all of them back.  The first record of a run holds its count and its state.  The last record holds the count too,
//   with the mark kTail, so a join finds the start of the run before it.  Each other record can hold old words, with one
//   exception: a join writes the state kInner and an earlier start into the record of a start that it removes.  So the
//   way from a noted place to the start of its hole is short (the places).
//   The records grow up from one address, and the bits of the purge grow down from it.  So the first bits and the first
//   records can share a page, and one call opens both.
//
// Places
//   A take looks at the notes first: the places of the last kKeptNotes free blocks.  A block of the same count stands at
//   the same place again, and its bytes can still be in a cache.  A note goes at its first use, also when a different
//   block has a part of the place now.  One word holds a mark of seven bits of the count of each note, so one compare
//   asks all the notes.
//   Each granule of a block has a frame and is not aged, and only a step of the purge changes that.  So with no step
//   since the note, the place needs no look at its bits, and a take of 1 GiB costs as much as a take of 1 MiB.
//   Only the give of a block writes a note.  A place that a take found and that no block used can have no frame, so it goes
//   back with no note (FreePlace).
//   Then the take looks at the list of its count.  The lists hold the holes by their counts, eight lists for each power
//   of two, and the last hole comes first.  The first hole of the own list can be too short, and each hole of a later
//   list is long enough.  The block stands at the start of the hole.
//   The lists can hide one hole that is long enough: the own list shows only its first hole, and that one can be too
//   short, or have a granule of a call.  So the take also asks the hole that ends at the last block of the space.
//   With no such hole, the block stands past the last one, and it takes the shorter hole that ends there.  Only this take
//   changes the end of the space, and the end only grows (TopPlace).
//   So the places of one thread alone depend only on the order of its takes and gives, with the exception of the call of
//   the purge.
//
// Purge
//   Two sets of bits tell the granules with a frame (framed) and the ones that were free at the last pass (aged).  One
//   pass in each period walks over the runs by their addresses.  In each hole, it finds the granules with both bits, and
//   it sets the second bit of the other ones.  So a granule goes back at the second pass after its give.  The periods last
//   kHostChunkDecay each (fixy/os/ChunkPurger.h), so a granule waits for at most two of them and the time of the pass.
//   A take clears the second bit, and a give changes no bit.
//   Between two steps, the pass stands at the start of a run or at the end of the space.  Two functions make one run out of
//   several ones: the join of a give, and the take past the last block.  Each of them moves the pass to the start of the
//   longer run when that run covers its place (move_pass_).  So each step goes on over whole runs, and the pass ends.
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
//   One thread at a time has the turn, and it alone reads and changes the lists, the notes, the counts and the bits.  A
//   give never waits for the turn: it puts the block onto the stack of the turn, and the next thread with the turn joins
//   it.  The give of a block asks its record with no turn, and a thread that keeps a block marks it with no turn.  Only the
//   owner of the block can change that record then, so the state is an atomic word for the neighbors that read it.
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

// The free blocks whose places a space notes (the places).
inline constexpr std::uint32_t kKeptNotes = 8;

// The most runs of one call of the purge.
inline constexpr std::size_t kRunsOfCall = 16;

// The number 0 names no granule, because the first granule of each space belongs to no block.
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

// The table reads zero before the first write, which is the state of a granule past the last block.
struct GranuleRecord final {
    std::uint32_t count = 0;
    ::foundation::core::Atomic<std::uint32_t> state{std::uint32_t{0}};
    // The hole after this one in its list, the block below this one on the stack, or an earlier start (the records).
    ::foundation::core::Atomic<std::uint32_t> next{kNoGranule};
    // The hole before this one in its list.
    std::uint32_t before = kNoGranule;
};

// The granules of a word that have a frame, and the ones of them that were free at the last pass (the purge).  A word
// reads zero before the first write.
struct GranuleBits final {
    std::uint64_t framed = 0;
    std::uint64_t aged = 0;
};

// The address of the first record of a space.  The bits of its first word end there, and each later word lies before
// the one ahead of it.
struct SpaceTable final {
    std::uint64_t middle = 0;

    // The table of a caller that has the bits right before this first record.
    [[nodiscard]] static SpaceTable around(GranuleRecord const& first) noexcept {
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
    CRUCIBLE_INLINE void end() noexcept { holder_.store_release(TurnMark::free); }

    [[nodiscard]] bool is_free() const noexcept { return holder_.load_acquire() == TurnMark::free; }
    [[nodiscard]] bool is_lost(TurnMark own) const noexcept {
        TurnMark const holder = holder_.load_acquire();
        return holder != TurnMark::free && holder != own;
    }

    // Puts a block onto the stack.  The link is the one of the record of the block.  Complexity: one compare-and-swap,
    // and one more for each push that comes in between.
    void push(::foundation::core::Atomic<std::uint32_t>& link, std::uint32_t first) noexcept {
        std::uint32_t seen = returned_.load_acquire();
        for (;;) {
            link.store_release(seen);
            bool const is_pushed = returned_.cas_acq_rel(seen, first)
                                       .match([](::foundation::core::Unit) noexcept { return true; },
                                              [&seen](::foundation::core::CasRefusal<std::uint32_t> refusal) noexcept {
                                                  seen = refusal.observed;
                                                  return false;
                                              });
            if (is_pushed) return;
        }
    }
    // True when the stack holds a block.
    [[nodiscard]] CRUCIBLE_INLINE bool has_returned() const noexcept { return returned_.load_acquire() != kNoGranule; }
    // The first block of the stack, which is empty after this, or kNoGranule.  The caller has the turn.
    [[nodiscard]] std::uint32_t take_returned() noexcept { return returned_.exchange_acq_rel(kNoGranule); }

private:
    ::foundation::core::Atomic<TurnMark> holder_{TurnMark::free};
    // Threads with no turn write it, so it stands on a line of its own.
    alignas(64)::foundation::core::Atomic<std::uint32_t> returned_{kNoGranule};
};

// What a step of the pass leaves for the next one.
enum class PassEnd : std::uint8_t {
    goes_on,
    through,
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

    [[nodiscard]] constexpr bool is_empty() const noexcept { return run_.is_empty(); }
    [[nodiscard]] constexpr std::uint32_t first() const noexcept { return run_.first; }

    friend constexpr bool operator==(FreePlace const& place, GranuleRun run) noexcept { return place.run_ == run; }

private:
    friend class LargeSpace;
    constexpr explicit FreePlace(GranuleRun run) noexcept : run_{run} {}

    GranuleRun run_{};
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
    constexpr explicit TopPlace(GranuleRun run) noexcept : run_{run} {}

    GranuleRun run_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Each function that names no exception is for the thread with the turn.
class alignas(128) LargeSpace final {
public:
    constexpr LargeSpace() noexcept = default;
    LargeSpace(LargeSpace const&) = delete("the blocks of a space have one set of lists");
    LargeSpace& operator=(LargeSpace const&) = delete("the blocks of a space have one set of lists");

    // The turn of the space (SpaceTurn).  Any thread calls these, and only the thread with the turn ends it.
    [[nodiscard]] CRUCIBLE_INLINE bool try_take_turn(TurnMark own) noexcept { return turn_.try_take(own); }
    CRUCIBLE_INLINE void end_turn() noexcept { turn_.end(); }
    [[nodiscard]] bool has_free_turn() const noexcept { return turn_.is_free(); }
    [[nodiscard]] bool has_lost_turn(TurnMark own) const noexcept { return turn_.is_lost(own); }

    // True for a space that had a block.  Any thread calls it.
    [[nodiscard]] bool is_started() const noexcept { return top_.load_acquire() != 0; }
    // The first granule past the last block.  Any thread calls it.
    [[nodiscard]] CRUCIBLE_INLINE std::uint32_t top() const noexcept { return top_.load_acquire(); }
    [[nodiscard]] std::uint32_t first() const noexcept { return first_; }

    // Starts the space at its first granule, whose record the caller opened.
    void start(std::uint32_t first, SpaceTable table) noexcept {
        first_ = first;
        records_ = table.middle - std::uint64_t{first} * sizeof(GranuleRecord);
        bits_ = table.middle + (std::uint64_t{first} / kGranulesOfWord - 1) * sizeof(GranuleBits);
        record_(first).state.store_release(kLive);
        open_end_ = first;
        start_pass();
        raise_top_(first + 1);
    }

    // The end of the granules that the process can write, and the count of the growths (LargeBlocks::open_more_).
    [[nodiscard]] CRUCIBLE_INLINE std::uint32_t open_end() const noexcept { return open_end_; }
    [[nodiscard]] std::uint32_t count_growths() const noexcept { return growths_; }
    void raise_open_end(std::uint32_t end) noexcept {
        open_end_ = end;
        ++growths_;
    }
    // The end of the granules whose records and bits the process can write.
    [[nodiscard]] std::uint32_t table_end() const noexcept { return table_end_; }
    void raise_table_end(std::uint32_t end) noexcept { table_end_ = end; }
    // The first pages of the records that have a frame (LargeBlocks::fill_ahead_).
    [[nodiscard]] std::uint32_t filled_pages() const noexcept { return filled_pages_; }
    void raise_filled_pages(std::uint32_t pages) noexcept { filled_pages_ = pages; }
    // The first end of a block whose growth looks at these pages again.
    void note_next_fill(std::uint32_t end) noexcept { next_fill_ = end; }

    // The whole take of a block whose place has each frame.  Any thread calls it, and each other end leaves the rest to the
    // caller (ShortEnd).  It is one function with no copy in its callers, so the address of the space stays in one
    // register.  Complexity: O(1) for a noted place, and else O(n) for n words of the bits.
    [[nodiscard, gnu::noinline]] ShortTake take_short(std::uint32_t count, TurnMark own) noexcept {
        if (!turn_.try_take(own)) [[unlikely]]
            return ShortTake{};
        if (turn_.has_returned()) [[unlikely]]
            return ShortTake{kNoGranule, ShortEnd::returned};
        ShortTake place = take_noted_(count);
        if (place.end == ShortEnd::missed) {
            GranuleRun const run = take_hole_(count);
            if (run.is_empty()) return place;
            place = ShortTake{run.first, is_warm_(run) ? ShortEnd::owned : ShortEnd::placed};
        }
        if (place.end != ShortEnd::owned) [[unlikely]]
            return place;
        write_run_(GranuleRun{place.first, count}, kLive);
        turn_.end();
        return place;
    }
    // Complexity: O(1), at most kStepsToStart records of each direction for a note, and four words for the lists.
    [[nodiscard]] FreePlace take(std::uint32_t count) noexcept {
        ShortTake const noted = take_noted_(count);
        return FreePlace{noted.end == ShortEnd::missed ? take_hole_(count) : GranuleRun{noted.first, count}};
    }
    // The place of a short take of the count that ended as placed, and else no granule.
    [[nodiscard]] CRUCIBLE_INLINE static FreePlace place_of(ShortTake begun, std::uint32_t count) noexcept {
        return begun.end == ShortEnd::placed ? FreePlace{GranuleRun{begun.first, count}} : FreePlace{};
    }
    // Complexity: O(1).
    void put_back(FreePlace place) noexcept { join_(place.run_); }

    // The place past the last block, or no granule when the space ends.  It starts at the last hole when that one is too
    // short alone and has no granule of a call.  So it ends past the top in each case.  Complexity: O(1).
    [[nodiscard]] TopPlace find_top(std::uint32_t count) const noexcept {
        GranuleRun const last = last_hole_();
        std::uint32_t const start = last.count < count && !is_in_a_call_(last) ? last.first : top();
        // One granule stays free, because a join reads the record past each block.
        if (count >= first_ + kSpaceGranules - start) return TopPlace{};
        return TopPlace{GranuleRun{start, count}};
    }
    // The caller opened the place and one granule past it.  Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE FreePlace take_top(TopPlace place) noexcept {
        if (place.first() != top()) {
            free_ -= top() - place.first();
            unlink_(place.first());
        }
        move_pass_(place.run_);
        raise_top_(place.end());
        return FreePlace{place.run_};
    }
    // The place past the last block, when its granules are open and no page of the records is due, or no granule.
    // Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE FreePlace take_open(std::uint32_t count) noexcept {
        TopPlace const place = find_top(count);
        if (place.is_empty() || place.end() >= ::foundation::core::min(open_end_, next_fill_)) return FreePlace{};
        return take_top(place);
    }

    // The granules of the run that have a frame.  Complexity: O(n) for n words of the bits.
    [[nodiscard]] std::uint32_t count_frames(GranuleRun run) const noexcept {
        std::uint32_t frames = 0;
        each_word_(run, [this, &frames](std::uint32_t word, std::uint64_t mask) noexcept {
            frames += ::foundation::core::wrapping_narrow<std::uint32_t>(
                ::foundation::core::popcount(bits_at_(word).framed & mask));
        });
        return frames;
    }
    [[nodiscard]] std::uint32_t count_frames(FreePlace const& place) const noexcept { return count_frames(place.run_); }

    // Complexity: O(n) for n words of the bits.
    template <class Old>
    [[nodiscard]] CRUCIBLE_INLINE NewBlock note_frames(FreePlace place, Old& old) noexcept {
        GranuleRun const run = place.run_;
        write_run_(run, kLive);
        if (!is_warm_(run)) return NewBlock{run, set_frames_(run, old)};
        old.add_run(run);
        return NewBlock{run, 0};
    }

    // True when the run is a live block.  The owner of the block calls it with no turn.
    [[nodiscard]] CRUCIBLE_INLINE bool is_block(GranuleRun run) const noexcept {
        GranuleRecord const& own = record_(run.first);
        return own.state.load_acquire() == kLive && own.count == run.count && run.first != first_;
    }

    // The live block that starts at the granule, or the empty run.  Its owner calls it with no turn.
    [[nodiscard]] GranuleRun block_at(std::uint32_t granule) const noexcept {
        GranuleRecord const& own = record_(granule);
        bool const is_live = own.state.load_acquire() == kLive && granule != first_;
        return is_live ? GranuleRun{granule, own.count} : GranuleRun{};
    }

    // True when the run is a live block of the space.  The caller has no turn, and the run can be a wrong one.
    // Complexity: O(1).
    [[nodiscard]] CRUCIBLE_INLINE bool holds_block(GranuleRun run) const noexcept {
        return run.first < top() && is_block(run);
    }
    // The whole give of a live or of a kept block.  Its owner calls it with no turn.  It is one function, as take_short.
    // Complexity: O(1), and one more join for each block of the stack.
    [[gnu::noinline]] void give_whole(GranuleRun run, TurnMark own) noexcept {
        if (!turn_.try_take(own)) [[unlikely]] {
            push(run);
            return;
        }
        drain();
        give(run);
        turn_.end();
    }
    // The owner of a live block keeps it for its next take, and takes it again.  A kept block has its granules and its
    // frames as a live one, and no give of it is right.  The owner calls them with no turn.  Complexity: O(1), one store.
    CRUCIBLE_INLINE void keep(GranuleRun run) noexcept { record_(run.first).state.store_release(kKept); }
    CRUCIBLE_INLINE void take_kept(GranuleRun run) noexcept { record_(run.first).state.store_release(kLive); }
    // Complexity: O(1).
    CRUCIBLE_INLINE void give(GranuleRun run) noexcept {
        join_(run);
        note_(run);
    }
    // The owner of the block calls it with no turn.
    void push(GranuleRun run) noexcept {
        GranuleRecord& own = record_(run.first);
        own.state.store_release(kReturned);
        turn_.push(own.next, run.first);
    }
    // Complexity: one load for an empty stack, and O(n) for n blocks of the stack.
    CRUCIBLE_INLINE void drain() noexcept {
        if (turn_.has_returned()) [[unlikely]]
            drain_stack_();
    }

    // A place of count granules out of a hole, at a whole count of itself, whose granules each have a frame, or no granule
    // (the frames for a chunk).  The caller can end the turn, because the records name the place as a block.  The count is
    // a power of two of at most kGranulesOfWord.  Complexity: O(1), the last hole of each list from the largest holes on,
    // with at most kPlacesOfSearch places in all.
    [[nodiscard]] FreePlace take_framed(std::uint32_t count) noexcept {
        if (free_ <= (top() - first_) / 2) return FreePlace{};
        std::uint32_t places = kPlacesOfSearch;
        for (std::uint32_t word = kListWords; word-- > 0;) {
            for (std::uint64_t rest = filled_.at(ListWord::mask(word)); rest != 0;) {
                std::uint32_t const bit =
                    63 - ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countl_zero(rest));
                rest &= ~(std::uint64_t{1} << bit);
                std::uint32_t const start = heads_.at(ListIndex::mask(word * 64 + bit));
                GranuleRun const hole{start, record_(start).count};
                // Each later list has shorter holes.
                if (hole.count < count) return FreePlace{};
                for (std::uint32_t at = (start + count - 1) / count * count; at + count <= hole.end(); at += count) {
                    if (places-- == 0) return FreePlace{};
                    GranuleRun const run{at, count};
                    GranuleBits& bits = bits_at_(at / kGranulesOfWord);
                    std::uint64_t const mask = bits_of_(at % kGranulesOfWord, count);
                    if ((bits.framed & mask) != mask || is_in_a_call_(run)) continue;
                    cut_(start, run);
                    write_run_(run, kLive);
                    bits.aged &= ~mask;
                    // The place of a note can lose its frames now.
                    first_warm_ = noted_;
                    return FreePlace{run};
                }
            }
        }
        return FreePlace{};
    }
    // The granules of take_framed back into the holes, after their frames went away.  Complexity: O(1).
    void give_unframed(FreePlace place) noexcept {
        each_word_(place.run_,
                   [this](std::uint32_t word, std::uint64_t mask) noexcept { bits_at_(word).framed &= ~mask; });
        join_(place.run_);
    }

    // Starts the pass of a period.
    void start_pass() noexcept {
        pass_start_ = first_ + 1;
        pass_at_ = pass_start_;
    }
    // Walks over some runs, and puts at most the given count of granules into the call.  Complexity: O(n) for n runs and
    // words, with the bounds kRunsOfStep and kWordsOfStep.
    [[nodiscard]] PassEnd step_pass(std::uint32_t most) noexcept {
        // The step can age a granule of each noted place.  The end of its call needs no such line, because a place of a
        // later note belonged to a block during the step, so it has no granule of the call.
        first_warm_ = noted_;
        std::uint32_t words = kWordsOfStep;
        for (std::uint32_t runs = 0; runs < kRunsOfStep; ++runs) {
            if (pass_start_ == top()) return PassEnd::through;
            std::uint32_t const end = pass_start_ + record_(pass_start_).count;
            // Inside of a run, the pass would stay at one place for ever.
            CRUCIBLE_FATAL_INVARIANT(pass_start_ < end && end <= top());
            if (state_of_(pass_start_) == kHole) {
                while (pass_at_ < end) {
                    if (most == 0 || words == 0 || in_call_.size() == kRunsOfCall) return PassEnd::goes_on;
                    GranuleRun const due = find_due_(GranuleRun{pass_at_, end - pass_at_}, most, words);
                    pass_at_ = due.end();
                    if (due.is_empty()) continue;
                    most -= due.count;
                    static_cast<void>(in_call_.append(due).expect("the test above found the room"));
                }
            }
            pass_start_ = end;
            pass_at_ = ::foundation::core::max(pass_at_, end);
        }
        return PassEnd::goes_on;
    }
    // The runs of the call.  Only the purger changes them, so it reads them with no turn.
    [[nodiscard]] ::foundation::core::View<GranuleRun const> runs_in_call() const& noexcept { return in_call_.view(); }
    void runs_in_call() const&& = delete("a View of a temporary space points into an ended list");
    // Ends the call.  The predicate tells for the rank of a run if the kernel refused it, and its granules keep their
    // frames then.  Complexity: O(n) for n words of the bits.
    template <class IsRefused>
    void end_call(IsRefused&& is_refused) noexcept {
        std::size_t rank = 0;
        for (GranuleRun const& run : in_call_) {
            if (!::foundation::linear::call_lent(is_refused, rank)) {
                each_word_(run, [this](std::uint32_t word, std::uint64_t mask) noexcept {
                    GranuleBits& bits = bits_at_(word);
                    bits.framed &= ~mask;
                    bits.aged &= ~mask;
                });
            }
            ++rank;
        }
        in_call_.clear();
    }

    // The counts of the space for a test.  Complexity: O(n) for n runs and words.
    struct Census final {
        std::uint32_t blocks = 0;
        // The blocks that a thread keeps for its next take, and the ones that came back during the turn of a different
        // thread and wait on its stack.  The count of the blocks leaves both out.
        std::uint32_t kept = 0;
        std::uint32_t returned = 0;
        std::uint32_t holes = 0;
        std::uint32_t free_granules = 0;
        std::uint32_t framed_granules = 0;
        // Each record, each list and each bit of the space agrees with the runs.
        bool is_whole = true;
    };
    [[nodiscard]] Census census() const noexcept;

private:
    static constexpr std::uint32_t kHole = 1;
    static constexpr std::uint32_t kLive = 2;
    static constexpr std::uint32_t kReturned = 3;
    static constexpr std::uint32_t kKept = 4;
    static constexpr std::uint32_t kInner = 8;
    static constexpr std::uint32_t kTail = 16;

    static constexpr std::uint32_t kListCount = 256;
    static constexpr std::uint32_t kListWords = kListCount / 64;
    static constexpr std::uint32_t kStepsToStart = 16;
    static constexpr std::uint32_t kRunsOfStep = 64;
    static constexpr std::uint32_t kWordsOfStep = 512;
    static constexpr std::uint32_t kPlacesOfSearch = 256;
    using ListIndex = ::foundation::core::Index<kListCount>;
    using NoteIndex = ::foundation::core::Index<kKeptNotes>;

    // The bits of the mark of a note, and a word with a one in each mark.
    static constexpr std::uint32_t kMarkBits = 64 / kKeptNotes;
    static constexpr std::uint64_t kEachMark = ~std::uint64_t{0} / ((std::uint64_t{1} << kMarkBits) - 1);
    // The mark of a count.  The mark of no note is 0, so the highest bit is always set.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr std::uint64_t mark_of_count_(std::uint32_t count) noexcept {
        constexpr std::uint32_t kHighest = std::uint32_t{1} << (kMarkBits - 1);
        return (count & (kHighest - 1)) | kHighest;
    }

    // The list of a count: one for each count up to seven, and then eight for each power of two.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr std::uint32_t list_of_(std::uint32_t count) noexcept {
        constexpr std::uint32_t kBits = 3;
        if (count < (std::uint32_t{1} << kBits)) return count;
        std::uint32_t const high =
            ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::bit_width(count)) - 1 - kBits;
        return (high << kBits) + (count >> high);
    }

    [[nodiscard]] CRUCIBLE_INLINE GranuleRecord& record_(std::uint32_t granule) const noexcept {
        return *__builtin_bit_cast(GranuleRecord*, records_ + std::uint64_t{granule} * sizeof(GranuleRecord));
    }
    [[nodiscard]] CRUCIBLE_INLINE GranuleBits& bits_at_(std::uint64_t word) const noexcept {
        return *__builtin_bit_cast(GranuleBits*, bits_ - word * sizeof(GranuleBits));
    }
    // The state of the run that has the granule as its first or as its last one.
    [[nodiscard]] CRUCIBLE_INLINE std::uint32_t state_of_(std::uint32_t granule) const noexcept {
        return record_(granule).state.load_acquire() & ~kTail;
    }

    // Calls the body for each word of the bits with a granule of the run, with the bits of these granules.
    template <class Body>
    CRUCIBLE_INLINE static void each_word_(GranuleRun run, Body&& body) noexcept {
        for (std::uint32_t at = run.first; at != run.end();) {
            std::uint32_t const bit = at % kGranulesOfWord;
            std::uint32_t const part = ::foundation::core::min(kGranulesOfWord - bit, run.end() - at);
            ::foundation::linear::call_lent(body, at / kGranulesOfWord, bits_of_(bit, part));
            at += part;
        }
    }
    // Marks each granule of the run as one with a frame that is not aged, and counts the ones with no frame before.
    // Complexity: O(n) for n words.
    template <class Old>
    [[nodiscard, gnu::cold, gnu::noinline]] std::uint32_t set_frames_(GranuleRun run, Old& old) noexcept {
        std::uint32_t fresh = 0;
        each_word_(run, [this, &fresh, &old](std::uint32_t word, std::uint64_t mask) noexcept {
            GranuleBits& bits = bits_at_(word);
            old.add(word, bits.framed & mask);
            fresh +=
                ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::popcount(mask & ~bits.framed));
            bits.framed |= mask;
            bits.aged &= ~mask;
        });
        return fresh;
    }
    // The granules of a word with no frame, and the aged ones.
    [[nodiscard]] CRUCIBLE_INLINE std::uint64_t cold_bits_(std::uint64_t word) const noexcept {
        GranuleBits const& bits = bits_at_(word);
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

    // The two records of a run.
    CRUCIBLE_INLINE void write_run_(GranuleRun run, std::uint32_t state) noexcept {
        GranuleRecord& own = record_(run.first);
        own.count = run.count;
        own.state.store_release(state);
        if (run.count == 1) return;
        GranuleRecord& last = record_(run.end() - 1);
        last.count = run.count;
        last.state.store_release(state | kTail);
    }

    CRUCIBLE_INLINE void link_(GranuleRun run) noexcept {
        std::uint32_t const list = list_of_(run.count);
        std::uint32_t const after = heads_.at(ListIndex::mask(list));
        write_run_(run, kHole);
        record_(run.first).next.store_release(after);
        record_(run.first).before = kNoGranule;
        if (after != kNoGranule) record_(after).before = run.first;
        heads_.set(ListIndex::mask(list), run.first);
        ListWord const word = ListWord::mask(list / 64);
        filled_.set(word, filled_.at(word) | std::uint64_t{1} << list % 64);
    }
    CRUCIBLE_INLINE void unlink_(std::uint32_t first) noexcept {
        GranuleRecord const& own = record_(first);
        std::uint32_t const after = own.next.load_acquire();
        if (after != kNoGranule) record_(after).before = own.before;
        if (own.before != kNoGranule) {
            record_(own.before).next.store_release(after);
            return;
        }
        std::uint32_t const list = list_of_(own.count);
        heads_.set(ListIndex::mask(list), after);
        if (after != kNoGranule) return;
        ListWord const word = ListWord::mask(list / 64);
        filled_.set(word, filled_.at(word) & ~(std::uint64_t{1} << list % 64));
    }

    // The one writer of the top.  Each block and each hole ends at the top or before it, so a lower one would leave some of
    // them behind it, where no function of the space finds them.
    CRUCIBLE_INLINE void raise_top_(std::uint32_t end) noexcept {
        CRUCIBLE_FATAL_INVARIANT(end > top());
        top_.store_release(end);
    }
    // The hole that ends at the top, or the run with no granule there.
    [[nodiscard]] CRUCIBLE_INLINE GranuleRun last_hole_() const noexcept {
        std::uint32_t const end = top();
        std::uint32_t const count = state_of_(end - 1) == kHole ? record_(end - 1).count : 0;
        return GranuleRun{end - count, count};
    }

    // The first hole of the lists that is long enough, or kNoGranule (the places).
    [[nodiscard]] CRUCIBLE_INLINE std::uint32_t find_hole_(std::uint32_t count) const noexcept {
        std::uint32_t const own = list_of_(count);
        std::uint32_t const head = heads_.at(ListIndex::mask(own));
        if (head != kNoGranule && record_(head).count >= count) return head;
        std::uint32_t word = (own + 1) / 64;
        std::uint64_t rest = filled_.at(ListWord::mask(word)) & (~std::uint64_t{0} << (own + 1) % 64);
        while (rest == 0) {
            if (++word == kListWords) return kNoGranule;
            rest = filled_.at(ListWord::mask(word));
        }
        return heads_.at(ListIndex::mask(
            word * 64 + ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(rest))));
    }

    // The start of the first hole that is long enough, or no granule.  Complexity: O(1), four words for the lists.
    [[nodiscard]] CRUCIBLE_INLINE GranuleRun take_hole_(std::uint32_t count) noexcept {
        GranuleRun run{find_hole_(count), count};
        if (run.first == kNoGranule || is_in_a_call_(run)) {
            // A space with no start has no free granule, and no records.
            if (free_ < count) return GranuleRun{};
            GranuleRun const last = last_hole_();
            run.first = last.first;
            if (last.count < count || is_in_a_call_(run)) return GranuleRun{};
        }
        cut_(run.first, run);
        return run;
    }
    // Takes the run out of the hole that starts at start.  The parts of the hole beside it stay holes.
    CRUCIBLE_INLINE void cut_(std::uint32_t start, GranuleRun run) noexcept {
        GranuleRun const hole{start, record_(start).count};
        free_ -= run.count;
        unlink_(start);
        if (start != run.first) link_(GranuleRun{start, run.first - start});
        if (hole.end() != run.end()) link_(GranuleRun{run.end(), hole.end() - run.end()});
    }

    // Makes one hole of the run and of the holes beside it.
    CRUCIBLE_INLINE void join_(GranuleRun run) noexcept {
        GranuleRun hole = run;
        free_ += run.count;
        if (state_of_(run.first - 1) == kHole) {
            hole.first -= record_(run.first - 1).count;
            hole.count = run.end() - hole.first;
            unlink_(hole.first);
            leave_start_(run.first, hole.first);
        }
        if (std::uint32_t const behind = run.end(); behind != top() && state_of_(behind) == kHole) {
            hole.count += record_(behind).count;
            unlink_(behind);
            leave_start_(behind, hole.first);
        }
        link_(hole);
        move_pass_(hole);
    }
    // Keeps the pass at a start of a run, when this run covers the start where the pass stands.  The first granule that the
    // pass did not look at stays the same.
    CRUCIBLE_INLINE void move_pass_(GranuleRun longer) noexcept {
        if (pass_start_ - longer.first < longer.count) pass_start_ = longer.first;
    }
    // Leaves the way to an earlier start in the record of a start that a join removes.
    CRUCIBLE_INLINE void leave_start_(std::uint32_t removed, std::uint32_t start) noexcept {
        record_(removed).state.store_release(kInner);
        record_(removed).next.store_release(start);
    }

    CRUCIBLE_INLINE void note_(GranuleRun run) noexcept {
        notes_.set(NoteIndex::mask(noted_), run);
        ++noted_;
        marks_ = marks_ << kMarkBits | mark_of_count_(run.count);
    }
    // The place of the last noted block with the count, out of the hole that holds it now.  Its end is owned for a place
    // whose granules all have a frame and are not aged, and else placed or missed.
    [[nodiscard]] CRUCIBLE_INLINE ShortTake take_noted_(std::uint32_t count) noexcept {
        // The lowest mark belongs to the last note.  A mark that is equal gives its highest bit here.  Two counts can have
        // one mark, and a mark above an equal one can give its bit too, so the count of the note decides.
        std::uint64_t const differences = marks_ ^ mark_of_count_(count) * kEachMark;
        std::uint64_t equal = (differences - kEachMark) & ~differences & kEachMark << (kMarkBits - 1);
        for (; equal != 0; equal &= equal - 1) {
            auto const bit = ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_zero(equal));
            std::uint32_t const age = bit / kMarkBits;
            GranuleRun const place = notes_.at(NoteIndex::mask(noted_ - 1 - age));
            if (place.count != count) [[unlikely]]
                continue;
            marks_ &= ~(((std::uint64_t{1} << kMarkBits) - 1) << age * kMarkBits);
            std::uint32_t start = place.first;
            if (record_(start).state.load_acquire() != kHole) {
                start = find_start_(start);
                if (start == kNoGranule || state_of_(start) != kHole) break;
            }
            if (start + record_(start).count < place.end() || is_in_a_call_(place)) break;
            cut_(start, place);
            return ShortTake{place.first, age < noted_ - first_warm_ ? ShortEnd::owned : ShortEnd::placed};
        }
        return ShortTake{kNoGranule, ShortEnd::missed};
    }
    // Gives each block of the stack.
    [[gnu::noinline]] void drain_stack_() noexcept {
        for (std::uint32_t at = turn_.take_returned(); at != kNoGranule;) {
            std::uint32_t const below = record_(at).next.load_acquire();
            give(GranuleRun{at, record_(at).count});
            at = below;
        }
    }
    // The start of the run that holds a granule, which was the start of a run before, or kNoGranule when the way is long.
    [[nodiscard, gnu::noinline]] std::uint32_t find_start_(std::uint32_t granule) const noexcept {
        std::uint32_t start = granule;
        std::uint32_t steps = 0;
        for (;;) {
            std::uint32_t const state = record_(start).state.load_acquire();
            if ((state & (kTail | kInner)) == 0) break;
            if (++steps > kStepsToStart) return kNoGranule;
            start = (state & kInner) != 0 ? record_(start).next.load_acquire() : start - record_(start).count + 1;
        }
        for (steps = 0; start + record_(start).count <= granule; start += record_(start).count)
            if (++steps > kStepsToStart) return kNoGranule;
        return start;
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
            GranuleBits& bits = bits_at_(at / kGranulesOfWord);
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
            GranuleBits const& bits = bits_at_(at / kGranulesOfWord);
            std::uint64_t const due = (bits.framed & bits.aged) >> bit;
            auto const more = ::foundation::core::wrapping_narrow<std::uint32_t>(::foundation::core::countr_one(due));
            count += more;
            if (more != kGranulesOfWord - bit) break;
        }
        return ::foundation::core::min(count, limit);
    }

    using ListWord = ::foundation::core::Index<kListWords>;

    SpaceTurn turn_{};
    ::foundation::core::Atomic<std::uint32_t> top_{std::uint32_t{0}};
    std::uint32_t first_ = 0;
    std::uint32_t open_end_ = 0;
    std::uint32_t growths_ = 0;
    std::uint32_t table_end_ = 0;
    std::uint32_t filled_pages_ = 0;
    std::uint32_t next_fill_ = 0;
    // The granules of all holes.
    std::uint32_t free_ = 0;
    // The addresses that the record of the granule 0 and the bits of the word 0 would have in this table.  Another space
    // has these granules, so an address can wrap below zero.
    std::uint64_t records_ = 0;
    std::uint64_t bits_ = 0;
    // The pass: the start of a run or the end of the space, and the first granule that the pass did not look at, which lies
    // in that run or behind it (move_pass_).
    std::uint32_t pass_start_ = 0;
    std::uint32_t pass_at_ = 0;
    // The count of the notes, and the count of them at the last step of the purge: the places of the earlier ones can have
    // aged granules.  When the count of the notes wraps, a warm place can pass for another one, and no other place for a
    // warm one.
    std::uint32_t noted_ = 0;
    std::uint32_t first_warm_ = 0;
    // The marks of the last kKeptNotes notes, the last one in the lowest bits, and the notes themselves.
    std::uint64_t marks_ = 0;
    ::foundation::core::FixedArray<GranuleRun, kKeptNotes> notes_{};
    ::foundation::core::FixedArray<std::uint64_t, kListWords> filled_{};
    ::foundation::core::FixedArray<std::uint32_t, kListCount> heads_{};
    ::foundation::core::FixedList<GranuleRun, kRunsOfCall> in_call_{};
};

}  // namespace foundation::alloc
