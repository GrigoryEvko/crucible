// The rows of the merge ring and of the ring of lanes, with the pinned
// reference of the merge form (the units of bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_merge_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, Reports& reports) noexcept {
    if (kHasConcurrentQueueReference) {
        run_op_rows<OpKind::MergeReferencePush>(
            spread, counts,
            "merge reference push: the pinned ConcurrentQueue of Cameron Desrochers, a token for each producer",
            reports);
    }
    run_op_rows<OpKind::MergeBatchPush>(
        spread, counts,
        "merge batch push: a lane of the merge ring for each producer, batches of 16, batch pops of up to 256",
        reports);
    if (kHasConcurrentQueueReference) {
        run_op_rows<OpKind::MergeReferenceBatchPush>(
            spread, counts,
            "merge reference batch push: the bulk calls of the pinned ConcurrentQueue, a token for each producer",
            reports);
    }
    run_op_rows<OpKind::LanesPush>(
        spread, counts, "lanes push: one SPSC lane for each producer, read in the order of the lanes", reports);
    run_op_rows<OpKind::LanesSlowPush>(spread, counts, "lanes slow push: the lanes push with one slow producer",
                                       reports);
}

}  // namespace bench_scaling
