// The second group of the rows of the base (the units of
// bench_alloc_scaling_rows.h): sh6bench, alloc-test, rptest and the pair rows.

#include "bench_alloc_scaling_rows.h"

namespace bench_alloc {

void run_base_mix_rows(bench::Spread const& spread, Arguments const& arguments, RunRecord& record) {
    run_mix_rows<BaseAdapter>(spread, arguments, record);
}

}  // namespace bench_alloc
