// The mint of an unshared handle takes the handle.  A named handle keeps its number, so the call
// without a move is refused: two owners would close one number.

#include <fixy/Ctx.h>
#include <fixy/os/Fs.h>
#include <fixy/os/UnsharedHandle.h>

namespace {

void hold_two_times(fixy::TestRunnerCtx const& ctx, fixy::fs::DirectoryHandle const& directory) {
    [[maybe_unused]] auto held = fixy::os::mint_unshared_handle(ctx, directory);
}

}  // namespace

int main() {
    hold_two_times(fixy::TestRunnerCtx{foundation::effects::testing::test()}, fixy::fs::DirectoryHandle{});
    return 0;
}
