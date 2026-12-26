// The rows of the ring of many producers and many consumers, with its pinned
// reference (the units of bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_mpmc_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, Reports& reports) noexcept {
    run_op_rows<OpKind::MpmcPush>(spread, counts,
                                  "mpmc push: the first half of the threads produce, the last half consume", reports);
    run_op_rows<OpKind::MpmcPackedPush>(
        spread, counts, "mpmc packed push: the ring with packed cells, half of the threads consume", reports);
    run_op_rows<OpKind::MpmcBatchPush>(
        spread, counts, "mpmc batch push: batches of 16, batch pops of up to 64, half of the threads consume", reports);
    run_op_rows<OpKind::MpmcFanInPush>(
        spread, counts, "mpmc fan-in push: the MPMC ring with the last thread the one consumer", reports);
    if (kHasMpmcQueueReference) {
        run_op_rows<OpKind::MpmcReferencePush>(
            spread, counts, "mpmc reference push: the pinned MPMCQueue of Erik Rigtorp, half of the threads consume",
            reports);
    }
}

}  // namespace bench_scaling
