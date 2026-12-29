// A wait on an event count lends its condition no object that can keep a borrow of
// a local of the condition.
//
// Violation: the lent object holds a View, so the condition could leave a View of
// its own array there.  The wait reads only the types, so this condition writes
// nothing.
//
// Expected diagnostic: the store twin of the wait names LentArgument of
// foundation/core/CaptureStore.h.

#include <fixy/Ctx.h>
#include <fixy/concurrent/EventCount.h>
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
    ::fixy::concurrent::wait_for<::fixy::concurrent::SpinThenPark<1000>>(ctx, events, outer,
                                                                         [](Holder&) noexcept { return true; });
    return static_cast<int>(outer.note.size());
}
