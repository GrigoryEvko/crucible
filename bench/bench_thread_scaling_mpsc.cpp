// The rows of the ring of many producers and one consumer, with its pinned
// reference (the units of bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_mpsc_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, Reports& reports) noexcept {
    run_op_rows<OpKind::MpscPush>(spread, counts, "mpsc push: the last thread is the one consumer", reports);
    run_op_rows<OpKind::MpscPackedPush>(spread, counts, "mpsc packed push: the ring with packed cells, one consumer",
                                        reports);
    run_op_rows<OpKind::MpscBatchPush>(spread, counts, "mpsc batch push: batches of 16, and batch pops of up to 64",
                                       reports);
    if (kHasMpmcQueueReference) {
        run_op_rows<OpKind::MpscReferencePush>(spread, counts,
                                               "mpsc reference push: the pinned MPMCQueue of Erik Rigtorp", reports);
    }
    run_op_rows<OpKind::MpscSlowPush>(spread, counts, "mpsc slow push: the mpsc push with one slow producer", reports);
}

}  // namespace bench_scaling
