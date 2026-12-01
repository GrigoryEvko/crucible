// Negative-compile test.  This file must fail to compile.
//
// A body of with_compiled reaches a holder of the context, as a fixture of a test
// or the replay state of a Vigil holds one, and deactivates the context.  The
// deactivation would end the pool and the engine that the scope lends.  The
// context holds the key of its doors as a member, so the gate refuses a body
// that reaches the context through a member of an object that it captures.

#include <crucible/CrucibleContext.h>

namespace {

struct Holder {
    crucible::CrucibleContext context;
};

}  // namespace

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    Holder holder{.context = crucible::CrucibleContext{test.alloc, held}};
    static_cast<void>(holder.context.with_compiled([&holder](crucible::CompiledScope& scope) noexcept {
        static_cast<void>(scope);
        holder.context.deactivate();
    }));
    return 0;
}
