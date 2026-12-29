// A check of a park on a word stores no borrow outside its call.
//
// Violation: the check captures a View of the caller by reference, so it could
// leave a View of its own array there.  The park reads only the types, so this
// check stores an empty View.
//
// Expected diagnostic: the store twin of the park names StoresNoBorrowOutside of
// foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkWord.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
namespace cc = ::fixy::concurrent;
}  // namespace

int main() {
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    cc::ParkWord const word{cc::mint_park_seed(ctx, cc::mint_fenced_fence(ctx))};
    ::foundation::core::View<int const> outer{};
    static_cast<void>(word.park_unless(ctx, [&outer]() noexcept {
        outer = ::foundation::core::View<int const>{};
        return true;
    }));
    return static_cast<int>(outer.size());
}
