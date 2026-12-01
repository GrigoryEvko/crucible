// Negative-compile test.  This file must fail to compile.
//
// The body of with_external_blocks gets the compiled scope as an argument.  A body
// that holds a context by a reference could change its mode or store a View of
// the scope in it, and the View would outlive the scope.  The context holds the
// key of its doors as a member, so the gate of the scope, the gate of
// with_compiled, refuses the body for the key first.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext ctx{test.alloc, held};
    auto given = ctx.with_compiled([alloc = test.alloc](crucible::CompiledScope& scope) noexcept {
        crucible::HeldRegions other_held{alloc};
        crucible::CrucibleContext other{alloc, other_held};
        auto kept = scope.with_external_blocks(crucible::ExternalBlocks{}, [&other](crucible::CompiledScope&) noexcept {
            static_cast<void>(other.is_compiled());
        });
        static_cast<void>(kept);
    });
    static_cast<void>(given);
    return 0;
}
