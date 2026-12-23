// The rows of the two floors (the units of bench_alloc_scaling_rows.h): the
// ops of larson, xmalloc and alloc-test with no allocator, and the ops of
// larson and alloc-test with the least allocator that uses a block again.

#include "bench_alloc_scaling_rows.h"

namespace bench_alloc {

namespace {

using Floor = FloorAdapter<FloorThread>;
using Own = FloorAdapter<OwnThread>;

static_assert(ThreadAdapter<Floor> && ThreadAdapter<Own>, "each floor gives its blocks from a state of the thread");

// The rows of the workload W of one floor, when the arguments select them.
template <RowAdapter A, class W>
void run_selected(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    if (arguments.selection.has(A::kind) && arguments.selection.has(W::kRow))
        run_workload_rows<A, W>(spread, arguments.counts.view(), record);
}

}  // namespace

void run_floor_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    run_selected<Floor, Larson<Floor>>(spread, arguments, record);
    run_selected<Floor, Xmalloc<Floor>>(spread, arguments, record);
    run_selected<Floor, AllocTest<Floor>>(spread, arguments, record);
    run_selected<Own, Larson<Own>>(spread, arguments, record);
    run_selected<Own, AllocTest<Own>>(spread, arguments, record);
}

}  // namespace bench_alloc
