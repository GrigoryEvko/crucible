// Negative-compile test.  This file must fail to compile.
//
// A body of with_compiled captures its own context by a reference to const.  The
// context holds the key of its doors as a member, so the walk of the gate finds
// the key in the capture.  A body that reaches the context could change its mode
// while the scope lends the engine and the pool, or open a second scope.  The
// gate refuses each such body, also by a reference to const: the body reads the
// context through scope.context().

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext ctx{test.alloc, held};
    static_cast<void>(ctx.with_compiled([&ctx = ::fixy::as_const(ctx)](crucible::CompiledScope& scope) noexcept {
        static_cast<void>(scope);
        static_cast<void>(ctx.is_compiled());
    }));
    return 0;
}
