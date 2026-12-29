// A count of a perf event can miss the events of some time, so TimedCount has no member
// that gives the count alone.  A reader asks whole(), which has no value for a part, or
// partial(), which gives the two times beside the count.  Nothing here is ever run.

#include <fixy/os/PerfEvent.h>

namespace perf = fixy::perf;

int main() {
    perf::TimedCount const read{perf::PartialCount{.count = 7}};
    return read.count == 7 ? 0 : 1;
}
