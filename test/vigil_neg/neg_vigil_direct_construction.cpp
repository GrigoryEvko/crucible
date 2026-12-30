// Negative-compile test.  This file must fail to compile.
//
// The constructor of a Vigil is private, and the three mints are its friends.
// A direct construction would start a Vigil with no context of a caller.

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

int main() {
    ::fixy::InitLoadCtx const startup{::foundation::effects::testing::init()};
    ::foundation::effects::Alloc const alloc = startup.cap().alloc;
    crucible::Vigil vigil{
        crucible::Vigil::Config{},
        startup,
        {::fixy::mint_box<crucible::TraceRing>(alloc, alloc, crucible::TraceRing::make_park_seed(startup)),
         ::fixy::mint_box<crucible::MetaLog>(alloc, alloc),
         crucible::BackgroundThread::try_back_scratch().expect("the host has the room")},
        ::fixy::none,
        {}};
    return vigil.is_compiled() ? 0 : 1;
}
