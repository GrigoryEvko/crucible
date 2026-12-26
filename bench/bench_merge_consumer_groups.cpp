// The rows of groups of the merge consumer bench (the units of
// bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

namespace {

// The rows of one kind with one reader in each of two groups: each group alone,
// and the two groups at the same time.
template <class Kind>
void run_group_kind(::fixy::TextView prefix, ::fixy::TextView kind, Group const& first, Group const& second,
                    Reports& reports) {
    run_row<Kind>(first.reader, name_row(prefix, kind, "first group alone", first.writers.size(), ""), first.writers,
                  first.writers.size(), reports);
    run_row<Kind>(second.reader, name_row(prefix, kind, "second group alone", second.writers.size(), ""),
                  second.writers, second.writers.size(), reports);
    run_pair_row<Kind>(name_row(prefix, kind, "two groups at once", first.writers.size() + second.writers.size(), ""),
                       first, second);
}

}  // namespace

// The rows of groups: tier 1 with its reader, and tier 2 with its first core as
// the reader.  A run with one tier gives no row.
void run_group_rows(RowPlace const& place, Reports& reports) {
    if (place.tiers < 2) return;
    Group const first{.reader = place.reader, .writers = cores_of_tier(place.cores, 1)};
    CpuList const far = cores_of_tier(place.cores, 2);
    if (far.size() < 2) return;
    Group second{.reader = cpu_at(far.view(), 0)};
    for (std::size_t position = 1; position < far.size(); ++position)
        static_cast<void>(second.writers.append(cpu_at(far.view(), position)).expect("a tier fits a list"));
    run_group_kind<RingPull<256>>(place.prefix, "ring pull", first, second, reports);
    run_group_kind<KeptPull>(place.prefix, "kept pull", first, second, reports);
    run_group_kind<MergePull<kPop>>(place.prefix, "merge pull", first, second, reports);
    run_group_kind<VisitPull<>>(place.prefix, "visit pull", first, second, reports);
}

}  // namespace bench_merge
