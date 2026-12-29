// A part of a park has no place where the check can keep a View of its own local.
//
// Violation: the part is a stage with a View in a private member, and the check runs a
// function of the stage that is not const.  Such a function can store a View of an array of
// the check there, and the caller gives the stage to the next park.  The type does not tell
// whether it does.  The cure is a const View member, because poll() changes only the count.
//
// Expected diagnostic: the store twin of the park, whose reason names the parts.

#include <fixy/Ctx.h>
#include <fixy/concurrent/ParkWord.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
class Stage {
    ::foundation::core::View<int const> input_{};
    int polls_ = 0;

public:
    [[nodiscard]] bool poll() noexcept { return ++polls_ == 1 && input_.size() == 0; }
};
}  // namespace

int main() {
    namespace cc = ::fixy::concurrent;
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    cc::ParkWord const word{cc::mint_park_seed(ctx, cc::mint_fenced_fence(ctx))};
    Stage stage{};
    static_cast<void>(word.park_unless(ctx, [](Stage& polled) noexcept { return polled.poll(); }, stage));
    return 0;
}
