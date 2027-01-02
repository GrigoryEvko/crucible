#pragma once

// The marks of the entries and the exits of the forwards, on their way from the thread of the
// program to the detect stage of the background pipeline (crucible/BackgroundThread.h).
//
//   write(words)        the program writes its next mark, and it never waits
//   has_room(count)     the program asks if its next marks write over no unread one
//   look_early()        the program looks how far the stage is before its near slots are full
//   walk(place, body)   the stage gives the marks from its place on to a body, in their order
//
// Two places for a mark
//   Mark n has the number n, from zero on.  While the stage is less than NearMarks marks behind, the
//   program writes a mark into a near slot.  These slots are few, so the program touches the same
//   page at each mark.  A program that is further ahead writes into the queue, which holds the last
//   QueuedMarks marks on many pages.
//
// Order when the program changes the place
//   The stage asks for one number after the other, and it goes to number n + 1 only after mark n.  A
//   near slot names the number of its mark.  The stage looks into the near slot of n first, and it
//   reads the queue only when that slot has a different number.  So the stage never reads a mark of
//   the queue before an older near mark, and also not the other way round.
//
// Near slots at a wrap
//   The marks n and n + NearMarks share a near slot.  The program writes n + NearMarks there only
//   when it saw that the stage gave the slot of n back, at the end of a walk past n.  So a slot does
//   not change before the stage read it, and no near mark is ever written over.  A stage that
//   asks for a mark of the queue finds an older number in the near slot, or zero.
//   The walk gives the slots back with a release, and the program looks with an acquire.  This pair
//   keeps each read of a slot before the next write there.
//
// Queue at a wrap
//   The program writes over the oldest mark of the queue, also when the stage did not read it.  The
//   stage reads the words of a slot and then the count of the marks.  The program stores the count
//   up to a mark before it writes the words of that mark.  So a stage that read a word of a later
//   mark also sees a count that is QueuedMarks past its own number, and it skips the mark.  The skip
//   goes to the oldest mark that the queue still holds, also past a near mark between the two.  The
//   body learns that marks before its mark are gone.
//
// Life of a place
//   The stage keeps one place for the whole life of the queue.  A place that starts again at zero
//   would ask for marks whose near slots hold later ones.
//
// test/model/test_model_mark_queue.cpp shows the three rules in each execution of some small
// programs, and which orders they need.

#include <fixy/Core.h>
#include <foundation/Platform.h>
#include <foundation/alloc/PlaceFacts.h>

#include <cstddef>
#include <cstdint>

namespace crucible {

// The two words of one mark, which only the two callers read.
struct MarkWords final {
    std::uint64_t point = 0;
    std::uint64_t end = 0;
};

// The place of the detect stage in the marks.
struct MarkPlace final {
    // The marks before this number are read, or the program wrote over them.
    std::uint64_t next = 0;
    // The program wrote over the mark before next.
    bool is_after_loss = false;

    // Skips the marks before the number.
    void skip_to(std::uint64_t number) noexcept {
        next = number;
        is_after_loss = true;
    }
    // The stage is through with the mark at next.
    void pass() noexcept {
        ++next;
        is_after_loss = false;
    }
};

template <std::uint32_t NearMarks, std::uint32_t QueuedMarks>
    requires(NearMarks >= 2 && QueuedMarks >= NearMarks)
class MarkQueue final {
public:
    // The facts of the queue as a part that holds marks (foundation/alloc/PlaceFacts.h): the near slots
    // and the slots of the queue.  A write of a full queue ends the oldest mark that the stage did not
    // read, and drops() counts it.  The stage gives the places of its marks back at the end of a walk, so
    // it holds back up to all places while the bodies of the walk run.
    using value_type = MarkWords;
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        ::fixy::ElementCount const places{::fixy::strict_add(std::size_t{NearMarks}, std::size_t{QueuedMarks})};
        return ::foundation::alloc::PlaceFacts{
            .places = places,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::ends_oldest,
            .held_by_ender = places,
        };
    }

    MarkQueue() noexcept = default;
    MarkQueue(MarkQueue const&) = delete("the program and the detect stage name one queue");
    MarkQueue& operator=(MarkQueue const&) = delete("the program and the detect stage name one queue");

    // The program only.  Writes the words of the next mark, and then steps the count, so a stage that
    // sees the count sees the mark.  The program is the one writer of the count, so a step is a load
    // and a store.  Two locked steps would cost the exit of a forward some 65 ns.
    // Complexity: O(1).
    CRUCIBLE_INLINE void write(MarkWords const& words) const noexcept {
        std::uint64_t const number = written_.load_acquire();
        if (number - seen_taken_.load_acquire() < NearMarks) [[likely]] {
            write_near_(number, words);
        } else {
            write_ahead_(number, words);
        }
        written_.store_release(number + 1);
    }

    // The program only.  Looks how far the stage is when half of the near slots are used.  The line
    // comes from the CPU of the stage, so the program looks at a moment that can take longer, and a
    // later write then seldom looks.  Complexity: O(1).
    CRUCIBLE_INLINE void look_early() const noexcept {
        if (written_.load_acquire() - seen_taken_.load_acquire() >= NearMarks / 2) look_at_taken_();
    }

    // The program only.  True when its next count marks write over no mark that the stage did not
    // read.  A program that asks before it writes, and that waits after a false, loses no mark.  Only a
    // look that finds no room reads the line of the stage.  Complexity: O(1).
    [[nodiscard]] bool has_room(std::uint64_t count) const noexcept {
        std::uint64_t const written = written_.load_acquire();
        if (written + count - seen_taken_.load_acquire() < QueuedMarks) [[likely]]
            return true;
        look_at_taken_();
        return written + count - seen_taken_.load_acquire() < QueuedMarks;
    }

    // The count of the marks that the program wrote, and of the ones that the stage is through with.
    [[nodiscard]] std::uint64_t written() const noexcept { return written_.load_acquire(); }
    [[nodiscard]] std::uint64_t taken() const noexcept { return taken_.load_acquire(); }

    // The count of the marks that the program wrote over before the stage read them.  The stage counts
    // them when it skips them.
    [[nodiscard]] std::uint64_t drops() const noexcept { return dropped_.load_acquire(); }

    // The detect stage only.  Calls body(words, is_after_loss) for each mark from the place on, until
    // the body gives false or no mark is left.  True takes the mark, and false leaves it for a later
    // walk.  is_after_loss tells that the program wrote over the mark before this one.  The end of
    // the walk gives the near slots before the place back.  Complexity: O(the marks that it gives).
    template <class Body>
    CRUCIBLE_INLINE void walk(MarkPlace& place, Body const& body) const noexcept {
        std::uint64_t const before = place.next;
        std::uint64_t written = written_.load_acquire();
        while (place.next < written) {
            MarkWords words{};
            if (!read_near_(place.next, words)) {
                if (written - place.next < QueuedMarks) {
                    words = read_queued_(place.next);
                    written = written_.load_acquire();
                }
                // The program can write the slot of the mark that is QueuedMarks before the count at
                // any time, so that mark counts as gone too.
                if (written - place.next >= QueuedMarks) {
                    skip_(place, written - QueuedMarks + 1);
                    continue;
                }
            }
            if (!body(words, place.is_after_loss)) break;
            place.pass();
        }
        if (place.next != before) taken_.store_release(place.next);
    }

private:
    // A slot of the queue.
    struct QueuedSlot final {
        ::fixy::Atomic<std::uint64_t> point{0};
        ::fixy::Atomic<std::uint64_t> end{0};
    };
    // A near slot: the words, and the number of the mark plus one.  Two slots fill one cache line, so
    // the entry and the exit of a forward stand in one line.
    struct NearSlot final {
        ::fixy::Atomic<std::uint64_t> number_end{0};
        ::fixy::Atomic<std::uint64_t> point{0};
        ::fixy::Atomic<std::uint64_t> end{0};
        // No code reads it.  Two threads can reach each word of a slot, so it is a cell too.
        ::fixy::Atomic<std::uint64_t> pad{0};
    };

    [[nodiscard]] static ::fixy::Index<NearMarks> near_slot_of_(std::uint64_t number) noexcept {
        return ::fixy::Index<NearMarks>::check(number % NearMarks).expect("a number modulo NearMarks is below it");
    }
    [[nodiscard]] static ::fixy::Index<QueuedMarks> queued_slot_of_(std::uint64_t number) noexcept {
        return ::fixy::Index<QueuedMarks>::check(number % QueuedMarks)
            .expect("a number modulo QueuedMarks is below it");
    }

    // The look at taken_ comes before it, so the stage is through with the mark that stood there.
    CRUCIBLE_INLINE void write_near_(std::uint64_t number, MarkWords const& words) const noexcept {
        near_.with_element(near_slot_of_(number), [number, &words](NearSlot& slot) noexcept {
            slot.point.store_release(words.point);
            slot.end.store_release(words.end);
            slot.number_end.store_release(number + 1);
        });
    }

    // Writes a mark when the near slots look full: near after all when the stage went on, else into the
    // queue.
    CRUCIBLE_COLD void write_ahead_(std::uint64_t number, MarkWords const& words) const noexcept {
        look_at_taken_();
        if (number - seen_taken_.load_acquire() < NearMarks) {
            write_near_(number, words);
            return;
        }
        queued_.with_element(queued_slot_of_(number), [&words](QueuedSlot& slot) noexcept {
            slot.point.store_release(words.point);
            slot.end.store_release(words.end);
        });
    }

    void look_at_taken_() const noexcept { seen_taken_.store_release(taken_.load_acquire()); }

    // Skips the marks from the place to the number, and counts them.  The stage is the one writer of the
    // count, so a step is a load and a store.
    CRUCIBLE_COLD void skip_(MarkPlace& place, std::uint64_t number) const noexcept {
        dropped_.store_release(dropped_.load_acquire() + (number - place.next));
        place.skip_to(number);
    }

    // Reads the mark from its near slot, and gives false when the slot has a different mark.
    [[nodiscard]] CRUCIBLE_INLINE bool read_near_(std::uint64_t number, MarkWords& words) const noexcept {
        return near_.with_element(near_slot_of_(number), [number, &words](NearSlot& slot) noexcept {
            if (slot.number_end.load_acquire() != number + 1) return false;
            words = MarkWords{.point = slot.point.load_acquire(), .end = slot.end.load_acquire()};
            return true;
        });
    }

    [[nodiscard]] CRUCIBLE_INLINE MarkWords read_queued_(std::uint64_t number) const noexcept {
        return queued_.with_element(queued_slot_of_(number), [](QueuedSlot& slot) noexcept {
            return MarkWords{.point = slot.point.load_acquire(), .end = slot.end.load_acquire()};
        });
    }

    // The program writes these cells: the near slots, the count of the marks, and the count of the
    // taken marks that it saw last.
    alignas(64) mutable ::fixy::FixedArray<NearSlot, NearMarks> near_{};
    mutable ::fixy::Atomic<std::uint64_t> written_{0};
    mutable ::fixy::Atomic<std::uint64_t> seen_taken_{0};
    // The detect stage writes the count of the marks that it took, and of the ones that it skipped.
    alignas(64) mutable ::fixy::Atomic<std::uint64_t> taken_{0};
    mutable ::fixy::Atomic<std::uint64_t> dropped_{0};
    // The program writes the queue.
    alignas(64) mutable ::fixy::FixedArray<QueuedSlot, QueuedMarks> queued_{};
};

}  // namespace crucible
