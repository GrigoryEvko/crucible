// The door of a Locked lends no data that can keep a borrow of a local of the
// body.
//
// Violation: the data holds a View, and the body takes it for writing.  So a body
// could leave a View of its own array there, and the next holder of the lock would
// read it.  The door reads only the types, so this body writes nothing.
//
// Expected diagnostic: the store twin of the door gives the reason.

#include <fixy/os/SpinLock.h>

#include <foundation/core/Region.h>
#include <foundation/effects/Effect.h>

namespace eff = ::foundation::effects;

namespace {

struct NoteTag final {};

struct Holder {
    ::foundation::core::View<int const> note{};
};

using BlockCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

}  // namespace

int main() {
    BlockCtx const ctx{eff::testing::bg()};
    ::fixy::spin::BlockingLocked<Holder, NoteTag, ::fixy::GateLevel{1}> locked{};
    locked.with(ctx, [](Holder&) noexcept {});
    return 0;
}
