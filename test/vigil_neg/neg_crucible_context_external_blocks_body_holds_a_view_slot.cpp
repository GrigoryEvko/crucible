// Negative-compile test.  This file must fail to compile.
//
// The body of with_external_blocks gets the compiled scope as an argument.  A body
// that holds a reference to a class with a View member, such as a ForeignView,
// could store a View of the scope in it, and the View would outlive the scope.
// The gate of the scope refuses a body that can store a borrow outside the door.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext ctx{test.alloc, held};
    auto given = ctx.with_compiled([](crucible::CompiledScope& scope) noexcept {
        crucible::ForeignView slot{crucible::SlotId{0}, ::fixy::View<uint8_t>{}};
        auto kept = scope.with_external_blocks(crucible::ExternalBlocks{}, [&slot](crucible::CompiledScope&) noexcept {
            static_cast<void>(slot.bytes.size());
        });
        static_cast<void>(kept);
    });
    static_cast<void>(given);
    return 0;
}
