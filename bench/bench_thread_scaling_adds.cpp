// The rows of the adds: the shared, own and sharded cells and the two
// histograms (the units of bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_add_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, Reports& reports) noexcept {
    run_op_rows<OpKind::SharedAdd>(spread, counts, "shared add: one cell for all threads", reports);
    run_op_rows<OpKind::OwnAdd>(spread, counts, "own add: one cell on its own line for each thread", reports);
    run_op_rows<OpKind::ShardedAdd>(spread, counts, "sharded add: the shard of the thread of a ShardedTally", reports);
    run_op_rows<OpKind::ShardedMax>(spread, counts, "sharded max: the shard of the thread of a ShardedMonotonic",
                                    reports);
    run_op_rows<OpKind::HdrRecord>(spread, counts, "hdr record: one HdrHistogram for all threads", reports);
    run_op_rows<OpKind::ShardedHdrRecord>(
        spread, counts, "sharded hdr record: the shard of the thread of a ShardedHdrHistogram", reports);
}

}  // namespace bench_scaling
