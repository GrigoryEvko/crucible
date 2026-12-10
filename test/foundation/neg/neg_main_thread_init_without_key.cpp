// The init door mints the brand of the main thread only with the key of the
// main thread.
//
// Violation: a unit asks the init door for the source of the main thread with
// no key, so no door tested the calling thread.
//
// Expected diagnostic: the door has no candidate, because the form with no
// key refuses the brand main_thread, and the form of that brand takes a key.

#include <foundation/effects/Ctx.h>

int main() {
    auto const source = ::foundation::effects::host::InitOwner::mint_init_context<::foundation::effects::main_thread>();
    static_cast<void>(source);
    return 0;
}
