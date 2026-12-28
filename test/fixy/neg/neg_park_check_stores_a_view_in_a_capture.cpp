// A check of a park on a word stores no borrow outside its call.
//
// Violation: the check captures a View of the caller by reference, and it writes
// a View of its own array through a second name of the object.
//
// Expected diagnostic: the store twin of the park names StoresNoBorrowOutside of
// foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkWord.h>
#include <foundation/core/Array.h>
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
        ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
        ::foundation::core::View<int const>& second = outer;
        second = local.view();
        return true;
    }));
    return static_cast<int>(outer.size());
}
