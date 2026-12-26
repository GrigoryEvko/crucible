// The permissioned rows of the lanes channel (the units of
// bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_lanes_channel_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts,
                            Reports& reports) noexcept {
    run_op_rows<OpKind::LanesPermissionedPush>(
        spread, counts, "lanes permissioned push: the lanes channel, each end in the body of its worker", reports);
}

}  // namespace bench_scaling
