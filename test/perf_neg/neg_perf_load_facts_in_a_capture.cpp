// Negative-compile test.  This file must fail to compile.
//
// The facts of a load borrow objects that live in the frame of with_load_facts.  A
// body that stores them in an object that it captured would give the caller two
// borrows of an ended frame.

#include <crucible/perf/detail/BpfHub.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>

int main() {
    namespace perf = crucible::perf::detail;
    ::fixy::InitLoadCtx const ctx{::foundation::effects::testing::init()};
    ::fixy::Option<perf::LoadFacts> kept{};
    perf::with_load_facts(ctx, [&kept](perf::LoadFacts const& facts) noexcept { kept = ::fixy::some(facts); });
    return kept.is_some() ? 0 : 1;
}
