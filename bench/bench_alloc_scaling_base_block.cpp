// The first group of the rows of the base (the units of
// bench_alloc_scaling_rows.h): the size classes, larson, xmalloc and
// cache-scratch.

#include "bench_alloc_scaling_rows.h"

namespace bench_alloc {

void run_base_block_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    run_block_rows<BaseAdapter>(spread, arguments, record);
}

}  // namespace bench_alloc
