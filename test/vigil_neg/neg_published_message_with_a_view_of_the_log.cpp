// Negative-compile test.  This file must fail to compile.
//
// The publish stage releases the records of a region that still waits for it
// (crucible/CopiedFloors.h).  A message that holds a view of the log beside its region
// could read a record after the producer wrote over it, so NamesNoLogPlace refuses it.
//
// Expected diagnostic: the assertion fails, and it names the concept.

#include <crucible/BackgroundThread.h>
#include <crucible/LogPlaces.h>
#include <crucible/MetaLog.h>

namespace {
struct RegionWithTheLog final {
    crucible::BuiltRegion::Parts region;
    crucible::MetaLogConsumerView log;
};
}  // namespace

static_assert(crucible::NamesNoLogPlace<RegionWithTheLog>);

int main() { return 0; }
