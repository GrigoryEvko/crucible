// The permissioned rows of the merge channel (the units of
// bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_merge_channel_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts,
                            Reports& reports) noexcept {
    run_op_rows<OpKind::MergePermissionedPush>(
        spread, counts, "merge permissioned push: the merge channel, a lane and each end in the body of its worker",
        reports);
    run_op_rows<OpKind::MergePermissionedBatchPush>(
        spread, counts, "merge permissioned batch push: the merge channel, batches of 16, a receive in place", reports);
}

}  // namespace bench_scaling
