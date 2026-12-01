// Negative-compile test.  This file must fail to compile.
//
// A body of with_compiled of one context captures a second context and
// deactivates it.  The key of each context has the one private brand of the
// class, so the gate cannot tell the second context from the first one, and it
// refuses a body that reaches either.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext first{test.alloc, held};
    crucible::CrucibleContext second{test.alloc, held};
    static_cast<void>(first.with_compiled([&second](crucible::CompiledScope& scope) noexcept {
        static_cast<void>(scope);
        second.deactivate();
    }));
    return 0;
}
