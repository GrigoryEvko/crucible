// A wait on an event count lends its condition no object that can keep a borrow of
// a local of the condition.
//
// Violation: the lent object holds a View, and the condition writes a View of its
// own array through a second name of the object.
//
// Expected diagnostic: the store twin of the wait names LentArgument of
// foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace {
struct Holder {
    ::foundation::core::View<int const> note{};
};
}  // namespace

int main() {
    ::fixy::concurrent::EventCount events{};
    ::fixy::BgLoadCtx const ctx{::foundation::effects::testing::bg()};
    Holder outer{};
    ::fixy::concurrent::wait_for<::fixy::concurrent::SpinThenPark<1000>>(
        ctx, events, outer, [](Holder& other) noexcept {
            ::foundation::core::FixedArray<int, 4> const local{7, 7, 7, 7};
            Holder& second = other;
            second.note = local.view();
            return true;
        });
    return static_cast<int>(outer.note.size());
}
