// Negative-compile test.  This file must fail to compile.
//
// A scope of external slots lends the pool of its context to the body.  A
// temporary context releases its pool at the end of the statement, so it lends
// no compiled scope.

#include <crucible/CrucibleContext.h>

int main() {
    auto const test = ::foundation::effects::testing::test();
    crucible::HeldRegions held{test.alloc};
    crucible::CrucibleContext{test.alloc, held}.with_compiled([](crucible::CompiledScope& scope) noexcept {
        auto given = scope.with_external_blocks(crucible::ExternalBlocks{}, [](crucible::CompiledScope&) noexcept {});
        static_cast<void>(given);
    });
    return 0;
}
