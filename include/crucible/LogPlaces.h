#pragma once

// Types that name no place of the metadata log.
//
//   NamesNoLogPlace<T>   true when no member of a T, at any depth, is a position in the log, a view of
//                        the log or the records of a held op
//
// The build stage of the background pipeline copies the records of a work into the arena of its region.
// The publish stage then releases them, also while the region still waits for it
// (crucible/CopiedFloors.h).  So the message to the publish stage and each op of a region must name no
// record of the log: a read through such a name would find the records of a later op.  The walk of
// foundation/alloc/Demand.h reads each member, and a member that it does not know gives no answer and
// so no permission.
//
// Limits
//   An integer that holds the number of a record is no position for the walk, and the walk reads no
//   enumeration.  So it does not find a TailRecord, the position of a tail.  The detect stage copies
//   each tail before the message to the build stage goes (HeldTail), so only the floors name one.
//   The gate of a channel asks another question: a view of the log can go to a different thread, because
//   the log is a shared object.
//
// Only a file that asks for the property includes this header.

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <foundation/alloc/Demand.h>

namespace crucible {

template <class T>
concept NamesNoLogPlace = ::foundation::alloc::HoldsNo<T, MetaIndex> && ::foundation::alloc::HoldsNo<T, HeldRecords>
                       && ::foundation::alloc::HoldsNo<T, MetaLogConsumerView>;

}  // namespace crucible
