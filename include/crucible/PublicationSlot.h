#pragma once

// The slot of the newest publication, from the publish stage of the background thread to the
// foreground of a Vigil (crucible/BackgroundThread.h).
//
//   slot.give(stage, stored, terms)   the publish stage puts a publication into the slot
//   slot.stored(stage)                the region in the slot, for the stage, or none
//   slot.has_region()                 true while the slot holds a publication that nobody took
//   slot.take()                       the foreground takes the publication, or none
//   slot.look()                       the foreground reads the publication and leaves it there
//
// Publication
//   A publication is the record of a region and its terms.  One region can have more than one
//   publication: a later iteration that is equal to it brings other terms, such as a new reset
//   point.  The record of a region never changes, so the slot holds a Ref of it.
//
// Two entries and one number
//   The stage counts its publications from 1.  The slot has two entries, and a publication goes
//   into the entry that its number selects.  So the stage always writes the entry that the newest
//   publication is not in.  It stores the number of the publication at the end, in one word with
//   the mark of a held slot.
//
//   A reader loads the word, copies the entry of its number, and reads the word again.  The stage
//   writes an entry only after it stored the number after the one of that entry.  So a copy that a
//   write overlaps comes with a word that changed, and the reader starts again.  Each new start
//   needs one more whole publication.  With no publication in between, the first copy counts.
//
//   Thus an answer of none means one thing: the slot is empty.  A stage that stops at any place
//   inside give stops no reader, also in a child of a fork, where no stage goes on.
//
// Each publication is taken one time
//   A take changes the mark of the word by a compare-and-swap that names the number.  A newer
//   publication makes it fail, and the take starts again.  So the foreground takes a publication
//   whole and one time, and the last one reaches a foreground that goes on to look.
//   test/model/test_model_publication_slot.cpp walks each order of the two threads.
//
// Threads
//   The publish stage is the one writer of the entries and of each number, and it proves itself.
//   The foreground thread is the one taker, and it writes only the mark.
//
// Parts
//   Parts names the types of one slot, so that this header takes only names of the base:
//     Stage     the proof of the publish stage, with prove_sole_writer<Role>()
//     Stored    the record of a region in its store
//     Terms     the part of a publication that belongs to the iteration

#include <fixy/Core.h>
#include <fixy/concurrent/AtomicSnapshot.h>
#include <foundation/Platform.h>
#include <foundation/SoleWriterProof.h>

#include <cstdint>
#include <utility>

namespace crucible {

template <class Parts>
concept PublicationParts = requires {
    typename Parts::Stage;
    typename Parts::Stored;
    typename Parts::Terms;
};

template <PublicationParts Parts>
class PublicationSlot final {
public:
    using Stage = typename Parts::Stage;
    using Stored = typename Parts::Stored;
    using Terms = typename Parts::Terms;
    using Record = ::fixy::Ref<Stored const>;

    // A publication, as the foreground reads it.
    struct Publication {
        Record stored;
        Terms terms{};
    };

    PublicationSlot() noexcept = default;
    PublicationSlot(PublicationSlot const&) = delete("the two threads of a slot name one slot");
    PublicationSlot& operator=(PublicationSlot const&) = delete("the two threads of a slot name one slot");

    // Replaces the publication in the slot.  A take beside the call changes only the mark of the
    // word, so the number that the stage reads is its own last one.  Complexity: O(1), with no wait.
    void give(Stage const& stage, Record stored, Terms const& terms) noexcept {
        uint64_t const number = newest_.load_acquire().number() + 1;
        Entry& entry = entry_(number);
        entry.terms.publish(stage.template prove_sole_writer<EntryRole>(), terms);
        entry.region.store_release(stage.template prove_sole_writer<EntryRole>(), Region::some(stored));
        newest_.store_release(Newest::held(number));
    }

    // Complexity: O(1).
    [[nodiscard]] ::fixy::Option<Record> stored(Stage const& stage) const noexcept {
        Newest const newest = newest_.load_acquire();
        if (!newest.is_held()) return ::fixy::none;
        return entry_(newest.number()).region.load_owned(stage.template prove_sole_writer<EntryRole>());
    }

    // The acquire load pairs with the release store of give, so every byte of the region is
    // visible after an answer of true.  Complexity: O(1), one load.
    [[nodiscard]] CRUCIBLE_INLINE bool has_region() const noexcept { return newest_.load_acquire().is_held(); }

    // None only from an empty slot.  The slot is empty after the call.  Complexity: O(1), and one
    // more turn for each publication that comes in during the call.
    [[nodiscard]] ::fixy::Option<Publication> take() noexcept {
        for (;;) {
            Newest const newest = newest_.load_acquire();
            if (!newest.is_held()) return ::fixy::none;
            ::fixy::Option<Publication> copy = copy_of_(newest);
            if (copy.is_some() && newest_.cas_acq_rel(newest, Newest::taken(newest.number())).is_ok()) return copy;
            CRUCIBLE_SPIN_PAUSE;
        }
    }

    // None only from an empty slot.  Complexity: as of a take.
    [[nodiscard]] ::fixy::Option<Publication> look() const noexcept {
        for (;;) {
            Newest const newest = newest_.load_acquire();
            if (!newest.is_held()) return ::fixy::none;
            ::fixy::Option<Publication> copy = copy_of_(newest);
            if (copy.is_some() && newest_.load_acquire().word == newest.word) return copy;
            CRUCIBLE_SPIN_PAUSE;
        }
    }

private:
    using Region = ::fixy::Option<Record>;
    struct EntryRole final {};
    using EntryWriter = ::foundation::SoleWriterProof<Stage, EntryRole>;

    // The word of the slot: the number of the newest publication, and the mark of a held slot in
    // the lowest bit.  The number never goes back, so a word names one state of the slot.
    struct Newest final {
        uint64_t word = 0;

        [[nodiscard]] static constexpr Newest held(uint64_t number) noexcept { return Newest{.word = number * 2 + 1}; }
        [[nodiscard]] static constexpr Newest taken(uint64_t number) noexcept { return Newest{.word = number * 2}; }
        [[nodiscard]] constexpr uint64_t number() const noexcept { return word / 2; }
        [[nodiscard]] constexpr bool is_held() const noexcept { return word % 2 != 0; }
    };

    struct Entry final {
        ::fixy::Atomic<Region, EntryWriter> region{};
        ::fixy::concurrent::AtomicSnapshot<Terms, EntryWriter> terms{Terms{}};
    };

    [[nodiscard]] Entry& entry_(uint64_t number) noexcept { return number % 2 == 0 ? even_ : odd_; }
    [[nodiscard]] Entry const& entry_(uint64_t number) const noexcept { return number % 2 == 0 ? even_ : odd_; }

    // The entry of a publication, or none while the stage writes a later one into it.  The parts
    // can be of two publications, so the caller reads the word again before it uses them.  Each
    // load here acquires the stores of the stage, so after a part of a later publication the
    // caller does not find the word of this one.
    [[nodiscard]] ::fixy::Option<Publication> copy_of_(Newest newest) const noexcept {
        Entry const& entry = entry_(newest.number());
        CRUCIBLE_LET_ELSE(record, entry.region.load_acquire(), ::fixy::none);
        CRUCIBLE_LET_ELSE(terms, entry.terms.try_load(), ::fixy::none);
        return ::fixy::some(Publication{.stored = record, .terms = terms});
    }

    // Each op of the foreground reads the word.  The stage writes the entries beside it.
    alignas(64)::fixy::Atomic<Newest> newest_{};
    alignas(64) Entry even_{};
    alignas(64) Entry odd_{};
};

}  // namespace crucible
