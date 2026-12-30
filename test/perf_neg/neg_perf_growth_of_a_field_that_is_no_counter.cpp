// Negative compile test.  This file must fail to compile.
//
// The difference of two snapshots of a facade is growth_between (crucible/perf/CounterDelta.h),
// which reads the fields by reflection.  A person adds the thread of the reading, and a thread
// has no growth.  A difference that names each counter by hand would lose it in silence.
//
// Expected diagnostic: the rule has no call for the type of the field reader.

#include <crucible/perf/CounterDelta.h>
#include <crucible/perf/GlobalId.h>
#include <crucible/perf/SchedSwitch.h>

struct SnapshotOfAThread : crucible::perf::SchedSwitch::Snapshot {
    crucible::perf::GlobalThreadId reader{};
};

int main() {
    const SnapshotOfAThread older{};
    const SnapshotOfAThread newer{};
    return static_cast<int>(crucible::perf::growth_between(older, newer).preemptions);
}
