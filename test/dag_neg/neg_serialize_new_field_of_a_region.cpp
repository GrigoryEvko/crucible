// Negative compile test.  This file must fail to compile.
//
// The writer of a region pairs the fields of RegionNode and of its base TraceNode with
// the fields of the record on disk (region_record_of of crucible/Serialize.h).
// WiderRegion has one field more, as after an edit that forgets the record.  The store
// would drop the field from each region, and a load would give its first value.
//
// Expected diagnostic: the field retry_count has no partner.

#include <crucible/Serialize.h>

struct WiderRegion : crucible::RegionNode {
    uint32_t retry_count = 0;
};

crucible::detail_ser::RegionRecord record_of(WiderRegion const& region);

crucible::detail_ser::RegionRecord record_of(WiderRegion const& region) {
    using crucible::detail_ser::RegionFacts;
    using crucible::detail_ser::RegionRecord;
    using crucible::detail_ser::RegionToRecordRule;
    return ::foundation::core::gather_fields<RegionRecord, RegionToRecordRule>(region, RegionFacts{});
}

int main() { return 0; }
