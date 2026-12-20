// A borrow of a root set counts as a lend of the set (foundation/os/RootSet.h).
// The borrow of a temporary set would end the set at the end of the full
// expression while the borrow lives, so the borrow of an rvalue set is
// refused.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>

int main() {
    fixy::TestRunnerCtx const ctx{foundation::effects::testing::test()};
    fixy::fs::RootPlan const plan{};
    [[maybe_unused]] foundation::os::RootSetRef const roots = fixy::fs::mint_test_root_set(ctx, plan).ref();
    return 0;
}
