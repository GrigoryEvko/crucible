// Negative-compile test.  This file must fail to compile.
//
// A body of with_compiled copies its scope into a local.  A copy could leave the
// body by a value that the gate of the result does not read as a borrow.  The
// scope has no copy and no move.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext ctx{test.alloc, held};
    auto given = ctx.with_compiled([](crucible::CompiledScope& scope) noexcept {
        crucible::CompiledScope copied{scope};
        static_cast<void>(copied);
    });
    static_cast<void>(given);
    return 0;
}
