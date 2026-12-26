// The rows of lines of the merge consumer bench (the units of
// bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

// The rows of lines: each order of the lines of a lane.
void run_line_rows(RowPlace const& place, Reports& reports) {
    CpuList const near = cores_of_tier(place.cores, 1);
    constexpr TailRule each_pop = TailRule::each_pop;
    constexpr TailRule each_visit = TailRule::each_visit;
    run_full_row<LanePull<LaneLines::spsc, each_pop>>(place, "lane pull", "tier 1", near, ", spsc order", reports);
    run_full_row<LanePull<LaneLines::spaced, each_pop>>(place, "lane pull", "tier 1", near, ", spaced", reports);
    run_full_row<LanePull<LaneLines::reader_first, each_pop>>(place, "lane pull", "tier 1", near, ", reader first",
                                                              reports);
    for (std::size_t tier = 1; tier <= ::fixy::min(place.tiers, std::size_t{2}); ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        ::fixy::TextView const scope = tier == 1 ? ::fixy::TextView{"tier 1"} : ::fixy::TextView{"tier 2"};
        run_full_row<LanePull<LaneLines::spsc, each_visit>>(place, "kept pull", scope, cpus, ", spsc order", reports);
        run_full_row<LanePull<LaneLines::spaced, each_visit>>(place, "kept pull", scope, cpus, ", spaced", reports);
        run_full_row<LanePull<LaneLines::reader_first, each_visit>>(place, "kept pull", scope, cpus, ", reader first",
                                                                    reports);
    }
}

}  // namespace bench_merge
