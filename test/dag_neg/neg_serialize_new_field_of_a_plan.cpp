// Negative compile test.  This file must fail to compile.
//
// The reader of a region gives each field of the record of a plan to the plan or to its
// counts (crucible/Serialize.h).  WiderPlan has one field more than MemoryPlan, as after
// an edit that forgets the record.  Each loaded plan would hold its first value, and the
// pool would be another one than the plan of the recording.
//
// Expected diagnostic: the field huge_page_bytes has no partner.

#include <crucible/Serialize.h>

struct WiderPlan : crucible::MemoryPlan {
    uint64_t huge_page_bytes = 0;
};

bool read_plan(crucible::detail_ser::PlanRecord const& record, WiderPlan& plan);

bool read_plan(crucible::detail_ser::PlanRecord const& record, WiderPlan& plan) {
    crucible::detail_ser::PlanCounts counts{};
    return ::foundation::core::scatter_fields<crucible::detail_ser::PlanRule>(record, plan, counts);
}

int main() { return 0; }
