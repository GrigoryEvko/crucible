#pragma once

// The floors of the metadata log up to which the build stage of the background pipeline copied
// each record (crucible/BackgroundThread.h).
//
//   store(writer, records, tails)   the build stage copied each record and each tail before the two
//   store_records(writer, records)  the same for the records alone, in the middle of a copy
//   records(), tails()              the floors that the publish stage can release to
//
// Why the floors do not travel with the messages
//   The publish stage is the one writer of the tail of the log, and it can pack one large region for
//   a longer time than the program takes for an iteration.  The regions behind it then wait in the
//   channel.  The build stage copied their records long before, but a floor that stands behind them
//   in the channel frees nothing until the stage took each of them.  Some regions of 60,000 ops hold
//   the whole log in that way, and the log then has no room for the ops of the program.  So the
//   floors go past the regions in this object, and the publish stage releases to them at each turn
//   of its loop, also between two steps of a packing.
//
// Why each record before a floor is dead
//   A message to the build stage carries the oldest record that it or a later work can hold
//   (DetectState::meta_floor).  The channel is FIFO, so when the build stage receives the message, it
//   is through with each work in front of it.  The build copies the records of a work into the arena
//   of its region, and it keeps no name of the log: no type behind the build stage holds a position
//   or a view of the log.  A reset and a stop skip a work and read none of its records.
//
// Why the build tells its floors before its end
//   An iteration that takes most of the log would keep its room until the next message, and the
//   program would wait for the whole build.  So a work also carries the floor behind it, which the
//   next message brings again, and the build stores that floor right after the copy
//   (crucible/CopyNotice.h).  No later line of the build reads the log.
//
// Why the copy tells its parts
//   The copy of a large iteration takes some tens of milliseconds, and the program records all that
//   time.  With one floor at the end, the log would hold the whole iteration and each record of that
//   time.  The copy goes in the order of the log and reads each record one time, so the build stores
//   a floor after each part of it.  The program then uses the segments of the first parts again.
//
// Order of the two threads
//   The build stage reads the records, and then it stores the floor with a release.  The publish
//   stage loads the floor with an acquire, and then it stores the tail of the log with a release.
//   The producer loads that tail with an acquire before it writes over a record.  So each read of a
//   record comes before the write over it, also while the build stage reads the records after the
//   floor.  Each floor holds alone, so a load that sees a newer floor of the records and an older one
//   of the tails is right too.  test/model/test_model_copied_floors.cpp shows that both orders are
//   necessary.
//
// The floors only grow.  A log takes a floor that it passed already and releases nothing.

#include <fixy/Core.h>
#include <foundation/Platform.h>

namespace crucible {

// Writer is the proof of the one thread that stores.  Records and Tails are positions of the log.
template <class Writer, class Records, class Tails>
class CopiedFloors final {
public:
    // The owner names the first floors, which release nothing.  The default value of a position can
    // be the mark of no position, which stands past each record.
    CopiedFloors(Records first_records, Tails first_tails) noexcept : records_{first_records}, tails_{first_tails} {}
    CopiedFloors(CopiedFloors const&) = delete("the two stages of one pipeline name one pair of floors");
    CopiedFloors& operator=(CopiedFloors const&) = delete("the two stages of one pipeline name one pair of floors");

    // The proof of the writer gives the right to store, and not a mutable reference.  So the build
    // of a work can hold a const reference and no way to end the owner.  Complexity: O(1), two stores.
    CRUCIBLE_INLINE void store(Writer const& /*writer*/, Records records, Tails tails) const noexcept {
        records_.store_release(records);
        tails_.store_release(tails);
    }

    // The floor of the records alone, in the middle of a copy.  Complexity: O(1), one store.
    CRUCIBLE_INLINE void store_records(Writer const& /*writer*/, Records records) const noexcept {
        records_.store_release(records);
    }

    // Complexity: O(1), one load.
    [[nodiscard]] CRUCIBLE_INLINE Records records() const noexcept { return records_.load_acquire(); }
    [[nodiscard]] CRUCIBLE_INLINE Tails tails() const noexcept { return tails_.load_acquire(); }

private:
    alignas(64) mutable ::fixy::Atomic<Records> records_;
    mutable ::fixy::Atomic<Tails> tails_;
};

}  // namespace crucible
