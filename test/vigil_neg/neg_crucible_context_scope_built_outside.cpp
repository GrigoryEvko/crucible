// Negative-compile test.  This file must fail to compile.
//
// A compiled scope holds the plan of the region that its context replays, and
// the plan is the proof of the compiled mode.  Code outside the context can hold
// a plan while the context records, so the constructor of the scope is private,
// and with_compiled is its one caller.
//
// Expected diagnostic: the constructor of the scope is private within this
// context.

#include <crucible/CrucibleContext.h>

[[nodiscard]] crucible::ReplayStatus advance_with(crucible::CrucibleContext& ctx,
                                                  crucible::DagRef<crucible::MemoryPlan const> plan) noexcept;

crucible::ReplayStatus advance_with(crucible::CrucibleContext& ctx,
                                    crucible::DagRef<crucible::MemoryPlan const> plan) noexcept {
    crucible::CompiledScope scope{ctx, plan};
    return scope.advance(crucible::SchemaHash{1}, crucible::ShapeHash{2}).status();
}

int main() { return 0; }
