// The held readers of the merge consumer bench (the units of
// bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

namespace {

// Keeps the reader of one kind on tier 1 busy for kHoldNs, so a tool can count
// the thread that has only the CPU of the reader in its affinity.
template <class Kind>
void hold_kind(RowPlace const& place) {
    CpuList const near = cores_of_tier(place.cores, 1);
    run_reader<Kind>(place.reader, near.view(), [](auto const& take) noexcept {
        bench::print("  held for {} ms: {} M items/s\n", kHoldNs / 1000000, measure_window<kHoldNs>(take) / 1000);
    });
}

}  // namespace

void hold_reader(HeldKind kind, RowPlace const& place) {
    switch (kind) {
        case HeldKind::line:
            hold_kind<LinePull>(place);
            break;
        case HeldKind::ring:
            hold_kind<RingPull<256>>(place);
            break;
        case HeldKind::lane:
            hold_kind<RingLogicPull>(place);
            break;
        case HeldKind::kept:
            hold_kind<KeptPull>(place);
            break;
        case HeldKind::merge:
            hold_kind<MergePull<kPop>>(place);
            break;
        case HeldKind::visit:
            hold_kind<VisitPull<>>(place);
            break;
        default:
            ::fixy::unreachable();
    }
}

}  // namespace bench_merge
