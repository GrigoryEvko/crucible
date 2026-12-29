// A callable that goes to a park as a part keeps no borrow when the check calls it.
//
// Violation: the part is a lambda that captures a View of the caller by reference, and
// the check calls it.  A call can store a View of its own local there, and the caller
// reads the View after the park.
//
// Expected diagnostic: the store twin of the park, whose reason names the parts.

#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkWord.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    cc::ParkWord const word{cc::mint_park_seed(ctx, cc::mint_fenced_fence(ctx))};
    ::foundation::core::View<int const> outer{};
    auto has_stopped = [&outer]() noexcept {
        outer = ::foundation::core::View<int const>{};
        return true;
    };
    static_cast<void>(word.park_unless(ctx, [](auto& stop) noexcept { return stop(); }, has_stopped));
    return outer.size() == 0 ? 0 : 1;
}
