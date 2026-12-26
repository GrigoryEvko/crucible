// The rows of the calls of the base that share a cell or a table between
// threads: the permission pool, the identities, the FP scope, the clock and the
// hot regions (the units of bench_thread_scaling_rows.h).

#include "bench_thread_scaling_rows.h"

namespace bench_scaling {

void run_call_rows(bench::Spread const& spread, ::fixy::View<ThreadCount const> counts, Reports& reports) noexcept {
    run_op_rows<OpKind::PoolLend>(spread, counts, "pool lend: a share of one SharedPermissionPool and its end",
                                  reports);
    run_op_rows<OpKind::PoolUpgrade>(spread, counts, "pool upgrade: the exclusive of that pool and its deposit",
                                     reports);
    run_op_rows<OpKind::IdentityMint>(spread, counts, "identity mint: the next id of the process", reports);
    run_op_rows<OpKind::FpScope>(spread, counts, "fp scope: an FP scope in the mode of the register", reports);
    run_op_rows<OpKind::ClockRead>(spread, counts, "clock read: the mint and one read of a monotonic clock", reports);
    run_op_rows<OpKind::RegionRegister>(spread, counts, "region register: a registration and its withdrawal", reports);
}

}  // namespace bench_scaling
