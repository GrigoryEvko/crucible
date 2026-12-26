// The rows of floor of the merge consumer bench (the units of
// bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

// The rows of floor: each kind with each measured tier, and the rows of cores
// of each tier together.  Complexity: quadratic in the cores of the run.
void run_floor_rows(RowPlace const& place, Reports& reports) {
    CpuList every{};
    run_full_row<LinePull>(place, "line pull", "own", every, "", reports);
    for (std::size_t tier = 1; tier <= place.tiers; ++tier) {
        CpuList const cpus = cores_of_tier(place.cores, tier);
        RowName scope{};
        static_cast<void>(::fixy::format(scope, "tier {}", tier).expect("a scope is short"));
        for (std::size_t const count : ::fixy::FixedArray<std::size_t, 4>{1, 2, 4, 8}) {
            if (count >= cpus.size()) break;
            run_row<LinePull>(place.reader, name_row(place.prefix, "line pull", scope.view(), count, ""), cpus, count,
                              reports);
        }
        run_full_row<LinePull>(place, "line pull", scope.view(), cpus, "", reports);
        run_full_row<RingPull<64>>(place, "ring pull", scope.view(), cpus, ", tail 64", reports);
        run_full_row<RingPull<256>>(place, "ring pull", scope.view(), cpus, ", tail 256", reports);
        run_full_row<RingLogicPull>(place, "lane pull", scope.view(), cpus, "", reports);
        run_full_row<KeptPull>(place, "lane pull", scope.view(), cpus, ", spaced, visit kept", reports);
        run_full_row<MergePull<kPop>>(place, "merge pull", scope.view(), cpus, ", pop 64", reports);
        run_full_row<MergePull<256>>(place, "merge pull", scope.view(), cpus, ", pop 256", reports);
        for (::fixy::CpuIndex const cpu : cpus) {
            if (every.size() >= tier * (kMaxWriters / place.tiers)) break;
            static_cast<void>(every.append(cpu).expect("a row holds at most kMaxWriters writers"));
        }
    }
    if (place.tiers < 2) return;
    run_full_row<LinePull>(place, "line pull", "each tier", every, "", reports);
    run_full_row<MergePull<kPop>>(place, "merge pull", "each tier", every, ", pop 64", reports);
}

}  // namespace bench_merge
