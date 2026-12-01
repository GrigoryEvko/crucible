// Negative compile test.  This file must fail to compile.
//
// A context keeps a Ref of the table of leases that its constructor takes.  A
// temporary table ends at the end of the statement, so the context would keep
// a Ref of an ended table.  The deleted twin of the constructor takes the
// temporary, and its reason names the rule.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::CrucibleContext ctx{test.alloc, crucible::HeldRegions{test.alloc}};
    return ctx.is_compiled() ? 1 : 0;
}
