// The root set of a program comes only from an Init context (the root set of
// fixy/os/Fs.h): the mint opens the roots of the process at its start.  A
// background context that admits IO and Block is refused.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>

int main() {
    fixy::BgLoadCtx const ctx{foundation::effects::testing::bg()};
    fixy::fs::RootPlan const plan{};
    [[maybe_unused]] foundation::os::RootSet const roots = fixy::fs::mint_root_set(ctx, plan);
    return 0;
}
