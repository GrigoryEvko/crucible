// Negative-compile test.  This file must fail to compile.
//
// register_external reads the flag of the slot in the plan of the active
// region.  The door that reads no plan takes an ExternalSlotId, which only the
// list of the context holds, and no SlotId converts to one.  The door is also
// private to the context.  So no code outside the context writes a slot with
// no check.  The data is the address of a word of the fixture: a context
// holds the tag of the sum of its pool, so no foreign address names it.

#include <crucible/CrucibleContext.h>

#include <foundation/effects/Effect.h>

int main() {
    crucible::HeldRegions held{::foundation::effects::testing::test().alloc};
    crucible::CrucibleContext context{::foundation::effects::testing::test().alloc, held};
    unsigned long word = 0;
    const crucible::TensorData data{::fixy::mint_foreign_run_address(&word).expect("a word has an address"),
                                    crucible::kHostDevice};
    context.register_external_(crucible::SlotId{1}, data);
    return 0;
}
