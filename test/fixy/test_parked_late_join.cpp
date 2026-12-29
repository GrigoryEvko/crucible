// Tests of the pool of a parked merge channel (fixy/concurrent/ProducerPool.h), for values and for
// Boxes.  late_join_rig.h names its walks and its race.

#include <fixy/check/Check.h>
#include <fixy/concurrent/ParkedMergeChannel.h>

#include "late_join_rig.h"

int main() {
    namespace rig = ::late_join_rig;
    namespace c = ::fixy::concurrent;
    rig::run_each_test<c::Late<c::ParkedMergeOf<rig::Item, rig::kCells, rig::kMostLanes>>,
                       c::Late<c::ParkedMergeOf<rig::Box, rig::kCells, rig::kMostLanes>>>();
    ::fixy::check::pass(rig::kTest, "test_parked_late_join: PASSED\n");
    return 0;
}
