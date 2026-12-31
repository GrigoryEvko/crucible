// Negative compile test.  This file must fail to compile.
//
// After the fork, the parent still holds its copy of the body, and no code
// calls it there.  A linear value in the body would end in the parent with no
// consume, so spawn_child refuses the body (the child door of
// fixy/os/Process.h).
//
// Expected diagnostic: the deleted twin of the door gives the reason.

#include <fixy/Ctx.h>
#include <fixy/Qtt.h>
#include <fixy/os/Process.h>

#include <utility>

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    ::fixy::process::spawn_child(test, [owned = ::fixy::mint_linear<int>(7)]() mutable noexcept {
        static_cast<void>(std::move(owned).consume());
    });
    return 0;
}
