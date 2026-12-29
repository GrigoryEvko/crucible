// Negative compile test.  This file must fail to compile.
//
// A context of static storage is a second name of the context that no capture
// of a body shows, so a body could change the mode of the context with no gate.
// The context reaches the SlotMap of its table of leases, and the rule
// brand-escape keeps a map of a member tag out of each object of static or
// thread storage duration.  So a use of the static context does not compile.

#include <crucible/CrucibleContext.h>

CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[static-owner-second](arena-member, loan-key-static, static-borrow, static-linear): a static owner is the second name of a change in the body of its lend")
static crucible::HeldRegions g_table{::foundation::effects::testing::test().alloc};
static crucible::CrucibleContext g_context{::foundation::effects::testing::test().alloc, g_table};
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

int main() { return g_context.is_compiled() ? 1 : 0; }
