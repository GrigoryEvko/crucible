// Only the grant of fixy/os/Process.h builds the key of the main thread.
//
// Violation: a unit builds a MainThreadKey itself, and gives it to the init
// door, so the door would mint the brand of the main thread on a thread that
// no door tested.
//
// Expected diagnostic: the constructor of the key is private.

#include <foundation/effects/Ctx.h>

int main() {
    ::foundation::effects::MainThreadKey const key{};
    auto const source =
        ::foundation::effects::host::InitOwner::mint_init_context<::foundation::effects::main_thread>(key);
    static_cast<void>(source);
    return 0;
}
