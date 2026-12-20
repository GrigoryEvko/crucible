// The root set of a test comes only from a context of the Test effect (the
// root set of fixy/os/Fs.h), so a program reaches no set that a test made at
// a time of its own.  An Init context is refused.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>

int main() {
    fixy::InitLoadCtx const ctx{foundation::effects::testing::init()};
    fixy::fs::RootPlan const plan{};
    [[maybe_unused]] foundation::os::RootSet const roots = fixy::fs::mint_test_root_set(ctx, plan);
    return 0;
}
