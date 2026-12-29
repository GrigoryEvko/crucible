// Negative-compile test.  This file must fail to compile.
//
// ThreadFolder::planted names a folder whose counts a test writes, and a watchdog cannot
// tell such a count from one of the kernel.  So only a context that owns the Test effect
// calls it.  The startup context of a product owns none, and the gate rejects it.

#include <crucible/warden/ThreadFolder.h>
#include <fixy/Ctx.h>

int main() {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    auto const folder = ::crucible::warden::ThreadFolder::planted(startup, ::fixy::absolute_path("/srv/threads"));
    static_cast<void>(folder);
    return 0;
}
