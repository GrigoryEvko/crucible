// Negative-compile test. This file must fail to compile.
//
// load_sched_switch takes the startup load context and a set of roots, and
// no parameter has a default.  A call with no argument has too few
// arguments, so no caller loads the program without the evidence of process
// startup.

#include <crucible/perf/SchedSwitch.h>

int main() {
    ::fixy::Option<crucible::perf::SchedSwitch> hub = crucible::perf::load_sched_switch();
    (void)hub;
    return 0;
}
