// The rows of scale of the merge consumer bench (the units of
// bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

// The rows of scale: the floor, the merge ring with its runs and the visit in
// place, over the count of the writers of tier 1 and of tier 2.
void run_scale_rows(RowPlace const& place, Reports& reports) {
    for (std::size_t tier = 1; tier <= ::fixy::min(place.tiers, std::size_t{2}); ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        ::fixy::TextView const scope = tier == 1 ? ::fixy::TextView{"tier 1"} : ::fixy::TextView{"tier 2"};
        for (std::size_t const asked : ::fixy::FixedArray<std::size_t, 4>{1, 2, 4, kMaxWriters}) {
            std::size_t const count = ::fixy::min(asked, cpus.size());
            auto const name = [&place, scope, count](::fixy::TextView kind, ::fixy::TextView words) noexcept {
                return name_row(place.prefix, kind, scope, count, words);
            };
            run_row<LinePull>(place.reader, name("line pull", ""), cpus, count, reports);
            run_row<MergePull<kPop>>(place.reader, name("merge pull", ", push 16, run 64"), cpus, count, reports);
            run_row<MergePull<kQuota>>(place.reader, name("merge pull", ", push 16, run 256"), cpus, count, reports);
            run_row<MergePull<kQuota, kWidePush>>(place.reader, name("merge pull", ", push 64, run 256"), cpus, count,
                                                  reports);
            run_row<VisitPull<>>(place.reader, name("visit pull", ", push 16"), cpus, count, reports);
            run_row<VisitPull<kWidePush>>(place.reader, name("visit pull", ", push 64"), cpus, count, reports);
            if (count == cpus.size()) break;
        }
    }
}

}  // namespace bench_merge
