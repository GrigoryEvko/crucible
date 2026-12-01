// Negative-compile test.  This file must fail to compile.
//
// register_external refuses a pooled slot and an id outside the plan of the
// active region.  A caller that reads no result would take a refused slot as
// bound, so the call with no read of its result does not compile.

#include <crucible/CrucibleContext.h>

#include <foundation/effects/Effect.h>

int main() {
    crucible::HeldRegions held{::foundation::effects::testing::test().alloc};
    crucible::CrucibleContext context{::foundation::effects::testing::test().alloc, held};
    unsigned char byte = 0;
    const crucible::TensorData data{::fixy::mint_foreign_run_address(&byte).expect("a byte of the stack is not null"),
                                    crucible::kHostDevice};
    auto given = context.with_compiled(
        [data](crucible::CompiledScope& scope) noexcept { scope.register_external(crucible::SlotId{1}, data); });
    static_cast<void>(given);
    return 0;
}
