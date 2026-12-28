// Negative-compile test.  This file must fail to compile.
//
// The facts of a load borrow the type records of the kernel and the global ids of the
// calling thread, which live in the frame of with_load_facts.  A body that returns
// its facts would give the caller two borrows of an ended frame, and after a fork the
// ids would name the parent.

#include <crucible/perf/detail/BpfHub.h>
#include <fixy/Ctx.h>

int main() {
    namespace perf = crucible::perf::detail;
    ::fixy::InitLoadCtx const ctx{::foundation::effects::testing::init()};
    [[maybe_unused]] auto const kept =
        perf::with_load_facts(ctx, [](perf::LoadFacts const& facts) noexcept { return facts; });
    return 0;
}
