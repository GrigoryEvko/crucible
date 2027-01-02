#pragma once

// What the build of a work tells when it is through with the records of the work.
//
//   CopyNotice{floors, releaser, records, tails}   the floors behind one work (crucible/CopiedFloors.h)
//   tell_copied(writer, copied)                    the log can take the records before copied back
//   tell(writer)                                   the log can take the records of the work back
//
// The build stage gives a notice to the build of each work, by value.  The build calls tell_copied
// after each part of the copy of the records, and tell right after the copy, long before its end.  A
// notice with no floors tells nobody, for a build with no pipeline.

#include <crucible/CopiedFloors.h>
#include <fixy/Core.h>
#include <fixy/concurrent/ParkWord.h>

namespace crucible {

// Writer is the proof of the one thread that stores the floors.  Records and Tails are positions of the
// log.
template <class Writer, class Records, class Tails>
class CopyNotice final {
public:
    using Floors = CopiedFloors<Writer, Records, Tails>;

    CopyNotice() noexcept = default;
    // The releaser is the word of the stage that gives the records back to the producer.
    CopyNotice(::fixy::Ref<Floors const> floors, ::fixy::Ref<::fixy::concurrent::ParkWord const> releaser,
               Records records, Tails tails) noexcept
        : told_{::fixy::some(Told{.floors = floors, .releaser = releaser, .records = records, .tails = tails})} {}

    // The calling thread reads no record before the floors after the call.  The releaser can park, so
    // the notify comes after the stores.  A second call stores the same floors again.  Complexity: O(1).
    void tell(Writer const& writer) const noexcept {
        for (Told const& told : told_) {
            told.floors->store(writer, told.records, told.tails);
            told.releaser->notify();
        }
    }

    // The copy is through with each record before copied, and it goes on behind it.  The floor is never
    // past the floor behind the work, because a later work can hold a record from there on.  The
    // positions of one copy only grow, so the floor only grows too.  Complexity: O(1).
    void tell_copied(Writer const& writer, Records copied) const noexcept {
        for (Told const& told : told_) {
            told.floors->store_records(writer, is_at_or_after(copied, told.records) ? told.records : copied);
            told.releaser->notify();
        }
    }

private:
    struct Told {
        ::fixy::Ref<Floors const> floors;
        ::fixy::Ref<::fixy::concurrent::ParkWord const> releaser;
        Records records;
        Tails tails;
    };
    ::fixy::Option<Told> told_{};
};

}  // namespace crucible
