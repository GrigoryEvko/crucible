// The rows of push of the merge consumer bench (the units of
// bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

// The rows of push: the latency of a push of the raw ring with each publish of
// the tail, and of the merge ring.
void run_push_rows(RowPlace const& place, Reports& reports) {
    CpuList const near = cores_of_tier(place.cores, 1);
    auto const name = [&place, &near](::fixy::TextView words) noexcept {
        return name_row(place.prefix, "push", "tier 1", near.size(), words);
    };
    run_push_row<RingPull<64>>(place.reader, name(", ring, tail 64"), near, reports);
    run_push_row<RingPull<256>>(place.reader, name(", ring, tail 256"), near, reports);
    run_push_row<MergePull<kPop>>(place.reader, name(", merge ring, pop 64"), near, reports);
    run_push_row<MergePull<kQuota>>(place.reader, name(", merge ring, pop 256"), near, reports);
    run_push_row<VisitPull<>>(place.reader, name(", merge ring, visit"), near, reports);
}

}  // namespace bench_merge
