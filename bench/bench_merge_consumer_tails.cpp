// The rows of tails of the merge consumer bench (the units of
// bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

// The rows of tails: each rule of the tail on lanes with one empty line, with
// runs of 64 and of 256 items, beside the merge ring with the same runs.
void run_tail_rows(RowPlace const& place, Reports& reports) {
    constexpr LaneLines spaced = LaneLines::spaced;
    for (std::size_t tier = 1; tier <= ::fixy::min(place.tiers, std::size_t{2}); ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        ::fixy::TextView const scope = tier == 1 ? ::fixy::TextView{"tier 1"} : ::fixy::TextView{"tier 2"};
        run_full_row<LanePull<spaced, TailRule::each_pop>>(place, "tail each pop", scope, cpus, ", run 64", reports);
        run_full_row<LanePull<spaced, TailRule::each_receive>>(place, "tail each receive", scope, cpus, ", run 64",
                                                               reports);
        run_full_row<LanePull<spaced, TailRule::each_visit>>(place, "tail each visit", scope, cpus, ", run 64",
                                                             reports);
        run_full_row<LanePull<spaced, TailRule::each_pop, kQuota>>(place, "tail each pop", scope, cpus, ", run 256",
                                                                   reports);
        run_full_row<LanePull<spaced, TailRule::each_receive, kQuota>>(place, "tail each receive", scope, cpus,
                                                                       ", run 256", reports);
        run_full_row<LanePull<spaced, TailRule::each_visit, kQuota>>(place, "tail each visit", scope, cpus, ", run 256",
                                                                     reports);
        run_full_row<MergePull<kPop>>(place, "merge pull", scope, cpus, ", run 64", reports);
        run_full_row<MergePull<kQuota>>(place, "merge pull", scope, cpus, ", run 256", reports);
    }
}

}  // namespace bench_merge
