// The rows of the two rings of one producer and one consumer, with the pinned
// reference (the units of bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_spsc_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, Reports& reports) noexcept {
    run_op_rows<OpKind::SpscPush>(spread, counts, "spsc push: the main thread produces, with the proof of each side",
                                  reports);
    run_op_rows<OpKind::SpscBatchPush>(spread, counts, "spsc batch push: batches of 16, and batch pops of up to 64",
                                       reports);
    if (kHasSpscReference) {
        run_op_rows<OpKind::SpscReferencePush>(spread, counts,
                                               "spsc reference push: the pinned SPSCQueue of Erik Rigtorp", reports);
    }
    run_op_rows<OpKind::SpscTrip>(
        spread, counts, "spsc trip: one number to the other thread and its answer back, with work between", reports);
    run_op_rows<OpKind::StreamPush>(spread, counts, "stream push: the spsc push over lines of items", reports);
    run_op_rows<OpKind::StreamBatchPush>(spread, counts, "stream batch push: the spsc batch push over lines of items",
                                         reports);
    run_op_rows<OpKind::StreamTrip>(spread, counts, "stream trip: the spsc trip over lines of items", reports);
}

}  // namespace bench_scaling
